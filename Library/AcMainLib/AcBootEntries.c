/** @file
  Discover bootable macOS, paired Recovery, and standalone RecoveryOS entries
  from APFS volumes mounted by AcApfsDxe.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcMainInternal.h"

#define AC_KERNELCACHE_REL_PATH    L"System\\Library\\Caches\\com.apple.kernelcaches\\kernelcache"
#define AC_SYSTEM_VER_REL_PATH     L"System\\Library\\CoreServices\\SystemVersion.plist"
#define AC_RECOVERY_DMG_REL_PATH   L"usr\\standalone\\firmware\\arm64eBaseSystem.dmg"
#define AC_STATIC_TC_REL_PATH      L"usr\\standalone\\firmware\\StaticTrustCache.img4"
#define AC_BASE_SYSTEM_TC_REL_PATH L"usr\\standalone\\firmware\\BaseSystemTrustCache.img4"

typedef struct {
  EFI_HANDLE                       Handle;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  AC_APFS_VOLUME_INFO_PROTOCOL    *Info;
  BOOLEAN                          PairedRecoveryUsed;
} APFS_MOUNTED_VOLUME;

STATIC
VOID *EFIAPI
AcEntryAllocPool (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  return AllocatePool (Size);
}

STATIC
VOID EFIAPI
AcEntryFreePool (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    FreePool (Buffer);
  }
}

STATIC
BOOLEAN
AcIsZeroGuid (IN CONST EFI_GUID *Guid)
{
  STATIC CONST EFI_GUID ZeroGuid = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};

  return CompareGuid (Guid, &ZeroGuid);
}

STATIC
VOID
AcAppendEntry (IN OUT AC_BOOT_ENTRY_LIST *List, IN CONST AC_BOOT_ENTRY *Entry)
{
  if ((List == NULL) || (Entry == NULL) || (List->Count >= AC_MAX_BOOT_ENTRIES)) {
    return;
  }

  CopyMem (&List->Entries[List->Count], Entry, sizeof (AC_BOOT_ENTRY));
  List->Count++;
}

/**
  Test whether a file or directory exists at Path relative to RootDir.
**/
STATIC
BOOLEAN
AcPathExists (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *Path)
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL *Handle;

  if ((RootDir == NULL) || (Path == NULL)) {
    return FALSE;
  }

  Handle = NULL;
  Status = RootDir->Open (RootDir, &Handle, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0ULL);
  if (EFI_ERROR (Status) || (Handle == NULL)) {
    return FALSE;
  }

  Handle->Close (Handle);
  return TRUE;
}

/**
  Trim trailing whitespace/newlines from an ASCII string in place.
**/
STATIC
VOID
AcTrimAsciiLine (IN OUT CHAR8 *Text, IN UINTN Length)
{
  UINTN End;

  End = Length;
  while (End > 0U) {
    CHAR8 Ch = Text[End - 1U];
    if ((Ch == '\0') || (Ch == '\r') || (Ch == '\n') || (Ch == ' ') || (Ch == '\t')) {
      Text[End - 1U] = '\0';
      End--;
    } else {
      break;
    }
  }
}

