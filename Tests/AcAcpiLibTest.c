/** @file
  Host-side synthetic unit tests for AcAcpiLib (ARM64 ACPI platform topology parser).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcAcpiLib.h>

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

STATIC VOID
WriteLe16 (OUT UINT8 *Ptr, IN UINT16 Val)
{
  Ptr[0] = (UINT8)(Val & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 8) & 0xFFU);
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
FinalizeSdtChecksum (IN OUT UINT8 *Table, IN UINT32 Length)
{
  UINT8  Sum;
  UINT32 Idx;

  Table[9] = 0U;
  Sum      = 0U;
  for (Idx = 0U; Idx < Length; Idx++) {
    Sum = (UINT8)(Sum + Table[Idx]);
  }

  Table[9] = (UINT8)(0U - Sum);
}

STATIC VOID
InitSdtHeader (OUT UINT8 *Table, IN CONST CHAR8 Sig[4], IN UINT32 Length, IN UINT8 Rev)
{
  memset (Table, 0, Length);
  memcpy (Table, Sig, 4U);
  WriteLe32 (Table + 4U, Length);
  Table[8] = Rev;
  memcpy (Table + 10U, "SYNTH ", 6U);
  memcpy (Table + 16U, "SYNTHPLT", 8U);
}

STATIC VOID
BuildRsdpV2 (OUT UINT8 Rsdp[36], IN CONST VOID *Xsdt)
{
  UINT8 Sum;
  UINTN Idx;

  memset (Rsdp, 0, 36U);
  memcpy (Rsdp, "RSD PTR ", 8U);
  memcpy (Rsdp + 9U, "SYNTH ", 6U);
  Rsdp[15] = 2U;
  WriteLe32 (Rsdp + 20U, 36U);
  WriteLe64 (Rsdp + 24U, (UINT64)(UINTN)Xsdt);

  Sum = 0U;
  for (Idx = 0U; Idx < 20U; Idx++) {
    Sum = (UINT8)(Sum + Rsdp[Idx]);
  }

  Rsdp[8] = (UINT8)(0U - Sum);

  Sum = 0U;
  for (Idx = 0U; Idx < 36U; Idx++) {
    Sum = (UINT8)(Sum + Rsdp[Idx]);
  }

  Rsdp[32] = (UINT8)(0U - Sum);
}

STATIC VOID
BuildXsdt (OUT UINT8 *Xsdt, IN CONST VOID * CONST * Tables, IN UINTN TableCount)
{
  UINT32 Len;
  UINTN  Idx;

  Len = 36U + (UINT32)(TableCount * 8U);
  InitSdtHeader (Xsdt, "XSDT", Len, 1U);
  for (Idx = 0U; Idx < TableCount; Idx++) {
    WriteLe64 (Xsdt + 36U + (Idx * 8U), (UINT64)(UINTN)Tables[Idx]);
  }

  FinalizeSdtChecksum (Xsdt, Len);
}

STATIC UINT32
BuildFadtWithDsdt (OUT UINT8 Buf[276], IN CONST VOID *Dsdt OPTIONAL)
{
  InitSdtHeader (Buf, "FACP", 276U, 6U);
  WriteLe16 (Buf + 129U, AC_ACPI_FADT_ARM_PSCI_COMPLIANT | AC_ACPI_FADT_ARM_PSCI_USE_HVC);
  if (Dsdt != NULL) {
    WriteLe64 (Buf + 140U, (UINT64)(UINTN)Dsdt);
  }

  WriteLe64 (Buf + 268U, 0x0048595053594E54ULL);
  FinalizeSdtChecksum (Buf, 276U);
  return 276U;
}

STATIC UINT32
BuildFadt (OUT UINT8 Buf[276])
{
  return BuildFadtWithDsdt (Buf, NULL);
}

STATIC UINT32
BuildIort (OUT UINT8 Buf[160])
{
  UINT32 ItsOff;
  UINT32 RcOff;
  UINT32 Total;

  memset (Buf, 0, 160U);
  ItsOff = 48U;
  /* ITS Group node (type 0, length 24, 1 ITS ID = 7) */
  Buf[ItsOff + 0U] = 0U;
  WriteLe16 (Buf + ItsOff + 1U, 24U);
  WriteLe32 (Buf + ItsOff + 16U, 1U);
  WriteLe32 (Buf + ItsOff + 20U, 7U);

  /* PCI Root Complex node (type 2, length 36 + 20 = 56, segment 0, coherent, 1 ID mapping -> ITS) */
  RcOff           = ItsOff + 24U;
  Buf[RcOff + 0U] = 2U;
  WriteLe16 (Buf + RcOff + 1U, 56U);
  WriteLe32 (Buf + RcOff + 8U, 1U);            /* Mapping count */
  WriteLe32 (Buf + RcOff + 12U, 36U);          /* Mapping offset */
  WriteLe32 (Buf + RcOff + 16U, 1U);           /* Cache coherent */
  WriteLe32 (Buf + RcOff + 28U, 0U);           /* PCI Segment 0 */
  WriteLe32 (Buf + RcOff + 36U + 12U, ItsOff); /* Output reference -> ITS Group */

  Total = RcOff + 56U;
  memcpy (Buf, "IORT", 4U);
  WriteLe32 (Buf + 4U, Total);
  Buf[8] = 0U;
  memcpy (Buf + 10U, "SYNTH ", 6U);
  memcpy (Buf + 16U, "SYNTHPLT", 8U);
  WriteLe32 (Buf + 36U, 2U); /* NodeCount */
  WriteLe32 (Buf + 40U, ItsOff);
  FinalizeSdtChecksum (Buf, Total);
  return Total;
}

