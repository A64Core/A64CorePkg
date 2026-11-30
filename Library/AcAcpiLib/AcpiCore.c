/** @file
  ACPI RSDP validation, checksum verification, and XSDT / RSDT table lookup.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcpiFormat.h"

/**
  Validate an ACPI byte checksum (sum of all bytes modulo 256 must be zero).
**/
BOOLEAN
EFIAPI
AcAcpiValidateChecksum (IN CONST VOID *Data, IN UINTN Length)
{
  CONST UINT8 *Bytes;
  UINT8        Sum;
  UINTN        Idx;

  if ((Data == NULL) || (Length == 0U)) {
    return FALSE;
  }

  Bytes = (CONST UINT8 *)Data;
  Sum   = 0U;
  for (Idx = 0U; Idx < Length; Idx++) {
    Sum = (UINT8)(Sum + Bytes[Idx]);
  }

  return (Sum == 0U);
}

/**
  Validate an ACPI RSDP and return its root SDT pointer and entry width (8 for XSDT, 4 for RSDT).
**/
STATIC
RETURN_STATUS
AcpiResolveRootSdt (IN CONST UINT8 *Rsdp, OUT CONST UINT8 **RootSdtOut, OUT UINT32 *RootLenOut,
                    OUT UINTN *EntryWidthOut)
{
  STATIC CONST UINT8 RsdpSig[8] = {'R', 'S', 'D', ' ', 'P', 'T', 'R', ' '};
  UINT8              Revision;
  UINT32             RsdpLen;
  UINT64             RootAddr;
  UINT32             ExpectedSig;
  CONST UINT8       *RootSdt;
  UINT32             RootLen;

  if (Rsdp == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  if (CompareMem (Rsdp, RsdpSig, sizeof (RsdpSig)) != 0) {
    return RETURN_INVALID_PARAMETER;
  }

  if (!AcAcpiValidateChecksum (Rsdp, ACPI_RSDP_V1_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Revision = Rsdp[15];
  if (Revision >= 2U) {
    RsdpLen = AcpiReadLe32 (Rsdp + 20U);
    if ((RsdpLen < ACPI_RSDP_V2_SIZE) || !AcAcpiValidateChecksum (Rsdp, RsdpLen)) {
      return RETURN_INVALID_PARAMETER;
    }

    RootAddr = AcpiReadLe64 (Rsdp + 24U);
    if (RootAddr != 0ULL) {
      ExpectedSig    = ACPI_SIG_XSDT;
      *EntryWidthOut = 8U;
    } else {
      RootAddr       = (UINT64)AcpiReadLe32 (Rsdp + 16U);
      ExpectedSig    = ACPI_SIG_RSDT;
      *EntryWidthOut = 4U;
    }
  } else {
    RootAddr       = (UINT64)AcpiReadLe32 (Rsdp + 16U);
    ExpectedSig    = ACPI_SIG_RSDT;
    *EntryWidthOut = 4U;
  }

  if (RootAddr == 0ULL) {
    return RETURN_INVALID_PARAMETER;
  }

  RootSdt = (CONST UINT8 *)(UINTN)RootAddr;
  if (AcpiReadLe32 (RootSdt) != ExpectedSig) {
    return RETURN_INVALID_PARAMETER;
  }

  RootLen = AcpiReadLe32 (RootSdt + 4U);
  if ((RootLen < ACPI_SDT_HEADER_SIZE) || !AcAcpiValidateChecksum (RootSdt, RootLen)) {
    return RETURN_INVALID_PARAMETER;
  }

  *RootSdtOut = RootSdt;
  *RootLenOut = RootLen;
  return RETURN_SUCCESS;
}

/**
  Locate the Index-th ACPI SDT table matching a 4-byte signature from an RSDP
  (via XSDT or RSDT) and verify its header length and checksum.
**/
RETURN_STATUS
EFIAPI
AcAcpiFindTableByIndex (IN CONST VOID *Rsdp, IN UINT32 Signature, IN UINT32 Index, OUT CONST VOID **TableOut,
                        OUT UINT32 *LengthOut OPTIONAL)
{
  RETURN_STATUS Status;
  CONST UINT8  *RootSdt;
  UINT32        RootLen;
  UINTN         EntryWidth;
  UINTN         EntryCount;
  UINTN         Idx;
  UINT32        MatchCount;
  CONST UINT8  *EntryPtr;
  UINT64        TableAddr;
  CONST UINT8  *Table;
  UINT32        TableLen;

  if ((Rsdp == NULL) || (TableOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcpiResolveRootSdt ((CONST UINT8 *)Rsdp, &RootSdt, &RootLen, &EntryWidth);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  MatchCount = 0U;
  EntryCount = (UINTN)(RootLen - ACPI_SDT_HEADER_SIZE) / EntryWidth;
  for (Idx = 0U; Idx < EntryCount; Idx++) {
    EntryPtr  = RootSdt + ACPI_SDT_HEADER_SIZE + (Idx * EntryWidth);
    TableAddr = (EntryWidth == 8U) ? AcpiReadLe64 (EntryPtr) : (UINT64)AcpiReadLe32 (EntryPtr);
    if (TableAddr == 0ULL) {
      continue;
    }

    Table = (CONST UINT8 *)(UINTN)TableAddr;
    if (AcpiReadLe32 (Table) != Signature) {
      continue;
    }

    if (MatchCount < Index) {
      MatchCount++;
      continue;
    }

    TableLen = AcpiReadLe32 (Table + 4U);
    if ((TableLen < ACPI_SDT_HEADER_SIZE) || !AcAcpiValidateChecksum (Table, TableLen)) {
      return RETURN_INVALID_PARAMETER;
    }

    *TableOut = Table;
    if (LengthOut != NULL) {
      *LengthOut = TableLen;
    }

    return RETURN_SUCCESS;
  }

  return RETURN_NOT_FOUND;
}

/**
  Locate an ACPI SDT table by 4-byte signature from an RSDP (via XSDT or RSDT)
  and verify its header length and checksum.
**/
RETURN_STATUS
EFIAPI
AcAcpiFindTable (IN CONST VOID *Rsdp, IN UINT32 Signature, OUT CONST VOID **TableOut, OUT UINT32 *LengthOut OPTIONAL)
{
  return AcAcpiFindTableByIndex (Rsdp, Signature, 0U, TableOut, LengthOut);
}
