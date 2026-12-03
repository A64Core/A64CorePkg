/** @file
  Minimal text-mode Boot Menu for A64Core.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcMainInternal.h"

#define AC_ATTR_NORMAL    EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK)
#define AC_ATTR_HIGHLIGHT EFI_TEXT_ATTR (EFI_BLACK, EFI_LIGHTGRAY)

/**
  Wait for a single keystroke from ConIn.
**/
STATIC
EFI_STATUS
AcReadKey (OUT EFI_INPUT_KEY *Key)
{
  EFI_STATUS Status;
  UINTN      EventIndex;

  if ((gST == NULL) || (gST->ConIn == NULL) || (Key == NULL)) {
    return EFI_UNSUPPORTED;
  }

  for (;;) {
    Status = gST->ConIn->ReadKeyStroke (gST->ConIn, Key);
    if (Status == EFI_NOT_READY) {
      gBS->WaitForEvent (1U, &gST->ConIn->WaitForKey, &EventIndex);
      continue;
    }

    return Status;
  }
}

/**
  Render the minimal A64Core boot menu.
**/
STATIC
VOID
AcDrawBootMenu (IN CONST AC_BOOT_ENTRY_LIST *List, IN UINTN Selected)
{
  UINTN Idx;

  if ((gST == NULL) || (gST->ConOut == NULL)) {
    return;
  }

  gST->ConOut->EnableCursor (gST->ConOut, FALSE);
  gST->ConOut->SetAttribute (gST->ConOut, AC_ATTR_NORMAL);
  gST->ConOut->ClearScreen (gST->ConOut);

  Print (L"A64Core\r\n\r\n");

  for (Idx = 0U; Idx < List->Count; Idx++) {
    if (Idx == Selected) {
      gST->ConOut->SetAttribute (gST->ConOut, AC_ATTR_HIGHLIGHT);
    } else {
      gST->ConOut->SetAttribute (gST->ConOut, AC_ATTR_NORMAL);
    }

    Print (L"%u. %s\r\n", (UINT32)(Idx + 1U), List->Entries[Idx].Name);
  }

  gST->ConOut->SetAttribute (gST->ConOut, AC_ATTR_NORMAL);
}

/**
  Read an optional file relative to BaseDir on DeviceHandle (e.g. A64CoreMonitor.bin).
**/
STATIC
EFI_STATUS
AcLoadEspRelativeFile (IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir, IN CONST CHAR8 *RelPathAscii,
                       OUT VOID **BufferOut, OUT UINTN *SizeOut)
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  EFI_FILE_PROTOCOL               *Root;
  CHAR16                           RelPathUni[AC_MAX_PATH_CHARS];
  CHAR16                           FullPath[AC_MAX_PATH_CHARS * 2U];
  UINTN                            Idx;
  EFI_STATUS                       Status;

  if ((DeviceHandle == NULL) || (BaseDir == NULL) || (RelPathAscii == NULL) || (RelPathAscii[0] == '\0')) {
    return EFI_NOT_FOUND;
  }

  AcUtf8ToUnicodeBuf (RelPathAscii, RelPathUni, AC_MAX_PATH_CHARS);
  for (Idx = 0U; RelPathUni[Idx] != L'\0'; Idx++) {
    if (RelPathUni[Idx] == L'/') {
      RelPathUni[Idx] = L'\\';
    }
  }

  if (RelPathUni[0] == L'\\') {
    UnicodeSPrint (FullPath, sizeof (FullPath), L"%s", RelPathUni);
  } else {
    UINTN BaseLen = StrLen (BaseDir);
    if ((BaseLen > 0U) && (BaseDir[BaseLen - 1U] == L'\\')) {
      UnicodeSPrint (FullPath, sizeof (FullPath), L"%s%s", BaseDir, RelPathUni);
    } else {
      UnicodeSPrint (FullPath, sizeof (FullPath), L"%s\\%s", BaseDir, RelPathUni);
    }
  }

  Status = gBS->HandleProtocol (DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&SimpleFs);
  if (EFI_ERROR (Status) || (SimpleFs == NULL)) {
    return Status;
  }

  Status = SimpleFs->OpenVolume (SimpleFs, &Root);
  if (EFI_ERROR (Status) || (Root == NULL)) {
    return Status;
  }

  Status = AcReadFileFromRoot (Root, FullPath, BufferOut, SizeOut);
  Root->Close (Root);
  return Status;
}

/**
  Convert a UEFI backslash-separated CHAR16 path into a Unix slash-separated ASCII path.
**/
STATIC
VOID
AcUnicodePathToUnixAscii (IN CONST CHAR16 *Src, OUT CHAR8 *Dst, IN UINTN DstSize)
{
  UINTN Idx;

  if ((Dst == NULL) || (DstSize == 0U)) {
    return;
  }

  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }

  for (Idx = 0U; (Idx + 1U < DstSize) && (Src[Idx] != L'\0'); Idx++) {
    CHAR16 Ch = Src[Idx];
    if (Ch == L'\\') {
      Dst[Idx] = '/';
    } else if ((Ch >= 0x20U) && (Ch <= 0x7EU)) {
      Dst[Idx] = (CHAR8)Ch;
    } else {
      Dst[Idx] = '?';
    }
  }

  Dst[Idx] = '\0';
}

typedef struct {
  EFI_FILE_PROTOCOL *File;
  UINT64             BaseOffset;
} AC_DMG_APFS_IO_CTX;