STATIC UINT32
AmlEncodePkgLen2 (OUT UINT8 *Ptr, IN UINT32 PayloadLen)
{
  UINT32 Total = PayloadLen + 2U;

  Ptr[0] = (UINT8)(0x40U | (Total & 0x0FU));
  Ptr[1] = (UINT8)((Total >> 4) & 0xFFU);
  return 2U;
}

STATIC UINT32
BuildSyntheticDsdt (OUT UINT8 Buf[512])
{
  UINT8  PciBody[320];
  UINT32 PPos = 0U;
  UINT8  Crs[128];
  UINT32 CPos = 0U;
  UINT8  PrtBody[64];
  UINT32 RPos = 0U;
  UINT32 Pos;
  UINT32 ScopeStart;
  UINT32 DevStart;

  /* _CRS: DWord Mem32 [0x10000000, +0x2EFF0000], QWord Mem64Pref [0x8000000000, +0x80000000], DWord IO [0, +0x10000] */
  Crs[CPos++] = 0x87U;
  WriteLe16 (Crs + CPos, 23U);
  CPos += 2U;
  Crs[CPos++] = 0x00U; /* MEM */
  Crs[CPos++] = 0x00U;
  Crs[CPos++] = 0x00U;
  WriteLe32 (Crs + CPos, 0U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x10000000U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x3EFEFFFFU);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x2EFF0000U);
  CPos += 4U;

  Crs[CPos++] = 0x8AU;
  WriteLe16 (Crs + CPos, 43U);
  CPos += 2U;
  Crs[CPos++] = 0x00U; /* MEM */
  Crs[CPos++] = 0x00U;
  Crs[CPos++] = 0x06U; /* Prefetchable */
  WriteLe64 (Crs + CPos, 0ULL);
  CPos += 8U;
  WriteLe64 (Crs + CPos, 0x8000000000ULL);
  CPos += 8U;
  WriteLe64 (Crs + CPos, 0x807FFFFFFFULL);
  CPos += 8U;
  WriteLe64 (Crs + CPos, 0ULL);
  CPos += 8U;
  WriteLe64 (Crs + CPos, 0x80000000ULL);
  CPos += 8U;

  Crs[CPos++] = 0x87U;
  WriteLe16 (Crs + CPos, 23U);
  CPos += 2U;
  Crs[CPos++] = 0x01U; /* IO */
  Crs[CPos++] = 0x00U;
  Crs[CPos++] = 0x00U;
  WriteLe32 (Crs + CPos, 0U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x00000000U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x0000FFFFU);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x3EFF0000U);
  CPos += 4U;
  WriteLe32 (Crs + CPos, 0x00010000U);
  CPos += 4U;

  Crs[CPos++] = 0x79U;
  Crs[CPos++] = 0x00U;

  /* _PRT entry 0: Package(4) { 0x0001FFFF, 0 (INTA), 0 (no link), 36 (GSIV) } */
  PrtBody[RPos++] = 0x12U; /* PackageOp */
  PrtBody[RPos++] = 11U;   /* PkgLen = 1 + 1 + 5 + 1 + 1 + 2 = 11 */
  PrtBody[RPos++] = 4U;
  PrtBody[RPos++] = 0x0CU; /* DWordPrefix */
  WriteLe32 (PrtBody + RPos, 0x0001FFFFU);
  RPos += 4U;
  PrtBody[RPos++] = 0x00U; /* ZeroOp (INTA) */
  PrtBody[RPos++] = 0x00U; /* ZeroOp (static GSIV) */
  PrtBody[RPos++] = 0x0AU; /* BytePrefix */
  PrtBody[RPos++] = 36U;   /* GSIV 36 */

  /* Build PCI0 Device body */
  /* Name(_HID, EISAID("PNP0A08")) -> 0x080AD041 */
  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_HID", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x0CU;
  WriteLe32 (PciBody + PPos, 0x080AD041U);
  PPos += 4U;

  /* Name(_CID, EISAID("PNP0A03")) -> 0x030AD041 */
  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_CID", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x0CU;
  WriteLe32 (PciBody + PPos, 0x030AD041U);
  PPos += 4U;

  /* Name(_SEG, Zero), Name(_BBN, Zero), Name(_CCA, One) */
  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_SEG", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x00U;

  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_BBN", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x00U;

  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_CCA", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x01U;

  /* Method(_OSC, 4) { Return(Zero) } - must be cleanly skipped */
  PciBody[PPos++] = 0x14U;
  PciBody[PPos++] = 8U;
  memcpy (PciBody + PPos, "_OSC", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x04U;
  PciBody[PPos++] = 0xA4U;
  PciBody[PPos++] = 0x00U;

  /* Name(_CRS, Buffer(CPos) { ... }) */
  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_CRS", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x11U; /* BufferOp */
  PPos += AmlEncodePkgLen2 (PciBody + PPos, 2U + CPos);
  PciBody[PPos++] = 0x0AU;
  PciBody[PPos++] = (UINT8)CPos;
  memcpy (PciBody + PPos, Crs, CPos);
  PPos += CPos;

  /* Name(_PRT, Package(1) { PrtBody }) */
  PciBody[PPos++] = 0x08U;
  memcpy (PciBody + PPos, "_PRT", 4U);
  PPos += 4U;
  PciBody[PPos++] = 0x12U;
  PciBody[PPos++] = (UINT8)(2U + RPos);
  PciBody[PPos++] = 1U;
  memcpy (PciBody + PPos, PrtBody, RPos);
  PPos += RPos;

  /* Wrap in DSDT -> Scope(\_SB_) -> Device(PCI0) */
  memset (Buf, 0, 512U);
  Pos        = 36U;
  ScopeStart = Pos;
  Buf[Pos++] = 0x10U; /* ScopeOp */
  Pos += 2U;          /* Reserve 2-byte PkgLen */
  Buf[Pos++] = '\\';
  memcpy (Buf + Pos, "_SB_", 4U);
  Pos += 4U;

  DevStart   = Pos;
  Buf[Pos++] = 0x5BU;
  Buf[Pos++] = 0x82U; /* DeviceOp */
  Pos += AmlEncodePkgLen2 (Buf + Pos, 4U + PPos);
  memcpy (Buf + Pos, "PCI0", 4U);
  Pos += 4U;
  memcpy (Buf + Pos, PciBody, PPos);
  Pos += PPos;

  (VOID) DevStart;
  AmlEncodePkgLen2 (Buf + ScopeStart + 1U, Pos - (ScopeStart + 3U));

  memcpy (Buf, "DSDT", 4U);
  WriteLe32 (Buf + 4U, Pos);
  Buf[8] = 2U;
  memcpy (Buf + 10U, "SYNTH ", 6U);
  memcpy (Buf + 16U, "SYNTHPLT", 8U);
  FinalizeSdtChecksum (Buf, Pos);
  return Pos;
}

