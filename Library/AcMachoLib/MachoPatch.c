/** @file
  OpenCore-compatible binary kernel and fileset patch engine for AcMachoLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "MachoFormat.h"

#define MACHO_SYMTAB_CMD_SIZE      24U
#define MACHO_NLIST_64_SIZE        16U
#define MACHO_FILETYPE_KEXT_BUNDLE 0xBU

STATIC
RETURN_STATUS
MachoValidatePatchTargetHeader (IN CONST UINT8 *Data, IN UINTN Size, OUT UINT32 *NumCmds, OUT UINT32 *SizeOfCmds)
{
  UINT32 Magic;
  UINT32 CpuType;
  UINT32 FileType;
  UINT32 CmdSizeTotal;

  if ((Data == NULL) || (Size < MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Magic    = MachoReadLe32 (Data);
  CpuType  = MachoReadLe32 (Data + 4U);
  FileType = MachoReadLe32 (Data + 12U);
  if (Magic != MACHO_MAGIC_64) {
    return RETURN_INVALID_PARAMETER;
  }

  if (CpuType != AC_MACHO_CPU_TYPE_ARM64) {
    return RETURN_UNSUPPORTED;
  }

  if ((FileType != AC_MACHO_FILETYPE_EXECUTE) && (FileType != AC_MACHO_FILETYPE_FILESET) &&
      (FileType != MACHO_FILETYPE_KEXT_BUNDLE)) {
    return RETURN_UNSUPPORTED;
  }

  CmdSizeTotal = MachoReadLe32 (Data + 20U);
  if (CmdSizeTotal > (Size - MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  *NumCmds    = MachoReadLe32 (Data + 16U);
  *SizeOfCmds = CmdSizeTotal;
  return RETURN_SUCCESS;
}

STATIC
CHAR8
MachoAsciiLower (IN CHAR8 Ch)
{
  if ((Ch >= 'A') && (Ch <= 'Z')) {
    return (CHAR8)(Ch + ('a' - 'A'));
  }

  return Ch;
}

STATIC
BOOLEAN
MachoAsciiCaseEquals (IN CONST CHAR8 *Left, IN CONST CHAR8 *Right)
{
  if ((Left == NULL) || (Right == NULL)) {
    return FALSE;
  }

  while ((*Left != '\0') && (*Right != '\0')) {
    if (MachoAsciiLower (*Left) != MachoAsciiLower (*Right)) {
      return FALSE;
    }

    Left++;
    Right++;
  }

  return (*Left == *Right);
}

STATIC
BOOLEAN
MachoAsciiEquals (IN CONST CHAR8 *Left, IN CONST CHAR8 *Right)
{
  if ((Left == NULL) || (Right == NULL)) {
    return FALSE;
  }

  while ((*Left != '\0') && (*Right != '\0')) {
    if (*Left != *Right) {
      return FALSE;
    }

    Left++;
    Right++;
  }

  return (*Left == *Right);
}

STATIC
BOOLEAN
MachoParseVersionTriple (IN CONST CHAR8 *Str, IN BOOLEAN IsUpperBound, OUT AC_MACHO_KERNEL_VERSION *VerOut)
{
  UINT32 Parts[3];
  UINT32 PartIdx;
  UINTN  Pos;

  if ((Str == NULL) || (Str[0] == '\0') || (VerOut == NULL)) {
    return FALSE;
  }

  Parts[0] = 0U;
  Parts[1] = IsUpperBound ? MAX_UINT32 : 0U;
  Parts[2] = IsUpperBound ? MAX_UINT32 : 0U;

  Pos     = 0U;
  PartIdx = 0U;
  while ((Str[Pos] != '\0') && (PartIdx < 3U)) {
    UINT32  Val;
    BOOLEAN HasDigit;

    Val      = 0U;
    HasDigit = FALSE;
    while ((Str[Pos] >= '0') && (Str[Pos] <= '9')) {
      UINT32 Digit = (UINT32)(Str[Pos] - '0');
      if (Val > ((MAX_UINT32 - Digit) / 10U)) {
        return FALSE;
      }

      Val      = (Val * 10U) + Digit;
      HasDigit = TRUE;
      Pos++;
    }

    if (!HasDigit) {
      return FALSE;
    }

    Parts[PartIdx++] = Val;
    if (Str[Pos] == '.') {
      Pos++;
      if (Str[Pos] == '\0') {
        return FALSE;
      }
    } else if (Str[Pos] != '\0') {
      return FALSE;
    }
  }

  if (PartIdx == 0U) {
    return FALSE;
  }

  VerOut->Major = Parts[0];
  VerOut->Minor = Parts[1];
  VerOut->Patch = Parts[2];
  return TRUE;
}

STATIC
INTN
MachoCompareVersions (IN CONST AC_MACHO_KERNEL_VERSION *Left, IN CONST AC_MACHO_KERNEL_VERSION *Right)
{
  if (Left->Major != Right->Major) {
    return (Left->Major < Right->Major) ? -1 : 1;
  }

  if (Left->Minor != Right->Minor) {
    return (Left->Minor < Right->Minor) ? -1 : 1;
  }

  if (Left->Patch != Right->Patch) {
    return (Left->Patch < Right->Patch) ? -1 : 1;
  }

  return 0;
}

RETURN_STATUS
EFIAPI
AcMachoParseKernelVersion (IN CONST VOID *LoadedBuffer, IN UINTN LoadedSize, OUT AC_MACHO_KERNEL_VERSION *VersionOut)
{
  STATIC CONST CHAR8 kBanner[] = "Darwin Kernel Version ";
  CONST UINTN        BannerLen = sizeof (kBanner) - 1U;
  CONST UINT8       *Bytes;
  UINTN              Pos;

  if ((LoadedBuffer == NULL) || (LoadedSize < (BannerLen + 3U)) || (VersionOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes = (CONST UINT8 *)LoadedBuffer;
  for (Pos = 0U; (Pos + BannerLen + 1U) < LoadedSize; Pos++) {
    UINTN  Idx;
    UINTN  Cur;
    UINT32 Parts[3];
    UINT32 PartIdx;

    if (Bytes[Pos] != (UINT8)'D') {
      continue;
    }

    for (Idx = 1U; Idx < BannerLen; Idx++) {
      if (Bytes[Pos + Idx] != (UINT8)kBanner[Idx]) {
        break;
      }
    }

    if (Idx != BannerLen) {
      continue;
    }

    Cur      = Pos + BannerLen;
    Parts[0] = 0U;
    Parts[1] = 0U;
    Parts[2] = 0U;
    PartIdx  = 0U;

    while ((Cur < LoadedSize) && (PartIdx < 3U)) {
      UINT32  Val      = 0U;
      BOOLEAN HasDigit = FALSE;

      while ((Cur < LoadedSize) && (Bytes[Cur] >= (UINT8)'0') && (Bytes[Cur] <= (UINT8)'9')) {
        Val      = (Val * 10U) + (UINT32)(Bytes[Cur] - (UINT8)'0');
        HasDigit = TRUE;
        Cur++;
      }

      if (!HasDigit) {
        break;
      }

      Parts[PartIdx++] = Val;
      if ((Cur < LoadedSize) && (Bytes[Cur] == (UINT8)'.')) {
        Cur++;
      } else {
        break;
      }
    }

    if ((PartIdx >= 2U) && (Cur < LoadedSize) && ((Bytes[Cur] == (UINT8)':') || (Bytes[Cur] == (UINT8)' '))) {
      VersionOut->Major = Parts[0];
      VersionOut->Minor = Parts[1];
      VersionOut->Patch = Parts[2];
      return RETURN_SUCCESS;
    }
  }

  return RETURN_NOT_FOUND;
}

BOOLEAN
EFIAPI
AcMachoKernelVersionInRange (IN CONST AC_MACHO_KERNEL_VERSION *Version, IN CONST CHAR8 *MinKernel OPTIONAL,
                             IN CONST CHAR8 *MaxKernel OPTIONAL)
{
  AC_MACHO_KERNEL_VERSION Bound;

  if (Version == NULL) {
    return TRUE;
  }

  if ((MinKernel != NULL) && (MinKernel[0] != '\0')) {
    if (!MachoParseVersionTriple (MinKernel, FALSE, &Bound)) {
      return FALSE;
    }

    if (MachoCompareVersions (Version, &Bound) < 0) {
      return FALSE;
    }
  }

  if ((MaxKernel != NULL) && (MaxKernel[0] != '\0')) {
    if (!MachoParseVersionTriple (MaxKernel, TRUE, &Bound)) {
      return FALSE;
    }

    if (MachoCompareVersions (Version, &Bound) > 0) {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC
BOOLEAN
MachoParseHexU64 (IN CONST CHAR8 *Str, OUT UINT64 *ValOut)
{
  UINT64  Val;
  UINTN   Pos;
  BOOLEAN HasDigit;

  if ((Str == NULL) || (ValOut == NULL) || (Str[0] != '0') || ((Str[1] != 'x') && (Str[1] != 'X'))) {
    return FALSE;
  }

  Val      = 0ULL;
  HasDigit = FALSE;
  for (Pos = 2U; Str[Pos] != '\0'; Pos++) {
    UINT64 Digit;
    CHAR8  Ch = Str[Pos];

    if ((Ch >= '0') && (Ch <= '9')) {
      Digit = (UINT64)(Ch - '0');
    } else if ((Ch >= 'a') && (Ch <= 'f')) {
      Digit = (UINT64)(10 + (Ch - 'a'));
    } else if ((Ch >= 'A') && (Ch <= 'F')) {
      Digit = (UINT64)(10 + (Ch - 'A'));
    } else {
      return FALSE;
    }

    if (Val > ((MAX_UINT64 - Digit) >> 4)) {
      return FALSE;
    }

    Val      = (Val << 4) | Digit;
    HasDigit = TRUE;
  }

  if (!HasDigit) {
    return FALSE;
  }

  *ValOut = Val;
  return TRUE;
}

STATIC
BOOLEAN
MachoFindTargetLowestVm (IN CONST UINT8 *TargetData, IN UINTN TargetSize, OUT UINT64 *LowestVmOut)
{
  UINT32  NumCmds;
  UINT32  SizeOfCmds;
  UINT32  Idx;
  UINT32  Offset;
  BOOLEAN Found;
  UINT64  LowestVm;

  if (RETURN_ERROR (MachoValidatePatchTargetHeader (TargetData, TargetSize, &NumCmds, &SizeOfCmds))) {
    return FALSE;
  }

  Found    = FALSE;
  LowestVm = MAX_UINT64;
  Offset   = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr;
    UINT32       Cmd;
    UINT32       CmdSize;

    if ((Offset > SizeOfCmds) || ((SizeOfCmds - Offset) < MACHO_LOAD_COMMAND_SIZE)) {
      return FALSE;
    }

    CmdPtr  = TargetData + MACHO_HEADER_64_SIZE + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return FALSE;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) && !MachoIsSkippedSegment (CmdPtr)) {
      UINT64 VmAddr = MachoReadLe64 (CmdPtr + 24U);
      if (!Found || (VmAddr < LowestVm)) {
        LowestVm = VmAddr;
        Found    = TRUE;
      }
    }

    Offset += CmdSize;
  }

  if (Found) {
    *LowestVmOut = LowestVm;
  }

  return Found;
}

STATIC
BOOLEAN
MachoResolveSymbolVm (IN CONST UINT8 *SliceBytes, IN UINTN SliceSize, IN CONST UINT8 *TargetData, IN UINTN TargetSize,
                      IN CONST CHAR8 *SymbolName, OUT UINT64 *VmAddrOut)
{
  UINT32 NumCmds;
  UINT32 SizeOfCmds;
  UINT32 Idx;
  UINT32 Offset;

  if (RETURN_ERROR (MachoValidatePatchTargetHeader (TargetData, TargetSize, &NumCmds, &SizeOfCmds))) {
    return FALSE;
  }

  Offset = 0U;
  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = TargetData + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return FALSE;
    }

    if ((Cmd == MACHO_LC_SYMTAB) && (CmdSize >= MACHO_SYMTAB_CMD_SIZE)) {
      UINT32 SymOff  = MachoReadLe32 (CmdPtr + 8U);
      UINT32 NumSyms = MachoReadLe32 (CmdPtr + 12U);
      UINT32 StrOff  = MachoReadLe32 (CmdPtr + 16U);
      UINT32 StrSize = MachoReadLe32 (CmdPtr + 20U);
      UINT64 SymBytes;
      UINT32 SymIdx;

      SymBytes = (UINT64)NumSyms * (UINT64)MACHO_NLIST_64_SIZE;
      if (((UINT64)SymOff > (UINT64)SliceSize) || (SymBytes > ((UINT64)SliceSize - (UINT64)SymOff)) ||
          ((UINT64)StrOff > (UINT64)SliceSize) || ((UINT64)StrSize > ((UINT64)SliceSize - (UINT64)StrOff))) {
        return FALSE;
      }

      for (SymIdx = 0U; SymIdx < NumSyms; SymIdx++) {
        CONST UINT8 *Ent  = SliceBytes + SymOff + ((UINTN)SymIdx * MACHO_NLIST_64_SIZE);
        UINT32       StrX = MachoReadLe32 (Ent + 0U);
        UINT8        Sect = Ent[5];
        CONST CHAR8 *Name;

        if ((Sect == 0U) || (StrX >= StrSize)) {
          continue;
        }

        Name = (CONST CHAR8 *)(SliceBytes + StrOff + StrX);
        if (MachoAsciiEquals (Name, SymbolName) || ((Name[0] == '_') && MachoAsciiEquals (Name + 1U, SymbolName))) {
          *VmAddrOut = MachoReadLe64 (Ent + 8U);
          return TRUE;
        }
      }
    }

    Offset += CmdSize;
  }

  return FALSE;
}

STATIC
VOID
MachoPatchWindow (IN OUT UINT8 *Buf, IN UINTN WindowStart, IN UINTN WindowEnd, IN CONST AC_MACHO_PATCH_SPEC *Spec,
                  IN OUT UINT32 *MatchesSeen, IN OUT UINT32 *ReplacedCount)
{
  UINTN   Pos;
  UINT32  FindSize;
  BOOLEAN HasMask;
  BOOLEAN HasReplaceMask;
  UINT8   FirstMask;
  UINT8   FirstExpect;

  FindSize = Spec->FindSize;
  if ((WindowEnd <= WindowStart) || ((WindowEnd - WindowStart) < (UINTN)FindSize)) {
    return;
  }

  HasMask        = ((Spec->Mask != NULL) && (Spec->MaskSize == FindSize));
  HasReplaceMask = ((Spec->ReplaceMask != NULL) && (Spec->ReplaceMaskSize == FindSize));
  FirstMask      = HasMask ? Spec->Mask[0] : 0xFFU;
  FirstExpect    = (UINT8)(Spec->Find[0] & FirstMask);

  Pos = WindowStart;
  while ((Pos + (UINTN)FindSize) <= WindowEnd) {
    UINT32  Idx;
    BOOLEAN Matched;

    if ((Spec->Count > 0U) && (*ReplacedCount >= Spec->Count)) {
      return;
    }

    if ((Buf[Pos] & FirstMask) != FirstExpect) {
      Pos++;
      continue;
    }

    Matched = TRUE;
    for (Idx = 1U; Idx < FindSize; Idx++) {
      UINT8 M = HasMask ? Spec->Mask[Idx] : 0xFFU;
      if ((Buf[Pos + Idx] & M) != (Spec->Find[Idx] & M)) {
        Matched = FALSE;
        break;
      }
    }

    if (!Matched) {
      Pos++;
      continue;
    }

    (*MatchesSeen)++;
    if (*MatchesSeen <= Spec->Skip) {
      Pos += (UINTN)FindSize;
      continue;
    }

    for (Idx = 0U; Idx < FindSize; Idx++) {
      UINT8 Rm       = HasReplaceMask ? Spec->ReplaceMask[Idx] : 0xFFU;
      Buf[Pos + Idx] = (UINT8)((Buf[Pos + Idx] & (UINT8)(~Rm)) | (Spec->Replace[Idx] & Rm));
    }

    (*ReplacedCount)++;
    Pos += (UINTN)FindSize;
  }
}

RETURN_STATUS
EFIAPI
AcMachoApplyPatch (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                   IN CONST AC_MACHO_PATCH_SPEC *Spec, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                   OUT UINT32 *PatchedCountOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  CONST UINT8        *TargetData;
  UINTN               TargetSize;
  UINT8              *DstBytes;
  UINT32              NumCmds;
  UINT32              SizeOfCmds;
  UINT32              Idx;
  UINT32              Offset;
  BOOLEAN             HasBase;
  UINT64              BaseVm;
  UINT64              BaseOff;
  UINT64              BaseEnd;
  UINT64              ScannedBudget;
  UINT32              MatchesSeen;
  UINT32              ReplacedCount;

  if (PatchedCountOut != NULL) {
    *PatchedCountOut = 0U;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL) || (Spec == NULL) || (Spec->Find == NULL) ||
      (Spec->Replace == NULL) || (Spec->FindSize == 0U) || (Spec->FindSize != Spec->ReplaceSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Spec->MaskSize != 0U) && ((Spec->Mask == NULL) || (Spec->MaskSize != Spec->FindSize))) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Spec->ReplaceMaskSize != 0U) && ((Spec->ReplaceMask == NULL) || (Spec->ReplaceMaskSize != Spec->ReplaceSize))) {
    return RETURN_INVALID_PARAMETER;
  }

  /* Filter by Arch (accept empty, Any, arm64, arm64e). */
  if ((Spec->Arch != NULL) && (Spec->Arch[0] != '\0') && !MachoAsciiCaseEquals (Spec->Arch, "Any") &&
      !MachoAsciiCaseEquals (Spec->Arch, "arm64") && !MachoAsciiCaseEquals (Spec->Arch, "arm64e")) {
    return RETURN_SUCCESS;
  }

  /* Filter by MinKernel / MaxKernel when kernel version is known. */
  if (!AcMachoKernelVersionInRange (KernelVersion, Spec->MinKernel, Spec->MaxKernel)) {
    return RETURN_SUCCESS;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;
  TargetData = SliceBytes;
  TargetSize = SliceSize;

  /* Resolve target Mach-O header by Identifier ("*", "Any", "kernel", or fileset bundle ID). */
  if ((Spec->Identifier != NULL) && (Spec->Identifier[0] != '\0') && !MachoAsciiCaseEquals (Spec->Identifier, "*") &&
      !MachoAsciiCaseEquals (Spec->Identifier, "Any")) {
    CONST CHAR8 *LookupId = MachoAsciiCaseEquals (Spec->Identifier, "kernel") ? "com.apple.kernel" : Spec->Identifier;

    if (Info.FileType == AC_MACHO_FILETYPE_FILESET) {
      AC_MACHO_FILESET_ENTRY_INFO FsEntry;

      Status = AcMachoFindFilesetEntry (SliceData, SliceSize, LookupId, &FsEntry);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      if (FsEntry.FileOff >= (UINT64)SliceSize) {
        return RETURN_INVALID_PARAMETER;
      }

      TargetData = SliceBytes + (UINTN)FsEntry.FileOff;
      TargetSize = SliceSize - (UINTN)FsEntry.FileOff;
    } else if (!MachoAsciiCaseEquals (Spec->Identifier, "kernel") &&
               !MachoAsciiCaseEquals (Spec->Identifier, "com.apple.kernel")) {
      return RETURN_NOT_FOUND;
    }
  }

  Status = MachoValidatePatchTargetHeader (TargetData, TargetSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  /* Resolve optional Base (hex offset relative to target lowest VM, or LC_SYMTAB symbol). */
  HasBase = FALSE;
  BaseVm  = 0ULL;
  BaseOff = 0ULL;
  BaseEnd = (UINT64)LoadedSize;

  if ((Spec->Base != NULL) && (Spec->Base[0] != '\0')) {
    UINT64 TargetLowestVm = Info.LowestVmAddr;
    UINT64 RelOff         = 0ULL;

    (VOID) MachoFindTargetLowestVm (TargetData, TargetSize, &TargetLowestVm);

    if (MachoParseHexU64 (Spec->Base, &RelOff)) {
      if (TargetLowestVm > (MAX_UINT64 - RelOff)) {
        return RETURN_INVALID_PARAMETER;
      }

      BaseVm  = TargetLowestVm + RelOff;
      HasBase = TRUE;
    } else if (MachoResolveSymbolVm (SliceBytes, SliceSize, TargetData, TargetSize, Spec->Base, &BaseVm)) {
      HasBase = TRUE;
    } else {
      return RETURN_NOT_FOUND;
    }

    if ((BaseVm < Info.LowestVmAddr) || ((BaseVm - Info.LowestVmAddr) >= (UINT64)LoadedSize)) {
      return RETURN_NOT_FOUND;
    }

    BaseOff = BaseVm - Info.LowestVmAddr;
    if ((Spec->Limit > 0U) && ((UINT64)Spec->Limit < ((UINT64)LoadedSize - BaseOff))) {
      BaseEnd = BaseOff + (UINT64)Spec->Limit;
    }
  }

  ScannedBudget = (Spec->Limit > 0U) ? (UINT64)Spec->Limit : MAX_UINT64;
  MatchesSeen   = 0U;
  ReplacedCount = 0U;
  Offset        = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = TargetData + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) && !MachoIsSkippedSegment (CmdPtr)) {
      UINT64 SegVmAddr   = MachoReadLe64 (CmdPtr + 24U);
      UINT64 SegFileSize = MachoReadLe64 (CmdPtr + 48U);

      if ((SegFileSize > 0ULL) && (SegVmAddr >= Info.LowestVmAddr)) {
        UINT64 SegStart = SegVmAddr - Info.LowestVmAddr;
        UINT64 SegEnd;
        UINT64 WinStart;
        UINT64 WinEnd;

        if (SegStart >= (UINT64)LoadedSize) {
          Offset += CmdSize;
          continue;
        }

        SegEnd = (SegFileSize <= ((UINT64)LoadedSize - SegStart)) ? (SegStart + SegFileSize) : (UINT64)LoadedSize;

        if (HasBase) {
          WinStart = (SegStart > BaseOff) ? SegStart : BaseOff;
          WinEnd   = (SegEnd < BaseEnd) ? SegEnd : BaseEnd;
        } else {
          WinStart = SegStart;
          WinEnd   = SegEnd;
          if ((Spec->Limit > 0U) && ((WinEnd - WinStart) > ScannedBudget)) {
            WinEnd = WinStart + ScannedBudget;
          }
        }

        if (WinEnd > WinStart) {
          MachoPatchWindow (DstBytes, (UINTN)WinStart, (UINTN)WinEnd, Spec, &MatchesSeen, &ReplacedCount);
          if (!HasBase && (Spec->Limit > 0U)) {
            UINT64 Consumed = WinEnd - WinStart;
            ScannedBudget   = (Consumed >= ScannedBudget) ? 0ULL : (ScannedBudget - Consumed);
          }
        }

        if (((Spec->Count > 0U) && (ReplacedCount >= Spec->Count)) || (!HasBase && (ScannedBudget == 0ULL))) {
          break;
        }
      }
    }

    Offset += CmdSize;
  }

  if (PatchedCountOut != NULL) {
    *PatchedCountOut = ReplacedCount;
  }

  return RETURN_SUCCESS;
}

