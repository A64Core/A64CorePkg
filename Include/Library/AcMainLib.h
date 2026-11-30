/** @file
  Main entry library for the A64Core UEFI bootloader.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_MAIN_LIB_H_
#define AC_MAIN_LIB_H_

#include <Uefi.h>

/**
  Execute the main A64Core bootloader flow.

  @param[in] ImageHandle  Firmware allocated handle for the EFI image.
  @param[in] SystemTable  Pointer to the EFI System Table.

  @retval EFI_SUCCESS     Execution completed normally.
  @retval Other           Fatal initialization error.
**/
EFI_STATUS
EFIAPI
AcMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable);

#endif // AC_MAIN_LIB_H_
