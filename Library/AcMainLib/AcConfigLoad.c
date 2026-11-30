/** @file
  Configuration loading helpers for AcMainLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcMainInternal.h"

STATIC
VOID *EFIAPI
AcMainAllocPool (IN VOID *Context, IN UINTN AllocationSize)
{
  (VOID) Context;
  return AllocatePool (AllocationSize);
}

STATIC
VOID EFIAPI
AcMainFreePool (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    FreePool (Buffer);
  }
}

/**
  Convert a UTF-8 string into a CHAR16 buffer (BMP subset).
**/
VOID
AcUtf8ToUnicodeBuf (IN CONST CHAR8 *Src, OUT CHAR16 *Dst, IN UINTN DstChars)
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
  while ((*Ptr != 0U) && ((OutIdx + 1U) < DstChars)) {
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
  Extract the parent directory path of the currently executing A64Core.efi image.
**/
EFI_STATUS
AcGetBaseDirectory (IN EFI_LOADED_IMAGE_PROTOCOL *LoadedImage, OUT CHAR16 *BaseDir, IN UINTN BaseDirChars)
{
  CHAR16 *PathStr;
  UINTN   Len;
  UINTN   Idx;
  UINTN   LastSlash;

  if ((BaseDir == NULL) || (BaseDirChars < 2U)) {
    return EFI_INVALID_PARAMETER;
  }

  BaseDir[0] = L'\\';
  BaseDir[1] = L'\0';

  if ((LoadedImage == NULL) || (LoadedImage->FilePath == NULL)) {
    return EFI_SUCCESS;
  }

  PathStr = ConvertDevicePathToText (LoadedImage->FilePath, TRUE, FALSE);
  if (PathStr == NULL) {
    return EFI_SUCCESS;
  }

  Len       = StrLen (PathStr);
  LastSlash = 0U;
  for (Idx = 0U; Idx < Len; Idx++) {
    if (PathStr[Idx] == L'/') {
      PathStr[Idx] = L'\\';
    }

    if (PathStr[Idx] == L'\\') {
      LastSlash = Idx;
    }
  }

  if ((LastSlash == 0U) && (PathStr[0] != L'\\')) {
    FreePool (PathStr);
    return EFI_SUCCESS;
  }

  if (LastSlash == 0U) {
    BaseDir[0] = L'\\';
    BaseDir[1] = L'\0';
  } else {
    if (LastSlash >= BaseDirChars) {
      LastSlash = BaseDirChars - 1U;
    }

    CopyMem (BaseDir, PathStr, LastSlash * sizeof (CHAR16));
    BaseDir[LastSlash] = L'\0';
  }

  FreePool (PathStr);
  return EFI_SUCCESS;
}

/**
  Read an entire file from an opened EFI_FILE_PROTOCOL root directory.
**/
EFI_STATUS
AcReadFileFromRoot (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *FilePath, OUT VOID **Buffer, OUT UINTN *BufferSize)
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL *File;
  UINTN              InfoSize;
  EFI_FILE_INFO     *FileInfo;
  UINTN              FileSize;
  VOID              *Data;

  if ((RootDir == NULL) || (FilePath == NULL) || (Buffer == NULL) || (BufferSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Buffer     = NULL;
  *BufferSize = 0U;

  File   = NULL;
  Status = RootDir->Open (RootDir, &File, (CHAR16 *)FilePath, EFI_FILE_MODE_READ, 0ULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  InfoSize = 0U;
  FileInfo = NULL;
  Status   = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    File->Close (File);
    return EFI_ERROR (Status) ? Status : EFI_DEVICE_ERROR;
  }

  FileInfo = AllocatePool (InfoSize);
  if (FileInfo == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, FileInfo);
  if (EFI_ERROR (Status)) {
    FreePool (FileInfo);
    File->Close (File);
    return Status;
  }

  if ((FileInfo->FileSize == 0ULL) || (FileInfo->FileSize > (2ULL * 1024ULL * 1024ULL * 1024ULL))) {
    FreePool (FileInfo);
    File->Close (File);
    return EFI_UNSUPPORTED;
  }

  FileSize = (UINTN)FileInfo->FileSize;
  FreePool (FileInfo);

  Data = AllocatePool (FileSize);
  if (Data == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = File->Read (File, &FileSize, Data);
  File->Close (File);
  if (EFI_ERROR (Status)) {
    FreePool (Data);
    return Status;
  }

  *Buffer     = Data;
  *BufferSize = FileSize;
  return EFI_SUCCESS;
}

/**
  Load and parse config.plist from the boot filesystem.
  Falls back to default configuration if config.plist is missing.
**/
EFI_STATUS
AcLoadConfiguration (IN EFI_HANDLE ImageHandle, IN CONST CHAR16 *BaseDir, OUT AC_GLOBAL_CONFIG *Config)
{
  EFI_STATUS                       Status;
  RETURN_STATUS                    ParseStatus;
  AC_CONFIG_MEM_OPS                MemOps;
  EFI_LOADED_IMAGE_PROTOCOL       *LoadedImage;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  EFI_FILE_PROTOCOL               *RootDir;
  CHAR16                           Candidate[AC_MAX_PATH_CHARS];
  VOID                            *XmlBuf;
  UINTN                            XmlSize;

  MemOps.Context      = NULL;
  MemOps.AllocatePool = AcMainAllocPool;
  MemOps.FreePool     = AcMainFreePool;

  AcConfigInitDefaults (&MemOps, Config);

  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
  if (EFI_ERROR (Status) || (LoadedImage == NULL) || (LoadedImage->DeviceHandle == NULL)) {
    return EFI_SUCCESS;
  }

  Status = gBS->HandleProtocol (LoadedImage->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&SimpleFs);
  if (EFI_ERROR (Status) || (SimpleFs == NULL)) {
    return EFI_SUCCESS;
  }

  RootDir = NULL;
  Status  = SimpleFs->OpenVolume (SimpleFs, &RootDir);
  if (EFI_ERROR (Status) || (RootDir == NULL)) {
    return EFI_SUCCESS;
  }

  XmlBuf  = NULL;
  XmlSize = 0U;

  //
  // Try <BaseDir>\config.plist first, then \config.plist.
  //
  if ((BaseDir != NULL) && (StrCmp (BaseDir, L"\\") != 0)) {
    UnicodeSPrint (Candidate, sizeof (Candidate), L"%s\\config.plist", BaseDir);
    Status = AcReadFileFromRoot (RootDir, Candidate, &XmlBuf, &XmlSize);
  } else {
    Status = EFI_NOT_FOUND;
  }

  if (EFI_ERROR (Status)) {
    Status = AcReadFileFromRoot (RootDir, L"\\config.plist", &XmlBuf, &XmlSize);
  }

  RootDir->Close (RootDir);

  if (EFI_ERROR (Status) || (XmlBuf == NULL)) {
    return EFI_SUCCESS;
  }

  ParseStatus = AcConfigParse (&MemOps, XmlBuf, XmlSize, Config);
  FreePool (XmlBuf);
  if (RETURN_ERROR (ParseStatus)) {
    AcConfigInitDefaults (&MemOps, Config);
    return (EFI_STATUS)ParseStatus;
  }

  return EFI_SUCCESS;
}