#define MACHO_VM_PROT_EXECUTE   0x4U
#define MACHO_INSN_GEXIT        0x00201400U
#define MACHO_INSN_GENTER_BASE  0x00201420U
#define MACHO_INSN_GENTER_MASK  0xFFFFFFE0U
#define MACHO_INSN_HVC_GXF_BASE 0xD408E002U /* HVC #0x4700 */
#define MACHO_INSN_HVC_GXF_EXIT 0xD408FFE2U /* HVC #0x47FF */

RETURN_STATUS
EFIAPI
AcMachoTranslateGxfToHvc (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT UINT32 *TranslatedCountOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  UINT8              *DstBytes;
  UINT32              NumCmds;
  UINT32              SizeOfCmds;
  UINT32              Idx;
  UINT32              Offset;
  UINT32              Translated;

  if (TranslatedCountOut != NULL) {
    *TranslatedCountOut = 0U;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;

  Status = MachoValidatePatchTargetHeader (SliceBytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Translated = 0U;
  Offset     = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = SliceBytes + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) && !MachoIsSkippedSegment (CmdPtr)) {
      UINT64 SegVmAddr   = MachoReadLe64 (CmdPtr + 24U);
      UINT64 SegFileSize = MachoReadLe64 (CmdPtr + 48U);
      UINT32 InitProt    = MachoReadLe32 (CmdPtr + 60U);

      if (((InitProt & MACHO_VM_PROT_EXECUTE) != 0U) && (SegFileSize >= 4ULL) && (SegVmAddr >= Info.LowestVmAddr)) {
        UINT64 SegStart = SegVmAddr - Info.LowestVmAddr;
        UINT64 SegEnd;
        UINT64 Pos;

        if (SegStart < (UINT64)LoadedSize) {
          SegEnd = (SegFileSize <= ((UINT64)LoadedSize - SegStart)) ? (SegStart + SegFileSize) : (UINT64)LoadedSize;
          Pos    = (SegStart + 3ULL) & ~3ULL;

          while ((Pos + 4ULL) <= SegEnd) {
            UINT32 Insn = MachoReadLe32 (DstBytes + (UINTN)Pos);
            UINT32 Repl = 0U;

            if ((Insn & MACHO_INSN_GENTER_MASK) == MACHO_INSN_GENTER_BASE) {
              UINT32 Imm5 = Insn & 0x1FU;
              Repl        = MACHO_INSN_HVC_GXF_BASE | (Imm5 << 5);
            } else if (Insn == MACHO_INSN_GEXIT) {
              Repl = MACHO_INSN_HVC_GXF_EXIT;
            }

            if (Repl != 0U) {
              DstBytes[(UINTN)Pos + 0U] = (UINT8)(Repl & 0xFFU);
              DstBytes[(UINTN)Pos + 1U] = (UINT8)((Repl >> 8) & 0xFFU);
              DstBytes[(UINTN)Pos + 2U] = (UINT8)((Repl >> 16) & 0xFFU);
              DstBytes[(UINTN)Pos + 3U] = (UINT8)((Repl >> 24) & 0xFFU);
              Translated++;
            }

            Pos += 4ULL;
          }
        }
      }
    }

    Offset += CmdSize;
  }

  if (TranslatedCountOut != NULL) {
    *TranslatedCountOut = Translated;
  }

  return RETURN_SUCCESS;
}

