/** @file
  ARM64 ACPI table parsers (FADT, MADT, GTDT, SPCR, DBG2, MCFG, PPTT).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcpiFormat.h"

/**
  Copy a fixed-width ASCII field into a null-terminated buffer, trimming trailing spaces.
**/
STATIC
VOID
AcpiCopyTrimmedAscii (OUT CHAR8 *Dst, IN CONST UINT8 *Src, IN UINTN Width)
{
  UINTN Idx;
  UINTN End;

  End = Width;
  while ((End > 0U) && ((Src[End - 1U] == ' ') || (Src[End - 1U] == 0U))) {
    End--;
  }

  for (Idx = 0U; Idx < End; Idx++) {
    Dst[Idx] = (CHAR8)Src[Idx];
  }

  Dst[End] = '\0';
}

/**
  Decode ACPI SPCR baud rate enum value into bits per second.
**/
STATIC
UINT32
AcpiDecodeSpcrBaudRate (IN UINT8 Code)
{
  switch (Code) {
    case 3U:
      return 9600U;
    case 4U:
      return 19200U;
    case 6U:
      return 57600U;
    case 7U:
      return 115200U;
    default:
      return 0U;
  }
}

/**
  Parse FADT (FACP) for ARM boot architecture flags and OEM identity.
**/
STATIC
VOID
AcpiParseFadt (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  Info->HasFadt = TRUE;
  AcpiCopyTrimmedAscii (Info->OemId, Table + 10U, 6U);
  AcpiCopyTrimmedAscii (Info->OemTableId, Table + 16U, 8U);

  if (Length >= 44U) {
    UINT64 DsdtAddr = (UINT64)AcpiReadLe32 (Table + 40U);

    if (Length >= 148U) {
      UINT64 XDsdt = AcpiReadLe64 (Table + 140U);
      if (XDsdt != 0ULL) {
        DsdtAddr = XDsdt;
      }
    }

    Info->DsdtAddress = DsdtAddr;
  }

  if (Length >= 131U) {
    Info->ArmBootArch   = AcpiReadLe16 (Table + 129U);
    Info->PsciCompliant = ((Info->ArmBootArch & AC_ACPI_FADT_ARM_PSCI_COMPLIANT) != 0U);
    Info->PsciUseHvc    = ((Info->ArmBootArch & AC_ACPI_FADT_ARM_PSCI_USE_HVC) != 0U);
  }

  if (Length >= 276U) {
    Info->HypervisorVendorId = AcpiReadLe64 (Table + 268U);
  }
}

