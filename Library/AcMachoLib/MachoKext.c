/** @file
  ARM64e MH_FILESET kernelcache prelinker and Kext injector for AcMachoLib.

  Prelinks MH_KEXT_BUNDLE (and codeless) kexts directly into a loaded ARM64e
  MH_FILESET BootKC buffer without moving any existing kernel or built-in kext
  code/data segments:
    - Relocates __PRELINK_INFO and __LINKEDIT above expanded __DATA,
    - Places injected kext RO/RX segments into the space vacated by __PRELINK_INFO
      (extending top-level __TEXT_EXEC) and RW segments immediately after __DATA,
    - Rewrites cross-segment ADRP/B/BL instructions in injected executable code,
    - Resolves imports against previously-injected kexts, com.apple.kernel, and
      built-in fileset kexts, converting DYLD_CHAINED_PTR_ARM64E_KERNEL (fmt 7)
      chains to DYLD_CHAINED_PTR_64_KERNEL_CACHE (fmt 8) for native XNU PAC signing,
    - Appends LC_FILESET_ENTRY commands and updates __PRELINK_INFO/__info XML.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "MachoFormat.h"

#define KEXT_MAX_SEGMENTS     16U
#define KEXT_MAX_LIBRARIES    32U
#define KEXT_MAX_BUNDLE_ID    128U
#define KEXT_MAX_INJECTED     64U
#define KEXT_NLIST64_SIZE     16U
#define KEXT_N_STAB           0xE0U
#define KEXT_N_EXT            0x01U
#define KEXT_N_TYPE           0x0EU
#define KEXT_N_SECT           0x0EU
#define KEXT_PAGE_START_NONE  0xFFFFU
#define KEXT_XML_ENTRY_OVERHD 768U
#define KEXT_CHAINED_IMPORT   1U
#define KEXT_CHAINED_ADDEND   2U
#define KEXT_CHAINED_ADDEND64 3U
#define KEXT_KC_TARGET_LIMIT  (1ULL << 30)

typedef struct {
  CHAR8  SegName[17];
  UINT64 OrigVm;
  UINT64 OrigVmSize;
  UINT64 FileOff;
  UINT64 FileSize;
  UINT32 InitProt;
  UINT64 NewVm;
  UINT64 MappedSize;
  UINT32 OrigCmdOff;
} KEXT_SEG_MAP;

typedef struct {
  CONST UINT8 *Slice;
  UINTN        SliceSize;
  CHAR8        BundleId[KEXT_MAX_BUNDLE_ID];
  UINT32       SegCount;
  KEXT_SEG_MAP Segs[KEXT_MAX_SEGMENTS];
  UINT64       HeaderVm;
  UINT64       HeaderSize;
  UINT64       KmodInfoVm;
  BOOLEAN      IsCodeless;
} KEXT_RECORD;

typedef struct {
  UINT64 LowestVm;
  UINT64 TextEndVm;
  UINT32 OrigNumCmds;
  UINT32 OrigSizeOfCmds;
  UINT64 TextExecVm;
  UINT64 TextExecSize;
  UINT32 TextExecCmdOff;
  UINT64 PrelinkInfoVm;
  UINT64 PrelinkInfoSize;
  UINT32 PrelinkInfoCmdOff;
  UINT32 PrelinkInfoSectOff;
  UINT64 DataVm;
  UINT64 DataSize;
  UINT32 DataCmdOff;
  UINT32 DataSegIndex;
  UINT64 LinkeditVm;
  UINT64 LinkeditSize;
  UINT64 LinkeditFileOff;
  UINT64 LinkeditFileSize;
  UINT32 LinkeditCmdOff;
  UINT32 ChainedCmdOff;
  UINT32 ChainedDataOff;
  UINT32 ChainedDataSize;
} FILESET_LAYOUT;

STATIC
inline VOID
MachoWriteLe16 (OUT UINT8 *Ptr, IN UINT16 Value)
{
  Ptr[0] = (UINT8)(Value & 0xFFU);
  Ptr[1] = (UINT8)((Value >> 8) & 0xFFU);
}

STATIC
inline VOID
MachoWriteLe32 (OUT UINT8 *Ptr, IN UINT32 Value)
{
  Ptr[0] = (UINT8)(Value & 0xFFU);
  Ptr[1] = (UINT8)((Value >> 8) & 0xFFU);
  Ptr[2] = (UINT8)((Value >> 16) & 0xFFU);
  Ptr[3] = (UINT8)((Value >> 24) & 0xFFU);
}

STATIC
inline VOID
MachoWriteLe64 (OUT UINT8 *Ptr, IN UINT64 Value)
{
  MachoWriteLe32 (Ptr, (UINT32)(Value & 0xFFFFFFFFULL));
  MachoWriteLe32 (Ptr + 4U, (UINT32)(Value >> 32));
}

STATIC
UINT64
AlignUp16K (IN UINT64 Value)
{
  return (Value + (AC_MACHO_PAGE_SIZE - 1ULL)) & ~(AC_MACHO_PAGE_SIZE - 1ULL);
}

STATIC
BOOLEAN
FixedNameEq (IN CONST UINT8 *Field, IN CONST CHAR8 *Name)
{
  UINTN Idx;

  for (Idx = 0U; Idx < 16U; Idx++) {
    if (Name[Idx] == '\0') {
      return (Field[Idx] == 0U);
    }

    if (Field[Idx] != (UINT8)Name[Idx]) {
      return FALSE;
    }
  }

  return (Name[16] == '\0');
}

STATIC
VOID
CopyFixedName (OUT CHAR8 Dst[17], IN CONST UINT8 *Field)
{
  UINTN Idx;

  ZeroMem (Dst, 17U);
  for (Idx = 0U; Idx < 16U; Idx++) {
    if (Field[Idx] == 0U) {
      break;
    }

    Dst[Idx] = (CHAR8)Field[Idx];
  }
}

STATIC
UINTN
KextStrLen (IN CONST CHAR8 *Str)
{
  UINTN Len = 0U;

  while (Str[Len] != '\0') {
    Len++;
  }

  return Len;
}

STATIC
BOOLEAN
KextStrEq (IN CONST CHAR8 *Left, IN CONST CHAR8 *Right)
{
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
IsWhitespace (IN CHAR8 Ch)
{
  return ((Ch == ' ') || (Ch == '\t') || (Ch == '\r') || (Ch == '\n'));
}

STATIC
CONST CHAR8 *
FindSubstrBounded (IN CONST CHAR8 *Haystack, IN UINTN HayLen, IN CONST CHAR8 *Needle)
{
  UINTN NeedleLen;
  UINTN Idx;
  UINTN Sub;

  NeedleLen = KextStrLen (Needle);
  if ((NeedleLen == 0U) || (NeedleLen > HayLen)) {
    return NULL;
  }

  for (Idx = 0U; Idx <= (HayLen - NeedleLen); Idx++) {
    if (Haystack[Idx] != Needle[0]) {
      continue;
    }

    for (Sub = 1U; Sub < NeedleLen; Sub++) {
      if (Haystack[Idx + Sub] != Needle[Sub]) {
        break;
      }
    }

    if (Sub == NeedleLen) {
      return Haystack + Idx;
    }
  }

  return NULL;
}

STATIC
CONST CHAR8 *
FindLastSubstrBounded (IN CONST CHAR8 *Haystack, IN UINTN HayLen, IN CONST CHAR8 *Needle)
{
  UINTN NeedleLen;
  UINTN Idx;
  UINTN Sub;

  NeedleLen = KextStrLen (Needle);
  if ((NeedleLen == 0U) || (NeedleLen > HayLen)) {
    return NULL;
  }

  for (Idx = HayLen - NeedleLen + 1U; Idx > 0U; Idx--) {
    UINTN Pos = Idx - 1U;

    if (Haystack[Pos] != Needle[0]) {
      continue;
    }

    for (Sub = 1U; Sub < NeedleLen; Sub++) {
      if (Haystack[Pos + Sub] != Needle[Sub]) {
        break;
      }
    }

    if (Sub == NeedleLen) {
      return Haystack + Pos;
    }
  }

  return NULL;
}

/**
  Extract <string> value immediately following <key>KeyName</key> in a plist XML buffer.
**/
STATIC
BOOLEAN
ExtractPlistStringByKey (IN CONST CHAR8 *Xml, IN UINTN XmlLen, IN CONST CHAR8 *KeyName, OUT CHAR8 *Dst,
                         IN UINTN DstSize)
{
  CHAR8        KeyTag[96];
  UINTN        KeyLen;
  CONST CHAR8 *Pos;
  CONST CHAR8 *End;
  CONST CHAR8 *StrStart;
  CONST CHAR8 *StrEnd;
  UINTN        CopyLen;

  if ((Xml == NULL) || (KeyName == NULL) || (Dst == NULL) || (DstSize == 0U)) {
    return FALSE;
  }

  KeyLen = KextStrLen (KeyName);
  if ((KeyLen + 12U) > sizeof (KeyTag)) {
    return FALSE;
  }

  CopyMem (KeyTag, "<key>", 5U);
  CopyMem (KeyTag + 5U, KeyName, KeyLen);
  CopyMem (KeyTag + 5U + KeyLen, "</key>", 7U);

  Pos = FindSubstrBounded (Xml, XmlLen, KeyTag);
  if (Pos == NULL) {
    return FALSE;
  }

  End = Xml + XmlLen;
  Pos += KextStrLen (KeyTag);
  while ((Pos < End) && IsWhitespace (*Pos)) {
    Pos++;
  }

  if (((UINTN)(End - Pos) < 8U) || (CompareMem (Pos, "<string>", 8U) != 0)) {
    return FALSE;
  }

  StrStart = Pos + 8U;
  StrEnd   = FindSubstrBounded (StrStart, (UINTN)(End - StrStart), "</string>");
  if (StrEnd == NULL) {
    return FALSE;
  }

  CopyLen = (UINTN)(StrEnd - StrStart);
  if (CopyLen >= DstSize) {
    CopyLen = DstSize - 1U;
  }

  CopyMem (Dst, StrStart, CopyLen);
  Dst[CopyLen] = '\0';
  return TRUE;
}

/**
  Extract library bundle identifiers from <key>OSBundleLibraries</key><dict>...</dict>.
**/
STATIC
UINT32
ExtractOsBundleLibraries (IN CONST CHAR8 *Xml, IN UINTN XmlLen, OUT CHAR8 Libs[KEXT_MAX_LIBRARIES][KEXT_MAX_BUNDLE_ID])
{
  CONST CHAR8 *Pos;
  CONST CHAR8 *End;
  CONST CHAR8 *DictEnd;
  UINT32       Count;

  Count = 0U;
  Pos   = FindSubstrBounded (Xml, XmlLen, "<key>OSBundleLibraries</key>");
  if (Pos == NULL) {
    return 0U;
  }

  End = Xml + XmlLen;
  Pos += 28U;
  while ((Pos < End) && IsWhitespace (*Pos)) {
    Pos++;
  }

  if (((UINTN)(End - Pos) < 6U) || (CompareMem (Pos, "<dict>", 6U) != 0)) {
    return 0U;
  }

  Pos += 6U;
  DictEnd = FindSubstrBounded (Pos, (UINTN)(End - Pos), "</dict>");
  if (DictEnd == NULL) {
    return 0U;
  }

  while ((Pos < DictEnd) && (Count < KEXT_MAX_LIBRARIES)) {
    CONST CHAR8 *KStart;
    CONST CHAR8 *KEnd;
    UINTN        Len;

    KStart = FindSubstrBounded (Pos, (UINTN)(DictEnd - Pos), "<key>");
    if (KStart == NULL) {
      break;
    }

    KStart += 5U;
    KEnd = FindSubstrBounded (KStart, (UINTN)(DictEnd - KStart), "</key>");
    if (KEnd == NULL) {
      break;
    }

    Len = (UINTN)(KEnd - KStart);
    if ((Len > 0U) && (Len < KEXT_MAX_BUNDLE_ID)) {
      CopyMem (Libs[Count], KStart, Len);
      Libs[Count][Len] = '\0';
      Count++;
    }

    Pos = KEnd + 6U;
  }

  return Count;
}