STATIC
VOID
MachoWriteLe32 (OUT UINT8 *Dst, IN UINT32 Value)
{
  Dst[0] = (UINT8)(Value & 0xFFU);
  Dst[1] = (UINT8)((Value >> 8) & 0xFFU);
  Dst[2] = (UINT8)((Value >> 16) & 0xFFU);
  Dst[3] = (UINT8)((Value >> 24) & 0xFFU);
}

#define MACHO_INSN_NOP           0xD503201FU
#define MACHO_INSN_MOVZ_W_45     0x528005A0U /* mov w<d>, #45 (ENOTSUP) */
#define MACHO_INSN_MOVZ_W_MASK   0xFFE0FFE0U
#define MACHO_INSN_B_FWD_OP      0x14000000U
#define MACHO_INSN_B_FWD_MASK    0xFC000000U
#define MACHO_INSN_CBZ_W0_OP     0x34000000U
#define MACHO_INSN_CBZ_W0_MASK   0xFF00001FU
#define MACHO_VFS_MOUNT_SCAN_MAX 256ULL

RETURN_STATUS
EFIAPI
AcMachoAllowKernelVfsMount (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                            IN UINTN LoadedSize, OUT BOOLEAN *PatchedOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  CONST UINT8        *TargetData;
  UINTN               TargetSize;
  UINT8              *DstBytes;
  UINT64              FuncVm;
  UINT64              FuncOff;
  UINT64              ScanEnd;
  UINT64              Pos;

  if (PatchedOut != NULL) {
    *PatchedOut = FALSE;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;
  TargetData = SliceBytes;
  TargetSize = SliceSize;

  if (Info.FileType == AC_MACHO_FILETYPE_FILESET) {
    AC_MACHO_FILESET_ENTRY_INFO FsEntry;

    Status = AcMachoFindFilesetEntry (SliceData, SliceSize, "com.apple.kernel", &FsEntry);
    if (RETURN_ERROR (Status)) {
      return RETURN_SUCCESS;
    }

    if (FsEntry.FileOff >= (UINT64)SliceSize) {
      return RETURN_INVALID_PARAMETER;
    }

    TargetData = SliceBytes + (UINTN)FsEntry.FileOff;
    TargetSize = SliceSize - (UINTN)FsEntry.FileOff;
  }

  FuncVm = 0ULL;
  if (!MachoResolveSymbolVm (SliceBytes, SliceSize, TargetData, TargetSize, "_vfs_mount_at_path", &FuncVm)) {
    return RETURN_SUCCESS;
  }

  if ((FuncVm < Info.LowestVmAddr) || ((FuncVm - Info.LowestVmAddr) >= (UINT64)LoadedSize)) {
    return RETURN_SUCCESS;
  }

  FuncOff = FuncVm - Info.LowestVmAddr;
  ScanEnd = FuncOff + MACHO_VFS_MOUNT_SCAN_MAX;
  if (ScanEnd > (UINT64)LoadedSize) {
    ScanEnd = (UINT64)LoadedSize;
  }

  /*
    Locate the ENOTSUP (45) rejection pair inside _vfs_mount_at_path:
      cbz  w0, <mount_call>      (earlier strcmp match jumps to Pos + 8)
      mov  w<d>, #45             (Pos)
      b    <epilogue>            (Pos + 4)
    <mount_call>:                (Pos + 8)
    NOPing the mov + b falls straight through into the kernel_mount call.
  */
  for (Pos = FuncOff + 4ULL; (Pos + 8ULL) <= ScanEnd; Pos += 4ULL) {
    UINT32 Insn0 = MachoReadLe32 (DstBytes + (UINTN)Pos);
    UINT32 Insn1 = MachoReadLe32 (DstBytes + (UINTN)Pos + 4U);

    if (((Insn0 & MACHO_INSN_MOVZ_W_MASK) == MACHO_INSN_MOVZ_W_45) &&
        ((Insn1 & MACHO_INSN_B_FWD_MASK) == MACHO_INSN_B_FWD_OP)) {
      UINT32  Imm26       = Insn1 & 0x03FFFFFFU;
      BOOLEAN HasMatchCbz = FALSE;
      UINT64  CheckPos;

      if ((Imm26 == 0U) || (Imm26 >= 0x100U)) {
        continue;
      }

      for (CheckPos = FuncOff; CheckPos < Pos; CheckPos += 4ULL) {
        UINT32 Prev = MachoReadLe32 (DstBytes + (UINTN)CheckPos);

        if ((Prev & MACHO_INSN_CBZ_W0_MASK) == MACHO_INSN_CBZ_W0_OP) {
          UINT32 CbzImm19 = (Prev >> 5) & 0x7FFFFU;

          if ((CheckPos + ((UINT64)CbzImm19 * 4ULL)) == (Pos + 8ULL)) {
            HasMatchCbz = TRUE;
            break;
          }
        }
      }

      if (HasMatchCbz) {
        MachoWriteLe32 (DstBytes + (UINTN)Pos, MACHO_INSN_NOP);
        MachoWriteLe32 (DstBytes + (UINTN)Pos + 4U, MACHO_INSN_NOP);
        if (PatchedOut != NULL) {
          *PatchedOut = TRUE;
        }
        break;
      }
    }
  }

  return RETURN_SUCCESS;
}

#define MACHO_INSN_MOVN_X1_0   0x92800001U /* mov x1, #-1 (UINT64_MAX) */
#define MACHO_INSN_ORN_X1_XZR  0xAA3F03E1U /* orn x1, xzr, xzr (-1) */
#define MACHO_INSN_MOVZ_X1_0   0xD2800001U /* mov x1, #0 */
#define MACHO_INSN_BL_OP       0x94000000U
#define MACHO_INSN_BL_MASK     0xFC000000U
#define MACHO_AKS_SEP_SCAN_MAX 256ULL

RETURN_STATUS
EFIAPI
AcMachoDisableAksSepWait (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT BOOLEAN *PatchedOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  CONST UINT8        *AksData;
  UINTN               AksSize;
  CONST UINT8        *KernelData;
  UINTN               KernelSize;
  UINT8              *DstBytes;
  UINT64              FuncVm;
  UINT64              WaitVm;
  UINT64              FuncOff;
  UINT64              ScanEnd;
  UINT64              Pos;

  if (PatchedOut != NULL) {
    *PatchedOut = FALSE;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;
  AksData    = SliceBytes;
  AksSize    = SliceSize;
  KernelData = SliceBytes;
  KernelSize = SliceSize;

  if (Info.FileType == AC_MACHO_FILETYPE_FILESET) {
    AC_MACHO_FILESET_ENTRY_INFO AksEntry;
    AC_MACHO_FILESET_ENTRY_INFO KernEntry;

    Status = AcMachoFindFilesetEntry (SliceData, SliceSize, "com.apple.driver.AppleSEPKeyStore", &AksEntry);
    if (RETURN_ERROR (Status)) {
      return RETURN_SUCCESS;
    }

    if (AksEntry.FileOff >= (UINT64)SliceSize) {
      return RETURN_INVALID_PARAMETER;
    }

    AksData = SliceBytes + (UINTN)AksEntry.FileOff;
    AksSize = SliceSize - (UINTN)AksEntry.FileOff;

    if (!RETURN_ERROR (AcMachoFindFilesetEntry (SliceData, SliceSize, "com.apple.kernel", &KernEntry)) &&
        (KernEntry.FileOff < (UINT64)SliceSize)) {
      KernelData = SliceBytes + (UINTN)KernEntry.FileOff;
      KernelSize = SliceSize - (UINTN)KernEntry.FileOff;
    }
  }

  FuncVm = 0ULL;
  if (!MachoResolveSymbolVm (SliceBytes, SliceSize, AksData, AksSize, "__ZN13AppleKeyStore3sepEv", &FuncVm)) {
    return RETURN_SUCCESS;
  }

  if ((FuncVm < Info.LowestVmAddr) || ((FuncVm - Info.LowestVmAddr) >= (UINT64)LoadedSize)) {
    return RETURN_SUCCESS;
  }

  WaitVm = 0ULL;
  (VOID) MachoResolveSymbolVm (SliceBytes, SliceSize, KernelData, KernelSize,
                               "__ZN9IOService22waitForMatchingServiceEP12OSDictionaryy", &WaitVm);

  FuncOff = FuncVm - Info.LowestVmAddr;
  ScanEnd = FuncOff + MACHO_AKS_SEP_SCAN_MAX;
  if (ScanEnd > (UINT64)LoadedSize) {
    ScanEnd = (UINT64)LoadedSize;
  }

  /*
    Locate the infinite timeout passed to IOService::waitForMatchingService in
    AppleKeyStore::sep():
      mov  x1, #-1                                     (0x92800001)
      bl   IOService::waitForMatchingService(...)      (0x94xxxxxx)
    Replacing mov x1, #-1 with mov x1, #0 (0xD2800001) makes the call return
    NULL immediately when no AppleSEPManager exists, avoiding holding the
    AppleKeyStore IOWorkLoop gate lock forever.
  */
  for (Pos = FuncOff + 4ULL; (Pos + 4ULL) <= ScanEnd; Pos += 4ULL) {
    UINT32 BlInsn = MachoReadLe32 (DstBytes + (UINTN)Pos);
    UINT32 Back;

    if ((BlInsn & MACHO_INSN_BL_MASK) != MACHO_INSN_BL_OP) {
      continue;
    }

    if (WaitVm != 0ULL) {
      INT64  Imm26 = (INT64)(BlInsn & 0x03FFFFFFU);
      UINT64 TargetVm;

      if ((Imm26 & 0x02000000LL) != 0LL) {
        Imm26 -= 0x04000000LL;
      }

      TargetVm = (UINT64)((INT64)(Info.LowestVmAddr + Pos) + (Imm26 * 4LL));
      if (TargetVm != WaitVm) {
        continue;
      }
    }

    for (Back = 1U; Back <= 3U; Back++) {
      UINT64 PrevOff;
      UINT32 PrevInsn;

      if (Pos < (FuncOff + ((UINT64)Back * 4ULL))) {
        break;
      }

      PrevOff  = Pos - ((UINT64)Back * 4ULL);
      PrevInsn = MachoReadLe32 (DstBytes + (UINTN)PrevOff);

      if ((PrevInsn == MACHO_INSN_MOVN_X1_0) || (PrevInsn == MACHO_INSN_ORN_X1_XZR)) {
        MachoWriteLe32 (DstBytes + (UINTN)PrevOff, MACHO_INSN_MOVZ_X1_0);
        if (PatchedOut != NULL) {
          *PatchedOut = TRUE;
        }
        return RETURN_SUCCESS;
      }

      if ((PrevInsn & MACHO_INSN_BL_MASK) == MACHO_INSN_BL_OP) {
        break;
      }
    }
  }

  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
AcMachoInstallUndefHvcHook (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                            IN UINTN LoadedSize, OUT BOOLEAN *InstalledOut OPTIONAL)
{
  STATIC CONST UINT32 kUndefSig[10] = {
    0xB9400268U, /* ldr  w8, [x19] */
    0x7100511FU, /* cmp  w8, #20 */
    0x52802208U, /* mov  w8, #272 */
    0x52800909U, /* mov  w9, #72 */
    0x9A880128U, /* csel x8, x9, x8, eq */
    0x8B08026AU, /* add  x10, x19, x8 */
    0xB94027E8U, /* ldr  w8, [sp, #36] */
    0x121F7909U, /* and  w9, w8, #0xfffffffe */
    0x3940014AU, /* ldrb w10, [x10] */
    0x721E055FU, /* tst  w10, #0xc */
  };
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  UINT8              *DstBytes;
  UINT32              NumCmds;
  UINT32              SizeOfCmds;
  UINT32              Idx;
  UINT32              Offset;
  BOOLEAN             Installed;

  if (InstalledOut != NULL) {
    *InstalledOut = FALSE;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;

  Status = MachoValidatePatchTargetHeader (SliceBytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Installed = FALSE;
  Offset    = 0U;

  for (Idx = 0U; (Idx < NumCmds) && !Installed; Idx++) {
    CONST UINT8 *CmdPtr  = SliceBytes + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) && !MachoIsSkippedSegment (CmdPtr)) {
      UINT64 SegVmAddr   = MachoReadLe64 (CmdPtr + 24U);
      UINT64 SegFileSize = MachoReadLe64 (CmdPtr + 48U);
      UINT32 InitProt    = MachoReadLe32 (CmdPtr + 60U);

      if (((InitProt & MACHO_VM_PROT_EXECUTE) != 0U) && (SegFileSize >= 48ULL) && (SegVmAddr >= Info.LowestVmAddr)) {
        UINT64 SegStart = SegVmAddr - Info.LowestVmAddr;
        UINT64 SegEnd;
        UINT64 Pos;

        if (SegStart < (UINT64)LoadedSize) {
          SegEnd = (SegFileSize <= ((UINT64)LoadedSize - SegStart)) ? (SegStart + SegFileSize) : (UINT64)LoadedSize;
          Pos    = ((SegStart + 4ULL) + 3ULL) & ~3ULL;

          while ((Pos + 44ULL) <= SegEnd) {
            if (MachoReadLe32 (DstBytes + (UINTN)Pos) == kUndefSig[0]) {
              UINT32  W;
              BOOLEAN Matched = TRUE;

              for (W = 1U; W < 10U; W++) {
                if (MachoReadLe32 (DstBytes + (UINTN)Pos + ((UINTN)W * 4U)) != kUndefSig[W]) {
                  Matched = FALSE;
                  break;
                }
              }

              if (Matched) {
                UINT32 PrevInsn = MachoReadLe32 (DstBytes + (UINTN)Pos - 4U);
                UINT32 NextInsn = MachoReadLe32 (DstBytes + (UINTN)Pos + 40U);

                /* Verify preceding `cbz w0, <epilogue>` and trailing `b.eq <el0_path>`. */
                if (((PrevInsn & 0xFF00001FU) == 0x34000000U) && ((NextInsn & 0xFF00001FU) == 0x54000000U)) {
                  INT32   Imm19       = (INT32)((PrevInsn >> 5) & 0x7FFFFU);
                  INT64   EpiloguePos = 0;
                  BOOLEAN HasSignFunc = FALSE;
                  INT64   SignFuncPos = 0;
                  UINT64  ScanPos;

                  if ((Imm19 & 0x40000) != 0) {
                    Imm19 |= (INT32)0xFFF80000U;
                  }

                  EpiloguePos = (INT64)(Pos - 4ULL) + ((INT64)Imm19 * 4LL);

                  /*
                   * On arm64e kernels, modifying state->pc requires re-signing state->jophash
                   * via ml_sign_thread_state(state, pc, cpsr, lr, x16, x17). Locate its BL
                   * dynamically from the `add x1, x1, #4; str x1, [x0, #264]; bl <sign>` sequence
                   * later inside the same function.
                   */
                  for (ScanPos = Pos + 44ULL; (ScanPos + 12ULL) <= SegEnd && ScanPos < (Pos + 320ULL);
                       ScanPos += 4ULL) {
                    if ((MachoReadLe32 (DstBytes + (UINTN)ScanPos + 0U) == 0x91001021U) &&
                        (MachoReadLe32 (DstBytes + (UINTN)ScanPos + 4U) == 0xF9008401U)) {
                      UINT32 BlInsn = MachoReadLe32 (DstBytes + (UINTN)ScanPos + 8U);
                      if ((BlInsn & 0xFC000000U) == 0x94000000U) {
                        INT32 BlImm26 = (INT32)(BlInsn & 0x03FFFFFFU);
                        if ((BlImm26 & 0x02000000) != 0) {
                          BlImm26 |= (INT32)0xFC000000U;
                        }

                        SignFuncPos = (INT64)(ScanPos + 8ULL) + ((INT64)BlImm26 * 4LL);
                        HasSignFunc = TRUE;
                        break;
                      }
                    }
                  }

                  if (HasSignFunc && (Pos >= (SegStart + 92ULL)) &&
                      (MachoReadLe32 (DstBytes + (UINTN)Pos - 92U) == 0x37200108U)) {
                    UINT64 HelperPos   = Pos - 60ULL;
                    INT64  BlDelta     = (SignFuncPos - (INT64)(HelperPos + 28ULL)) >> 2;
                    INT64  BranchDelta = (EpiloguePos - (INT64)(HelperPos + 32ULL)) >> 2;

                    if ((BlDelta >= -0x02000000LL) && (BlDelta <= 0x01FFFFFFLL) && (BranchDelta >= -0x02000000LL) &&
                        (BranchDelta <= 0x01FFFFFFLL)) {
                      UINT32 SignBlInsn = 0x94000000U | ((UINT32)BlDelta & 0x03FFFFFFU);
                      UINT32 EpiBInsn   = 0x14000000U | ((UINT32)BranchDelta & 0x03FFFFFFU);

                      /* Neutralize unreachable AArch32-only branch (`tbnz w8, #4, #32`) -> nop. */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos - 92U, 0xD503201FU);

                      /* Write 9-instruction PAC-safe PC-advance helper into the reclaimed AArch32 slot. */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 0U, 0xAA1303E0U);  /* mov  x0, x19 */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 4U, 0xF9408661U);  /* ldr  x1, [x19, #264] */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 8U, 0x91001021U);  /* add  x1, x1, #4 */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 12U, 0xF9008661U); /* str  x1, [x19, #264] */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 16U, 0xB9411262U); /* ldr  w2, [x19, #272] */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 20U, 0xF9407E63U); /* ldr  x3, [x19, #248] */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 24U, 0xA9489664U); /* ldp  x4, x5, [x19, #136] */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 28U, SignBlInsn);  /* bl   ml_sign_thread_state */
                      MachoWriteLe32 (DstBytes + (UINTN)HelperPos + 32U, EpiBInsn);    /* b    <epilogue> */

                      /* Write EL0/EL1 HVC #0x5FFF forwarding dispatch at Pos. */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 0U, 0xAA1303E0U);  /* mov  x0, x19 */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 4U, 0xB94027E1U);  /* ldr  w1, [sp, #36] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 8U, 0xD40BFFE2U);  /* hvc  #0x5FFF */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 12U, 0x35FFFDC0U); /* cbnz w0, #-72 (-> HelperPos) */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 16U, 0xD503201FU); /* nop */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 20U, 0xD503201FU); /* nop */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 24U, 0xD503201FU); /* nop */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 28U, 0xD503201FU); /* nop */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 32U, 0x3944426AU); /* ldrb w10, [x19, #272] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 36U, 0x721E055FU); /* tst  w10, #0xc */
                      Installed = TRUE;
                      break;
                    }
                  } else {
                    INT64 BranchDelta = (EpiloguePos - (INT64)(Pos + 28ULL)) >> 2;
                    if ((BranchDelta >= -0x02000000LL) && (BranchDelta <= 0x01FFFFFFLL)) {
                      UINT32 BranchInsn = 0x14000000U | ((UINT32)BranchDelta & 0x03FFFFFFU);

                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 0U, 0xAA1303E0U);  /* mov  x0, x19 */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 4U, 0xB94027E1U);  /* ldr  w1, [sp, #36] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 8U, 0xD40BFFE2U);  /* hvc  #0x5FFF */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 12U, 0x340000A0U); /* cbz  w0, +20 */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 16U, 0xF9408668U); /* ldr  x8, [x19, #264] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 20U, 0x91001108U); /* add  x8, x8, #4 */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 24U, 0xF9008668U); /* str  x8, [x19, #264] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 28U, BranchInsn);  /* b    <epilogue> */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 32U, 0x3944426AU); /* ldrb w10, [x19, #272] */
                      MachoWriteLe32 (DstBytes + (UINTN)Pos + 36U, 0x721E055FU); /* tst  w10, #0xc */
                      Installed = TRUE;
                      break;
                    }
                  }
                }
              }
            }

            Pos += 4ULL;
          }
        }
      }
    }

    Offset += CmdSize;
  }

  if (InstalledOut != NULL) {
    *InstalledOut = Installed;
  }

  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
