/** @file
  Lightweight declarative AML (DSDT/SSDT) resource parser for ARM64 ACPI platforms.

  Extracts static Device topology (_HID, _CID, _UID, _SEG, _BBN, _CCA, _CRS, _PRT)
  without executing AML methods, enforcing strict bounds and recursion depth limits.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcpiFormat.h"

#define AML_MAX_DEPTH 24U

#define AML_OP_ZERO       0x00U
#define AML_OP_ONE        0x01U
#define AML_OP_ALIAS      0x06U
#define AML_OP_NAME       0x08U
#define AML_OP_BYTE       0x0AU
#define AML_OP_WORD       0x0BU
#define AML_OP_DWORD      0x0CU
#define AML_OP_STRING     0x0DU
#define AML_OP_QWORD      0x0EU
#define AML_OP_SCOPE      0x10U
#define AML_OP_BUFFER     0x11U
#define AML_OP_PACKAGE    0x12U
#define AML_OP_VAR_PKG    0x13U
#define AML_OP_METHOD     0x14U
#define AML_OP_EXTERNAL   0x15U
#define AML_OP_EXT_PREFIX 0x5BU
#define AML_OP_RETURN     0xA4U
#define AML_OP_ONES       0xFFU

#define AML_EXT_OP_REGION    0x80U
#define AML_EXT_FIELD        0x81U
#define AML_EXT_DEVICE       0x82U
#define AML_EXT_PROCESSOR    0x83U
#define AML_EXT_POWER_RES    0x84U
#define AML_EXT_THERMAL_ZONE 0x85U
#define AML_EXT_INDEX_FIELD  0x86U
#define AML_EXT_BANK_FIELD   0x87U
#define AML_EXT_DATA_REGION  0x88U

#define ACPI_RES_END_TAG     0x79U
#define ACPI_RES_MEM32_FIXED 0x86U
#define ACPI_RES_DWORD_ADDR  0x87U
#define ACPI_RES_EXT_IRQ     0x89U
#define ACPI_RES_QWORD_ADDR  0x8AU

typedef struct {
  BOOLEAN                Valid;
  CHAR8                  Name[8];
  CHAR8                  Hid[16];
  CHAR8                  Cid[16];
  CHAR8                  Uid[16];
  BOOLEAN                HasSeg;
  UINT16                 Segment;
  BOOLEAN                HasBbn;
  UINT8                  BaseBus;
  BOOLEAN                HasCca;
  BOOLEAN                DmaCoherent;
  BOOLEAN                HasSta;
  UINT32                 Sta;
  UINT32                 WindowCount;
  AC_ACPI_PCIE_WINDOW    Windows[AC_ACPI_MAX_PCIE_WINDOWS];
  UINT32                 PrtCount;
  AC_ACPI_PCIE_PRT_ENTRY Prt[AC_ACPI_MAX_PCIE_PRT];
  UINT32                 MmioCount;
  AC_ACPI_MMIO_RANGE     Mmio[AC_ACPI_MAX_DEV_MMIO];
  UINT32                 IrqCount;
  AC_ACPI_IRQ_DESC       Irqs[AC_ACPI_MAX_DEV_IRQS];
} AML_DEVICE_ACCUM;

STATIC
BOOLEAN
AmlIsLeadNameChar (IN UINT8 Ch)
{
  return (((Ch >= 'A') && (Ch <= 'Z')) || (Ch == '_'));
}

STATIC
BOOLEAN
AmlIsNameChar (IN UINT8 Ch)
{
  return (AmlIsLeadNameChar (Ch) || ((Ch >= '0') && (Ch <= '9')));
}

STATIC
BOOLEAN
AmlStrEq (IN CONST CHAR8 *A, IN CONST CHAR8 *B)
{
  UINTN Idx;

  for (Idx = 0U;; Idx++) {
    if (A[Idx] != B[Idx]) {
      return FALSE;
    }

    if (A[Idx] == '\0') {
      return TRUE;
    }
  }
}

STATIC
VOID
AmlCopyStr (OUT CHAR8 *Dst, IN UINTN DstSize, IN CONST CHAR8 *Src)
{
  UINTN Idx;

  if ((Dst == NULL) || (DstSize == 0U)) {
    return;
  }

  for (Idx = 0U; (Idx + 1U < DstSize) && (Src[Idx] != '\0'); Idx++) {
    Dst[Idx] = Src[Idx];
  }

  Dst[Idx] = '\0';
}

STATIC
VOID
AmlFormatU64Dec (OUT CHAR8 *Dst, IN UINTN DstSize, IN UINT64 Value)
{
  CHAR8 Tmp[24];
  UINTN Len;
  UINTN Idx;

  if (DstSize < 2U) {
    if (DstSize == 1U) {
      Dst[0] = '\0';
    }

    return;
  }

  Len = 0U;
  do {
    Tmp[Len++] = (CHAR8)('0' + (Value % 10ULL));
    Value /= 10ULL;
  } while ((Value != 0ULL) && (Len < sizeof (Tmp)));

  for (Idx = 0U; (Idx < Len) && (Idx + 1U < DstSize); Idx++) {
    Dst[Idx] = Tmp[Len - 1U - Idx];
  }

  Dst[Idx] = '\0';
}

STATIC
VOID
AmlDecodeEisaId (IN UINT32 RawLe32, OUT CHAR8 Out[16])
{
  STATIC CONST CHAR8 Hex[] = "0123456789ABCDEF";
  UINT32             Be;

  Be = ((RawLe32 & 0x000000FFU) << 24) | ((RawLe32 & 0x0000FF00U) << 8) | ((RawLe32 & 0x00FF0000U) >> 8) |
       ((RawLe32 & 0xFF000000U) >> 24);

  Out[0] = (CHAR8)(((Be >> 26) & 0x1FU) + '@');
  Out[1] = (CHAR8)(((Be >> 21) & 0x1FU) + '@');
  Out[2] = (CHAR8)(((Be >> 16) & 0x1FU) + '@');
  Out[3] = Hex[(Be >> 12) & 0xFU];
  Out[4] = Hex[(Be >> 8) & 0xFU];
  Out[5] = Hex[(Be >> 4) & 0xFU];
  Out[6] = Hex[Be & 0xFU];
  Out[7] = '\0';
}

/**
  Decode an AML PkgLength starting at Buf[*Pos] and return the absolute end offset of the package.
**/
STATIC
BOOLEAN
AmlReadPkgLength (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, OUT UINT32 *PkgEndOut)
{
  UINT32 Start;
  UINT8  Lead;
  UINT32 ExtraBytes;
  UINT32 PkgLen;
  UINT32 Idx;

  Start = *Pos;
  if (Start >= Limit) {
    return FALSE;
  }

  Lead       = Buf[Start];
  ExtraBytes = (UINT32)(Lead >> 6);
  if ((ExtraBytes > 3U) || ((Limit - Start) < (1U + ExtraBytes))) {
    return FALSE;
  }

  if (ExtraBytes == 0U) {
    PkgLen = (UINT32)(Lead & 0x3FU);
  } else {
    PkgLen = (UINT32)(Lead & 0x0FU);
    for (Idx = 0U; Idx < ExtraBytes; Idx++) {
      PkgLen |= ((UINT32)Buf[Start + 1U + Idx]) << (4U + (Idx * 8U));
    }
  }

  if ((PkgLen < (1U + ExtraBytes)) || (PkgLen > (Limit - Start))) {
    return FALSE;
  }

  *Pos       = Start + 1U + ExtraBytes;
  *PkgEndOut = Start + PkgLen;
  return TRUE;
}

