/** @file
  ADT root, /chosen, /product, /options, /defaults, and /psci synthesis.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

#define ADT_NVRAM_BANK_SIZE 0x2000U

/**
  Compute 8-bit CHRP NVRAM header checksum over 16-byte header (skipping byte 1).
**/
STATIC
UINT8
AdtChrpHeaderChecksum (IN CONST UINT8 *Hdr)
{
  UINT32 Sum;
  UINTN  Idx;

  Sum = Hdr[0];
  for (Idx = 2U; Idx < 16U; Idx++) {
    Sum += Hdr[Idx];
  }

  while (Sum > 255U) {
    Sum = (Sum >> 8) + (Sum & 0xFFU);
  }

  return (UINT8)Sum;
}

/**
  Finalize Adler-32 checksum over [20 .. Size) stored little-endian at offset 16.
**/
STATIC
VOID
AdtChrpUpdateAdler32 (IN OUT UINT8 *Buf, IN UINT32 Size)
{
  UINT32 S1;
  UINT32 S2;
  UINT32 Idx;

  S1 = 1U;
  S2 = 0U;
  for (Idx = 20U; Idx < Size; Idx++) {
    S1 = (S1 + (UINT32)Buf[Idx]) % 65521U;
    S2 = (S2 + S1) % 65521U;
  }

  AdtWriteLe32 (Buf + 16U, (S2 << 16) | S1);
}

/**
  Initialize an empty standards-compliant CHRP v1 NVRAM bank image.
**/
STATIC
VOID
AdtInitEmptyChrpNvram (OUT UINT8 *Buf, IN UINT32 Size)
{
  UINT16 CommonBlocks;

  if ((Buf == NULL) || (Size < 0x40U)) {
    return;
  }

  ZeroMem (Buf, Size);

  /* 1. Primary 32-byte "nvram" header partition (2 x 16-byte blocks). */
  Buf[0] = 0x5AU;
  Buf[2] = 0x02U;
  Buf[3] = 0x00U;
  CopyMem (Buf + 4U, "nvram", 5U);
  Buf[1] = AdtChrpHeaderChecksum (Buf);

  /* Generation = 1 at offset 20. */
  AdtWriteLe32 (Buf + 20U, 1U);

  /* 2. "common" data partition starting at offset 0x20 covering remaining bank. */
  CommonBlocks = (UINT16)((Size - 0x20U) / 16U);
  Buf[0x20U]   = 0x70U;
  Buf[0x22U]   = (UINT8)(CommonBlocks & 0xFFU);
  Buf[0x23U]   = (UINT8)((CommonBlocks >> 8) & 0xFFU);
  CopyMem (Buf + 0x24U, "common", 6U);
  Buf[0x21U] = AdtChrpHeaderChecksum (Buf + 0x20U);

  /* 3. Adler-32 over [20 .. Size) stored little-endian at offset 16. */
  AdtChrpUpdateAdler32 (Buf, Size);
}

STATIC
UINTN
AdtNvramStrLen (IN CONST CHAR8 *Str)
{
  UINTN Len;

  if (Str == NULL) {
    return 0U;
  }

  Len = 0U;
  while (Str[Len] != '\0') {
    Len++;
  }

  return Len;
}

STATIC
BOOLEAN
AdtNvramStrEq (IN CONST CHAR8 *A, IN CONST CHAR8 *B)
{
  UINTN Idx;

  if ((A == NULL) || (B == NULL)) {
    return FALSE;
  }

  Idx = 0U;
  while ((A[Idx] != '\0') && (A[Idx] == B[Idx])) {
    Idx++;
  }

  return (A[Idx] == B[Idx]);
}

STATIC
BOOLEAN
AdtChrpKeyMatchesLen (IN CONST CHAR8 *Key, IN UINTN KeyLen, IN CONST CHAR8 *Target)
{
  UINTN Idx;

  if ((Key == NULL) || (Target == NULL)) {
    return FALSE;
  }

  for (Idx = 0U; Idx < KeyLen; Idx++) {
    if ((Target[Idx] == '\0') || (Key[Idx] != Target[Idx])) {
      return FALSE;
    }
  }

  return (Target[KeyLen] == '\0');
}