AcMachoPatchPauthKeysOff (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT BOOLEAN *InstalledOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *SliceBytes;
  UINT8              *DstBytes;
  UINT32              NumCmds;
  UINT32              SizeOfCmds;
  UINT32              Idx;
  UINT32              Offset;
  BOOLEAN             PatchedPmapSwitch;
  BOOLEAN             PatchedEl0Boundary;

  if (InstalledOut != NULL) {
    *InstalledOut = FALSE;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  SliceBytes = (CONST UINT8 *)SliceData;
  DstBytes   = (UINT8 *)LoadedBuffer;

  Status = MachoValidatePatchTargetHeader (SliceBytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  PatchedPmapSwitch  = FALSE;
  PatchedEl0Boundary = FALSE;
  Offset             = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = SliceBytes + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) && !MachoIsSkippedSegment (CmdPtr)) {
      UINT64 SegVmAddr   = MachoReadLe64 (CmdPtr + 24U);
      UINT64 SegFileSize = MachoReadLe64 (CmdPtr + 48U);
      UINT32 InitProt    = MachoReadLe32 (CmdPtr + 60U);

      if (((InitProt & MACHO_VM_PROT_EXECUTE) != 0U) && (SegFileSize >= 32ULL) && (SegVmAddr >= Info.LowestVmAddr)) {
        UINT64 SegStart = SegVmAddr - Info.LowestVmAddr;
        UINT64 SegEnd;
        UINT64 Pos;

        if (SegStart < (UINT64)LoadedSize) {
          SegEnd = (SegFileSize <= ((UINT64)LoadedSize - SegStart)) ? (SegStart + SegFileSize) : (UINT64)LoadedSize;
          Pos    = (SegStart + 3ULL) & ~3ULL;

          while ((Pos + 32ULL) <= SegEnd) {
            UINT32 W0 = MachoReadLe32 (DstBytes + (UINTN)Pos);

            /*
             * 1. Keep EL1 PAC enabled when pmap switch encounters disable_jop=1:
             *    movn  Xr, #0x2000
             *    movk  Xr, #0x37ff, lsl #16
             *    and   Xd, Xd, Xr
             *    b     +12                  -> msr sctlr_el1, Xd
             */
            if (!PatchedPmapSwitch && ((W0 & 0xFFFFFFE0U) == 0x92840000U)) {
              UINT32 MaskReg = W0 & 0x1FU;
              UINT32 W1      = MachoReadLe32 (DstBytes + (UINTN)Pos + 4U);
              UINT32 W2      = MachoReadLe32 (DstBytes + (UINTN)Pos + 8U);
              UINT32 W3      = MachoReadLe32 (DstBytes + (UINTN)Pos + 12U);
              UINT32 W6      = MachoReadLe32 (DstBytes + (UINTN)Pos + 24U);

              if ((W1 == (0xF2A6FFE0U | MaskReg)) && ((W2 & 0xFFE0FC00U) == 0x8A000000U) &&
                  (((W2 >> 16) & 0x1FU) == MaskReg) && (W3 == 0x14000003U)) {
                UINT32 DstReg = W2 & 0x1FU;
                UINT32 SrcReg = (W2 >> 5) & 0x1FU;
                if ((DstReg == SrcReg) && (W6 == (0xD5181000U | DstReg))) {
                  MachoWriteLe32 (DstBytes + (UINTN)Pos + 8U, 0xD503201FU);  /* nop */
                  MachoWriteLe32 (DstBytes + (UINTN)Pos + 12U, 0x14000004U); /* b +16 (skip msr sctlr_el1) */
                  PatchedPmapSwitch = TRUE;
                }
              }
            }

            /*
             * 2. Toggle SCTLR_EL1.{EnIA,EnIB,EnDA,EnDB} strictly at the EL0/EL1 boundary:
             *    Locate exception_return_dispatch EL0 jop_disabled branch:
             *      mrs  x2, spsr_el1        ; 0xD5384002
             *      and  x2, x2, #0xc        ; 0x927E0442
             *      cmp  x2, #0              ; 0xF100005F
             *      b.ne <restore>           ; (W3 & 0xFF00001F) == 0x54000001
             *      mrs  x2, tpidr_el1       ; 0xD538D082
             *      ldr  w1, [x2, #imm]      ; (W5 & 0xFFC003FF) == 0xB9400041
             *      tbz  w1, #0, +8          ; 0x36000041
             *      b    <restore>           ; (W7 & 0xFC000000) == 0x14000000
             */
            if (!PatchedEl0Boundary && (W0 == 0xD5384002U)) {
              UINT32 W1 = MachoReadLe32 (DstBytes + (UINTN)Pos + 4U);
              UINT32 W2 = MachoReadLe32 (DstBytes + (UINTN)Pos + 8U);
              UINT32 W3 = MachoReadLe32 (DstBytes + (UINTN)Pos + 12U);
              UINT32 W4 = MachoReadLe32 (DstBytes + (UINTN)Pos + 16U);
              UINT32 W5 = MachoReadLe32 (DstBytes + (UINTN)Pos + 20U);
              UINT32 W6 = MachoReadLe32 (DstBytes + (UINTN)Pos + 24U);
              UINT32 W7 = MachoReadLe32 (DstBytes + (UINTN)Pos + 28U);

              if ((W1 == 0x927E0442U) && (W2 == 0xF100005FU) && ((W3 & 0xFF00001FU) == 0x54000001U) &&
                  (W4 == 0xD538D082U) && ((W5 & 0xFFC003FFU) == 0xB9400041U) && (W6 == 0x36000041U) &&
                  ((W7 & 0xFC000000U) == 0x14000000U)) {
                INT32   RestImm26 = (INT32)(W7 & 0x03FFFFFFU);
                INT64   RestorePos;
                UINT64  SearchStart;
                UINT64  VbarPos;
                BOOLEAN FoundVbar = FALSE;

                if ((RestImm26 & 0x02000000) != 0) {
                  RestImm26 |= (INT32)0xFC000000U;
                }

                RestorePos  = (INT64)(Pos + 28ULL) + ((INT64)RestImm26 * 4LL);
                SearchStart = (Pos > (SegStart + 0x4000ULL)) ? ((Pos - 0x4000ULL) & ~0x7FFULL)
                                                             : ((SegStart + 0x7FFULL) & ~0x7FFULL);

                for (VbarPos = (Pos & ~0x7FFULL); VbarPos >= SearchStart; VbarPos -= 0x800ULL) {
                  if ((VbarPos >= SegStart) && ((VbarPos + 0x800ULL) <= SegEnd)) {
                    STATIC CONST UINT32 kSlots[4] = {0x400U, 0x480U, 0x500U, 0x580U};
                    UINT32              S;
                    BOOLEAN             ValidVbar = TRUE;

                    for (S = 0U; S < 4U; S++) {
                      UINT64 SlotPos = VbarPos + kSlots[S];
                      UINT32 BInsn   = MachoReadLe32 (DstBytes + (UINTN)SlotPos);
                      UINT32 NopIdx;

                      if (((BInsn & 0xFC000000U) != 0x14000000U) || ((BInsn & 0x03FFFFFFU) == 0U)) {
                        ValidVbar = FALSE;
                        break;
                      }

                      for (NopIdx = 1U; NopIdx < 10U; NopIdx++) {
                        if (MachoReadLe32 (DstBytes + (UINTN)SlotPos + ((UINTN)NopIdx * 4U)) != 0xD503201FU) {
                          ValidVbar = FALSE;
                          break;
                        }
                      }

                      if (!ValidVbar) {
                        break;
                      }
                    }

                    if (ValidVbar) {
                      FoundVbar = TRUE;
                      break;
                    }
                  }

                  if (VbarPos < 0x800ULL) {
                    break;
                  }
                }

                if (FoundVbar) {
                  STATIC CONST UINT32 kEl0Slots[4] = {0x400U, 0x480U, 0x500U, 0x580U};
                  UINT64              StubPos      = VbarPos + 0x600ULL;
                  INT64               ToStubDelta  = ((INT64)StubPos - (INT64)(Pos + 28ULL)) >> 2;
                  INT64               ToRestDelta  = (RestorePos - (INT64)(StubPos + 24ULL)) >> 2;
                  UINT32              S;

                  if ((ToStubDelta >= -0x02000000LL) && (ToStubDelta <= 0x01FFFFFFLL) &&
                      (ToRestDelta >= -0x02000000LL) && (ToRestDelta <= 0x01FFFFFFLL)) {
                    /* Patch all 4 AArch64 EL0->EL1 vectors to restore SCTLR_EL1 PAC bits if cleared. */
                    for (S = 0U; S < 4U; S++) {
                      UINT64 SlotPos = VbarPos + kEl0Slots[S];
                      UINT32 OrigB   = MachoReadLe32 (DstBytes + (UINTN)SlotPos);
                      INT32  OrigImm = (INT32)(OrigB & 0x03FFFFFFU);
                      INT64  OrigTgt;
                      INT64  NewDelta;

                      if ((OrigImm & 0x02000000) != 0) {
                        OrigImm |= (INT32)0xFC000000U;
                      }

                      OrigTgt  = (INT64)SlotPos + ((INT64)OrigImm * 4LL);
                      NewDelta = (OrigTgt - (INT64)(SlotPos + 36ULL)) >> 2;

                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 0U, 0xA9BF07E0U);  /* stp  x0, x1, [sp, #-16]! */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 4U, 0xD5381000U);  /* mrs  x0, sctlr_el1 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 8U, 0x37F000C0U);  /* tbnz w0, #30, +0x18 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 12U, 0x52840001U); /* mov  w1, #0x2000 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 16U, 0x72B90001U); /* movk w1, #0xc800, lsl #16 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 20U, 0xAA010000U); /* orr  x0, x0, x1 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 24U, 0xD5181000U); /* msr  sctlr_el1, x0 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 28U, 0xD5033FDFU); /* isb */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 32U, 0xA8C107E0U); /* ldp  x0, x1, [sp], #16 */
                      MachoWriteLe32 (DstBytes + (UINTN)SlotPos + 36U,
                                      0x14000000U | ((UINT32)NewDelta & 0x03FFFFFFU)); /* b <orig_handler> */
                    }

                    /* Write 7-instruction keys-off EL0 PAC-disable stub into unused AArch32 slot (+0x600). */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 0U, 0xD5381001U);  /* mrs  x1, sctlr_el1 */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 4U, 0x52840002U);  /* mov  w2, #0x2000 */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 8U, 0x72B90002U);  /* movk w2, #0xc800, lsl #16 */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 12U, 0x8A220021U); /* bic  x1, x1, x2 */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 16U, 0xD5181001U); /* msr  sctlr_el1, x1 */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 20U, 0xD5033FDFU); /* isb */
                    MachoWriteLe32 (DstBytes + (UINTN)StubPos + 24U,
                                    0x14000000U | ((UINT32)ToRestDelta & 0x03FFFFFFU)); /* b <restore> */

                    /* Redirect keys-off EL0 return branch to StubPos. */
                    MachoWriteLe32 (DstBytes + (UINTN)Pos + 28U, 0x14000000U | ((UINT32)ToStubDelta & 0x03FFFFFFU));
                    PatchedEl0Boundary = TRUE;
                  }
                }
              }
            }

            Pos += 4ULL;
          }
        }
      }
    }

    Offset += CmdSize;
  }

  if (InstalledOut != NULL) {
    *InstalledOut = (PatchedPmapSwitch && PatchedEl0Boundary) ? TRUE : FALSE;
  }

  return RETURN_SUCCESS;
}