/**
  Parse an AML NameString and extract its terminal 4-char NameSeg.
**/
STATIC
BOOLEAN
AmlReadNameString (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, OUT CHAR8 NameSegOut[5])
{
  UINT32 Cur;
  UINT32 SegCount;
  UINT32 Idx;

  Cur = *Pos;
  while ((Cur < Limit) && ((Buf[Cur] == '\\') || (Buf[Cur] == '^'))) {
    Cur++;
  }

  if (Cur >= Limit) {
    return FALSE;
  }

  NameSegOut[0] = '\0';
  if (Buf[Cur] == 0x00U) {
    *Pos = Cur + 1U;
    return TRUE;
  }

  if (Buf[Cur] == 0x2EU) {
    SegCount = 2U;
    Cur++;
  } else if (Buf[Cur] == 0x2FU) {
    Cur++;
    if (Cur >= Limit) {
      return FALSE;
    }

    SegCount = Buf[Cur++];
    if (SegCount == 0U) {
      *Pos = Cur;
      return TRUE;
    }
  } else if (AmlIsLeadNameChar (Buf[Cur])) {
    SegCount = 1U;
  } else {
    return FALSE;
  }

  if ((SegCount > 64U) || ((Limit - Cur) < (SegCount * 4U))) {
    return FALSE;
  }

  for (Idx = 0U; Idx < SegCount; Idx++) {
    CONST UINT8 *Seg = Buf + Cur + (Idx * 4U);
    if (!AmlIsLeadNameChar (Seg[0]) || !AmlIsNameChar (Seg[1]) || !AmlIsNameChar (Seg[2]) || !AmlIsNameChar (Seg[3])) {
      return FALSE;
    }

    if (Idx == (SegCount - 1U)) {
      NameSegOut[0] = (CHAR8)Seg[0];
      NameSegOut[1] = (CHAR8)Seg[1];
      NameSegOut[2] = (CHAR8)Seg[2];
      NameSegOut[3] = (CHAR8)Seg[3];
      NameSegOut[4] = '\0';
    }
  }

  *Pos = Cur + (SegCount * 4U);
  return TRUE;
}

