/** @file
  Apple Device Tree (ADT) DOM editor, binary codec, and ACPI-to-ADT mapper.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_ADT_LIB_H_
#define AC_ADT_LIB_H_

#include <Base.h>
#include <Library/AcAcpiLib.h>

#define AC_ADT_PROP_NAME_MAX 32U
#define AC_ADT_MAX_PCI_BARS  6U

#define AC_ADT_PCI_BAR_FLAG_IO       (1U << 0)
#define AC_ADT_PCI_BAR_FLAG_64BIT    (1U << 1)
#define AC_ADT_PCI_BAR_FLAG_PREFETCH (1U << 2)

typedef VOID *(EFIAPI *AC_ADT_ALLOC_FN) (IN VOID *Context, IN UINTN Size);
typedef VOID (EFIAPI *AC_ADT_FREE_FN) (IN VOID *Context, IN VOID *Buffer);

typedef struct {
  VOID           *Context;
  AC_ADT_ALLOC_FN Alloc;
  AC_ADT_FREE_FN  Free;
} AC_ADT_MEM_OPS;

typedef struct AC_ADT_TREE_T AC_ADT_TREE;
typedef struct AC_ADT_NODE_T AC_ADT_NODE;

typedef struct {
  UINT8  BarIndex;
  UINT32 Flags;
  UINT64 BaseAddress;
  UINT64 Length;
} AC_ADT_PCI_BAR;

typedef struct {
  UINT16         Segment;
  UINT8          Bus;
  UINT8          Device;
  UINT8          Function;
  UINT16         VendorId;
  UINT16         DeviceId;
  UINT8          RevisionId;
  UINT8          ProgIf;
  UINT8          SubClass;
  UINT8          BaseClass;
  UINT8          HeaderType;
  UINT16         SubsystemVendorId;
  UINT16         SubsystemId;
  UINT8          InterruptLine;
  UINT8          InterruptPin;
  BOOLEAN        HasMsi;
  BOOLEAN        HasMsix;
  UINT32         BarCount;
  AC_ADT_PCI_BAR Bars[AC_ADT_MAX_PCI_BARS];
} AC_ADT_PCI_DEVICE;

typedef struct {
  CONST CHAR8 *Model;
  CONST CHAR8 *Compatible;
  CONST CHAR8 *ArmIoCompatible;
  CONST CHAR8 *TargetType;
  CONST CHAR8 *ProductName;
  CONST CHAR8 *ProductDescription;
  CONST CHAR8 *SerialNumber;
  CONST CHAR8 *MlbSerialNumber;
  CONST CHAR8 *PlatformUuid;
  BOOLEAN      HasChipId;
  UINT32       ChipId;
  BOOLEAN      HasUniqueChipId;
  UINT64       UniqueChipId;
  BOOLEAN      HasBoardId;
  UINT32       BoardId;
  BOOLEAN      HasChipRevision;
  UINT32       ChipRevision;
  BOOLEAN      HasSecurityDomain;
  UINT32       SecurityDomain;
  BOOLEAN      HasChipEpoch;
  UINT32       ChipEpoch;
  BOOLEAN      HasProductionStatus;
  BOOLEAN      ProductionStatus;
  BOOLEAN      HasSecurityMode;
  BOOLEAN      SecurityMode;
  BOOLEAN      HasMixNMatchPrevention;
  BOOLEAN      MixNMatchPrevention;
  BOOLEAN      HasInternalUseOnly;
  BOOLEAN      InternalUseOnly;
  BOOLEAN      HasEngineeringUseOnly;
  BOOLEAN      EngineeringUseOnly;
  BOOLEAN      HasResearchEnabled;
  BOOLEAN      ResearchEnabled;
  CONST CHAR8 *FirmwareVersion;
  CONST CHAR8 *IBootBuildVariant;
  BOOLEAN      HasDebugEnabled;
  BOOLEAN      DebugEnabled;
  CONST CHAR8 *CryptoHashMethod;
  BOOLEAN      HasUdidVersion;
  UINT32       UdidVersion;
} AC_ADT_PLATFORM_INFO;

typedef struct {
  CONST CHAR8 *Name;
  CONST UINT8 *Data;
  UINT32       Size;
  BOOLEAN      IsString;
} AC_ADT_NVRAM_ENTRY;

typedef struct {
  UINT64                    TimebaseFrequency;
  UINT64                    ClockFrequency;
  UINT64                    DramBase;
  UINT64                    MemorySize;
  UINT64                    BootCpuMpidr;
  CONST CHAR8              *Compatible;
  CONST CHAR8              *Model;
  CONST CHAR8              *BootUuid;
  CONST CHAR8              *RootMatching;
  CONST CHAR8              *BootObjectsPath;
  CONST CHAR8              *OsEnvironment;
  CONST CHAR8              *SecureBootHashName;
  CONST UINT8              *SecureBootHashBlob;
  UINT32                    SecureBootHashSize;
  CONST UINT8              *RandomSeed;
  UINT32                    RandomSeedSize;
  CONST AC_ADT_PCI_DEVICE  *PciDevices;
  UINT32                    PciDeviceCount;
  UINT64                    VirtualMmioBase;
  UINT64                    MinArmIoPhysBase;
  BOOLEAN                   HasBootTimeUtc;
  UINT64                    BootTimeUtc;
  UINT64                    BootTimeCntvct;
  INT32                     BootTimeZoneMinutes;
  CONST AC_ADT_NVRAM_ENTRY *NvramAdds;
  UINT32                    NvramAddCount;
  CONST CHAR8 * CONST * NvramDeletes;
  UINT32               NvramDeleteCount;
  AC_ADT_PLATFORM_INFO Platform;
} AC_ADT_BOOT_CONTEXT;

/**
  Create an empty Apple Device Tree containing a root "device-tree" node.

  @param[in]  MemOps   Allocator callbacks.
  @param[out] TreeOut  Receives pointer to newly created ADT tree.

  @retval RETURN_SUCCESS            Tree created.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments.
  @retval RETURN_OUT_OF_RESOURCES   Allocation failed.
**/
RETURN_STATUS
EFIAPI
AcAdtCreate (IN CONST AC_ADT_MEM_OPS *MemOps, OUT AC_ADT_TREE **TreeOut);