STATIC UINT32
BuildSyntheticSsdt (OUT UINT8 Buf[256])
{
  UINT8  UsbBody[128];
  UINT32 UPos = 0U;
  UINT8  CpuBody[32];
  UINT32 CPos = 0U;
  UINT8  Crs[32];
  UINT32 RPos = 0U;
  UINT32 Pos;

  /* USB0 _CRS: Memory32Fixed(0x0A000000, 0x10000) + ExtendedIRQ(GSIV 48, level active-low) */
  Crs[RPos++] = 0x86U;
  WriteLe16 (Crs + RPos, 9U);
  RPos += 2U;
  Crs[RPos++] = 0x01U;
  WriteLe32 (Crs + RPos, 0x0A000000U);
  RPos += 4U;
  WriteLe32 (Crs + RPos, 0x00010000U);
  RPos += 4U;

  Crs[RPos++] = 0x89U;
  WriteLe16 (Crs + RPos, 6U);
  RPos += 2U;
  Crs[RPos++] = 0x05U; /* Consumer, Level(0), Active-Low(1<<2) */
  Crs[RPos++] = 1U;
  WriteLe32 (Crs + RPos, 48U);
  RPos += 4U;

  Crs[RPos++] = 0x79U;
  Crs[RPos++] = 0x00U;

  /* USB0 Device body */
  UsbBody[UPos++] = 0x08U;
  memcpy (UsbBody + UPos, "_HID", 4U);
  UPos += 4U;
  UsbBody[UPos++] = 0x0DU;
  memcpy (UsbBody + UPos, "PNP0D10", 8U);
  UPos += 8U;

  UsbBody[UPos++] = 0x08U;
  memcpy (UsbBody + UPos, "_UID", 4U);
  UPos += 4U;
  UsbBody[UPos++] = 0x01U; /* OneOp */

  UsbBody[UPos++] = 0x08U;
  memcpy (UsbBody + UPos, "_CCA", 4U);
  UPos += 4U;
  UsbBody[UPos++] = 0x01U;

  UsbBody[UPos++] = 0x08U;
  memcpy (UsbBody + UPos, "_CRS", 4U);
  UPos += 4U;
  UsbBody[UPos++] = 0x11U;
  UsbBody[UPos++] = (UINT8)(3U + RPos);
  UsbBody[UPos++] = 0x0AU;
  UsbBody[UPos++] = (UINT8)RPos;
  memcpy (UsbBody + UPos, Crs, RPos);
  UPos += RPos;

  /* CPU0 Device body (ACPI0007 - must be filtered out from PlatformDevices) */
  CpuBody[CPos++] = 0x08U;
  memcpy (CpuBody + CPos, "_HID", 4U);
  CPos += 4U;
  CpuBody[CPos++] = 0x0DU;
  memcpy (CpuBody + CPos, "ACPI0007", 9U);
  CPos += 9U;

  memset (Buf, 0, 256U);
  Pos        = 36U;
  Buf[Pos++] = 0x5BU;
  Buf[Pos++] = 0x82U;
  Pos += AmlEncodePkgLen2 (Buf + Pos, 4U + UPos);
  memcpy (Buf + Pos, "USB0", 4U);
  Pos += 4U;
  memcpy (Buf + Pos, UsbBody, UPos);
  Pos += UPos;

  Buf[Pos++] = 0x5BU;
  Buf[Pos++] = 0x82U;
  Buf[Pos++] = (UINT8)(5U + CPos);
  memcpy (Buf + Pos, "CPU0", 4U);
  Pos += 4U;
  memcpy (Buf + Pos, CpuBody, CPos);
  Pos += CPos;

  memcpy (Buf, "SSDT", 4U);
  WriteLe32 (Buf + 4U, Pos);
  Buf[8] = 2U;
  memcpy (Buf + 10U, "SYNTH ", 6U);
  memcpy (Buf + 16U, "SYNTHSSD", 8U);
  FinalizeSdtChecksum (Buf, Pos);
  return Pos;
}

