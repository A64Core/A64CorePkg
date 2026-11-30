/** @file
  Internal declarations for AcConfigurationLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_PLIST_INTERNAL_H_
#define AC_PLIST_INTERNAL_H_

#include <Library/AcConfigurationLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#define AC_PLIST_MAX_DEPTH 32U

VOID *AcConfigAllocZero (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN UINTN Size);

VOID AcConfigFreeBuf (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN VOID *Buffer);

#endif // AC_PLIST_INTERNAL_H_