STATIC
BOOLEAN
MachoSegmentNameEq (IN CONST UINT8 *SegName16, IN CONST CHAR8 *Name)
{
  UINTN Idx;

  for (Idx = 0U; Idx < 16U; Idx++) {
    CHAR8 Ch = (CHAR8)SegName16[Idx];

    if (Ch != Name[Idx]) {
      return FALSE;
    }

    if (Ch == '\0') {
      return TRUE;
    }
  }

  return (Name[16] == '\0');
}

STATIC
BOOLEAN
MachoFindSegmentVmRange (IN CONST UINT8 *MachoData, IN UINTN MachoSize, IN CONST CHAR8 *SegName, OUT UINT64 *VmAddrOut,
                         OUT UINT64 *VmSizeOut)
{
  UINT32 NumCmds;
  UINT32 SizeOfCmds;
  UINT32 Idx;
  UINT32 Offset;

  if (RETURN_ERROR (MachoValidatePatchTargetHeader (MachoData, MachoSize, &NumCmds, &SizeOfCmds))) {
    return FALSE;
  }

  Offset = 0U;
  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = MachoData + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return FALSE;
    }

    if ((Cmd == MACHO_LC_SEGMENT_64) && (CmdSize >= MACHO_SEGMENT_64_SIZE) &&
        MachoSegmentNameEq (CmdPtr + 8U, SegName)) {
      *VmAddrOut = MachoReadLe64 (CmdPtr + 24U);
      *VmSizeOut = MachoReadLe64 (CmdPtr + 32U);
      return TRUE;
    }

    Offset += CmdSize;
  }

  return FALSE;
}