STATIC
RETURN_STATUS
EFIAPI
AcDmgApfsReadBytes (IN VOID *Context, IN UINT64 ByteOffset, IN UINTN BufferSize, OUT VOID *Buffer)
{
  AC_DMG_APFS_IO_CTX *Ctx = (AC_DMG_APFS_IO_CTX *)Context;
  EFI_STATUS          Status;
  UINTN               ReadSize;

  if ((Ctx == NULL) || (Ctx->File == NULL) || (Buffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (BufferSize == 0U) {
    return RETURN_SUCCESS;
  }

  Status = Ctx->File->SetPosition (Ctx->File, Ctx->BaseOffset + ByteOffset);
  if (EFI_ERROR (Status)) {
    return (RETURN_STATUS)Status;
  }

  ReadSize = BufferSize;
  Status   = Ctx->File->Read (Ctx->File, &ReadSize, Buffer);
  if (EFI_ERROR (Status) || (ReadSize != BufferSize)) {
    return RETURN_DEVICE_ERROR;
  }

  return RETURN_SUCCESS;
}

STATIC
VOID *EFIAPI
AcDmgApfsAllocPool (IN VOID *Context, IN UINTN AllocationSize)
{
  (VOID) Context;
  return AllocatePool (AllocationSize);
}

STATIC
VOID EFIAPI
AcDmgApfsFreePool (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    FreePool (Buffer);
  }
}

/**
  Extract the 208-byte APFS root-hash authentication blob from an uncompressed
  GPT+APFS BaseSystem disk image (e.g. arm64eBaseSystem.dmg) via streaming reads.
**/
STATIC
BOOLEAN
AcExtractDmgRootHashBlob (IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs, IN CONST CHAR16 *DmgPath,
                          OUT UINT8 BlobOut[AC_APFS_ROOT_HASH_BLOB_SIZE])
{
  STATIC CONST EFI_GUID ApfsPartGuid = AC_APFS_PARTITION_TYPE_GUID;
  EFI_STATUS            Status;
  EFI_FILE_PROTOCOL    *Root;
  EFI_FILE_PROTOCOL    *DmgFile;
  UINT32                SectorSizes[2] = {512U, 4096U};
  UINT64                PartOffset;
  UINT32                SecIdx;
  BOOLEAN               Found;

  if ((SimpleFs == NULL) || (DmgPath == NULL) || (DmgPath[0] == L'\0') || (BlobOut == NULL)) {
    return FALSE;
  }

  Root    = NULL;
  DmgFile = NULL;
  Found   = FALSE;
  Status  = SimpleFs->OpenVolume (SimpleFs, &Root);
  if (EFI_ERROR (Status) || (Root == NULL)) {
    return FALSE;
  }

  Status = Root->Open (Root, &DmgFile, (CHAR16 *)DmgPath, EFI_FILE_MODE_READ, 0ULL);
  if (EFI_ERROR (Status) || (DmgFile == NULL)) {
    Root->Close (Root);
    return FALSE;
  }

  PartOffset = 0ULL;
  for (SecIdx = 0U; (SecIdx < 2U) && (PartOffset == 0ULL); SecIdx++) {
    UINT32 SecSize = SectorSizes[SecIdx];
    UINT8  GptHdr[92];
    UINTN  ReadLen;
    UINT64 PartLba;
    UINT32 NumParts;
    UINT32 PartEntrySize;
    UINT32 PartIdx;

    if (EFI_ERROR (DmgFile->SetPosition (DmgFile, (UINT64)SecSize))) {
      continue;
    }

    ReadLen = sizeof (GptHdr);
    if (EFI_ERROR (DmgFile->Read (DmgFile, &ReadLen, GptHdr)) || (ReadLen != sizeof (GptHdr))) {
      continue;
    }

    if (CompareMem (GptHdr, "EFI PART", 8U) != 0) {
      continue;
    }

    CopyMem (&PartLba, GptHdr + 72U, sizeof (UINT64));
    CopyMem (&NumParts, GptHdr + 80U, sizeof (UINT32));
    CopyMem (&PartEntrySize, GptHdr + 84U, sizeof (UINT32));
    if ((PartEntrySize < 56U) || (PartEntrySize > 512U) || (NumParts == 0U)) {
      continue;
    }

    if (NumParts > 128U) {
      NumParts = 128U;
    }

    for (PartIdx = 0U; PartIdx < NumParts; PartIdx++) {
      UINT8    Ent[128];
      UINTN    EntReadLen;
      EFI_GUID TypeGuid;
      UINT64   FirstLba;
      UINT64   LastLba;

      if (EFI_ERROR (DmgFile->SetPosition (DmgFile, (PartLba * (UINT64)SecSize) + ((UINT64)PartIdx * PartEntrySize)))) {
        break;
      }

      EntReadLen = (PartEntrySize < sizeof (Ent)) ? PartEntrySize : sizeof (Ent);
      if (EFI_ERROR (DmgFile->Read (DmgFile, &EntReadLen, Ent)) || (EntReadLen < 56U)) {
        break;
      }

      CopyMem (&TypeGuid, Ent, sizeof (EFI_GUID));
      CopyMem (&FirstLba, Ent + 32U, sizeof (UINT64));
      CopyMem (&LastLba, Ent + 40U, sizeof (UINT64));
      if ((FirstLba == 0ULL) || (LastLba < FirstLba)) {
        continue;
      }

      if (CompareGuid (&TypeGuid, &ApfsPartGuid)) {
        PartOffset = FirstLba * (UINT64)SecSize;
        break;
      }

      //
      // Fallback: probe first partition for raw NXSB magic at offset 32.
      //
      if (PartOffset == 0ULL) {
        UINT8  Probe[40];
        UINTN  ProbeLen = sizeof (Probe);
        UINT32 Magic    = 0U;

        if (!EFI_ERROR (DmgFile->SetPosition (DmgFile, FirstLba * (UINT64)SecSize)) &&
            !EFI_ERROR (DmgFile->Read (DmgFile, &ProbeLen, Probe)) && (ProbeLen == sizeof (Probe))) {
          CopyMem (&Magic, Probe + 32U, sizeof (UINT32));
          if (Magic == 0x4253584EU) {
            PartOffset = FirstLba * (UINT64)SecSize;
            break;
          }
        }
      }
    }
  }

  if (PartOffset != 0ULL) {
    AC_DMG_APFS_IO_CTX IoCtx;
    AC_APFS_IO_OPS     IoOps;
    AC_APFS_CONTAINER *Container;

    IoCtx.File         = DmgFile;
    IoCtx.BaseOffset   = PartOffset;
    IoOps.Context      = &IoCtx;
    IoOps.ReadBytes    = AcDmgApfsReadBytes;
    IoOps.AllocatePool = AcDmgApfsAllocPool;
    IoOps.FreePool     = AcDmgApfsFreePool;

    Container = NULL;
    if (!RETURN_ERROR (AcApfsOpenContainer (&IoOps, &Container)) && (Container != NULL)) {
      UINT32 VolCount = 0U;
      UINT32 VolIdx;

      AcApfsGetContainerInfo (Container, NULL, NULL, NULL, &VolCount);
      for (VolIdx = 0U; VolIdx < VolCount; VolIdx++) {
        AC_APFS_VOLUME_INFO VolInfo;

        ZeroMem (&VolInfo, sizeof (VolInfo));
        if (!RETURN_ERROR (AcApfsGetVolumeInfo (Container, VolIdx, &VolInfo)) && VolInfo.HasRootHashBlob) {
          CopyMem (BlobOut, VolInfo.RootHashBlob, AC_APFS_ROOT_HASH_BLOB_SIZE);
          Found = TRUE;
          break;
        }
      }

      AcApfsCloseContainer (Container);
    }
  }

  DmgFile->Close (DmgFile);
  Root->Close (Root);
  return Found;
}

/**
  Load an optional file from an APFS SimpleFileSystem handle.
**/
STATIC
EFI_STATUS
AcLoadApfsFile (IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs, IN CONST CHAR16 *FilePath, OUT VOID **BufferOut,
                OUT UINTN *SizeOut)
{
  EFI_FILE_PROTOCOL *Root;
  EFI_STATUS         Status;

  if ((SimpleFs == NULL) || (FilePath == NULL) || (FilePath[0] == L'\0')) {
    return EFI_NOT_FOUND;
  }

  Root   = NULL;
  Status = SimpleFs->OpenVolume (SimpleFs, &Root);
  if (EFI_ERROR (Status) || (Root == NULL)) {
    return Status;
  }

  Status = AcReadFileFromRoot (Root, FilePath, BufferOut, SizeOut);
  Root->Close (Root);
  return Status;
}

/**
  Dispatch the selected boot entry.
**/
STATIC
VOID
AcExecuteBootEntry (IN EFI_HANDLE ImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir,
                    IN CONST AC_GLOBAL_CONFIG *Config, IN CONST AC_BOOT_ENTRY *Entry)
{
  EFI_INPUT_KEY           Key;
  EFI_FILE_PROTOCOL      *PrebootRoot;
  VOID                   *KernelRaw;
  UINTN                   KernelRawSize;
  VOID                   *TrustCacheRaw;
  UINTN                   TrustCacheRawSize;
  VOID                   *AuxTrustCacheRaw;
  UINTN                   AuxTrustCacheRawSize;
  AC_HANDOFF_TRUST_CACHE *ExtraTrustCaches;
  UINT32                  ExtraTrustCacheCount;
  VOID                   *MonitorRaw;
  UINTN                   MonitorRawSize;
  VOID                   *TcbLaunchRaw;
  UINTN                   TcbLaunchRawSize;
  AC_MACHO_PATCH_SPEC    *PatchSpecs;
  UINT32                  PatchSpecCount;
  AC_MACHO_KEXT_INPUT    *KextInputs;
  UINT32                  KextInputCount;
  AC_HANDOFF_ADT_NODE    *AdtAddNodes;
  AC_HANDOFF_ADT_PROP   **AdtAddProps;
  UINT32                  AdtAddCount;
  VOID                  **AdtFileBufs;
  UINT32                  AdtFileBufCount;
  CONST CHAR8           **AdtDeletes;
  UINT32                  AdtDeleteCount;
  AC_ADT_NVRAM_ENTRY     *NvramAdds;
  UINT32                  NvramAddCount;
  CONST CHAR8           **NvramDeletes;
  UINT32                  NvramDeleteCount;
  CHAR8                   NvramBootArgs[AC_XNU_BOOT_LINE_LENGTH];
  CHAR8                   UuidAscii[40];
  CHAR8                   BootObjectsAscii[AC_MAX_PATH_CHARS];
  CHAR8                   RecoveryDmgUnix[AC_MAX_PATH_CHARS];
  CHAR8                   EffectiveCmdLine[AC_XNU_BOOT_LINE_LENGTH];
  UINT8                   DmgRootHashBlob[AC_APFS_ROOT_HASH_BLOB_SIZE];
  AC_HANDOFF_UEFI_PARAMS  Params;
  EFI_STATUS              Status;
  RETURN_STATUS           HandoffStatus;

  if (Entry == NULL) {
    return;
  }

  if (Entry->Type == AcBootEntryReboot) {
    gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0U, NULL);
    return;
  }

  if ((gST != NULL) && (gST->ConOut != NULL)) {
    gST->ConOut->SetAttribute (gST->ConOut, AC_ATTR_NORMAL);
    gST->ConOut->ClearScreen (gST->ConOut);
  }

  Print (L"A64Core\r\n\r\n");
  Print (L"Booting: %s\r\n", Entry->Name);

  KernelRaw            = NULL;
  KernelRawSize        = 0U;
  TrustCacheRaw        = NULL;
  TrustCacheRawSize    = 0U;
  AuxTrustCacheRaw     = NULL;
  AuxTrustCacheRawSize = 0U;
  ExtraTrustCaches     = NULL;
  ExtraTrustCacheCount = 0U;
  MonitorRaw           = NULL;
  MonitorRawSize       = 0U;
  TcbLaunchRaw         = NULL;
  TcbLaunchRawSize     = 0U;
  PatchSpecs           = NULL;
  PatchSpecCount       = 0U;
  KextInputs           = NULL;
  KextInputCount       = 0U;
  AdtAddNodes          = NULL;
  AdtAddProps          = NULL;
  AdtAddCount          = 0U;
  AdtFileBufs          = NULL;
  AdtFileBufCount      = 0U;
  AdtDeletes           = NULL;
  AdtDeleteCount       = 0U;
  NvramAdds            = NULL;
  NvramAddCount        = 0U;
  NvramDeletes         = NULL;
  NvramDeleteCount     = 0U;
  NvramBootArgs[0]     = '\0';

  if (Entry->SimpleFs == NULL) {
    Print (L"Error: Preboot filesystem handle unavailable.\r\n");
    goto DoneWait;
  }

  Status = Entry->SimpleFs->OpenVolume (Entry->SimpleFs, &PrebootRoot);
  if (EFI_ERROR (Status) || (PrebootRoot == NULL)) {
    Print (L"Error: Failed to open Preboot volume (%r).\r\n", Status);
    goto DoneWait;
  }

  Status = AcReadFileFromRoot (PrebootRoot, Entry->KernelCachePath, &KernelRaw, &KernelRawSize);
  PrebootRoot->Close (PrebootRoot);
  if (EFI_ERROR (Status) || (KernelRaw == NULL) || (KernelRawSize == 0U)) {
    Print (L"Error: Failed to read kernelcache (%r).\r\n", Status);
    goto DoneWait;
  }

  Print (L"Loaded kernelcache: %u bytes\r\n", (UINT32)KernelRawSize);

  if ((Config != NULL) && (Config->Boot.MonitorPath[0] != '\0')) {
    Status = AcLoadEspRelativeFile (DeviceHandle, BaseDir, Config->Boot.MonitorPath, &MonitorRaw, &MonitorRawSize);
    if (!EFI_ERROR (Status) && (MonitorRaw != NULL)) {
      Print (L"Loaded EL2 monitor: %u bytes\r\n", (UINT32)MonitorRawSize);
    }
  }

  if ((Config != NULL) && (Config->Boot.HandoffMode != AcBootHandoffDirect) &&
      (Config->Boot.TcbLaunchPath[0] != '\0')) {
    Status =
      AcLoadEspRelativeFile (DeviceHandle, BaseDir, Config->Boot.TcbLaunchPath, &TcbLaunchRaw, &TcbLaunchRawSize);
    if (!EFI_ERROR (Status) && (TcbLaunchRaw != NULL)) {
      Print (L"Loaded SecureLaunch TCB: %u bytes\r\n", (UINT32)TcbLaunchRawSize);
    } else if (Config->Boot.HandoffMode == AcBootHandoffSlbounce) {
      Print (L"Error: Failed to load SecureLaunch TCB image (%r).\r\n", Status);
      goto DoneWait;
    }
  }

  AsciiSPrint (UuidAscii, sizeof (UuidAscii), "%g", &Entry->VolumeUuid);
  AcUnicodePathToUnixAscii (Entry->BootDirPath, BootObjectsAscii, sizeof (BootObjectsAscii));
  ZeroMem (&Params, sizeof (Params));
  Params.BootUuid         = UuidAscii;
  Params.BootObjectsPath  = (BootObjectsAscii[0] != '\0') ? BootObjectsAscii : NULL;
  Params.TcbLaunchRaw     = TcbLaunchRaw;
  Params.TcbLaunchRawSize = TcbLaunchRawSize;

  if (Entry->Type == AcBootEntryRecovery) {
    Params.OsEnvironment = "recoveryos";

    if ((Entry->TrustCachePath[0] != L'\0') &&
        !EFI_ERROR (AcLoadApfsFile ((Entry->RecoverySimpleFs != NULL) ? Entry->RecoverySimpleFs : Entry->SimpleFs,
                                    Entry->TrustCachePath, &TrustCacheRaw, &TrustCacheRawSize)) &&
        (TrustCacheRaw != NULL) && (TrustCacheRawSize > 0U)) {
      Params.TrustCacheRaw     = TrustCacheRaw;
      Params.TrustCacheRawSize = TrustCacheRawSize;
      Print (L"Loaded BaseSystem TrustCache: %u bytes\r\n", (UINT32)TrustCacheRawSize);
    }

    if ((Entry->AuxTrustCachePath[0] != L'\0') &&
        !EFI_ERROR (
          AcLoadApfsFile (Entry->SimpleFs, Entry->AuxTrustCachePath, &AuxTrustCacheRaw, &AuxTrustCacheRawSize)) &&
        (AuxTrustCacheRaw != NULL) && (AuxTrustCacheRawSize > 0U)) {
      Params.AuxTrustCacheRaw     = AuxTrustCacheRaw;
      Params.AuxTrustCacheRawSize = AuxTrustCacheRawSize;
      Print (L"Loaded Static TrustCache: %u bytes\r\n", (UINT32)AuxTrustCacheRawSize);
    }

    if (Entry->RecoveryDmgPath[0] != L'\0') {
      if (AcExtractDmgRootHashBlob ((Entry->RecoverySimpleFs != NULL) ? Entry->RecoverySimpleFs : Entry->SimpleFs,
                                    Entry->RecoveryDmgPath, DmgRootHashBlob)) {
        Params.SecureBootHashName = "base-system-volume-auth-blob";
        Params.SecureBootHashBlob = DmgRootHashBlob;
        Params.SecureBootHashSize = AC_APFS_ROOT_HASH_BLOB_SIZE;
        Print (L"Extracted BaseSystem root-hash blob (208 bytes)\r\n");
      }
    }
  } else {
    if ((Entry->TrustCachePath[0] != L'\0') &&
        !EFI_ERROR (AcLoadApfsFile (Entry->SimpleFs, Entry->TrustCachePath, &TrustCacheRaw, &TrustCacheRawSize)) &&
        (TrustCacheRaw != NULL) && (TrustCacheRawSize > 0U)) {
      Params.TrustCacheRaw     = TrustCacheRaw;
      Params.TrustCacheRawSize = TrustCacheRawSize;
      Print (L"Loaded Static TrustCache: %u bytes\r\n", (UINT32)TrustCacheRawSize);
    }

    if (Entry->HasRootHashBlob) {
      Params.SecureBootHashName = "system-volume-auth-blob";
      Params.SecureBootHashBlob = Entry->RootHashBlob;
      Params.SecureBootHashSize = AC_APFS_ROOT_HASH_BLOB_SIZE;
      Print (L"Attached System root-hash blob (208 bytes)\r\n");
    }
  }

  if (Config != NULL) {
    if (Config->Boot.HandoffMode == AcBootHandoffDirect) {
      Params.Mode = AcHandoffModeDirect;
    } else if (Config->Boot.HandoffMode == AcBootHandoffSlbounce) {
      Params.Mode = AcHandoffModeSlbounce;
    } else {
      Params.Mode = AcHandoffModeAuto;
    }

    if ((Config->Nvram.AddCount > 0U) && (Config->Nvram.Adds != NULL)) {
      UINT32 Idx;

      for (Idx = 0U; Idx < Config->Nvram.AddCount; Idx++) {
        CONST AC_NVRAM_ENTRY *EntryVar = &Config->Nvram.Adds[Idx];

        if ((AsciiStrCmp (EntryVar->Name, "boot-args") == 0) && (EntryVar->Data != NULL) && (EntryVar->Size > 0U)) {
          UINT32 CopyLen = EntryVar->Size;

          if (EntryVar->IsString && (EntryVar->Data[CopyLen - 1U] == 0U)) {
            CopyLen--;
          }

          if (CopyLen >= sizeof (NvramBootArgs)) {
            CopyLen = (UINT32)(sizeof (NvramBootArgs) - 1U);
          }

          CopyMem (NvramBootArgs, EntryVar->Data, CopyLen);
          NvramBootArgs[CopyLen] = '\0';
        }
      }

      if (NvramBootArgs[0] != '\0') {
        Params.CommandLine = NvramBootArgs;
      }
    }

    if ((Entry->Type == AcBootEntryRecovery) && (Entry->RecoveryDmgPath[0] != L'\0')) {
      CONST CHAR8 *BaseArgs = (Params.CommandLine != NULL) ? Params.CommandLine : "";
      if ((AsciiStrStr (BaseArgs, "root-dmg=") == NULL) && (AsciiStrStr (BaseArgs, "auth-root-dmg=") == NULL) &&
          (AsciiStrStr (BaseArgs, "rp=") == NULL) && (AsciiStrStr (BaseArgs, "rd=") == NULL)) {
        AcUnicodePathToUnixAscii (Entry->RecoveryDmgPath, RecoveryDmgUnix, sizeof (RecoveryDmgUnix));
        if (BaseArgs[0] != '\0') {
          AsciiSPrint (EffectiveCmdLine, sizeof (EffectiveCmdLine), "%a root-dmg=file://%a", BaseArgs, RecoveryDmgUnix);
        } else {
          AsciiSPrint (EffectiveCmdLine, sizeof (EffectiveCmdLine), "root-dmg=file://%a", RecoveryDmgUnix);
        }

        Params.CommandLine = EffectiveCmdLine;
      }
    }

    Params.VideoOverride              = Config->Video.Override;
    Params.VideoOverrideInfo.BaseAddr = Config->Video.BaseAddress;
    Params.VideoOverrideInfo.Width    = (UINT64)Config->Video.Width;
    Params.VideoOverrideInfo.Height   = (UINT64)Config->Video.Height;
    Params.VideoOverrideInfo.RowBytes = (UINT64)Config->Video.RowBytes;
    Params.VideoRotation              = Config->Video.Rotation;
    Params.VideoScale                 = Config->Video.Scale;

    Params.Platform.Model                  = Config->Platform.Model;
    Params.Platform.Compatible             = Config->Platform.Compatible;
    Params.Platform.ArmIoCompatible        = Config->Platform.ArmIoCompatible;
    Params.Platform.TargetType             = Config->Platform.TargetType;
    Params.Platform.ProductName            = Config->Platform.ProductName;
    Params.Platform.ProductDescription     = Config->Platform.ProductDescription;
    Params.Platform.SerialNumber           = Config->Platform.SerialNumber;
    Params.Platform.MlbSerialNumber        = Config->Platform.MlbSerialNumber;
    Params.Platform.PlatformUuid           = Config->Platform.PlatformUuid;
    Params.Platform.HasChipId              = Config->Platform.HasChipId;
    Params.Platform.ChipId                 = Config->Platform.ChipId;
    Params.Platform.HasUniqueChipId        = Config->Platform.HasUniqueChipId;
    Params.Platform.UniqueChipId           = Config->Platform.UniqueChipId;
    Params.Platform.HasBoardId             = Config->Platform.HasBoardId;
    Params.Platform.BoardId                = Config->Platform.BoardId;
    Params.Platform.HasChipRevision        = Config->Platform.HasChipRevision;
    Params.Platform.ChipRevision           = Config->Platform.ChipRevision;
    Params.Platform.HasSecurityDomain      = Config->Platform.HasSecurityDomain;
    Params.Platform.SecurityDomain         = Config->Platform.SecurityDomain;
    Params.Platform.HasChipEpoch           = Config->Platform.HasChipEpoch;
    Params.Platform.ChipEpoch              = Config->Platform.ChipEpoch;
    Params.Platform.HasProductionStatus    = Config->Platform.HasProductionStatus;
    Params.Platform.ProductionStatus       = Config->Platform.ProductionStatus;
    Params.Platform.HasSecurityMode        = Config->Platform.HasSecurityMode;
    Params.Platform.SecurityMode           = Config->Platform.SecurityMode;
    Params.Platform.HasMixNMatchPrevention = Config->Platform.HasMixNMatchPrevention;
    Params.Platform.MixNMatchPrevention    = Config->Platform.MixNMatchPrevention;
    Params.Platform.HasInternalUseOnly     = Config->Platform.HasInternalUseOnly;
    Params.Platform.InternalUseOnly        = Config->Platform.InternalUseOnly;
    Params.Platform.HasEngineeringUseOnly  = Config->Platform.HasEngineeringUseOnly;
    Params.Platform.EngineeringUseOnly     = Config->Platform.EngineeringUseOnly;
    Params.Platform.HasResearchEnabled     = Config->Platform.HasResearchEnabled;
    Params.Platform.ResearchEnabled        = Config->Platform.ResearchEnabled;
    Params.Platform.FirmwareVersion        = Config->Platform.FirmwareVersion;
    Params.Platform.IBootBuildVariant      = Config->Platform.IBootBuildVariant;
    Params.Platform.HasDebugEnabled        = TRUE;
    Params.Platform.DebugEnabled           = Config->Platform.DebugEnabled;
    Params.Platform.CryptoHashMethod       = Config->Platform.CryptoHashMethod;
    Params.Platform.HasUdidVersion         = Config->Platform.HasUdidVersion;
    Params.Platform.UdidVersion            = Config->Platform.UdidVersion;

    if ((Config->Kernel.PatchCount > 0U) && (Config->Kernel.Patches != NULL)) {
      PatchSpecs = (AC_MACHO_PATCH_SPEC *)AllocateZeroPool (Config->Kernel.PatchCount * sizeof (AC_MACHO_PATCH_SPEC));
      if (PatchSpecs != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Kernel.PatchCount; Idx++) {
          CONST AC_KERNEL_PATCH_ENTRY *Src = &Config->Kernel.Patches[Idx];
          AC_MACHO_PATCH_SPEC         *Dst;

          if (!Src->Enabled) {
            continue;
          }

          Dst                  = &PatchSpecs[PatchSpecCount++];
          Dst->Identifier      = Src->Identifier;
          Dst->Arch            = Src->Arch;
          Dst->Base            = Src->Base;
          Dst->MinKernel       = Src->MinKernel;
          Dst->MaxKernel       = Src->MaxKernel;
          Dst->Find            = Src->Find;
          Dst->FindSize        = Src->FindSize;
          Dst->Mask            = Src->Mask;
          Dst->MaskSize        = Src->MaskSize;
          Dst->Replace         = Src->Replace;
          Dst->ReplaceSize     = Src->ReplaceSize;
          Dst->ReplaceMask     = Src->ReplaceMask;
          Dst->ReplaceMaskSize = Src->ReplaceMaskSize;
          Dst->Count           = Src->Count;
          Dst->Limit           = Src->Limit;
          Dst->Skip            = Src->Skip;
        }

        Params.KernelPatchCount = PatchSpecCount;
        Params.KernelPatches    = PatchSpecs;
      }
    }

    if ((Config->Kernel.AddCount > 0U) && (Config->Kernel.Adds != NULL)) {
      KextInputs = (AC_MACHO_KEXT_INPUT *)AllocateZeroPool (Config->Kernel.AddCount * sizeof (AC_MACHO_KEXT_INPUT));
      if (KextInputs != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Kernel.AddCount; Idx++) {
          CONST AC_KERNEL_ADD_ENTRY *Src = &Config->Kernel.Adds[Idx];
          CHAR8                      RelPath[AC_MAX_PATH_CHARS];
          VOID                      *PlistBuf;
          UINTN                      PlistSz;
          VOID                      *ExecBuf;
          UINTN                      ExecSz;
          AC_MACHO_KEXT_INPUT       *Dst;

          if (!Src->Enabled || (Src->BundlePath[0] == '\0')) {
            continue;
          }

          if ((Src->Arch[0] != '\0') && (AsciiStrCmp (Src->Arch, "Any") != 0) &&
              (AsciiStrCmp (Src->Arch, "arm64") != 0) && (AsciiStrCmp (Src->Arch, "arm64e") != 0)) {
            continue;
          }

          PlistBuf = NULL;
          PlistSz  = 0U;
          AsciiSPrint (RelPath, sizeof (RelPath), "Kexts/%a/%a", Src->BundlePath, Src->PlistPath);
          Status = AcLoadEspRelativeFile (DeviceHandle, BaseDir, RelPath, &PlistBuf, &PlistSz);
          if (EFI_ERROR (Status) || (PlistBuf == NULL) || (PlistSz == 0U)) {
            Print (L"Warning: Failed to load kext plist %a (%r)\r\n", RelPath, Status);
            continue;
          }

          ExecBuf = NULL;
          ExecSz  = 0U;
          if (Src->ExecutablePath[0] != '\0') {
            AsciiSPrint (RelPath, sizeof (RelPath), "Kexts/%a/%a", Src->BundlePath, Src->ExecutablePath);
            Status = AcLoadEspRelativeFile (DeviceHandle, BaseDir, RelPath, &ExecBuf, &ExecSz);
            if (EFI_ERROR (Status) || (ExecBuf == NULL) || (ExecSz == 0U)) {
              Print (L"Warning: Failed to load kext binary %a (%r)\r\n", RelPath, Status);
              FreePool (PlistBuf);
              continue;
            }
          }

          Dst                = &KextInputs[KextInputCount++];
          Dst->BundlePath    = Src->BundlePath;
          Dst->ExecutableRel = Src->ExecutablePath;
          Dst->PlistData     = PlistBuf;
          Dst->PlistSize     = PlistSz;
          Dst->MachoData     = ExecBuf;
          Dst->MachoSize     = ExecSz;
          Dst->MinKernel     = Src->MinKernel;
          Dst->MaxKernel     = Src->MaxKernel;
          Print (L"Loaded kext: %a (%u B)\r\n", Src->BundlePath, (UINT32)ExecSz);
        }

        Params.KernelAddCount = KextInputCount;
        Params.KernelAdds     = KextInputs;
      }
    }

    if ((Config->Kernel.TrustCacheCount > 0U) && (Config->Kernel.TrustCaches != NULL)) {
      ExtraTrustCaches =
        (AC_HANDOFF_TRUST_CACHE *)AllocateZeroPool (Config->Kernel.TrustCacheCount * sizeof (AC_HANDOFF_TRUST_CACHE));
      if (ExtraTrustCaches != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Kernel.TrustCacheCount; Idx++) {
          CONST AC_KERNEL_TRUST_CACHE_ENTRY *SrcTc = &Config->Kernel.TrustCaches[Idx];
          VOID                              *TcBuf;
          UINTN                              TcSz;

          if (!SrcTc->Enabled || (SrcTc->Path[0] == '\0')) {
            continue;
          }

          TcBuf  = NULL;
          TcSz   = 0U;
          Status = AcLoadEspRelativeFile (DeviceHandle, BaseDir, SrcTc->Path, &TcBuf, &TcSz);
          if (EFI_ERROR (Status) || (TcBuf == NULL) || (TcSz == 0U)) {
            Print (L"Warning: Failed to load trust cache %a (%r)\r\n", SrcTc->Path, Status);
            if (TcBuf != NULL) {
              FreePool (TcBuf);
            }
            continue;
          }

          ExtraTrustCaches[ExtraTrustCacheCount].Data = TcBuf;
          ExtraTrustCaches[ExtraTrustCacheCount].Size = TcSz;
          ExtraTrustCacheCount++;
          Print (L"Loaded extra TrustCache: %a (%u B)\r\n", SrcTc->Path, (UINT32)TcSz);
        }

        Params.ExtraTrustCacheCount = ExtraTrustCacheCount;
        Params.ExtraTrustCaches     = ExtraTrustCaches;
      }
    }

    Params.TranslateGxfToHvc   = Config->Kernel.Quirks.TranslateGxfToHvc;
    Params.AllowKernelVfsMount = Config->Kernel.Quirks.AllowKernelVfsMount;
    Params.DisableAksSepWait   = Config->Kernel.Quirks.DisableAksSepWait;
    Params.EnableUserPatchHook = Config->Kernel.Quirks.EnableUserPatchHook;

    if (((Config->Adt.AddCount > 0U) && (Config->Adt.Adds != NULL)) ||
        ((Config->Adt.FileCount > 0U) && (Config->Adt.Files != NULL))) {
      UINT32 TotalAdtNodes = Config->Adt.AddCount + Config->Adt.FileCount;

      AdtAddNodes = (AC_HANDOFF_ADT_NODE *)AllocateZeroPool (TotalAdtNodes * sizeof (AC_HANDOFF_ADT_NODE));
      AdtAddProps = (AC_HANDOFF_ADT_PROP **)AllocateZeroPool (TotalAdtNodes * sizeof (AC_HANDOFF_ADT_PROP *));
      if (Config->Adt.FileCount > 0U) {
        AdtFileBufs = (VOID **)AllocateZeroPool (Config->Adt.FileCount * sizeof (VOID *));
      }

      if ((AdtAddNodes != NULL) && (AdtAddProps != NULL)) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Adt.AddCount; Idx++) {
          CONST AC_ADT_OVERLAY_NODE *SrcNode = &Config->Adt.Adds[Idx];
          AC_HANDOFF_ADT_NODE       *DstNode = &AdtAddNodes[AdtAddCount];

          DstNode->Path          = SrcNode->Path;
          DstNode->PropertyCount = SrcNode->PropertyCount;
          if ((SrcNode->PropertyCount > 0U) && (SrcNode->Properties != NULL)) {
            AC_HANDOFF_ADT_PROP *Props =
              (AC_HANDOFF_ADT_PROP *)AllocateZeroPool (SrcNode->PropertyCount * sizeof (AC_HANDOFF_ADT_PROP));
            if (Props != NULL) {
              UINT32 PIdx;

              for (PIdx = 0U; PIdx < SrcNode->PropertyCount; PIdx++) {
                Props[PIdx].Name = SrcNode->Properties[PIdx].Name;
                Props[PIdx].Data = SrcNode->Properties[PIdx].Data;
                Props[PIdx].Size = SrcNode->Properties[PIdx].Size;
              }

              AdtAddProps[AdtAddCount] = Props;
              DstNode->Properties      = Props;
            } else {
              DstNode->PropertyCount = 0U;
            }
          }

          AdtAddCount++;
        }

        if ((Config->Adt.FileCount > 0U) && (Config->Adt.Files != NULL) && (AdtFileBufs != NULL)) {
          for (Idx = 0U; Idx < Config->Adt.FileCount; Idx++) {
            CONST AC_ADT_FILE_ENTRY *SrcFile = &Config->Adt.Files[Idx];
            VOID                    *FileBuf;
            UINTN                    FileSz;
            AC_HANDOFF_ADT_PROP     *Prop;
            AC_HANDOFF_ADT_NODE     *DstNode;

            if (!SrcFile->Enabled || (SrcFile->Path[0] == '\0') || (SrcFile->Property[0] == '\0') ||
                (SrcFile->File[0] == '\0')) {
              continue;
            }

            FileBuf = NULL;
            FileSz  = 0U;
            Status  = AcLoadEspRelativeFile (DeviceHandle, BaseDir, SrcFile->File, &FileBuf, &FileSz);
            if (EFI_ERROR (Status) || (FileBuf == NULL) || (FileSz == 0U) || (FileSz > MAX_UINT32)) {
              Print (L"Warning: Failed to load ADT file %a (%r)\r\n", SrcFile->File, Status);
              if (FileBuf != NULL) {
                FreePool (FileBuf);
              }
              continue;
            }

            Prop = (AC_HANDOFF_ADT_PROP *)AllocateZeroPool (sizeof (AC_HANDOFF_ADT_PROP));
            if (Prop == NULL) {
              FreePool (FileBuf);
              continue;
            }

            Prop->Name                     = SrcFile->Property;
            Prop->Data                     = FileBuf;
            Prop->Size                     = (UINT32)FileSz;
            AdtFileBufs[AdtFileBufCount++] = FileBuf;

            DstNode                  = &AdtAddNodes[AdtAddCount];
            DstNode->Path            = SrcFile->Path;
            DstNode->PropertyCount   = 1U;
            DstNode->Properties      = Prop;
            AdtAddProps[AdtAddCount] = Prop;
            AdtAddCount++;
            Print (L"Loaded ADT file: %a -> %a:%a (%u B)\r\n", SrcFile->File, SrcFile->Path, SrcFile->Property,
                   (UINT32)FileSz);
          }
        }

        Params.AdtAddCount = AdtAddCount;
        Params.AdtAdds     = AdtAddNodes;
      }
    }

    if ((Config->Adt.DeleteCount > 0U) && (Config->Adt.Deletes != NULL)) {
      AdtDeletes = (CONST CHAR8 **)AllocateZeroPool (Config->Adt.DeleteCount * sizeof (CONST CHAR8 *));
      if (AdtDeletes != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Adt.DeleteCount; Idx++) {
          AdtDeletes[Idx] = Config->Adt.Deletes[Idx];
        }

        AdtDeleteCount        = Config->Adt.DeleteCount;
        Params.AdtDeleteCount = AdtDeleteCount;
        Params.AdtDeletes     = AdtDeletes;
      }
    }

    if ((Config->Nvram.AddCount > 0U) && (Config->Nvram.Adds != NULL)) {
      NvramAdds = (AC_ADT_NVRAM_ENTRY *)AllocateZeroPool (Config->Nvram.AddCount * sizeof (AC_ADT_NVRAM_ENTRY));
      if (NvramAdds != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Nvram.AddCount; Idx++) {
          NvramAdds[Idx].Name     = Config->Nvram.Adds[Idx].Name;
          NvramAdds[Idx].Data     = Config->Nvram.Adds[Idx].Data;
          NvramAdds[Idx].Size     = Config->Nvram.Adds[Idx].Size;
          NvramAdds[Idx].IsString = Config->Nvram.Adds[Idx].IsString;
        }

        NvramAddCount        = Config->Nvram.AddCount;
        Params.NvramAddCount = NvramAddCount;
        Params.NvramAdds     = NvramAdds;
      }
    }

    if ((Config->Nvram.DeleteCount > 0U) && (Config->Nvram.Deletes != NULL)) {
      NvramDeletes = (CONST CHAR8 **)AllocateZeroPool (Config->Nvram.DeleteCount * sizeof (CONST CHAR8 *));
      if (NvramDeletes != NULL) {
        UINT32 Idx;

        for (Idx = 0U; Idx < Config->Nvram.DeleteCount; Idx++) {
          NvramDeletes[Idx] = Config->Nvram.Deletes[Idx];
        }

        NvramDeleteCount        = Config->Nvram.DeleteCount;
        Params.NvramDeleteCount = NvramDeleteCount;
        Params.NvramDeletes     = NvramDeletes;
      }
    }

    if (Config->Debug.UsbDebug.Enabled && (Config->Debug.UsbDebug.ControllerBase != 0ULL)) {
      Params.UsbDebug.Enabled        = TRUE;
      Params.UsbDebug.ControllerBase = Config->Debug.UsbDebug.ControllerBase;
      Params.UsbDebug.WrapperBase    = Config->Debug.UsbDebug.WrapperBase;
      Params.UsbDebug.SmmuBase       = Config->Debug.UsbDebug.SmmuBase;
      Params.UsbDebug.Irq            = Config->Debug.UsbDebug.Irq;
      Params.UsbDebug.StreamId       = Config->Debug.UsbDebug.StreamId;
      Params.UsbDebug.Flags =
        Config->Debug.UsbDebug.Flags | (Config->Debug.UsbDebug.WaitOnBoot ? AC_MONITOR_USBDBG_FLAG_WAIT_ON_BOOT : 0U);
      if ((Config->Debug.UsbDebug.InitOpCount > 0U) && (Config->Debug.UsbDebug.InitOps != NULL)) {
        STATIC_ASSERT (sizeof (AC_DEBUG_MMIO_OP) == sizeof (AC_MONITOR_MMIO_OP), "debug mmio op layout mismatch");
        Params.UsbDebug.InitOpCount = Config->Debug.UsbDebug.InitOpCount;
        Params.UsbDebug.InitOps     = (CONST AC_MONITOR_MMIO_OP *)Config->Debug.UsbDebug.InitOps;
      }
    }
  }

  Print (L"Handing off...\r\n");
  HandoffStatus = AcHandoffBootUefi (ImageHandle, KernelRaw, KernelRawSize, MonitorRaw, MonitorRawSize, &Params);
  Print (L"\r\nHandoff failed (0x%lx). Press any key to return.\r\n", (UINT64)HandoffStatus);

