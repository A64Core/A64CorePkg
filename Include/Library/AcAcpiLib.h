/** @file
  ARM64 ACPI table parser for extracting platform hardware topology.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_ACPI_LIB_H_
#define AC_ACPI_LIB_H_

#include <Base.h>

#define AC_ACPI_MAX_CPUS          64U
#define AC_ACPI_MAX_GICR_RANGES   8U
#define AC_ACPI_MAX_GIC_ITS       8U
#define AC_ACPI_MAX_PCIE_SEGMENTS 16U
#define AC_ACPI_MAX_PCIE_WINDOWS  8U
#define AC_ACPI_MAX_PCIE_PRT      32U
#define AC_ACPI_MAX_PLATFORM_DEVS 32U
#define AC_ACPI_MAX_DEV_MMIO      4U
#define AC_ACPI_MAX_DEV_IRQS      4U

#define AC_ACPI_SIG(a, b, c, d)                                                                                        \
  ((UINT32)(UINT8)(a) | ((UINT32)(UINT8)(b) << 8) | ((UINT32)(UINT8)(c) << 16) | ((UINT32)(UINT8)(d) << 24))

#define AC_ACPI_SIG_FADT AC_ACPI_SIG ('F', 'A', 'C', 'P')
#define AC_ACPI_SIG_MADT AC_ACPI_SIG ('A', 'P', 'I', 'C')
#define AC_ACPI_SIG_GTDT AC_ACPI_SIG ('G', 'T', 'D', 'T')
#define AC_ACPI_SIG_SPCR AC_ACPI_SIG ('S', 'P', 'C', 'R')
#define AC_ACPI_SIG_DBG2 AC_ACPI_SIG ('D', 'B', 'G', '2')
#define AC_ACPI_SIG_MCFG AC_ACPI_SIG ('M', 'C', 'F', 'G')
#define AC_ACPI_SIG_PPTT AC_ACPI_SIG ('P', 'P', 'T', 'T')
#define AC_ACPI_SIG_IORT AC_ACPI_SIG ('I', 'O', 'R', 'T')
#define AC_ACPI_SIG_DSDT AC_ACPI_SIG ('D', 'S', 'D', 'T')
#define AC_ACPI_SIG_SSDT AC_ACPI_SIG ('S', 'S', 'D', 'T')

#define AC_ACPI_FADT_ARM_PSCI_COMPLIANT 0x0001U
#define AC_ACPI_FADT_ARM_PSCI_USE_HVC   0x0002U

#define AC_ACPI_GICC_ENABLED        0x00000001U
#define AC_ACPI_GICC_ONLINE_CAPABLE 0x00000008U

#define AC_ACPI_UART_16550    0x0000U
#define AC_ACPI_UART_PL011    0x0003U
#define AC_ACPI_UART_SBSA     0x000EU
#define AC_ACPI_UART_16550_GA 0x0012U
#define AC_ACPI_UART_QCOM     0x0013U

#define AC_ACPI_IRQ_FLAG_EDGE       (1U << 0)
#define AC_ACPI_IRQ_FLAG_ACTIVE_LOW (1U << 1)

typedef enum {
  AcAcpiPcieWindowIo        = 1,
  AcAcpiPcieWindowMem32     = 2,
  AcAcpiPcieWindowMem64     = 3,
  AcAcpiPcieWindowMem64Pref = 4
} AC_ACPI_PCIE_WINDOW_TYPE;

typedef struct {
  UINT32 CpuInterfaceNumber;
  UINT32 AcpiProcessorUid;
  UINT32 Flags;
  UINT64 Mpidr;
  UINT64 GiccBaseAddress;
  UINT64 GicrBaseAddress;
  UINT64 ParkedAddress;
  UINT32 PerfInterruptGsiv;
  UINT32 VgicMaintenanceGsiv;
  UINT8  PowerEfficiencyClass;
  UINT32 ClusterId;
  UINT32 L1ICacheSize;
  UINT32 L1DCacheSize;
  UINT32 L2CacheSize;
  UINT32 L3CacheSize;
  UINT16 CacheLineSize;
} AC_ACPI_CPU_INFO;

typedef struct {
  UINT64 BaseAddress;
  UINT32 Length;
} AC_ACPI_GICR_RANGE;

typedef struct {
  UINT32 ItsId;
  UINT64 BaseAddress;
} AC_ACPI_GIC_ITS_INFO;

typedef struct {
  BOOLEAN              HasGicd;
  UINT32               GicId;
  UINT8                GicVersion;
  UINT64               GicdBaseAddress;
  UINT32               GicrRangeCount;
  AC_ACPI_GICR_RANGE   GicrRanges[AC_ACPI_MAX_GICR_RANGES];
  UINT32               ItsCount;
  AC_ACPI_GIC_ITS_INFO Its[AC_ACPI_MAX_GIC_ITS];
} AC_ACPI_GIC_INFO;

typedef struct {
  UINT64 CntControlBase;
  UINT64 CntReadBase;
  UINT32 SecureEl1Gsiv;
  UINT32 SecureEl1Flags;
  UINT32 NonSecureEl1Gsiv;
  UINT32 NonSecureEl1Flags;
  UINT32 VirtualTimerGsiv;
  UINT32 VirtualTimerFlags;
  UINT32 NonSecureEl2Gsiv;
  UINT32 NonSecureEl2Flags;
  UINT32 VirtualEl2Gsiv;
  UINT32 VirtualEl2Flags;
} AC_ACPI_TIMER_INFO;

typedef struct {
  BOOLEAN FromDbg2;
  UINT16  InterfaceType;
  UINT8   AddressSpaceId;
  UINT8   RegisterBitWidth;
  UINT8   AccessSize;
  UINT64  BaseAddress;
  UINT32  AddressSize;
  UINT32  InterruptGsiv;
  UINT32  BaudRate;
} AC_ACPI_SERIAL_INFO;

typedef struct {
  AC_ACPI_PCIE_WINDOW_TYPE Type;
  UINT64                   PciAddress;
  UINT64                   CpuAddress;
  UINT64                   Length;
} AC_ACPI_PCIE_WINDOW;

typedef struct {
  UINT8  Device;
  UINT8  Pin;
  UINT32 Gsiv;
  UINT32 Flags;
} AC_ACPI_PCIE_PRT_ENTRY;

typedef struct {
  UINT64                 BaseAddress;
  UINT16                 SegmentGroup;
  UINT8                  StartBus;
  UINT8                  EndBus;
  BOOLEAN                HasCca;
  BOOLEAN                DmaCoherent;
  BOOLEAN                HasSta;
  UINT32                 Sta;
  BOOLEAN                HasIort;
  UINT32                 IortItsId;
  UINT32                 WindowCount;
  AC_ACPI_PCIE_WINDOW    Windows[AC_ACPI_MAX_PCIE_WINDOWS];
  UINT32                 PrtCount;
  AC_ACPI_PCIE_PRT_ENTRY Prt[AC_ACPI_MAX_PCIE_PRT];
} AC_ACPI_PCIE_SEGMENT;

typedef struct {
  UINT64 BaseAddress;
  UINT64 Length;
} AC_ACPI_MMIO_RANGE;

typedef struct {
  UINT32 Gsiv;
  UINT32 Flags;
} AC_ACPI_IRQ_DESC;

typedef struct {
  CHAR8              Name[8];
  CHAR8              Hid[16];
  CHAR8              Cid[16];
  CHAR8              Uid[16];
  BOOLEAN            HasCca;
  BOOLEAN            DmaCoherent;
  UINT32             MmioCount;
  AC_ACPI_MMIO_RANGE Mmio[AC_ACPI_MAX_DEV_MMIO];
  UINT32             IrqCount;
  AC_ACPI_IRQ_DESC   Irqs[AC_ACPI_MAX_DEV_IRQS];
} AC_ACPI_PLATFORM_DEVICE;

typedef struct {
  CHAR8                   OemId[7];
  CHAR8                   OemTableId[9];
  BOOLEAN                 HasFadt;
  UINT16                  ArmBootArch;
  BOOLEAN                 PsciCompliant;
  BOOLEAN                 PsciUseHvc;
  UINT64                  HypervisorVendorId;
  UINT64                  DsdtAddress;
  BOOLEAN                 HasMadt;
  AC_ACPI_GIC_INFO        Gic;
  UINT32                  CpuCount;
  AC_ACPI_CPU_INFO        Cpus[AC_ACPI_MAX_CPUS];
  BOOLEAN                 HasPpttTopology;
  UINT32                  ClusterCount;
  BOOLEAN                 HasGtdt;
  AC_ACPI_TIMER_INFO      Timer;
  BOOLEAN                 HasSerial;
  AC_ACPI_SERIAL_INFO     Serial;
  BOOLEAN                 HasMcfg;
  BOOLEAN                 HasIort;
  BOOLEAN                 HasAmlTopology;
  UINT32                  PcieSegmentCount;
  AC_ACPI_PCIE_SEGMENT    PcieSegments[AC_ACPI_MAX_PCIE_SEGMENTS];
  UINT32                  PlatformDeviceCount;
  AC_ACPI_PLATFORM_DEVICE PlatformDevices[AC_ACPI_MAX_PLATFORM_DEVS];
} AC_ACPI_PLATFORM_INFO;

/**
  Validate an ACPI byte checksum (sum of all bytes modulo 256 must be zero).

  @param[in] Data    Pointer to ACPI structure or table.
  @param[in] Length  Byte length to checksum.

  @retval TRUE   Checksum is valid.
  @retval FALSE  Data is NULL, Length is 0, or checksum does not match.
**/
BOOLEAN
EFIAPI
AcAcpiValidateChecksum (IN CONST VOID *Data, IN UINTN Length);