STATIC
UINTN
MachoAsciiLen (IN CONST CHAR8 *Str)
{
  UINTN Len = 0U;

  if (Str == NULL) {
    return 0U;
  }

  while (Str[Len] != '\0') {
    Len++;
  }

  return Len;
}

STATIC
BOOLEAN
MachoExtractPlistString (IN CONST UINT8 *PlistData, IN UINTN PlistSize, IN CONST CHAR8 *Key, OUT CHAR8 *OutBuf,
                         IN UINTN OutCap)
{
  UINTN KeyLen;
  UINTN Pos;

  if ((PlistData == NULL) || (Key == NULL) || (OutBuf == NULL) || (OutCap < 2U)) {
    return FALSE;
  }

  KeyLen = MachoAsciiLen (Key);
  if ((KeyLen == 0U) || (PlistSize < (KeyLen + 20U))) {
    return FALSE;
  }

  for (Pos = 0U; (Pos + KeyLen + 11U) < PlistSize; Pos++) {
    if ((PlistData[Pos] == (UINT8)'<') && (PlistData[Pos + 1U] == (UINT8)'k') && (PlistData[Pos + 2U] == (UINT8)'e') &&
        (PlistData[Pos + 3U] == (UINT8)'y') && (PlistData[Pos + 4U] == (UINT8)'>')) {
      UINTN KStart = Pos + 5U;

      if ((CompareMem (PlistData + KStart, Key, KeyLen) == 0) && (PlistData[KStart + KeyLen] == (UINT8)'<') &&
          (PlistData[KStart + KeyLen + 1U] == (UINT8)'/') && (PlistData[KStart + KeyLen + 2U] == (UINT8)'k')) {
        UINTN Scan = KStart + KeyLen + 6U;

        while ((Scan + 8U) < PlistSize) {
          if ((PlistData[Scan] == (UINT8)'<') && (PlistData[Scan + 1U] == (UINT8)'s') &&
              (PlistData[Scan + 2U] == (UINT8)'t') && (PlistData[Scan + 3U] == (UINT8)'r') &&
              (PlistData[Scan + 4U] == (UINT8)'i') && (PlistData[Scan + 5U] == (UINT8)'n') &&
              (PlistData[Scan + 6U] == (UINT8)'g') && (PlistData[Scan + 7U] == (UINT8)'>')) {
            UINTN VStart = Scan + 8U;
            UINTN VLen   = 0U;

            while (((VStart + VLen) < PlistSize) && (PlistData[VStart + VLen] != (UINT8)'<')) {
              if ((VLen + 1U) >= OutCap) {
                return FALSE;
              }
              OutBuf[VLen] = (CHAR8)PlistData[VStart + VLen];
              VLen++;
            }

            if (VLen == 0U) {
              return FALSE;
            }

            OutBuf[VLen] = '\0';
            return TRUE;
          }

          Scan++;
        }
      }
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
MachoFindLoadedFilesetEntryVm (IN CONST UINT8 *LoadedBytes, IN UINTN LoadedSize, IN CONST CHAR8 *EntryId,
                               OUT UINT64 *EntryVmOut)
{
  UINT32 NumCmds;
  UINT32 SizeOfCmds;
  UINT32 Idx;
  UINT32 Offset;

  if (RETURN_ERROR (MachoValidatePatchTargetHeader (LoadedBytes, LoadedSize, &NumCmds, &SizeOfCmds))) {
    return FALSE;
  }

  Offset = 0U;
  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = LoadedBytes + MACHO_HEADER_64_SIZE + Offset;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Offset))) {
      return FALSE;
    }

    if ((Cmd == MACHO_LC_FILESET_ENTRY) && (CmdSize > MACHO_FILESET_ENTRY_CMD_SIZE)) {
      UINT32 StrOff = MachoReadLe32 (CmdPtr + 24U);

      if ((StrOff >= MACHO_FILESET_ENTRY_CMD_SIZE) && (StrOff < CmdSize)) {
        CONST CHAR8 *Name   = (CONST CHAR8 *)(CmdPtr + StrOff);
        UINTN        MaxLen = (UINTN)(CmdSize - StrOff);
        UINTN        Pos    = 0U;

        while ((Pos < MaxLen) && (Name[Pos] != '\0')) {
          Pos++;
        }

        if ((Pos < MaxLen) && MachoAsciiEquals (Name, EntryId)) {
          *EntryVmOut = MachoReadLe64 (CmdPtr + 8U);
          return TRUE;
        }
      }
    }

    Offset += CmdSize;
  }

  return FALSE;
}

