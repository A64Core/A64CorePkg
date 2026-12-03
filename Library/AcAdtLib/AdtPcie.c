/** @file
  ADT PCIe host bridge, enumerated PCIe child device, and ACPI platform device synthesis.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

STATIC
VOID
AdtAppendHex (IN OUT CHAR8 *Dst, IN UINTN DstSize, IN OUT UINTN *Pos, IN UINT64 Value, IN UINT32 Digits)
{
  STATIC CONST CHAR8 Hex[] = "0123456789abcdef";
  UINT32             Shift;

  for (Shift = Digits; Shift > 0U; Shift--) {
    if ((*Pos + 1U) < DstSize) {
      Dst[(*Pos)++] = Hex[(Value >> ((Shift - 1U) * 4U)) & 0xFULL];
    }
  }

  if (*Pos < DstSize) {
    Dst[*Pos] = '\0';
  }
}

STATIC
VOID
AdtAppendAscii (IN OUT CHAR8 *Dst, IN UINTN DstSize, IN OUT UINTN *Pos, IN CONST CHAR8 *Src)
{
  UINTN Idx;

  for (Idx = 0U; (Src[Idx] != '\0') && ((*Pos + 1U) < DstSize); Idx++) {
    Dst[(*Pos)++] = Src[Idx];
  }

  if (*Pos < DstSize) {
    Dst[*Pos] = '\0';
  }
}

STATIC
UINT32
AdtPciWindowSpaceCode (IN AC_ACPI_PCIE_WINDOW_TYPE Type)
{
  switch (Type) {
    case AcAcpiPcieWindowIo:
      return 0x01000000U; /* I/O space */
    case AcAcpiPcieWindowMem32:
      return 0x02000000U; /* 32-bit non-prefetchable MMIO */
    case AcAcpiPcieWindowMem64:
      return 0x03000000U; /* 64-bit non-prefetchable MMIO */
    case AcAcpiPcieWindowMem64Pref:
      return 0x43000000U; /* 64-bit prefetchable MMIO */
    default:
      return 0x02000000U;
  }
}

STATIC
UINT32
AdtPciBarSpaceCode (IN UINT32 BarFlags)
{
  if ((BarFlags & AC_ADT_PCI_BAR_FLAG_IO) != 0U) {
    return 0x01000000U;
  }

  if ((BarFlags & AC_ADT_PCI_BAR_FLAG_64BIT) != 0U) {
    return ((BarFlags & AC_ADT_PCI_BAR_FLAG_PREFETCH) != 0U) ? 0x43000000U : 0x03000000U;
  }

  return ((BarFlags & AC_ADT_PCI_BAR_FLAG_PREFETCH) != 0U) ? 0x42000000U : 0x02000000U;
}

