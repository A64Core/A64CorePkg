/** @file
  ARM64 / ARM64e Mach-O header, Fat slice, load command, and query routines.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "MachoFormat.h"

/**
  Compare a 16-byte Mach-O fixed string field against a null-terminated ASCII string.
**/
STATIC
BOOLEAN
MachoFixedNameEquals (IN CONST UINT8 *Field, IN CONST CHAR8 *Name)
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

/**
  Copy a 16-byte Mach-O fixed string field into a 17-byte null-terminated buffer.
**/
STATIC
VOID
MachoCopyFixedName (OUT CHAR8 Dst[17], IN CONST UINT8 *Field)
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

/**
  Compare two null-terminated ASCII strings for equality.
**/
STATIC
BOOLEAN
MachoAsciiEquals (IN CONST CHAR8 *Left, IN CONST CHAR8 *Right)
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

/**
  Check whether an LC_SEGMENT_64 command should be excluded from physical mapping.
**/
BOOLEAN
MachoIsSkippedSegment (IN CONST UINT8 *SegCmd)
{
  UINT64 VmSize;

  VmSize = MachoReadLe64 (SegCmd + 32U);
  if (VmSize == 0ULL) {
    return TRUE;
  }

  if (MachoFixedNameEquals (SegCmd + 8U, "__PAGEZERO")) {
    return TRUE;
  }

  return FALSE;
}