/**
  Compute CHRP-escaped byte length for an NVRAM value per XNU IODTNVRAM rules.
**/
STATIC
UINTN
AdtChrpEscapedSize (IN CONST UINT8 *Data, IN UINT32 Size)
{
  UINTN  OutLen;
  UINT32 Idx;

  if ((Data == NULL) || (Size == 0U)) {
    return 0U;
  }

  OutLen = 0U;
  Idx    = 0U;
  while (Idx < Size) {
    UINT8 Byte = Data[Idx];

    if (Byte == 0x00U) {
      UINT32 Run = 1U;
      while (((Idx + Run) < Size) && (Data[Idx + Run] == 0x00U) && (Run < 0x7FU)) {
        Run++;
      }

      OutLen += 2U;
      Idx += Run;
    } else if (Byte >= 0x80U) {
      OutLen += 2U;
      Idx++;
    } else {
      OutLen += 1U;
      Idx++;
    }
  }

  return OutLen;
}

/**
  Append one NUL-terminated "name=escaped_value" record into the CHRP common partition.
**/
STATIC
BOOLEAN
AdtChrpAppendEntry (IN OUT UINT8 *Buf, IN UINT32 CommonEnd, IN OUT UINT32 *Cursor, IN CONST CHAR8 *Name,
                    IN CONST UINT8 *Data, IN UINT32 Size)
{
  UINTN  NameLen;
  UINTN  EscLen;
  UINTN  Need;
  UINT32 Pos;
  UINT32 Idx;

  if ((Buf == NULL) || (Cursor == NULL) || (Name == NULL) || (Name[0] == '\0')) {
    return FALSE;
  }

  NameLen = AdtNvramStrLen (Name);
  EscLen  = AdtChrpEscapedSize (Data, Size);
  Need    = NameLen + 1U + EscLen + 1U;
  if ((*Cursor > CommonEnd) || (Need > (UINTN)(CommonEnd - *Cursor))) {
    return FALSE;
  }

  Pos = *Cursor;
  CopyMem (Buf + Pos, Name, NameLen);
  Pos += (UINT32)NameLen;
  Buf[Pos++] = (UINT8)'=';

  Idx = 0U;
  while (Idx < Size) {
    UINT8 Byte = Data[Idx];

    if (Byte == 0x00U) {
      UINT32 Run = 1U;
      while (((Idx + Run) < Size) && (Data[Idx + Run] == 0x00U) && (Run < 0x7FU)) {
        Run++;
      }

      Buf[Pos++] = 0xFFU;
      Buf[Pos++] = (UINT8)(0x80U | Run);
      Idx += Run;
    } else if (Byte >= 0x80U) {
      Buf[Pos++] = 0xFFU;
      Buf[Pos++] = (UINT8)(Byte & 0x7FU);
      Idx++;
    } else {
      Buf[Pos++] = Byte;
      Idx++;
    }
  }

  Buf[Pos++] = 0x00U;
  *Cursor    = Pos;
  return TRUE;
}

