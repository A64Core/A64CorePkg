/** @file
  ADT /arm-io bus root (1:1 identity ranges), GIC, Generic Timer, and UART synthesis.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

STATIC
UINT32
AdtGtdtFlagsToAcpiIrqFlags (IN UINT32 GtdtFlags)
{
  UINT32 Out = 0U;

  /* ACPI GTDT timer interrupt flags: bit 0 = edge-triggered, bit 1 = active-low. */
  if ((GtdtFlags & 1U) != 0U) {
    Out |= AC_ACPI_IRQ_FLAG_EDGE;
  }

  if ((GtdtFlags & 2U) != 0U) {
    Out |= AC_ACPI_IRQ_FLAG_ACTIVE_LOW;
  }

  return Out;
}

UINT64
AdtComputeArmIoBase (IN CONST AC_ACPI_PLATFORM_INFO *Acpi, IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  UINT64 MinBase;
  UINT32 Idx;
  UINT32 SubIdx;

  MinBase = MAX_UINT64;

  if (Acpi->HasMadt && Acpi->Gic.HasGicd && (Acpi->Gic.GicdBaseAddress != 0ULL)) {
    if (Acpi->Gic.GicdBaseAddress < MinBase) {
      MinBase = Acpi->Gic.GicdBaseAddress;
    }

    for (Idx = 0U; Idx < Acpi->Gic.GicrRangeCount; Idx++) {
      if ((Acpi->Gic.GicrRanges[Idx].BaseAddress != 0ULL) && (Acpi->Gic.GicrRanges[Idx].BaseAddress < MinBase)) {
        MinBase = Acpi->Gic.GicrRanges[Idx].BaseAddress;
      }
    }

    for (Idx = 0U; Idx < Acpi->Gic.ItsCount; Idx++) {
      if ((Acpi->Gic.Its[Idx].BaseAddress != 0ULL) && (Acpi->Gic.Its[Idx].BaseAddress < MinBase)) {
        MinBase = Acpi->Gic.Its[Idx].BaseAddress;
      }
    }
  }

  if (Acpi->HasSerial && (Acpi->Serial.BaseAddress != 0ULL) && (Acpi->Serial.BaseAddress < MinBase)) {
    MinBase = Acpi->Serial.BaseAddress;
  }

  if (Acpi->HasMcfg) {
    for (Idx = 0U; Idx < Acpi->PcieSegmentCount; Idx++) {
      if ((Acpi->PcieSegments[Idx].BaseAddress != 0ULL) && (Acpi->PcieSegments[Idx].BaseAddress < MinBase)) {
        MinBase = Acpi->PcieSegments[Idx].BaseAddress;
      }
    }
  }

  for (Idx = 0U; (Idx < Acpi->PlatformDeviceCount) && (Idx < AC_ACPI_MAX_PLATFORM_DEVS); Idx++) {
    for (SubIdx = 0U; (SubIdx < Acpi->PlatformDevices[Idx].MmioCount) && (SubIdx < AC_ACPI_MAX_DEV_MMIO); SubIdx++) {
      UINT64 Addr = Acpi->PlatformDevices[Idx].Mmio[SubIdx].BaseAddress;

      if ((Addr != 0ULL) && (Addr < MinBase)) {
        MinBase = Addr;
      }
    }
  }

  if ((BootCtx != NULL) && (BootCtx->VirtualMmioBase != 0ULL) && (BootCtx->VirtualMmioBase < MinBase)) {
    MinBase = BootCtx->VirtualMmioBase;
  }

  if ((BootCtx != NULL) && (BootCtx->MinArmIoPhysBase != 0ULL) && (BootCtx->MinArmIoPhysBase < MinBase)) {
    MinBase = BootCtx->MinArmIoPhysBase;
  }

  if (MinBase == MAX_UINT64) {
    return 0x01000000ULL;
  }

  if (MinBase >= 0x00100000ULL) {
    return MinBase & ~0xFFFFFULL;
  }

  if (MinBase >= 0x1000ULL) {
    return MinBase & ~0xFFFULL;
  }

  return 0x1000ULL;
}

