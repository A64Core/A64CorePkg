/** @file
  UEFI driver loading and controller connection based on config.plist UEFI section.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcMainInternal.h"

/**
  Load and start a single UEFI driver from DeviceHandle using CandidatePath.
**/
STATIC
EFI_STATUS
AcTryLoadDriver (IN EFI_HANDLE ParentImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *CandidatePath,
                 IN CONST CHAR8 *Arguments OPTIONAL)
{
  EFI_STATUS                 Status;
  EFI_DEVICE_PATH_PROTOCOL  *DriverPath;
  EFI_HANDLE                 DriverHandle;
  EFI_LOADED_IMAGE_PROTOCOL *LoadedDriver;
  CHAR16                    *ArgsUnicode;
  UINTN                      ArgsChars;

  DriverPath = FileDevicePath (DeviceHandle, CandidatePath);
  if (DriverPath == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  DriverHandle = NULL;
  Status       = gBS->LoadImage (FALSE, ParentImageHandle, DriverPath, NULL, 0U, &DriverHandle);
  FreePool (DriverPath);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ArgsUnicode = NULL;
  if ((Arguments != NULL) && (Arguments[0] != '\0')) {
    ArgsChars   = AsciiStrLen (Arguments) + 1U;
    ArgsUnicode = AllocateZeroPool (ArgsChars * sizeof (CHAR16));
    if (ArgsUnicode != NULL) {
      AcUtf8ToUnicodeBuf (Arguments, ArgsUnicode, ArgsChars);
      Status = gBS->HandleProtocol (DriverHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedDriver);
      if (!EFI_ERROR (Status) && (LoadedDriver != NULL)) {
        LoadedDriver->LoadOptions     = ArgsUnicode;
        LoadedDriver->LoadOptionsSize = (UINT32)(ArgsChars * sizeof (CHAR16));
      }
    }
  }

  Status = gBS->StartImage (DriverHandle, NULL, NULL);
  if (EFI_ERROR (Status)) {
    if (ArgsUnicode != NULL) {
      FreePool (ArgsUnicode);
    }

    gBS->UnloadImage (DriverHandle);
    return Status;
  }

  return EFI_SUCCESS;
}

/**
  Recursively connect all controllers so newly loaded filesystem drivers bind.
**/
STATIC
VOID
AcConnectAllControllers (VOID)
{
  EFI_STATUS  Status;
  UINTN       HandleCount;
  EFI_HANDLE *Handles;
  UINTN       Index;

  HandleCount = 0U;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (AllHandles, NULL, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status) || (Handles == NULL)) {
    return;
  }

  for (Index = 0U; Index < HandleCount; Index++) {
    gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
  }

  FreePool (Handles);
}

/**
  Load all enabled UEFI drivers configured under UEFI.Drivers and optionally
  connect controllers.
**/
VOID
AcLoadAndConnectDrivers (IN EFI_HANDLE ImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir,
                         IN CONST AC_GLOBAL_CONFIG *Config)
{
  UINT32     Idx;
  CHAR16     DriverRel[AC_MAX_PATH_CHARS];
  CHAR16     Candidate[AC_MAX_PATH_CHARS];
  UINTN      CharIdx;
  EFI_STATUS Status;

  if ((Config == NULL) || (DeviceHandle == NULL)) {
    return;
  }

  for (Idx = 0U; Idx < Config->Uefi.DriverCount; Idx++) {
    if (!Config->Uefi.Drivers[Idx].Enabled || (Config->Uefi.Drivers[Idx].Path[0] == '\0')) {
      continue;
    }

    AcUtf8ToUnicodeBuf (Config->Uefi.Drivers[Idx].Path, DriverRel, AC_MAX_PATH_CHARS);
    for (CharIdx = 0U; DriverRel[CharIdx] != L'\0'; CharIdx++) {
      if (DriverRel[CharIdx] == L'/') {
        DriverRel[CharIdx] = L'\\';
      }
    }

    //
    // Absolute path in config: load directly.
    //
    if (DriverRel[0] == L'\\') {
      AcTryLoadDriver (ImageHandle, DeviceHandle, DriverRel, Config->Uefi.Drivers[Idx].Arguments);
      continue;
    }

    //
    // Relative path: try <BaseDir>\Drivers\<Path>, then <BaseDir>\<Path>.
    //
    if ((BaseDir != NULL) && (StrCmp (BaseDir, L"\\") != 0)) {
      UnicodeSPrint (Candidate, sizeof (Candidate), L"%s\\Drivers\\%s", BaseDir, DriverRel);
    } else {
      UnicodeSPrint (Candidate, sizeof (Candidate), L"\\Drivers\\%s", DriverRel);
    }

    Status = AcTryLoadDriver (ImageHandle, DeviceHandle, Candidate, Config->Uefi.Drivers[Idx].Arguments);
    if (!EFI_ERROR (Status)) {
      continue;
    }

    if ((BaseDir != NULL) && (StrCmp (BaseDir, L"\\") != 0)) {
      UnicodeSPrint (Candidate, sizeof (Candidate), L"%s\\%s", BaseDir, DriverRel);
    } else {
      UnicodeSPrint (Candidate, sizeof (Candidate), L"\\%s", DriverRel);
    }

    AcTryLoadDriver (ImageHandle, DeviceHandle, Candidate, Config->Uefi.Drivers[Idx].Arguments);
  }

  if (Config->Uefi.ConnectDrivers) {
    AcConnectAllControllers ();
  }
}
