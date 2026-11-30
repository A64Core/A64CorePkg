/** @file
  ADT /cpus topology synthesis from ACPI MADT GICC and PPTT.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

RETURN_STATUS
AdtPopulateCpus (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                 IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  AC_ADT_NODE  *CpusNode;
  AC_ADT_NODE  *Node;
  UINT32        Idx;
  UINT32        BootCpuIdx;
  BOOLEAN       AllAff0Zero;
  UINT64        MtClusterKeys[AC_ACPI_MAX_CPUS];
  UINT32        MtClusterCount;
  UINT32        CoreCounts[AC_ACPI_MAX_CPUS];
  UINT8         MinEffClass;
  UINT8         MaxEffClass;
  BOOLEAN       HasHeteroEff;
  CHAR8         PathBuf[64];
  RETURN_STATUS Status;

  Status = AcAdtEnsurePath (Tree, "/cpus", &CpusNode);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CpusNode, "#address-cells", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CpusNode, "#size-cells", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (Acpi->CpuCount == 0U) {
    return RETURN_SUCCESS;
  }

  BootCpuIdx     = 0U;
  AllAff0Zero    = (Acpi->CpuCount > 1U) ? TRUE : FALSE;
  MtClusterCount = 0U;
  MinEffClass    = 0xFFU;
  MaxEffClass    = 0U;
  ZeroMem (MtClusterKeys, sizeof (MtClusterKeys));
  ZeroMem (CoreCounts, sizeof (CoreCounts));

  if ((BootCtx != NULL) && (BootCtx->BootCpuMpidr != 0ULL)) {
    UINT64 BootAff = BootCtx->BootCpuMpidr & 0xFF00FFFFFFULL;

    for (Idx = 0U; Idx < Acpi->CpuCount; Idx++) {
      if ((Acpi->Cpus[Idx].Mpidr & 0xFF00FFFFFFULL) == BootAff) {
        BootCpuIdx = Idx;
        break;
      }
    }
  }

  for (Idx = 0U; Idx < Acpi->CpuCount; Idx++) {
    UINT8 Eff = Acpi->Cpus[Idx].PowerEfficiencyClass;

    if ((Acpi->Cpus[Idx].Mpidr & 0xFFULL) != 0ULL) {
      AllAff0Zero = FALSE;
    }

    if (Eff < MinEffClass) {
      MinEffClass = Eff;
    }

    if (Eff > MaxEffClass) {
      MaxEffClass = Eff;
    }
  }

  HasHeteroEff = (MaxEffClass > MinEffClass);

  for (Idx = 0U; Idx < Acpi->CpuCount; Idx++) {
    CONST AC_ACPI_CPU_INFO *Cpu = &Acpi->Cpus[Idx];
    UINT32                  ClusterId;
    UINT32                  CoreInCluster;
    UINT64                  AdtReg;
    CONST CHAR8            *ClusterType;
    UINT64                  CpuClk;

    if (AllAff0Zero) {
      UINT64 RawCluster =
        (((Cpu->Mpidr >> 16) & 0xFFULL) << 8) | (HasHeteroEff ? (UINT64)Cpu->PowerEfficiencyClass : 0ULL);
      UINT32 KeyIdx;

      ClusterId = 0U;
      for (KeyIdx = 0U; KeyIdx < MtClusterCount; KeyIdx++) {
        if (MtClusterKeys[KeyIdx] == RawCluster) {
          ClusterId = KeyIdx;
          break;
        }
      }

      if (KeyIdx == MtClusterCount) {
        ClusterId                       = MtClusterCount;
        MtClusterKeys[MtClusterCount++] = RawCluster;
      }

      CoreInCluster = (ClusterId < AC_ACPI_MAX_CPUS) ? (CoreCounts[ClusterId]++) : Idx;
      AdtReg        = (((UINT64)ClusterId & 0xFFULL) << 8) | ((UINT64)CoreInCluster & 0xFFULL);
    } else {
      ClusterId     = Cpu->ClusterId;
      CoreInCluster = (ClusterId < AC_ACPI_MAX_CPUS) ? (CoreCounts[ClusterId]++) : Idx;
      AdtReg        = Cpu->Mpidr;
    }

    /* Classify efficiency vs performance clusters when MADT reports heterogeneous efficiency classes. */
    ClusterType = (HasHeteroEff && (Cpu->PowerEfficiencyClass == MinEffClass)) ? "E" : "P";

    AdtFormatIndexedPath (PathBuf, "/cpus/cpu", Idx);
    Status = AcAdtEnsurePath (Tree, PathBuf, &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "device_type", "cpu");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "compatible", "arm,armv8");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    /* Only the boot CPU must report "running"; secondary CPUs report "standby". */
    Status = AcAdtSetPropertyString (Tree, Node, "state", (Idx == BootCpuIdx) ? "running" : "standby");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "cpu-id", Idx);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "logical-cpu-id", Idx);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "cluster-id", ClusterId);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "cluster-type", ClusterType);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "die-id", 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "die-cluster-id", ClusterId);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "cluster-core-id", CoreInCluster);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "l2-cache-id", ClusterId);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "l3-cache-id", 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU32 (Tree, Node, "reg", (UINT32)AdtReg);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if ((BootCtx != NULL) && (BootCtx->VirtualMmioBase != 0ULL)) {
      UINT8  CpuImplReg[16];
      UINT8  AccImplReg[16];
      UINT8  CpmImplReg[16];
      UINT64 CpuImplPhys = BootCtx->VirtualMmioBase + ((UINT64)(Idx & 0xFU) * 0x10000ULL);
      UINT64 AccImplPhys = BootCtx->VirtualMmioBase + 0x100000ULL + ((UINT64)(ClusterId & 0x7U) * 0x10000ULL);
      UINT64 CpmImplPhys = BootCtx->VirtualMmioBase + 0x180000ULL + ((UINT64)(ClusterId & 0x7U) * 0x10000ULL);

      AdtWriteLe64 (CpuImplReg + 0U, CpuImplPhys);
      AdtWriteLe64 (CpuImplReg + 8U, 0x10000ULL);
      Status = AcAdtSetProperty (Tree, Node, "cpu-impl-reg", CpuImplReg, sizeof (CpuImplReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      AdtWriteLe64 (AccImplReg + 0U, AccImplPhys);
      AdtWriteLe64 (AccImplReg + 8U, 0x10000ULL);
      Status = AcAdtSetProperty (Tree, Node, "acc-impl-reg", AccImplReg, sizeof (AccImplReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      AdtWriteLe64 (CpmImplReg + 0U, CpmImplPhys);
      AdtWriteLe64 (CpmImplReg + 8U, 0x10000ULL);
      Status = AcAdtSetProperty (Tree, Node, "cpm-impl-reg", CpmImplReg, sizeof (CpmImplReg));
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      /*
       * Provide a single interrupt specifier referencing virtual AIC so XNU's
       * AppleARMSMP finds IOInterruptSpecifiers without registering legacy
       * 3-entry AIC IPIs or PMI handlers (Fast IPI is virtualized in EL2).
       */
      Status = AcAdtSetPropertyU32 (Tree, Node, "interrupt-parent", ADT_AIC_PHANDLE);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "interrupts", 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      /* Use Apple Fast IPI (virtualized via EL2 + GICv3 SGI) on all CPUs, and AcArmSmp enable_core on secondaries. */
      Status = AcAdtSetProperty (Tree, Node, "no-aic-ipi-required", NULL, 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      if (Idx != BootCpuIdx) {
        UINT8 EnableCoreFn[12];

        AdtWriteLe32 (EnableCoreFn + 0U, ADT_SMP_PHANDLE);
        AdtWriteLe32 (EnableCoreFn + 4U, 0x436F7265U); /* 'Core' */
        AdtWriteLe32 (EnableCoreFn + 8U, Idx);
        Status = AcAdtSetProperty (Tree, Node, "function-enable_core", EnableCoreFn, sizeof (EnableCoreFn));
        if (RETURN_ERROR (Status)) {
          return Status;
        }
      }
    }

    if ((BootCtx != NULL) && (BootCtx->TimebaseFrequency != 0ULL)) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "timebase-frequency", BootCtx->TimebaseFrequency);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU64 (Tree, Node, "fixed-frequency", BootCtx->TimebaseFrequency);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    CpuClk = ((BootCtx != NULL) && (BootCtx->ClockFrequency != 0ULL)) ? BootCtx->ClockFrequency : 2400000000ULL;
    Status = AcAdtSetPropertyU64 (Tree, Node, "clock-frequency", CpuClk);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU64 (Tree, Node, "bus-frequency", 1000000000ULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU64 (Tree, Node, "memory-frequency", 1000000000ULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyU64 (Tree, Node, "peripheral-frequency", 1000000000ULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Acpi->HasFadt && Acpi->PsciCompliant) {
      Status = AcAdtSetPropertyString (Tree, Node, "enable-method", "psci");
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Cpu->L1ICacheSize != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "icache-size", Cpu->L1ICacheSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Cpu->L1DCacheSize != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "dcache-size", Cpu->L1DCacheSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Cpu->L2CacheSize != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "l2-cache-size", Cpu->L2CacheSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Cpu->L3CacheSize != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "l3-cache-size", Cpu->L3CacheSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (Cpu->CacheLineSize != 0U) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "cache-line-size", (UINT32)Cpu->CacheLineSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  return RETURN_SUCCESS;
}
