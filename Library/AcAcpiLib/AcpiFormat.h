/** @file
  Internal ACPI 6.x constants and byte-safe readers for AcAcpiLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_ACPI_FORMAT_H_
#define AC_ACPI_FORMAT_H_

#include <Library/AcAcpiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#define ACPI_SDT_HEADER_SIZE 36U
#define ACPI_RSDP_V1_SIZE    20U
#define ACPI_RSDP_V2_SIZE    36U

#define ACPI_SIG_XSDT AC_ACPI_SIG ('X', 'S', 'D', 'T')
#define ACPI_SIG_RSDT AC_ACPI_SIG ('R', 'S', 'D', 'T')

#define ACPI_MADT_HEADER_SIZE 44U
#define ACPI_MADT_TYPE_GICC   0x0BU
#define ACPI_MADT_TYPE_GICD   0x0CU
#define ACPI_MADT_TYPE_GICR   0x0EU
#define ACPI_MADT_TYPE_ITS    0x0FU

#define ACPI_GTDT_MIN_SIZE    96U
#define ACPI_GTDT_REV3_SIZE   104U
#define ACPI_SPCR_MIN_SIZE    80U
#define ACPI_DBG2_HEADER_SIZE 44U
#define ACPI_DBG2_DEV_MIN     22U
#define ACPI_DBG2_PORT_SERIAL 0x8000U
#define ACPI_MCFG_HEADER_SIZE 44U
#define ACPI_MCFG_ENTRY_SIZE  16U

#define ACPI_PPTT_TYPE_PROCESSOR 0U
#define ACPI_PPTT_TYPE_CACHE     1U
#define ACPI_PPTT_PROC_MIN_SIZE  20U
#define ACPI_PPTT_CACHE_MIN_SIZE 24U

#define ACPI_PPTT_FLAG_PACKAGE       0x00000001U
#define ACPI_PPTT_FLAG_ACPI_ID_VALID 0x00000002U
#define ACPI_PPTT_FLAG_LEAF          0x00000008U

#define ACPI_PPTT_CACHE_SIZE_VALID 0x00000001U
#define ACPI_PPTT_CACHE_TYPE_VALID 0x00000010U
#define ACPI_PPTT_CACHE_LINE_VALID 0x00000040U

#define ACPI_IORT_HEADER_SIZE   48U
#define ACPI_IORT_NODE_HDR_SIZE 16U
#define ACPI_IORT_ID_MAP_SIZE   20U
#define ACPI_IORT_TYPE_ITS_GRP  0U
#define ACPI_IORT_TYPE_ROOT_CPX 2U
#define ACPI_IORT_RC_MIN_SIZE   32U
#define ACPI_IORT_ITS_MIN_SIZE  24U

STATIC
inline UINT16
AcpiReadLe16 (IN CONST UINT8 *Ptr)
{
  return (UINT16)((UINT16)Ptr[0] | ((UINT16)Ptr[1] << 8));
}

STATIC
inline UINT32
AcpiReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline UINT64
AcpiReadLe64 (IN CONST UINT8 *Ptr)
{
  return ((UINT64)AcpiReadLe32 (Ptr)) | (((UINT64)AcpiReadLe32 (Ptr + 4U)) << 32);
}

#endif // AC_ACPI_FORMAT_H_
