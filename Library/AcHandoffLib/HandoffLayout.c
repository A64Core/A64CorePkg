/** @file
  Pure BASE layout, XNU ARM64 boot_args, and EL2 Monitor handoff builders.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Library/AcHandoffLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

STATIC_ASSERT (sizeof (AC_XNU_BOOT_ARGS) == AC_XNU_BOOT_ARGS_SIZE, "AC_XNU_BOOT_ARGS ABI size mismatch");
STATIC_ASSERT (sizeof (AC_MONITOR_IMAGE_HEADER) == AC_MONITOR_HEADER_SIZE, "AC_MONITOR_IMAGE_HEADER ABI size mismatch");
STATIC_ASSERT (sizeof (AC_MONITOR_MMIO_OP) == AC_MONITOR_MMIO_OP_SIZE, "AC_MONITOR_MMIO_OP ABI size mismatch");
STATIC_ASSERT (sizeof (AC_MONITOR_HANDOFF) == AC_MONITOR_HANDOFF_SIZE, "AC_MONITOR_HANDOFF ABI size mismatch");

STATIC
inline UINT32
HandoffReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline UINT64
HandoffReadLe64 (IN CONST UINT8 *Ptr)
{
  return ((UINT64)HandoffReadLe32 (Ptr)) | (((UINT64)HandoffReadLe32 (Ptr + 4U)) << 32);
}

STATIC
BOOLEAN
HandoffAlignUp16K (IN UINT64 Value, OUT UINT64 *AlignedOut)
{
  if (Value > (MAX_UINT64 - (AC_HANDOFF_PAGE_SIZE - 1ULL))) {
    return FALSE;
  }

  *AlignedOut = (Value + (AC_HANDOFF_PAGE_SIZE - 1ULL)) & ~(AC_HANDOFF_PAGE_SIZE - 1ULL);
  return TRUE;
}

/**
  Validate an A64CoreMonitor raw binary image and extract its header.
**/
RETURN_STATUS
EFIAPI
AcHandoffValidateMonitorImage (IN CONST VOID *RawData, IN UINTN RawSize, OUT AC_MONITOR_IMAGE_HEADER *HeaderOut)
{
  CONST UINT8 *Bytes;

  if ((RawData == NULL) || (HeaderOut == NULL) || (RawSize < AC_MONITOR_HEADER_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes = (CONST UINT8 *)RawData;
  ZeroMem (HeaderOut, sizeof (AC_MONITOR_IMAGE_HEADER));

  HeaderOut->Magic       = HandoffReadLe32 (Bytes + 0U);
  HeaderOut->Version     = HandoffReadLe32 (Bytes + 4U);
  HeaderOut->HeaderSize  = HandoffReadLe32 (Bytes + 8U);
  HeaderOut->EntryOffset = HandoffReadLe32 (Bytes + 12U);
  HeaderOut->ImageSize   = HandoffReadLe64 (Bytes + 16U);
  HeaderOut->MemorySize  = HandoffReadLe64 (Bytes + 24U);
  HeaderOut->Flags       = HandoffReadLe64 (Bytes + 32U);

  if (HeaderOut->Magic != AC_MONITOR_IMAGE_MAGIC) {
    return RETURN_INVALID_PARAMETER;
  }

  if (HeaderOut->Version != AC_MONITOR_IMAGE_VERSION) {
    return RETURN_UNSUPPORTED;
  }

  if ((HeaderOut->HeaderSize < AC_MONITOR_HEADER_SIZE) || (HeaderOut->ImageSize < (UINT64)HeaderOut->HeaderSize) ||
      (HeaderOut->ImageSize > (UINT64)RawSize) || (HeaderOut->MemorySize < HeaderOut->ImageSize) ||
      ((UINT64)HeaderOut->EntryOffset < (UINT64)HeaderOut->HeaderSize) ||
      ((UINT64)HeaderOut->EntryOffset >= HeaderOut->ImageSize) || ((HeaderOut->EntryOffset & 3U) != 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  return RETURN_SUCCESS;
}

/**
  Compute 16 KiB-aligned contiguous physical and virtual layout for Kernel, ADT,
  and boot_args.
**/
RETURN_STATUS
EFIAPI
AcHandoffComputeLayout (IN UINT64 RegionPhysBase, IN UINT64 KernelLowestVm, IN UINT64 KernelImageSize, IN UINT64 Slide,
                        IN UINT64 AdtSize, OUT AC_HANDOFF_LAYOUT *LayoutOut)
{
  UINT64 KernelSpan;
  UINT64 AdtSpan;
  UINT64 BootArgsSpan;
  UINT64 Cursor;
  UINT64 KernelVirtAddr;
  UINT64 RegionVirtBase;
  UINT64 KernelLeadOffset;

  if ((LayoutOut == NULL) || (KernelImageSize == 0ULL) || (AdtSize == 0ULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((RegionPhysBase & (AC_HANDOFF_ALIGN_32MB - 1ULL)) != 0ULL) {
    return RETURN_INVALID_PARAMETER;
  }

  if (KernelLowestVm > (MAX_UINT64 - Slide)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (!HandoffAlignUp16K (KernelImageSize, &KernelSpan) || !HandoffAlignUp16K (AdtSize, &AdtSpan) ||
      !HandoffAlignUp16K (sizeof (AC_XNU_BOOT_ARGS), &BootArgsSpan)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (LayoutOut, sizeof (AC_HANDOFF_LAYOUT));
  KernelVirtAddr   = KernelLowestVm + Slide;
  RegionVirtBase   = KernelVirtAddr & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
  KernelLeadOffset = KernelVirtAddr - RegionVirtBase;
  Cursor           = KernelLeadOffset;

  LayoutOut->RegionPhysBase  = RegionPhysBase;
  LayoutOut->RegionVirtBase  = RegionVirtBase;
  LayoutOut->KernelPhysAddr  = RegionPhysBase + Cursor;
  LayoutOut->KernelVirtAddr  = RegionVirtBase + Cursor;
  LayoutOut->KernelImageSize = KernelSpan;
  if (Cursor > (MAX_UINT64 - KernelSpan)) {
    return RETURN_INVALID_PARAMETER;
  }

  Cursor += KernelSpan;

  LayoutOut->AdtPhysAddr = RegionPhysBase + Cursor;
  LayoutOut->AdtVirtAddr = RegionVirtBase + Cursor;
  LayoutOut->AdtSize     = AdtSize;
  if (Cursor > (MAX_UINT64 - AdtSpan)) {
    return RETURN_INVALID_PARAMETER;
  }

  Cursor += AdtSpan;

  LayoutOut->BootArgsPhysAddr = RegionPhysBase + Cursor;
  LayoutOut->BootArgsVirtAddr = RegionVirtBase + Cursor;
  if (Cursor > (MAX_UINT64 - BootArgsSpan)) {
    return RETURN_INVALID_PARAMETER;
  }

  Cursor += BootArgsSpan;

  if ((RegionPhysBase > (MAX_UINT64 - Cursor)) || (RegionVirtBase > (MAX_UINT64 - Cursor))) {
    return RETURN_INVALID_PARAMETER;
  }

  LayoutOut->TotalRegionSize = Cursor;
  LayoutOut->TopOfKernelData = RegionPhysBase + Cursor;
  return RETURN_SUCCESS;
}

/**
  Populate an XNU ARM64 boot_args structure from a computed layout and platform parameters.
**/
RETURN_STATUS
EFIAPI
AcHandoffBuildBootArgs (IN CONST AC_HANDOFF_LAYOUT *Layout, IN UINT64 MemSize,
                        IN CONST AC_XNU_BOOT_VIDEO *Video OPTIONAL, IN CONST CHAR8 *CommandLine OPTIONAL,
                        OUT AC_XNU_BOOT_ARGS *BootArgsOut)
{
  UINTN CmdLen;

  if ((Layout == NULL) || (BootArgsOut == NULL) || (Layout->AdtSize > MAX_UINT32)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (BootArgsOut, sizeof (AC_XNU_BOOT_ARGS));

  BootArgsOut->Revision         = AC_XNU_BOOT_ARGS_REVISION2;
  BootArgsOut->Version          = AC_XNU_BOOT_ARGS_VERSION2;
  BootArgsOut->VirtBase         = Layout->RegionVirtBase;
  BootArgsOut->PhysBase         = Layout->RegionPhysBase;
  BootArgsOut->MemSize          = MemSize;
  BootArgsOut->TopOfKernelData  = Layout->TopOfKernelData;
  BootArgsOut->DeviceTreeP      = Layout->AdtVirtAddr;
  BootArgsOut->DeviceTreeLength = (UINT32)Layout->AdtSize;
  BootArgsOut->MemSizeActual    = MemSize;

  if (Video != NULL) {
    CopyMem (&BootArgsOut->Video, Video, sizeof (AC_XNU_BOOT_VIDEO));
  }

  if (CommandLine != NULL) {
    CmdLen = AsciiStrLen (CommandLine);
    if (CmdLen >= AC_XNU_BOOT_LINE_LENGTH) {
      CmdLen = AC_XNU_BOOT_LINE_LENGTH - 1U;
    }

    if (CmdLen > 0U) {
      CopyMem (BootArgsOut->CommandLine, CommandLine, CmdLen);
    }

    BootArgsOut->CommandLine[CmdLen] = '\0';
  }

  return RETURN_SUCCESS;
}

/**
  Populate an AC_MONITOR_HANDOFF structure for A64CoreMonitor EL2 entry.
**/
RETURN_STATUS
EFIAPI
AcHandoffBuildMonitorHandoff (IN UINT32 HandoffMode, IN UINT64 MonitorPhysBase, IN UINT64 MonitorMemorySize,
                              IN UINT64 KernelEntryPhys, IN CONST AC_HANDOFF_LAYOUT *Layout,
                              IN CONST AC_ACPI_PLATFORM_INFO *Acpi OPTIONAL, IN UINT64 BootCpuMpidr,
                              IN UINT64 VirtualMidr, OUT AC_MONITOR_HANDOFF *HandoffOut)
{
  if ((Layout == NULL) || (HandoffOut == NULL) || (KernelEntryPhys == 0ULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (HandoffOut, sizeof (AC_MONITOR_HANDOFF));

  HandoffOut->Magic              = AC_MONITOR_HANDOFF_MAGIC;
  HandoffOut->Version            = AC_MONITOR_HANDOFF_VERSION;
  HandoffOut->Size               = AC_MONITOR_HANDOFF_SIZE;
  HandoffOut->HandoffMode        = HandoffMode;
  HandoffOut->MonitorPhysBase    = MonitorPhysBase;
  HandoffOut->MonitorMemorySize  = MonitorMemorySize;
  HandoffOut->KernelEntryPhys    = KernelEntryPhys;
  HandoffOut->SecondaryEntryPhys = KernelEntryPhys & ~(AC_HANDOFF_PAGE_SIZE - 1ULL);
  HandoffOut->BootArgsPhys       = Layout->BootArgsPhysAddr;
  HandoffOut->AdtPhys            = Layout->AdtPhysAddr;
  HandoffOut->AdtSize            = Layout->AdtSize;
  HandoffOut->BootCpuMpidr       = BootCpuMpidr;
  HandoffOut->VirtualMidr        = VirtualMidr;

  if (Acpi != NULL) {
    if (Acpi->HasSerial) {
      HandoffOut->SerialBase = Acpi->Serial.BaseAddress;
      HandoffOut->SerialType = Acpi->Serial.InterfaceType;
    }

    if (Acpi->HasMadt) {
      UINT32  CpuIdx;
      UINT32  CopyCount;
      BOOLEAN AllAff0Zero;
      UINT8   MinEffClass;
      UINT8   MaxEffClass;
      BOOLEAN HasHeteroEff;
      UINT64  MtClusterKeys[AC_MONITOR_MAX_CPUS];
      UINT32  MtClusterCount;
      UINT32  CoreCounts[AC_MONITOR_MAX_CPUS];

      HandoffOut->CpuCount = Acpi->CpuCount;
      CopyCount            = (Acpi->CpuCount <= AC_MONITOR_MAX_CPUS) ? Acpi->CpuCount : AC_MONITOR_MAX_CPUS;
      AllAff0Zero          = (CopyCount > 1U) ? TRUE : FALSE;
      MinEffClass          = 0xFFU;
      MaxEffClass          = 0U;
      MtClusterCount       = 0U;
      ZeroMem (MtClusterKeys, sizeof (MtClusterKeys));
      ZeroMem (CoreCounts, sizeof (CoreCounts));

      for (CpuIdx = 0U; CpuIdx < CopyCount; CpuIdx++) {
        UINT8 Eff = Acpi->Cpus[CpuIdx].PowerEfficiencyClass;

        HandoffOut->CpuMpidrs[CpuIdx] = Acpi->Cpus[CpuIdx].Mpidr;
        if ((Acpi->Cpus[CpuIdx].Mpidr & 0xFFULL) != 0ULL) {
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

      for (CpuIdx = 0U; CpuIdx < CopyCount; CpuIdx++) {
        CONST AC_ACPI_CPU_INFO *Cpu = &Acpi->Cpus[CpuIdx];

        if (AllAff0Zero) {
          UINT64 RawCluster =
            (((Cpu->Mpidr >> 16) & 0xFFULL) << 8) | (HasHeteroEff ? (UINT64)Cpu->PowerEfficiencyClass : 0ULL);
          UINT32 KeyIdx;
          UINT32 ClusterId = 0U;
          UINT32 CoreInCluster;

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

          CoreInCluster                 = (ClusterId < AC_MONITOR_MAX_CPUS) ? (CoreCounts[ClusterId]++) : CpuIdx;
          HandoffOut->CpuAdtReg[CpuIdx] = ((ClusterId & 0xFFU) << 8) | (CoreInCluster & 0xFFU);
        } else {
          HandoffOut->CpuAdtReg[CpuIdx] = (UINT32)(Cpu->Mpidr & 0x00FFFFFFULL);
        }
      }

      if (Acpi->Gic.HasGicd) {
        HandoffOut->GicVersion = Acpi->Gic.GicVersion;
        HandoffOut->GicdBase   = Acpi->Gic.GicdBaseAddress;
      }

      if (Acpi->Gic.GicrRangeCount > 0U) {
        HandoffOut->GicrBase   = Acpi->Gic.GicrRanges[0].BaseAddress;
        HandoffOut->GicrLength = (UINT64)Acpi->Gic.GicrRanges[0].Length;
      }
    }

    if (Acpi->HasFadt) {
      if (Acpi->PsciCompliant) {
        HandoffOut->Flags |= AC_MONITOR_FLAG_PSCI_COMPLIANT;
      }

      if (Acpi->PsciUseHvc) {
        HandoffOut->Flags |= AC_MONITOR_FLAG_PSCI_USE_HVC;
      }
    }
  }

  return RETURN_SUCCESS;
}