DoneWait:
  if (NvramDeletes != NULL) {
    FreePool (NvramDeletes);
  }
  if (NvramAdds != NULL) {
    FreePool (NvramAdds);
  }
  if (AdtDeletes != NULL) {
    FreePool (AdtDeletes);
  }
  if (AdtFileBufs != NULL) {
    UINT32 Idx;
    for (Idx = 0U; Idx < AdtFileBufCount; Idx++) {
      if (AdtFileBufs[Idx] != NULL) {
        FreePool (AdtFileBufs[Idx]);
      }
    }
    FreePool (AdtFileBufs);
  }
  if (AdtAddProps != NULL) {
    UINT32 Idx;
    for (Idx = 0U; Idx < AdtAddCount; Idx++) {
      if (AdtAddProps[Idx] != NULL) {
        FreePool (AdtAddProps[Idx]);
      }
    }
    FreePool (AdtAddProps);
  }
  if (AdtAddNodes != NULL) {
    FreePool (AdtAddNodes);
  }
  if (KextInputs != NULL) {
    UINT32 Idx;
    for (Idx = 0U; Idx < KextInputCount; Idx++) {
      if (KextInputs[Idx].PlistData != NULL) {
        FreePool ((VOID *)KextInputs[Idx].PlistData);
      }
      if (KextInputs[Idx].MachoData != NULL) {
        FreePool ((VOID *)KextInputs[Idx].MachoData);
      }
    }
    FreePool (KextInputs);
  }
  if (PatchSpecs != NULL) {
    FreePool (PatchSpecs);
  }
  if (TcbLaunchRaw != NULL) {
    FreePool (TcbLaunchRaw);
  }

  if (MonitorRaw != NULL) {
    FreePool (MonitorRaw);
  }

  if (ExtraTrustCaches != NULL) {
    UINT32 Idx;
    for (Idx = 0U; Idx < ExtraTrustCacheCount; Idx++) {
      if (ExtraTrustCaches[Idx].Data != NULL) {
        FreePool ((VOID *)ExtraTrustCaches[Idx].Data);
      }
    }
    FreePool (ExtraTrustCaches);
  }

  if (AuxTrustCacheRaw != NULL) {
    FreePool (AuxTrustCacheRaw);
  }

  if (TrustCacheRaw != NULL) {
    FreePool (TrustCacheRaw);
  }

  if (KernelRaw != NULL) {
    FreePool (KernelRaw);
  }

  AcReadKey (&Key);
}