/**
  Locate a valid boot/<hash>/.../kernelcache directory under BasePrefix
  (either "\\<UUID>" or ""). Also outputs the matched <hash> directory name.
**/
STATIC
BOOLEAN
AcProbeBootHashKernelCache (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *BasePrefix,
                            OUT CHAR16 *ActiveHashOut OPTIONAL, IN UINTN ActiveHashChars, OUT CHAR16 *BootDirPath,
                            IN UINTN BootDirChars, OUT CHAR16 *KernelCachePath, IN UINTN KernelCacheChars)
{
  CHAR16             ActivePath[AC_MAX_PATH_CHARS];
  CHAR16             BootRootPath[AC_MAX_PATH_CHARS];
  CHAR16             HashName[128];
  CHAR16             CandDir[AC_MAX_PATH_CHARS];
  CHAR16             CandKc[AC_MAX_PATH_CHARS];
  VOID              *ActiveBuf;
  UINTN              ActiveSize;
  CHAR8              ActiveText[128];
  UINTN              CopyLen;
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL *BootDir;
  UINTN              InfoCap;
  EFI_FILE_INFO     *Info;
  UINTN              ReadSize;

  if ((ActiveHashOut != NULL) && (ActiveHashChars > 0U)) {
    ActiveHashOut[0] = L'\0';
  }

  if ((BasePrefix != NULL) && (BasePrefix[0] != L'\0')) {
    UnicodeSPrint (BootRootPath, sizeof (BootRootPath), L"%s\\boot", BasePrefix);
  } else {
    StrCpyS (BootRootPath, AC_MAX_PATH_CHARS, L"\\boot");
  }

  //
  // 1. Prefer the active boot hash named in <BootRootPath>\active.
  //
  UnicodeSPrint (ActivePath, sizeof (ActivePath), L"%s\\active", BootRootPath);
  ActiveBuf  = NULL;
  ActiveSize = 0U;
  if (!EFI_ERROR (AcReadFileFromRoot (RootDir, ActivePath, &ActiveBuf, &ActiveSize)) && (ActiveBuf != NULL) &&
      (ActiveSize > 0U)) {
    CopyLen = (ActiveSize < (sizeof (ActiveText) - 1U)) ? ActiveSize : (sizeof (ActiveText) - 1U);
    CopyMem (ActiveText, ActiveBuf, CopyLen);
    ActiveText[CopyLen] = '\0';
    FreePool (ActiveBuf);

    AcTrimAsciiLine (ActiveText, CopyLen);
    if (ActiveText[0] != '\0') {
      AcUtf8ToUnicodeBuf (ActiveText, HashName, sizeof (HashName) / sizeof (CHAR16));
      UnicodeSPrint (CandDir, sizeof (CandDir), L"%s\\%s", BootRootPath, HashName);
      UnicodeSPrint (CandKc, sizeof (CandKc), L"%s\\%s", CandDir, AC_KERNELCACHE_REL_PATH);
      if (AcPathExists (RootDir, CandKc)) {
        if ((ActiveHashOut != NULL) && (ActiveHashChars > 0U)) {
          StrCpyS (ActiveHashOut, ActiveHashChars, HashName);
        }

        StrCpyS (BootDirPath, BootDirChars, CandDir);
        StrCpyS (KernelCachePath, KernelCacheChars, CandKc);
        return TRUE;
      }
    }
  }

  //
  // 2. Fallback: enumerate subdirectories of <BootRootPath> for a valid kernelcache.
  //
  BootDir = NULL;
  Status  = RootDir->Open (RootDir, &BootDir, BootRootPath, EFI_FILE_MODE_READ, 0ULL);
  if (EFI_ERROR (Status) || (BootDir == NULL)) {
    return FALSE;
  }

  InfoCap = sizeof (EFI_FILE_INFO) + (AC_MAX_PATH_CHARS * sizeof (CHAR16));
  Info    = AllocatePool (InfoCap);
  if (Info == NULL) {
    BootDir->Close (BootDir);
    return FALSE;
  }

  for (;;) {
    ReadSize = InfoCap;
    Status   = BootDir->Read (BootDir, &ReadSize, Info);
    if (EFI_ERROR (Status) || (ReadSize == 0U)) {
      break;
    }

    if ((Info->Attribute & EFI_FILE_DIRECTORY) == 0ULL) {
      continue;
    }

    if ((StrCmp (Info->FileName, L".") == 0) || (StrCmp (Info->FileName, L"..") == 0)) {
      continue;
    }

    UnicodeSPrint (CandDir, sizeof (CandDir), L"%s\\%s", BootRootPath, Info->FileName);
    UnicodeSPrint (CandKc, sizeof (CandKc), L"%s\\%s", CandDir, AC_KERNELCACHE_REL_PATH);
    if (AcPathExists (RootDir, CandKc)) {
      if ((ActiveHashOut != NULL) && (ActiveHashChars > 0U)) {
        StrCpyS (ActiveHashOut, ActiveHashChars, Info->FileName);
      }

      StrCpyS (BootDirPath, BootDirChars, CandDir);
      StrCpyS (KernelCachePath, KernelCacheChars, CandKc);
      FreePool (Info);
      BootDir->Close (BootDir);
      return TRUE;
    }
  }

  FreePool (Info);
  BootDir->Close (BootDir);
  return FALSE;
}