/**
  Parse MADT (APIC) for ARM64 GICC, GICD, GICR, and GIC ITS entries.
**/
STATIC
RETURN_STATUS
AcpiParseMadt (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32       Offset;
  CONST UINT8 *Sub;
  UINT8        SubType;
  UINT8        SubLen;

  if (Length < ACPI_MADT_HEADER_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->HasMadt = TRUE;
  Offset        = ACPI_MADT_HEADER_SIZE;

  while (Offset < Length) {
    if ((Length - Offset) < 2U) {
      return RETURN_INVALID_PARAMETER;
    }

    Sub     = Table + Offset;
    SubType = Sub[0];
    SubLen  = Sub[1];
    if ((SubLen < 2U) || (SubLen > (Length - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((SubType == ACPI_MADT_TYPE_GICC) && (SubLen >= 40U)) {
      UINT32 Flags;

      Flags = AcpiReadLe32 (Sub + 12U);
      if (((Flags & (AC_ACPI_GICC_ENABLED | AC_ACPI_GICC_ONLINE_CAPABLE)) != 0U) &&
          (Info->CpuCount < AC_ACPI_MAX_CPUS)) {
        AC_ACPI_CPU_INFO *Cpu;

        Cpu                     = &Info->Cpus[Info->CpuCount++];
        Cpu->CpuInterfaceNumber = AcpiReadLe32 (Sub + 4U);
        Cpu->AcpiProcessorUid   = AcpiReadLe32 (Sub + 8U);
        Cpu->Flags              = Flags;
        Cpu->PerfInterruptGsiv  = AcpiReadLe32 (Sub + 20U);
        Cpu->ParkedAddress      = AcpiReadLe64 (Sub + 24U);
        Cpu->GiccBaseAddress    = AcpiReadLe64 (Sub + 32U);

        if (SubLen >= 60U) {
          Cpu->VgicMaintenanceGsiv = AcpiReadLe32 (Sub + 56U);
        }

        if (SubLen >= 68U) {
          Cpu->GicrBaseAddress = AcpiReadLe64 (Sub + 60U);
        }

        if (SubLen >= 76U) {
          Cpu->Mpidr = AcpiReadLe64 (Sub + 68U);
        }

        if (SubLen >= 77U) {
          Cpu->PowerEfficiencyClass = Sub[76];
        }
      }
    } else if ((SubType == ACPI_MADT_TYPE_GICD) && (SubLen >= 24U)) {
      Info->Gic.HasGicd         = TRUE;
      Info->Gic.GicId           = AcpiReadLe32 (Sub + 4U);
      Info->Gic.GicdBaseAddress = AcpiReadLe64 (Sub + 8U);
      Info->Gic.GicVersion      = Sub[20];
    } else if ((SubType == ACPI_MADT_TYPE_GICR) && (SubLen >= 16U)) {
      if (Info->Gic.GicrRangeCount < AC_ACPI_MAX_GICR_RANGES) {
        AC_ACPI_GICR_RANGE *Range;

        Range              = &Info->Gic.GicrRanges[Info->Gic.GicrRangeCount++];
        Range->BaseAddress = AcpiReadLe64 (Sub + 4U);
        Range->Length      = AcpiReadLe32 (Sub + 12U);
      }
    } else if ((SubType == ACPI_MADT_TYPE_ITS) && (SubLen >= 20U)) {
      if (Info->Gic.ItsCount < AC_ACPI_MAX_GIC_ITS) {
        AC_ACPI_GIC_ITS_INFO *Its;

        Its              = &Info->Gic.Its[Info->Gic.ItsCount++];
        Its->ItsId       = AcpiReadLe32 (Sub + 4U);
        Its->BaseAddress = AcpiReadLe64 (Sub + 8U);
      }
    }

    Offset += SubLen;
  }

  return RETURN_SUCCESS;
}

/**
  Parse GTDT for ARM Generic Timer interrupts and MMIO bases.
**/
STATIC
RETURN_STATUS
AcpiParseGtdt (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  if (Length < ACPI_GTDT_MIN_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->HasGtdt                 = TRUE;
  Info->Timer.CntControlBase    = AcpiReadLe64 (Table + 36U);
  Info->Timer.SecureEl1Gsiv     = AcpiReadLe32 (Table + 48U);
  Info->Timer.SecureEl1Flags    = AcpiReadLe32 (Table + 52U);
  Info->Timer.NonSecureEl1Gsiv  = AcpiReadLe32 (Table + 56U);
  Info->Timer.NonSecureEl1Flags = AcpiReadLe32 (Table + 60U);
  Info->Timer.VirtualTimerGsiv  = AcpiReadLe32 (Table + 64U);
  Info->Timer.VirtualTimerFlags = AcpiReadLe32 (Table + 68U);
  Info->Timer.NonSecureEl2Gsiv  = AcpiReadLe32 (Table + 72U);
  Info->Timer.NonSecureEl2Flags = AcpiReadLe32 (Table + 76U);
  Info->Timer.CntReadBase       = AcpiReadLe64 (Table + 80U);

  if ((Table[8] >= 3U) && (Length >= ACPI_GTDT_REV3_SIZE)) {
    Info->Timer.VirtualEl2Gsiv  = AcpiReadLe32 (Table + 96U);
    Info->Timer.VirtualEl2Flags = AcpiReadLe32 (Table + 100U);
  }

  return RETURN_SUCCESS;
}

/**
  Parse SPCR for serial console MMIO/IO configuration.
**/
STATIC
RETURN_STATUS
AcpiParseSpcr (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT64 BaseAddr;

  if (Length < ACPI_SPCR_MIN_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  BaseAddr = AcpiReadLe64 (Table + 44U);
  if (BaseAddr == 0ULL) {
    return RETURN_SUCCESS;
  }

  Info->HasSerial               = TRUE;
  Info->Serial.FromDbg2         = FALSE;
  Info->Serial.InterfaceType    = (UINT16)Table[36];
  Info->Serial.AddressSpaceId   = Table[40];
  Info->Serial.RegisterBitWidth = Table[41];
  Info->Serial.AccessSize       = Table[43];
  Info->Serial.BaseAddress      = BaseAddr;
  Info->Serial.InterruptGsiv    = AcpiReadLe32 (Table + 54U);
  Info->Serial.BaudRate         = AcpiDecodeSpcrBaudRate (Table[58]);

  return RETURN_SUCCESS;
}

/**
  Parse DBG2 as fallback serial debug port source when SPCR is absent or empty.
**/
STATIC
RETURN_STATUS
AcpiParseDbg2 (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32 Offset;
  UINT32 Count;
  UINT32 Idx;

  if (Length < ACPI_DBG2_HEADER_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  Offset = AcpiReadLe32 (Table + 36U);
  Count  = AcpiReadLe32 (Table + 40U);

  for (Idx = 0U; Idx < Count; Idx++) {
    CONST UINT8 *Dev;
    UINT16       DevLen;
    UINT8        RegCount;
    UINT16       PortType;
    UINT16       PortSubType;
    UINT16       BarOff;
    UINT16       SizeOff;
    UINT64       BaseAddr;

    if ((Offset >= Length) || ((Length - Offset) < ACPI_DBG2_DEV_MIN)) {
      return RETURN_INVALID_PARAMETER;
    }

    Dev    = Table + Offset;
    DevLen = AcpiReadLe16 (Dev + 1U);
    if ((DevLen < ACPI_DBG2_DEV_MIN) || (DevLen > (Length - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    RegCount    = Dev[3];
    PortType    = AcpiReadLe16 (Dev + 12U);
    PortSubType = AcpiReadLe16 (Dev + 14U);
    BarOff      = AcpiReadLe16 (Dev + 18U);
    SizeOff     = AcpiReadLe16 (Dev + 20U);

    if ((PortType == ACPI_DBG2_PORT_SERIAL) && (RegCount > 0U) && (BarOff <= (DevLen - 12U))) {
      BaseAddr = AcpiReadLe64 (Dev + BarOff + 4U);
      if (BaseAddr != 0ULL) {
        Info->HasSerial               = TRUE;
        Info->Serial.FromDbg2         = TRUE;
        Info->Serial.InterfaceType    = PortSubType;
        Info->Serial.AddressSpaceId   = Dev[BarOff];
        Info->Serial.RegisterBitWidth = Dev[BarOff + 1U];
        Info->Serial.AccessSize       = Dev[BarOff + 3U];
        Info->Serial.BaseAddress      = BaseAddr;
        if (SizeOff <= (DevLen - 4U)) {
          Info->Serial.AddressSize = AcpiReadLe32 (Dev + SizeOff);
        }

        return RETURN_SUCCESS;
      }
    }

    Offset += DevLen;
  }

  return RETURN_SUCCESS;
}

/**
  Parse MCFG for PCIe ECAM configuration space ranges.
**/
STATIC
RETURN_STATUS
AcpiParseMcfg (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32 Offset;

  if (Length < ACPI_MCFG_HEADER_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->HasMcfg = TRUE;
  Offset        = ACPI_MCFG_HEADER_SIZE;

  while ((Length - Offset) >= ACPI_MCFG_ENTRY_SIZE) {
    if (Info->PcieSegmentCount < AC_ACPI_MAX_PCIE_SEGMENTS) {
      AC_ACPI_PCIE_SEGMENT *Seg;

      Seg               = &Info->PcieSegments[Info->PcieSegmentCount++];
      Seg->BaseAddress  = AcpiReadLe64 (Table + Offset);
      Seg->SegmentGroup = AcpiReadLe16 (Table + Offset + 8U);
      Seg->StartBus     = Table[Offset + 10U];
      Seg->EndBus       = Table[Offset + 11U];
    }

    Offset += ACPI_MCFG_ENTRY_SIZE;
  }

  return RETURN_SUCCESS;
}

/**
  Walk a PPTT Type 1 Cache chain starting at CacheOff and record cache sizes on Cpu.
**/
STATIC
VOID
AcpiApplyPpttCacheChain (IN CONST UINT8 *Table, IN UINT32 Length, IN UINT32 CacheOff, IN OUT AC_ACPI_CPU_INFO *Cpu)
{
  UINT32 Depth;
  UINT32 CurOff;

  CurOff = CacheOff;
  for (Depth = 0U; (Depth < 8U) && (CurOff != 0U); Depth++) {
    CONST UINT8 *Node;
    UINT8        NodeLen;
    UINT32       Flags;
    UINT32       Size;
    UINT8        CacheType;
    UINT16       LineSize;

    if ((CurOff < ACPI_SDT_HEADER_SIZE) || (CurOff >= Length) || ((Length - CurOff) < ACPI_PPTT_CACHE_MIN_SIZE)) {
      break;
    }

    Node    = Table + CurOff;
    NodeLen = Node[1];
    if ((Node[0] != ACPI_PPTT_TYPE_CACHE) || (NodeLen < ACPI_PPTT_CACHE_MIN_SIZE) || (NodeLen > (Length - CurOff))) {
      break;
    }

    Flags = AcpiReadLe32 (Node + 4U);
    if (((Flags & ACPI_PPTT_CACHE_SIZE_VALID) != 0U) && ((Flags & ACPI_PPTT_CACHE_TYPE_VALID) != 0U)) {
      Size      = AcpiReadLe32 (Node + 12U);
      CacheType = (UINT8)((Node[21] >> 2) & 0x03U);
      if (CacheType == 1U) {
        if (Cpu->L1ICacheSize == 0U) {
          Cpu->L1ICacheSize = Size;
        }
      } else if (CacheType == 0U) {
        if (Cpu->L1DCacheSize == 0U) {
          Cpu->L1DCacheSize = Size;
        }
      } else {
        if (Cpu->L2CacheSize == 0U) {
          Cpu->L2CacheSize = Size;
        } else if ((Cpu->L3CacheSize == 0U) && (Size != Cpu->L2CacheSize)) {
          Cpu->L3CacheSize = Size;
        }
      }
    }

    if ((Flags & ACPI_PPTT_CACHE_LINE_VALID) != 0U) {
      LineSize = AcpiReadLe16 (Node + 22U);
      if ((LineSize != 0U) && (Cpu->CacheLineSize == 0U)) {
        Cpu->CacheLineSize = LineSize;
      }
    }

    CurOff = AcpiReadLe32 (Node + 8U);
  }
}

/**
  Assign compact ClusterId values (0..ClusterCount-1) from raw cluster keys.
**/
STATIC
VOID
AcpiNormalizeClusters (IN OUT AC_ACPI_PLATFORM_INFO *Info, IN CONST UINT64 *RawKeys)
{
  UINT64 UniqueKeys[AC_ACPI_MAX_CPUS];
  UINT32 UniqueCount;
  UINT32 CpuIdx;
  UINT32 KeyIdx;

  UniqueCount = 0U;
  for (CpuIdx = 0U; CpuIdx < Info->CpuCount; CpuIdx++) {
    for (KeyIdx = 0U; KeyIdx < UniqueCount; KeyIdx++) {
      if (UniqueKeys[KeyIdx] == RawKeys[CpuIdx]) {
        break;
      }
    }

    if (KeyIdx == UniqueCount) {
      UniqueKeys[UniqueCount++] = RawKeys[CpuIdx];
    }

    Info->Cpus[CpuIdx].ClusterId = KeyIdx;
  }

  Info->ClusterCount = UniqueCount;
}

/**
  Parse PPTT to map MADT CPUs to clusters and populate cache sizes.
**/
STATIC
RETURN_STATUS
AcpiParsePptt (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT64 ClusterKeys[AC_ACPI_MAX_CPUS];
  UINT32 MatchedCpus;
  UINT32 Offset;
  UINT32 CpuIdx;

  if (Length < ACPI_SDT_HEADER_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  if (Info->CpuCount == 0U) {
    return RETURN_SUCCESS;
  }

  ZeroMem (ClusterKeys, sizeof (ClusterKeys));
  MatchedCpus = 0U;
  Offset      = ACPI_SDT_HEADER_SIZE;

  while (Offset < Length) {
    CONST UINT8 *Node;
    UINT8        NodeType;
    UINT8        NodeLen;

    if ((Length - Offset) < 2U) {
      return RETURN_INVALID_PARAMETER;
    }

    Node     = Table + Offset;
    NodeType = Node[0];
    NodeLen  = Node[1];
    if ((NodeLen < 2U) || (NodeLen > (Length - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((NodeType == ACPI_PPTT_TYPE_PROCESSOR) && (NodeLen >= ACPI_PPTT_PROC_MIN_SIZE)) {
      UINT32 Flags;
      UINT32 ParentOff;
      UINT32 AcpiUid;

      Flags     = AcpiReadLe32 (Node + 4U);
      ParentOff = AcpiReadLe32 (Node + 8U);
      AcpiUid   = AcpiReadLe32 (Node + 12U);

      if ((Flags & ACPI_PPTT_FLAG_ACPI_ID_VALID) != 0U) {
        for (CpuIdx = 0U; CpuIdx < Info->CpuCount; CpuIdx++) {
          if (Info->Cpus[CpuIdx].AcpiProcessorUid == AcpiUid) {
            UINT32 CurOff;
            UINT32 Depth;

            ClusterKeys[CpuIdx] = (ParentOff != 0U) ? (UINT64)ParentOff : (UINT64)Offset;
            MatchedCpus++;

            //
            // Walk private resources on the leaf CPU node and its ancestor cluster/package nodes.
            //
            CurOff = Offset;
            for (Depth = 0U; (Depth < 6U) && (CurOff != 0U); Depth++) {
              CONST UINT8 *PNode;
              UINT8        PNodeLen;
              UINT32       NumRes;
              UINT32       ResIdx;

              if ((CurOff < ACPI_SDT_HEADER_SIZE) || (CurOff >= Length) ||
                  ((Length - CurOff) < ACPI_PPTT_PROC_MIN_SIZE)) {
                break;
              }

              PNode    = Table + CurOff;
              PNodeLen = PNode[1];
              if ((PNode[0] != ACPI_PPTT_TYPE_PROCESSOR) || (PNodeLen < ACPI_PPTT_PROC_MIN_SIZE) ||
                  (PNodeLen > (Length - CurOff))) {
                break;
              }

              NumRes = AcpiReadLe32 (PNode + 16U);
              if (NumRes > ((UINT32)(PNodeLen - ACPI_PPTT_PROC_MIN_SIZE) / 4U)) {
                NumRes = (UINT32)(PNodeLen - ACPI_PPTT_PROC_MIN_SIZE) / 4U;
              }

              for (ResIdx = 0U; ResIdx < NumRes; ResIdx++) {
                UINT32 ResOff = AcpiReadLe32 (PNode + ACPI_PPTT_PROC_MIN_SIZE + (ResIdx * 4U));
                AcpiApplyPpttCacheChain (Table, Length, ResOff, &Info->Cpus[CpuIdx]);
              }

              CurOff = AcpiReadLe32 (PNode + 8U);
            }

            break;
          }
        }
      }
    }

    Offset += NodeLen;
  }

  if (MatchedCpus > 0U) {
    Info->HasPpttTopology = TRUE;
    AcpiNormalizeClusters (Info, ClusterKeys);
  }

  return RETURN_SUCCESS;
}

/**
  Fallback cluster assignment using MPIDR affinity bits above Aff0 when PPTT is unavailable.
**/
STATIC
VOID
AcpiAssignFallbackClusters (IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT64 ClusterKeys[AC_ACPI_MAX_CPUS];
  UINT32 CpuIdx;

  if (Info->CpuCount == 0U) {
    return;
  }

  for (CpuIdx = 0U; CpuIdx < Info->CpuCount; CpuIdx++) {
    ClusterKeys[CpuIdx] = (Info->Cpus[CpuIdx].Mpidr >> 8) & 0xFFFFULL;
  }

  AcpiNormalizeClusters (Info, ClusterKeys);
}

/**
  Parse ARM64 IORT (IO Remapping Table) for PCI Root Complex coherency and ITS associations.
**/
STATIC
RETURN_STATUS
AcpiParseIort (IN CONST UINT8 *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32 NodeCount;
  UINT32 NodeOff;
  UINT32 Idx;

  if (Length < ACPI_IORT_HEADER_SIZE) {
    return RETURN_INVALID_PARAMETER;
  }

  NodeCount = AcpiReadLe32 (Table + 36U);
  NodeOff   = AcpiReadLe32 (Table + 40U);
  if ((NodeOff < ACPI_IORT_HEADER_SIZE) || (NodeOff > Length)) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->HasIort = TRUE;

  for (Idx = 0U; (Idx < NodeCount) && (NodeOff < Length); Idx++) {
    CONST UINT8 *Node;
    UINT8        NodeType;
    UINT16       NodeLen;

    if ((Length - NodeOff) < ACPI_IORT_NODE_HDR_SIZE) {
      break;
    }

    Node     = Table + NodeOff;
    NodeType = Node[0];
    NodeLen  = AcpiReadLe16 (Node + 1U);
    if ((NodeLen < ACPI_IORT_NODE_HDR_SIZE) || (NodeLen > (Length - NodeOff))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((NodeType == ACPI_IORT_TYPE_ROOT_CPX) && (NodeLen >= ACPI_IORT_RC_MIN_SIZE)) {
      UINT32  CacheCoherent;
      UINT32  SegmentNum;
      UINT32  MapCount;
      UINT32  MapOff;
      UINT32  SegIdx;
      UINT32  ItsId;
      BOOLEAN FoundIts;

      CacheCoherent = AcpiReadLe32 (Node + 16U);
      SegmentNum    = AcpiReadLe32 (Node + 28U);
      MapCount      = AcpiReadLe32 (Node + 8U);
      MapOff        = AcpiReadLe32 (Node + 12U);
      ItsId         = 0U;
      FoundIts      = FALSE;

      if ((MapCount > 0U) && (MapOff >= ACPI_IORT_RC_MIN_SIZE) &&
          ((UINT32)NodeLen >= (MapOff + ACPI_IORT_ID_MAP_SIZE))) {
        UINT32 OutRef = AcpiReadLe32 (Node + MapOff + 12U);

        if ((OutRef >= ACPI_IORT_HEADER_SIZE) && (OutRef < Length) && ((Length - OutRef) >= ACPI_IORT_ITS_MIN_SIZE)) {
          CONST UINT8 *Target = Table + OutRef;
          UINT16       TargetLen;

          TargetLen = AcpiReadLe16 (Target + 1U);
          if ((Target[0] == ACPI_IORT_TYPE_ITS_GRP) && (TargetLen >= ACPI_IORT_ITS_MIN_SIZE) &&
              (TargetLen <= (Length - OutRef)) && (AcpiReadLe32 (Target + 16U) > 0U)) {
            ItsId    = AcpiReadLe32 (Target + 20U);
            FoundIts = TRUE;
          }
        }
      }

      for (SegIdx = 0U; SegIdx < Info->PcieSegmentCount; SegIdx++) {
        if ((UINT32)Info->PcieSegments[SegIdx].SegmentGroup == SegmentNum) {
          Info->PcieSegments[SegIdx].HasIort = TRUE;
          if (!Info->PcieSegments[SegIdx].HasCca) {
            Info->PcieSegments[SegIdx].HasCca      = TRUE;
            Info->PcieSegments[SegIdx].DmaCoherent = (CacheCoherent != 0U);
          }

          if (FoundIts) {
            Info->PcieSegments[SegIdx].IortItsId = ItsId;
          }
        }
      }
    }

    NodeOff += NodeLen;
  }

  return RETURN_SUCCESS;
}

/**
  Parse standard ARM64 ACPI tables reachable from Rsdp and populate Info.
**/
RETURN_STATUS
EFIAPI
AcAcpiParsePlatform (IN CONST VOID *Rsdp, OUT AC_ACPI_PLATFORM_INFO *Info)
{
  RETURN_STATUS Status;
  CONST VOID   *Table;
  UINT32        TableLen;
  UINT32        SsdtIdx;

  if ((Rsdp == NULL) || (Info == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (Info, sizeof (AC_ACPI_PLATFORM_INFO));

  //
  // Verify RSDP and root table first (even if FADT is absent, a corrupt RSDP/XSDT must fail).
  //
  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_FADT, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    AcpiParseFadt ((CONST UINT8 *)Table, TableLen, Info);
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_MADT, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParseMadt ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_GTDT, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParseGtdt ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_SPCR, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParseSpcr ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  if (!Info->HasSerial) {
    Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_DBG2, &Table, &TableLen);
    if (Status == RETURN_SUCCESS) {
      Status = AcpiParseDbg2 ((CONST UINT8 *)Table, TableLen, Info);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    } else if (Status != RETURN_NOT_FOUND) {
      return Status;
    }
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_MCFG, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParseMcfg ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_IORT, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParseIort ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  Status = AcAcpiFindTable (Rsdp, AC_ACPI_SIG_PPTT, &Table, &TableLen);
  if (Status == RETURN_SUCCESS) {
    Status = AcpiParsePptt ((CONST UINT8 *)Table, TableLen, Info);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (Status != RETURN_NOT_FOUND) {
    return Status;
  }

  if (!Info->HasPpttTopology) {
    AcpiAssignFallbackClusters (Info);
  }

  //
  // Best-effort declarative AML scan of DSDT (from FADT) and all SSDTs (from XSDT/RSDT).
  //
  if (Info->DsdtAddress != 0ULL) {
    CONST UINT8 *Dsdt = (CONST UINT8 *)(UINTN)Info->DsdtAddress;
    if (AcpiReadLe32 (Dsdt) == AC_ACPI_SIG_DSDT) {
      UINT32 DsdtLen = AcpiReadLe32 (Dsdt + 4U);
      if ((DsdtLen >= ACPI_SDT_HEADER_SIZE) && AcAcpiValidateChecksum (Dsdt, DsdtLen)) {
        (VOID) AcAcpiParseAmlTable (Dsdt, DsdtLen, Info);
      }
    }
  }

  for (SsdtIdx = 0U; SsdtIdx < 32U; SsdtIdx++) {
    Status = AcAcpiFindTableByIndex (Rsdp, AC_ACPI_SIG_SSDT, SsdtIdx, &Table, &TableLen);
    if (Status != RETURN_SUCCESS) {
      break;
    }

    (VOID) AcAcpiParseAmlTable (Table, TableLen, Info);
  }

  return RETURN_SUCCESS;
}