/**
  Parse an AML integer data object (Zero/One/Ones/Byte/Word/DWord/QWord).
**/
STATIC
BOOLEAN
AmlReadInteger (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, OUT UINT64 *ValOut)
{
  UINT32 Cur;
  UINT8  Op;

  Cur = *Pos;
  if (Cur >= Limit) {
    return FALSE;
  }

  Op = Buf[Cur++];
  switch (Op) {
    case AML_OP_ZERO:
      *ValOut = 0ULL;
      *Pos    = Cur;
      return TRUE;
    case AML_OP_ONE:
      *ValOut = 1ULL;
      *Pos    = Cur;
      return TRUE;
    case AML_OP_ONES:
      *ValOut = MAX_UINT64;
      *Pos    = Cur;
      return TRUE;
    case AML_OP_BYTE:
      if ((Limit - Cur) < 1U) {
        return FALSE;
      }

      *ValOut = (UINT64)Buf[Cur];
      *Pos    = Cur + 1U;
      return TRUE;
    case AML_OP_WORD:
      if ((Limit - Cur) < 2U) {
        return FALSE;
      }

      *ValOut = (UINT64)AcpiReadLe16 (Buf + Cur);
      *Pos    = Cur + 2U;
      return TRUE;
    case AML_OP_DWORD:
      if ((Limit - Cur) < 4U) {
        return FALSE;
      }

      *ValOut = (UINT64)AcpiReadLe32 (Buf + Cur);
      *Pos    = Cur + 4U;
      return TRUE;
    case AML_OP_QWORD:
      if ((Limit - Cur) < 8U) {
        return FALSE;
      }

      *ValOut = AcpiReadLe64 (Buf + Cur);
      *Pos    = Cur + 8U;
      return TRUE;
    default:
      return FALSE;
  }
}

/**
  Parse an AML ASCII string data object.
**/
STATIC
BOOLEAN
AmlReadString (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, OUT CHAR8 *Dst, IN UINTN DstSize)
{
  UINT32 Cur;
  UINTN  OutIdx;

  Cur = *Pos;
  if ((Cur >= Limit) || (Buf[Cur] != AML_OP_STRING)) {
    return FALSE;
  }

  Cur++;
  OutIdx = 0U;
  while ((Cur < Limit) && (Buf[Cur] != 0U)) {
    if ((Dst != NULL) && (OutIdx + 1U < DstSize)) {
      Dst[OutIdx++] = (CHAR8)Buf[Cur];
    }

    Cur++;
  }

  if (Cur >= Limit) {
    return FALSE;
  }

  if ((Dst != NULL) && (DstSize > 0U)) {
    Dst[OutIdx] = '\0';
  }

  *Pos = Cur + 1U;
  return TRUE;
}

/**
  Skip one AML DataRefObject (Integer, String, Buffer, Package, or NameString).
**/
STATIC
BOOLEAN
AmlSkipDataObject (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, IN UINT32 Depth)
{
  UINT64 DummyVal;
  UINT32 Cur;
  UINT32 End;
  CHAR8  DummySeg[5];

  if (Depth >= AML_MAX_DEPTH) {
    return FALSE;
  }

  Cur = *Pos;
  if (Cur >= Limit) {
    return FALSE;
  }

  if (AmlReadInteger (Buf, Limit, Pos, &DummyVal)) {
    return TRUE;
  }

  if (Buf[Cur] == AML_OP_STRING) {
    return AmlReadString (Buf, Limit, Pos, NULL, 0U);
  }

  if ((Buf[Cur] == AML_OP_BUFFER) || (Buf[Cur] == AML_OP_PACKAGE) || (Buf[Cur] == AML_OP_VAR_PKG)) {
    Cur++;
    if (!AmlReadPkgLength (Buf, Limit, &Cur, &End)) {
      return FALSE;
    }

    *Pos = End;
    return TRUE;
  }

  if (AmlReadNameString (Buf, Limit, Pos, DummySeg)) {
    return TRUE;
  }

  return FALSE;
}

/**
  Parse a _HID or _CID value (either EISAID DWORD integer or ASCII string).
**/
STATIC
BOOLEAN
AmlReadIdValue (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, OUT CHAR8 IdOut[16])
{
  UINT64 IntVal;

  if (AmlReadString (Buf, Limit, Pos, IdOut, 16U)) {
    return TRUE;
  }

  if (AmlReadInteger (Buf, Limit, Pos, &IntVal)) {
    AmlDecodeEisaId ((UINT32)IntVal, IdOut);
    return TRUE;
  }

  return FALSE;
}