RETURN_STATUS
AdtPopulateArmIoCore (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                      IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  AC_ADT_NODE  *ArmIoNode;
  AC_ADT_NODE  *Node;
  CONST VOID   *ExistingData;
  UINT32        ExistingSize;
  UINT32        Idx;
  UINT64        SocBase;
  CONST CHAR8  *ArmIoCompat;
  RETURN_STATUS Status;

  SocBase = AdtComputeArmIoBase (Acpi, BootCtx);

  Status = AcAdtEnsurePath (Tree, "/arm-io", &ArmIoNode);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, ArmIoNode, "#address-cells", 2U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, ArmIoNode, "#size-cells", 2U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (AcAdtGetProperty (ArmIoNode, "device_type", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, ArmIoNode, "device_type", "arm-io");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  ArmIoCompat =
    ((BootCtx != NULL) && (BootCtx->Platform.ArmIoCompatible != NULL) && (BootCtx->Platform.ArmIoCompatible[0] != '\0'))
      ? BootCtx->Platform.ArmIoCompatible
      : "arm-io,generic";
  if ((BootCtx != NULL) && (BootCtx->Platform.ArmIoCompatible != NULL) &&
      (BootCtx->Platform.ArmIoCompatible[0] != '\0')) {
    Status = AcAdtSetPropertyString (Tree, ArmIoNode, "compatible", ArmIoCompat);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (AcAdtGetProperty (ArmIoNode, "compatible", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, ArmIoNode, "compatible", ArmIoCompat);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  /*
   * Use Apple's native /arm-io ranges convention (child_base = 0, parent_base = SocBase):
   *  1. XNU PE_arm_get_soc_base_phys() reads ranges[1] = SocBase (!= 0),
   *  2. pe_arm_map_interrupt_controller() computes reg[0] + ranges[1] == exact physical addr,
   *  3. IOKit ranges translation parent + (reg - child) evaluates to SocBase + reg == exact physical addr.
   */
  if (AcAdtGetProperty (ArmIoNode, "ranges", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    UINT8  Ranges[24];
    UINT64 Span = (SocBase < 0x10000000000ULL) ? (0x10000000000ULL - SocBase) : 0x10000000000ULL;

    AdtWriteLe64 (Ranges + 0U, 0ULL);
    AdtWriteLe64 (Ranges + 8U, SocBase);
    AdtWriteLe64 (Ranges + 16U, Span);
    Status = AcAdtSetProperty (Tree, ArmIoNode, "ranges", Ranges, sizeof (Ranges));
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if ((BootCtx != NULL) && (BootCtx->VirtualMmioBase != 0ULL)) {
    if (AcAdtGetProperty (ArmIoNode, "reg", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
      UINT8 ArmIoReg[32];

      AdtWriteLe64 (ArmIoReg + 0U, BootCtx->VirtualMmioBase + 0x1D0000ULL);
      AdtWriteLe64 (ArmIoReg + 8U, 0x1000ULL);
      AdtWriteLe64 (ArmIoReg + 16U, BootCtx->VirtualMmioBase + 0x1D1000ULL);
      AdtWriteLe64 (ArmIoReg + 24U, 0x1000ULL);
      Status = AcAdtSetProperty (Tree, ArmIoNode, "reg", ArmIoReg, sizeof (ArmIoReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (AcAdtGetProperty (ArmIoNode, "no-clock-gate", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
      Status = AcAdtSetProperty (Tree, ArmIoNode, "no-clock-gate", NULL, 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (AcAdtGetProperty (ArmIoNode, "no-power-gate", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
      Status = AcAdtSetProperty (Tree, ArmIoNode, "no-power-gate", NULL, 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (AcAdtGetProperty (ArmIoNode, "usbphy-frequency", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
      Status = AcAdtSetPropertyU32 (Tree, ArmIoNode, "usbphy-frequency", 24000000U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  /* /arm-io/gic */
  if (Acpi->HasMadt && Acpi->Gic.HasGicd) {
    UINT8        GicReg[(1U + AC_ACPI_MAX_GICR_RANGES) * 16U];
    UINT32       RegBytes;
    CONST CHAR8 *GicCompat[2];

    Status = AcAdtEnsurePath (Tree, "/arm-io/gic", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Acpi->Gic.GicVersion >= 3U) {
      GicCompat[0] = "arm,gic-v3";
      GicCompat[1] = "arm,gic";
    } else {
      GicCompat[0] = "arm,gic-400";
      GicCompat[1] = "arm,cortex-a15-gic";
    }

    Status = AcAdtSetPropertyStringList (Tree, Node, "compatible", GicCompat, 2U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "AAPL,phandle", ADT_GIC_PHANDLE);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "phandle", ADT_GIC_PHANDLE);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "#interrupt-cells", 3U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetProperty (Tree, Node, "interrupt-controller", NULL, 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "gic-version", (UINT32)Acpi->Gic.GicVersion);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    AdtWriteLe64 (GicReg, Acpi->Gic.GicdBaseAddress - SocBase);
    AdtWriteLe64 (GicReg + 8U, 0x10000ULL);
    RegBytes = 16U;

    for (Idx = 0U; Idx < Acpi->Gic.GicrRangeCount; Idx++) {
      AdtWriteLe64 (GicReg + RegBytes, Acpi->Gic.GicrRanges[Idx].BaseAddress - SocBase);
      AdtWriteLe64 (GicReg + RegBytes + 8U, (UINT64)Acpi->Gic.GicrRanges[Idx].Length);
      RegBytes += 16U;
    }

    Status = AcAdtSetProperty (Tree, Node, "reg", GicReg, RegBytes);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Acpi->Gic.ItsCount > 0U) {
      UINT8  ItsReg[AC_ACPI_MAX_GIC_ITS * 16U];
      UINT32 ItsBytes;

      ItsBytes = 0U;
      for (Idx = 0U; Idx < Acpi->Gic.ItsCount; Idx++) {
        AdtWriteLe64 (ItsReg + ItsBytes, Acpi->Gic.Its[Idx].BaseAddress);
        AdtWriteLe64 (ItsReg + ItsBytes + 8U, 0x20000ULL);
        ItsBytes += 16U;
      }

      Status = AcAdtSetProperty (Tree, Node, "its-reg", ItsReg, ItsBytes);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  /* /arm-io/timer (standard ARMv8 architected timer order: sec-phys, ns-phys, virt, hyp). */
  if (Acpi->HasGtdt) {
    UINT8 TimerIrqs[48];

    Status = AcAdtEnsurePath (Tree, "/arm-io/timer", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "compatible", "arm,armv8-timer");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    AdtEncodeGicInterrupt3 (TimerIrqs + 0U, Acpi->Timer.SecureEl1Gsiv,
                            AdtGtdtFlagsToAcpiIrqFlags (Acpi->Timer.SecureEl1Flags));
    AdtEncodeGicInterrupt3 (TimerIrqs + 12U, Acpi->Timer.NonSecureEl1Gsiv,
                            AdtGtdtFlagsToAcpiIrqFlags (Acpi->Timer.NonSecureEl1Flags));
    AdtEncodeGicInterrupt3 (TimerIrqs + 24U, Acpi->Timer.VirtualTimerGsiv,
                            AdtGtdtFlagsToAcpiIrqFlags (Acpi->Timer.VirtualTimerFlags));
    AdtEncodeGicInterrupt3 (TimerIrqs + 36U, Acpi->Timer.NonSecureEl2Gsiv,
                            AdtGtdtFlagsToAcpiIrqFlags (Acpi->Timer.NonSecureEl2Flags));

    Status = AcAdtSetProperty (Tree, Node, "interrupts", TimerIrqs, sizeof (TimerIrqs));
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Acpi->HasMadt && Acpi->Gic.HasGicd) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "interrupt-parent", ADT_GIC_PHANDLE);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((Acpi->Timer.CntControlBase != 0ULL) && (Acpi->Timer.CntControlBase != MAX_UINT64)) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "cnt-control-base", Acpi->Timer.CntControlBase);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((Acpi->Timer.CntReadBase != 0ULL) && (Acpi->Timer.CntReadBase != MAX_UINT64)) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "cnt-read-base", Acpi->Timer.CntReadBase);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  /* /arm-io/uart0 */
  if (Acpi->HasSerial) {
    UINT8        UartReg[16];
    UINT64       UartSize;
    CONST CHAR8 *UartCompat[2];
    UINT32       CompatCount;

    Status = AcAdtEnsurePath (Tree, "/arm-io/uart0", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "device_type", "serial");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    switch (Acpi->Serial.InterfaceType) {
      case AC_ACPI_UART_PL011:
        UartCompat[0] = "arm,pl011";
        UartCompat[1] = "arm,primecell";
        CompatCount   = 2U;
        break;
      case AC_ACPI_UART_SBSA:
        UartCompat[0] = "arm,sbsa-uart";
        CompatCount   = 1U;
        break;
      case AC_ACPI_UART_16550:
      case AC_ACPI_UART_16550_GA:
        UartCompat[0] = "ns16550a";
        CompatCount   = 1U;
        break;
      case AC_ACPI_UART_QCOM:
        UartCompat[0] = "qcom,geni-debug-uart";
        CompatCount   = 1U;
        break;
      default:
        UartCompat[0] = "serial,generic";
        CompatCount   = 1U;
        break;
    }

    Status = AcAdtSetPropertyStringList (Tree, Node, "compatible", UartCompat, CompatCount);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    UartSize = (Acpi->Serial.AddressSize != 0U) ? (UINT64)Acpi->Serial.AddressSize : 0x1000ULL;
    AdtWriteLe64 (UartReg, Acpi->Serial.BaseAddress - SocBase);
    AdtWriteLe64 (UartReg + 8U, UartSize);

    Status = AcAdtSetProperty (Tree, Node, "reg", UartReg, sizeof (UartReg));
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "interface-type", (UINT32)Acpi->Serial.InterfaceType);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Acpi->Serial.BaudRate != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "baud-rate", Acpi->Serial.BaudRate);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Acpi->Serial.InterruptGsiv != 0U) {
      UINT8 IrqSpec[12];

      AdtEncodeGicInterrupt3 (IrqSpec, Acpi->Serial.InterruptGsiv, 0U);
      Status = AcAdtSetProperty (Tree, Node, "interrupts", IrqSpec, sizeof (IrqSpec));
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

  /*
   * When the EL2 monitor virtual MMIO window is active, synthesize:
   *  1. /arm-io/aic (virtual Apple Interrupt Controller v1 backed by EL2 Stage-2 MMIO),
   *  2. /arm-io/sep/iop-sep-nub/InvalidateHmac (virtual AP SIO register block for early lockdown).
   * SEP parent nodes intentionally omit compatible strings so no SEP mailbox driver binds.
   */
  if ((BootCtx != NULL) && (BootCtx->VirtualMmioBase != 0ULL)) {
    UINT8  AicReg[16];
    UINT8  IpidMask[124];
    UINT32 MainCpus;
    UINT8  RegBlock[16];

    MainCpus = (Acpi->CpuCount > 0U) ? Acpi->CpuCount : 1U;
    if (MainCpus > 32U) {
      MainCpus = 32U;
    }

    Status = AcAdtEnsurePath (Tree, "/arm-io/aic", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "compatible", "aic,1");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "device_type", "interrupt-controller");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "interrupt-controller", "master");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "AAPL,phandle", ADT_AIC_PHANDLE);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "phandle", ADT_AIC_PHANDLE);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "#interrupt-cells", 1U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "aic-version", 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "#main-cpus", MainCpus);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    ZeroMem (IpidMask, sizeof (IpidMask));
    Status = AcAdtSetProperty (Tree, Node, "ipid-mask", IpidMask, sizeof (IpidMask));
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    AdtWriteLe64 (AicReg + 0U, (BootCtx->VirtualMmioBase + 0x1E0000ULL) - SocBase);
    AdtWriteLe64 (AicReg + 8U, 0x10000ULL);
    Status = AcAdtSetProperty (Tree, Node, "reg", AicReg, sizeof (AicReg));
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    /* /arm-io/ac-smp (virtual SMP doorbell for AcArmSmp function-enable_core provider) */
    {
      UINT8 SmpReg[16];

      Status = AcAdtEnsurePath (Tree, "/arm-io/ac-smp", &Node);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyString (Tree, Node, "compatible", "a64core,arm-smp");
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyString (Tree, Node, "device_type", "ac-smp");
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "AAPL,phandle", ADT_SMP_PHANDLE);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "phandle", ADT_SMP_PHANDLE);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      AdtWriteLe64 (SmpReg + 0U, (BootCtx->VirtualMmioBase + 0x1F0000ULL) - SocBase);
      AdtWriteLe64 (SmpReg + 8U, 0x1000ULL);
      Status = AcAdtSetProperty (Tree, Node, "reg", SmpReg, sizeof (SmpReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    Status = AcAdtEnsurePath (Tree, "/arm-io/sep/iop-sep-nub/InvalidateHmac", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "config", 1U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    AdtWriteLe64 (RegBlock + 0U, BootCtx->VirtualMmioBase + 0x1FC000ULL);
    AdtWriteLe64 (RegBlock + 8U, 0x1000ULL);
    Status = AcAdtSetProperty (Tree, Node, "reg-block", RegBlock, sizeof (RegBlock));
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU64 (Tree, Node, "sio-hmac1-offset", 0ULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU64 (Tree, Node, "sio-hmac1-disable-mask", 1ULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  return RETURN_SUCCESS;
}
