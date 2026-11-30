/** @file
  Read-only EFI_SIMPLE_FILE_SYSTEM_PROTOCOL and EFI_FILE_PROTOCOL implementation
  for AcApfsDxe.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcApfsDxe.h"

/**
  Convert UTF-8 string to UCS-2/UTF-16 CHAR16 buffer (BMP characters).
**/
VOID
AcApfsUtf8ToUnicode (IN CONST CHAR8 *Src, OUT CHAR16 *Dst, IN UINTN DstChars)
{
  UINTN        OutIdx;
  CONST UINT8 *Ptr;
  UINT32       Cp;

  if ((Dst == NULL) || (DstChars == 0U)) {
    return;
  }

  if (Src == NULL) {
    Dst[0] = L'\0';
    return;
  }

  Ptr    = (CONST UINT8 *)Src;
  OutIdx = 0U;

  while ((*Ptr != 0U) && (OutIdx + 1U < DstChars)) {
    if ((*Ptr & 0x80U) == 0U) {
      Cp = *Ptr++;
    } else if (((*Ptr & 0xE0U) == 0xC0U) && ((Ptr[1] & 0xC0U) == 0x80U)) {
      Cp = ((UINT32)(Ptr[0] & 0x1FU) << 6) | (UINT32)(Ptr[1] & 0x3FU);
      Ptr += 2;
    } else if (((*Ptr & 0xF0U) == 0xE0U) && ((Ptr[1] & 0xC0U) == 0x80U) && ((Ptr[2] & 0xC0U) == 0x80U)) {
      Cp = ((UINT32)(Ptr[0] & 0x0FU) << 12) | ((UINT32)(Ptr[1] & 0x3FU) << 6) | (UINT32)(Ptr[2] & 0x3FU);
      Ptr += 3;
    } else {
      Cp = '?';
      Ptr++;
    }

    Dst[OutIdx++] = (Cp <= 0xFFFFU) ? (CHAR16)Cp : L'?';
  }

  Dst[OutIdx] = L'\0';
}

/**
  Convert UCS-2/UTF-16 CHAR16 string to UTF-8 CHAR8 buffer.
**/
VOID
AcApfsUnicodeToUtf8 (IN CONST CHAR16 *Src, OUT CHAR8 *Dst, IN UINTN DstBytes)
{
  UINTN  OutIdx;
  CHAR16 Ch;

  if ((Dst == NULL) || (DstBytes == 0U)) {
    return;
  }

  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }

  OutIdx = 0U;
  while (*Src != L'\0') {
    Ch = *Src++;
    if (Ch < 0x80U) {
      if (OutIdx + 1U >= DstBytes) {
        break;
      }

      Dst[OutIdx++] = (CHAR8)Ch;
    } else if (Ch < 0x800U) {
      if (OutIdx + 2U >= DstBytes) {
        break;
      }

      Dst[OutIdx++] = (CHAR8)(0xC0U | (Ch >> 6));
      Dst[OutIdx++] = (CHAR8)(0x80U | (Ch & 0x3FU));
    } else {
      if (OutIdx + 3U >= DstBytes) {
        break;
      }

      Dst[OutIdx++] = (CHAR8)(0xE0U | (Ch >> 12));
      Dst[OutIdx++] = (CHAR8)(0x80U | ((Ch >> 6) & 0x3FU));
      Dst[OutIdx++] = (CHAR8)(0x80U | (Ch & 0x3FU));
    }
  }

  Dst[OutIdx] = '\0';
}