/**
  Build or update /chosen/nvram-proxy-data and synchronize /options with BootCtx NVRAM overlays.
**/
STATIC
RETURN_STATUS
AdtApplyNvramOverlays (IN OUT AC_ADT_TREE *Tree, IN AC_ADT_NODE *ChosenNode, IN AC_ADT_NODE *OptionsNode,
                       IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  CONST VOID   *ExistingData;
  UINT32        ExistingSize;
  BOOLEAN       HasExisting;
  BOOLEAN       HasOverlay;
  UINT32        BankSize;
  UINT8        *NvramBuf;
  UINT32        CommonEnd;
  UINT32        Cursor;
  UINT32        Idx;
  RETURN_STATUS Status;

  ExistingData = NULL;
  ExistingSize = 0U;
  HasExisting  = !RETURN_ERROR (AcAdtGetProperty (ChosenNode, "nvram-proxy-data", &ExistingData, &ExistingSize)) &&
                 (ExistingData != NULL) && (ExistingSize >= 0x40U);
  HasOverlay   = (BootCtx != NULL) && (((BootCtx->NvramDeleteCount > 0U) && (BootCtx->NvramDeletes != NULL)) ||
                                       ((BootCtx->NvramAddCount > 0U) && (BootCtx->NvramAdds != NULL)));

  if (HasExisting && !HasOverlay) {
    return RETURN_SUCCESS;
  }

  BankSize =
    (HasExisting && (ExistingSize >= 0x40U) && ((ExistingSize & 0xFU) == 0U)) ? ExistingSize : ADT_NVRAM_BANK_SIZE;
  NvramBuf = (UINT8 *)AdtAllocZero (&Tree->MemOps, BankSize);
  if (NvramBuf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  AdtInitEmptyChrpNvram (NvramBuf, BankSize);
  CommonEnd = BankSize;
  Cursor    = 0x30U;

  /* Preserve non-deleted/non-overridden records from any existing CHRP v1 common partition. */
  if (HasExisting && (((CONST UINT8 *)ExistingData)[0] == 0x5AU) && (((CONST UINT8 *)ExistingData)[0x20U] == 0x70U)) {
    CONST UINT8 *OldBuf = (CONST UINT8 *)ExistingData;
    UINT32       OldCommonBlocks;
    UINT32       OldCommonEnd;
    UINT32       ScanPos;

    CopyMem (NvramBuf + 20U, OldBuf + 20U, 4U);
    OldCommonBlocks = (UINT32)OldBuf[0x22U] | ((UINT32)OldBuf[0x23U] << 8);
    OldCommonEnd    = 0x20U + (OldCommonBlocks * 16U);
    if (OldCommonEnd > ExistingSize) {
      OldCommonEnd = ExistingSize;
    }

    ScanPos = 0x30U;
    while ((ScanPos < OldCommonEnd) && (OldBuf[ScanPos] != 0x00U)) {
      UINT32  RecStart = ScanPos;
      UINT32  EqPos    = OldCommonEnd;
      UINT32  RecEnd   = ScanPos;
      BOOLEAN DropRec  = FALSE;

      while ((RecEnd < OldCommonEnd) && (OldBuf[RecEnd] != 0x00U)) {
        if ((EqPos == OldCommonEnd) && (OldBuf[RecEnd] == (UINT8)'=')) {
          EqPos = RecEnd;
        }

        RecEnd++;
      }

      if ((EqPos > RecStart) && (EqPos < RecEnd)) {
        CONST CHAR8 *KeyPtr = (CONST CHAR8 *)(OldBuf + RecStart);
        UINTN        KeyLen = (UINTN)(EqPos - RecStart);

        if ((BootCtx != NULL) && (BootCtx->NvramDeletes != NULL)) {
          for (Idx = 0U; Idx < BootCtx->NvramDeleteCount; Idx++) {
            if (AdtChrpKeyMatchesLen (KeyPtr, KeyLen, BootCtx->NvramDeletes[Idx])) {
              DropRec = TRUE;
              break;
            }
          }
        }

        if (!DropRec && (BootCtx != NULL) && (BootCtx->NvramAdds != NULL)) {
          for (Idx = 0U; Idx < BootCtx->NvramAddCount; Idx++) {
            if (AdtChrpKeyMatchesLen (KeyPtr, KeyLen, BootCtx->NvramAdds[Idx].Name)) {
              DropRec = TRUE;
              break;
            }
          }
        }

        if (!DropRec) {
          UINT32 RecLen = (RecEnd - RecStart) + 1U;
          if ((Cursor < CommonEnd) && (RecLen <= (CommonEnd - Cursor))) {
            CopyMem (NvramBuf + Cursor, OldBuf + RecStart, RecLen - 1U);
            NvramBuf[Cursor + RecLen - 1U] = 0x00U;
            Cursor += RecLen;
          }
        }
      }

      ScanPos = (RecEnd < OldCommonEnd) ? (RecEnd + 1U) : OldCommonEnd;
    }
  }

  /* Apply Delete list to /options node first (Delete-then-Add precedence). */
  if ((BootCtx != NULL) && (OptionsNode != NULL) && (BootCtx->NvramDeletes != NULL)) {
    for (Idx = 0U; Idx < BootCtx->NvramDeleteCount; Idx++) {
      if ((BootCtx->NvramDeletes[Idx] != NULL) && (BootCtx->NvramDeletes[Idx][0] != '\0')) {
        (VOID) AcAdtRemoveProperty (Tree, OptionsNode, BootCtx->NvramDeletes[Idx]);
      }
    }
  }

  /* Apply Add list to both CHRP common partition and /options node (last-write-wins on duplicate keys). */
  if ((BootCtx != NULL) && (BootCtx->NvramAdds != NULL)) {
    for (Idx = 0U; Idx < BootCtx->NvramAddCount; Idx++) {
      CONST AC_ADT_NVRAM_ENTRY *Entry = &BootCtx->NvramAdds[Idx];
      UINT32                    LaterIdx;
      BOOLEAN                   Superseded;
      UINT32                    ChrpValSize;

      if ((Entry->Name == NULL) || (Entry->Name[0] == '\0')) {
        continue;
      }

      Superseded = FALSE;
      for (LaterIdx = Idx + 1U; LaterIdx < BootCtx->NvramAddCount; LaterIdx++) {
        if ((BootCtx->NvramAdds[LaterIdx].Name != NULL) &&
            AdtNvramStrEq (BootCtx->NvramAdds[LaterIdx].Name, Entry->Name)) {
          Superseded = TRUE;
          break;
        }
      }

      if (Superseded) {
        continue;
      }

      ChrpValSize = Entry->Size;
      if (Entry->IsString && (ChrpValSize > 0U) && (Entry->Data != NULL) && (Entry->Data[ChrpValSize - 1U] == 0U)) {
        ChrpValSize--;
      }

      (VOID) AdtChrpAppendEntry (NvramBuf, CommonEnd, &Cursor, Entry->Name, Entry->Data, ChrpValSize);

      if (OptionsNode != NULL) {
        Status = AcAdtSetProperty (Tree, OptionsNode, Entry->Name, Entry->Data, Entry->Size);
        if (RETURN_ERROR (Status)) {
          Tree->MemOps.Free (Tree->MemOps.Context, NvramBuf);
          return Status;
        }
      }
    }
  }

  AdtChrpUpdateAdler32 (NvramBuf, BankSize);
  Status = AcAdtSetProperty (Tree, ChosenNode, "nvram-proxy-data", NvramBuf, BankSize);
  Tree->MemOps.Free (Tree->MemOps.Context, NvramBuf);
  return Status;
}

STATIC
RETURN_STATUS
AdtEnsureZeroAmccLockRegs (IN OUT AC_ADT_TREE *Tree)
{
  AC_ADT_NODE  *AmccNode;
  AC_ADT_NODE  *CtrrNode;
  RETURN_STATUS Status;

  if (AcAdtFindNodeByPath (Tree, "/chosen/lock-regs/amcc") != NULL) {
    return RETURN_SUCCESS;
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/lock-regs/amcc", &AmccNode);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "aperture-count", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "aperture-size", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "plane-count", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "plane-stride", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetProperty (Tree, AmccNode, "aperture-phys-addr", NULL, 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "cache-status-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "cache-status-reg-mask", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, AmccNode, "cache-status-reg-value", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/lock-regs/amcc/amcc-ctrr-a", &CtrrNode);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "page-size-shift", 14U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "lower-limit-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "lower-limit-reg-mask", 0xFFFFFFFFU);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "upper-limit-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "upper-limit-reg-mask", 0xFFFFFFFFU);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "lock-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "lock-reg-mask", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "lock-reg-value", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "enable-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "enable-reg-mask", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "enable-reg-value", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "write-disable-reg-offset", 0U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, CtrrNode, "write-disable-reg-mask", 1U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  return AcAdtSetPropertyU32 (Tree, CtrrNode, "write-disable-reg-value", 1U);
}

/**
  Encode a semicolon-separated compatible string (e.g. "BoardA;Model1,1;AppleARM")
  as a NUL-separated ADT string-list property. Semicolon is used so commas inside
  individual compatible tokens (e.g. "Model1,1") are preserved verbatim.
  Single-entry strings produce the identical single NUL-terminated string encoding.
**/
STATIC
RETURN_STATUS
AdtSetCompatibleProperty (IN OUT AC_ADT_TREE *Tree, IN OUT AC_ADT_NODE *Node, IN CONST CHAR8 *CompatStr)
{
  CHAR8        Buf[256];
  UINT32       OutPos;
  CONST CHAR8 *P;

  if ((CompatStr == NULL) || (CompatStr[0] == '\0')) {
    return RETURN_INVALID_PARAMETER;
  }

  OutPos = 0U;
  P      = CompatStr;
  while (*P != '\0') {
    CONST CHAR8 *TokStart;
    CONST CHAR8 *TokEnd;
    UINTN        TokLen;

    while ((*P == ';') || (*P == ' ') || (*P == '\t')) {
      P++;
    }
    if (*P == '\0') {
      break;
    }

    TokStart = P;
    while ((*P != '\0') && (*P != ';')) {
      P++;
    }
    TokEnd = P;
    while ((TokEnd > TokStart) && ((TokEnd[-1] == ' ') || (TokEnd[-1] == '\t'))) {
      TokEnd--;
    }

    TokLen = (UINTN)(TokEnd - TokStart);
    if (TokLen == 0U) {
      continue;
    }

    if ((OutPos + TokLen + 1U) > sizeof (Buf)) {
      return RETURN_BUFFER_TOO_SMALL;
    }

    CopyMem (Buf + OutPos, TokStart, TokLen);
    OutPos += (UINT32)TokLen;
    Buf[OutPos++] = '\0';
  }

  if (OutPos == 0U) {
    return RETURN_INVALID_PARAMETER;
  }

  return AcAdtSetProperty (Tree, Node, "compatible", Buf, OutPos);
}

RETURN_STATUS
AdtPopulatePlatform (IN OUT AC_ADT_TREE *Tree, IN CONST AC_ACPI_PLATFORM_INFO *Acpi,
                     IN CONST AC_ADT_BOOT_CONTEXT *BootCtx OPTIONAL)
{
  AC_ADT_NODE  *Root;
  AC_ADT_NODE  *Node;
  CONST VOID   *ExistingData;
  UINT32        ExistingSize;
  RETURN_STATUS Status;

  Root = AcAdtGetRoot (Tree);
  if (Root == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcAdtSetPropertyU32 (Tree, Root, "#address-cells", 2U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtSetPropertyU32 (Tree, Root, "#size-cells", 2U);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (BootCtx != NULL) {
    CONST CHAR8 *Compat = ((BootCtx->Platform.Compatible != NULL) && (BootCtx->Platform.Compatible[0] != '\0'))
                            ? BootCtx->Platform.Compatible
                            : BootCtx->Compatible;
    CONST CHAR8 *Model  = ((BootCtx->Platform.Model != NULL) && (BootCtx->Platform.Model[0] != '\0'))
                            ? BootCtx->Platform.Model
                            : BootCtx->Model;

    if (BootCtx->TimebaseFrequency != 0ULL) {
      Status = AcAdtSetPropertyU64 (Tree, Root, "timebase-frequency", BootCtx->TimebaseFrequency);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->ClockFrequency != 0ULL) {
      Status = AcAdtSetPropertyU64 (Tree, Root, "clock-frequency", BootCtx->ClockFrequency);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((Compat != NULL) && (Compat[0] != '\0')) {
      Status = AdtSetCompatibleProperty (Tree, Root, Compat);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((Model != NULL) && (Model[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Root, "model", Model);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.TargetType != NULL) && (BootCtx->Platform.TargetType[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Root, "target-type", BootCtx->Platform.TargetType);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.SerialNumber != NULL) && (BootCtx->Platform.SerialNumber[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Root, "serial-number", BootCtx->Platform.SerialNumber);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.MlbSerialNumber != NULL) && (BootCtx->Platform.MlbSerialNumber[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Root, "mlb-serial-number", BootCtx->Platform.MlbSerialNumber);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.PlatformUuid != NULL) && (BootCtx->Platform.PlatformUuid[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Root, "IOPlatformUUID", BootCtx->Platform.PlatformUuid);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  if (AcAdtGetProperty (Root, "compatible", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, Root, "compatible", "AppleARM");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (AcAdtGetProperty (Root, "model", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, Root, "model", "ARM64Generic");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  Status = AcAdtEnsurePath (Tree, "/defaults", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtEnsurePath (Tree, "/options", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtEnsurePath (Tree, "/product", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (BootCtx != NULL) {
    if ((BootCtx->Platform.ProductName != NULL) && (BootCtx->Platform.ProductName[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Node, "product-name", BootCtx->Platform.ProductName);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.ProductDescription != NULL) && (BootCtx->Platform.ProductDescription[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Node, "product-description", BootCtx->Platform.ProductDescription);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasUdidVersion) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "udid-version", BootCtx->Platform.UdidVersion);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  /* /chosen and required boot metadata subnodes. */
  Status = AcAdtEnsurePath (Tree, "/chosen", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((BootCtx != NULL) && BootCtx->Platform.HasDebugEnabled) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "debug-enabled", BootCtx->Platform.DebugEnabled ? 1U : 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (AcAdtGetProperty (Node, "debug-enabled", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "debug-enabled", 1U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (AcAdtGetProperty (Node, "nvram-bank-size", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "nvram-bank-size", ADT_NVRAM_BANK_SIZE);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (AcAdtGetProperty (Node, "nvram-bank-count", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "nvram-bank-count", 1U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (AcAdtGetProperty (Node, "nvram-current-bank", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyU32 (Tree, Node, "nvram-current-bank", 0U);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  Status = AdtApplyNvramOverlays (Tree, Node, AcAdtFindNodeByPath (Tree, "/options"), BootCtx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((BootCtx != NULL) && (BootCtx->Platform.CryptoHashMethod != NULL) &&
      (BootCtx->Platform.CryptoHashMethod[0] != '\0')) {
    Status = AcAdtSetPropertyString (Tree, Node, "crypto-hash-method", BootCtx->Platform.CryptoHashMethod);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (AcAdtGetProperty (Node, "crypto-hash-method", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, Node, "crypto-hash-method", "sha2-384");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  if (BootCtx != NULL) {
    if (BootCtx->Platform.HasChipId) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "chip-id", BootCtx->Platform.ChipId);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasUniqueChipId) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "unique-chip-id", BootCtx->Platform.UniqueChipId);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasBoardId) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "board-id", BootCtx->Platform.BoardId);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasChipRevision) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "chip-revision", BootCtx->Platform.ChipRevision);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasSecurityDomain) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "security-domain", BootCtx->Platform.SecurityDomain);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasChipEpoch) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "chip-epoch", BootCtx->Platform.ChipEpoch);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasProductionStatus) {
      UINT32 ProdVal = BootCtx->Platform.ProductionStatus ? 1U : 0U;

      Status = AcAdtSetPropertyU32 (Tree, Node, "certificate-production-status", ProdVal);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
      Status = AcAdtSetPropertyU32 (Tree, Node, "effective-production-status-ap", ProdVal);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasSecurityMode) {
      UINT32 SecVal = BootCtx->Platform.SecurityMode ? 1U : 0U;

      Status = AcAdtSetPropertyU32 (Tree, Node, "certificate-security-mode", SecVal);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
      Status = AcAdtSetPropertyU32 (Tree, Node, "effective-security-mode-ap", SecVal);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasMixNMatchPrevention) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "mix-n-match-prevention-status",
                                    BootCtx->Platform.MixNMatchPrevention ? 1U : 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasInternalUseOnly) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "internal-use-only-unit", BootCtx->Platform.InternalUseOnly ? 1U : 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasEngineeringUseOnly) {
      Status =
        AcAdtSetPropertyU32 (Tree, Node, "engineering-use-only-unit", BootCtx->Platform.EngineeringUseOnly ? 1U : 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->Platform.HasResearchEnabled) {
      Status = AcAdtSetPropertyU32 (Tree, Node, "research-enabled", BootCtx->Platform.ResearchEnabled ? 1U : 0U);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->Platform.FirmwareVersion != NULL) && (BootCtx->Platform.FirmwareVersion[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Node, "firmware-version", BootCtx->Platform.FirmwareVersion);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->HasBootTimeUtc) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "boot-time-utc", BootCtx->BootTimeUtc);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU64 (Tree, Node, "boot-time-cntvct", BootCtx->BootTimeCntvct);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU32 (Tree, Node, "boot-time-zone", (UINT32)BootCtx->BootTimeZoneMinutes);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->RandomSeed != NULL) && (BootCtx->RandomSeedSize > 0U)) {
      Status = AcAdtSetProperty (Tree, Node, "random-seed", BootCtx->RandomSeed, BootCtx->RandomSeedSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->BootUuid != NULL) {
      Status = AcAdtSetPropertyString (Tree, Node, "boot-uuid", BootCtx->BootUuid);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->RootMatching != NULL) {
      Status = AcAdtSetPropertyString (Tree, Node, "root-matching", BootCtx->RootMatching);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->BootObjectsPath != NULL) && (BootCtx->BootObjectsPath[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Node, "boot-objects-path", BootCtx->BootObjectsPath);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if ((BootCtx->OsEnvironment != NULL) && (BootCtx->OsEnvironment[0] != '\0')) {
      Status = AcAdtSetPropertyString (Tree, Node, "osenvironment", BootCtx->OsEnvironment);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }

    if (BootCtx->MemorySize != 0ULL) {
      Status = AcAdtSetPropertyU64 (Tree, Node, "memory-size", BootCtx->MemorySize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU64 (Tree, Node, "dram-base", BootCtx->DramBase);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = AcAdtSetPropertyU64 (Tree, Node, "dram-size", BootCtx->MemorySize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    }
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/iBoot", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((BootCtx != NULL) && (BootCtx->Platform.IBootBuildVariant != NULL) &&
      (BootCtx->Platform.IBootBuildVariant[0] != '\0')) {
    Status = AcAdtSetPropertyString (Tree, Node, "iboot-build-variant", BootCtx->Platform.IBootBuildVariant);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  } else if (AcAdtGetProperty (Node, "iboot-build-variant", &ExistingData, &ExistingSize) == RETURN_NOT_FOUND) {
    Status = AcAdtSetPropertyString (Tree, Node, "iboot-build-variant", "RELEASE");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/memory-map", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/manifest-properties", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/asmb", &Node);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((BootCtx != NULL) && (BootCtx->SecureBootHashName != NULL) && (BootCtx->SecureBootHashName[0] != '\0') &&
      (BootCtx->SecureBootHashBlob != NULL) && (BootCtx->SecureBootHashSize > 0U)) {
    Status = AcAdtEnsurePath (Tree, "/chosen/secure-boot-hashes", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetProperty (Tree, Node, BootCtx->SecureBootHashName, BootCtx->SecureBootHashBlob,
                               BootCtx->SecureBootHashSize);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  Status = AdtEnsureZeroAmccLockRegs (Tree);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (Acpi->HasFadt && Acpi->PsciCompliant) {
    Status = AcAdtEnsurePath (Tree, "/psci", &Node);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "compatible", "arm,psci-1.0");
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    Status = AcAdtSetPropertyString (Tree, Node, "method", Acpi->PsciUseHvc ? "hvc" : "smc");
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  return RETURN_SUCCESS;
}