/**
  Destroy an Apple Device Tree and release all owned memory.

  @param[in] Tree  Tree previously created by AcAdtCreate or AcAdtParse.
**/
VOID EFIAPI AcAdtDestroy (IN AC_ADT_TREE *Tree);

/**
  Parse a serialized binary Apple Device Tree into an editable DOM tree.

  @param[in]  MemOps   Allocator callbacks.
  @param[in]  Data     Pointer to binary ADT buffer.
  @param[in]  Size     Size of Data in bytes.
  @param[out] TreeOut  Receives parsed ADT tree on success.

  @retval RETURN_SUCCESS            Binary ADT parsed cleanly.
  @retval RETURN_INVALID_PARAMETER  Malformed or truncated binary ADT.
  @retval RETURN_OUT_OF_RESOURCES   Allocation failed.
**/
RETURN_STATUS
EFIAPI
AcAdtParse (IN CONST AC_ADT_MEM_OPS *MemOps, IN CONST VOID *Data, IN UINTN Size, OUT AC_ADT_TREE **TreeOut);

/**
  Serialize an ADT DOM tree into XNU binary Apple Device Tree format.

  If Dst is NULL or *DstSize is smaller than required, *DstSize is updated with
  the exact byte size required and RETURN_BUFFER_TOO_SMALL is returned.

  @param[in]     Tree     ADT tree to serialize.
  @param[out]    Dst      Optional destination buffer.
  @param[in,out] DstSize  On input, size of Dst; on output, required/written size.

  @retval RETURN_SUCCESS            Tree serialized into Dst.
  @retval RETURN_BUFFER_TOO_SMALL   Dst is NULL or too small; *DstSize updated.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcAdtSerialize (IN CONST AC_ADT_TREE *Tree, OUT VOID *Dst OPTIONAL, IN OUT UINTN *DstSize);

/**
  Return the root node of an ADT tree.
**/
AC_ADT_NODE *EFIAPI AcAdtGetRoot (IN AC_ADT_TREE *Tree);

