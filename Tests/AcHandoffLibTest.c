/** @file
  Host-side synthetic unit tests for AcHandoffLib (ABI, layout, boot_args, monitor handoff).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcAdtLib.h>
#include <Library/AcHandoffLib.h>
#include <Library/AcMachoLib.h>

VOID *EFIAPI
CopyMem (OUT VOID *DestinationBuffer, IN CONST VOID *SourceBuffer, IN UINTN Length)
{
  return memcpy (DestinationBuffer, SourceBuffer, Length);
}

VOID *EFIAPI
ZeroMem (OUT VOID *Buffer, IN UINTN Length)
{
  return memset (Buffer, 0, Length);
}

VOID *EFIAPI
SetMem (OUT VOID *Buffer, IN UINTN Length, IN UINT8 Value)
{
  return memset (Buffer, Value, Length);
}

INTN EFIAPI
CompareMem (IN CONST VOID *DestinationBuffer, IN CONST VOID *SourceBuffer, IN UINTN Length)
{
  return memcmp (DestinationBuffer, SourceBuffer, Length);
}

UINTN EFIAPI
AsciiStrLen (IN CONST CHAR8 *String)
{
  return strlen (String);
}

STATIC VOID *EFIAPI
TestAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  return malloc ((size_t)Size);
}

STATIC VOID EFIAPI
TestFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  free (Buffer);
}

STATIC VOID
WriteLe32 (OUT UINT8 *Ptr, IN UINT32 Val)
{
  Ptr[0] = (UINT8)(Val & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 8) & 0xFFU);
  Ptr[2] = (UINT8)((Val >> 16) & 0xFFU);
  Ptr[3] = (UINT8)((Val >> 24) & 0xFFU);
}

STATIC VOID
WriteLe64 (OUT UINT8 *Ptr, IN UINT64 Val)
{
  WriteLe32 (Ptr, (UINT32)(Val & 0xFFFFFFFFULL));
  WriteLe32 (Ptr + 4U, (UINT32)(Val >> 32));
}

STATIC VOID
TestAbiOffsets (VOID)
{
  assert (sizeof (AC_XNU_BOOT_ARGS) == 0x480U);
  assert (offsetof (AC_XNU_BOOT_ARGS, VirtBase) == 0x008U);
  assert (offsetof (AC_XNU_BOOT_ARGS, PhysBase) == 0x010U);
  assert (offsetof (AC_XNU_BOOT_ARGS, MemSize) == 0x018U);
  assert (offsetof (AC_XNU_BOOT_ARGS, TopOfKernelData) == 0x020U);
  assert (offsetof (AC_XNU_BOOT_ARGS, Video) == 0x028U);
  assert (offsetof (AC_XNU_BOOT_ARGS, MachineType) == 0x058U);
  assert (offsetof (AC_XNU_BOOT_ARGS, DeviceTreeP) == 0x060U);
  assert (offsetof (AC_XNU_BOOT_ARGS, DeviceTreeLength) == 0x068U);
  assert (offsetof (AC_XNU_BOOT_ARGS, CommandLine) == 0x06CU);
  assert (offsetof (AC_XNU_BOOT_ARGS, BootFlags) == 0x470U);
  assert (offsetof (AC_XNU_BOOT_ARGS, MemSizeActual) == 0x478U);

  assert (sizeof (AC_MONITOR_IMAGE_HEADER) == AC_MONITOR_HEADER_SIZE);
  assert (sizeof (AC_MONITOR_HANDOFF) == AC_MONITOR_HANDOFF_SIZE);
}

STATIC VOID
TestMonitorHeaderValidation (VOID)
{
  UINT8                   MonBuf[4096];
  AC_MONITOR_IMAGE_HEADER Hdr;

  memset (MonBuf, 0, sizeof (MonBuf));
  WriteLe32 (MonBuf + 0U, AC_MONITOR_IMAGE_MAGIC);
  WriteLe32 (MonBuf + 4U, AC_MONITOR_IMAGE_VERSION);
  WriteLe32 (MonBuf + 8U, AC_MONITOR_HEADER_SIZE);
  WriteLe32 (MonBuf + 12U, 0x800U);
  WriteLe64 (MonBuf + 16U, 0x1000ULL);
  WriteLe64 (MonBuf + 24U, 0x18000ULL);

  assert (AcHandoffValidateMonitorImage (MonBuf, sizeof (MonBuf), &Hdr) == RETURN_SUCCESS);
  assert ((Hdr.EntryOffset == 0x800U) && (Hdr.ImageSize == 0x1000ULL) && (Hdr.MemorySize == 0x18000ULL));

  // Reject bad magic
  MonBuf[0] = 'X';
  assert (AcHandoffValidateMonitorImage (MonBuf, sizeof (MonBuf), &Hdr) == RETURN_INVALID_PARAMETER);

  // Reject unsupported version
  MonBuf[0] = 'A';
  WriteLe32 (MonBuf + 4U, 99U);
  assert (AcHandoffValidateMonitorImage (MonBuf, sizeof (MonBuf), &Hdr) == RETURN_UNSUPPORTED);
}

STATIC VOID
TestLayoutBootArgsAndMonitorHandoff (VOID)
{
  AC_HANDOFF_LAYOUT     Layout;
  AC_XNU_BOOT_VIDEO     Video;
  AC_XNU_BOOT_ARGS      BootArgs;
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_MONITOR_HANDOFF    Handoff;
  AC_ADT_MEM_OPS        AdtOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE          *Tree;
  UINTN                 AdtSize;
  RETURN_STATUS         Status;

  // Build minimal ADT from synthetic ACPI
  memset (&Acpi, 0, sizeof (Acpi));
  Acpi.HasFadt                       = TRUE;
  Acpi.PsciCompliant                 = TRUE;
  Acpi.PsciUseHvc                    = TRUE;
  Acpi.HasMadt                       = TRUE;
  Acpi.CpuCount                      = 4U;
  Acpi.Cpus[0].Mpidr                 = 0x81000000ULL;
  Acpi.Cpus[0].PowerEfficiencyClass  = 0U;
  Acpi.Cpus[1].Mpidr                 = 0x81000100ULL;
  Acpi.Cpus[1].PowerEfficiencyClass  = 0U;
  Acpi.Cpus[2].Mpidr                 = 0x81000200ULL;
  Acpi.Cpus[2].PowerEfficiencyClass  = 1U;
  Acpi.Cpus[3].Mpidr                 = 0x81000300ULL;
  Acpi.Cpus[3].PowerEfficiencyClass  = 1U;
  Acpi.Gic.HasGicd                   = TRUE;
  Acpi.Gic.GicVersion                = 3U;
  Acpi.Gic.GicdBaseAddress           = 0x08000000ULL;
  Acpi.Gic.GicrRangeCount            = 1U;
  Acpi.Gic.GicrRanges[0].BaseAddress = 0x080A0000ULL;
  Acpi.Gic.GicrRanges[0].Length      = 0x00F60000U;
  Acpi.HasSerial                     = TRUE;
  Acpi.Serial.InterfaceType          = AC_ACPI_UART_PL011;
  Acpi.Serial.BaseAddress            = 0x09000000ULL;

  assert (AcAdtCreate (&AdtOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, NULL) == RETURN_SUCCESS);
  AdtSize = 0U;
  assert (AcAdtSerialize (Tree, NULL, &AdtSize) == RETURN_BUFFER_TOO_SMALL);
  AcAdtDestroy (Tree);

  // Compute layout with 32 MiB-aligned physical base, 64 KiB kernel, and 2 MiB slide
  Status =
    AcHandoffComputeLayout (0x80000000ULL, 0xFFFFFE0007004000ULL, 0x10000ULL, 0x200000ULL, (UINT64)AdtSize, &Layout);
  assert (Status == RETURN_SUCCESS);
  assert (Layout.RegionPhysBase == 0x80000000ULL);
  assert (Layout.RegionVirtBase == 0xFFFFFE0006000000ULL);
  assert (Layout.KernelPhysAddr == 0x81204000ULL);
  assert (Layout.KernelVirtAddr == 0xFFFFFE0007204000ULL);
  assert (Layout.AdtPhysAddr == 0x81214000ULL);
  assert (Layout.AdtVirtAddr == 0xFFFFFE0007214000ULL);
  assert ((Layout.BootArgsPhysAddr & 0x3FFFULL) == 0ULL);
  assert ((Layout.TopOfKernelData & 0x3FFFULL) == 0ULL);

  // Build boot_args
  memset (&Video, 0, sizeof (Video));
  Video.BaseAddr = 0x50000000ULL;
  Video.Display  = 1ULL;
  Video.Width    = 1280ULL;
  Video.Height   = 800ULL;
  Video.RowBytes = 1280ULL * 4ULL;
  Video.Depth    = 32ULL;

  Status = AcHandoffBuildBootArgs (&Layout, 0x100000000ULL, &Video, "-v serial=3", &BootArgs);
  assert (Status == RETURN_SUCCESS);
  assert ((BootArgs.Revision == 2U) && (BootArgs.Version == 2U));
  assert (BootArgs.PhysBase == 0x80000000ULL);
  assert (BootArgs.VirtBase == 0xFFFFFE0006000000ULL);
  assert (BootArgs.DeviceTreeP == Layout.AdtVirtAddr);
  assert (BootArgs.DeviceTreeLength == (UINT32)AdtSize);
  assert (BootArgs.TopOfKernelData == Layout.TopOfKernelData);
  assert (strcmp (BootArgs.CommandLine, "-v serial=3") == 0);
  assert ((BootArgs.Video.Width == 1280ULL) && (BootArgs.Video.Height == 800ULL));

  // Build AC_MONITOR_HANDOFF
  Status = AcHandoffBuildMonitorHandoff (AC_MONITOR_MODE_DIRECT, 0x82000000ULL, 0x18000ULL, 0x80204040ULL, &Layout,
                                         &Acpi, 0ULL, 0ULL, &Handoff);
  assert (Status == RETURN_SUCCESS);
  assert ((Handoff.Magic == AC_MONITOR_HANDOFF_MAGIC) && (Handoff.Version == AC_MONITOR_HANDOFF_VERSION));
  assert ((Handoff.HandoffMode == AC_MONITOR_MODE_DIRECT) && (Handoff.KernelEntryPhys == 0x80204040ULL));
  assert ((Handoff.BootArgsPhys == Layout.BootArgsPhysAddr) && (Handoff.SerialBase == 0x09000000ULL));
  assert ((Handoff.GicdBase == 0x08000000ULL) && (Handoff.GicrBase == 0x080A0000ULL) &&
          (Handoff.GicrLength == 0x00F60000ULL));
  assert (Handoff.SecondaryEntryPhys == 0x80204000ULL);
  assert ((Handoff.CpuMpidrs[0] == 0x81000000ULL) && (Handoff.CpuMpidrs[1] == 0x81000100ULL) &&
          (Handoff.CpuMpidrs[2] == 0x81000200ULL) && (Handoff.CpuMpidrs[3] == 0x81000300ULL));
  assert ((Handoff.CpuAdtReg[0] == 0x0000U) && (Handoff.CpuAdtReg[1] == 0x0001U) && (Handoff.CpuAdtReg[2] == 0x0100U) &&
          (Handoff.CpuAdtReg[3] == 0x0101U));
  assert ((Handoff.Flags & (AC_MONITOR_FLAG_PSCI_COMPLIANT | AC_MONITOR_FLAG_PSCI_USE_HVC)) ==
          (AC_MONITOR_FLAG_PSCI_COMPLIANT | AC_MONITOR_FLAG_PSCI_USE_HVC));

  // Reject misaligned physical base
  assert (AcHandoffComputeLayout (0x80201000ULL, 0xFFFFFE0007000000ULL, 0x10000ULL, 0ULL, 0x1000ULL, &Layout) ==
          RETURN_INVALID_PARAMETER);
}

STATIC
VOID
WriteU16Le (UINT8 *Buf, UINTN Off, UINT16 Val)
{
  Buf[Off + 0U] = (UINT8)(Val & 0xFFU);
  Buf[Off + 1U] = (UINT8)((Val >> 8) & 0xFFU);
}

STATIC
VOID
WriteU32Le (UINT8 *Buf, UINTN Off, UINT32 Val)
{
  Buf[Off + 0U] = (UINT8)(Val & 0xFFU);
  Buf[Off + 1U] = (UINT8)((Val >> 8) & 0xFFU);
  Buf[Off + 2U] = (UINT8)((Val >> 16) & 0xFFU);
  Buf[Off + 3U] = (UINT8)((Val >> 24) & 0xFFU);
}

STATIC
VOID
TestSecureLaunchPeAndControl (VOID)
{
  STATIC UINT8      PeRaw[0x2400];
  STATIC UINT8      LoadedPe[512U * 0x1000U];
  STATIC UINT8      ControlBuf[35U * 0x1000U];
  STATIC UINT8      BootParamsBuf[AC_SL_BOOT_PARAMS_SZ];
  UINTN             NtOff;
  UINTN             OptOff;
  UINTN             SecOff;
  UINTN             CertOff;
  UINT32            CertSize;
  AC_SL_PE_INFO     PeInfo;
  AC_SL_SMC_PARAMS *SmcParams;
  AC_SL_TZ_DATA    *TzData;
  RETURN_STATUS     Status;
  UINTN             Idx;

  // Verify exact Qualcomm SecureLaunch ABI offsets.
  assert (sizeof (AC_SL_TZ_DATA) == 0xC8U);
  assert (offsetof (AC_SL_TZ_DATA, CertOffset) == 0x04U);
  assert (offsetof (AC_SL_TZ_DATA, ThisSize) == 0x20U);
  assert (offsetof (AC_SL_TZ_DATA, BootParams) == 0x38U);
  assert (offsetof (AC_SL_TZ_DATA, TbEntryPoint) == 0x48U);
  assert (offsetof (AC_SL_TZ_DATA, TbData) == 0x68U);

  // Build synthetic ARM64 Windows Boot Application PE32+ with synthetic PKCS#7 WIN_CERTIFICATE.
  memset (PeRaw, 0, sizeof (PeRaw));
  NtOff    = 0x80U;
  OptOff   = NtOff + 4U + 20U;
  SecOff   = OptOff + 240U;
  CertOff  = 0x1800U;
  CertSize = 0x400U;

  WriteU16Le (PeRaw, 0x00U, 0x5A4DU);
  WriteU32Le (PeRaw, 0x3CU, (UINT32)NtOff);
  WriteU32Le (PeRaw, NtOff, 0x00004550U);

  // COFF FileHeader: ARM64, 1 section, 240-byte PE32+ optional header
  WriteU16Le (PeRaw, NtOff + 4U, 0xAA64U);
  WriteU16Le (PeRaw, NtOff + 6U, 1U);
  WriteU16Le (PeRaw, NtOff + 20U, 240U);

  // OptionalHeader64
  WriteU16Le (PeRaw, OptOff + 0U, 0x020BU);  // PE32+
  WriteU32Le (PeRaw, OptOff + 56U, 0x3000U); // SizeOfImage (3 pages)
  WriteU32Le (PeRaw, OptOff + 60U, 0x400U);  // SizeOfHeaders
  WriteU16Le (PeRaw, OptOff + 68U, 16U);     // IMAGE_SUBSYSTEM_WINDOWS_BOOT_APPLICATION
  WriteU32Le (PeRaw, OptOff + 108U, 16U);    // NumberOfRvaAndSizes
  WriteU32Le (PeRaw, OptOff + 144U, (UINT32)CertOff);
  WriteU32Le (PeRaw, OptOff + 148U, CertSize);

  // Section 0: ".text" at RVA 0x1000, raw offset 0x400, raw size 0x1000
  memcpy (PeRaw + SecOff, ".text\0\0\0", 8U);
  WriteU32Le (PeRaw, SecOff + 8U, 0x1000U);  // VirtualSize
  WriteU32Le (PeRaw, SecOff + 12U, 0x1000U); // VirtualAddress
  WriteU32Le (PeRaw, SecOff + 16U, 0x1000U); // SizeOfRawData
  WriteU32Le (PeRaw, SecOff + 20U, 0x400U);  // PointerToRawData
  PeRaw[0x400U] = 0xA5U;
  PeRaw[0x401U] = 0x5AU;

  // Synthetic WIN_CERTIFICATE header + marker byte
  WriteU32Le (PeRaw, CertOff + 0U, CertSize);
  WriteU16Le (PeRaw, CertOff + 4U, 0x0200U);
  WriteU16Le (PeRaw, CertOff + 6U, 0x0002U);
  PeRaw[CertOff + 8U] = 0xC3U;

  Status = AcHandoffSlbounceInspectPe (PeRaw, sizeof (PeRaw), &PeInfo);
  assert (Status == RETURN_SUCCESS);
  assert (PeInfo.ImagePages == 512U);
  assert (PeInfo.CertFileOffset == CertOff);
  assert (PeInfo.CertSize == CertSize);
  assert (PeInfo.ControlPages == 31U);

  Status = AcHandoffSlbounceLoadPe (PeRaw, sizeof (PeRaw), &PeInfo, LoadedPe, sizeof (LoadedPe));
  assert (Status == RETURN_SUCCESS);
  assert ((LoadedPe[0x00U] == 'M') && (LoadedPe[0x01U] == 'Z'));
  assert ((LoadedPe[0x1000U] == 0xA5U) && (LoadedPe[0x1001U] == 0x5AU));

  SmcParams = NULL;
  TzData    = NULL;

  Status = AcHandoffSlbouncePopulateControl (PeRaw, sizeof (PeRaw), &PeInfo, ControlBuf, 0x90000000ULL,
                                             PeInfo.ControlPages * 0x1000U, BootParamsBuf, 0x91000000ULL,
                                             sizeof (BootParamsBuf), 0x92000000ULL, AC_SL_TB_REGION_SIZE, 0x82000040ULL,
                                             0x82018000ULL, &SmcParams, &TzData);
  assert (Status == RETURN_SUCCESS);
  assert (SmcParams == (AC_SL_SMC_PARAMS *)(ControlBuf + 0x1000U));
  assert (TzData == (AC_SL_TZ_DATA *)(ControlBuf + 0x2000U));
  assert (TzData->Version == 1U);
  assert (TzData->CertOffset == 0x19000U);
  assert (TzData->CertSize == CertSize);
  assert (TzData->TcgOffset == (0x19000U + CertSize));
  assert (TzData->TcgSize == 0x2000U);
  assert (TzData->TcgVersion == 2U);
  assert (TzData->CrtOffset == 0x1000U);
  assert (TzData->CrtPagesCount == 0x18U);
  assert (TzData->ThisPhys == 0x90002000ULL);
  assert (TzData->ThisSize == (28ULL * 0x1000ULL));
  assert (TzData->BootParams == 0x91000000ULL);
  assert (TzData->BootParamsSize == 0x3000U);
  assert (TzData->TbEntryPoint == 0x92000000ULL);
  assert ((TzData->TbVirt == 0x92000000ULL) && (TzData->TbPhys == 0x92000000ULL));
  assert (TzData->TbData.JumpEntry == 0x82000040ULL);
  assert (TzData->TbData.JumpArg0 == 0x82018000ULL);
  assert ((TzData->TbData.Reserved[0] == 0ULL) && (TzData->TbData.Reserved[1] == 0ULL) &&
          (TzData->TbData.Reserved[2] == 0ULL));
  assert (*((UINT8 *)TzData + TzData->CertOffset + 8U) == 0xC3U);

  for (Idx = 0U; Idx < sizeof (BootParamsBuf); Idx++) {
    assert (BootParamsBuf[Idx] == 0xFFU);
  }

  // Negative checks: wrong subsystem, wrong machine, bad cert type
  WriteU16Le (PeRaw, OptOff + 68U, 10U);
  assert (AcHandoffSlbounceInspectPe (PeRaw, sizeof (PeRaw), &PeInfo) == RETURN_INVALID_PARAMETER);
  WriteU16Le (PeRaw, OptOff + 68U, 16U);

  WriteU16Le (PeRaw, NtOff + 4U, 0x8664U);
  assert (AcHandoffSlbounceInspectPe (PeRaw, sizeof (PeRaw), &PeInfo) == RETURN_INVALID_PARAMETER);
  WriteU16Le (PeRaw, NtOff + 4U, 0xAA64U);

  WriteU16Le (PeRaw, CertOff + 6U, 0x0001U);
  assert (AcHandoffSlbounceInspectPe (PeRaw, sizeof (PeRaw), &PeInfo) == RETURN_INVALID_PARAMETER);
}

STATIC UINT32
ReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC VOID
WriteSyntheticTcV2Entry (OUT UINT8 *Dst, IN UINT8 Tag, IN UINT8 HashType, IN UINT8 Flags, IN UINT8 Cc)
{
  memset (Dst, Tag, AC_TRUST_CACHE_CDHASH_SIZE);
  Dst[20] = HashType;
  Dst[21] = Flags;
  Dst[22] = Cc;
  Dst[23] = 0U;
}

STATIC VOID
WriteSyntheticTcV1Entry (OUT UINT8 *Dst, IN UINT8 Tag, IN UINT8 HashType, IN UINT8 Flags)
{
  memset (Dst, Tag, AC_TRUST_CACHE_CDHASH_SIZE);
  Dst[20] = HashType;
  Dst[21] = Flags;
}

STATIC VOID
TestTrustCacheMerge (VOID)
{
  UINT8                  ModA[AC_TRUST_CACHE_HEADER_SIZE + (2U * AC_TRUST_CACHE_V2_ENTRY_SIZE)];
  UINT8                  ModB[AC_TRUST_CACHE_HEADER_SIZE + (3U * AC_TRUST_CACHE_V2_ENTRY_SIZE)];
  UINT8                  ModV1[AC_TRUST_CACHE_HEADER_SIZE + (1U * AC_TRUST_CACHE_V1_ENTRY_SIZE)];
  UINT8                  ModUnsorted[AC_TRUST_CACHE_HEADER_SIZE + (5U * AC_TRUST_CACHE_V2_ENTRY_SIZE)];
  UINT8                  BadMod[AC_TRUST_CACHE_HEADER_SIZE + AC_TRUST_CACHE_V2_ENTRY_SIZE];
  UINT8                  OutBuf[AC_TRUST_CACHE_HEADER_SIZE + (8U * AC_TRUST_CACHE_V2_ENTRY_SIZE)];
  AC_HANDOFF_TRUST_CACHE Inputs[3];
  UINTN                  OutSize;
  RETURN_STATUS          Status;
  UINT32                 Idx;

  // Case 1: Sorted v2 + v2 merge with overlapping CDHash (first-module-wins metadata).
  memset (ModA, 0, sizeof (ModA));
  WriteLe32 (ModA + 0U, AC_TRUST_CACHE_V2_VERSION);
  memset (ModA + 4U, 0x11U, AC_TRUST_CACHE_UUID_SIZE);
  WriteLe32 (ModA + 20U, 2U);
  WriteSyntheticTcV2Entry (ModA + 24U + (0U * 24U), 0x10U, 2U, 1U, 3U);
  WriteSyntheticTcV2Entry (ModA + 24U + (1U * 24U), 0x30U, 2U, 7U, 5U);

  memset (ModB, 0, sizeof (ModB));
  WriteLe32 (ModB + 0U, AC_TRUST_CACHE_V2_VERSION);
  memset (ModB + 4U, 0x22U, AC_TRUST_CACHE_UUID_SIZE);
  WriteLe32 (ModB + 20U, 3U);
  WriteSyntheticTcV2Entry (ModB + 24U + (0U * 24U), 0x20U, 2U, 0U, 0U);
  WriteSyntheticTcV2Entry (ModB + 24U + (1U * 24U), 0x30U, 2U, 9U, 9U);
  WriteSyntheticTcV2Entry (ModB + 24U + (2U * 24U), 0x40U, 2U, 2U, 1U);

  Inputs[0].Data = ModA;
  Inputs[0].Size = sizeof (ModA);
  Inputs[1].Data = ModB;
  Inputs[1].Size = sizeof (ModB);

  OutSize = 0U;
  Status  = AcHandoffMergeTrustCaches (Inputs, 2U, NULL, &OutSize);
  assert (Status == RETURN_BUFFER_TOO_SMALL);
  assert (OutSize == (AC_TRUST_CACHE_HEADER_SIZE + (5U * AC_TRUST_CACHE_V2_ENTRY_SIZE)));

  Status = AcHandoffMergeTrustCaches (Inputs, 2U, OutBuf, &OutSize);
  assert (Status == RETURN_SUCCESS);
  assert (OutSize == (AC_TRUST_CACHE_HEADER_SIZE + (4U * AC_TRUST_CACHE_V2_ENTRY_SIZE)));
  assert (ReadLe32 (OutBuf + 0U) == AC_TRUST_CACHE_V2_VERSION);
  assert (ReadLe32 (OutBuf + 20U) == 4U);
  for (Idx = 0U; Idx < AC_TRUST_CACHE_UUID_SIZE; Idx++) {
    assert (OutBuf[4U + Idx] == 0x33U);
  }
  assert (OutBuf[24U + (0U * 24U)] == 0x10U);
  assert (OutBuf[24U + (1U * 24U)] == 0x20U);
  assert (OutBuf[24U + (2U * 24U)] == 0x30U);
  assert (OutBuf[24U + (2U * 24U) + 21U] == 7U);
  assert (OutBuf[24U + (2U * 24U) + 22U] == 5U);
  assert (OutBuf[24U + (3U * 24U)] == 0x40U);

  // Case 2: Mixed v1 + v2 merge (v1 up-converted to v2 with zeroed cc/reserved) and identical UUID XOR fallback.
  memset (ModV1, 0, sizeof (ModV1));
  WriteLe32 (ModV1 + 0U, AC_TRUST_CACHE_V1_VERSION);
  memset (ModV1 + 4U, 0x11U, AC_TRUST_CACHE_UUID_SIZE);
  WriteLe32 (ModV1 + 20U, 1U);
  WriteSyntheticTcV1Entry (ModV1 + 24U, 0x15U, 2U, 4U);

  Inputs[0].Data = ModA;
  Inputs[0].Size = sizeof (ModA);
  Inputs[1].Data = ModV1;
  Inputs[1].Size = sizeof (ModV1);

  OutSize = sizeof (OutBuf);
  Status  = AcHandoffMergeTrustCaches (Inputs, 2U, OutBuf, &OutSize);
  assert (Status == RETURN_SUCCESS);
  assert (ReadLe32 (OutBuf + 20U) == 3U);
  assert ((OutBuf[4U] == 0xA6U) && (OutBuf[5U] == 0x4CU));
  assert (OutBuf[24U + (0U * 24U)] == 0x10U);
  assert (OutBuf[24U + (1U * 24U)] == 0x15U);
  assert (OutBuf[24U + (1U * 24U) + 20U] == 2U);
  assert (OutBuf[24U + (1U * 24U) + 21U] == 4U);
  assert (OutBuf[24U + (1U * 24U) + 22U] == 0U);
  assert (OutBuf[24U + (1U * 24U) + 23U] == 0U);
  assert (OutBuf[24U + (2U * 24U)] == 0x30U);

  // Case 3: Unsorted input with internal duplicates uses heapsort + deduplication fallback.
  memset (ModUnsorted, 0, sizeof (ModUnsorted));
  WriteLe32 (ModUnsorted + 0U, AC_TRUST_CACHE_V2_VERSION);
  memset (ModUnsorted + 4U, 0x55U, AC_TRUST_CACHE_UUID_SIZE);
  WriteLe32 (ModUnsorted + 20U, 5U);
  WriteSyntheticTcV2Entry (ModUnsorted + 24U + (0U * 24U), 0x50U, 2U, 0U, 0U);
  WriteSyntheticTcV2Entry (ModUnsorted + 24U + (1U * 24U), 0x20U, 2U, 0U, 0U);
  WriteSyntheticTcV2Entry (ModUnsorted + 24U + (2U * 24U), 0x40U, 2U, 0U, 0U);
  WriteSyntheticTcV2Entry (ModUnsorted + 24U + (3U * 24U), 0x20U, 2U, 0U, 0U);
  WriteSyntheticTcV2Entry (ModUnsorted + 24U + (4U * 24U), 0x10U, 2U, 0U, 0U);

  Inputs[0].Data = ModUnsorted;
  Inputs[0].Size = sizeof (ModUnsorted);
  OutSize        = sizeof (OutBuf);
  Status         = AcHandoffMergeTrustCaches (Inputs, 1U, OutBuf, &OutSize);
  assert (Status == RETURN_SUCCESS);
  assert (ReadLe32 (OutBuf + 20U) == 4U);
  assert (OutBuf[24U + (0U * 24U)] == 0x10U);
  assert (OutBuf[24U + (1U * 24U)] == 0x20U);
  assert (OutBuf[24U + (2U * 24U)] == 0x40U);
  assert (OutBuf[24U + (3U * 24U)] == 0x50U);

  // Case 4: Negative checks (empty count, truncated buffer, bad version, count overflow, short outbuf).
  OutSize = sizeof (OutBuf);
  assert (AcHandoffMergeTrustCaches (Inputs, 0U, OutBuf, &OutSize) == RETURN_INVALID_PARAMETER);

  Inputs[0].Data = ModA;
  Inputs[0].Size = sizeof (ModA) - 4U;
  OutSize        = sizeof (OutBuf);
  assert (AcHandoffMergeTrustCaches (Inputs, 1U, OutBuf, &OutSize) == RETURN_INVALID_PARAMETER);

  memset (BadMod, 0, sizeof (BadMod));
  WriteLe32 (BadMod + 0U, 3U);
  WriteLe32 (BadMod + 20U, 1U);
  Inputs[0].Data = BadMod;
  Inputs[0].Size = sizeof (BadMod);
  OutSize        = sizeof (OutBuf);
  assert (AcHandoffMergeTrustCaches (Inputs, 1U, OutBuf, &OutSize) == RETURN_UNSUPPORTED);

  WriteLe32 (BadMod + 0U, AC_TRUST_CACHE_V2_VERSION);
  WriteLe32 (BadMod + 20U, MAX_UINT32);
  OutSize = sizeof (OutBuf);
  assert (AcHandoffMergeTrustCaches (Inputs, 1U, OutBuf, &OutSize) == RETURN_INVALID_PARAMETER);

  Inputs[0].Data = ModA;
  Inputs[0].Size = sizeof (ModA);
  OutSize        = AC_TRUST_CACHE_HEADER_SIZE;
  assert (AcHandoffMergeTrustCaches (Inputs, 1U, OutBuf, &OutSize) == RETURN_BUFFER_TOO_SMALL);
}

int
main (void)
{
  TestAbiOffsets ();
  TestMonitorHeaderValidation ();
  TestLayoutBootArgsAndMonitorHandoff ();
  TestSecureLaunchPeAndControl ();
  TestTrustCacheMerge ();
  printf ("AcHandoffLibTest: PASS\n");
  return 0;
}
