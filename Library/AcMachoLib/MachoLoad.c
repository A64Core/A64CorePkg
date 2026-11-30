/** @file
  ARM64 / ARM64e Mach-O physical memory loader.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "MachoFormat.h"

/**
  Load a 64-bit ARM64 Mach-O slice into a caller-provided contiguous buffer.
**/
RETURN_STATUS
EFIAPI
AcMachoLoad (IN CONST VOID *SliceData, IN UINTN SliceSize, IN UINT64 LoadPhysBase, IN UINT64 Slide, OUT VOID *DstBuffer,
             IN UINTN DstSize, OUT AC_MACHO_LOAD_RESULT *Result)
{
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;
  CONST UINT8        *Bytes;
  CONST UINT8        *CmdBase;
  CONST UINT8        *CmdPtr;
  UINT8              *DstBytes;
  UINT32              NumCmds;
  UINT32              SizeOfCmds;
  UINT32              Offset;
  UINT32              Idx;
  UINT32              Cmd;
  UINT32              CmdSize;
  UINT64              VmAddr;
  UINT64              FileOff;
  UINT64              FileSize;
  UINT64              DstOff;
  UINT64              EntryOff;

  if ((SliceData == NULL) || (DstBuffer == NULL) || (Result == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!Info.HasEntryPoint || (Info.ImageSize == 0ULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((UINT64)DstSize < Info.ImageSize) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  if ((LoadPhysBase > (MAX_UINT64 - Info.ImageSize)) || (Info.HighestVmAddr > (MAX_UINT64 - Slide))) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes    = (CONST UINT8 *)SliceData;
  DstBytes = (UINT8 *)DstBuffer;
  Status   = MachoValidateHeader (Bytes, SliceSize, &NumCmds, &SizeOfCmds);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  //
  // Zero the full image footprint first so BSS tails and inter-segment gaps
  // are deterministically cleared while preserving chained fixups in mapped data.
  //
  ZeroMem (DstBytes, (UINTN)Info.ImageSize);

  CmdBase = Bytes + MACHO_HEADER_64_SIZE;
  Offset  = 0U;

  for (Idx = 0U; Idx < NumCmds; Idx++) {
    CmdPtr  = CmdBase + Offset;
    Cmd     = MachoReadLe32 (CmdPtr);
    CmdSize = MachoReadLe32 (CmdPtr + 4U);

    if ((Cmd == MACHO_LC_SEGMENT_64) && !MachoIsSkippedSegment (CmdPtr)) {
      VmAddr   = MachoReadLe64 (CmdPtr + 24U);
      FileOff  = MachoReadLe64 (CmdPtr + 40U);
      FileSize = MachoReadLe64 (CmdPtr + 48U);

      if (FileSize > 0ULL) {
        DstOff = VmAddr - Info.LowestVmAddr;
        CopyMem (DstBytes + (UINTN)DstOff, Bytes + (UINTN)FileOff, (UINTN)FileSize);
      }
    }

    Offset += CmdSize;
  }

  EntryOff = Info.EntryVmAddr - Info.LowestVmAddr;

  Result->PhysicalBase  = LoadPhysBase;
  Result->VirtualBase   = Info.LowestVmAddr + Slide;
  Result->ImageSize     = Info.ImageSize;
  Result->Slide         = Slide;
  Result->EntryVmAddr   = Info.EntryVmAddr + Slide;
  Result->EntryPhysAddr = LoadPhysBase + EntryOff;

  return RETURN_SUCCESS;
}