/**
  Parse an ACPI Resource Template buffer (_CRS) into MMIO/PCIe windows and IRQs.
**/
STATIC
VOID
AmlParseCrsBuffer (IN CONST UINT8 *Res, IN UINT32 ResLen, IN OUT AML_DEVICE_ACCUM *Dev)
{
  UINT32 Pos;

  Pos = 0U;
  while (Pos < ResLen) {
    UINT8 Tag = Res[Pos];

    if ((Tag & 0x80U) == 0U) {
      UINT32 SmallLen = (UINT32)(Tag & 0x07U);

      if ((Tag == ACPI_RES_END_TAG) || ((ResLen - Pos) < (1U + SmallLen))) {
        break;
      }

      Pos += 1U + SmallLen;
      continue;
    }

    if ((ResLen - Pos) < 3U) {
      break;
    }

    {
      UINT32       LargeLen = (UINT32)AcpiReadLe16 (Res + Pos + 1U);
      CONST UINT8 *Body;

      if ((ResLen - Pos) < (3U + LargeLen)) {
        break;
      }

      Body = Res + Pos + 3U;

      if ((Tag == ACPI_RES_MEM32_FIXED) && (LargeLen >= 9U)) {
        UINT64 Base = (UINT64)AcpiReadLe32 (Body + 1U);
        UINT64 Len  = (UINT64)AcpiReadLe32 (Body + 5U);

        if ((Len != 0ULL) && (Dev->MmioCount < AC_ACPI_MAX_DEV_MMIO)) {
          Dev->Mmio[Dev->MmioCount].BaseAddress = Base;
          Dev->Mmio[Dev->MmioCount].Length      = Len;
          Dev->MmioCount++;
        }
      } else if ((Tag == ACPI_RES_DWORD_ADDR) && (LargeLen >= 23U)) {
        UINT8  ResType   = Body[0];
        UINT8  SpecFlags = Body[2];
        UINT64 MinAddr   = (UINT64)AcpiReadLe32 (Body + 7U);
        UINT64 Trans     = (UINT64)AcpiReadLe32 (Body + 15U);
        UINT64 Len       = (UINT64)AcpiReadLe32 (Body + 19U);

        if (Len != 0ULL) {
          if (ResType == 0U) {
            if (Dev->WindowCount < AC_ACPI_MAX_PCIE_WINDOWS) {
              AC_ACPI_PCIE_WINDOW *Win = &Dev->Windows[Dev->WindowCount++];
              Win->Type                = AcAcpiPcieWindowMem32;
              Win->PciAddress          = MinAddr;
              Win->CpuAddress          = MinAddr + Trans;
              Win->Length              = Len;
            }

            if (Dev->MmioCount < AC_ACPI_MAX_DEV_MMIO) {
              Dev->Mmio[Dev->MmioCount].BaseAddress = MinAddr + Trans;
              Dev->Mmio[Dev->MmioCount].Length      = Len;
              Dev->MmioCount++;
            }
          } else if (ResType == 1U) {
            if (Dev->WindowCount < AC_ACPI_MAX_PCIE_WINDOWS) {
              AC_ACPI_PCIE_WINDOW *Win = &Dev->Windows[Dev->WindowCount++];
              Win->Type                = AcAcpiPcieWindowIo;
              Win->PciAddress          = MinAddr;
              Win->CpuAddress          = MinAddr + Trans;
              Win->Length              = Len;
            }
          }

          (VOID) SpecFlags;
        }
      } else if ((Tag == ACPI_RES_QWORD_ADDR) && (LargeLen >= 43U)) {
        UINT8  ResType   = Body[0];
        UINT8  SpecFlags = Body[2];
        UINT64 MinAddr   = AcpiReadLe64 (Body + 11U);
        UINT64 Trans     = AcpiReadLe64 (Body + 27U);
        UINT64 Len       = AcpiReadLe64 (Body + 35U);

        if (Len != 0ULL) {
          if (ResType == 0U) {
            BOOLEAN IsPrefetch = (((SpecFlags >> 1) & 0x03U) == 3U);

            if (Dev->WindowCount < AC_ACPI_MAX_PCIE_WINDOWS) {
              AC_ACPI_PCIE_WINDOW *Win = &Dev->Windows[Dev->WindowCount++];
              Win->Type                = IsPrefetch ? AcAcpiPcieWindowMem64Pref : AcAcpiPcieWindowMem64;
              Win->PciAddress          = MinAddr;
              Win->CpuAddress          = MinAddr + Trans;
              Win->Length              = Len;
            }

            if (Dev->MmioCount < AC_ACPI_MAX_DEV_MMIO) {
              Dev->Mmio[Dev->MmioCount].BaseAddress = MinAddr + Trans;
              Dev->Mmio[Dev->MmioCount].Length      = Len;
              Dev->MmioCount++;
            }
          } else if (ResType == 1U) {
            if (Dev->WindowCount < AC_ACPI_MAX_PCIE_WINDOWS) {
              AC_ACPI_PCIE_WINDOW *Win = &Dev->Windows[Dev->WindowCount++];
              Win->Type                = AcAcpiPcieWindowIo;
              Win->PciAddress          = MinAddr;
              Win->CpuAddress          = MinAddr + Trans;
              Win->Length              = Len;
            }
          }
        }
      } else if ((Tag == ACPI_RES_EXT_IRQ) && (LargeLen >= 6U)) {
        UINT8  IrqFlags = Body[0];
        UINT8  Count    = Body[1];
        UINT32 Flags;
        UINT8  Idx;

        Flags = 0U;
        if ((IrqFlags & (1U << 1)) != 0U) {
          Flags |= AC_ACPI_IRQ_FLAG_EDGE;
        }

        if ((IrqFlags & (1U << 2)) != 0U) {
          Flags |= AC_ACPI_IRQ_FLAG_ACTIVE_LOW;
        }

        for (Idx = 0U; (Idx < Count) && ((2U + ((UINT32)(Idx + 1U) * 4U)) <= LargeLen); Idx++) {
          if (Dev->IrqCount < AC_ACPI_MAX_DEV_IRQS) {
            Dev->Irqs[Dev->IrqCount].Gsiv  = AcpiReadLe32 (Body + 2U + ((UINT32)Idx * 4U));
            Dev->Irqs[Dev->IrqCount].Flags = Flags;
            Dev->IrqCount++;
          }
        }
      }

      Pos += 3U + LargeLen;
    }
  }
}