/**
  Read ProductVersion from <BasePrefix>\System\Library\CoreServices\SystemVersion.plist.
**/
STATIC
VOID
AcReadSystemVersionFromRoot (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *BasePrefix, OUT CHAR8 *VersionOut,
                             IN UINTN VersionOutSize)
{
  CHAR16            PlistPath[AC_MAX_PATH_CHARS];
  VOID             *PlistBuf;
  UINTN             PlistSize;
  AC_CONFIG_MEM_OPS MemOps;
  AC_PLIST_NODE    *Root;
  CONST CHAR8      *VerStr;
  UINTN             Len;

  if ((RootDir == NULL) || (VersionOut == NULL) || (VersionOutSize == 0U)) {
    return;
  }

  if ((BasePrefix != NULL) && (BasePrefix[0] != L'\0')) {
    UnicodeSPrint (PlistPath, sizeof (PlistPath), L"%s\\%s", BasePrefix, AC_SYSTEM_VER_REL_PATH);
  } else {
    UnicodeSPrint (PlistPath, sizeof (PlistPath), L"\\%s", AC_SYSTEM_VER_REL_PATH);
  }

  PlistBuf  = NULL;
  PlistSize = 0U;
  if (EFI_ERROR (AcReadFileFromRoot (RootDir, PlistPath, &PlistBuf, &PlistSize)) || (PlistBuf == NULL) ||
      (PlistSize == 0U)) {
    return;
  }

  MemOps.Context      = NULL;
  MemOps.AllocatePool = AcEntryAllocPool;
  MemOps.FreePool     = AcEntryFreePool;

  Root = NULL;
  if (!RETURN_ERROR (AcPlistParse (&MemOps, PlistBuf, PlistSize, &Root)) && (Root != NULL)) {
    VerStr = AcPlistDictGetString (Root, "ProductVersion");
    if ((VerStr != NULL) && (VerStr[0] != '\0')) {
      Len = AsciiStrLen (VerStr);
      if (Len >= VersionOutSize) {
        Len = VersionOutSize - 1U;
      }

      CopyMem (VersionOut, VerStr, Len);
      VersionOut[Len] = '\0';
    }

    AcPlistFree (&MemOps, Root);
  }

  FreePool (PlistBuf);
}

/**
  Read ProductVersion primarily from the System volume, with optional Preboot fallback.
**/
STATIC
VOID
AcReadSystemVersion (IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SystemFs OPTIONAL, IN EFI_FILE_PROTOCOL *PrebootRoot OPTIONAL,
                     IN CONST CHAR16 *GroupPrefix OPTIONAL, OUT CHAR8 *VersionOut, IN UINTN VersionOutSize)
{
  EFI_FILE_PROTOCOL *SysRoot;

  if ((VersionOut == NULL) || (VersionOutSize == 0U)) {
    return;
  }

  VersionOut[0] = '\0';

  if (SystemFs != NULL) {
    SysRoot = NULL;
    if (!EFI_ERROR (SystemFs->OpenVolume (SystemFs, &SysRoot)) && (SysRoot != NULL)) {
      AcReadSystemVersionFromRoot (SysRoot, L"", VersionOut, VersionOutSize);
      SysRoot->Close (SysRoot);
    }
  }

  if ((VersionOut[0] == '\0') && (PrebootRoot != NULL) && (GroupPrefix != NULL)) {
    AcReadSystemVersionFromRoot (PrebootRoot, GroupPrefix, VersionOut, VersionOutSize);
  }
}