STATIC UINT32
AppendGicc (OUT UINT8 *Ptr, IN UINT32 IfNum, IN UINT32 Uid, IN UINT32 Flags, IN UINT64 Mpidr, IN UINT64 GicrBase,
            IN UINT8 EffClass)
{
  memset (Ptr, 0, 80U);
  Ptr[0] = 0x0BU;
  Ptr[1] = 80U;
  WriteLe32 (Ptr + 4U, IfNum);
  WriteLe32 (Ptr + 8U, Uid);
  WriteLe32 (Ptr + 12U, Flags);
  WriteLe32 (Ptr + 20U, 23U); // PMU GSIV
  WriteLe32 (Ptr + 56U, 25U); // VGIC maintenance GSIV
  WriteLe64 (Ptr + 60U, GicrBase);
  WriteLe64 (Ptr + 68U, Mpidr);
  Ptr[76] = EffClass;
  return 80U;
}

STATIC UINT32
BuildMadt (OUT UINT8 Buf[600])
{
  UINT32 Pos;

  memset (Buf, 0, 600U);
  Pos = 44U;
  Pos += AppendGicc (Buf + Pos, 0U, 100U, AC_ACPI_GICC_ENABLED, 0x0000ULL, 0x17A60000ULL, 0U);
  Pos += AppendGicc (Buf + Pos, 1U, 101U, AC_ACPI_GICC_ENABLED, 0x0001ULL, 0x17A80000ULL, 0U);
  Pos += AppendGicc (Buf + Pos, 2U, 200U, AC_ACPI_GICC_ENABLED, 0x0100ULL, 0x17AA0000ULL, 1U);
  Pos += AppendGicc (Buf + Pos, 3U, 201U, AC_ACPI_GICC_ENABLED, 0x0101ULL, 0x17AC0000ULL, 1U);
  // Disabled CPU (must be skipped)
  Pos += AppendGicc (Buf + Pos, 4U, 999U, 0U, 0x0200ULL, 0ULL, 0U);

  // GICD
  Buf[Pos + 0U] = 0x0CU;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 4U, 0U);
  WriteLe64 (Buf + Pos + 8U, 0x17A00000ULL);
  Buf[Pos + 20U] = 3U; // GICv3
  Pos += 24U;

  // GICR range 0
  Buf[Pos + 0U] = 0x0EU;
  Buf[Pos + 1U] = 16U;
  WriteLe64 (Buf + Pos + 4U, 0x17A60000ULL);
  WriteLe32 (Buf + Pos + 12U, 0x00100000U);
  Pos += 16U;

  // GIC ITS 0
  Buf[Pos + 0U] = 0x0FU;
  Buf[Pos + 1U] = 20U;
  WriteLe32 (Buf + Pos + 4U, 7U);
  WriteLe64 (Buf + Pos + 8U, 0x17A20000ULL);
  Pos += 20U;

  memcpy (Buf, "APIC", 4U);
  WriteLe32 (Buf + 4U, Pos);
  Buf[8] = 5U;
  memcpy (Buf + 10U, "SYNTH ", 6U);
  memcpy (Buf + 16U, "SYNTHPLT", 8U);
  FinalizeSdtChecksum (Buf, Pos);
  return Pos;
}