/**
  Parse a static _PRT Package of {Address, Pin, Source, SourceIndex} entries.
**/
STATIC
VOID
AmlParsePrtPackage (IN CONST UINT8 *Buf, IN UINT32 PkgStart, IN UINT32 PkgEnd, IN OUT AML_DEVICE_ACCUM *Dev)
{
  UINT32 Cur;
  UINT8  NumElems;
  UINT32 Idx;

  Cur = PkgStart;
  if (Cur >= PkgEnd) {
    return;
  }

  NumElems = Buf[Cur++];
  for (Idx = 0U; (Idx < NumElems) && (Cur < PkgEnd); Idx++) {
    UINT32 SubEnd;
    UINT8  SubElems;
    UINT64 AddrVal;
    UINT64 PinVal;
    UINT64 SrcVal;
    UINT64 SrcIdx;

    if (Buf[Cur] != AML_OP_PACKAGE) {
      if (!AmlSkipDataObject (Buf, PkgEnd, &Cur, 1U)) {
        break;
      }

      continue;
    }

    Cur++;
    if (!AmlReadPkgLength (Buf, PkgEnd, &Cur, &SubEnd) || (Cur >= SubEnd)) {
      break;
    }

    SubElems = Buf[Cur++];
    if ((SubElems >= 4U) && AmlReadInteger (Buf, SubEnd, &Cur, &AddrVal) &&
        AmlReadInteger (Buf, SubEnd, &Cur, &PinVal) && AmlReadInteger (Buf, SubEnd, &Cur, &SrcVal) &&
        (SrcVal == 0ULL) && AmlReadInteger (Buf, SubEnd, &Cur, &SrcIdx)) {
      if (Dev->PrtCount < AC_ACPI_MAX_PCIE_PRT) {
        AC_ACPI_PCIE_PRT_ENTRY *Ent = &Dev->Prt[Dev->PrtCount++];

        Ent->Device = (UINT8)((AddrVal >> 16) & 0x1FU);
        Ent->Pin    = (UINT8)(PinVal & 0x03U);
        Ent->Gsiv   = (UINT32)SrcIdx;
        Ent->Flags  = 0U;
      }
    }

    Cur = SubEnd;
  }
}

STATIC
BOOLEAN
AmlIsPciRootId (IN CONST CHAR8 *Id)
{
  return (AmlStrEq (Id, "PNP0A08") || AmlStrEq (Id, "PNP0A03"));
}

