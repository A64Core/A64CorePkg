/** @file
  A64Core UEFI Bootloader entry point.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>
#include <Library/AcMainLib.h>

/**
  Entry point for the A64Core UEFI application.

  @param[in] ImageHandle  Firmware allocated handle for the EFI image.
  @param[in] SystemTable  Pointer to the EFI System Table.

  @retval EFI_SUCCESS     The application executed successfully.
**/
EFI_STATUS
EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  return AcMain (ImageHandle, SystemTable);
}
