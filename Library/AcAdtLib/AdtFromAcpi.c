/** @file
  Top-level ACPI-to-ADT synthesis coordinator and shared formatting helpers.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

/**
  Format "<Prefix><DecimalIndex>" into Dst (e.g. "/cpus/cpu" + 3 -> "/cpus/cpu3").
**/
VOID
AdtFormatIndexedPath (OUT CHAR8 Dst[64], IN CONST CHAR8 *Prefix, IN UINT32 Index)
{
  UINTN Pos;
  CHAR8 Digits[12];
  UINTN DigitCount;

  Pos = 0U;
  while ((Prefix[Pos] != '\0') && (Pos < 50U)) {
    Dst[Pos] = Prefix[Pos];
    Pos++;
  }

  DigitCount = 0U;
  do {
    Digits[DigitCount++] = (CHAR8)('0' + (Index % 10U));
    Index /= 10U;
  } while ((Index != 0U) && (DigitCount < sizeof (Digits)));

  while ((DigitCount > 0U) && (Pos < 63U)) {
    Dst[Pos++] = Digits[--DigitCount];
  }

  Dst[Pos] = '\0';
}

/**
  Encode an ACPI GSIV and trigger/polarity flags into an ARM GIC 3-cell specifier (12 bytes).
**/
VOID
AdtEncodeGicInterrupt3 (OUT UINT8 Out[12], IN UINT32 Gsiv, IN UINT32 AcpiFlags)
{
  UINT32  Type;
  UINT32  Num;
  UINT32  Flags;
  BOOLEAN IsEdge;
  BOOLEAN IsLow;

  if (Gsiv >= 32U) {
    Type = ADT_GIC_SPI;
    Num  = Gsiv - 32U;
  } else {
    Type = ADT_GIC_PPI;
    Num  = (Gsiv >= 16U) ? (Gsiv - 16U) : Gsiv;
  }

  IsEdge = ((AcpiFlags & AC_ACPI_IRQ_FLAG_EDGE) != 0U);
  IsLow  = ((AcpiFlags & AC_ACPI_IRQ_FLAG_ACTIVE_LOW) != 0U);

  if (IsEdge) {
    Flags = IsLow ? ADT_IRQ_TYPE_EDGE_FALLING : ADT_IRQ_TYPE_EDGE_RISING;
  } else {
    Flags = IsLow ? ADT_IRQ_TYPE_LEVEL_LOW : ADT_IRQ_TYPE_LEVEL_HIGH;
  }

  AdtWriteLe32 (Out + 0U, Type);
  AdtWriteLe32 (Out + 4U, Num);
  AdtWriteLe32 (Out + 8U, Flags);
}

/**
  Map parsed ARM64 ACPI platform topology and boot context into an ADT tree
  using upsert semantics (preserving unrelated pre-existing nodes).
**/
RETURN_STATUS
EFIAPI
AcAdtPopulateFromAcpi (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                       IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  RETURN_STATUS Status;

  if ((Tree == NULL) || (Tree->Root == NULL) || (Acpi == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AdtPopulatePlatform (Tree, Acpi, BootCtx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AdtPopulateCpus (Tree, Acpi, BootCtx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AdtPopulateArmIoCore (Tree, Acpi, BootCtx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  return AdtPopulatePcieAndDevices (Tree, Acpi, BootCtx);
}