STATIC UINT32
BuildGtdt (OUT UINT8 Buf[104])
{
  InitSdtHeader (Buf, "GTDT", 104U, 3U);
  WriteLe64 (Buf + 36U, 0xFFFFFFFFFFFFFFFFULL);
  WriteLe32 (Buf + 48U, 29U);
  WriteLe32 (Buf + 56U, 30U);
  WriteLe32 (Buf + 64U, 27U);
  WriteLe32 (Buf + 72U, 26U);
  WriteLe32 (Buf + 96U, 28U);
  FinalizeSdtChecksum (Buf, 104U);
  return 104U;
}

STATIC UINT32
BuildSpcr (OUT UINT8 Buf[80])
{
  InitSdtHeader (Buf, "SPCR", 80U, 2U);
  Buf[36] = (UINT8)AC_ACPI_UART_PL011;
  Buf[40] = 0U;  // MMIO
  Buf[41] = 32U; // 32-bit
  Buf[43] = 3U;  // DWORD access
  WriteLe64 (Buf + 44U, 0x09000000ULL);
  WriteLe32 (Buf + 54U, 33U);
  Buf[58] = 7U; // 115200
  FinalizeSdtChecksum (Buf, 80U);
  return 80U;
}

STATIC UINT32
BuildDbg2 (OUT UINT8 Buf[128])
{
  UINT32 DevOff = 44U;
  UINT16 DevLen = 40U;
  UINT32 Total  = DevOff + DevLen;

  InitSdtHeader (Buf, "DBG2", Total, 0U);
  WriteLe32 (Buf + 36U, DevOff);
  WriteLe32 (Buf + 40U, 1U);

  Buf[DevOff + 0U] = 0U;
  WriteLe16 (Buf + DevOff + 1U, DevLen);
  Buf[DevOff + 3U] = 1U;                   // 1 GAS
  WriteLe16 (Buf + DevOff + 12U, 0x8000U); // Serial
  WriteLe16 (Buf + DevOff + 14U, AC_ACPI_UART_SBSA);
  WriteLe16 (Buf + DevOff + 18U, 22U); // GAS offset
  WriteLe16 (Buf + DevOff + 20U, 34U); // Size offset

  Buf[DevOff + 22U] = 0U; // MMIO
  Buf[DevOff + 23U] = 32U;
  Buf[DevOff + 25U] = 3U;
  WriteLe64 (Buf + DevOff + 26U, 0x0A990000ULL);
  WriteLe32 (Buf + DevOff + 34U, 0x1000U);

  FinalizeSdtChecksum (Buf, Total);
  return Total;
}

STATIC UINT32
BuildMcfg (OUT UINT8 Buf[76])
{
  InitSdtHeader (Buf, "MCFG", 76U, 1U);
  // Segment 0
  WriteLe64 (Buf + 44U, 0x4010000000ULL);
  WriteLe16 (Buf + 52U, 0U);
  Buf[54] = 0U;
  Buf[55] = 0xFFU;
  // Segment 1
  WriteLe64 (Buf + 60U, 0x6000000000ULL);
  WriteLe16 (Buf + 68U, 1U);
  Buf[70] = 0U;
  Buf[71] = 0x1FU;
  FinalizeSdtChecksum (Buf, 76U);
  return 76U;
}