/**
  Run the interactive A64Core boot menu loop.
**/
VOID
AcRunBootMenu (IN EFI_HANDLE ImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir,
               IN CONST AC_GLOBAL_CONFIG *Config, IN CONST AC_BOOT_ENTRY_LIST *List)
{
  UINTN         Selected;
  EFI_INPUT_KEY Key;
  UINTN         NumberChoice;

  if ((List == NULL) || (List->Count == 0U)) {
    return;
  }

  Selected = 0U;

  for (;;) {
    AcDrawBootMenu (List, Selected);

    if (EFI_ERROR (AcReadKey (&Key))) {
      return;
    }

    if (Key.ScanCode == SCAN_UP) {
      Selected = (Selected == 0U) ? (List->Count - 1U) : (Selected - 1U);
      continue;
    }

    if (Key.ScanCode == SCAN_DOWN) {
      Selected = (Selected + 1U) % List->Count;
      continue;
    }

    if ((Key.UnicodeChar == CHAR_CARRIAGE_RETURN) || (Key.UnicodeChar == CHAR_LINEFEED)) {
      AcExecuteBootEntry (ImageHandle, DeviceHandle, BaseDir, Config, &List->Entries[Selected]);
      continue;
    }

    if ((Key.UnicodeChar >= L'1') && (Key.UnicodeChar <= L'9')) {
      NumberChoice = (UINTN)(Key.UnicodeChar - L'1');
      if (NumberChoice < List->Count) {
        Selected = NumberChoice;
        AcExecuteBootEntry (ImageHandle, DeviceHandle, BaseDir, Config, &List->Entries[Selected]);
      }
    }
  }
}