/**
  Locate the Index-th ACPI SDT table matching a 4-byte signature from an RSDP
  (via XSDT or RSDT) and verify its header length and checksum.

  @param[in]  Rsdp       Pointer to ACPI RSDP structure.
  @param[in]  Signature  4-byte little-endian ACPI table signature.
  @param[in]  Index      Zero-based occurrence index (e.g. for multiple SSDTs).
  @param[out] TableOut   Receives pointer to the located ACPI table.
  @param[out] LengthOut  Optional pointer receiving the table length in bytes.

  @retval RETURN_SUCCESS            Table located and checksum validated.
  @retval RETURN_NOT_FOUND          No matching table exists at Index.
  @retval RETURN_INVALID_PARAMETER  Invalid RSDP, bad checksum, or malformed root table.
**/
RETURN_STATUS
EFIAPI
AcAcpiFindTableByIndex (IN CONST VOID *Rsdp, IN UINT32 Signature, IN UINT32 Index, OUT CONST VOID **TableOut,
                        OUT UINT32 *LengthOut OPTIONAL);

/**
  Locate the first ACPI SDT table matching a 4-byte signature from an RSDP.
**/
RETURN_STATUS
EFIAPI
AcAcpiFindTable (IN CONST VOID *Rsdp, IN UINT32 Signature, OUT CONST VOID **TableOut, OUT UINT32 *LengthOut OPTIONAL);

/**
  Parse a single validated DSDT or SSDT AML definition block to extract
  PCIe root bridge resources (_CRS/_PRT/_CCA) and generic platform devices.
**/
RETURN_STATUS
EFIAPI
AcAcpiParseAmlTable (IN CONST VOID *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info);

/**
  Parse standard ARM64 ACPI tables reachable from Rsdp and populate Info.

  @param[in]  Rsdp  Pointer to ACPI RSDP structure.
  @param[out] Info  Receives extracted hardware topology and platform metadata.

  @retval RETURN_SUCCESS            Root ACPI tables validated and parsed.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments, malformed RSDP/XSDT, or corrupt table.
**/
RETURN_STATUS
EFIAPI
AcAcpiParsePlatform (IN CONST VOID *Rsdp, OUT AC_ACPI_PLATFORM_INFO *Info);

#endif // AC_ACPI_LIB_H_