/**
  Find the inner content span [InnerStart, InnerEnd) of the outermost <dict>...</dict> in a plist.
**/
STATIC
BOOLEAN
FindOuterDictInnerSpan (IN CONST CHAR8 *Xml, IN UINTN XmlLen, OUT CONST CHAR8 **InnerStart, OUT CONST CHAR8 **InnerEnd)
{
  CONST CHAR8 *OpenTag;
  CONST CHAR8 *CloseTag;

  OpenTag = FindSubstrBounded (Xml, XmlLen, "<dict>");
  if (OpenTag == NULL) {
    return FALSE;
  }

  CloseTag = FindLastSubstrBounded (Xml, XmlLen, "</dict>");
  if ((CloseTag == NULL) || (CloseTag < (OpenTag + 6U))) {
    return FALSE;
  }

  *InnerStart = OpenTag + 6U;
  *InnerEnd   = CloseTag;
  return TRUE;
}

/**
  Validate a 64-bit ARM64 MH_KEXT_BUNDLE header.
**/
STATIC
RETURN_STATUS
ValidateKextHeader (IN CONST UINT8 *Data, IN UINTN Size, OUT UINT32 *NumCmds, OUT UINT32 *SizeOfCmds)
{
  UINT32 Magic;
  UINT32 CpuType;
  UINT32 FileType;
  UINT32 CmdBytes;

  if ((Data == NULL) || (Size < MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Magic    = MachoReadLe32 (Data);
  CpuType  = MachoReadLe32 (Data + 4U);
  FileType = MachoReadLe32 (Data + 12U);
  CmdBytes = MachoReadLe32 (Data + 20U);

  if (Magic != MACHO_MAGIC_64) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((CpuType != AC_MACHO_CPU_TYPE_ARM64) || (FileType != AC_MACHO_FILETYPE_KEXT_BUNDLE)) {
    return RETURN_UNSUPPORTED;
  }

  if (CmdBytes > (Size - MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (NumCmds != NULL) {
    *NumCmds = MachoReadLe32 (Data + 16U);
  }

  if (SizeOfCmds != NULL) {
    *SizeOfCmds = CmdBytes;
  }

  return RETURN_SUCCESS;
}

/**
  Select an ARM64 (preferring ARM64e) MH_KEXT_BUNDLE slice from a raw or Fat kext binary.
**/
STATIC
RETURN_STATUS
SelectKextSlice (IN CONST VOID *ImageData, IN UINTN ImageSize, OUT CONST UINT8 **SliceOut, OUT UINTN *SliceSizeOut)
{
  CONST UINT8 *Bytes;
  UINT32       MagicLe;
  UINT32       MagicBe;
  BOOLEAN      IsFat64;
  UINT32       NFatArch;
  UINTN        EntrySize;
  UINT32       Idx;
  UINT32       BestPrio;
  UINT64       BestOff;
  UINT64       BestSize;

  if ((ImageData == NULL) || (ImageSize < MACHO_FAT_HEADER_SIZE) || (SliceOut == NULL) || (SliceSizeOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes   = (CONST UINT8 *)ImageData;
  MagicLe = MachoReadLe32 (Bytes);
  if (MagicLe == MACHO_MAGIC_64) {
    RETURN_STATUS Status = ValidateKextHeader (Bytes, ImageSize, NULL, NULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    *SliceOut     = Bytes;
    *SliceSizeOut = ImageSize;
    return RETURN_SUCCESS;
  }

  MagicBe = MachoReadBe32 (Bytes);
  if ((MagicBe != MACHO_FAT_MAGIC) && (MagicBe != MACHO_FAT_MAGIC_64)) {
    return RETURN_INVALID_PARAMETER;
  }

  IsFat64   = (MagicBe == MACHO_FAT_MAGIC_64);
  EntrySize = IsFat64 ? MACHO_FAT_ARCH_64_SIZE : MACHO_FAT_ARCH_SIZE;
  NFatArch  = MachoReadBe32 (Bytes + 4U);
  if ((NFatArch == 0U) || ((UINTN)NFatArch > ((ImageSize - MACHO_FAT_HEADER_SIZE) / EntrySize))) {
    return RETURN_INVALID_PARAMETER;
  }

  BestPrio = 0U;
  BestOff  = 0ULL;
  BestSize = 0ULL;

  for (Idx = 0U; Idx < NFatArch; Idx++) {
    CONST UINT8 *Entry = Bytes + MACHO_FAT_HEADER_SIZE + ((UINTN)Idx * EntrySize);
    UINT32       Cpu   = MachoReadBe32 (Entry);
    UINT32       Sub   = MachoReadBe32 (Entry + 4U) & AC_MACHO_CPU_SUBTYPE_MASK;
    UINT64       Off;
    UINT64       Sz;
    UINT32       Prio;

    if (IsFat64) {
      Off = MachoReadBe64 (Entry + 8U);
      Sz  = MachoReadBe64 (Entry + 16U);
    } else {
      Off = (UINT64)MachoReadBe32 (Entry + 8U);
      Sz  = (UINT64)MachoReadBe32 (Entry + 12U);
    }

    if ((Off > (UINT64)ImageSize) || (Sz > ((UINT64)ImageSize - Off))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cpu != AC_MACHO_CPU_TYPE_ARM64) {
      continue;
    }

    Prio = (Sub == AC_MACHO_CPU_SUBTYPE_ARM64E) ? 2U : 1U;
    if ((Prio > BestPrio) && !RETURN_ERROR (ValidateKextHeader (Bytes + (UINTN)Off, (UINTN)Sz, NULL, NULL))) {
      BestPrio = Prio;
      BestOff  = Off;
      BestSize = Sz;
    }
  }

  if (BestPrio == 0U) {
    return RETURN_UNSUPPORTED;
  }

  *SliceOut     = Bytes + (UINTN)BestOff;
  *SliceSizeOut = (UINTN)BestSize;
  return RETURN_SUCCESS;
}

/**
  Inspect top-level MH_FILESET kernelcache segments and chained fixups command.
**/
STATIC
RETURN_STATUS
InspectFilesetLayout (IN CONST UINT8 *Base, IN UINTN Size, OUT FILESET_LAYOUT *Out)
{
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Off;
  UINT32        Idx;
  UINT32        SegIdx;
  BOOLEAN       HasText;
  BOOLEAN       HasTextExec;
  BOOLEAN       HasInfo;
  BOOLEAN       HasData;
  BOOLEAN       HasLinkedit;

  ZeroMem (Out, sizeof (FILESET_LAYOUT));
  Status = MachoValidateHeader (Base, Size, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (MachoReadLe32 (Base + 12U) != AC_MACHO_FILETYPE_FILESET) {
    return RETURN_UNSUPPORTED;
  }

  Out->LowestVm       = MAX_UINT64;
  Out->OrigNumCmds    = NumCmds;
  Out->OrigSizeOfCmds = SizeOfCmds;

  HasText     = FALSE;
  HasTextExec = FALSE;
  HasInfo     = FALSE;
  HasData     = FALSE;
  HasLinkedit = FALSE;
  SegIdx      = 0U;
  Off         = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr;
    UINT32       Cmd;
    UINT32       CmdSize;

    if ((SizeOfCmds - Off) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    CmdPtr  = Base + MACHO_HEADER_64_SIZE + Off;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Off))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_SEGMENT_64) {
      UINT64 VmAddr   = MachoReadLe64 (CmdPtr + 24U);
      UINT64 VmSize   = MachoReadLe64 (CmdPtr + 32U);
      UINT64 FileOff  = MachoReadLe64 (CmdPtr + 40U);
      UINT64 FileSize = MachoReadLe64 (CmdPtr + 48U);
      UINT32 NumSects = MachoReadLe32 (CmdPtr + 64U);

      if (!MachoIsSkippedSegment (CmdPtr) && (VmAddr < Out->LowestVm)) {
        Out->LowestVm = VmAddr;
      }

      if (FixedNameEq (CmdPtr + 8U, "__TEXT")) {
        HasText        = TRUE;
        Out->TextEndVm = VmAddr + VmSize;
      } else if (FixedNameEq (CmdPtr + 8U, "__TEXT_EXEC")) {
        HasTextExec         = TRUE;
        Out->TextExecVm     = VmAddr;
        Out->TextExecSize   = VmSize;
        Out->TextExecCmdOff = MACHO_HEADER_64_SIZE + Off;
      } else if (FixedNameEq (CmdPtr + 8U, "__PRELINK_INFO")) {
        UINT32 SIdx;

        HasInfo                = TRUE;
        Out->PrelinkInfoVm     = VmAddr;
        Out->PrelinkInfoSize   = VmSize;
        Out->PrelinkInfoCmdOff = MACHO_HEADER_64_SIZE + Off;
        for (SIdx = 0U; SIdx < NumSects; SIdx++) {
          UINT32 SOff = MACHO_HEADER_64_SIZE + Off + MACHO_SEGMENT_64_SIZE + (SIdx * MACHO_SECTION_64_SIZE);
          if (FixedNameEq (Base + SOff, "__info")) {
            Out->PrelinkInfoSectOff = SOff;
            break;
          }
        }
      } else if (FixedNameEq (CmdPtr + 8U, "__DATA")) {
        HasData           = TRUE;
        Out->DataVm       = VmAddr;
        Out->DataSize     = VmSize;
        Out->DataCmdOff   = MACHO_HEADER_64_SIZE + Off;
        Out->DataSegIndex = SegIdx;
      } else if (FixedNameEq (CmdPtr + 8U, "__LINKEDIT")) {
        HasLinkedit           = TRUE;
        Out->LinkeditVm       = VmAddr;
        Out->LinkeditSize     = VmSize;
        Out->LinkeditFileOff  = FileOff;
        Out->LinkeditFileSize = FileSize;
        Out->LinkeditCmdOff   = MACHO_HEADER_64_SIZE + Off;
      }

      SegIdx++;
    } else if (Cmd == MACHO_LC_DYLD_CHAINED_FIXUPS) {
      Out->ChainedCmdOff   = MACHO_HEADER_64_SIZE + Off;
      Out->ChainedDataOff  = MachoReadLe32 (CmdPtr + 8U);
      Out->ChainedDataSize = MachoReadLe32 (CmdPtr + 12U);
    }

    Off += CmdSize;
  }

  if (!HasText || !HasTextExec || !HasInfo || !HasData || !HasLinkedit || (Out->PrelinkInfoSectOff == 0U) ||
      (Out->ChainedCmdOff == 0U)) {
    return RETURN_UNSUPPORTED;
  }

  if ((Out->PrelinkInfoVm != (Out->TextExecVm + Out->TextExecSize)) ||
      (Out->LinkeditVm != (Out->DataVm + Out->DataSize))) {
    return RETURN_UNSUPPORTED;
  }

  return RETURN_SUCCESS;
}

/**
  Parse a kext binary's segments into exec (RO/RX) and data (RW) sizes.
**/
STATIC
RETURN_STATUS
MeasureKextFootprint (IN CONST UINT8 *Slice, IN UINTN SliceSize, OUT UINT64 *ExecBytesOut, OUT UINT64 *DataBytesOut)
{
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Off;
  UINT32        Idx;
  UINT64        ExecBytes;
  UINT64        DataBytes;

  Status = ValidateKextHeader (Slice, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  ExecBytes = 0ULL;
  DataBytes = 0ULL;
  Off       = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr = Slice + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd;
    UINT32       CmdSize;

    if ((SizeOfCmds - Off) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Off))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_SEGMENT_64) {
      UINT64 VmSize   = MachoReadLe64 (CmdPtr + 32U);
      UINT64 FileOff  = MachoReadLe64 (CmdPtr + 40U);
      UINT64 FileSize = MachoReadLe64 (CmdPtr + 48U);
      UINT32 InitProt = MachoReadLe32 (CmdPtr + 60U);

      if ((FileSize > VmSize) || (FileOff > (UINT64)SliceSize) || (FileSize > ((UINT64)SliceSize - FileOff))) {
        return RETURN_INVALID_PARAMETER;
      }

      if ((VmSize > 0ULL) && !FixedNameEq (CmdPtr + 8U, "__LINKEDIT") && !FixedNameEq (CmdPtr + 8U, "__PAGEZERO")) {
        UINT64 Aligned = AlignUp16K (VmSize);
        if ((InitProt & 2U) == 0U) {
          ExecBytes += Aligned;
        } else {
          DataBytes += Aligned;
        }
      }
    }

    Off += CmdSize;
  }

  *ExecBytesOut = ExecBytes;
  *DataBytesOut = DataBytes;
  return RETURN_SUCCESS;
}

/**
  Compute memory footprint and verify feasibility for injecting ARM64e kexts into BootKC.
**/
RETURN_STATUS
EFIAPI
AcMachoPlanKextInjection (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts,
                          IN UINT32 KextCount, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                          OUT AC_MACHO_KEXT_PLAN *PlanOut)
{
  FILESET_LAYOUT Layout;
  RETURN_STATUS  Status;
  UINT32         Idx;
  UINT64         TotalExec;
  UINT64         TotalData;
  UINT64         ExtraXmlBytes;
  UINT64         ExtraHeaderCmdBytes;
  UINT64         HeaderSlack;
  UINT64         ExtraDataPages;
  UINT64         NewChainedSize;
  UINT64         NewDataEnd;
  UINT64         NewInfoVm;
  UINT64         NewLinkVm;
  UINT32         ActiveCount;

  if ((SliceData == NULL) || (PlanOut == NULL) || ((KextCount > 0U) && (Kexts == NULL))) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (PlanOut, sizeof (AC_MACHO_KEXT_PLAN));

  Status = InspectFilesetLayout ((CONST UINT8 *)SliceData, SliceSize, &Layout);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  TotalExec           = 0ULL;
  TotalData           = 0ULL;
  ExtraXmlBytes       = 0ULL;
  ExtraHeaderCmdBytes = 0ULL;
  ActiveCount         = 0U;

  for (Idx = 0U; Idx < KextCount; Idx++) {
    CONST AC_MACHO_KEXT_INPUT *K = &Kexts[Idx];
    CHAR8                      BundleId[KEXT_MAX_BUNDLE_ID];

    if ((K->BundlePath == NULL) || (K->BundlePath[0] == '\0') || (K->PlistData == NULL) || (K->PlistSize == 0U)) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((KernelVersion != NULL) && !AcMachoKernelVersionInRange (KernelVersion, K->MinKernel, K->MaxKernel)) {
      continue;
    }

    if (ActiveCount >= KEXT_MAX_INJECTED) {
      return RETURN_BUFFER_TOO_SMALL;
    }

    if (!ExtractPlistStringByKey ((CONST CHAR8 *)K->PlistData, K->PlistSize, "CFBundleIdentifier", BundleId,
                                  sizeof (BundleId))) {
      return RETURN_INVALID_PARAMETER;
    }

    if ((K->MachoData != NULL) && (K->MachoSize > 0U)) {
      CONST UINT8 *KSlice;
      UINTN        KSliceSize;
      UINT64       KExec;
      UINT64       KData;
      UINTN        IdLen;
      UINTN        FseCmdSize;

      Status = SelectKextSlice (K->MachoData, K->MachoSize, &KSlice, &KSliceSize);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = MeasureKextFootprint (KSlice, KSliceSize, &KExec, &KData);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      TotalExec += KExec;
      TotalData += KData;

      IdLen      = KextStrLen (BundleId) + 1U;
      FseCmdSize = (MACHO_FILESET_ENTRY_CMD_SIZE + IdLen + 7U) & ~7U;
      ExtraHeaderCmdBytes += (UINT64)FseCmdSize;
    }

    ExtraXmlBytes += (UINT64)K->PlistSize + KEXT_XML_ENTRY_OVERHD;
    ActiveCount++;
  }

  if (ActiveCount == 0U) {
    PlanOut->NewPrelinkInfoSize = Layout.PrelinkInfoSize;
    PlanOut->NewLinkeditSize    = Layout.LinkeditSize;
    PlanOut->NewImageSize       = AlignUp16K ((Layout.LinkeditVm + Layout.LinkeditSize) - Layout.LowestVm);
    return RETURN_SUCCESS;
  }

  if (TotalExec > Layout.PrelinkInfoSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  HeaderSlack = (Layout.TextEndVm - Layout.LowestVm) - ((UINT64)MACHO_HEADER_64_SIZE + (UINT64)Layout.OrigSizeOfCmds);
  if (ExtraHeaderCmdBytes > HeaderSlack) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  ExtraDataPages = TotalData / AC_MACHO_PAGE_SIZE;
  NewChainedSize = (UINT64)Layout.ChainedDataSize + (ExtraDataPages * 2ULL) + 64ULL;

  PlanOut->ExtraExecBytes     = TotalExec;
  PlanOut->ExtraDataBytes     = TotalData;
  PlanOut->NewPrelinkInfoSize = AlignUp16K (Layout.PrelinkInfoSize + ExtraXmlBytes);
  PlanOut->NewLinkeditSize    = AlignUp16K (Layout.LinkeditFileSize + NewChainedSize);
  PlanOut->ActiveKextCount    = ActiveCount;

  NewDataEnd            = Layout.DataVm + Layout.DataSize + TotalData;
  NewInfoVm             = AlignUp16K (NewDataEnd);
  NewLinkVm             = AlignUp16K (NewInfoVm + PlanOut->NewPrelinkInfoSize);
  PlanOut->NewImageSize = AlignUp16K ((NewLinkVm + PlanOut->NewLinkeditSize) - Layout.LowestVm);
  return RETURN_SUCCESS;
}

/**
  Map a kext-local virtual address/offset to its relocated BootKC virtual address.
**/
STATIC
BOOLEAN
MapKextAddr (IN CONST KEXT_RECORD *Rec, IN UINT64 OrigAddr, OUT UINT64 *NewVmOut)
{
  UINT32 Idx;

  for (Idx = 0U; Idx < Rec->SegCount; Idx++) {
    CONST KEXT_SEG_MAP *Seg = &Rec->Segs[Idx];

    if ((OrigAddr >= Seg->OrigVm) && (OrigAddr < (Seg->OrigVm + Seg->OrigVmSize))) {
      *NewVmOut = Seg->NewVm + (OrigAddr - Seg->OrigVm);
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Look up a defined external symbol in a raw MH_KEXT_BUNDLE's LC_SYMTAB and return its relocated VA.
**/
STATIC
BOOLEAN
FindSymbolInKextRecord (IN CONST KEXT_RECORD *Rec, IN CONST CHAR8 *SymName, OUT UINT64 *VmOut)
{
  UINT32 NumCmds;
  UINT32 SizeOfCmds;
  UINT32 Off;
  UINT32 Idx;

  if (Rec->IsCodeless || (Rec->Slice == NULL)) {
    return FALSE;
  }

  if (RETURN_ERROR (ValidateKextHeader (Rec->Slice, Rec->SliceSize, &NumCmds, &SizeOfCmds))) {
    return FALSE;
  }

  Off = 0U;
  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = Rec->Slice + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((Cmd == MACHO_LC_SYMTAB) && (CmdSize >= 24U)) {
      UINT32 SymOff  = MachoReadLe32 (CmdPtr + 8U);
      UINT32 NSyms   = MachoReadLe32 (CmdPtr + 12U);
      UINT32 StrOff  = MachoReadLe32 (CmdPtr + 16U);
      UINT32 StrSize = MachoReadLe32 (CmdPtr + 20U);
      UINT32 SIdx;

      if ((SymOff > Rec->SliceSize) || ((UINT64)NSyms * KEXT_NLIST64_SIZE > (Rec->SliceSize - SymOff)) ||
          (StrOff > Rec->SliceSize) || (StrSize > (Rec->SliceSize - StrOff))) {
        return FALSE;
      }

      for (SIdx = 0U; SIdx < NSyms; SIdx++) {
        CONST UINT8 *Ent   = Rec->Slice + SymOff + ((UINTN)SIdx * KEXT_NLIST64_SIZE);
        UINT32       StrX  = MachoReadLe32 (Ent);
        UINT8        NType = Ent[4];
        UINT64       NVal  = MachoReadLe64 (Ent + 8U);

        if (((NType & KEXT_N_STAB) != 0U) || ((NType & KEXT_N_EXT) == 0U) || ((NType & KEXT_N_TYPE) != KEXT_N_SECT)) {
          continue;
        }

        if (StrX >= StrSize) {
          continue;
        }

        if (KextStrEq ((CONST CHAR8 *)(Rec->Slice + StrOff + StrX), SymName)) {
          return MapKextAddr (Rec, NVal, VmOut);
        }
      }

      return FALSE;
    }

    Off += CmdSize;
  }

  return FALSE;
}

/**
  Look up a defined external symbol in a single BootKC LC_FILESET_ENTRY sub-header.
**/
STATIC
BOOLEAN
FindSymbolInFilesetEntry (IN CONST UINT8 *Loaded, IN UINTN LoadedSize, IN UINT64 LowestVm, IN UINT64 LinkeditVm,
                          IN UINT64 LinkeditFileOff, IN UINT64 LinkeditSize, IN UINT64 EntryVm, IN CONST CHAR8 *SymName,
                          OUT UINT64 *VmOut)
{
  UINT64       HdrOff;
  CONST UINT8 *Mh;
  UINT32       NumCmds;
  UINT32       SizeOfCmds;
  UINT32       Off;
  UINT32       Idx;
  UINT64       LinkOffInBuf;

  if ((EntryVm < LowestVm) || ((EntryVm - LowestVm) + MACHO_HEADER_64_SIZE > LoadedSize)) {
    return FALSE;
  }

  HdrOff = EntryVm - LowestVm;
  Mh     = Loaded + (UINTN)HdrOff;
  if (MachoReadLe32 (Mh) != MACHO_MAGIC_64) {
    return FALSE;
  }

  NumCmds    = MachoReadLe32 (Mh + 16U);
  SizeOfCmds = MachoReadLe32 (Mh + 20U);
  if ((HdrOff + MACHO_HEADER_64_SIZE + SizeOfCmds) > LoadedSize) {
    return FALSE;
  }

  LinkOffInBuf = LinkeditVm - LowestVm;
  Off          = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = Mh + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || (CmdSize > (SizeOfCmds - Off))) {
      return FALSE;
    }

    if ((Cmd == MACHO_LC_SYMTAB) && (CmdSize >= 24U)) {
      UINT64 SymOff  = (UINT64)MachoReadLe32 (CmdPtr + 8U);
      UINT32 NSyms   = MachoReadLe32 (CmdPtr + 12U);
      UINT64 StrOff  = (UINT64)MachoReadLe32 (CmdPtr + 16U);
      UINT32 StrSize = MachoReadLe32 (CmdPtr + 20U);
      UINT64 SymRel;
      UINT64 StrRel;
      UINT32 SIdx;

      if ((SymOff < LinkeditFileOff) || (StrOff < LinkeditFileOff)) {
        return FALSE;
      }

      SymRel = SymOff - LinkeditFileOff;
      StrRel = StrOff - LinkeditFileOff;
      if ((SymRel > LinkeditSize) || (((UINT64)NSyms * KEXT_NLIST64_SIZE) > (LinkeditSize - SymRel)) ||
          (StrRel > LinkeditSize) || ((UINT64)StrSize > (LinkeditSize - StrRel))) {
        return FALSE;
      }

      {
        CONST UINT8 *SymBase = Loaded + (UINTN)(LinkOffInBuf + SymRel);
        CONST CHAR8 *StrBase = (CONST CHAR8 *)(Loaded + (UINTN)(LinkOffInBuf + StrRel));
        CHAR8        C0      = SymName[0];
        CHAR8        C1      = (C0 != '\0') ? SymName[1] : '\0';

        for (SIdx = 0U; SIdx < NSyms; SIdx++) {
          CONST UINT8 *Ent   = SymBase + ((UINTN)SIdx * KEXT_NLIST64_SIZE);
          UINT32       StrX  = MachoReadLe32 (Ent);
          UINT8        NType = Ent[4];
          CONST CHAR8 *Cand;

          if (((NType & KEXT_N_STAB) != 0U) || ((NType & KEXT_N_EXT) == 0U) || ((NType & KEXT_N_TYPE) != KEXT_N_SECT)) {
            continue;
          }

          if (StrX >= StrSize) {
            continue;
          }

          Cand = StrBase + StrX;
          if ((Cand[0] != C0) || ((C0 != '\0') && (Cand[1] != C1))) {
            continue;
          }

          if (KextStrEq (Cand, SymName)) {
            *VmOut = MachoReadLe64 (Ent + 8U);
            return TRUE;
          }
        }
      }

      return FALSE;
    }

    Off += CmdSize;
  }

  return FALSE;
}

/**
  Resolve an imported symbol against previously-injected kexts, declared OSBundleLibraries,
  com.apple.kernel, and (as fallback) all BootKC fileset entries.
**/
STATIC
BOOLEAN
ResolveImportSymbol (IN CONST UINT8 *Loaded, IN UINTN LoadedSize, IN CONST FILESET_LAYOUT *Layout,
                     IN UINT64 RelocLinkVm, IN UINT64 RelocLinkSize, IN CONST KEXT_RECORD *Injected,
                     IN UINT32 InjectedCount, IN CONST CHAR8 Libs[KEXT_MAX_LIBRARIES][KEXT_MAX_BUNDLE_ID],
                     IN UINT32 LibCount, IN CONST CHAR8 *SymName, OUT UINT64 *VmOut)
{
  UINT32 Idx;
  UINT32 Pass;

  /* 1. Previously injected kexts (supports kext-to-kext dependencies). */
  for (Idx = 0U; Idx < InjectedCount; Idx++) {
    if (FindSymbolInKextRecord (&Injected[Idx], SymName, VmOut)) {
      return TRUE;
    }
  }

  /*
   * 2. BootKC fileset entries:
   *    Pass 0: com.apple.kernel and explicitly declared OSBundleLibraries.
   *    Pass 1: Fallback across all remaining BootKC fileset entries (KPI re-exports).
   */
  for (Pass = 0U; Pass < 2U; Pass++) {
    UINT32 Off = 0U;

    for (Idx = 0U; Idx < Layout->OrigNumCmds; Idx++) {
      CONST UINT8 *CmdPtr  = Loaded + MACHO_HEADER_64_SIZE + Off;
      UINT32       Cmd     = MachoReadLe32 (CmdPtr);
      UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

      if (Cmd == MACHO_LC_FILESET_ENTRY) {
        UINT64       EntryVm    = MachoReadLe64 (CmdPtr + 8U);
        UINT32       EntryIdOff = MachoReadLe32 (CmdPtr + 24U);
        CONST CHAR8 *EntryId    = (CONST CHAR8 *)(CmdPtr + EntryIdOff);
        BOOLEAN      IsPriority;
        UINT32       LIdx;

        IsPriority = KextStrEq (EntryId, "com.apple.kernel");
        if (!IsPriority) {
          for (LIdx = 0U; LIdx < LibCount; LIdx++) {
            if (KextStrEq (EntryId, Libs[LIdx])) {
              IsPriority = TRUE;
              break;
            }
          }
        }

        if (((Pass == 0U) && IsPriority) || ((Pass == 1U) && !IsPriority)) {
          if (FindSymbolInFilesetEntry (Loaded, LoadedSize, Layout->LowestVm, RelocLinkVm, Layout->LinkeditFileOff,
                                        RelocLinkSize, EntryVm, SymName, VmOut)) {
            return TRUE;
          }
        }
      }

      Off += CmdSize;
    }
  }

  return FALSE;
}

/**
  Update top-level __LINKEDIT and shift every pre-existing LC_FILESET_ENTRY
  sub-segment located inside __LINKEDIT (such as __LINKINFO and __LINKEDIT)
  by LinkDelta while keeping fileoff unchanged.
**/
STATIC
VOID
UpdateFilesetLinkeditCommands (IN OUT UINT8 *Loaded, IN UINTN LoadedSize, IN CONST FILESET_LAYOUT *Layout,
                               IN UINT64 NewLinkVm, IN UINT64 NewLinkSize)
{
  UINT64 LinkDelta;
  UINT64 OldLinkEnd;
  UINT32 Off;
  UINT32 Idx;

  LinkDelta  = NewLinkVm - Layout->LinkeditVm;
  OldLinkEnd = Layout->LinkeditVm + Layout->LinkeditSize;

  /* Update top-level __LINKEDIT command. */
  MachoWriteLe64 (Loaded + Layout->LinkeditCmdOff + 24U, NewLinkVm);
  MachoWriteLe64 (Loaded + Layout->LinkeditCmdOff + 32U, NewLinkSize);
  MachoWriteLe64 (Loaded + Layout->LinkeditCmdOff + 48U, NewLinkSize);

  /* Shift every pre-existing fileset entry's segments that live inside __LINKEDIT. */
  Off = 0U;
  for (Idx = 0U; Idx < Layout->OrigNumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = Loaded + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if (Cmd == MACHO_LC_FILESET_ENTRY) {
      UINT64 EntryVm = MachoReadLe64 (CmdPtr + 8U);

      if ((EntryVm >= Layout->LowestVm) && ((EntryVm - Layout->LowestVm) + MACHO_HEADER_64_SIZE <= LoadedSize)) {
        UINT8 *SubMh      = Loaded + (UINTN)(EntryVm - Layout->LowestVm);
        UINT32 SubNumCmds = MachoReadLe32 (SubMh + 16U);
        UINT32 SubOff     = 0U;
        UINT32 SIdx;

        for (SIdx = 0U; SIdx < SubNumCmds; SIdx++) {
          UINT8 *SubCmd  = SubMh + MACHO_HEADER_64_SIZE + SubOff;
          UINT32 SubType = MachoReadLe32 (SubCmd);
          UINT32 SubSz   = MachoReadLe32 (SubCmd + 4U);

          if ((SubType == MACHO_LC_SEGMENT_64) && (SubSz >= MACHO_SEGMENT_64_SIZE)) {
            UINT64 SubVm = MachoReadLe64 (SubCmd + 24U);

            if ((SubVm >= Layout->LinkeditVm) && (SubVm < OldLinkEnd)) {
              UINT32 NSects = MachoReadLe32 (SubCmd + 64U);
              UINT32 SecIdx;

              MachoWriteLe64 (SubCmd + 24U, SubVm + LinkDelta);
              for (SecIdx = 0U; SecIdx < NSects; SecIdx++) {
                UINT8 *SecPtr = SubCmd + MACHO_SEGMENT_64_SIZE + ((UINTN)SecIdx * MACHO_SECTION_64_SIZE);
                UINT64 SecVm  = MachoReadLe64 (SecPtr + 32U);

                if ((SecVm >= Layout->LinkeditVm) && (SecVm < OldLinkEnd)) {
                  MachoWriteLe64 (SecPtr + 32U, SecVm + LinkDelta);
                }
              }
            }
          }

          SubOff += SubSz;
        }
      }
    }

    Off += CmdSize;
  }
}

/**
  Expose the injected kext RO/RX region [ExtraExecVm, ExtraExecVm + ExtraExecSize)
  to XNU's arm_vm_prot_init by repurposing an empty placeholder segment in
  com.apple.kernel as __PPLTRAMP (mapped RX with AP_RONA, XN=0 permanently).
**/
STATIC
VOID
MapExtraExecInKernelHeader (IN OUT UINT8 *Loaded, IN UINTN LoadedSize, IN CONST FILESET_LAYOUT *Layout,
                            IN UINT64 ExtraExecVm, IN UINT64 ExtraExecSize)
{
  UINT32 Off;
  UINT32 Idx;

  if (ExtraExecSize == 0ULL) {
    return;
  }

  Off = 0U;
  for (Idx = 0U; Idx < Layout->OrigNumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = Loaded + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if (Cmd == MACHO_LC_FILESET_ENTRY) {
      UINT64       EntryVm = MachoReadLe64 (CmdPtr + 8U);
      UINT32       NameOff = MachoReadLe32 (CmdPtr + 24U);
      CONST CHAR8 *EntryId;

      if ((NameOff < CmdSize) && (EntryVm >= Layout->LowestVm) &&
          ((EntryVm - Layout->LowestVm) + MACHO_HEADER_64_SIZE <= LoadedSize)) {
        EntryId = (CONST CHAR8 *)(CmdPtr + NameOff);
        if (KextStrEq (EntryId, "com.apple.kernel")) {
          UINT8 *SubMh      = Loaded + (UINTN)(EntryVm - Layout->LowestVm);
          UINT32 SubNumCmds = MachoReadLe32 (SubMh + 16U);
          UINT32 SubOff     = 0U;
          UINT32 SIdx;
          UINT8 *TargetCmd = NULL;

          for (SIdx = 0U; SIdx < SubNumCmds; SIdx++) {
            UINT8 *SubCmd  = SubMh + MACHO_HEADER_64_SIZE + SubOff;
            UINT32 SubType = MachoReadLe32 (SubCmd);
            UINT32 SubSz   = MachoReadLe32 (SubCmd + 4U);

            if ((SubType == MACHO_LC_SEGMENT_64) && (SubSz >= MACHO_SEGMENT_64_SIZE)) {
              UINT64 SegVmSz = MachoReadLe64 (SubCmd + 32U);

              if (FixedNameEq (SubCmd + 8U, "__PPLTRAMP") && (SegVmSz == 0ULL)) {
                TargetCmd = SubCmd;
                break;
              }

              if ((TargetCmd == NULL) && (SegVmSz == 0ULL) &&
                  (FixedNameEq (SubCmd + 8U, "__PLK_LLVM_COV") || FixedNameEq (SubCmd + 8U, "__PLK_LINKEDIT") ||
                   FixedNameEq (SubCmd + 8U, "__CTF"))) {
                TargetCmd = SubCmd;
              }
            }

            SubOff += SubSz;
          }

          if (TargetCmd != NULL) {
            UINT32 NSects = MachoReadLe32 (TargetCmd + 64U);
            UINT32 SecIdx;

            ZeroMem (TargetCmd + 8U, 16U);
            CopyMem (TargetCmd + 8U, "__PPLTRAMP", 10U);
            MachoWriteLe64 (TargetCmd + 24U, ExtraExecVm);
            MachoWriteLe64 (TargetCmd + 32U, ExtraExecSize);
            MachoWriteLe64 (TargetCmd + 40U, ExtraExecVm - Layout->LowestVm);
            MachoWriteLe64 (TargetCmd + 48U, ExtraExecSize);
            MachoWriteLe32 (TargetCmd + 56U, 5U);
            MachoWriteLe32 (TargetCmd + 60U, 5U);

            for (SecIdx = 0U; SecIdx < NSects; SecIdx++) {
              UINT8 *SecPtr = TargetCmd + MACHO_SEGMENT_64_SIZE + (SecIdx * MACHO_SECTION_64_SIZE);

              ZeroMem (SecPtr + 16U, 16U);
              CopyMem (SecPtr + 16U, "__PPLTRAMP", 10U);
              MachoWriteLe64 (SecPtr + 32U, ExtraExecVm);
              MachoWriteLe64 (SecPtr + 40U, 0ULL);
              MachoWriteLe32 (SecPtr + 48U, (UINT32)(ExtraExecVm - Layout->LowestVm));
            }
          }

          break;
        }
      }
    }

    Off += CmdSize;
  }
}

/**
  Rewrite cross-segment ADRP and B/BL instructions in an injected kext's executable segments.
**/
STATIC
RETURN_STATUS
RelocateKextCode (IN OUT UINT8 *Loaded, IN UINT64 LowestVm, IN CONST KEXT_RECORD *Rec)
{
  UINT32 SIdx;

  for (SIdx = 0U; SIdx < Rec->SegCount; SIdx++) {
    CONST KEXT_SEG_MAP *Seg = &Rec->Segs[SIdx];
    UINT64              Off;
    UINT8              *CodeBase;

    if (((Seg->InitProt & 4U) == 0U) || (Seg->FileSize < 4ULL)) {
      continue;
    }

    CodeBase = Loaded + (UINTN)(Seg->NewVm - LowestVm);

    for (Off = 0ULL; (Off + 4ULL) <= Seg->FileSize; Off += 4ULL) {
      UINT32 Insn  = MachoReadLe32 (CodeBase + (UINTN)Off);
      UINT64 OldPc = Seg->OrigVm + Off;
      UINT64 NewPc = Seg->NewVm + Off;

      if ((Insn & 0x9F000000U) == 0x90000000U) {
        /* ADRP Xd, imm21 (4 KiB page delta) */
        UINT32 ImmLo = (Insn >> 29) & 0x3U;
        UINT32 ImmHi = (Insn >> 5) & 0x7FFFFU;
        INT64  Imm21 = (INT64)((ImmHi << 2) | ImmLo);
        UINT64 OldTargetPage;
        UINT64 NewTargetPage;
        INT64  NewDeltaPages;

        if ((Imm21 & (1LL << 20)) != 0LL) {
          Imm21 -= (1LL << 21);
        }

        OldTargetPage = (OldPc & ~0xFFFULL) + ((UINT64)Imm21 << 12);
        if (!MapKextAddr (Rec, OldTargetPage, &NewTargetPage)) {
          continue;
        }

        NewTargetPage &= ~0xFFFULL;
        NewDeltaPages = ((INT64)NewTargetPage - (INT64)(NewPc & ~0xFFFULL)) >> 12;
        if ((NewDeltaPages < -(1LL << 20)) || (NewDeltaPages >= (1LL << 20))) {
          return RETURN_INVALID_PARAMETER;
        }

        Insn = (Insn & 0x9F00001FU) | ((((UINT32)NewDeltaPages) & 0x3U) << 29) |
               (((((UINT32)NewDeltaPages) >> 2) & 0x7FFFFU) << 5);
        MachoWriteLe32 (CodeBase + (UINTN)Off, Insn);
      } else if ((Insn & 0x7C000000U) == 0x14000000U) {
        /* B / BL imm26 (4-byte word delta) */
        INT64  Imm26 = (INT64)(Insn & 0x03FFFFFFU);
        UINT64 OldTarget;
        UINT64 NewTarget;
        INT64  NewDeltaWords;

        if ((Imm26 & (1LL << 25)) != 0LL) {
          Imm26 -= (1LL << 26);
        }

        OldTarget = OldPc + ((UINT64)Imm26 << 2);
        if ((OldTarget >= Seg->OrigVm) && (OldTarget < (Seg->OrigVm + Seg->MappedSize))) {
          continue;
        }

        if (!MapKextAddr (Rec, OldTarget, &NewTarget)) {
          continue;
        }

        NewDeltaWords = ((INT64)NewTarget - (INT64)NewPc) >> 2;
        if ((NewDeltaWords < -(1LL << 25)) || (NewDeltaWords >= (1LL << 25))) {
          return RETURN_INVALID_PARAMETER;
        }

        Insn = (Insn & 0xFC000000U) | (((UINT32)NewDeltaWords) & 0x03FFFFFFU);
        MachoWriteLe32 (CodeBase + (UINTN)Off, Insn);
      }
    }
  }

  return RETURN_SUCCESS;
}

/**
  Decode an import name and optional addend from a kext's LC_DYLD_CHAINED_FIXUPS import table.
**/
STATIC
BOOLEAN
DecodeKextImport (IN CONST UINT8 *CfBase, IN UINT32 CfSize, IN UINT32 ImportsOff, IN UINT32 SymsOff,
                  IN UINT32 ImportsCount, IN UINT32 ImportsFmt, IN UINT32 Ordinal, OUT CONST CHAR8 **NameOut,
                  OUT INT64 *AddendOut, OUT BOOLEAN *WeakOut)
{
  UINT32 NameOff;

  *AddendOut = 0LL;
  *WeakOut   = FALSE;

  if (Ordinal >= ImportsCount) {
    return FALSE;
  }

  if (ImportsFmt == KEXT_CHAINED_IMPORT) {
    UINT32 Pos = ImportsOff + (Ordinal * 4U);
    UINT32 Val;

    if ((Pos + 4U) > CfSize) {
      return FALSE;
    }

    Val      = MachoReadLe32 (CfBase + Pos);
    *WeakOut = (((Val >> 8) & 1U) != 0U);
    NameOff  = Val >> 9;
  } else if (ImportsFmt == KEXT_CHAINED_ADDEND) {
    UINT32 Pos = ImportsOff + (Ordinal * 8U);
    UINT32 Val;

    if ((Pos + 8U) > CfSize) {
      return FALSE;
    }

    Val        = MachoReadLe32 (CfBase + Pos);
    *WeakOut   = (((Val >> 8) & 1U) != 0U);
    NameOff    = Val >> 9;
    *AddendOut = (INT64)(INT32)MachoReadLe32 (CfBase + Pos + 4U);
  } else if (ImportsFmt == KEXT_CHAINED_ADDEND64) {
    UINT32 Pos = ImportsOff + (Ordinal * 16U);
    UINT64 Val;

    if ((Pos + 16U) > CfSize) {
      return FALSE;
    }

    Val        = MachoReadLe64 (CfBase + Pos);
    *WeakOut   = (((Val >> 16) & 1ULL) != 0ULL);
    NameOff    = (UINT32)(Val >> 32);
    *AddendOut = (INT64)MachoReadLe64 (CfBase + Pos + 8U);
  } else {
    return FALSE;
  }

  if ((SymsOff >= CfSize) || (NameOff >= (CfSize - SymsOff))) {
    return FALSE;
  }

  *NameOut = (CONST CHAR8 *)(CfBase + SymsOff + NameOff);
  return TRUE;
}

/**
  Convert a kext's DYLD_CHAINED_PTR_ARM64E_KERNEL (fmt 7, 4 KiB pages) chained fixups into
  DYLD_CHAINED_PTR_64_KERNEL_CACHE (fmt 8, 16 KiB pages) inside BootKC's expanded __DATA.
**/
STATIC
RETURN_STATUS
ConvertKextChainedFixups (IN OUT UINT8 *Loaded, IN UINTN LoadedSize, IN CONST FILESET_LAYOUT *Layout,
                          IN UINT64 RelocLinkVm, IN UINT64 RelocLinkSize, IN CONST KEXT_RECORD *Injected,
                          IN UINT32 InjectedCount, IN CONST KEXT_RECORD *Rec,
                          IN CONST CHAR8 Libs[KEXT_MAX_LIBRARIES][KEXT_MAX_BUNDLE_ID], IN UINT32 LibCount,
                          IN OUT UINT16 *ExtraPageStarts, IN OUT INT32 *PrevOffInPage, IN UINT64 ExtraDataPages)
{
  UINT32       NumCmds;
  UINT32       SizeOfCmds;
  UINT32       Off;
  UINT32       Idx;
  UINT32       CfOff;
  UINT32       CfSize;
  CONST UINT8 *CfBase;
  UINT32       StartsOff;
  UINT32       ImportsOff;
  UINT32       SymsOff;
  UINT32       ImportsCount;
  UINT32       ImportsFmt;
  UINT32       SegCount;
  UINT32       SegIdx;
  UINT64       OrigDataEnd;

  if (RETURN_ERROR (ValidateKextHeader (Rec->Slice, Rec->SliceSize, &NumCmds, &SizeOfCmds))) {
    return RETURN_INVALID_PARAMETER;
  }

  CfOff  = 0U;
  CfSize = 0U;
  Off    = 0U;
  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CONST UINT8 *CmdPtr  = Rec->Slice + MACHO_HEADER_64_SIZE + Off;
    UINT32       Cmd     = MachoReadLe32 (CmdPtr);
    UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((Cmd == MACHO_LC_DYLD_CHAINED_FIXUPS) && (CmdSize >= MACHO_LINKEDIT_DATA_CMD_SIZE)) {
      CfOff  = MachoReadLe32 (CmdPtr + 8U);
      CfSize = MachoReadLe32 (CmdPtr + 12U);
      break;
    }

    Off += CmdSize;
  }

  if ((CfOff == 0U) || (CfSize == 0U)) {
    return RETURN_SUCCESS;
  }

  if ((CfOff > Rec->SliceSize) || (CfSize > (Rec->SliceSize - CfOff)) || (CfSize < MACHO_CHAINED_HDR_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  CfBase       = Rec->Slice + CfOff;
  StartsOff    = MachoReadLe32 (CfBase + 4U);
  ImportsOff   = MachoReadLe32 (CfBase + 8U);
  SymsOff      = MachoReadLe32 (CfBase + 12U);
  ImportsCount = MachoReadLe32 (CfBase + 16U);
  ImportsFmt   = MachoReadLe32 (CfBase + 20U);

  if ((StartsOff == 0U) || ((StartsOff + 4U) > CfSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  SegCount    = MachoReadLe32 (CfBase + StartsOff);
  OrigDataEnd = Layout->DataVm + Layout->DataSize;

  for (SegIdx = 0U; SegIdx < SegCount; SegIdx++) {
    UINT32       SegInfoRel;
    UINT32       SegInfoAbs;
    UINT16       PageSize;
    UINT16       PtrFmt;
    UINT64       SegFileOff;
    UINT16       PageCount;
    UINT16       PIdx;
    CONST UINT8 *SegInfo;

    if ((StartsOff + 4U + ((SegIdx + 1U) * 4U)) > CfSize) {
      return RETURN_INVALID_PARAMETER;
    }

    SegInfoRel = MachoReadLe32 (CfBase + StartsOff + 4U + (SegIdx * 4U));
    if (SegInfoRel == 0U) {
      continue;
    }

    SegInfoAbs = StartsOff + SegInfoRel;
    if ((SegInfoAbs + MACHO_CHAINED_SEG_MIN_SIZE) > CfSize) {
      return RETURN_INVALID_PARAMETER;
    }

    SegInfo    = CfBase + SegInfoAbs;
    PageSize   = MachoReadLe16 (SegInfo + 4U);
    PtrFmt     = MachoReadLe16 (SegInfo + 6U);
    SegFileOff = MachoReadLe64 (SegInfo + 8U);
    PageCount  = MachoReadLe16 (SegInfo + 20U);

    if ((PageSize == 0U) || ((PtrFmt != AC_MACHO_CHAINED_PTR_ARM64E_KERNEL) && (PtrFmt != 6U))) {
      return RETURN_UNSUPPORTED;
    }

    if ((SegInfoAbs + 22U + ((UINT32)PageCount * 2U)) > CfSize) {
      return RETURN_INVALID_PARAMETER;
    }

    /*
      Locate matching KEXT_SEG_MAP by dyld_chained_starts_in_segment.segment_offset.
      Per mach-o/fixup-chains.h, segment_offset is the segment's VM offset from the
      image base (OrigVm - BaseVm), which diverges from FileOff whenever an earlier
      segment has zero-filled .bss (vmsize > filesize). Fall back to FileOff only if
      no VM offset matches.
    */
    {
      CONST KEXT_SEG_MAP *TargetSeg = NULL;
      UINT64              BaseVm    = MAX_UINT64;
      UINT32              MIdx;

      for (MIdx = 0U; MIdx < Rec->SegCount; MIdx++) {
        if (Rec->Segs[MIdx].OrigVm < BaseVm) {
          BaseVm = Rec->Segs[MIdx].OrigVm;
        }
      }

      if (BaseVm != MAX_UINT64) {
        for (MIdx = 0U; MIdx < Rec->SegCount; MIdx++) {
          if ((Rec->Segs[MIdx].OrigVm - BaseVm) == SegFileOff) {
            TargetSeg = &Rec->Segs[MIdx];
            break;
          }
        }
      }

      if (TargetSeg == NULL) {
        for (MIdx = 0U; MIdx < Rec->SegCount; MIdx++) {
          if (Rec->Segs[MIdx].FileOff == SegFileOff) {
            TargetSeg = &Rec->Segs[MIdx];
            break;
          }
        }
      }

      if (TargetSeg == NULL) {
        return RETURN_INVALID_PARAMETER;
      }

      for (PIdx = 0U; PIdx < PageCount; PIdx++) {
        UINT16 StartOff = MachoReadLe16 (SegInfo + 22U + ((UINTN)PIdx * 2U));
        UINT64 CursorInSeg;

        if (StartOff == KEXT_PAGE_START_NONE) {
          continue;
        }

        CursorInSeg = ((UINT64)PIdx * (UINT64)PageSize) + (UINT64)StartOff;

        for (;;) {
          UINT64 SlotVm;
          UINT8 *SlotPtr;
          UINT64 Raw;
          UINT64 Auth;
          UINT64 Bind;
          UINT64 KextNext;
          UINT64 Key;
          UINT64 AddrDiv;
          UINT64 Diversity;
          UINT64 TargetVm;
          UINT64 KcOff;
          UINT64 NewFixup;
          UINT64 BootPageIdx;
          UINT32 OffIn16K;

          if ((CursorInSeg + 8ULL) > TargetSeg->MappedSize) {
            return RETURN_INVALID_PARAMETER;
          }

          SlotVm = TargetSeg->NewVm + CursorInSeg;
          if ((SlotVm < OrigDataEnd) || ((SlotVm - OrigDataEnd) >= (ExtraDataPages * AC_MACHO_PAGE_SIZE))) {
            return RETURN_INVALID_PARAMETER;
          }

          SlotPtr  = Loaded + (UINTN)(SlotVm - Layout->LowestVm);
          Raw      = MachoReadLe64 (SlotPtr);
          Auth     = (Raw >> 63) & 1ULL;
          Bind     = (Raw >> 62) & 1ULL;
          KextNext = (Raw >> 51) & 0x7FFULL;

          if (Auth != 0ULL) {
            Key       = (Raw >> 49) & 0x3ULL;
            AddrDiv   = (Raw >> 48) & 0x1ULL;
            Diversity = (Raw >> 32) & 0xFFFFULL;
          } else {
            Key       = 0ULL;
            AddrDiv   = 0ULL;
            Diversity = 0ULL;
          }

          TargetVm = 0ULL;
          if (Bind != 0ULL) {
            UINT32       Ordinal = (UINT32)(Raw & 0xFFFFULL);
            CONST CHAR8 *SymName = NULL;
            INT64        ImpAdd  = 0LL;
            BOOLEAN      IsWeak  = FALSE;

            if (!DecodeKextImport (CfBase, CfSize, ImportsOff, SymsOff, ImportsCount, ImportsFmt, Ordinal, &SymName,
                                   &ImpAdd, &IsWeak)) {
              return RETURN_INVALID_PARAMETER;
            }

            if (!ResolveImportSymbol (Loaded, LoadedSize, Layout, RelocLinkVm, RelocLinkSize, Injected, InjectedCount,
                                      Libs, LibCount, SymName, &TargetVm)) {
              if (!IsWeak) {
                return RETURN_NOT_FOUND;
              }

              TargetVm = 0ULL;
            } else if (Auth == 0ULL) {
              INT64 InlineAdd = (INT64)((Raw >> 32) & 0x7FFFFULL);
              if ((InlineAdd & (1LL << 18)) != 0LL) {
                InlineAdd -= (1LL << 19);
              }

              TargetVm = (UINT64)((INT64)TargetVm + InlineAdd + ImpAdd);
            }
          } else {
            UINT64 KextOff = (Auth != 0ULL) ? (Raw & 0xFFFFFFFFULL) : (Raw & 0x7FFFFFFFFFFULL);

            if (!MapKextAddr (Rec, KextOff, &TargetVm)) {
              return RETURN_INVALID_PARAMETER;
            }
          }

          if (TargetVm == 0ULL) {
            /* Weak unresolved import: write literal NULL and do not chain. */
            MachoWriteLe64 (SlotPtr, 0ULL);
          } else {
            if ((TargetVm < Layout->LowestVm) || ((TargetVm - Layout->LowestVm) >= KEXT_KC_TARGET_LIMIT)) {
              return RETURN_INVALID_PARAMETER;
            }

            KcOff    = TargetVm - Layout->LowestVm;
            NewFixup = (KcOff & 0x3FFFFFFFULL) | (Diversity << 32) | (AddrDiv << 48) | (Key << 49) | (Auth << 63);
            MachoWriteLe64 (SlotPtr, NewFixup);

            BootPageIdx = (SlotVm - OrigDataEnd) / AC_MACHO_PAGE_SIZE;
            OffIn16K    = (UINT32)((SlotVm - OrigDataEnd) & (AC_MACHO_PAGE_SIZE - 1ULL));

            if (PrevOffInPage[BootPageIdx] < 0) {
              ExtraPageStarts[BootPageIdx] = (UINT16)OffIn16K;
            } else {
              UINT32 PrevOff = (UINT32)PrevOffInPage[BootPageIdx];
              UINT32 Delta4;
              UINT8 *PrevPtr;
              UINT64 PrevVal;

              if ((OffIn16K <= PrevOff) || (((OffIn16K - PrevOff) & 3U) != 0U)) {
                return RETURN_INVALID_PARAMETER;
              }

              Delta4 = (OffIn16K - PrevOff) >> 2;
              PrevPtr =
                Loaded + (UINTN)((OrigDataEnd + (BootPageIdx * AC_MACHO_PAGE_SIZE) + PrevOff) - Layout->LowestVm);
              PrevVal = MachoReadLe64 (PrevPtr);
              MachoWriteLe64 (PrevPtr, PrevVal | (((UINT64)Delta4 & 0xFFFULL) << 51));
            }

            PrevOffInPage[BootPageIdx] = (INT32)OffIn16K;
          }

          if (KextNext == 0ULL) {
            break;
          }

          CursorInSeg += (KextNext * 4ULL);
        }
      }
    }
  }

  return RETURN_SUCCESS;
}

/**
  Update an injected kext's in-memory Mach-O header with final BootKC virtual addresses and
  neutralize its unmapped LC_SYMTAB / __LINKEDIT so XNU adjusts it cleanly.
**/
STATIC
VOID
PatchInMemoryKextHeader (IN OUT UINT8 *Loaded, IN UINT64 LowestVm, IN CONST KEXT_RECORD *Rec)
{
  UINT8 *Kmh;
  UINT32 NumCmds;
  UINT32 Off;
  UINT32 Idx;

  Kmh     = Loaded + (UINTN)(Rec->HeaderVm - LowestVm);
  NumCmds = MachoReadLe32 (Kmh + 16U);
  MachoWriteLe32 (Kmh + 24U, MachoReadLe32 (Kmh + 24U) | 0x80000000U);
  Off = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    UINT8 *CmdPtr  = Kmh + MACHO_HEADER_64_SIZE + Off;
    UINT32 Cmd     = MachoReadLe32 (CmdPtr);
    UINT32 CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if (Cmd == MACHO_LC_SEGMENT_64) {
      if (FixedNameEq (CmdPtr + 8U, "__LINKEDIT")) {
        MachoWriteLe64 (CmdPtr + 24U, 0ULL);
        MachoWriteLe64 (CmdPtr + 32U, 0ULL);
        MachoWriteLe64 (CmdPtr + 40U, 0ULL);
        MachoWriteLe64 (CmdPtr + 48U, 0ULL);
      } else {
        UINT32 MIdx;

        for (MIdx = 0U; MIdx < Rec->SegCount; MIdx++) {
          if (Rec->Segs[MIdx].OrigCmdOff == (MACHO_HEADER_64_SIZE + Off)) {
            CONST KEXT_SEG_MAP *Seg      = &Rec->Segs[MIdx];
            UINT32              NumSects = MachoReadLe32 (CmdPtr + 64U);
            UINT32              SIdx;

            MachoWriteLe64 (CmdPtr + 24U, Seg->NewVm);
            MachoWriteLe64 (CmdPtr + 32U, Seg->MappedSize);
            MachoWriteLe64 (CmdPtr + 40U, Seg->NewVm - LowestVm);

            for (SIdx = 0U; SIdx < NumSects; SIdx++) {
              UINT8 *SecPtr     = CmdPtr + MACHO_SEGMENT_64_SIZE + ((UINTN)SIdx * MACHO_SECTION_64_SIZE);
              UINT64 OrigSecVm  = MachoReadLe64 (SecPtr + 32U);
              UINT64 NewSecVm   = Seg->NewVm + (OrigSecVm - Seg->OrigVm);
              UINT32 OrigSecOff = MachoReadLe32 (SecPtr + 48U);

              MachoWriteLe64 (SecPtr + 32U, NewSecVm);
              if (OrigSecOff != 0U) {
                MachoWriteLe32 (SecPtr + 48U, (UINT32)(NewSecVm - LowestVm));
              }
            }

            break;
          }
        }
      }
    } else if (Cmd == MACHO_LC_SYMTAB) {
      MachoWriteLe32 (CmdPtr + 8U, 0U);
      MachoWriteLe32 (CmdPtr + 12U, 0U);
      MachoWriteLe32 (CmdPtr + 16U, 0U);
      MachoWriteLe32 (CmdPtr + 20U, 0U);
    }

    Off += CmdSize;
  }
}

/**
  Rebuild BootKC's LC_DYLD_CHAINED_FIXUPS table at the end of relocated __LINKEDIT,
  appending ExtraPageStarts to the __DATA segment's page_start[] array.
**/
STATIC
RETURN_STATUS
RebuildChainedFixups (IN OUT UINT8 *Loaded, IN CONST FILESET_LAYOUT *Layout, IN UINT64 NewLinkVm, IN UINT64 NewLinkSize,
                      IN CONST UINT16 *ExtraPageStarts, IN UINT64 ExtraDataPages)
{
  CONST UINT8 *OrigCf;
  UINT8       *NewCf;
  UINT64       LinkBaseOff;
  UINT32       OrigStartsOff;
  UINT32       SegCount;
  UINT32       SegIdx;
  UINT32       WriteOff;
  UINT32       NewStartsOff;
  UINT32       NewCfSize;

  if ((Layout->ChainedDataOff < Layout->LinkeditFileOff) ||
      ((Layout->ChainedDataOff - Layout->LinkeditFileOff) + Layout->ChainedDataSize > Layout->LinkeditFileSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  LinkBaseOff   = NewLinkVm - Layout->LowestVm;
  OrigCf        = Loaded + (UINTN)(LinkBaseOff + (Layout->ChainedDataOff - Layout->LinkeditFileOff));
  NewCf         = Loaded + (UINTN)(LinkBaseOff + Layout->LinkeditFileSize);
  OrigStartsOff = MachoReadLe32 (OrigCf + 4U);
  if ((OrigStartsOff == 0U) || ((OrigStartsOff + 4U) > Layout->ChainedDataSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  SegCount     = MachoReadLe32 (OrigCf + OrigStartsOff);
  NewStartsOff = MACHO_CHAINED_HDR_SIZE;
  WriteOff     = NewStartsOff + 4U + (SegCount * 4U);
  WriteOff     = (WriteOff + 3U) & ~3U;

  ZeroMem (NewCf, WriteOff);
  MachoWriteLe32 (NewCf + 0U, 0U);
  MachoWriteLe32 (NewCf + 4U, NewStartsOff);
  MachoWriteLe32 (NewCf + 20U, 1U);
  MachoWriteLe32 (NewCf + 24U, 0U);
  MachoWriteLe32 (NewCf + NewStartsOff, SegCount);

  for (SegIdx = 0U; SegIdx < SegCount; SegIdx++) {
    UINT32       OrigSegRel = MachoReadLe32 (OrigCf + OrigStartsOff + 4U + (SegIdx * 4U));
    CONST UINT8 *OrigSeg;
    UINT32       OrigSegSize;

    if (OrigSegRel == 0U) {
      if (SegIdx != Layout->DataSegIndex) {
        MachoWriteLe32 (NewCf + NewStartsOff + 4U + (SegIdx * 4U), 0U);
        continue;
      }

      /* Synthesize a new dyld_chained_starts_in_segment for __DATA if originally empty. */
      UINT32 OrigPages = (UINT32)(Layout->DataSize / AC_MACHO_PAGE_SIZE);
      UINT32 TotalPgs  = OrigPages + (UINT32)ExtraDataPages;
      UINT32 NewSegSz  = (22U + (TotalPgs * 2U) + 3U) & ~3U;
      UINT32 PIdx;

      if ((Layout->LinkeditFileSize + WriteOff + NewSegSz) > NewLinkSize) {
        return RETURN_BUFFER_TOO_SMALL;
      }

      MachoWriteLe32 (NewCf + NewStartsOff + 4U + (SegIdx * 4U), WriteOff - NewStartsOff);
      ZeroMem (NewCf + WriteOff, NewSegSz);
      MachoWriteLe32 (NewCf + WriteOff + 0U, NewSegSz);
      MachoWriteLe16 (NewCf + WriteOff + 4U, (UINT16)AC_MACHO_PAGE_SIZE);
      MachoWriteLe16 (NewCf + WriteOff + 6U, AC_MACHO_CHAINED_PTR_64_KERNEL_CACHE);
      MachoWriteLe64 (NewCf + WriteOff + 8U, Layout->DataVm - Layout->LowestVm);
      MachoWriteLe32 (NewCf + WriteOff + 16U, 0U);
      MachoWriteLe16 (NewCf + WriteOff + 20U, (UINT16)TotalPgs);

      for (PIdx = 0U; PIdx < OrigPages; PIdx++) {
        MachoWriteLe16 (NewCf + WriteOff + 22U + (PIdx * 2U), KEXT_PAGE_START_NONE);
      }

      for (PIdx = 0U; PIdx < (UINT32)ExtraDataPages; PIdx++) {
        MachoWriteLe16 (NewCf + WriteOff + 22U + ((OrigPages + PIdx) * 2U), ExtraPageStarts[PIdx]);
      }

      WriteOff += NewSegSz;
      continue;
    }

    OrigSeg     = OrigCf + OrigStartsOff + OrigSegRel;
    OrigSegSize = MachoReadLe32 (OrigSeg);

    if (SegIdx != Layout->DataSegIndex) {
      UINT32 AlignedSz = (OrigSegSize + 3U) & ~3U;
      if ((Layout->LinkeditFileSize + WriteOff + AlignedSz) > NewLinkSize) {
        return RETURN_BUFFER_TOO_SMALL;
      }

      MachoWriteLe32 (NewCf + NewStartsOff + 4U + (SegIdx * 4U), WriteOff - NewStartsOff);
      CopyMem (NewCf + WriteOff, OrigSeg, OrigSegSize);
      WriteOff += AlignedSz;
    } else {
      UINT32 OrigPages = (UINT32)MachoReadLe16 (OrigSeg + 20U);
      UINT32 DataPages = (UINT32)(Layout->DataSize / AC_MACHO_PAGE_SIZE);
      UINT32 PadPages  = (DataPages > OrigPages) ? (DataPages - OrigPages) : 0U;
      UINT32 TotalPgs  = OrigPages + PadPages + (UINT32)ExtraDataPages;
      UINT32 NewSegSz  = (22U + (TotalPgs * 2U) + 3U) & ~3U;
      UINT32 PIdx;

      if ((Layout->LinkeditFileSize + WriteOff + NewSegSz) > NewLinkSize) {
        return RETURN_BUFFER_TOO_SMALL;
      }

      MachoWriteLe32 (NewCf + NewStartsOff + 4U + (SegIdx * 4U), WriteOff - NewStartsOff);
      ZeroMem (NewCf + WriteOff, NewSegSz);
      CopyMem (NewCf + WriteOff, OrigSeg, 22U + (OrigPages * 2U));
      MachoWriteLe32 (NewCf + WriteOff + 0U, NewSegSz);
      MachoWriteLe16 (NewCf + WriteOff + 20U, (UINT16)TotalPgs);

      for (PIdx = 0U; PIdx < PadPages; PIdx++) {
        MachoWriteLe16 (NewCf + WriteOff + 22U + ((OrigPages + PIdx) * 2U), KEXT_PAGE_START_NONE);
      }

      for (PIdx = 0U; PIdx < (UINT32)ExtraDataPages; PIdx++) {
        MachoWriteLe16 (NewCf + WriteOff + 22U + ((OrigPages + PadPages + PIdx) * 2U), ExtraPageStarts[PIdx]);
      }

      WriteOff += NewSegSz;
    }
  }

  NewCfSize = WriteOff;
  MachoWriteLe32 (NewCf + 8U, NewCfSize);
  MachoWriteLe32 (NewCf + 12U, NewCfSize);
  MachoWriteLe32 (NewCf + 16U, 0U);

  MachoWriteLe32 (Loaded + Layout->ChainedCmdOff + 8U, (UINT32)(Layout->LinkeditFileOff + Layout->LinkeditFileSize));
  MachoWriteLe32 (Loaded + Layout->ChainedCmdOff + 12U, NewCfSize);
  return RETURN_SUCCESS;
}

/**
  Append ASCII string bytes into an output buffer with overflow protection.
**/
STATIC
BOOLEAN
XmlAppendStr (IN OUT CHAR8 *Buf, IN UINTN Capacity, IN OUT UINTN *Pos, IN CONST CHAR8 *Str)
{
  UINTN Len = KextStrLen (Str);

  if ((*Pos + Len) >= Capacity) {
    return FALSE;
  }

  CopyMem (Buf + *Pos, Str, Len);
  *Pos += Len;
  Buf[*Pos] = '\0';
  return TRUE;
}

STATIC
BOOLEAN
XmlAppendBytes (IN OUT CHAR8 *Buf, IN UINTN Capacity, IN OUT UINTN *Pos, IN CONST CHAR8 *Src, IN UINTN Len)
{
  if ((*Pos + Len) >= Capacity) {
    return FALSE;
  }

  CopyMem (Buf + *Pos, Src, Len);
  *Pos += Len;
  Buf[*Pos] = '\0';
  return TRUE;
}

/**
  Format a signed 64-bit integer as decimal ASCII (matching Apple __PRELINK_INFO XML).
**/
STATIC
BOOLEAN
XmlAppendSigned64 (IN OUT CHAR8 *Buf, IN UINTN Capacity, IN OUT UINTN *Pos, IN INT64 Value)
{
  CHAR8  Tmp[32];
  UINTN  Idx = 0U;
  UINT64 Mag;

  if (Value < 0) {
    if (!XmlAppendStr (Buf, Capacity, Pos, "-")) {
      return FALSE;
    }

    Mag = (UINT64)(-(Value + 1LL)) + 1ULL;
  } else {
    Mag = (UINT64)Value;
  }

  do {
    Tmp[Idx++] = (CHAR8)('0' + (Mag % 10ULL));
    Mag /= 10ULL;
  } while (Mag > 0ULL);

  while (Idx > 0U) {
    CHAR8 Ch = Tmp[--Idx];
    if (!XmlAppendBytes (Buf, Capacity, Pos, &Ch, 1U)) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  Inject kext plist entries into relocated __PRELINK_INFO/__info right before the closing
  </array> of _PrelinkInfoDictionary.
**/
STATIC
RETURN_STATUS
UpdatePrelinkInfoXml (IN OUT UINT8 *Loaded, IN CONST FILESET_LAYOUT *Layout, IN UINT64 NewInfoVm, IN UINT64 NewInfoSize,
                      IN CONST AC_MACHO_KEXT_INPUT *Kexts, IN UINT32 KextCount, IN CONST KEXT_RECORD *Records,
                      IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL)
{
  CHAR8       *InfoBuf;
  UINTN        OrigLen;
  CONST CHAR8 *DictKey;
  CONST CHAR8 *ArrayClose;
  UINTN        InsertOff;
  UINTN        TailLen;
  UINTN        CurPos;
  UINT32       Idx;
  UINT32       RecIdx;
  CHAR8       *ScratchTail;

  InfoBuf = (CHAR8 *)(Loaded + (UINTN)(NewInfoVm - Layout->LowestVm));
  OrigLen = 0U;
  while ((OrigLen < (UINTN)Layout->PrelinkInfoSize) && (InfoBuf[OrigLen] != '\0')) {
    OrigLen++;
  }

  DictKey = FindSubstrBounded (InfoBuf, OrigLen, "<key>_PrelinkInfoDictionary</key>");
  if (DictKey == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  ArrayClose = FindLastSubstrBounded (DictKey, (UINTN)((InfoBuf + OrigLen) - DictKey), "</array>");
  if (ArrayClose == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  InsertOff = (UINTN)(ArrayClose - InfoBuf);
  TailLen   = OrigLen - InsertOff;
  if ((TailLen + 1U) > (UINTN)(NewInfoSize - OrigLen)) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  /* Temporarily park the short XML tail at the very end of the new __PRELINK_INFO region. */
  ScratchTail = InfoBuf + (UINTN)NewInfoSize - TailLen - 1U;
  CopyMem (ScratchTail, ArrayClose, TailLen);
  ScratchTail[TailLen] = '\0';

  CurPos = InsertOff;
  RecIdx = 0U;

  for (Idx = 0U; Idx < KextCount; Idx++) {
    CONST AC_MACHO_KEXT_INPUT *K = &Kexts[Idx];
    CONST KEXT_RECORD         *Rec;
    CONST CHAR8               *InnerStart;
    CONST CHAR8               *InnerEnd;

    if ((KernelVersion != NULL) && !AcMachoKernelVersionInRange (KernelVersion, K->MinKernel, K->MaxKernel)) {
      continue;
    }

    Rec = &Records[RecIdx++];
    if (!FindOuterDictInnerSpan ((CONST CHAR8 *)K->PlistData, K->PlistSize, &InnerStart, &InnerEnd)) {
      return RETURN_INVALID_PARAMETER;
    }

    if (!XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, "\n\t\t<dict>\n") ||
        !XmlAppendBytes (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, InnerStart,
                         (UINTN)(InnerEnd - InnerStart)) ||
        !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                       "\n\t\t\t<key>_PrelinkBundlePath</key>\n\t\t\t<string>/Library/Extensions/") ||
        !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, K->BundlePath) ||
        !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, "</string>\n")) {
      return RETURN_BUFFER_TOO_SMALL;
    }

    if (!Rec->IsCodeless) {
      CONST CHAR8 *ExecRel = ((K->ExecutableRel != NULL) && (K->ExecutableRel[0] != '\0')) ? K->ExecutableRel : "";

      if (!XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                         "\t\t\t<key>_PrelinkExecutableRelativePath</key>\n\t\t\t<string>") ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, ExecRel) ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                         "</string>\n\t\t\t<key>_PrelinkExecutableLoadAddr</key>\n\t\t\t<integer>") ||
          !XmlAppendSigned64 (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, (INT64)Rec->HeaderVm) ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                         "</integer>\n\t\t\t<key>_PrelinkExecutableSourceAddr</key>\n\t\t\t<integer>") ||
          !XmlAppendSigned64 (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, (INT64)Rec->HeaderVm) ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                         "</integer>\n\t\t\t<key>_PrelinkExecutableSize</key>\n\t\t\t<integer>") ||
          !XmlAppendSigned64 (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, (INT64)Rec->HeaderSize) ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos,
                         "</integer>\n\t\t\t<key>_PrelinkKmodInfo</key>\n\t\t\t<integer>") ||
          !XmlAppendSigned64 (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, (INT64)Rec->KmodInfoVm) ||
          !XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, "</integer>\n")) {
        return RETURN_BUFFER_TOO_SMALL;
      }
    }

    if (!XmlAppendStr (InfoBuf, (UINTN)(ScratchTail - InfoBuf), &CurPos, "\t\t</dict>\n")) {
      return RETURN_BUFFER_TOO_SMALL;
    }
  }

  if ((CurPos + TailLen) >= (UINTN)NewInfoSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  CopyMem (InfoBuf + CurPos, ScratchTail, TailLen);
  CurPos += TailLen;
  ZeroMem (InfoBuf + CurPos, (UINTN)NewInfoSize - CurPos);
  return RETURN_SUCCESS;
}

/**
  Prelink and inject one or more ARM64e kexts in-place into a loaded MH_FILESET kernelcache.
**/
RETURN_STATUS
EFIAPI
AcMachoInjectKexts (IN CONST AC_MACHO_MEM_OPS *MemOps, IN CONST VOID *SliceData, IN UINTN SliceSize,
                    IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts,
                    IN UINT32 KextCount, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                    IN CONST AC_MACHO_KEXT_PLAN *Plan, OUT UINT32 *InjectedCountOut OPTIONAL)
{
  FILESET_LAYOUT Layout;
  RETURN_STATUS  Status;
  UINT8         *Loaded;
  UINT64         NewDataEnd;
  UINT64         NewInfoVm;
  UINT64         NewLinkVm;
  UINT64         ExecCursor;
  UINT64         DataCursor;
  UINT64         ExtraDataPages;
  KEXT_RECORD   *Records;
  UINT16        *ExtraPageStarts;
  INT32         *PrevOffInPage;
  UINT32         CurNumCmds;
  UINT32         CurSizeOfCmds;
  UINT32         Idx;
  UINT32         RecCount;

  if (InjectedCountOut != NULL) {
    *InjectedCountOut = 0U;
  }

  if ((MemOps == NULL) || (MemOps->Alloc == NULL) || (MemOps->Free == NULL) || (SliceData == NULL) ||
      (LoadedBuffer == NULL) || (Plan == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (Plan->ActiveKextCount == 0U) {
    return RETURN_SUCCESS;
  }

  if ((Kexts == NULL) || (KextCount == 0U) || ((UINT64)LoadedSize < Plan->NewImageSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = InspectFilesetLayout ((CONST UINT8 *)SliceData, SliceSize, &Layout);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Loaded         = (UINT8 *)LoadedBuffer;
  NewDataEnd     = Layout.DataVm + Layout.DataSize + Plan->ExtraDataBytes;
  NewInfoVm      = AlignUp16K (NewDataEnd);
  NewLinkVm      = AlignUp16K (NewInfoVm + Plan->NewPrelinkInfoSize);
  ExtraDataPages = Plan->ExtraDataBytes / AC_MACHO_PAGE_SIZE;

  Records         = NULL;
  ExtraPageStarts = NULL;
  PrevOffInPage   = NULL;

  Records = (KEXT_RECORD *)MemOps->Alloc (MemOps->Context, (UINTN)Plan->ActiveKextCount * sizeof (KEXT_RECORD));
  if (Records == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  ZeroMem (Records, (UINTN)Plan->ActiveKextCount * sizeof (KEXT_RECORD));

  if (ExtraDataPages > 0ULL) {
    UINT64 PIdx;

    ExtraPageStarts = (UINT16 *)MemOps->Alloc (MemOps->Context, (UINTN)(ExtraDataPages * sizeof (UINT16)));
    PrevOffInPage   = (INT32 *)MemOps->Alloc (MemOps->Context, (UINTN)(ExtraDataPages * sizeof (INT32)));
    if ((ExtraPageStarts == NULL) || (PrevOffInPage == NULL)) {
      Status = RETURN_OUT_OF_RESOURCES;
      goto Cleanup;
    }

    for (PIdx = 0ULL; PIdx < ExtraDataPages; PIdx++) {
      ExtraPageStarts[PIdx] = KEXT_PAGE_START_NONE;
      PrevOffInPage[PIdx]   = -1;
    }
  }

  /*
   * 1. Relocate __LINKEDIT (first, higher target) and __PRELINK_INFO above expanded __DATA,
   *    then zero the vacated exec hole and new data space.
   */
  CopyMem (Loaded + (UINTN)(NewLinkVm - Layout.LowestVm), Loaded + (UINTN)(Layout.LinkeditVm - Layout.LowestVm),
           (UINTN)Layout.LinkeditFileSize);
  ZeroMem (Loaded + (UINTN)((NewLinkVm + Layout.LinkeditFileSize) - Layout.LowestVm),
           (UINTN)(Plan->NewLinkeditSize - Layout.LinkeditFileSize));

  CopyMem (Loaded + (UINTN)(NewInfoVm - Layout.LowestVm), Loaded + (UINTN)(Layout.PrelinkInfoVm - Layout.LowestVm),
           (UINTN)Layout.PrelinkInfoSize);
  ZeroMem (Loaded + (UINTN)((NewInfoVm + Layout.PrelinkInfoSize) - Layout.LowestVm),
           (UINTN)(Plan->NewPrelinkInfoSize - Layout.PrelinkInfoSize));

  ZeroMem (Loaded + (UINTN)(Layout.PrelinkInfoVm - Layout.LowestVm), (UINTN)Layout.PrelinkInfoSize);
  if (Plan->ExtraDataBytes > 0ULL) {
    ZeroMem (Loaded + (UINTN)((Layout.DataVm + Layout.DataSize) - Layout.LowestVm), (UINTN)Plan->ExtraDataBytes);
  }

  UpdateFilesetLinkeditCommands (Loaded, LoadedSize, &Layout, NewLinkVm, Plan->NewLinkeditSize);

  /*
   * 2. Load, relocate, resolve imports, and register each active kext.
   */
  ExecCursor    = Layout.TextExecVm + Layout.TextExecSize;
  DataCursor    = Layout.DataVm + Layout.DataSize;
  CurNumCmds    = Layout.OrigNumCmds;
  CurSizeOfCmds = Layout.OrigSizeOfCmds;
  RecCount      = 0U;

  for (Idx = 0U; Idx < KextCount; Idx++) {
    CONST AC_MACHO_KEXT_INPUT *K = &Kexts[Idx];
    KEXT_RECORD               *Rec;
    CHAR8                      Libs[KEXT_MAX_LIBRARIES][KEXT_MAX_BUNDLE_ID];
    UINT32                     LibCount;

    if ((KernelVersion != NULL) && !AcMachoKernelVersionInRange (KernelVersion, K->MinKernel, K->MaxKernel)) {
      continue;
    }

    Rec = &Records[RecCount];
    if (!ExtractPlistStringByKey ((CONST CHAR8 *)K->PlistData, K->PlistSize, "CFBundleIdentifier", Rec->BundleId,
                                  sizeof (Rec->BundleId))) {
      Status = RETURN_INVALID_PARAMETER;
      goto Cleanup;
    }

    if ((K->MachoData == NULL) || (K->MachoSize == 0U)) {
      Rec->IsCodeless = TRUE;
      RecCount++;
      continue;
    }

    LibCount = ExtractOsBundleLibraries ((CONST CHAR8 *)K->PlistData, K->PlistSize, Libs);
    Status   = SelectKextSlice (K->MachoData, K->MachoSize, &Rec->Slice, &Rec->SliceSize);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }

    /* Map and copy each non-LINKEDIT segment of the kext. */
    {
      UINT32 KNumCmds;
      UINT32 KSizeOfCmds;
      UINT32 KOff;
      UINT32 KIdx;

      Status = ValidateKextHeader (Rec->Slice, Rec->SliceSize, &KNumCmds, &KSizeOfCmds);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      KOff = 0U;
      for (KIdx = 0U; KIdx < KNumCmds; KIdx++) {
        CONST UINT8 *CmdPtr  = Rec->Slice + MACHO_HEADER_64_SIZE + KOff;
        UINT32       Cmd     = MachoReadLe32 (CmdPtr);
        UINT32       CmdSize = MachoReadLe32 (CmdPtr + 4U);

        if (Cmd == MACHO_LC_SEGMENT_64) {
          UINT64 VmAddr   = MachoReadLe64 (CmdPtr + 24U);
          UINT64 VmSize   = MachoReadLe64 (CmdPtr + 32U);
          UINT64 FileOff  = MachoReadLe64 (CmdPtr + 40U);
          UINT64 FileSize = MachoReadLe64 (CmdPtr + 48U);
          UINT32 InitProt = MachoReadLe32 (CmdPtr + 60U);

          if ((VmSize > 0ULL) && !FixedNameEq (CmdPtr + 8U, "__LINKEDIT") && !FixedNameEq (CmdPtr + 8U, "__PAGEZERO")) {
            KEXT_SEG_MAP *Map;
            UINT64        Aligned;

            if (Rec->SegCount >= KEXT_MAX_SEGMENTS) {
              Status = RETURN_BUFFER_TOO_SMALL;
              goto Cleanup;
            }

            Aligned = AlignUp16K (VmSize);
            Map     = &Rec->Segs[Rec->SegCount++];
            CopyFixedName (Map->SegName, CmdPtr + 8U);
            Map->OrigVm     = VmAddr;
            Map->OrigVmSize = VmSize;
            Map->FileOff    = FileOff;
            Map->FileSize   = FileSize;
            Map->InitProt   = InitProt;
            Map->MappedSize = Aligned;
            Map->OrigCmdOff = MACHO_HEADER_64_SIZE + KOff;

            if ((InitProt & 2U) == 0U) {
              Map->NewVm = ExecCursor;
              ExecCursor += Aligned;
            } else {
              Map->NewVm = DataCursor;
              DataCursor += Aligned;
            }

            if (FileSize > 0ULL) {
              CopyMem (Loaded + (UINTN)(Map->NewVm - Layout.LowestVm), Rec->Slice + (UINTN)FileOff, (UINTN)FileSize);
            }

            if (FixedNameEq (CmdPtr + 8U, "__TEXT")) {
              Rec->HeaderVm   = Map->NewVm;
              Rec->HeaderSize = Aligned;
            }
          }
        }

        KOff += CmdSize;
      }
    }

    if (Rec->HeaderVm == 0ULL) {
      Status = RETURN_INVALID_PARAMETER;
      goto Cleanup;
    }

    if (!FindSymbolInKextRecord (Rec, "_kmod_info", &Rec->KmodInfoVm)) {
      Status = RETURN_NOT_FOUND;
      goto Cleanup;
    }

    Status = RelocateKextCode (Loaded, Layout.LowestVm, Rec);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }

    Status = ConvertKextChainedFixups (Loaded, LoadedSize, &Layout, NewLinkVm, Plan->NewLinkeditSize, Records, RecCount,
                                       Rec, Libs, LibCount, ExtraPageStarts, PrevOffInPage, ExtraDataPages);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }

    PatchInMemoryKextHeader (Loaded, Layout.LowestVm, Rec);

    /* Append LC_FILESET_ENTRY to top-level BootKC Mach-O header. */
    {
      UINTN  IdLen    = KextStrLen (Rec->BundleId) + 1U;
      UINT32 FseSize  = (UINT32)((MACHO_FILESET_ENTRY_CMD_SIZE + IdLen + 7U) & ~7U);
      UINT8 *FsePtr   = Loaded + MACHO_HEADER_64_SIZE + CurSizeOfCmds;
      UINT64 HeaderSp = Layout.TextEndVm - Layout.LowestVm;

      if (((UINT64)MACHO_HEADER_64_SIZE + (UINT64)CurSizeOfCmds + (UINT64)FseSize) > HeaderSp) {
        Status = RETURN_BUFFER_TOO_SMALL;
        goto Cleanup;
      }

      ZeroMem (FsePtr, FseSize);
      MachoWriteLe32 (FsePtr + 0U, MACHO_LC_FILESET_ENTRY);
      MachoWriteLe32 (FsePtr + 4U, FseSize);
      MachoWriteLe64 (FsePtr + 8U, Rec->HeaderVm);
      MachoWriteLe64 (FsePtr + 16U, Rec->HeaderVm - Layout.LowestVm);
      MachoWriteLe32 (FsePtr + 24U, MACHO_FILESET_ENTRY_CMD_SIZE);
      MachoWriteLe32 (FsePtr + 28U, 0U);
      CopyMem (FsePtr + MACHO_FILESET_ENTRY_CMD_SIZE, Rec->BundleId, IdLen);

      CurNumCmds++;
      CurSizeOfCmds += FseSize;
    }

    RecCount++;
  }

  /*
   * 3. Update top-level Mach-O header, __TEXT_EXEC, __DATA, __PRELINK_INFO, and chained fixups.
   *    Extend __TEXT_EXEC and the repurposed __PPLTRAMP segment across the entire gap vacated
   *    by __PRELINK_INFO up to __DATA so XNU's rorgn_init (kvtophys(segHIGHEST_RO) - 1) always
   *    lands on the mapped start of __DATA instead of an unmapped hole.
   */
  MachoWriteLe32 (Loaded + 16U, CurNumCmds);
  MachoWriteLe32 (Loaded + 20U, CurSizeOfCmds);

  {
    UINT64 ExtraExecVm    = Layout.TextExecVm + Layout.TextExecSize;
    UINT64 MappedExecSpan = Plan->ExtraExecBytes;

    if ((Layout.DataVm > ExtraExecVm) && ((Layout.DataVm - ExtraExecVm) >= Plan->ExtraExecBytes)) {
      MappedExecSpan = Layout.DataVm - ExtraExecVm;
      if (MappedExecSpan > Plan->ExtraExecBytes) {
        ZeroMem (Loaded + (UINTN)((ExtraExecVm + Plan->ExtraExecBytes) - Layout.LowestVm),
                 (UINTN)(MappedExecSpan - Plan->ExtraExecBytes));
      }
    }

    MachoWriteLe64 (Loaded + Layout.TextExecCmdOff + 32U, Layout.TextExecSize + MappedExecSpan);
    MachoWriteLe64 (Loaded + Layout.TextExecCmdOff + 48U, Layout.TextExecSize + MappedExecSpan);
    MapExtraExecInKernelHeader (Loaded, LoadedSize, &Layout, ExtraExecVm, MappedExecSpan);
  }

  MachoWriteLe64 (Loaded + Layout.DataCmdOff + 32U, Layout.DataSize + Plan->ExtraDataBytes);
  MachoWriteLe64 (Loaded + Layout.DataCmdOff + 48U, Layout.DataSize + Plan->ExtraDataBytes);

  MachoWriteLe64 (Loaded + Layout.PrelinkInfoCmdOff + 24U, NewInfoVm);
  MachoWriteLe64 (Loaded + Layout.PrelinkInfoCmdOff + 32U, Plan->NewPrelinkInfoSize);
  MachoWriteLe64 (Loaded + Layout.PrelinkInfoCmdOff + 40U, NewInfoVm - Layout.LowestVm);
  MachoWriteLe64 (Loaded + Layout.PrelinkInfoCmdOff + 48U, Plan->NewPrelinkInfoSize);
  MachoWriteLe64 (Loaded + Layout.PrelinkInfoSectOff + 32U, NewInfoVm);
  MachoWriteLe64 (Loaded + Layout.PrelinkInfoSectOff + 40U, Plan->NewPrelinkInfoSize);
  MachoWriteLe32 (Loaded + Layout.PrelinkInfoSectOff + 48U, (UINT32)(NewInfoVm - Layout.LowestVm));

  if (ExtraDataPages > 0ULL) {
    Status = RebuildChainedFixups (Loaded, &Layout, NewLinkVm, Plan->NewLinkeditSize, ExtraPageStarts, ExtraDataPages);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }
  }

  Status = UpdatePrelinkInfoXml (Loaded, &Layout, NewInfoVm, Plan->NewPrelinkInfoSize, Kexts, KextCount, Records,
                                 KernelVersion);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  if (InjectedCountOut != NULL) {
    *InjectedCountOut = RecCount;
  }

  Status = RETURN_SUCCESS;

Cleanup:
  if (PrevOffInPage != NULL) {
    MemOps->Free (MemOps->Context, PrevOffInPage);
  }

  if (ExtraPageStarts != NULL) {
    MemOps->Free (MemOps->Context, ExtraPageStarts);
  }

  if (Records != NULL) {
    MemOps->Free (MemOps->Context, Records);
  }

  return Status;
}