/**
  Find an existing node by slash-separated path (e.g. "/chosen/memory-map").

  @retval Pointer to node if found, or NULL otherwise.
**/
AC_ADT_NODE *EFIAPI AcAdtFindNodeByPath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path);

/**
  Find or create all nodes along a slash-separated path.

  @param[in]  Tree     ADT tree.
  @param[in]  Path     Slash-separated path (e.g. "/arm-io/uart0").
  @param[out] NodeOut  Receives pointer to target node.

  @retval RETURN_SUCCESS            Node located or created.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments or component name too long.
  @retval RETURN_OUT_OF_RESOURCES   Allocation failed.
**/
RETURN_STATUS
EFIAPI
AcAdtEnsurePath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path, OUT AC_ADT_NODE **NodeOut);

/**
  Create or replace a raw binary property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetProperty (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN CONST VOID *Data OPTIONAL,
                  IN UINT32 Size);

/**
  Create or replace a little-endian UINT32 property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyU32 (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN UINT32 Value);

/**
  Create or replace a little-endian UINT64 property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyU64 (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN UINT64 Value);

/**
  Create or replace a null-terminated ASCII string property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyString (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN CONST CHAR8 *Value);

/**
  Create or replace a NUL-separated ASCII string-list property (e.g. "compatible").
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyStringList (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name,
                            IN CONST CHAR8 * CONST * Strings, IN UINT32 Count);

/**
  Query a raw property on a node.

  @retval RETURN_SUCCESS    Property found; DataOut and SizeOut populated.
  @retval RETURN_NOT_FOUND  Property does not exist on Node.
**/
RETURN_STATUS
EFIAPI
AcAdtGetProperty (IN CONST AC_ADT_NODE *Node, IN CONST CHAR8 *Name, OUT CONST VOID **DataOut OPTIONAL,
                  OUT UINT32 *SizeOut OPTIONAL);

/**
  Remove an existing non-root node (and its subtree) by slash-separated path.

  @retval RETURN_SUCCESS            Node removed.
  @retval RETURN_NOT_FOUND          Node did not exist.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments or attempt to remove root.
**/
RETURN_STATUS
EFIAPI
AcAdtRemoveNodeByPath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path);

/**
  Remove a property by name from a node.

  @retval RETURN_SUCCESS    Property removed.
  @retval RETURN_NOT_FOUND  Property did not exist.
**/
RETURN_STATUS
EFIAPI
AcAdtRemoveProperty (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name);

/**
  Register or update a {PhysAddr, Size} entry under /chosen/memory-map.
**/
RETURN_STATUS
EFIAPI
AcAdtAddMemoryMapEntry (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *EntryName, IN UINT64 PhysAddr, IN UINT64 Size);

/**
  Map parsed ARM64 ACPI platform topology and boot context into an ADT tree
  using upsert semantics (preserving unrelated pre-existing nodes).

  @param[in,out] Tree     Target ADT tree (empty or parsed from a base ADT).
  @param[in]     Acpi     Parsed ACPI platform hardware information.
  @param[in]     BootCtx  Optional general boot context (frequencies, seed, PCI devices, etc.).

  @retval RETURN_SUCCESS            ADT updated with ACPI hardware topology.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments.
  @retval RETURN_OUT_OF_RESOURCES   Allocation failed.
**/
RETURN_STATUS
EFIAPI
AcAdtPopulateFromAcpi (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                       IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL);

#endif // AC_ADT_LIB_H_