STATIC
RETURN_STATUS
AdtPopulatePciChildDevice (IN OUT AC_ADT_TREE *Tree, IN CONST CHAR8 *BridgePath, IN CONST AC_ADT_PCI_DEVICE *Dev)
{
  CHAR8         ChildPath[96];
  CHAR8         CompatId[32];
  CHAR8         CompatSub[32];
  CHAR8         CompatClass[32];
  CONST CHAR8  *CompatList[3];
  UINT32        CompatCount;
  AC_ADT_NODE  *Node;
  UINT32        BdfCell;
  UINT8         RegBuf[20];
  UINT8         AssignedBuf[AC_ADT_MAX_PCI_BARS * 20U];
  UINT32        AssignedBytes;
  UINT32        ClassVal;
  UINTN         Pos;
  UINT32        Idx;
  RETURN_STATUS Status;

  Pos = 0U;
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, BridgePath);
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, "/pci");
  AdtAppendHex (ChildPath, sizeof (ChildPath), &Pos, Dev->VendorId, 4U);
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, ",");
  AdtAppendHex (ChildPath, sizeof (ChildPath), &Pos, Dev->DeviceId, 4U);
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, "@");
  AdtAppendHex (ChildPath, sizeof (ChildPath), &Pos, Dev->Bus, 2U);
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, ",");
  AdtAppendHex (ChildPath, sizeof (ChildPath), &Pos, Dev->Device, 2U);
  AdtAppendAscii (ChildPath, sizeof (ChildPath), &Pos, ",");
  AdtAppendHex (ChildPath, sizeof (ChildPath), &Pos, Dev->Function, 1U);

  Status = AcAdtEnsurePath (Tree, ChildPath, &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  CompatCount = 0U;
  if ((Dev->SubsystemVendorId != 0U) && (Dev->SubsystemVendorId != 0xFFFFU)) {
    Pos = 0U;
    AdtAppendAscii (CompatSub, sizeof (CompatSub), &Pos, "pci");
    AdtAppendHex (CompatSub, sizeof (CompatSub), &Pos, Dev->SubsystemVendorId, 4U);
    AdtAppendAscii (CompatSub, sizeof (CompatSub), &Pos, ",");
    AdtAppendHex (CompatSub, sizeof (CompatSub), &Pos, Dev->SubsystemId, 4U);
    CompatList[CompatCount++] = CompatSub;
  }

  Pos = 0U;
  AdtAppendAscii (CompatId, sizeof (CompatId), &Pos, "pci");
  AdtAppendHex (CompatId, sizeof (CompatId), &Pos, Dev->VendorId, 4U);
  AdtAppendAscii (CompatId, sizeof (CompatId), &Pos, ",");
  AdtAppendHex (CompatId, sizeof (CompatId), &Pos, Dev->DeviceId, 4U);
  CompatList[CompatCount++] = CompatId;

  ClassVal = (((UINT32)Dev->BaseClass) << 16) | (((UINT32)Dev->SubClass) << 8) | ((UINT32)Dev->ProgIf);
  Pos      = 0U;
  AdtAppendAscii (CompatClass, sizeof (CompatClass), &Pos, "pciclass,");
  AdtAppendHex (CompatClass, sizeof (CompatClass), &Pos, ClassVal, 6U);
  CompatList[CompatCount++] = CompatClass;

  Status = AcAdtSetPropertyStringList (Tree, Node, "compatible", CompatList, CompatCount);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, Node, "vendor-id", (UINT32)Dev->VendorId);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, Node, "device-id", (UINT32)Dev->DeviceId);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, Node, "revision-id", (UINT32)Dev->RevisionId);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, Node, "class-code", ClassVal);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((Dev->SubsystemVendorId != 0U) && (Dev->SubsystemVendorId != 0xFFFFU)) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "subsystem-vendor-id", (UINT32)Dev->SubsystemVendorId);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "subsystem-id", (UINT32)Dev->SubsystemId);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  /* Standard 5-cell PCI configuration-space reg entry: (bdf, 0, 0, 0, 0). */
  BdfCell =
    (((UINT32)Dev->Bus) << 16) | (((UINT32)(Dev->Device & 0x1FU)) << 11) | (((UINT32)(Dev->Function & 0x07U)) << 8);
  ZeroMem (RegBuf, sizeof (RegBuf));
  AdtWriteLe32 (RegBuf + 0U, BdfCell);
  Status = AcAdtSetProperty (Tree, Node, "reg", RegBuf, sizeof (RegBuf));
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (Dev->BarCount > 0U) {
    UINT32 Limit = (Dev->BarCount <= AC_ADT_MAX_PCI_BARS) ? Dev->BarCount : AC_ADT_MAX_PCI_BARS;

    AssignedBytes = 0U;
    for (Idx = 0U; Idx < Limit; Idx++) {
      CONST AC_ADT_PCI_BAR *Bar    = &Dev->Bars[Idx];
      UINT32                BarOff = 0x10U + ((UINT32)Bar->BarIndex * 4U);
      UINT32                PhysHi = 0x80000000U | AdtPciBarSpaceCode (Bar->Flags) | BdfCell | (BarOff & 0xFFU);

      /* ARM64 Apple ADT IOPCIPhysicalAddress order: (physHi, physLo, physMid, lengthLo, lengthHi). */
      AdtWriteLe32 (AssignedBuf + AssignedBytes + 0U, PhysHi);
      AdtWriteLe64 (AssignedBuf + AssignedBytes + 4U, Bar->BaseAddress);
      AdtWriteLe64 (AssignedBuf + AssignedBytes + 12U, Bar->Length);
      AssignedBytes += 20U;
    }

    Status = AcAdtSetProperty (Tree, Node, "assigned-addresses", AssignedBuf, AssignedBytes);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (Dev->InterruptPin != 0U) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "interrupt-pin", (UINT32)Dev->InterruptPin);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (Dev->HasMsi) {
    Status = AcAdtSetProperty (Tree, Node, "msi-capable", NULL, 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (Dev->HasMsix) {
    Status = AcAdtSetProperty (Tree, Node, "msix-capable", NULL, 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  return RETURN_SUCCESS;
}

RETURN_STATUS
AdtPopulatePcieAndDevices (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                           IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  UINT32        Idx;
  UINT32        SubIdx;
  UINT64        SocBase;
  CHAR8         PathBuf[64];
  AC_ADT_NODE  *Node;
  RETURN_STATUS Status;

  SocBase = AdtComputeArmIoBase (Acpi, BootCtx);

  /* 1. PCIe host bridges (/arm-io/pcie<N>) from MCFG + IORT + DSDT/SSDT + UEFI PCIe devices. */
  if (Acpi->HasMcfg) {
    BOOLEAN HasUefiPciEnum = ((BootCtx != NULL) && (BootCtx->PciDevices != NULL) && (BootCtx->PciDeviceCount > 0U));

    for (Idx = 0U; Idx < Acpi->PcieSegmentCount; Idx++) {
      CONST AC_ACPI_PCIE_SEGMENT *Seg = &Acpi->PcieSegments[Idx];
      UINT8                       PcieReg[16];
      UINT8                       BusRange[8];
      UINT64                      BusCount;

      /* Skip PCIe segments explicitly disabled via ACPI _STA (not both Present and Enabled). */
      if (Seg->HasSta && ((Seg->Sta & 0x03U) != 0x03U)) {
        continue;
      }

      /* When UEFI enumerated live PCIe devices, skip inactive/unpowered MCFG segments with zero devices. */
      if (HasUefiPciEnum) {
        BOOLEAN SegHasDevice = FALSE;

        for (SubIdx = 0U; SubIdx < BootCtx->PciDeviceCount; SubIdx++) {
          CONST AC_ADT_PCI_DEVICE *Dev = &BootCtx->PciDevices[SubIdx];
          if ((Dev->Segment == Seg->SegmentGroup) && (Dev->Bus >= Seg->StartBus) && (Dev->Bus <= Seg->EndBus)) {
            SegHasDevice = TRUE;
            break;
          }
        }

        if (!SegHasDevice) {
          continue;
        }
      }

      AdtFormatIndexedPath (PathBuf, "/arm-io/pcie", Idx);
      Status = AcAdtEnsurePath (Tree, PathBuf, &Node);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyString (Tree, Node, "device_type", "pci");
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyString (Tree, Node, "compatible", "pci-host-ecam-generic");
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "#address-cells", 3U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "#size-cells", 2U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "#interrupt-cells", 1U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      BusCount = (Seg->EndBus >= Seg->StartBus) ? ((UINT64)(Seg->EndBus - Seg->StartBus) + 1ULL) : 1ULL;
      AdtWriteLe64 (PcieReg, Seg->BaseAddress - SocBase);
      AdtWriteLe64 (PcieReg + 8U, BusCount << 20);
      Status = AcAdtSetProperty (Tree, Node, "reg", PcieReg, sizeof (PcieReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "segment-group", (UINT32)Seg->SegmentGroup);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      AdtWriteLe32 (BusRange, (UINT32)Seg->StartBus);
      AdtWriteLe32 (BusRange + 4U, (UINT32)Seg->EndBus);
      Status = AcAdtSetProperty (Tree, Node, "bus-range", BusRange, sizeof (BusRange));
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      if (Seg->HasCca && Seg->DmaCoherent) {
        Status = AcAdtSetProperty (Tree, Node, "dma-coherent", NULL, 0U);
        if (RETURN_ERROR (Status)) {
          return Status;
        }
      }

      if (Seg->HasIort) {
        Status = AcAdtSetPropertyU32 (Tree, Node, "iort-its-id", Seg->IortItsId);
        if (RETURN_ERROR (Status)) {
          return Status;
        }
      }

      /* ARM64 Apple ADT 7-cell PCI ranges: (pci_hi, pci_lo, pci_mid, cpu_lo, cpu_hi, size_lo, size_hi).
       * Parent /arm-io translates child_base=0 -> parent_base=SocBase, so cpu address is SocBase-relative. */
      if (Seg->WindowCount > 0U) {
        UINT8  RangesBuf[AC_ACPI_MAX_PCIE_WINDOWS * 28U];
        UINT32 WinLimit = (Seg->WindowCount <= AC_ACPI_MAX_PCIE_WINDOWS) ? Seg->WindowCount : AC_ACPI_MAX_PCIE_WINDOWS;
        UINT32 Bytes    = 0U;

        for (SubIdx = 0U; SubIdx < WinLimit; SubIdx++) {
          CONST AC_ACPI_PCIE_WINDOW *Win       = &Seg->Windows[SubIdx];
          UINT64                     ArmIoAddr = (Win->CpuAddress >= SocBase) ? (Win->CpuAddress - SocBase) : 0ULL;

          AdtWriteLe32 (RangesBuf + Bytes + 0U, AdtPciWindowSpaceCode (Win->Type));
          AdtWriteLe64 (RangesBuf + Bytes + 4U, Win->PciAddress);
          AdtWriteLe64 (RangesBuf + Bytes + 12U, ArmIoAddr);
          AdtWriteLe64 (RangesBuf + Bytes + 20U, Win->Length);
          Bytes += 28U;
        }

        Status = AcAdtSetProperty (Tree, Node, "ranges", RangesBuf, Bytes);
        if (RETURN_ERROR (Status)) {
          return Status;
        }
      }

      /* PCI interrupt-map: use 1-cell vAIC SPIs when EL2 virtual AIC is active, else 3-cell GIC. */
      if (Seg->PrtCount > 0U) {
        BOOLEAN UseAic = ((BootCtx != NULL) && (BootCtx->VirtualMmioBase != 0ULL));
        UINT8   MapBuf[AC_ACPI_MAX_PCIE_PRT * 32U];
        UINT8   MaskBuf[16];
        UINT32  PrtLimit = (Seg->PrtCount <= AC_ACPI_MAX_PCIE_PRT) ? Seg->PrtCount : AC_ACPI_MAX_PCIE_PRT;
        UINT32  Bytes    = 0U;
        UINT32  PinSpis[4];
        BOOLEAN HasPinSpi[4];

        ZeroMem (PinSpis, sizeof (PinSpis));
        ZeroMem (HasPinSpi, sizeof (HasPinSpi));

        AdtWriteLe32 (MaskBuf + 0U, 0x0000F800U); /* Device number bits [15:11] */
        AdtWriteLe32 (MaskBuf + 4U, 0U);
        AdtWriteLe32 (MaskBuf + 8U, 0U);
        AdtWriteLe32 (MaskBuf + 12U, 0x00000007U); /* Interrupt pin (1..4) */
        Status = AcAdtSetProperty (Tree, Node, "interrupt-map-mask", MaskBuf, sizeof (MaskBuf));
        if (RETURN_ERROR (Status)) {
          return Status;
        }

        for (SubIdx = 0U; SubIdx < PrtLimit; SubIdx++) {
          CONST AC_ACPI_PCIE_PRT_ENTRY *Prt     = &Seg->Prt[SubIdx];
          UINT32                        DevCell = ((UINT32)(Prt->Device & 0x1FU)) << 11;

          AdtWriteLe32 (MapBuf + Bytes + 0U, DevCell);
          AdtWriteLe32 (MapBuf + Bytes + 4U, 0U);
          AdtWriteLe32 (MapBuf + Bytes + 8U, 0U);
          AdtWriteLe32 (MapBuf + Bytes + 12U, (UINT32)Prt->Pin + 1U);
          if (UseAic) {
            UINT32 Spi = (Prt->Gsiv >= 32U) ? (Prt->Gsiv - 32U) : Prt->Gsiv;

            AdtWriteLe32 (MapBuf + Bytes + 16U, ADT_AIC_PHANDLE);
            AdtWriteLe32 (MapBuf + Bytes + 20U, Spi);
            Bytes += 24U;

            if ((Prt->Pin < 4U) && !HasPinSpi[Prt->Pin]) {
              PinSpis[Prt->Pin]   = Spi;
              HasPinSpi[Prt->Pin] = TRUE;
            }
          } else {
            AdtWriteLe32 (MapBuf + Bytes + 16U, ADT_GIC_PHANDLE);
            AdtEncodeGicInterrupt3 (MapBuf + Bytes + 20U, Prt->Gsiv, Prt->Flags);
            Bytes += 32U;
          }
        }

        Status = AcAdtSetProperty (Tree, Node, "interrupt-map", MapBuf, Bytes);
        if (RETURN_ERROR (Status)) {
          return Status;
        }

        if (UseAic) {
          UINT8  IrqBuf[16];
          UINT32 IrqBytes = 0U;
          UINT32 PinIdx;

          for (PinIdx = 0U; PinIdx < 4U; PinIdx++) {
            if (HasPinSpi[PinIdx]) {
              AdtWriteLe32 (IrqBuf + IrqBytes, PinSpis[PinIdx]);
              IrqBytes += 4U;
            }
          }

          if (IrqBytes > 0U) {
            Status = AcAdtSetPropertyU32 (Tree, Node, "interrupt-parent", ADT_AIC_PHANDLE);
            if (RETURN_ERROR (Status)) {
              return Status;
            }

            Status = AcAdtSetProperty (Tree, Node, "interrupts", IrqBuf, IrqBytes);
            if (RETURN_ERROR (Status)) {
              return Status;
            }
          }
        }
      }

      /* Attach live UEFI-enumerated PCIe devices belonging to this segment/bus range. */
      if ((BootCtx != NULL) && (BootCtx->PciDevices != NULL) && (BootCtx->PciDeviceCount > 0U)) {
        for (SubIdx = 0U; SubIdx < BootCtx->PciDeviceCount; SubIdx++) {
          CONST AC_ADT_PCI_DEVICE *Dev = &BootCtx->PciDevices[SubIdx];

          if ((Dev->Segment == Seg->SegmentGroup) && (Dev->Bus >= Seg->StartBus) && (Dev->Bus <= Seg->EndBus)) {
            Status = AdtPopulatePciChildDevice (Tree, PathBuf, Dev);
            if (RETURN_ERROR (Status)) {
              return Status;
            }
          }
        }
      }
    }
  }

  /* 2. Generic ACPI platform peripherals (/arm-io/acpi-dev<N>) extracted from DSDT/SSDT. */
  for (Idx = 0U; (Idx < Acpi->PlatformDeviceCount) && (Idx < AC_ACPI_MAX_PLATFORM_DEVS); Idx++) {
    CONST AC_ACPI_PLATFORM_DEVICE *Dev = &Acpi->PlatformDevices[Idx];
    CONST CHAR8                   *CompatList[2];
    UINT32                         CompatCount;

    AdtFormatIndexedPath (PathBuf, "/arm-io/acpi-dev", Idx);
    Status = AcAdtEnsurePath (Tree, PathBuf, &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    CompatCount = 0U;
    if (Dev->Hid[0] != '\0') {
      Status = AcAdtSetPropertyString (Tree, Node, "acpi-hid", Dev->Hid);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      CompatList[CompatCount++] = Dev->Hid;
    }

    if (Dev->Cid[0] != '\0') {
      Status = AcAdtSetPropertyString (Tree, Node, "acpi-cid", Dev->Cid);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      CompatList[CompatCount++] = Dev->Cid;
    }

    if (CompatCount > 0U) {
      Status = AcAdtSetPropertyStringList (Tree, Node, "compatible", CompatList, CompatCount);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Dev->Uid[0] != '\0') {
      Status = AcAdtSetPropertyString (Tree, Node, "acpi-uid", Dev->Uid);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Dev->Name[0] != '\0') {
      Status = AcAdtSetPropertyString (Tree, Node, "acpi-name", Dev->Name);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Dev->HasCca && Dev->DmaCoherent) {
      Status = AcAdtSetProperty (Tree, Node, "dma-coherent", NULL, 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Dev->MmioCount > 0U) {
      UINT8  RegBuf[AC_ACPI_MAX_DEV_MMIO * 16U];
      UINT32 MmioLimit = (Dev->MmioCount <= AC_ACPI_MAX_DEV_MMIO) ? Dev->MmioCount : AC_ACPI_MAX_DEV_MMIO;
      UINT32 Bytes     = 0U;

      for (SubIdx = 0U; SubIdx < MmioLimit; SubIdx++) {
        AdtWriteLe64 (RegBuf + Bytes + 0U, Dev->Mmio[SubIdx].BaseAddress - SocBase);
        AdtWriteLe64 (RegBuf + Bytes + 8U, Dev->Mmio[SubIdx].Length);
        Bytes += 16U;
      }

      Status = AcAdtSetProperty (Tree, Node, "reg", RegBuf, Bytes);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Dev->IrqCount > 0U) {
      UINT8  IrqBuf[AC_ACPI_MAX_DEV_IRQS * 12U];
      UINT32 IrqLimit = (Dev->IrqCount <= AC_ACPI_MAX_DEV_IRQS) ? Dev->IrqCount : AC_ACPI_MAX_DEV_IRQS;
      UINT32 Bytes    = 0U;

      for (SubIdx = 0U; SubIdx < IrqLimit; SubIdx++) {
        AdtEncodeGicInterrupt3 (IrqBuf + Bytes, Dev->Irqs[SubIdx].Gsiv, Dev->Irqs[SubIdx].Flags);
        Bytes += 12U;
      }

      Status = AcAdtSetProperty (Tree, Node, "interrupts", IrqBuf, Bytes);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      if (Acpi->HasMadt && Acpi->Gic.HasGicd) {
        Status = AcAdtSetPropertyU32 (Tree, Node, "interrupt-parent", ADT_GIC_PHANDLE);
        if (RETURN_ERROR (Status)) {
          return Status;
        }
      }
    }
  }

  return RETURN_SUCCESS;
}