/**
  Probe a firmware asset file under GroupPrefix:
    1. <GroupPrefix>\boot\<ActiveHash>\<RelPath>
    2. <GroupPrefix>\<RelPath>
**/
STATIC
BOOLEAN
AcProbeFirmwareAsset (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *GroupPrefix, IN CONST CHAR16 *ActiveHash OPTIONAL,
                      IN CONST CHAR16 *RelPath, OUT CHAR16 *PathOut, IN UINTN PathChars)
{
  CHAR16 CandPath[AC_MAX_PATH_CHARS];

  if ((RootDir == NULL) || (GroupPrefix == NULL) || (RelPath == NULL) || (PathOut == NULL)) {
    return FALSE;
  }

  if ((ActiveHash != NULL) && (ActiveHash[0] != L'\0')) {
    UnicodeSPrint (CandPath, sizeof (CandPath), L"%s\\boot\\%s\\%s", GroupPrefix, ActiveHash, RelPath);
    if (AcPathExists (RootDir, CandPath)) {
      StrCpyS (PathOut, PathChars, CandPath);
      return TRUE;
    }
  }

  if (GroupPrefix[0] != L'\0') {
    UnicodeSPrint (CandPath, sizeof (CandPath), L"%s\\%s", GroupPrefix, RelPath);
  } else {
    UnicodeSPrint (CandPath, sizeof (CandPath), L"\\%s", RelPath);
  }

  if (AcPathExists (RootDir, CandPath)) {
    StrCpyS (PathOut, PathChars, CandPath);
    return TRUE;
  }

  return FALSE;
}

/**
  Verify whether a Recovery volume contains arm64eBaseSystem.dmg for GroupPrefix:
    1. <GroupPrefix>\boot\<ActiveHash>\usr\standalone\firmware\arm64eBaseSystem.dmg
    2. <GroupPrefix>\usr\standalone\firmware\arm64eBaseSystem.dmg
**/
STATIC
BOOLEAN
AcProbeRecoveryDmg (IN EFI_FILE_PROTOCOL *RecRoot, IN CONST CHAR16 *GroupPrefix, IN CONST CHAR16 *ActiveHash OPTIONAL,
                    OUT CHAR16 *DmgPathOut, IN UINTN DmgPathChars)
{
  return AcProbeFirmwareAsset (RecRoot, GroupPrefix, ActiveHash, AC_RECOVERY_DMG_REL_PATH, DmgPathOut, DmgPathChars);
}

/**
  Build a display name with optional "(<SystemVersion>)" suffix.
**/
STATIC
VOID
AcFormatDisplayName (IN CONST CHAR16 *BaseName, IN CONST CHAR8 *SystemVersion, OUT CHAR16 *OutName, IN UINTN OutChars)
{
  CHAR16 VerUnicode[32];

  if ((SystemVersion != NULL) && (SystemVersion[0] != '\0')) {
    AcUtf8ToUnicodeBuf (SystemVersion, VerUnicode, sizeof (VerUnicode) / sizeof (CHAR16));
    UnicodeSPrint (OutName, OutChars * sizeof (CHAR16), L"%s (%s)", BaseName, VerUnicode);
  } else {
    StrCpyS (OutName, OutChars, BaseName);
  }
}

