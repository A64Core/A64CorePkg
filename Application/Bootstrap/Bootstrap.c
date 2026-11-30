/** @file
  A64Core UEFI Bootstrap (BOOTAA64.EFI) that locates and starts \EFI\AC\A64Core.efi.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

#define AC_CORE_IMAGE_PATH L"\\EFI\\AC\\A64Core.efi"

/**
  Check whether FilePath exists on the filesystem handle DeviceHandle.
**/
STATIC
BOOLEAN
BootstrapFileExists (IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *FilePath)
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  EFI_FILE_PROTOCOL               *Root;
  EFI_FILE_PROTOCOL               *File;

  if ((DeviceHandle == NULL) || (FilePath == NULL)) {
    return FALSE;
  }

  SimpleFs = NULL;
  Status   = gBS->HandleProtocol (DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&SimpleFs);
  if (EFI_ERROR (Status) || (SimpleFs == NULL)) {
    return FALSE;
  }

  Root   = NULL;
  Status = SimpleFs->OpenVolume (SimpleFs, &Root);
  if (EFI_ERROR (Status) || (Root == NULL)) {
    return FALSE;
  }

  File   = NULL;
  Status = Root->Open (Root, &File, (CHAR16 *)FilePath, EFI_FILE_MODE_READ, 0ULL);
  if (!EFI_ERROR (Status) && (File != NULL)) {
    File->Close (File);
    Root->Close (Root);
    return TRUE;
  }

  Root->Close (Root);
  return FALSE;
}

/**
  Load and start \EFI\AC\A64Core.efi from DeviceHandle.
**/
STATIC
EFI_STATUS
BootstrapStartFromHandle (IN EFI_HANDLE ParentImageHandle, IN EFI_HANDLE DeviceHandle)
{
  EFI_STATUS                Status;
  EFI_DEVICE_PATH_PROTOCOL *TargetPath;
  EFI_HANDLE                TargetHandle;

  if (!BootstrapFileExists (DeviceHandle, AC_CORE_IMAGE_PATH)) {
    return EFI_NOT_FOUND;
  }

  TargetPath = FileDevicePath (DeviceHandle, AC_CORE_IMAGE_PATH);
  if (TargetPath == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  TargetHandle = NULL;
  Status       = gBS->LoadImage (FALSE, ParentImageHandle, TargetPath, NULL, 0U, &TargetHandle);
  FreePool (TargetPath);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->StartImage (TargetHandle, NULL, NULL);
  if (EFI_ERROR (Status)) {
    gBS->UnloadImage (TargetHandle);
  }

  return Status;
}

/**
  Entry point for A64Core Bootstrap (deployed as EFI/BOOT/BOOTAA64.EFI).
**/
EFI_STATUS
EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL *LoadedImage;
  EFI_HANDLE                 BootDeviceHandle;
  EFI_HANDLE                *FsHandles;
  UINTN                      FsHandleCount;
  UINTN                      Idx;
  EFI_INPUT_KEY              Key;
  UINTN                      EventIndex;

  (VOID) SystemTable;

  gBS->SetWatchdogTimer (0U, 0ULL, 0U, NULL);

  BootDeviceHandle = NULL;
  LoadedImage      = NULL;
  Status           = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
  if (!EFI_ERROR (Status) && (LoadedImage != NULL)) {
    BootDeviceHandle = LoadedImage->DeviceHandle;
  }

  //
  // 1. Prefer \EFI\AC\A64Core.efi on the same filesystem that booted Bootstrap.
  //
  if (BootDeviceHandle != NULL) {
    Status = BootstrapStartFromHandle (ImageHandle, BootDeviceHandle);
    if (!EFI_ERROR (Status)) {
      return EFI_SUCCESS;
    }
  } else {
    Status = EFI_NOT_FOUND;
  }

  //
  // 2. Fallback: scan all mounted EFI Simple File System handles for \EFI\AC\A64Core.efi.
  //
  FsHandles     = NULL;
  FsHandleCount = 0U;
  if (!EFI_ERROR (
        gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &FsHandleCount, &FsHandles)) &&
      (FsHandles != NULL)) {
    for (Idx = 0U; Idx < FsHandleCount; Idx++) {
      if (FsHandles[Idx] == BootDeviceHandle) {
        continue;
      }

      Status = BootstrapStartFromHandle (ImageHandle, FsHandles[Idx]);
      if (!EFI_ERROR (Status)) {
        FreePool (FsHandles);
        return EFI_SUCCESS;
      }
    }

    FreePool (FsHandles);
  }

  Print (L"A64Core Bootstrap: failed to start %s (%r).\r\n", AC_CORE_IMAGE_PATH, Status);
  Print (L"Press any key to exit.\r\n");

  if ((gST != NULL) && (gST->ConIn != NULL)) {
    while (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key) == EFI_NOT_READY) {
      gBS->WaitForEvent (1U, &gST->ConIn->WaitForKey, &EventIndex);
    }
  }

  return Status;
}