STATIC
BOOLEAN
MachoDecodeArm64Bl (IN UINT64 InsnVm, IN UINT32 Insn, OUT UINT64 *TargetVmOut)
{
  INT32 Imm26;

  if ((Insn & 0xFC000000U) != 0x94000000U) {
    return FALSE;
  }

  Imm26 = (INT32)(Insn & 0x03FFFFFFU);
  if ((Imm26 & 0x02000000) != 0) {
    Imm26 |= (INT32)0xFC000000U;
  }

  *TargetVmOut = (UINT64)((INT64)InsnVm + ((INT64)Imm26 * 4LL));
  return TRUE;
}

STATIC
BOOLEAN
MachoEncodeArm64Branch (IN UINT64 FromVm, IN UINT64 ToVm, IN BOOLEAN WithLink, OUT UINT32 *InsnOut)
{
  INT64 DeltaBytes = (INT64)ToVm - (INT64)FromVm;
  INT64 DeltaWords;

  if ((DeltaBytes & 3LL) != 0LL) {
    return FALSE;
  }

  DeltaWords = DeltaBytes >> 2;
  if ((DeltaWords < -0x02000000LL) || (DeltaWords > 0x01FFFFFFLL)) {
    return FALSE;
  }

  *InsnOut = (WithLink ? 0x94000000U : 0x14000000U) | ((UINT32)DeltaWords & 0x03FFFFFFU);
  return TRUE;
}

STATIC
BOOLEAN
MachoFindAdrpAddTarget (IN CONST UINT8 *LoadedBytes, IN UINT64 LowestVm, IN UINT64 TextStartOff, IN UINT64 TextEndOff,
                        IN UINT64 TargetVm, OUT UINT64 *RefOffOut)
{
  UINT64 Pos;

  for (Pos = TextStartOff; (Pos + 8ULL) <= TextEndOff; Pos += 4ULL) {
    UINT32 W0 = MachoReadLe32 (LoadedBytes + (UINTN)Pos);

    if ((W0 & 0x9F000000U) == 0x90000000U) {
      UINT32 Rd    = W0 & 0x1FU;
      UINT32 ImmLo = (W0 >> 29) & 0x3U;
      UINT32 ImmHi = (W0 >> 5) & 0x7FFFFU;
      INT32  Imm21 = (INT32)((ImmHi << 2) | ImmLo);
      UINT64 PcVm  = LowestVm + Pos;
      UINT64 PageVm;
      UINT64 Look;

      if ((Imm21 & 0x00100000) != 0) {
        Imm21 |= (INT32)0xFFE00000U;
      }

      PageVm = (PcVm & ~0xFFFULL) + ((UINT64)(INT64)Imm21 << 12);
      if (PageVm != (TargetVm & ~0xFFFULL)) {
        continue;
      }

      for (Look = Pos + 4ULL; (Look < TextEndOff) && (Look <= (Pos + 16ULL)); Look += 4ULL) {
        UINT32 W1 = MachoReadLe32 (LoadedBytes + (UINTN)Look);

        if (((W1 & 0xFFC00000U) == 0x91000000U) && (((W1 >> 5) & 0x1FU) == Rd)) {
          UINT32 Imm12 = (W1 >> 10) & 0xFFFU;

          if ((PageVm + (UINT64)Imm12) == TargetVm) {
            *RefOffOut = Pos;
            return TRUE;
          }
        }
      }
    }
  }

  return FALSE;
}

#define MACHO_INSN_PACIBSP        0xD503237FU
#define MACHO_INSN_RET            0xD65F03C0U
#define MACHO_INSN_RETAB          0xD65F0FFFU
#define MACHO_USER_PATCH_MAX_CALL 16U