STATIC UINT32
BuildPptt (OUT UINT8 Buf[512])
{
  UINT32 Pos;
  UINT32 L3Off;
  UINT32 L2Off;
  UINT32 L1IOff;
  UINT32 L1DOff;
  UINT32 PkgOff;
  UINT32 Cl0Off;
  UINT32 Cl1Off;
  UINT32 Idx;
  UINT32 Uids[4] = {100U, 101U, 200U, 201U};
  UINT32 Parents[4];

  memset (Buf, 0, 512U);
  Pos = 36U;

  // Shared L3 cache (8 MiB, unified)
  L3Off         = Pos;
  Buf[Pos + 0U] = 1U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 4U, 0x51U); // Size + Type + LineSize valid
  WriteLe32 (Buf + Pos + 12U, 8U * 1024U * 1024U);
  Buf[Pos + 21U] = (2U << 2); // Unified
  WriteLe16 (Buf + Pos + 22U, 64U);
  Pos += 24U;

  // Shared Cluster L2 cache (1 MiB, unified -> next L3)
  L2Off         = Pos;
  Buf[Pos + 0U] = 1U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 4U, 0x51U);
  WriteLe32 (Buf + Pos + 8U, L3Off);
  WriteLe32 (Buf + Pos + 12U, 1024U * 1024U);
  Buf[Pos + 21U] = (2U << 2);
  WriteLe16 (Buf + Pos + 22U, 64U);
  Pos += 24U;

  // L1I cache (64 KiB, instruction)
  L1IOff        = Pos;
  Buf[Pos + 0U] = 1U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 4U, 0x51U);
  WriteLe32 (Buf + Pos + 12U, 64U * 1024U);
  Buf[Pos + 21U] = (1U << 2); // Instruction
  WriteLe16 (Buf + Pos + 22U, 64U);
  Pos += 24U;

  // L1D cache (64 KiB, data)
  L1DOff        = Pos;
  Buf[Pos + 0U] = 1U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 4U, 0x51U);
  WriteLe32 (Buf + Pos + 12U, 64U * 1024U);
  Buf[Pos + 21U] = (0U << 2); // Data
  WriteLe16 (Buf + Pos + 22U, 64U);
  Pos += 24U;

  // Package node
  PkgOff        = Pos;
  Buf[Pos + 0U] = 0U;
  Buf[Pos + 1U] = 20U;
  WriteLe32 (Buf + Pos + 4U, 0x01U); // PhysicalPackage
  Pos += 20U;

  // Cluster 0 node (owns shared L2 -> L3)
  Cl0Off        = Pos;
  Buf[Pos + 0U] = 0U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 8U, PkgOff);
  WriteLe32 (Buf + Pos + 16U, 1U);
  WriteLe32 (Buf + Pos + 20U, L2Off);
  Pos += 24U;

  // Cluster 1 node (owns shared L2 -> L3)
  Cl1Off        = Pos;
  Buf[Pos + 0U] = 0U;
  Buf[Pos + 1U] = 24U;
  WriteLe32 (Buf + Pos + 8U, PkgOff);
  WriteLe32 (Buf + Pos + 16U, 1U);
  WriteLe32 (Buf + Pos + 20U, L2Off);
  Pos += 24U;

  Parents[0] = Cl0Off;
  Parents[1] = Cl0Off;
  Parents[2] = Cl1Off;
  Parents[3] = Cl1Off;

  for (Idx = 0U; Idx < 4U; Idx++) {
    Buf[Pos + 0U] = 0U;
    Buf[Pos + 1U] = 28U;
    WriteLe32 (Buf + Pos + 4U, 0x0AU); // AcpiIdValid | Leaf
    WriteLe32 (Buf + Pos + 8U, Parents[Idx]);
    WriteLe32 (Buf + Pos + 12U, Uids[Idx]);
    WriteLe32 (Buf + Pos + 16U, 2U);
    WriteLe32 (Buf + Pos + 20U, L1IOff);
    WriteLe32 (Buf + Pos + 24U, L1DOff);
    Pos += 28U;
  }

  memcpy (Buf, "PPTT", 4U);
  WriteLe32 (Buf + 4U, Pos);
  Buf[8] = 2U;
  memcpy (Buf + 10U, "SYNTH ", 6U);
  memcpy (Buf + 16U, "SYNTHPLT", 8U);
  FinalizeSdtChecksum (Buf, Pos);
  return Pos;
}