/**
  Check whether List already contains an entry for the same volume handle and kernelcache path.
**/
STATIC
BOOLEAN
AcEntryAlreadyListed (IN CONST AC_BOOT_ENTRY_LIST *List, IN EFI_HANDLE FsHandle, IN CONST CHAR16 *KernelCachePath)
{
  UINTN Idx;

  if ((List == NULL) || (KernelCachePath == NULL)) {
    return FALSE;
  }

  for (Idx = 0U; Idx < List->Count; Idx++) {
    if ((List->Entries[Idx].FsHandle == FsHandle) &&
        (StrCmp (List->Entries[Idx].KernelCachePath, KernelCachePath) == 0)) {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Try to construct and append a standalone RecoveryOS entry from RecRoot at BasePrefix.
**/
STATIC
BOOLEAN
AcTryAppendStandaloneRecovery (IN CONST APFS_MOUNTED_VOLUME *Vol, IN EFI_FILE_PROTOCOL *RecRoot,
                               IN CONST CHAR16 *BasePrefix, IN OUT AC_BOOT_ENTRY *RecEntry,
                               IN OUT AC_BOOT_ENTRY_LIST *List)
{
  CHAR16          ActiveHash[128];
  CONST EFI_GUID *GroupGuid;

  ZeroMem (RecEntry, sizeof (AC_BOOT_ENTRY));
  ActiveHash[0] = L'\0';
  if (!AcProbeBootHashKernelCache (RecRoot, BasePrefix, ActiveHash, sizeof (ActiveHash) / sizeof (CHAR16),
                                   RecEntry->BootDirPath, AC_MAX_PATH_CHARS, RecEntry->KernelCachePath,
                                   AC_MAX_PATH_CHARS)) {
    CHAR16 DirectKc[AC_MAX_PATH_CHARS];

    if ((BasePrefix != NULL) && (BasePrefix[0] != L'\0')) {
      UnicodeSPrint (DirectKc, sizeof (DirectKc), L"%s\\%s", BasePrefix, AC_KERNELCACHE_REL_PATH);
    } else {
      UnicodeSPrint (DirectKc, sizeof (DirectKc), L"\\%s", AC_KERNELCACHE_REL_PATH);
    }

    if (!AcPathExists (RecRoot, DirectKc)) {
      return FALSE;
    }

    StrCpyS (RecEntry->BootDirPath, AC_MAX_PATH_CHARS,
             ((BasePrefix != NULL) && (BasePrefix[0] != L'\0')) ? BasePrefix : L"\\");
    StrCpyS (RecEntry->KernelCachePath, AC_MAX_PATH_CHARS, DirectKc);
  }

  if (AcEntryAlreadyListed (List, Vol->Handle, RecEntry->KernelCachePath)) {
    return TRUE;
  }

  (VOID) AcProbeRecoveryDmg (RecRoot, BasePrefix, ActiveHash, RecEntry->RecoveryDmgPath, AC_MAX_PATH_CHARS);
  (VOID) AcProbeFirmwareAsset (RecRoot, BasePrefix, ActiveHash, AC_BASE_SYSTEM_TC_REL_PATH, RecEntry->TrustCachePath,
                               AC_MAX_PATH_CHARS);
  (VOID) AcProbeFirmwareAsset (RecRoot, BasePrefix, ActiveHash, AC_STATIC_TC_REL_PATH, RecEntry->AuxTrustCachePath,
                               AC_MAX_PATH_CHARS);
  AcReadSystemVersionFromRoot (RecRoot, BasePrefix, RecEntry->SystemVersion, sizeof (RecEntry->SystemVersion));
  if (RecEntry->SystemVersion[0] == '\0') {
    AcReadSystemVersionFromRoot (RecRoot, RecEntry->BootDirPath, RecEntry->SystemVersion,
                                 sizeof (RecEntry->SystemVersion));
  }

  GroupGuid = AcIsZeroGuid (&Vol->Info->VolumeGroupUuid) ? &Vol->Info->VolumeUuid : &Vol->Info->VolumeGroupUuid;

  RecEntry->Type             = AcBootEntryRecovery;
  RecEntry->FsHandle         = Vol->Handle;
  RecEntry->SimpleFs         = Vol->SimpleFs;
  RecEntry->RecoveryFsHandle = Vol->Handle;
  RecEntry->RecoverySimpleFs = Vol->SimpleFs;
  RecEntry->VolumeRole       = Vol->Info->Role;
  CopyGuid (&RecEntry->ContainerUuid, &Vol->Info->ContainerUuid);
  CopyGuid (&RecEntry->VolumeUuid, &Vol->Info->VolumeUuid);
  CopyGuid (&RecEntry->VolumeGroupUuid, GroupGuid);

  AcFormatDisplayName (L"RecoveryOS", RecEntry->SystemVersion, RecEntry->Name, AC_MAX_ENTRY_NAME_CHARS);
  AcAppendEntry (List, RecEntry);
  return TRUE;
}

/**
  Scan a standalone APFS Recovery volume (e.g. inside an Apple_APFS_Recovery container)
  for \<UUID>\boot\<hash>\...\kernelcache or \boot\<hash>\...\kernelcache.
**/
STATIC
VOID
AcScanStandaloneRecoveryVolume (IN CONST APFS_MOUNTED_VOLUME *Vol, IN OUT AC_BOOT_ENTRY *RecEntry,
                                IN OUT AC_BOOT_ENTRY_LIST *List)
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL *RecRoot;
  UINTN              InfoCap;
  EFI_FILE_INFO     *Info;
  UINTN              ReadSize;
  CHAR16             SubPrefix[AC_MAX_PATH_CHARS];
  BOOLEAN            FoundAny;

  RecRoot = NULL;
  Status  = Vol->SimpleFs->OpenVolume (Vol->SimpleFs, &RecRoot);
  if (EFI_ERROR (Status) || (RecRoot == NULL)) {
    return;
  }

  FoundAny = FALSE;
  InfoCap  = sizeof (EFI_FILE_INFO) + (AC_MAX_PATH_CHARS * sizeof (CHAR16));
  Info     = AllocatePool (InfoCap);
  if (Info != NULL) {
    for (;;) {
      ReadSize = InfoCap;
      Status   = RecRoot->Read (RecRoot, &ReadSize, Info);
      if (EFI_ERROR (Status) || (ReadSize == 0U)) {
        break;
      }

      if ((Info->Attribute & EFI_FILE_DIRECTORY) == 0ULL) {
        continue;
      }

      if ((Info->FileName[0] == L'\0') || (Info->FileName[0] == L'.')) {
        continue;
      }

      UnicodeSPrint (SubPrefix, sizeof (SubPrefix), L"\\%s", Info->FileName);
      if (AcTryAppendStandaloneRecovery (Vol, RecRoot, SubPrefix, RecEntry, List)) {
        FoundAny = TRUE;
      }
    }

    FreePool (Info);
  }

  if (!FoundAny) {
    (VOID) AcTryAppendStandaloneRecovery (Vol, RecRoot, L"", RecEntry, List);
  }

  RecRoot->Close (RecRoot);
}

/**
  Scan all handles mounted by AcApfsDxe and build the boot menu entry list from
  paired Preboot/System/Recovery volumes and standalone RecoveryOS containers.
  Always appends Reboot.
**/
VOID
AcScanBootEntries (OUT AC_BOOT_ENTRY_LIST *List)
{
  EFI_STATUS                       Status;
  UINTN                            HandleCount;
  EFI_HANDLE                      *Handles;
  APFS_MOUNTED_VOLUME             *Vols;
  UINTN                            VolCount;
  UINTN                            Idx;
  UINTN                            SysIdx;
  UINTN                            RecIdx;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  AC_APFS_VOLUME_INFO_PROTOCOL    *VolInfo;
  EFI_FILE_PROTOCOL               *PrebootRoot;
  EFI_FILE_PROTOCOL               *RecRoot;
  CONST EFI_GUID                  *GroupGuid;
  CHAR16                           GroupPrefix[64];
  CHAR16                           ActiveHash[128];
  CHAR16                           SysName[AC_MAX_ENTRY_NAME_CHARS];
  CHAR16                           RecVolName[AC_MAX_ENTRY_NAME_CHARS];
  CHAR16                           RecBaseName[AC_MAX_ENTRY_NAME_CHARS];
  AC_BOOT_ENTRY                   *Entry;
  AC_BOOT_ENTRY                   *RecEntry;

  if (List == NULL) {
    return;
  }

  ZeroMem (List, sizeof (AC_BOOT_ENTRY_LIST));

  Entry    = AllocateZeroPool (sizeof (AC_BOOT_ENTRY));
  RecEntry = AllocateZeroPool (sizeof (AC_BOOT_ENTRY));
  if ((Entry == NULL) || (RecEntry == NULL)) {
    if (Entry != NULL) {
      FreePool (Entry);
    }

    if (RecEntry != NULL) {
      FreePool (RecEntry);
    }

    return;
  }

  HandleCount = 0U;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (ByProtocol, &gAcApfsVolumeInfoProtocolGuid, NULL, &HandleCount, &Handles);

  if (!EFI_ERROR (Status) && (Handles != NULL) && (HandleCount > 0U)) {
    Vols = AllocateZeroPool (HandleCount * sizeof (APFS_MOUNTED_VOLUME));
    if (Vols != NULL) {
      VolCount = 0U;
      for (Idx = 0U; Idx < HandleCount; Idx++) {
        VolInfo  = NULL;
        SimpleFs = NULL;

        Status = gBS->HandleProtocol (Handles[Idx], &gAcApfsVolumeInfoProtocolGuid, (VOID **)&VolInfo);
        if (EFI_ERROR (Status) || (VolInfo == NULL)) {
          continue;
        }

        Status = gBS->HandleProtocol (Handles[Idx], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&SimpleFs);
        if (EFI_ERROR (Status) || (SimpleFs == NULL)) {
          continue;
        }

        Vols[VolCount].Handle   = Handles[Idx];
        Vols[VolCount].SimpleFs = SimpleFs;
        Vols[VolCount].Info     = VolInfo;
        VolCount++;
      }

      //
      // For each Preboot volume, pair every System volume in the same container
      // by VolumeGroupUuid, verify Preboot\<UUID>\boot\<hash>\...\kernelcache,
      // and check the sibling Recovery volume for arm64eBaseSystem.dmg.
      //
      for (Idx = 0U; Idx < VolCount; Idx++) {
        if (Vols[Idx].Info->Role != AC_APFS_VOL_ROLE_PREBOOT) {
          continue;
        }

        PrebootRoot = NULL;
        Status      = Vols[Idx].SimpleFs->OpenVolume (Vols[Idx].SimpleFs, &PrebootRoot);
        if (EFI_ERROR (Status) || (PrebootRoot == NULL)) {
          continue;
        }

        for (SysIdx = 0U; SysIdx < VolCount; SysIdx++) {
          if (Vols[SysIdx].Info->Role != AC_APFS_VOL_ROLE_SYSTEM) {
            continue;
          }

          if (!CompareGuid (&Vols[Idx].Info->ContainerUuid, &Vols[SysIdx].Info->ContainerUuid)) {
            continue;
          }

          GroupGuid = AcIsZeroGuid (&Vols[SysIdx].Info->VolumeGroupUuid) ? &Vols[SysIdx].Info->VolumeUuid
                                                                         : &Vols[SysIdx].Info->VolumeGroupUuid;

          UnicodeSPrint (GroupPrefix, sizeof (GroupPrefix), L"\\%g", GroupGuid);

          ZeroMem (Entry, sizeof (AC_BOOT_ENTRY));
          if (!AcProbeBootHashKernelCache (PrebootRoot, GroupPrefix, ActiveHash, sizeof (ActiveHash) / sizeof (CHAR16),
                                           Entry->BootDirPath, AC_MAX_PATH_CHARS, Entry->KernelCachePath,
                                           AC_MAX_PATH_CHARS)) {
            continue;
          }

          AcReadSystemVersion (Vols[SysIdx].SimpleFs, PrebootRoot, GroupPrefix, Entry->SystemVersion,
                               sizeof (Entry->SystemVersion));

          Entry->Type       = AcBootEntryMacOs;
          Entry->FsHandle   = Vols[Idx].Handle;
          Entry->SimpleFs   = Vols[Idx].SimpleFs;
          Entry->VolumeRole = Vols[Idx].Info->Role;
          CopyGuid (&Entry->ContainerUuid, &Vols[Idx].Info->ContainerUuid);
          CopyGuid (&Entry->VolumeUuid, &Vols[SysIdx].Info->VolumeUuid);
          CopyGuid (&Entry->VolumeGroupUuid, GroupGuid);
          Entry->HasRootHashBlob = Vols[SysIdx].Info->HasRootHashBlob;
          if (Entry->HasRootHashBlob) {
            CopyMem (Entry->RootHashBlob, Vols[SysIdx].Info->RootHashBlob, sizeof (Entry->RootHashBlob));
          }
          (VOID) AcProbeFirmwareAsset (PrebootRoot, GroupPrefix, ActiveHash, AC_STATIC_TC_REL_PATH,
                                       Entry->TrustCachePath, AC_MAX_PATH_CHARS);

          if (Vols[SysIdx].Info->VolumeName[0] != '\0') {
            AcUtf8ToUnicodeBuf (Vols[SysIdx].Info->VolumeName, SysName, AC_MAX_ENTRY_NAME_CHARS);
          } else {
            StrCpyS (SysName, AC_MAX_ENTRY_NAME_CHARS, L"macOS");
          }

          AcFormatDisplayName (SysName, Entry->SystemVersion, Entry->Name, AC_MAX_ENTRY_NAME_CHARS);
          AcAppendEntry (List, Entry);

          //
          // Look up paired Recovery volume in the same container and verify
          // arm64eBaseSystem.dmg under the matching VolumeGroupUuid.
          //
          for (RecIdx = 0U; RecIdx < VolCount; RecIdx++) {
            if (Vols[RecIdx].Info->Role != AC_APFS_VOL_ROLE_RECOVERY) {
              continue;
            }

            if (!CompareGuid (&Vols[Idx].Info->ContainerUuid, &Vols[RecIdx].Info->ContainerUuid)) {
              continue;
            }

            RecRoot = NULL;
            Status  = Vols[RecIdx].SimpleFs->OpenVolume (Vols[RecIdx].SimpleFs, &RecRoot);
            if (EFI_ERROR (Status) || (RecRoot == NULL)) {
              continue;
            }

            ZeroMem (RecEntry, sizeof (AC_BOOT_ENTRY));
            if (AcProbeRecoveryDmg (RecRoot, GroupPrefix, ActiveHash, RecEntry->RecoveryDmgPath, AC_MAX_PATH_CHARS)) {
              Vols[RecIdx].PairedRecoveryUsed = TRUE;

              RecEntry->Type             = AcBootEntryRecovery;
              RecEntry->FsHandle         = Vols[Idx].Handle;
              RecEntry->SimpleFs         = Vols[Idx].SimpleFs;
              RecEntry->RecoveryFsHandle = Vols[RecIdx].Handle;
              RecEntry->RecoverySimpleFs = Vols[RecIdx].SimpleFs;
              RecEntry->VolumeRole       = Vols[RecIdx].Info->Role;
              CopyGuid (&RecEntry->ContainerUuid, &Vols[Idx].Info->ContainerUuid);
              CopyGuid (&RecEntry->VolumeUuid, &Vols[RecIdx].Info->VolumeUuid);
              CopyGuid (&RecEntry->VolumeGroupUuid, GroupGuid);
              StrCpyS (RecEntry->BootDirPath, AC_MAX_PATH_CHARS, Entry->BootDirPath);
              StrCpyS (RecEntry->KernelCachePath, AC_MAX_PATH_CHARS, Entry->KernelCachePath);
              (VOID) AcProbeFirmwareAsset (RecRoot, GroupPrefix, ActiveHash, AC_BASE_SYSTEM_TC_REL_PATH,
                                           RecEntry->TrustCachePath, AC_MAX_PATH_CHARS);
              if (Entry->TrustCachePath[0] != L'\0') {
                StrCpyS (RecEntry->AuxTrustCachePath, AC_MAX_PATH_CHARS, Entry->TrustCachePath);
              }
              CopyMem (RecEntry->SystemVersion, Entry->SystemVersion, sizeof (RecEntry->SystemVersion));

              if (Vols[RecIdx].Info->VolumeName[0] != '\0') {
                AcUtf8ToUnicodeBuf (Vols[RecIdx].Info->VolumeName, RecVolName, AC_MAX_ENTRY_NAME_CHARS);
              } else {
                StrCpyS (RecVolName, AC_MAX_ENTRY_NAME_CHARS, L"Recovery");
              }

              UnicodeSPrint (RecBaseName, sizeof (RecBaseName), L"%s - %s", SysName, RecVolName);
              AcFormatDisplayName (RecBaseName, RecEntry->SystemVersion, RecEntry->Name, AC_MAX_ENTRY_NAME_CHARS);
              AcAppendEntry (List, RecEntry);
            }

            RecRoot->Close (RecRoot);
          }
        }

        PrebootRoot->Close (PrebootRoot);
      }

      //
      // Scan standalone APFS Recovery volumes (such as dedicated Apple_APFS_Recovery
      // containers) that were not already consumed as paired Recovery entries.
      //
      for (Idx = 0U; Idx < VolCount; Idx++) {
        if ((Vols[Idx].Info->Role != AC_APFS_VOL_ROLE_RECOVERY) || Vols[Idx].PairedRecoveryUsed) {
          continue;
        }

        AcScanStandaloneRecoveryVolume (&Vols[Idx], RecEntry, List);
      }

      FreePool (Vols);
    }

    FreePool (Handles);
  }

  //
  // Always reserve the final slot for Reboot.
  //
  if (List->Count >= AC_MAX_BOOT_ENTRIES) {
    List->Count = AC_MAX_BOOT_ENTRIES - 1U;
  }

  ZeroMem (Entry, sizeof (AC_BOOT_ENTRY));
  Entry->Type = AcBootEntryReboot;
  StrCpyS (Entry->Name, AC_MAX_ENTRY_NAME_CHARS, L"Reboot");
  AcAppendEntry (List, Entry);

  FreePool (RecEntry);
  FreePool (Entry);
}
