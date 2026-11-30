/** @file
  Internal structures, binary helpers, and synthesis module declarations for AcAdtLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_ADT_INTERNAL_H_
#define AC_ADT_INTERNAL_H_

#include <Library/AcAdtLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#define ADT_MAX_DEPTH     64U
#define ADT_PROP_LEN_MASK 0x7FFFFFFFU
#define ADT_NODE_HDR_SIZE 8U
#define ADT_PROP_HDR_SIZE (AC_ADT_PROP_NAME_MAX + 4U)

#define ADT_GIC_PHANDLE 1U
#define ADT_AIC_PHANDLE 2U
#define ADT_SMP_PHANDLE 3U

/* Standard ARM GIC 3-cell interrupt specifier constants (type, num, flags). */
#define ADT_GIC_SPI 0U
#define ADT_GIC_PPI 1U

#define ADT_IRQ_TYPE_EDGE_RISING  1U
#define ADT_IRQ_TYPE_EDGE_FALLING 2U
#define ADT_IRQ_TYPE_LEVEL_HIGH   4U
#define ADT_IRQ_TYPE_LEVEL_LOW    8U

typedef struct AC_ADT_PROP_T {
  struct AC_ADT_PROP_T *Next;
  CHAR8                 Name[AC_ADT_PROP_NAME_MAX];
  UINT32                Size;
  UINT8                *Value;
} AC_ADT_PROP;

struct AC_ADT_NODE_T {
  AC_ADT_PROP          *PropHead;
  AC_ADT_PROP          *PropTail;
  UINT32                PropCount;
  struct AC_ADT_NODE_T *ChildHead;
  struct AC_ADT_NODE_T *ChildTail;
  UINT32                ChildCount;
  struct AC_ADT_NODE_T *NextSibling;
};

struct AC_ADT_TREE_T {
  AC_ADT_MEM_OPS MemOps;
  AC_ADT_NODE   *Root;
};

STATIC
inline UINT32
AdtReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline VOID
AdtWriteLe32 (OUT UINT8 *Ptr, IN UINT32 Value)
{
  Ptr[0] = (UINT8)(Value & 0xFFU);
  Ptr[1] = (UINT8)((Value >> 8) & 0xFFU);
  Ptr[2] = (UINT8)((Value >> 16) & 0xFFU);
  Ptr[3] = (UINT8)((Value >> 24) & 0xFFU);
}

STATIC
inline VOID
AdtWriteLe64 (OUT UINT8 *Ptr, IN UINT64 Value)
{
  AdtWriteLe32 (Ptr, (UINT32)(Value & 0xFFFFFFFFULL));
  AdtWriteLe32 (Ptr + 4U, (UINT32)(Value >> 32));
}

STATIC
inline UINTN
AdtAlign4 (IN UINTN Value)
{
  return (Value + 3U) & ~(UINTN)3U;
}

/**
  Allocate a zero-initialized buffer using the tree's memory operations.
**/
VOID *AdtAllocZero (IN CONST AC_ADT_MEM_OPS *MemOps, IN UINTN Size);

/**
  Allocate an empty node without properties.
**/
AC_ADT_NODE *AdtCreateEmptyNode (IN CONST AC_ADT_MEM_OPS *MemOps);

/**
  Append a child node to Parent's child list.
**/
VOID AdtAppendChild (IN OUT AC_ADT_NODE *Parent, IN AC_ADT_NODE *Child);

/**
  Recursively free a node and all of its properties and descendants.
**/
VOID AdtFreeNodeRecursive (IN CONST AC_ADT_MEM_OPS *MemOps, IN AC_ADT_NODE *Node);

/**
  Format "<Prefix><DecimalIndex>" into Dst (e.g. "/cpus/cpu" + 3 -> "/cpus/cpu3").
**/
VOID AdtFormatIndexedPath (OUT CHAR8 Dst[64], IN CONST CHAR8 *Prefix, IN UINT32 Index);

/**
  Encode an ACPI GSIV and trigger/polarity flags into an ARM GIC 3-cell specifier (12 bytes).
**/
VOID AdtEncodeGicInterrupt3 (OUT UINT8 Out[12], IN UINT32 Gsiv, IN UINT32 AcpiFlags);

/**
  Populate root, /defaults, /options, /product, /chosen, and /psci nodes.
**/
RETURN_STATUS
AdtPopulatePlatform (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                     IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

/**
  Populate /cpus and /cpus/cpu0..N from MADT GICC + PPTT topology.
**/
RETURN_STATUS
AdtPopulateCpus (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                 IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

/**
  Compute the /arm-io parent base address (SocBase) covering all ACPI MMIO and virtual MMIO windows.
**/
UINT64 AdtComputeArmIoBase (IN CONST AC_ACPI_PLATFORM_INFO *Acpi, IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

/**
  Populate /arm-io root bus (ranges {0, SocBase, Span}), GIC, Generic Timer, UART,
  and virtual MMIO platform stubs when an EL2 monitor aperture is active.
**/
RETURN_STATUS
AdtPopulateArmIoCore (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                      IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

/**
  Populate /arm-io/pcie<N> host bridges, enumerated PCIe child devices, and ACPI platform devices.
**/
RETURN_STATUS
AdtPopulatePcieAndDevices (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                           IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

#endif // AC_ADT_INTERNAL_H_