/**
  Validate a 64-bit ARM64 Mach-O header and extract command table bounds.
**/
RETURN_STATUS
MachoValidateHeader (IN CONST UINT8 *Data, IN UINTN Size, OUT UINT32 *NumCmds, OUT UINT32 *SizeOfCmds)
{
  UINT32 Magic;
  UINT32 CpuType;
  UINT32 FileType;
  UINT32 CmdSizeTotal;

  if ((Data == NULL) || (Size < MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Magic = MachoReadLe32 (Data);
  if (Magic != MACHO_MAGIC_64) {
    return RETURN_INVALID_PARAMETER;
  }

  CpuType = MachoReadLe32 (Data + 4U);
  if (CpuType != AC_MACHO_CPU_TYPE_ARM64) {
    return RETURN_UNSUPPORTED;
  }

  FileType = MachoReadLe32 (Data + 12U);
  if ((FileType != AC_MACHO_FILETYPE_EXECUTE) && (FileType != AC_MACHO_FILETYPE_FILESET)) {
    return RETURN_UNSUPPORTED;
  }

  CmdSizeTotal = MachoReadLe32 (Data + 20U);
  if (CmdSizeTotal > (Size - MACHO_HEADER_64_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (NumCmds != NULL) {
    *NumCmds = MachoReadLe32 (Data + 16U);
  }

  if (SizeOfCmds != NULL) {
    *SizeOfCmds = CmdSizeTotal;
  }

  return RETURN_SUCCESS;
}

/**
  Validate LC_DYLD_CHAINED_FIXUPS payload and extract its primary pointer format.
**/
STATIC
RETURN_STATUS
MachoInspectChainedFixups (IN CONST UINT8 *Slice, IN UINTN SliceSize, IN UINT32 DataOff, IN UINT32 DataSize,
                           OUT UINT16 *PointerFormatOut)
{
  CONST UINT8 *Fixups;
  UINT32       Version;
  UINT32       StartsOff;
  UINT32       SegCount;
  UINT32       SegIdx;
  UINT32       SegInfoOff;
  UINT32       SegEntryAbs;
  UINT32       SegStructSize;

  if ((DataOff > SliceSize) || (DataSize > (SliceSize - DataOff)) || (DataSize < MACHO_CHAINED_HDR_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Fixups    = Slice + DataOff;
  Version   = MachoReadLe32 (Fixups);
  StartsOff = MachoReadLe32 (Fixups + 4U);
  if (Version != 0U) {
    return RETURN_UNSUPPORTED;
  }

  *PointerFormatOut = AC_MACHO_CHAINED_PTR_NONE;
  if ((StartsOff == 0U) || (StartsOff >= DataSize) || ((DataSize - StartsOff) < 4U)) {
    return RETURN_SUCCESS;
  }

  SegCount = MachoReadLe32 (Fixups + StartsOff);
  if (SegCount > ((DataSize - StartsOff - 4U) / 4U)) {
    return RETURN_INVALID_PARAMETER;
  }

  for (SegIdx = 0U; SegIdx < SegCount; SegIdx++) {
    SegInfoOff = MachoReadLe32 (Fixups + StartsOff + 4U + (SegIdx * 4U));
    if (SegInfoOff == 0U) {
      continue;
    }

    if ((SegInfoOff > (DataSize - StartsOff)) || ((DataSize - StartsOff - SegInfoOff) < MACHO_CHAINED_SEG_MIN_SIZE)) {
      return RETURN_INVALID_PARAMETER;
    }

    SegEntryAbs   = StartsOff + SegInfoOff;
    SegStructSize = MachoReadLe32 (Fixups + SegEntryAbs);
    if ((SegStructSize < MACHO_CHAINED_SEG_MIN_SIZE) || (SegStructSize > (DataSize - SegEntryAbs))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (*PointerFormatOut == AC_MACHO_CHAINED_PTR_NONE) {
      *PointerFormatOut = MachoReadLe16 (Fixups + SegEntryAbs + 6U);
    }
  }

  return RETURN_SUCCESS;
}

/**
  Verify that no two mapped LC_SEGMENT_64 commands overlap in virtual memory.
**/
STATIC
RETURN_STATUS
MachoVerifyNoSegmentOverlap (IN CONST UINT8 *CmdBase, IN UINT32 NumCmds, IN UINT32 SizeOfCmds)
{
  UINT32       OuterOff;
  UINT32       InnerOff;
  UINT32       OuterIdx;
  UINT32       InnerIdx;
  CONST UINT8 *OuterCmd;
  CONST UINT8 *InnerCmd;
  UINT32       OuterSize;
  UINT32       InnerSize;
  UINT64       AStart;
  UINT64       AEnd;
  UINT64       BStart;
  UINT64       BEnd;

  OuterOff = 0U;
  for (OuterIdx = 0U; OuterIdx < NumCmds; OuterIdx++) {
    OuterCmd  = CmdBase + OuterOff;
    OuterSize = MachoReadLe32 (OuterCmd + 4U);

    if ((MachoReadLe32 (OuterCmd) == MACHO_LC_SEGMENT_64) && !MachoIsSkippedSegment (OuterCmd)) {
      AStart = MachoReadLe64 (OuterCmd + 24U);
      AEnd   = AStart + MachoReadLe64 (OuterCmd + 32U);

      InnerOff = OuterOff + OuterSize;
      for (InnerIdx = OuterIdx + 1U; InnerIdx < NumCmds; InnerIdx++) {
        if (InnerOff >= SizeOfCmds) {
          break;
        }

        InnerCmd  = CmdBase + InnerOff;
        InnerSize = MachoReadLe32 (InnerCmd + 4U);

        if ((MachoReadLe32 (InnerCmd) == MACHO_LC_SEGMENT_64) && !MachoIsSkippedSegment (InnerCmd)) {
          BStart = MachoReadLe64 (InnerCmd + 24U);
          BEnd   = BStart + MachoReadLe64 (InnerCmd + 32U);
          if ((AStart < BEnd) && (BStart < AEnd)) {
            return RETURN_INVALID_PARAMETER;
          }
        }

        InnerOff += InnerSize;
      }
    }

    OuterOff += OuterSize;
  }

  return RETURN_SUCCESS;
}

/**
  Select an ARM64 (preferring ARM64e) Mach-O slice from a raw image buffer.
**/
RETURN_STATUS
EFIAPI
AcMachoSelectSlice (IN CONST VOID *ImageData, IN UINTN ImageSize, OUT CONST VOID **SliceData, OUT UINTN *SliceSize)
{
  CONST UINT8  *Bytes;
  UINT32        MagicLe;
  UINT32        MagicBe;
  BOOLEAN       IsFat64;
  UINT32        NFatArch;
  UINTN         EntrySize;
  UINT32        Idx;
  CONST UINT8  *EntryPtr;
  UINT32        CpuType;
  UINT32        CpuSubType;
  UINT64        ArchOff;
  UINT64        ArchSize;
  UINT32        Priority;
  UINT32        BestPriority;
  UINT64        BestOff;
  UINT64        BestSize;
  RETURN_STATUS Status;

  if ((ImageData == NULL) || (SliceData == NULL) || (SliceSize == NULL) || (ImageSize < MACHO_FAT_HEADER_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes   = (CONST UINT8 *)ImageData;
  MagicLe = MachoReadLe32 (Bytes);
  if (MagicLe == MACHO_MAGIC_64) {
    Status = MachoValidateHeader (Bytes, ImageSize, NULL, NULL);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    *SliceData = ImageData;
    *SliceSize = ImageSize;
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

  BestPriority = 0U;
  BestOff      = 0ULL;
  BestSize     = 0ULL;

  for (Idx = 0U; Idx < NFatArch; Idx++) {
    EntryPtr   = Bytes + MACHO_FAT_HEADER_SIZE + ((UINTN)Idx * EntrySize);
    CpuType    = MachoReadBe32 (EntryPtr);
    CpuSubType = MachoReadBe32 (EntryPtr + 4U) & AC_MACHO_CPU_SUBTYPE_MASK;

    if (IsFat64) {
      ArchOff  = MachoReadBe64 (EntryPtr + 8U);
      ArchSize = MachoReadBe64 (EntryPtr + 16U);
    } else {
      ArchOff  = (UINT64)MachoReadBe32 (EntryPtr + 8U);
      ArchSize = (UINT64)MachoReadBe32 (EntryPtr + 12U);
    }

    if ((ArchOff > (UINT64)ImageSize) || (ArchSize > ((UINT64)ImageSize - ArchOff))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (CpuType != AC_MACHO_CPU_TYPE_ARM64) {
      continue;
    }

    Priority = (CpuSubType == AC_MACHO_CPU_SUBTYPE_ARM64E) ? 2U : 1U;
    if (Priority > BestPriority) {
      Status = MachoValidateHeader (Bytes + (UINTN)ArchOff, (UINTN)ArchSize, NULL, NULL);
      if (!RETURN_ERROR (Status)) {
        BestPriority = Priority;
        BestOff      = ArchOff;
        BestSize     = ArchSize;
      }
    }
  }

  if (BestPriority == 0U) {
    return RETURN_UNSUPPORTED;
  }

  *SliceData = Bytes + (UINTN)BestOff;
  *SliceSize = (UINTN)BestSize;
  return RETURN_SUCCESS;
}

/**
  Inspect a 64-bit ARM64 Mach-O slice and validate its segments, entry point,
  and optional chained fixups metadata.
**/
RETURN_STATUS
EFIAPI
AcMachoInspect (IN CONST VOID *SliceData, IN UINTN SliceSize, OUT AC_MACHO_IMAGE_INFO *Info)
{
  CONST UINT8  *Bytes;
  CONST UINT8  *CmdBase;
  CONST UINT8  *CmdPtr;
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Offset;
  UINT32        Idx;
  UINT32        Cmd;
  UINT32        CmdSize;
  BOOLEAN       HasTextSeg;
  UINT64        TextVmAddr;
  BOOLEAN       HasUnixEntry;
  UINT64        UnixEntryVm;
  BOOLEAN       HasMainEntry;
  UINT64        MainEntryOff;
  UINT64        Span;

  if ((SliceData == NULL) || (Info == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes  = (CONST UINT8 *)SliceData;
  Status = MachoValidateHeader (Bytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  ZeroMem (Info, sizeof (AC_MACHO_IMAGE_INFO));
  Info->CpuType      = MachoReadLe32 (Bytes + 4U);
  Info->CpuSubType   = MachoReadLe32 (Bytes + 8U);
  Info->FileType     = MachoReadLe32 (Bytes + 12U);
  Info->Flags        = MachoReadLe32 (Bytes + 24U);
  Info->LowestVmAddr = MAX_UINT64;

  HasTextSeg   = FALSE;
  TextVmAddr   = 0ULL;
  HasUnixEntry = FALSE;
  UnixEntryVm  = 0ULL;
  HasMainEntry = FALSE;
  MainEntryOff = 0ULL;

  CmdBase = Bytes + MACHO_HEADER_64_SIZE;
  Offset  = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    if ((SizeOfCmds - Offset) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    CmdPtr  = CmdBase + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_SEGMENT_64) {
      UINT64 VmAddr;
      UINT64 VmSize;
      UINT64 FileOff;
      UINT64 FileSize;
      UINT32 NumSects;

      if (CmdSize < MACHO_SEGMENT_64_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      VmAddr   = MachoReadLe64 (CmdPtr + 24U);
      VmSize   = MachoReadLe64 (CmdPtr + 32U);
      FileOff  = MachoReadLe64 (CmdPtr + 40U);
      FileSize = MachoReadLe64 (CmdPtr + 48U);
      NumSects = MachoReadLe32 (CmdPtr + 64U);

      if (NumSects > ((CmdSize - MACHO_SEGMENT_64_SIZE) / MACHO_SECTION_64_SIZE)) {
        return RETURN_INVALID_PARAMETER;
      }

      if ((FileSize > VmSize) || (FileOff > (UINT64)SliceSize) || (FileSize > ((UINT64)SliceSize - FileOff))) {
        return RETURN_INVALID_PARAMETER;
      }

      if (VmAddr > (MAX_UINT64 - VmSize)) {
        return RETURN_INVALID_PARAMETER;
      }

      if (!MachoIsSkippedSegment (CmdPtr)) {
        if (MachoFixedNameEquals (CmdPtr + 8U, "__TEXT")) {
          HasTextSeg = TRUE;
          TextVmAddr = VmAddr;
        }

        if (VmAddr < Info->LowestVmAddr) {
          Info->LowestVmAddr = VmAddr;
        }

        if ((VmAddr + VmSize) > Info->HighestVmAddr) {
          Info->HighestVmAddr = VmAddr + VmSize;
        }

        Info->SegmentCount++;
      }
    } else if (Cmd == MACHO_LC_UNIXTHREAD) {
      UINT32 ThreadOff;
      UINT32 Flavor;
      UINT32 Count;
      UINT32 StateBytes;

      ThreadOff = MACHO_LOAD_COMMAND_SIZE;
      while ((CmdSize - ThreadOff) >= 8U) {
        Flavor = MachoReadLe32 (CmdPtr + ThreadOff);
        Count  = MachoReadLe32 (CmdPtr + ThreadOff + 4U);
        ThreadOff += 8U;

        if (Count > ((CmdSize - ThreadOff) / 4U)) {
          return RETURN_INVALID_PARAMETER;
        }

        StateBytes = Count * 4U;
        if ((Flavor == MACHO_ARM_THREAD_STATE64) && (Count >= MACHO_ARM_THREAD_STATE64_COUNT)) {
          UnixEntryVm  = MachoReadLe64 (CmdPtr + ThreadOff + MACHO_ARM_THREAD_STATE64_PC_OFF);
          HasUnixEntry = TRUE;
        }

        ThreadOff += StateBytes;
      }
    } else if (Cmd == MACHO_LC_MAIN) {
      if (CmdSize < MACHO_ENTRY_POINT_CMD_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      MainEntryOff = MachoReadLe64 (CmdPtr + 8U);
      HasMainEntry = TRUE;
    } else if (Cmd == MACHO_LC_FILESET_ENTRY) {
      UINT32  EntryIdOff;
      UINT32  StrIdx;
      BOOLEAN HasNull;

      if (CmdSize < MACHO_FILESET_ENTRY_CMD_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      EntryIdOff = MachoReadLe32 (CmdPtr + 24U);
      if ((EntryIdOff < MACHO_FILESET_ENTRY_CMD_SIZE) || (EntryIdOff >= CmdSize)) {
        return RETURN_INVALID_PARAMETER;
      }

      HasNull = FALSE;
      for (StrIdx = EntryIdOff; StrIdx < CmdSize; StrIdx++) {
        if (CmdPtr[StrIdx] == 0U) {
          HasNull = TRUE;
          break;
        }
      }

      if (!HasNull) {
        return RETURN_INVALID_PARAMETER;
      }

      Info->FilesetEntryCount++;
    } else if (Cmd == MACHO_LC_DYLD_CHAINED_FIXUPS) {
      UINT32 DataOff;
      UINT32 DataSize;
      UINT16 PointerFormat;

      if (CmdSize < MACHO_LINKEDIT_DATA_CMD_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      DataOff  = MachoReadLe32 (CmdPtr + 8U);
      DataSize = MachoReadLe32 (CmdPtr + 12U);
      Status   = MachoInspectChainedFixups (Bytes, SliceSize, DataOff, DataSize, &PointerFormat);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Info->HasChainedFixups     = TRUE;
      Info->ChainedFixupsFileOff = DataOff;
      Info->ChainedFixupsSize    = DataSize;
      Info->ChainedPointerFormat = PointerFormat;
    }

    Offset += CmdSize;
  }

  if ((Info->SegmentCount == 0U) || (Info->HighestVmAddr <= Info->LowestVmAddr)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = MachoVerifyNoSegmentOverlap (CmdBase, NumCmds, SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Span = Info->HighestVmAddr - Info->LowestVmAddr;
  if (Span > (MAX_UINT64 - (AC_MACHO_PAGE_SIZE - 1ULL))) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->ImageSize = (Span + (AC_MACHO_PAGE_SIZE - 1ULL)) & ~(AC_MACHO_PAGE_SIZE - 1ULL);

  if (HasUnixEntry) {
    Info->HasEntryPoint = TRUE;
    Info->EntryVmAddr   = UnixEntryVm;
  } else if (HasMainEntry && HasTextSeg) {
    if (MainEntryOff > (MAX_UINT64 - TextVmAddr)) {
      return RETURN_INVALID_PARAMETER;
    }

    Info->HasEntryPoint = TRUE;
    Info->EntryVmAddr   = TextVmAddr + MainEntryOff;
  }

  if (Info->HasEntryPoint) {
    if ((Info->EntryVmAddr < Info->LowestVmAddr) || (Info->EntryVmAddr >= Info->HighestVmAddr)) {
      return RETURN_INVALID_PARAMETER;
    }
  }

  return RETURN_SUCCESS;
}

/**
  Find a top-level LC_SEGMENT_64 command by segment name.
**/
RETURN_STATUS
EFIAPI
AcMachoFindSegment (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *SegName,
                    OUT AC_MACHO_SEGMENT_INFO *Segment)
{
  CONST UINT8  *Bytes;
  CONST UINT8  *CmdBase;
  CONST UINT8  *CmdPtr;
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Offset;
  UINT32        Idx;
  UINT32        Cmd;
  UINT32        CmdSize;

  if ((SliceData == NULL) || (SegName == NULL) || (Segment == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes  = (CONST UINT8 *)SliceData;
  Status = MachoValidateHeader (Bytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  CmdBase = Bytes + MACHO_HEADER_64_SIZE;
  Offset  = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    if ((SizeOfCmds - Offset) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    CmdPtr  = CmdBase + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_SEGMENT_64) {
      if (CmdSize < MACHO_SEGMENT_64_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      if (MachoFixedNameEquals (CmdPtr + 8U, SegName)) {
        ZeroMem (Segment, sizeof (AC_MACHO_SEGMENT_INFO));
        MachoCopyFixedName (Segment->SegName, CmdPtr + 8U);
        Segment->VmAddr   = MachoReadLe64 (CmdPtr + 24U);
        Segment->VmSize   = MachoReadLe64 (CmdPtr + 32U);
        Segment->FileOff  = MachoReadLe64 (CmdPtr + 40U);
        Segment->FileSize = MachoReadLe64 (CmdPtr + 48U);
        Segment->MaxProt  = MachoReadLe32 (CmdPtr + 56U);
        Segment->InitProt = MachoReadLe32 (CmdPtr + 60U);
        Segment->NumSects = MachoReadLe32 (CmdPtr + 64U);
        Segment->Flags    = MachoReadLe32 (CmdPtr + 68U);
        return RETURN_SUCCESS;
      }
    }

    Offset += CmdSize;
  }

  return RETURN_NOT_FOUND;
}

/**
  Find a section within a named top-level LC_SEGMENT_64 command.
**/
RETURN_STATUS
EFIAPI
AcMachoFindSection (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *SegName, IN CONST CHAR8 *SectName,
                    OUT AC_MACHO_SECTION_INFO *Section)
{
  CONST UINT8  *Bytes;
  CONST UINT8  *CmdBase;
  CONST UINT8  *CmdPtr;
  CONST UINT8  *SectPtr;
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Offset;
  UINT32        Idx;
  UINT32        SectIdx;
  UINT32        Cmd;
  UINT32        CmdSize;
  UINT32        NumSects;

  if ((SliceData == NULL) || (SegName == NULL) || (SectName == NULL) || (Section == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes  = (CONST UINT8 *)SliceData;
  Status = MachoValidateHeader (Bytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  CmdBase = Bytes + MACHO_HEADER_64_SIZE;
  Offset  = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    if ((SizeOfCmds - Offset) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    CmdPtr  = CmdBase + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_SEGMENT_64) {
      if (CmdSize < MACHO_SEGMENT_64_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      NumSects = MachoReadLe32 (CmdPtr + 64U);
      if (NumSects > ((CmdSize - MACHO_SEGMENT_64_SIZE) / MACHO_SECTION_64_SIZE)) {
        return RETURN_INVALID_PARAMETER;
      }

      if (MachoFixedNameEquals (CmdPtr + 8U, SegName)) {
        for (SectIdx = 0U; SectIdx < NumSects; SectIdx++) {
          SectPtr = CmdPtr + MACHO_SEGMENT_64_SIZE + ((UINTN)SectIdx * MACHO_SECTION_64_SIZE);
          if (MachoFixedNameEquals (SectPtr, SectName)) {
            ZeroMem (Section, sizeof (AC_MACHO_SECTION_INFO));
            MachoCopyFixedName (Section->SectName, SectPtr);
            MachoCopyFixedName (Section->SegName, SectPtr + 16U);
            Section->Addr   = MachoReadLe64 (SectPtr + 32U);
            Section->Size   = MachoReadLe64 (SectPtr + 40U);
            Section->Offset = MachoReadLe32 (SectPtr + 48U);
            Section->Align  = MachoReadLe32 (SectPtr + 52U);
            Section->Flags  = MachoReadLe32 (SectPtr + 64U);
            return RETURN_SUCCESS;
          }
        }
      }
    }

    Offset += CmdSize;
  }

  return RETURN_NOT_FOUND;
}

/**
  Find an LC_FILESET_ENTRY command by bundle / entry identifier.
**/
RETURN_STATUS
EFIAPI
AcMachoFindFilesetEntry (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *EntryId,
                         OUT AC_MACHO_FILESET_ENTRY_INFO *Entry)
{
  CONST UINT8  *Bytes;
  CONST UINT8  *CmdBase;
  CONST UINT8  *CmdPtr;
  RETURN_STATUS Status;
  UINT32        NumCmds;
  UINT32        SizeOfCmds;
  UINT32        Offset;
  UINT32        Idx;
  UINT32        Cmd;
  UINT32        CmdSize;
  UINT32        EntryIdOff;
  UINT32        StrIdx;
  BOOLEAN       HasNull;
  CONST CHAR8  *IdStr;
  UINTN         CopyLen;

  if ((SliceData == NULL) || (EntryId == NULL) || (Entry == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes  = (CONST UINT8 *)SliceData;
  Status = MachoValidateHeader (Bytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  CmdBase = Bytes + MACHO_HEADER_64_SIZE;
  Offset  = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    if ((SizeOfCmds - Offset) < MACHO_LOAD_COMMAND_SIZE) {
      return RETURN_INVALID_PARAMETER;
    }

    CmdPtr  = CmdBase + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);
    if ((CmdSize < MACHO_LOAD_COMMAND_SIZE) || ((CmdSize & 3U) != 0U) || (CmdSize > (SizeOfCmds - Offset))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (Cmd == MACHO_LC_FILESET_ENTRY) {
      if (CmdSize < MACHO_FILESET_ENTRY_CMD_SIZE) {
        return RETURN_INVALID_PARAMETER;
      }

      EntryIdOff = MachoReadLe32 (CmdPtr + 24U);
      if ((EntryIdOff < MACHO_FILESET_ENTRY_CMD_SIZE) || (EntryIdOff >= CmdSize)) {
        return RETURN_INVALID_PARAMETER;
      }

      HasNull = FALSE;
      for (StrIdx = EntryIdOff; StrIdx < CmdSize; StrIdx++) {
        if (CmdPtr[StrIdx] == 0U) {
          HasNull = TRUE;
          break;
        }
      }

      if (!HasNull) {
        return RETURN_INVALID_PARAMETER;
      }

      IdStr = (CONST CHAR8 *)(CmdPtr + EntryIdOff);
      if (MachoAsciiEquals (IdStr, EntryId)) {
        ZeroMem (Entry, sizeof (AC_MACHO_FILESET_ENTRY_INFO));
        Entry->VmAddr  = MachoReadLe64 (CmdPtr + 8U);
        Entry->FileOff = MachoReadLe64 (CmdPtr + 16U);
        CopyLen        = (UINTN)(StrIdx - EntryIdOff);
        if (CopyLen >= sizeof (Entry->EntryId)) {
          CopyLen = sizeof (Entry->EntryId) - 1U;
        }

        CopyMem (Entry->EntryId, IdStr, CopyLen);
        Entry->EntryId[CopyLen] = '\0';
        return RETURN_SUCCESS;
      }
    }

    Offset += CmdSize;
  }

  return RETURN_NOT_FOUND;
}