RETURN_STATUS
EFIAPI
AcMachoInstallUserPatchHook (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                             IN UINTN LoadedSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts, IN UINT32 KextCount,
                             OUT UINT32 *HookedSitesOut OPTIONAL)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  UINT8              *LoadedBytes;
  UINT64              HookVm;
  UINT64              StubVm;
  BOOLEAN             FoundKextSymbols;
  UINT32              KIdx;
  CONST UINT8        *KernelHdr;
  UINTN               KernelHdrSize;
  UINT64              TextVm;
  UINT64              TextSize;
  UINT64              ExecVm;
  UINT64              ExecSize;
  UINT64              TextStartOff;
  UINT64              TextEndOff;
  UINT64              ExecStartOff;
  UINT64              ExecEndOff;
  CONST CHAR8        *Marker;
  UINTN               MarkerLen;
  UINT64              StrVm;
  BOOLEAN             FoundStr;
  UINT64              Pos;
  UINT64              RefOff;
  UINT64              FastVm;
  UINT64              NextTargets[MACHO_USER_PATCH_MAX_CALL];
  UINT32              NextCount;
  UINT64              CsValidateVm;
  UINT32              SiteCount;
  UINT64              SiteOffs[MACHO_USER_PATCH_MAX_CALL];
  UINT32              StubBranchInsn;
  UINT32              SIdx;

  if (HookedSitesOut != NULL) {
    *HookedSitesOut = 0U;
  }

  if ((SliceData == NULL) || (LoadedBuffer == NULL) || (Kexts == NULL) || (KextCount == 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((UINT64)LoadedSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  LoadedBytes = (UINT8 *)LoadedBuffer;

  /* 1. Locate an injected kext exporting both user-patcher hook symbols. */
  HookVm           = 0ULL;
  StubVm           = 0ULL;
  FoundKextSymbols = FALSE;

  for (KIdx = 0U; KIdx < KextCount; KIdx++) {
    CONST AC_MACHO_KEXT_INPUT *Kext = &Kexts[KIdx];
    UINT64                     OrigHookVm;
    UINT64                     OrigStubVm;
    UINT64                     OrigExecVm;
    UINT64                     OrigExecSize;
    CHAR8                      BundleId[128];
    UINT64                     EntryVm;
    UINT64                     NewExecVm;
    UINT64                     NewExecSize;

    if ((Kext->MachoData == NULL) || (Kext->MachoSize < MACHO_HEADER_64_SIZE) || (Kext->PlistData == NULL) ||
        (Kext->PlistSize == 0U)) {
      continue;
    }

    if (!MachoResolveSymbolVm ((CONST UINT8 *)Kext->MachoData, Kext->MachoSize, (CONST UINT8 *)Kext->MachoData,
                               Kext->MachoSize, "_ac_user_patcher_cs_validate_page", &OrigHookVm) ||
        !MachoResolveSymbolVm ((CONST UINT8 *)Kext->MachoData, Kext->MachoSize, (CONST UINT8 *)Kext->MachoData,
                               Kext->MachoSize, "_ac_user_patcher_orig_cs_validate_page", &OrigStubVm)) {
      continue;
    }

    if (!MachoFindSegmentVmRange ((CONST UINT8 *)Kext->MachoData, Kext->MachoSize, "__TEXT_EXEC", &OrigExecVm,
                                  &OrigExecSize)) {
      continue;
    }

    if ((OrigHookVm < OrigExecVm) || (OrigStubVm < OrigExecVm) || ((OrigHookVm - OrigExecVm) >= OrigExecSize) ||
        ((OrigStubVm - OrigExecVm) >= OrigExecSize)) {
      continue;
    }

    if (!MachoExtractPlistString ((CONST UINT8 *)Kext->PlistData, Kext->PlistSize, "CFBundleIdentifier", BundleId,
                                  sizeof (BundleId))) {
      continue;
    }

    if (!MachoFindLoadedFilesetEntryVm (LoadedBytes, LoadedSize, BundleId, &EntryVm)) {
      continue;
    }

    if ((EntryVm < Info.LowestVmAddr) || ((EntryVm - Info.LowestVmAddr) >= (UINT64)LoadedSize)) {
      continue;
    }

    if (!MachoFindSegmentVmRange (LoadedBytes + (UINTN)(EntryVm - Info.LowestVmAddr),
                                  LoadedSize - (UINTN)(EntryVm - Info.LowestVmAddr), "__TEXT_EXEC", &NewExecVm,
                                  &NewExecSize)) {
      continue;
    }

    HookVm           = NewExecVm + (OrigHookVm - OrigExecVm);
    StubVm           = NewExecVm + (OrigStubVm - OrigExecVm);
    FoundKextSymbols = TRUE;
    break;
  }

  if (!FoundKextSymbols) {
    return RETURN_SUCCESS;
  }

  if ((StubVm < Info.LowestVmAddr) || ((StubVm - Info.LowestVmAddr + 4ULL) > (UINT64)LoadedSize)) {
    return RETURN_SUCCESS;
  }

  if (MachoReadLe32 (LoadedBytes + (UINTN)(StubVm - Info.LowestVmAddr)) != MACHO_INSN_RET) {
    return RETURN_SUCCESS;
  }

  /* 2. Locate com.apple.kernel's __TEXT and __TEXT_EXEC ranges in LoadedBuffer. */
  KernelHdr     = LoadedBytes;
  KernelHdrSize = LoadedSize;
  if (Info.FileType == AC_MACHO_FILETYPE_FILESET) {
    UINT64 KernEntryVm;

    if (!MachoFindLoadedFilesetEntryVm (LoadedBytes, LoadedSize, "com.apple.kernel", &KernEntryVm)) {
      return RETURN_SUCCESS;
    }

    if ((KernEntryVm < Info.LowestVmAddr) || ((KernEntryVm - Info.LowestVmAddr) >= (UINT64)LoadedSize)) {
      return RETURN_SUCCESS;
    }

    KernelHdr     = LoadedBytes + (UINTN)(KernEntryVm - Info.LowestVmAddr);
    KernelHdrSize = LoadedSize - (UINTN)(KernEntryVm - Info.LowestVmAddr);
  }

  if (!MachoFindSegmentVmRange (KernelHdr, KernelHdrSize, "__TEXT", &TextVm, &TextSize) ||
      !MachoFindSegmentVmRange (KernelHdr, KernelHdrSize, "__TEXT_EXEC", &ExecVm, &ExecSize)) {
    return RETURN_SUCCESS;
  }

  if ((TextVm < Info.LowestVmAddr) || (ExecVm < Info.LowestVmAddr) ||
      ((TextVm - Info.LowestVmAddr) + TextSize > (UINT64)LoadedSize) ||
      ((ExecVm - Info.LowestVmAddr) + ExecSize > (UINT64)LoadedSize)) {
    return RETURN_SUCCESS;
  }

  TextStartOff = TextVm - Info.LowestVmAddr;
  TextEndOff   = TextStartOff + TextSize;
  ExecStartOff = ExecVm - Info.LowestVmAddr;
  ExecEndOff   = ExecStartOff + ExecSize;

  /* 3. Find unique "vm_page_validate_cs_fast" string and its owning function. */
  Marker    = "vm_page_validate_cs_fast";
  MarkerLen = MachoAsciiLen (Marker) + 1U;
  StrVm     = 0ULL;
  FoundStr  = FALSE;

  for (Pos = TextStartOff; (Pos + (UINT64)MarkerLen) <= TextEndOff; Pos++) {
    if ((LoadedBytes[Pos] == (UINT8)'v') && (CompareMem (LoadedBytes + (UINTN)Pos, Marker, MarkerLen) == 0)) {
      if ((Pos == TextStartOff) || (LoadedBytes[Pos - 1U] == 0U)) {
        StrVm    = Info.LowestVmAddr + Pos;
        FoundStr = TRUE;
        break;
      }
    }
  }

  if (!FoundStr || !MachoFindAdrpAddTarget (LoadedBytes, Info.LowestVmAddr, ExecStartOff, ExecEndOff, StrVm, &RefOff)) {
    return RETURN_SUCCESS;
  }

  FastVm = 0ULL;
  {
    UINT64 BackMin = (RefOff > (ExecStartOff + 512ULL)) ? (RefOff - 512ULL) : ExecStartOff;

    for (Pos = RefOff; Pos >= BackMin; Pos -= 4ULL) {
      if (MachoReadLe32 (LoadedBytes + (UINTN)Pos) == MACHO_INSN_PACIBSP) {
        FastVm = Info.LowestVmAddr + Pos;
        break;
      }

      if (Pos < (ExecStartOff + 4ULL)) {
        break;
      }
    }
  }

  if (FastVm == 0ULL) {
    return RETURN_SUCCESS;
  }

  /*
   * 4. Cross-verify cs_validate_page from vm_page_validate_cs_fast callers:
   *    - vm_page_validate_cs_mapped calls BL fast, then BL cs_validate_page (TargetA).
   *    - vm_fault_validate_cs calls BL fast, then BL vm_page_validate_cs (TargetB),
   *      whose body calls BL cs_validate_page (TargetA).
   */
  NextCount = 0U;
  for (Pos = ExecStartOff; (Pos + 4ULL) <= ExecEndOff; Pos += 4ULL) {
    UINT64 BlTgt;

    if (MachoDecodeArm64Bl (Info.LowestVmAddr + Pos, MachoReadLe32 (LoadedBytes + (UINTN)Pos), &BlTgt) &&
        (BlTgt == FastVm)) {
      UINT64 ScanMax = Pos + (48ULL * 4ULL);
      UINT64 Scan;

      if (ScanMax > ExecEndOff) {
        ScanMax = ExecEndOff;
      }

      for (Scan = Pos + 4ULL; (Scan + 4ULL) <= ScanMax; Scan += 4ULL) {
        UINT32 Insn = MachoReadLe32 (LoadedBytes + (UINTN)Scan);
        UINT64 NextTgt;

        if ((Insn == MACHO_INSN_RET) || (Insn == MACHO_INSN_RETAB) || (Insn == MACHO_INSN_PACIBSP)) {
          break;
        }

        if (MachoDecodeArm64Bl (Info.LowestVmAddr + Scan, Insn, &NextTgt) && (NextTgt != FastVm)) {
          if (NextCount < MACHO_USER_PATCH_MAX_CALL) {
            NextTargets[NextCount++] = NextTgt;
          }
          break;
        }
      }
    }
  }

  CsValidateVm = 0ULL;
  {
    UINT32 AIdx;
    UINT32 BIdx;

    for (BIdx = 0U; (BIdx < NextCount) && (CsValidateVm == 0ULL); BIdx++) {
      UINT64 FuncVm = NextTargets[BIdx];
      UINT64 FuncOff;
      UINT64 FuncEnd;
      UINT64 Scan;

      if ((FuncVm < ExecVm) || (FuncVm >= (ExecVm + ExecSize))) {
        continue;
      }

      FuncOff = FuncVm - Info.LowestVmAddr;
      FuncEnd = FuncOff + (96ULL * 4ULL);
      if (FuncEnd > ExecEndOff) {
        FuncEnd = ExecEndOff;
      }

      for (Scan = FuncOff + 4ULL; (Scan + 4ULL) <= FuncEnd; Scan += 4ULL) {
        UINT32 Insn = MachoReadLe32 (LoadedBytes + (UINTN)Scan);
        UINT64 CalleeVm;

        if ((Insn == MACHO_INSN_RET) || (Insn == MACHO_INSN_RETAB) || (Insn == MACHO_INSN_PACIBSP)) {
          break;
        }

        if (MachoDecodeArm64Bl (Info.LowestVmAddr + Scan, Insn, &CalleeVm)) {
          for (AIdx = 0U; AIdx < NextCount; AIdx++) {
            if ((AIdx != BIdx) && (NextTargets[AIdx] == CalleeVm)) {
              CsValidateVm = CalleeVm;
              break;
            }
          }
        }

        if (CsValidateVm != 0ULL) {
          break;
        }
      }
    }
  }

  if (CsValidateVm == 0ULL) {
    return RETURN_SUCCESS;
  }

  /* 5. Collect all BL cs_validate_page call sites and verify branch reachability. */
  SiteCount = 0U;
  for (Pos = ExecStartOff; (Pos + 4ULL) <= ExecEndOff; Pos += 4ULL) {
    UINT64 BlTgt;

    if (MachoDecodeArm64Bl (Info.LowestVmAddr + Pos, MachoReadLe32 (LoadedBytes + (UINTN)Pos), &BlTgt) &&
        (BlTgt == CsValidateVm)) {
      if (SiteCount >= MACHO_USER_PATCH_MAX_CALL) {
        return RETURN_SUCCESS;
      }
      SiteOffs[SiteCount++] = Pos;
    }
  }

  if ((SiteCount == 0U) || !MachoEncodeArm64Branch (StubVm, CsValidateVm, FALSE, &StubBranchInsn)) {
    return RETURN_SUCCESS;
  }

  for (SIdx = 0U; SIdx < SiteCount; SIdx++) {
    UINT32 DummyInsn;

    if (!MachoEncodeArm64Branch (Info.LowestVmAddr + SiteOffs[SIdx], HookVm, TRUE, &DummyInsn)) {
      return RETURN_SUCCESS;
    }
  }

  /* 6. Commit trampoline branch and call-site redirects atomically. */
  MachoWriteLe32 (LoadedBytes + (UINTN)(StubVm - Info.LowestVmAddr), StubBranchInsn);
  for (SIdx = 0U; SIdx < SiteCount; SIdx++) {
    UINT32 HookBlInsn = 0U;

    (VOID) MachoEncodeArm64Branch (Info.LowestVmAddr + SiteOffs[SIdx], HookVm, TRUE, &HookBlInsn);
    MachoWriteLe32 (LoadedBytes + (UINTN)SiteOffs[SIdx], HookBlInsn);
  }

  if (HookedSitesOut != NULL) {
    *HookedSitesOut = SiteCount;
  }

  return RETURN_SUCCESS;
}