STATIC VOID
TestFullPlatformParse (VOID)
{
  UINT8                 Rsdp[36];
  UINT8                 Xsdt[128];
  UINT8                 Fadt[276];
  UINT8                 Madt[600];
  UINT8                 Gtdt[104];
  UINT8                 Spcr[80];
  UINT8                 Mcfg[76];
  UINT8                 Pptt[512];
  CONST VOID           *Tables[6];
  AC_ACPI_PLATFORM_INFO Info;
  RETURN_STATUS         Status;

  BuildFadt (Fadt);
  BuildMadt (Madt);
  BuildGtdt (Gtdt);
  BuildSpcr (Spcr);
  BuildMcfg (Mcfg);
  BuildPptt (Pptt);

  Tables[0] = Fadt;
  Tables[1] = Madt;
  Tables[2] = Gtdt;
  Tables[3] = Spcr;
  Tables[4] = Mcfg;
  Tables[5] = Pptt;
  BuildXsdt (Xsdt, Tables, 6U);
  BuildRsdpV2 (Rsdp, Xsdt);

  Status = AcAcpiParsePlatform (Rsdp, &Info);
  assert (Status == RETURN_SUCCESS);
  assert ((Info.HasFadt == TRUE) && (Info.PsciCompliant == TRUE) && (Info.PsciUseHvc == TRUE));
  assert ((strcmp (Info.OemId, "SYNTH") == 0) && (strcmp (Info.OemTableId, "SYNTHPLT") == 0));

  assert (Info.HasMadt == TRUE);
  assert (Info.CpuCount == 4U);
  assert ((Info.Cpus[0].Mpidr == 0x0000ULL) && (Info.Cpus[2].Mpidr == 0x0100ULL));
  assert ((Info.Gic.HasGicd == TRUE) && (Info.Gic.GicVersion == 3U) && (Info.Gic.GicdBaseAddress == 0x17A00000ULL));
  assert ((Info.Gic.GicrRangeCount == 1U) && (Info.Gic.GicrRanges[0].BaseAddress == 0x17A60000ULL));
  assert ((Info.Gic.ItsCount == 1U) && (Info.Gic.Its[0].ItsId == 7U) && (Info.Gic.Its[0].BaseAddress == 0x17A20000ULL));

  assert ((Info.HasPpttTopology == TRUE) && (Info.ClusterCount == 2U));
  assert ((Info.Cpus[0].ClusterId == Info.Cpus[1].ClusterId) && (Info.Cpus[2].ClusterId == Info.Cpus[3].ClusterId) &&
          (Info.Cpus[0].ClusterId != Info.Cpus[2].ClusterId));
  assert ((Info.Cpus[0].L1ICacheSize == 65536U) && (Info.Cpus[0].L1DCacheSize == 65536U) &&
          (Info.Cpus[0].L2CacheSize == 1048576U) && (Info.Cpus[0].L3CacheSize == 8388608U) &&
          (Info.Cpus[0].CacheLineSize == 64U));

  assert ((Info.HasGtdt == TRUE) && (Info.Timer.NonSecureEl1Gsiv == 30U) && (Info.Timer.VirtualTimerGsiv == 27U) &&
          (Info.Timer.NonSecureEl2Gsiv == 26U) && (Info.Timer.VirtualEl2Gsiv == 28U));

  assert ((Info.HasSerial == TRUE) && (Info.Serial.FromDbg2 == FALSE) &&
          (Info.Serial.InterfaceType == AC_ACPI_UART_PL011) && (Info.Serial.BaseAddress == 0x09000000ULL) &&
          (Info.Serial.BaudRate == 115200U) && (Info.Serial.InterruptGsiv == 33U));

  assert ((Info.HasMcfg == TRUE) && (Info.PcieSegmentCount == 2U));
  assert ((Info.PcieSegments[0].BaseAddress == 0x4010000000ULL) && (Info.PcieSegments[1].SegmentGroup == 1U));
}

STATIC VOID
TestDbg2AndMpidrClusterFallback (VOID)
{
  UINT8                 Rsdp[36];
  UINT8                 Xsdt[128];
  UINT8                 Madt[600];
  UINT8                 Dbg2[128];
  CONST VOID           *Tables[2];
  AC_ACPI_PLATFORM_INFO Info;
  RETURN_STATUS         Status;

  BuildMadt (Madt);
  BuildDbg2 (Dbg2);

  Tables[0] = Madt;
  Tables[1] = Dbg2;
  BuildXsdt (Xsdt, Tables, 2U);
  BuildRsdpV2 (Rsdp, Xsdt);

  Status = AcAcpiParsePlatform (Rsdp, &Info);
  assert (Status == RETURN_SUCCESS);
  assert ((Info.HasSerial == TRUE) && (Info.Serial.FromDbg2 == TRUE) &&
          (Info.Serial.InterfaceType == AC_ACPI_UART_SBSA) && (Info.Serial.BaseAddress == 0x0A990000ULL) &&
          (Info.Serial.AddressSize == 0x1000U));
  assert ((Info.HasPpttTopology == FALSE) && (Info.ClusterCount == 2U));
  assert ((Info.Cpus[0].ClusterId == Info.Cpus[1].ClusterId) && (Info.Cpus[0].ClusterId != Info.Cpus[2].ClusterId));
}

STATIC VOID
TestInvalidTablesRejected (VOID)
{
  UINT8                 Rsdp[36];
  UINT8                 Xsdt[128];
  UINT8                 Madt[600];
  CONST VOID           *Tables[1];
  AC_ACPI_PLATFORM_INFO Info;

  BuildMadt (Madt);
  Tables[0] = Madt;
  BuildXsdt (Xsdt, Tables, 1U);
  BuildRsdpV2 (Rsdp, Xsdt);

  // Corrupt MADT checksum
  Madt[44] ^= 0xFFU;
  assert (AcAcpiParsePlatform (Rsdp, &Info) == RETURN_INVALID_PARAMETER);

  // Restore MADT and corrupt RSDP checksum
  Madt[44] ^= 0xFFU;
  Rsdp[8] ^= 0x01U;
  assert (AcAcpiParsePlatform (Rsdp, &Info) == RETURN_INVALID_PARAMETER);

  // Bad RSDP signature
  Rsdp[0] = 'X';
  assert (AcAcpiParsePlatform (Rsdp, &Info) == RETURN_INVALID_PARAMETER);
}