/**
  Convert APFS nanoseconds since Unix epoch (1970-01-01) to EFI_TIME.
**/
STATIC
VOID
AcApfsNsToEfiTime (IN UINT64 TimeNs, OUT EFI_TIME *EfiTime)
{
  UINT64 TotalSeconds;
  UINT64 SecOfDay;
  INT64  Days;
  INT64  Era;
  UINT64 DayOfEra;
  UINT64 YearOfEra;
  INT64  Year;
  UINT64 DayOfYear;
  UINT64 Mp;
  UINT64 Day;
  UINT64 Month;

  ZeroMem (EfiTime, sizeof (EFI_TIME));
  if (TimeNs == 0ULL) {
    EfiTime->Year  = 1970;
    EfiTime->Month = 1;
    EfiTime->Day   = 1;
    return;
  }

  TotalSeconds        = TimeNs / 1000000000ULL;
  EfiTime->Nanosecond = (UINT32)(TimeNs % 1000000000ULL);
  SecOfDay            = TotalSeconds % 86400ULL;
  Days                = (INT64)(TotalSeconds / 86400ULL) + 719468LL;

  Era       = (Days >= 0 ? Days : Days - 146096LL) / 146097LL;
  DayOfEra  = (UINT64)(Days - Era * 146097LL);
  YearOfEra = (DayOfEra - DayOfEra / 1460ULL + DayOfEra / 36524ULL - DayOfEra / 146096ULL) / 365ULL;
  Year      = (INT64)YearOfEra + Era * 400LL;
  DayOfYear = DayOfEra - (365ULL * YearOfEra + YearOfEra / 4ULL - YearOfEra / 100ULL);
  Mp        = (5ULL * DayOfYear + 2ULL) / 153ULL;
  Day       = DayOfYear - (153ULL * Mp + 2ULL) / 5ULL + 1ULL;
  Month     = Mp + (Mp < 10ULL ? 3ULL : (UINT64)-9LL);
  Year += (Month <= 2ULL) ? 1LL : 0LL;

  EfiTime->Year   = (UINT16)Year;
  EfiTime->Month  = (UINT8)Month;
  EfiTime->Day    = (UINT8)Day;
  EfiTime->Hour   = (UINT8)(SecOfDay / 3600ULL);
  EfiTime->Minute = (UINT8)((SecOfDay % 3600ULL) / 60ULL);
  EfiTime->Second = (UINT8)(SecOfDay % 60ULL);
}