/**
  Commit a parsed AML Device into AC_ACPI_PLATFORM_INFO (PCIe segment or generic platform device).
**/
STATIC
VOID
AmlCommitDevice (IN CONST AML_DEVICE_ACCUM *Dev, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32 Idx;

  if (!Dev->Valid) {
    return;
  }

  if (AmlIsPciRootId (Dev->Hid) || AmlIsPciRootId (Dev->Cid)) {
    UINT16                SegGroup = Dev->HasSeg ? Dev->Segment : 0U;
    UINT8                 BaseBus  = Dev->HasBbn ? Dev->BaseBus : 0U;
    AC_ACPI_PCIE_SEGMENT *Target   = NULL;

    for (Idx = 0U; Idx < Info->PcieSegmentCount; Idx++) {
      if ((Info->PcieSegments[Idx].SegmentGroup == SegGroup) &&
          ((!Dev->HasBbn) || (Info->PcieSegments[Idx].StartBus == BaseBus))) {
        Target = &Info->PcieSegments[Idx];
        break;
      }
    }

    if (Target == NULL) {
      for (Idx = 0U; Idx < Info->PcieSegmentCount; Idx++) {
        if (Info->PcieSegments[Idx].SegmentGroup == SegGroup) {
          Target = &Info->PcieSegments[Idx];
          break;
        }
      }
    }

    if (Target != NULL) {
      if (Dev->HasCca) {
        Target->HasCca      = TRUE;
        Target->DmaCoherent = Dev->DmaCoherent;
      }

      if (Dev->HasSta) {
        Target->HasSta = TRUE;
        Target->Sta    = Dev->Sta;
      }

      for (Idx = 0U; (Idx < Dev->WindowCount) && (Target->WindowCount < AC_ACPI_MAX_PCIE_WINDOWS); Idx++) {
        Target->Windows[Target->WindowCount++] = Dev->Windows[Idx];
      }

      for (Idx = 0U; (Idx < Dev->PrtCount) && (Target->PrtCount < AC_ACPI_MAX_PCIE_PRT); Idx++) {
        Target->Prt[Target->PrtCount++] = Dev->Prt[Idx];
      }
    }

    return;
  }

  /* Skip non-peripheral ACPI nodes (CPU containers, PCI IRQ links, devices with no resources). */
  if ((Dev->Hid[0] == '\0') || AmlStrEq (Dev->Hid, "ACPI0007") || AmlStrEq (Dev->Hid, "ACPI0010") ||
      AmlStrEq (Dev->Hid, "PNP0C0F") || ((Dev->MmioCount == 0U) && (Dev->IrqCount == 0U))) {
    return;
  }

  if (Info->PlatformDeviceCount >= AC_ACPI_MAX_PLATFORM_DEVS) {
    return;
  }

  {
    AC_ACPI_PLATFORM_DEVICE *Out = &Info->PlatformDevices[Info->PlatformDeviceCount++];

    ZeroMem (Out, sizeof (*Out));
    AmlCopyStr (Out->Name, sizeof (Out->Name), Dev->Name);
    AmlCopyStr (Out->Hid, sizeof (Out->Hid), Dev->Hid);
    AmlCopyStr (Out->Cid, sizeof (Out->Cid), Dev->Cid);
    AmlCopyStr (Out->Uid, sizeof (Out->Uid), Dev->Uid);
    Out->HasCca      = Dev->HasCca;
    Out->DmaCoherent = Dev->DmaCoherent;
    Out->MmioCount   = Dev->MmioCount;
    for (Idx = 0U; Idx < Dev->MmioCount; Idx++) {
      Out->Mmio[Idx] = Dev->Mmio[Idx];
    }

    Out->IrqCount = Dev->IrqCount;
    for (Idx = 0U; Idx < Dev->IrqCount; Idx++) {
      Out->Irqs[Idx] = Dev->Irqs[Idx];
    }
  }
}