STATIC VOID
TestIortAndAmlTopology (VOID)
{
  UINT8                 Rsdp[36];
  UINT8                 Xsdt[128];
  UINT8                 Fadt[276];
  UINT8                 Madt[600];
  UINT8                 Mcfg[76];
  UINT8                 Iort[160];
  UINT8                 Dsdt[512];
  UINT8                 Ssdt[256];
  UINT8                 CorruptAml[48];
  CONST VOID           *Tables[5];
  AC_ACPI_PLATFORM_INFO Info;
  RETURN_STATUS         Status;

  BuildSyntheticDsdt (Dsdt);
  BuildSyntheticSsdt (Ssdt);
  BuildFadtWithDsdt (Fadt, Dsdt);
  BuildMadt (Madt);
  BuildMcfg (Mcfg);
  BuildIort (Iort);

  Tables[0] = Fadt;
  Tables[1] = Madt;
  Tables[2] = Mcfg;
  Tables[3] = Iort;
  Tables[4] = Ssdt;
  BuildXsdt (Xsdt, Tables, 5U);
  BuildRsdpV2 (Rsdp, Xsdt);

  Status = AcAcpiParsePlatform (Rsdp, &Info);
  assert (Status == RETURN_SUCCESS);
  assert ((Info.HasIort == TRUE) && (Info.HasAmlTopology == TRUE));
  assert (Info.DsdtAddress == (UINT64)(UINTN)Dsdt);

  /* Verify PCIe segment 0 received IORT ITS ID, _CCA, _CRS windows, and _PRT routing */
  assert ((Info.PcieSegments[0].HasIort == TRUE) && (Info.PcieSegments[0].IortItsId == 7U));
  assert ((Info.PcieSegments[0].HasCca == TRUE) && (Info.PcieSegments[0].DmaCoherent == TRUE));
  assert (Info.PcieSegments[0].WindowCount == 3U);
  assert ((Info.PcieSegments[0].Windows[0].Type == AcAcpiPcieWindowMem32) &&
          (Info.PcieSegments[0].Windows[0].CpuAddress == 0x10000000ULL) &&
          (Info.PcieSegments[0].Windows[0].Length == 0x2EFF0000ULL));
  assert ((Info.PcieSegments[0].Windows[1].Type == AcAcpiPcieWindowMem64Pref) &&
          (Info.PcieSegments[0].Windows[1].CpuAddress == 0x8000000000ULL) &&
          (Info.PcieSegments[0].Windows[1].Length == 0x80000000ULL));
  assert ((Info.PcieSegments[0].Windows[2].Type == AcAcpiPcieWindowIo) &&
          (Info.PcieSegments[0].Windows[2].PciAddress == 0ULL) &&
          (Info.PcieSegments[0].Windows[2].CpuAddress == 0x3EFF0000ULL) &&
          (Info.PcieSegments[0].Windows[2].Length == 0x10000ULL));
  assert ((Info.PcieSegments[0].PrtCount == 1U) && (Info.PcieSegments[0].Prt[0].Device == 1U) &&
          (Info.PcieSegments[0].Prt[0].Pin == 0U) && (Info.PcieSegments[0].Prt[0].Gsiv == 36U));

  /* Verify SSDT USB0 platform device extracted and ACPI0007 CPU0 filtered out */
  assert (Info.PlatformDeviceCount == 1U);
  assert ((strcmp (Info.PlatformDevices[0].Name, "USB0") == 0) &&
          (strcmp (Info.PlatformDevices[0].Hid, "PNP0D10") == 0) && (strcmp (Info.PlatformDevices[0].Uid, "1") == 0));
  assert ((Info.PlatformDevices[0].HasCca == TRUE) && (Info.PlatformDevices[0].DmaCoherent == TRUE));
  assert ((Info.PlatformDevices[0].MmioCount == 1U) && (Info.PlatformDevices[0].Mmio[0].BaseAddress == 0x0A000000ULL) &&
          (Info.PlatformDevices[0].Mmio[0].Length == 0x10000ULL));
  assert ((Info.PlatformDevices[0].IrqCount == 1U) && (Info.PlatformDevices[0].Irqs[0].Gsiv == 48U) &&
          ((Info.PlatformDevices[0].Irqs[0].Flags & AC_ACPI_IRQ_FLAG_ACTIVE_LOW) != 0U));

  /* Truncated / malformed AML inside valid checksum must not crash or corrupt Info */
  InitSdtHeader (CorruptAml, "SSDT", sizeof (CorruptAml), 2U);
  CorruptAml[36] = 0x5BU;
  CorruptAml[37] = 0x82U;
  CorruptAml[38] = 0xFFU; /* Out-of-bounds PkgLength */
  FinalizeSdtChecksum (CorruptAml, sizeof (CorruptAml));
  assert (AcAcpiParseAmlTable (CorruptAml, sizeof (CorruptAml), &Info) == RETURN_SUCCESS);
}

int
main (void)
{
  TestFullPlatformParse ();
  TestDbg2AndMpidrClusterFallback ();
  TestIortAndAmlTopology ();
  TestInvalidTablesRejected ();
  printf ("AcAcpiLibTest: PASS\n");
  return 0;
}