/**
  Populate an EFI_FILE_INFO structure from APFS inode info and Unicode filename.
**/
STATIC
EFI_STATUS
AcApfsFillEfiFileInfo (IN CONST AC_APFS_FILE_INFO *ApfsInfo, IN CONST CHAR16 *Name, IN UINT32 BlockSize,
                       IN OUT UINTN *BufferSize, OUT VOID *Buffer)
{
  UINTN          NameBytes;
  UINTN          RequiredSize;
  EFI_FILE_INFO *Info;
  UINT64         PhysicalSize;

  NameBytes    = (StrLen (Name) + 1U) * sizeof (CHAR16);
  RequiredSize = OFFSET_OF (EFI_FILE_INFO, FileName) + NameBytes;

  if (*BufferSize < RequiredSize) {
    *BufferSize = RequiredSize;
    return EFI_BUFFER_TOO_SMALL;
  }

  Info = (EFI_FILE_INFO *)Buffer;
  ZeroMem (Info, RequiredSize);

  PhysicalSize = ApfsInfo->FileSize;
  if ((BlockSize > 0U) && (PhysicalSize > 0ULL)) {
    PhysicalSize = ((PhysicalSize + BlockSize - 1ULL) / BlockSize) * BlockSize;
  }

  Info->Size         = RequiredSize;
  Info->FileSize     = (ApfsInfo->EntryType == AC_APFS_ENTRY_TYPE_DIR) ? 0ULL : ApfsInfo->FileSize;
  Info->PhysicalSize = (ApfsInfo->EntryType == AC_APFS_ENTRY_TYPE_DIR) ? 0ULL : PhysicalSize;
  Info->Attribute    = EFI_FILE_READ_ONLY;
  if (ApfsInfo->EntryType == AC_APFS_ENTRY_TYPE_DIR) {
    Info->Attribute |= EFI_FILE_DIRECTORY;
  }

  AcApfsNsToEfiTime (ApfsInfo->CreateTimeNs, &Info->CreateTime);
  AcApfsNsToEfiTime (ApfsInfo->AccessTimeNs, &Info->LastAccessTime);
  AcApfsNsToEfiTime (ApfsInfo->ModTimeNs, &Info->ModificationTime);
  CopyMem (Info->FileName, Name, NameBytes);

  *BufferSize = RequiredSize;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileOpen (IN EFI_FILE_PROTOCOL *This, OUT EFI_FILE_PROTOCOL **NewHandle, IN CHAR16 *FileName, IN UINT64 OpenMode,
                IN UINT64 Attributes);

STATIC
EFI_STATUS
EFIAPI
AcApfsFileClose (IN EFI_FILE_PROTOCOL *This)
{
  AC_APFS_DXE_FILE *DxeFile;

  if (This == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);
  FreePool (DxeFile);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileDelete (IN EFI_FILE_PROTOCOL *This)
{
  AcApfsFileClose (This);
  return EFI_WARN_DELETE_FAILURE;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileRead (IN EFI_FILE_PROTOCOL *This, IN OUT UINTN *BufferSize, OUT VOID *Buffer)
{
  AC_APFS_DXE_FILE *DxeFile;
  RETURN_STATUS     ApfsStatus;
  AC_APFS_DIR_ENTRY DirEntry;
  AC_APFS_FILE_INFO ChildInfo;
  CHAR16            ChildName[AC_APFS_MAX_NAME_SIZE];
  EFI_STATUS        Status;

  if ((This == NULL) || (BufferSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if ((*BufferSize > 0U) && (Buffer == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);

  if (DxeFile->FileInfo.EntryType == AC_APFS_ENTRY_TYPE_DIR) {
    ApfsStatus =
      AcApfsReadDirEntryAt (DxeFile->DxeVolume->Volume, DxeFile->FileInfo.InodeId, (UINTN)DxeFile->Position, &DirEntry);
    if (ApfsStatus == RETURN_NOT_FOUND) {
      *BufferSize = 0U;
      return EFI_SUCCESS;
    }

    if (RETURN_ERROR (ApfsStatus)) {
      return (EFI_STATUS)ApfsStatus;
    }

    ZeroMem (&ChildInfo, sizeof (ChildInfo));
    ApfsStatus = AcApfsGetFileInfo (DxeFile->DxeVolume->Volume, DirEntry.FileId, &ChildInfo);
    if (RETURN_ERROR (ApfsStatus)) {
      ChildInfo.InodeId   = DirEntry.FileId;
      ChildInfo.EntryType = DirEntry.EntryType;
    }

    AcApfsUtf8ToUnicode (DirEntry.Name, ChildName, AC_APFS_MAX_NAME_SIZE);
    Status = AcApfsFillEfiFileInfo (&ChildInfo, ChildName, DxeFile->DxeVolume->ContainerBlockSize, BufferSize, Buffer);
    if (!EFI_ERROR (Status)) {
      DxeFile->Position++;
    }

    return Status;
  }

  ApfsStatus = AcApfsReadFile (DxeFile->DxeVolume->Volume, &DxeFile->FileInfo, DxeFile->Position, BufferSize, Buffer);
  if (RETURN_ERROR (ApfsStatus)) {
    return (EFI_STATUS)ApfsStatus;
  }

  DxeFile->Position += *BufferSize;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileWrite (IN EFI_FILE_PROTOCOL *This, IN OUT UINTN *BufferSize, IN VOID *Buffer)
{
  (VOID) This;
  (VOID) BufferSize;
  (VOID) Buffer;
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileGetPosition (IN EFI_FILE_PROTOCOL *This, OUT UINT64 *Position)
{
  AC_APFS_DXE_FILE *DxeFile;

  if ((This == NULL) || (Position == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);
  if (DxeFile->FileInfo.EntryType == AC_APFS_ENTRY_TYPE_DIR) {
    return EFI_UNSUPPORTED;
  }

  *Position = DxeFile->Position;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileSetPosition (IN EFI_FILE_PROTOCOL *This, IN UINT64 Position)
{
  AC_APFS_DXE_FILE *DxeFile;

  if (This == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);
  if (DxeFile->FileInfo.EntryType == AC_APFS_ENTRY_TYPE_DIR) {
    if (Position != 0ULL) {
      return EFI_UNSUPPORTED;
    }

    DxeFile->Position = 0ULL;
    return EFI_SUCCESS;
  }

  if (Position == MAX_UINT64) {
    DxeFile->Position = DxeFile->FileInfo.FileSize;
  } else {
    DxeFile->Position = Position;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileGetInfo (IN EFI_FILE_PROTOCOL *This, IN EFI_GUID *InformationType, IN OUT UINTN *BufferSize, OUT VOID *Buffer)
{
  AC_APFS_DXE_FILE             *DxeFile;
  UINTN                         LabelBytes;
  UINTN                         RequiredSize;
  EFI_FILE_SYSTEM_INFO         *FsInfo;
  EFI_FILE_SYSTEM_VOLUME_LABEL *VolLabel;

  if ((This == NULL) || (InformationType == NULL) || (BufferSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);

  if (CompareGuid (InformationType, &gEfiFileInfoGuid)) {
    return AcApfsFillEfiFileInfo (&DxeFile->FileInfo, DxeFile->Name, DxeFile->DxeVolume->ContainerBlockSize, BufferSize,
                                  Buffer);
  }

  LabelBytes = (StrLen (DxeFile->DxeVolume->VolumeLabel) + 1U) * sizeof (CHAR16);

  if (CompareGuid (InformationType, &gEfiFileSystemInfoGuid)) {
    RequiredSize = OFFSET_OF (EFI_FILE_SYSTEM_INFO, VolumeLabel) + LabelBytes;
    if (*BufferSize < RequiredSize) {
      *BufferSize = RequiredSize;
      return EFI_BUFFER_TOO_SMALL;
    }

    FsInfo = (EFI_FILE_SYSTEM_INFO *)Buffer;
    ZeroMem (FsInfo, RequiredSize);
    FsInfo->Size       = RequiredSize;
    FsInfo->ReadOnly   = TRUE;
    FsInfo->BlockSize  = DxeFile->DxeVolume->ContainerBlockSize;
    FsInfo->VolumeSize = DxeFile->DxeVolume->ContainerBlockCount * (UINT64)DxeFile->DxeVolume->ContainerBlockSize;
    FsInfo->FreeSpace  = 0ULL;
    CopyMem (FsInfo->VolumeLabel, DxeFile->DxeVolume->VolumeLabel, LabelBytes);
    *BufferSize = RequiredSize;
    return EFI_SUCCESS;
  }

  if (CompareGuid (InformationType, &gEfiFileSystemVolumeLabelInfoIdGuid)) {
    RequiredSize = OFFSET_OF (EFI_FILE_SYSTEM_VOLUME_LABEL, VolumeLabel) + LabelBytes;
    if (*BufferSize < RequiredSize) {
      *BufferSize = RequiredSize;
      return EFI_BUFFER_TOO_SMALL;
    }

    VolLabel = (EFI_FILE_SYSTEM_VOLUME_LABEL *)Buffer;
    CopyMem (VolLabel->VolumeLabel, DxeFile->DxeVolume->VolumeLabel, LabelBytes);
    *BufferSize = RequiredSize;
    return EFI_SUCCESS;
  }

  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileSetInfo (IN EFI_FILE_PROTOCOL *This, IN EFI_GUID *InformationType, IN UINTN BufferSize, IN VOID *Buffer)
{
  (VOID) This;
  (VOID) InformationType;
  (VOID) BufferSize;
  (VOID) Buffer;
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileFlush (IN EFI_FILE_PROTOCOL *This)
{
  (VOID) This;
  return EFI_WRITE_PROTECTED;
}

STATIC
AC_APFS_DXE_FILE *
AcApfsAllocFileHandle (IN AC_APFS_DXE_VOLUME *DxeVolume, IN CONST AC_APFS_FILE_INFO *FileInfo, IN CONST CHAR16 *Name)
{
  AC_APFS_DXE_FILE *DxeFile;
  UINTN             NameLen;

  DxeFile = AllocateZeroPool (sizeof (AC_APFS_DXE_FILE));
  if (DxeFile == NULL) {
    return NULL;
  }

  DxeFile->Signature = AC_APFS_FILE_SIGNATURE;
  DxeFile->DxeVolume = DxeVolume;
  DxeFile->Position  = 0ULL;
  CopyMem (&DxeFile->FileInfo, FileInfo, sizeof (AC_APFS_FILE_INFO));

  DxeFile->FileProtocol.Revision    = EFI_FILE_PROTOCOL_REVISION;
  DxeFile->FileProtocol.Open        = AcApfsFileOpen;
  DxeFile->FileProtocol.Close       = AcApfsFileClose;
  DxeFile->FileProtocol.Delete      = AcApfsFileDelete;
  DxeFile->FileProtocol.Read        = AcApfsFileRead;
  DxeFile->FileProtocol.Write       = AcApfsFileWrite;
  DxeFile->FileProtocol.GetPosition = AcApfsFileGetPosition;
  DxeFile->FileProtocol.SetPosition = AcApfsFileSetPosition;
  DxeFile->FileProtocol.GetInfo     = AcApfsFileGetInfo;
  DxeFile->FileProtocol.SetInfo     = AcApfsFileSetInfo;
  DxeFile->FileProtocol.Flush       = AcApfsFileFlush;

  if (Name != NULL) {
    NameLen = StrLen (Name);
    if (NameLen >= AC_APFS_MAX_NAME_SIZE) {
      NameLen = AC_APFS_MAX_NAME_SIZE - 1U;
    }

    CopyMem (DxeFile->Name, Name, NameLen * sizeof (CHAR16));
    DxeFile->Name[NameLen] = L'\0';
  }

  return DxeFile;
}

/**
  Extract the basename component from a UEFI path string.
**/
STATIC
CONST CHAR16 *
AcApfsPathBaseName (IN CONST CHAR16 *Path)
{
  CONST CHAR16 *Last;
  CONST CHAR16 *Ptr;

  Last = Path;
  for (Ptr = Path; *Ptr != L'\0'; Ptr++) {
    if ((*Ptr == L'\\') || (*Ptr == L'/')) {
      if (Ptr[1] != L'\0') {
        Last = Ptr + 1;
      }
    }
  }

  return Last;
}

STATIC
EFI_STATUS
EFIAPI
AcApfsFileOpen (IN EFI_FILE_PROTOCOL *This, OUT EFI_FILE_PROTOCOL **NewHandle, IN CHAR16 *FileName, IN UINT64 OpenMode,
                IN UINT64 Attributes)
{
  AC_APFS_DXE_FILE *DxeFile;
  CHAR8             Utf8Path[512];
  UINT64            TargetInode;
  AC_APFS_FILE_INFO TargetInfo;
  RETURN_STATUS     ApfsStatus;
  AC_APFS_DXE_FILE *Opened;
  CONST CHAR16     *BaseName;

  (VOID) Attributes;

  if ((This == NULL) || (NewHandle == NULL) || (FileName == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if ((OpenMode & (EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE)) != 0ULL) {
    return EFI_WRITE_PROTECTED;
  }

  if ((OpenMode & EFI_FILE_MODE_READ) == 0ULL) {
    return EFI_INVALID_PARAMETER;
  }

  DxeFile = AC_APFS_FILE_FROM_PROTOCOL (This);
  AcApfsUnicodeToUtf8 (FileName, Utf8Path, sizeof (Utf8Path));

  ZeroMem (&TargetInfo, sizeof (TargetInfo));
  ApfsStatus =
    AcApfsResolvePath (DxeFile->DxeVolume->Volume, DxeFile->FileInfo.InodeId, Utf8Path, &TargetInode, &TargetInfo);
  if (RETURN_ERROR (ApfsStatus)) {
    return (EFI_STATUS)ApfsStatus;
  }

  BaseName = AcApfsPathBaseName (FileName);
  if ((BaseName[0] == L'\\') || (BaseName[0] == L'/')) {
    BaseName = L"";
  }

  Opened = AcApfsAllocFileHandle (DxeFile->DxeVolume, &TargetInfo, BaseName);
  if (Opened == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *NewHandle = &Opened->FileProtocol;
  return EFI_SUCCESS;
}

/**
  Open the root directory of an APFS volume via EFI_SIMPLE_FILE_SYSTEM_PROTOCOL.
**/
EFI_STATUS
EFIAPI
AcApfsSimpleFsOpenVolume (IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, OUT EFI_FILE_PROTOCOL **Root)
{
  AC_APFS_DXE_VOLUME *DxeVolume;
  AC_APFS_FILE_INFO   RootInfo;
  RETURN_STATUS       ApfsStatus;
  AC_APFS_DXE_FILE   *RootFile;

  if ((This == NULL) || (Root == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  DxeVolume = AC_APFS_VOLUME_FROM_SIMPLE_FS (This);
  ZeroMem (&RootInfo, sizeof (RootInfo));

  ApfsStatus = AcApfsGetFileInfo (DxeVolume->Volume, AC_APFS_ROOT_DIR_INO, &RootInfo);
  if (RETURN_ERROR (ApfsStatus)) {
    RootInfo.InodeId   = AC_APFS_ROOT_DIR_INO;
    RootInfo.ParentId  = AC_APFS_ROOT_DIR_INO;
    RootInfo.EntryType = AC_APFS_ENTRY_TYPE_DIR;
  }

  RootFile = AcApfsAllocFileHandle (DxeVolume, &RootInfo, L"");
  if (RootFile == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *Root = &RootFile->FileProtocol;
  return EFI_SUCCESS;
}