/**
  Handle a NameOp directly inside a Device block.
**/
STATIC
VOID
AmlHandleDeviceName (IN CONST UINT8 *Buf, IN UINT32 Limit, IN OUT UINT32 *Pos, IN OUT AML_DEVICE_ACCUM *Dev)
{
  CHAR8  NameSeg[5];
  UINT32 Cur;

  Cur = *Pos;
  if (!AmlReadNameString (Buf, Limit, &Cur, NameSeg) || (Cur >= Limit)) {
    return;
  }

  if (AmlStrEq (NameSeg, "_HID")) {
    (VOID) AmlReadIdValue (Buf, Limit, &Cur, Dev->Hid);
  } else if (AmlStrEq (NameSeg, "_CID")) {
    if (Buf[Cur] == AML_OP_PACKAGE) {
      UINT32 PkgEnd;
      Cur++;
      if (AmlReadPkgLength (Buf, Limit, &Cur, &PkgEnd) && (Cur < PkgEnd)) {
        UINT8 Count = Buf[Cur++];
        UINT8 Idx;
        for (Idx = 0U; (Idx < Count) && (Cur < PkgEnd); Idx++) {
          CHAR8 Cand[16];
          if (AmlReadIdValue (Buf, PkgEnd, &Cur, Cand)) {
            if ((Dev->Cid[0] == '\0') || AmlIsPciRootId (Cand)) {
              AmlCopyStr (Dev->Cid, sizeof (Dev->Cid), Cand);
            }
          } else {
            break;
          }
        }

        Cur = PkgEnd;
      }
    } else {
      (VOID) AmlReadIdValue (Buf, Limit, &Cur, Dev->Cid);
    }
  } else if (AmlStrEq (NameSeg, "_UID")) {
    UINT64 UidVal;
    if (!AmlReadString (Buf, Limit, &Cur, Dev->Uid, sizeof (Dev->Uid)) && AmlReadInteger (Buf, Limit, &Cur, &UidVal)) {
      AmlFormatU64Dec (Dev->Uid, sizeof (Dev->Uid), UidVal);
    }
  } else if (AmlStrEq (NameSeg, "_SEG")) {
    UINT64 SegVal;
    if (AmlReadInteger (Buf, Limit, &Cur, &SegVal)) {
      Dev->HasSeg  = TRUE;
      Dev->Segment = (UINT16)SegVal;
    }
  } else if (AmlStrEq (NameSeg, "_BBN")) {
    UINT64 BusVal;
    if (AmlReadInteger (Buf, Limit, &Cur, &BusVal)) {
      Dev->HasBbn  = TRUE;
      Dev->BaseBus = (UINT8)BusVal;
    }
  } else if (AmlStrEq (NameSeg, "_CCA")) {
    UINT64 CcaVal;
    if (AmlReadInteger (Buf, Limit, &Cur, &CcaVal)) {
      Dev->HasCca      = TRUE;
      Dev->DmaCoherent = (CcaVal != 0ULL);
    }
  } else if (AmlStrEq (NameSeg, "_STA")) {
    UINT64 StaVal;
    if (AmlReadInteger (Buf, Limit, &Cur, &StaVal)) {
      Dev->HasSta = TRUE;
      Dev->Sta    = (UINT32)StaVal;
    }
  } else if (AmlStrEq (NameSeg, "_CRS")) {
    if (Buf[Cur] == AML_OP_BUFFER) {
      UINT32 BufEnd;
      UINT64 DeclaredLen;
      Cur++;
      if (AmlReadPkgLength (Buf, Limit, &Cur, &BufEnd) && AmlReadInteger (Buf, BufEnd, &Cur, &DeclaredLen)) {
        UINT32 Avail = BufEnd - Cur;
        if ((DeclaredLen < (UINT64)Avail) && (DeclaredLen > 0ULL)) {
          Avail = (UINT32)DeclaredLen;
        }

        AmlParseCrsBuffer (Buf + Cur, Avail, Dev);
        Cur = BufEnd;
      }
    }
  } else if (AmlStrEq (NameSeg, "_PRT")) {
    if (Buf[Cur] == AML_OP_PACKAGE) {
      UINT32 PkgEnd;
      Cur++;
      if (AmlReadPkgLength (Buf, Limit, &Cur, &PkgEnd)) {
        AmlParsePrtPackage (Buf, Cur, PkgEnd, Dev);
        Cur = PkgEnd;
      }
    }
  } else {
    (VOID) AmlSkipDataObject (Buf, Limit, &Cur, 0U);
  }

  *Pos = Cur;
}

