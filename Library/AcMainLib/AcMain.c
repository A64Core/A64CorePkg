/** @file
  Main bootloader orchestration entry for AcMainLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcMainInternal.h"

/**
  Execute the main A64Core bootloader flow.
**/
EFI_STATUS
EFIAPI
AcMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL *LoadedImage;
  EFI_HANDLE                 DeviceHandle;
  CHAR16                     BaseDir[AC_MAX_PATH_CHARS];
  AC_GLOBAL_CONFIG           Config;
  AC_BOOT_ENTRY_LIST        *BootEntries;

  (VOID) SystemTable;

  //
  // Disable the UEFI 5-minute boot watchdog while interacting in the boot menu.
  //
  gBS->SetWatchdogTimer (0U, 0ULL, 0U, NULL);

  LoadedImage  = NULL;
  DeviceHandle = NULL;
  Status       = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
  if (!EFI_ERROR (Status) && (LoadedImage != NULL)) {
    DeviceHandle = LoadedImage->DeviceHandle;
  }

  AcGetBaseDirectory (LoadedImage, BaseDir, AC_MAX_PATH_CHARS);

  AcLoadConfiguration (ImageHandle, BaseDir, &Config);

  AcLoadAndConnectDrivers (ImageHandle, DeviceHandle, BaseDir, &Config);

  BootEntries = AllocateZeroPool (sizeof (AC_BOOT_ENTRY_LIST));
  if (BootEntries == NULL) {
    AcConfigFree (&Config);
    return EFI_OUT_OF_RESOURCES;
  }

  AcScanBootEntries (BootEntries);

  AcRunBootMenu (ImageHandle, DeviceHandle, BaseDir, &Config, BootEntries);

  FreePool (BootEntries);
  AcConfigFree (&Config);
  return EFI_SUCCESS;
}