/**
  Recursively walk an AML Scope/Device block extracting declarative devices.
**/
STATIC
VOID
AmlWalkBlock (IN CONST UINT8 *Buf, IN UINT32 Start, IN UINT32 End, IN UINT32 Depth,
              IN OUT AML_DEVICE_ACCUM *CurDev OPTIONAL, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  UINT32 Pos;

  if (Depth >= AML_MAX_DEPTH) {
    return;
  }

  Pos = Start;
  while (Pos < End) {
    UINT8 Op = Buf[Pos];

    if (Op == AML_OP_SCOPE) {
      UINT32 PkgEnd;
      UINT32 Inner;
      CHAR8  Seg[5];

      Inner = Pos + 1U;
      if (!AmlReadPkgLength (Buf, End, &Inner, &PkgEnd) || !AmlReadNameString (Buf, PkgEnd, &Inner, Seg)) {
        Pos++;
        continue;
      }

      AmlWalkBlock (Buf, Inner, PkgEnd, Depth + 1U, NULL, Info);
      Pos = PkgEnd;
      continue;
    }

    if (Op == AML_OP_NAME) {
      UINT32 Next = Pos + 1U;

      if (CurDev != NULL) {
        AmlHandleDeviceName (Buf, End, &Next, CurDev);
        if (Next > Pos) {
          Pos = Next;
          continue;
        }
      } else {
        CHAR8 Seg[5];
        if (AmlReadNameString (Buf, End, &Next, Seg) && AmlSkipDataObject (Buf, End, &Next, 0U)) {
          Pos = Next;
          continue;
        }
      }

      Pos++;
      continue;
    }

    if (Op == AML_OP_METHOD) {
      UINT32 PkgEnd;
      UINT32 Inner = Pos + 1U;

      if (AmlReadPkgLength (Buf, End, &Inner, &PkgEnd)) {
        if (CurDev != NULL) {
          CHAR8  MethodSeg[5];
          UINT64 RetVal;

          if (AmlReadNameString (Buf, PkgEnd, &Inner, MethodSeg) && AmlStrEq (MethodSeg, "_STA") &&
              ((Inner + 2U) <= PkgEnd)) {
            Inner++; /* MethodFlags */
            if ((Buf[Inner] == AML_OP_RETURN) && ((Inner + 1U) < PkgEnd)) {
              UINT32 RetPos = Inner + 1U;
              if (AmlReadInteger (Buf, PkgEnd, &RetPos, &RetVal) && (RetPos == PkgEnd)) {
                CurDev->HasSta = TRUE;
                CurDev->Sta    = (UINT32)RetVal;
              }
            }
          }
        }

        Pos = PkgEnd;
        continue;
      }

      Pos++;
      continue;
    }

    if (Op == AML_OP_EXT_PREFIX) {
      if ((Pos + 1U) >= End) {
        break;
      }

      {
        UINT8  ExtOp = Buf[Pos + 1U];
        UINT32 Inner = Pos + 2U;
        UINT32 PkgEnd;

        if (ExtOp == AML_EXT_DEVICE) {
          CHAR8 DevName[5];

          if (AmlReadPkgLength (Buf, End, &Inner, &PkgEnd) && AmlReadNameString (Buf, PkgEnd, &Inner, DevName)) {
            AML_DEVICE_ACCUM ChildDev;

            ZeroMem (&ChildDev, sizeof (ChildDev));
            ChildDev.Valid = TRUE;
            AmlCopyStr (ChildDev.Name, sizeof (ChildDev.Name), DevName);
            AmlWalkBlock (Buf, Inner, PkgEnd, Depth + 1U, &ChildDev, Info);
            AmlCommitDevice (&ChildDev, Info);
            Pos = PkgEnd;
            continue;
          }
        } else if ((ExtOp == AML_EXT_FIELD) || (ExtOp == AML_EXT_INDEX_FIELD) || (ExtOp == AML_EXT_BANK_FIELD) ||
                   (ExtOp == AML_EXT_PROCESSOR) || (ExtOp == AML_EXT_POWER_RES) || (ExtOp == AML_EXT_THERMAL_ZONE)) {
          if (AmlReadPkgLength (Buf, End, &Inner, &PkgEnd)) {
            Pos = PkgEnd;
            continue;
          }
        } else if (ExtOp == AML_EXT_OP_REGION) {
          CHAR8  Seg[5];
          UINT64 OffVal;
          UINT64 LenVal;

          if (AmlReadNameString (Buf, End, &Inner, Seg) && (Inner < End)) {
            Inner++; /* RegionSpace */
            if (AmlReadInteger (Buf, End, &Inner, &OffVal) && AmlReadInteger (Buf, End, &Inner, &LenVal)) {
              Pos = Inner;
              continue;
            }
          }
        }
      }

      Pos += 2U;
      continue;
    }

    if (Op == AML_OP_EXTERNAL) {
      UINT32 Next = Pos + 1U;
      CHAR8  Seg[5];
      if (AmlReadNameString (Buf, End, &Next, Seg) && ((End - Next) >= 2U)) {
        Pos = Next + 2U;
        continue;
      }
    }

    if (Op == AML_OP_ALIAS) {
      UINT32 Next = Pos + 1U;
      CHAR8  Seg1[5];
      CHAR8  Seg2[5];
      if (AmlReadNameString (Buf, End, &Next, Seg1) && AmlReadNameString (Buf, End, &Next, Seg2)) {
        Pos = Next;
        continue;
      }
    }

    Pos++;
  }
}

RETURN_STATUS
EFIAPI
AcAcpiParseAmlTable (IN CONST VOID *Table, IN UINT32 Length, IN OUT AC_ACPI_PLATFORM_INFO *Info)
{
  CONST UINT8 *Bytes;
  UINT32       Sig;
  UINT32       TableLen;

  if ((Table == NULL) || (Info == NULL) || (Length < ACPI_SDT_HEADER_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes = (CONST UINT8 *)Table;
  Sig   = AcpiReadLe32 (Bytes);
  if ((Sig != AC_ACPI_SIG_DSDT) && (Sig != AC_ACPI_SIG_SSDT)) {
    return RETURN_INVALID_PARAMETER;
  }

  TableLen = AcpiReadLe32 (Bytes + 4U);
  if ((TableLen < ACPI_SDT_HEADER_SIZE) || (TableLen > Length) || !AcAcpiValidateChecksum (Bytes, TableLen)) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->HasAmlTopology = TRUE;
  AmlWalkBlock (Bytes, ACPI_SDT_HEADER_SIZE, TableLen, 0U, NULL, Info);
  return RETURN_SUCCESS;
}
