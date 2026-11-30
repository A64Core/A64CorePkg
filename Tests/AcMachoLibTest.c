/** @file
  Host-side synthetic unit tests for AcMachoLib (ARM64/ARM64e Mach-O parsing and loading).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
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
WriteBe32 (OUT UINT8 *Ptr, IN UINT32 Val)
{
  Ptr[0] = (UINT8)((Val >> 24) & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 16) & 0xFFU);
  Ptr[2] = (UINT8)((Val >> 8) & 0xFFU);
  Ptr[3] = (UINT8)(Val & 0xFFU);
}

STATIC VOID
WriteBe64 (OUT UINT8 *Ptr, IN UINT64 Val)
{
  WriteBe32 (Ptr, (UINT32)(Val >> 32));
  WriteBe32 (Ptr + 4U, (UINT32)(Val & 0xFFFFFFFFULL));
}

STATIC UINTN
AppendSegment64 (OUT UINT8 *Buf, IN CONST CHAR8 *SegName, IN UINT64 VmAddr, IN UINT64 VmSize, IN UINT64 FileOff,
                 IN UINT64 FileSize, IN UINT32 MaxProt, IN UINT32 InitProt, IN UINT32 NumSects)
{
  UINT32 CmdSize;

  CmdSize = 72U + (NumSects * 80U);
  memset (Buf, 0, CmdSize);
  WriteLe32 (Buf + 0U, 0x19U); // LC_SEGMENT_64
  WriteLe32 (Buf + 4U, CmdSize);
  strncpy ((char *)(Buf + 8U), SegName, 16U);
  WriteLe64 (Buf + 24U, VmAddr);
  WriteLe64 (Buf + 32U, VmSize);
  WriteLe64 (Buf + 40U, FileOff);
  WriteLe64 (Buf + 48U, FileSize);
  WriteLe32 (Buf + 56U, MaxProt);
  WriteLe32 (Buf + 60U, InitProt);
  WriteLe32 (Buf + 64U, NumSects);
  return CmdSize;
}

STATIC VOID
WriteSection64 (OUT UINT8 *SectBuf, IN CONST CHAR8 *SectName, IN CONST CHAR8 *SegName, IN UINT64 Addr, IN UINT64 Size,
                IN UINT32 Offset, IN UINT32 Align, IN UINT32 Flags)
{
  memset (SectBuf, 0, 80U);
  strncpy ((char *)(SectBuf + 0U), SectName, 16U);
  strncpy ((char *)(SectBuf + 16U), SegName, 16U);
  WriteLe64 (SectBuf + 32U, Addr);
  WriteLe64 (SectBuf + 40U, Size);
  WriteLe32 (SectBuf + 48U, Offset);
  WriteLe32 (SectBuf + 52U, Align);
  WriteLe32 (SectBuf + 64U, Flags);
}

STATIC UINTN
AppendUnixThreadArm64 (OUT UINT8 *Buf, IN UINT64 EntryPc)
{
  UINT32 CmdSize;

  CmdSize = 8U + 8U + (68U * 4U);
  memset (Buf, 0, CmdSize);
  WriteLe32 (Buf + 0U, 0x5U); // LC_UNIXTHREAD
  WriteLe32 (Buf + 4U, CmdSize);
  WriteLe32 (Buf + 8U, 6U);   // ARM_THREAD_STATE64
  WriteLe32 (Buf + 12U, 68U); // ARM_THREAD_STATE64_COUNT
  WriteLe64 (Buf + 16U + 256U, EntryPc);
  return CmdSize;
}

STATIC UINTN
AppendFilesetEntry (OUT UINT8 *Buf, IN UINT64 VmAddr, IN UINT64 FileOff, IN CONST CHAR8 *EntryId)
{
  UINTN  IdLen;
  UINT32 CmdSize;

  IdLen   = strlen (EntryId) + 1U;
  CmdSize = (UINT32)((32U + IdLen + 7U) & ~7U);
  memset (Buf, 0, CmdSize);
  WriteLe32 (Buf + 0U, 0x80000035U); // LC_FILESET_ENTRY
  WriteLe32 (Buf + 4U, CmdSize);
  WriteLe64 (Buf + 8U, VmAddr);
  WriteLe64 (Buf + 16U, FileOff);
  WriteLe32 (Buf + 24U, 32U);
  memcpy (Buf + 32U, EntryId, IdLen);
  return CmdSize;
}

STATIC UINTN
AppendChainedFixupsCmd (OUT UINT8 *Buf, IN UINT32 DataOff, IN UINT32 DataSize)
{
  WriteLe32 (Buf + 0U, 0x80000034U); // LC_DYLD_CHAINED_FIXUPS
  WriteLe32 (Buf + 4U, 16U);
  WriteLe32 (Buf + 8U, DataOff);
  WriteLe32 (Buf + 12U, DataSize);
  return 16U;
}

/**
  Build a synthetic ARM64e MH_FILESET image into OutBuf and return its byte size.
**/
STATIC UINTN
BuildSynthFileset (OUT UINT8 *OutBuf, IN UINT32 CpuSubType, IN BOOLEAN OverlapSegments, IN BOOLEAN TruncateSegFile)
{
  CONST UINT64 BaseVm      = 0xFFFFFE0007000000ULL;
  CONST UINT64 TextExecVm  = BaseVm + 0x4000ULL;
  CONST UINT64 DataVm      = OverlapSegments ? (TextExecVm + 0x2000ULL) : (BaseVm + 0x8000ULL);
  CONST UINT64 LinkeditVm  = BaseVm + 0x10000ULL;
  CONST UINT32 TextExecOff = 0x1000U;
  CONST UINT32 DataOff     = 0x1800U;
  CONST UINT32 LinkeditOff = 0x1C00U;
  CONST UINT32 TotalSize   = 0x2000U;
  UINTN        CmdOff;
  UINT32       NumCmds;
  UINT8       *Fixups;

  memset (OutBuf, 0, TotalSize);
  CmdOff  = 32U;
  NumCmds = 0U;

  // Segment 1: __TEXT (contains Mach-O header)
  CmdOff += AppendSegment64 (OutBuf + CmdOff, "__TEXT", BaseVm, 0x4000ULL, 0ULL, 0x1000ULL, 5U, 5U, 0U);
  NumCmds++;

  // Segment 2: __TEXT_EXEC with __text section
  {
    UINTN SegStart = CmdOff;
    CmdOff += AppendSegment64 (OutBuf + CmdOff, "__TEXT_EXEC", TextExecVm, 0x4000ULL, TextExecOff,
                               TruncateSegFile ? 0x2000ULL : 0x800ULL, 5U, 5U, 1U);
    WriteSection64 (OutBuf + SegStart + 72U, "__text", "__TEXT_EXEC", TextExecVm + 0x40ULL, 0x100ULL,
                    TextExecOff + 0x40U, 2U, 0x80000400U);
    NumCmds++;
  }

  // Segment 3: __DATA with BSS tail (FileSize=0x200, VmSize=0x8000)
  CmdOff += AppendSegment64 (OutBuf + CmdOff, "__DATA", DataVm, 0x8000ULL, DataOff, 0x200ULL, 3U, 3U, 0U);
  NumCmds++;

  // Segment 4: __LINKEDIT carrying chained fixups
  CmdOff += AppendSegment64 (OutBuf + CmdOff, "__LINKEDIT", LinkeditVm, 0x4000ULL, LinkeditOff, 0x400ULL, 1U, 1U, 0U);
  NumCmds++;

  // LC_UNIXTHREAD pointing to TextExecVm + 0x40
  CmdOff += AppendUnixThreadArm64 (OutBuf + CmdOff, TextExecVm + 0x40ULL);
  NumCmds++;

  // Two synthetic LC_FILESET_ENTRY entries
  CmdOff += AppendFilesetEntry (OutBuf + CmdOff, BaseVm, 0ULL, "com.example.synth.kernel");
  NumCmds++;
  CmdOff += AppendFilesetEntry (OutBuf + CmdOff, TextExecVm, TextExecOff, "com.example.synth.driver");
  NumCmds++;

  // LC_DYLD_CHAINED_FIXUPS pointing inside __LINKEDIT
  CmdOff += AppendChainedFixupsCmd (OutBuf + CmdOff, LinkeditOff, 0x100U);
  NumCmds++;

  // Fill mach_header_64
  WriteLe32 (OutBuf + 0U, 0xFEEDFACFU);
  WriteLe32 (OutBuf + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (OutBuf + 8U, CpuSubType);
  WriteLe32 (OutBuf + 12U, AC_MACHO_FILETYPE_FILESET);
  WriteLe32 (OutBuf + 16U, NumCmds);
  WriteLe32 (OutBuf + 20U, (UINT32)(CmdOff - 32U));
  WriteLe32 (OutBuf + 24U, 0U);
  WriteLe32 (OutBuf + 28U, 0U);

  // Write synthetic code bytes at __TEXT_EXEC + 0x40
  OutBuf[TextExecOff + 0x40U] = 0xC0U;
  OutBuf[TextExecOff + 0x41U] = 0x03U;
  OutBuf[TextExecOff + 0x42U] = 0x5FU;
  OutBuf[TextExecOff + 0x43U] = 0xD6U; // RET

  // Write synthetic initialized data bytes in __DATA
  memcpy (OutBuf + DataOff, "SYNTH_DATA_MARKER", 17U);

  // Write synthetic dyld_chained_fixups_header + starts_in_image + starts_in_segment
  Fixups = OutBuf + LinkeditOff;
  WriteLe32 (Fixups + 0U, 0U);   // fixups_version = 0
  WriteLe32 (Fixups + 4U, 32U);  // starts_offset = 32
  WriteLe32 (Fixups + 8U, 128U); // imports_offset
  WriteLe32 (Fixups + 12U, 128U);
  // starts_in_image at Fixups + 32: seg_count = 2, seg_info_offset = [0, 16]
  WriteLe32 (Fixups + 32U, 2U);
  WriteLe32 (Fixups + 36U, 0U);
  WriteLe32 (Fixups + 40U, 16U);
  // starts_in_segment at Fixups + 32 + 16 = Fixups + 48
  WriteLe32 (Fixups + 48U, 24U);                                // size
  WriteLe16 (Fixups + 52U, 0x4000U);                            // page_size
  WriteLe16 (Fixups + 54U, AC_MACHO_CHAINED_PTR_ARM64E_KERNEL); // pointer_format = 7
  WriteLe64 (Fixups + 56U, 0x8000ULL);                          // segment_offset
  WriteLe32 (Fixups + 64U, 0U);                                 // max_valid_pointer
  WriteLe16 (Fixups + 68U, 1U);                                 // page_count
  WriteLe16 (Fixups + 70U, 0U);                                 // page_start[0]

  return TotalSize;
}

STATIC VOID
TestFilesetInspectLoadAndQuery (VOID)
{
  UINT8                       Img[0x2000];
  UINTN                       ImgSize;
  CONST VOID                 *SliceData;
  UINTN                       SliceSize;
  AC_MACHO_IMAGE_INFO         Info;
  AC_MACHO_SEGMENT_INFO       Seg;
  AC_MACHO_SECTION_INFO       Sect;
  AC_MACHO_FILESET_ENTRY_INFO Entry;
  UINT8                      *DstBuf;
  AC_MACHO_LOAD_RESULT        LoadRes;
  RETURN_STATUS               Status;
  UINTN                       Idx;

  ImgSize = BuildSynthFileset (Img, AC_MACHO_CPU_SUBTYPE_ARM64E | 0x80000000U, FALSE, FALSE);

  Status = AcMachoSelectSlice (Img, ImgSize, &SliceData, &SliceSize);
  assert (Status == RETURN_SUCCESS);
  assert ((SliceData == Img) && (SliceSize == ImgSize));

  Status = AcMachoInspect (SliceData, SliceSize, &Info);
  assert (Status == RETURN_SUCCESS);
  assert (Info.FileType == AC_MACHO_FILETYPE_FILESET);
  assert (Info.SegmentCount == 4U);
  assert (Info.FilesetEntryCount == 2U);
  assert (Info.LowestVmAddr == 0xFFFFFE0007000000ULL);
  assert (Info.HighestVmAddr == 0xFFFFFE0007014000ULL);
  assert (Info.ImageSize == 0x14000ULL);
  assert (Info.HasEntryPoint == TRUE);
  assert (Info.EntryVmAddr == 0xFFFFFE0007004040ULL);
  assert (Info.HasChainedFixups == TRUE);
  assert (Info.ChainedPointerFormat == AC_MACHO_CHAINED_PTR_ARM64E_KERNEL);

  // Query segment, section, and fileset entry
  Status = AcMachoFindSegment (SliceData, SliceSize, "__DATA", &Seg);
  assert (Status == RETURN_SUCCESS);
  assert ((strcmp (Seg.SegName, "__DATA") == 0) && (Seg.VmSize == 0x8000ULL) && (Seg.FileSize == 0x200ULL));

  Status = AcMachoFindSegment (SliceData, SliceSize, "__MISSING", &Seg);
  assert (Status == RETURN_NOT_FOUND);

  Status = AcMachoFindSection (SliceData, SliceSize, "__TEXT_EXEC", "__text", &Sect);
  assert (Status == RETURN_SUCCESS);
  assert ((strcmp (Sect.SectName, "__text") == 0) && (Sect.Addr == 0xFFFFFE0007004040ULL) && (Sect.Size == 0x100ULL));

  Status = AcMachoFindFilesetEntry (SliceData, SliceSize, "com.example.synth.driver", &Entry);
  assert (Status == RETURN_SUCCESS);
  assert ((strcmp (Entry.EntryId, "com.example.synth.driver") == 0) && (Entry.VmAddr == 0xFFFFFE0007004000ULL));

  // Load into pre-poisoned buffer with slide and verify BSS clearing & chained fixups preservation
  DstBuf = (UINT8 *)malloc ((size_t)Info.ImageSize);
  assert (DstBuf != NULL);
  memset (DstBuf, 0xAA, (size_t)Info.ImageSize);

  Status = AcMachoLoad (SliceData, SliceSize, 0x80200000ULL, 0x200000ULL, DstBuf, (UINTN)Info.ImageSize, &LoadRes);
  assert (Status == RETURN_SUCCESS);
  assert (LoadRes.PhysicalBase == 0x80200000ULL);
  assert (LoadRes.VirtualBase == 0xFFFFFE0007200000ULL);
  assert (LoadRes.ImageSize == 0x14000ULL);
  assert (LoadRes.EntryVmAddr == 0xFFFFFE0007204040ULL);
  assert (LoadRes.EntryPhysAddr == 0x80204040ULL);

  // Verify entry instruction bytes at offset 0x4040
  assert ((DstBuf[0x4040] == 0xC0U) && (DstBuf[0x4041] == 0x03U) && (DstBuf[0x4042] == 0x5FU) &&
          (DstBuf[0x4043] == 0xD6U));

  // Verify __DATA initialized prefix and zeroed BSS tail
  assert (memcmp (DstBuf + 0x8000U, "SYNTH_DATA_MARKER", 17U) == 0);
  for (Idx = 0x8200U; Idx < 0x10000U; Idx++) {
    assert (DstBuf[Idx] == 0U);
  }

  // Verify chained fixups header in __LINKEDIT was preserved intact
  assert (memcmp (DstBuf + 0x10000U, Img + 0x1C00U, 0x100U) == 0);

  // Verify RETURN_BUFFER_TOO_SMALL check
  Status = AcMachoLoad (SliceData, SliceSize, 0x80200000ULL, 0ULL, DstBuf, (UINTN)(Info.ImageSize - 1ULL), &LoadRes);
  assert (Status == RETURN_BUFFER_TOO_SMALL);

  free (DstBuf);
}

STATIC VOID
TestFatSelection (VOID)
{
  UINT8               Arm64Slice[0x2000];
  UINT8               Arm64eSlice[0x2000];
  UINT8               FatBuf[0x6000];
  CONST VOID         *Selected;
  UINTN               SelectedSize;
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;

  BuildSynthFileset (Arm64Slice, AC_MACHO_CPU_SUBTYPE_ARM64_V8, FALSE, FALSE);
  BuildSynthFileset (Arm64eSlice, AC_MACHO_CPU_SUBTYPE_ARM64E, FALSE, FALSE);

  // 32-bit FAT_MAGIC with X86_64 + ARM64_V8 + ARM64E -> must prefer ARM64E
  memset (FatBuf, 0, sizeof (FatBuf));
  WriteBe32 (FatBuf + 0U, 0xCAFEBABEU);
  WriteBe32 (FatBuf + 4U, 3U);

  // Arch 0: X86_64 (0x01000007)
  WriteBe32 (FatBuf + 8U, 0x01000007U);
  WriteBe32 (FatBuf + 12U, 3U);
  WriteBe32 (FatBuf + 16U, 0x1000U);
  WriteBe32 (FatBuf + 20U, 0x200U);

  // Arch 1: ARM64_V8
  WriteBe32 (FatBuf + 28U, AC_MACHO_CPU_TYPE_ARM64);
  WriteBe32 (FatBuf + 32U, AC_MACHO_CPU_SUBTYPE_ARM64_V8);
  WriteBe32 (FatBuf + 36U, 0x2000U);
  WriteBe32 (FatBuf + 40U, sizeof (Arm64Slice));
  memcpy (FatBuf + 0x2000U, Arm64Slice, sizeof (Arm64Slice));

  // Arch 2: ARM64E (with PTRAUTH ABI flag in top bit)
  WriteBe32 (FatBuf + 48U, AC_MACHO_CPU_TYPE_ARM64);
  WriteBe32 (FatBuf + 52U, AC_MACHO_CPU_SUBTYPE_ARM64E | 0x80000000U);
  WriteBe32 (FatBuf + 56U, 0x4000U);
  WriteBe32 (FatBuf + 60U, sizeof (Arm64eSlice));
  memcpy (FatBuf + 0x4000U, Arm64eSlice, sizeof (Arm64eSlice));

  Status = AcMachoSelectSlice (FatBuf, sizeof (FatBuf), &Selected, &SelectedSize);
  assert (Status == RETURN_SUCCESS);
  assert ((Selected == FatBuf + 0x4000U) && (SelectedSize == sizeof (Arm64eSlice)));
  assert (AcMachoInspect (Selected, SelectedSize, &Info) == RETURN_SUCCESS);
  assert ((Info.CpuSubType & AC_MACHO_CPU_SUBTYPE_MASK) == AC_MACHO_CPU_SUBTYPE_ARM64E);

  // 64-bit FAT_MAGIC_64 with only X86_64 + ARM64_V8 -> must fall back to ARM64_V8
  memset (FatBuf, 0, sizeof (FatBuf));
  WriteBe32 (FatBuf + 0U, 0xCAFEBABFU);
  WriteBe32 (FatBuf + 4U, 2U);

  WriteBe32 (FatBuf + 8U, 0x01000007U);
  WriteBe32 (FatBuf + 12U, 3U);
  WriteBe64 (FatBuf + 16U, 0x1000ULL);
  WriteBe64 (FatBuf + 24U, 0x200ULL);

  WriteBe32 (FatBuf + 40U, AC_MACHO_CPU_TYPE_ARM64);
  WriteBe32 (FatBuf + 44U, AC_MACHO_CPU_SUBTYPE_ARM64_V8);
  WriteBe64 (FatBuf + 48U, 0x2000ULL);
  WriteBe64 (FatBuf + 56U, sizeof (Arm64Slice));
  memcpy (FatBuf + 0x2000U, Arm64Slice, sizeof (Arm64Slice));

  Status = AcMachoSelectSlice (FatBuf, sizeof (FatBuf), &Selected, &SelectedSize);
  assert (Status == RETURN_SUCCESS);
  assert ((Selected == FatBuf + 0x2000U) && (SelectedSize == sizeof (Arm64Slice)));
}

STATIC VOID
TestExecuteWithPagezeroAndLcMain (VOID)
{
  UINT8               Img[0x1000];
  UINTN               CmdOff;
  AC_MACHO_IMAGE_INFO Info;
  RETURN_STATUS       Status;

  memset (Img, 0, sizeof (Img));
  CmdOff = 32U;

  // __PAGEZERO should be ignored
  CmdOff += AppendSegment64 (Img + CmdOff, "__PAGEZERO", 0ULL, 0x100000000ULL, 0ULL, 0ULL, 0U, 0U, 0U);
  // __TEXT starting at 0x100000000
  CmdOff += AppendSegment64 (Img + CmdOff, "__TEXT", 0x100000000ULL, 0x4000ULL, 0ULL, 0x800ULL, 5U, 5U, 0U);
  // LC_MAIN entryoff = 0x200
  WriteLe32 (Img + CmdOff + 0U, 0x80000028U);
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe64 (Img + CmdOff + 8U, 0x200ULL);
  CmdOff += 24U;

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64_V8);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 16U, 3U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  Status = AcMachoInspect (Img, sizeof (Img), &Info);
  assert (Status == RETURN_SUCCESS);
  assert (Info.SegmentCount == 1U);
  assert (Info.LowestVmAddr == 0x100000000ULL);
  assert (Info.ImageSize == 0x4000ULL);
  assert ((Info.HasEntryPoint == TRUE) && (Info.EntryVmAddr == 0x100000200ULL));
}

STATIC VOID
TestInvalidInputsRejected (VOID)
{
  UINT8               Bad[0x2000];
  CONST VOID         *Slice;
  UINTN               SliceSize;
  AC_MACHO_IMAGE_INFO Info;

  // Bad magic
  memset (Bad, 0, sizeof (Bad));
  assert (AcMachoSelectSlice (Bad, 64U, &Slice, &SliceSize) == RETURN_INVALID_PARAMETER);

  // Overlapping segments must be rejected
  BuildSynthFileset (Bad, AC_MACHO_CPU_SUBTYPE_ARM64E, TRUE, FALSE);
  assert (AcMachoInspect (Bad, sizeof (Bad), &Info) == RETURN_INVALID_PARAMETER);

  // Segment file bounds exceeding slice size must be rejected
  BuildSynthFileset (Bad, AC_MACHO_CPU_SUBTYPE_ARM64E, FALSE, TRUE);
  assert (AcMachoInspect (Bad, sizeof (Bad), &Info) == RETURN_INVALID_PARAMETER);

  // Unsupported CPU type (x86_64) must return RETURN_UNSUPPORTED
  BuildSynthFileset (Bad, AC_MACHO_CPU_SUBTYPE_ARM64E, FALSE, FALSE);
  WriteLe32 (Bad + 4U, 0x01000007U);
  assert (AcMachoSelectSlice (Bad, sizeof (Bad), &Slice, &SliceSize) == RETURN_UNSUPPORTED);
}

STATIC VOID
TestKernelPatchEngine (VOID)
{
  UINT8                   Img[0x6000];
  UINT8                   Loaded[0xC000];
  UINTN                   CmdOff;
  UINTN                   SubOff;
  AC_MACHO_LOAD_RESULT    LoadRes;
  AC_MACHO_KERNEL_VERSION Ver;
  AC_MACHO_PATCH_SPEC     Spec;
  UINT32                  Hits;

  memset (Img, 0, sizeof (Img));

  // Top-level fileset covering kernel (0x1000..0x2000 -> VA 0x7004000) and kext (0x2000..0x3000 -> VA 0x7008000)
  CmdOff = 32U;
  CmdOff +=
    AppendSegment64 (Img + CmdOff, "__TEXT_EXEC", 0xFFFFFE0007004000ULL, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 0U);
  CmdOff += AppendSegment64 (Img + CmdOff, "__PLK_TEXT_EXEC", 0xFFFFFE0007008000ULL, 0x4000ULL, 0x2000ULL, 0x1000ULL,
                             5U, 5U, 0U);
  CmdOff += AppendFilesetEntry (Img + CmdOff, 0xFFFFFE0007004000ULL, 0x1000ULL, "com.apple.kernel");
  CmdOff += AppendFilesetEntry (Img + CmdOff, 0xFFFFFE0007008000ULL, 0x2000ULL, "com.example.synthkext");
  CmdOff += AppendUnixThreadArm64 (Img + CmdOff, 0xFFFFFE0007004200ULL);

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_FILESET);
  WriteLe32 (Img + 16U, 5U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  // Sub-Mach-O 1: com.apple.kernel (MH_EXECUTE) at fileoff 0x1000
  SubOff = 0x1000U + 32U;
  SubOff +=
    AppendSegment64 (Img + SubOff, "__TEXT", 0xFFFFFE0007004000ULL, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 0U);
  WriteLe32 (Img + 0x1000U + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 0x1000U + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 0x1000U + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 0x1000U + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 0x1000U + 16U, 1U);
  WriteLe32 (Img + 0x1000U + 20U, (UINT32)(SubOff - (0x1000U + 32U)));

  // Place synthetic Darwin version banner and test instructions inside com.apple.kernel
  memcpy (Img + 0x1200U, "Darwin Kernel Version 25.1.0: Synth", 36U);
  WriteLe32 (Img + 0x1300U, 0xD50882A8U); // pattern 1
  WriteLe32 (Img + 0x1304U, 0xD50882A0U); // pattern 2 (different low bits)
  WriteLe32 (Img + 0x1308U, 0xD50882A9U); // pattern 3

  // Sub-Mach-O 2: com.example.synthkext (MH_KEXT_BUNDLE = 0xB) at fileoff 0x2000
  SubOff = 0x2000U + 32U;
  SubOff +=
    AppendSegment64 (Img + SubOff, "__TEXT", 0xFFFFFE0007008000ULL, 0x4000ULL, 0x2000ULL, 0x1000ULL, 5U, 5U, 0U);
  WriteLe32 (Img + 0x2000U + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 0x2000U + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 0x2000U + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 0x2000U + 12U, 0xBU);
  WriteLe32 (Img + 0x2000U + 16U, 1U);
  WriteLe32 (Img + 0x2000U + 20U, (UINT32)(SubOff - (0x2000U + 32U)));
  WriteLe32 (Img + 0x2300U, 0xD50882A8U); // same opcode in kext (isolated from "kernel")

  assert (AcMachoLoad (Img, sizeof (Img), 0x80000000ULL, 0ULL, Loaded, sizeof (Loaded), &LoadRes) == RETURN_SUCCESS);

  // 1. Parse Darwin version
  assert (AcMachoParseKernelVersion (Loaded, sizeof (Loaded), &Ver) == RETURN_SUCCESS);
  assert ((Ver.Major == 25U) && (Ver.Minor == 1U) && (Ver.Patch == 0U));
  assert (AcMachoKernelVersionInRange (&Ver, "24.0.0", "25.99.99") == TRUE);
  assert (AcMachoKernelVersionInRange (&Ver, "26.0.0", "") == FALSE);

  // 2. Masked patch targeting "kernel" with Skip=1, Count=1 -> only 2nd hit patched, kext untouched
  {
    CONST UINT8 FindBytes[4] = {0x20U, 0x82U, 0x08U, 0xD5U};
    CONST UINT8 MaskBytes[4] = {0x20U, 0xFFU, 0xFFU, 0xFFU};
    CONST UINT8 ReplBytes[4] = {0x1FU, 0x83U, 0x08U, 0xD5U};
    UINT32      W;

    memset (&Spec, 0, sizeof (Spec));
    Spec.Identifier  = "kernel";
    Spec.Arch        = "arm64";
    Spec.MinKernel   = "25.0.0";
    Spec.MaxKernel   = "25.9.9";
    Spec.Find        = FindBytes;
    Spec.FindSize    = 4U;
    Spec.Mask        = MaskBytes;
    Spec.MaskSize    = 4U;
    Spec.Replace     = ReplBytes;
    Spec.ReplaceSize = 4U;
    Spec.Skip        = 1U;
    Spec.Count       = 1U;

    assert (AcMachoApplyPatch (Img, sizeof (Img), Loaded, sizeof (Loaded), &Spec, &Ver, &Hits) == RETURN_SUCCESS);
    assert (Hits == 1U);

    memcpy (&W, Loaded + 0x300U, 4U);
    assert (W == 0xD50882A8U); // skipped
    memcpy (&W, Loaded + 0x304U, 4U);
    assert (W == 0xD508831FU); // patched
    memcpy (&W, Loaded + 0x308U, 4U);
    assert (W == 0xD50882A9U); // stopped by Count=1
    memcpy (&W, Loaded + 0x4300U, 4U);
    assert (W == 0xD50882A8U); // kext untouched
  }

  // 3. Target specific kext by bundle ID with ReplaceMask preserving high byte
  {
    CONST UINT8 FindBytes[4]  = {0xA8U, 0x82U, 0x08U, 0xD5U};
    CONST UINT8 ReplBytes[4]  = {0x1FU, 0x83U, 0x08U, 0x00U};
    CONST UINT8 RMaskBytes[4] = {0xFFU, 0xFFU, 0xFFU, 0x00U};
    UINT32      W;

    memset (&Spec, 0, sizeof (Spec));
    Spec.Identifier      = "com.example.synthkext";
    Spec.Arch            = "Any";
    Spec.Base            = "0x200";
    Spec.Limit           = 0x200U;
    Spec.Find            = FindBytes;
    Spec.FindSize        = 4U;
    Spec.Replace         = ReplBytes;
    Spec.ReplaceSize     = 4U;
    Spec.ReplaceMask     = RMaskBytes;
    Spec.ReplaceMaskSize = 4U;

    assert (AcMachoApplyPatch (Img, sizeof (Img), Loaded, sizeof (Loaded), &Spec, &Ver, &Hits) == RETURN_SUCCESS);
    assert (Hits == 1U);
    memcpy (&W, Loaded + 0x4300U, 4U);
    assert (W == 0xD508831FU);
  }

  // 4. Arch mismatch ("x86_64") must cleanly skip with 0 hits
  Spec.Arch = "x86_64";
  assert (AcMachoApplyPatch (Img, sizeof (Img), Loaded, sizeof (Loaded), &Spec, &Ver, &Hits) == RETURN_SUCCESS);
  assert (Hits == 0U);
}

STATIC VOID
TestGxfToHvcTranslation (VOID)
{
  UINT8                Img[0x1000];
  UINT8                Loaded[0x8000];
  UINTN                CmdOff;
  AC_MACHO_LOAD_RESULT LoadRes;
  UINT32               Count;
  UINT32               W;

  memset (Img, 0, sizeof (Img));
  memset (Loaded, 0, sizeof (Loaded));
  CmdOff = 32U;

  // Executable __TEXT (InitProt = 5 = R|X) at 0x100000000, fileoff 0, size 0x800
  CmdOff += AppendSegment64 (Img + CmdOff, "__TEXT", 0x100000000ULL, 0x4000ULL, 0ULL, 0x800ULL, 5U, 5U, 0U);
  // Non-executable __DATA (InitProt = 3 = R|W) at 0x100004000, fileoff 0x800, size 0x400
  CmdOff += AppendSegment64 (Img + CmdOff, "__DATA", 0x100004000ULL, 0x4000ULL, 0x800ULL, 0x400ULL, 3U, 3U, 0U);
  // LC_MAIN entryoff = 0x400
  WriteLe32 (Img + CmdOff + 0U, 0x80000028U);
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe64 (Img + CmdOff + 8U, 0x400ULL);
  CmdOff += 24U;

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 16U, 3U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  // Aligned GXF instructions in __TEXT_EXEC
  WriteLe32 (Img + 0x400U, 0x00201420U); // GENTER #0 -> HVC #0x4700 (0xD408E002)
  WriteLe32 (Img + 0x404U, 0x00201421U); // GENTER #1 -> HVC #0x4701 (0xD408E022)
  WriteLe32 (Img + 0x408U, 0x00201422U); // GENTER #2 -> HVC #0x4702 (0xD408E042)
  WriteLe32 (Img + 0x40CU, 0x00201400U); // GEXIT     -> HVC #0x47FF (0xD408FFE2)
  // Unaligned GEXIT byte pattern across 0x412..0x415 must NOT be touched
  WriteLe32 (Img + 0x410U, 0x1400AAAAU);
  WriteLe32 (Img + 0x414U, 0xBBBB0020U);
  // GENTER #0 inside non-executable __DATA must NOT be touched
  WriteLe32 (Img + 0x800U, 0x00201420U);

  assert (AcMachoLoad (Img, sizeof (Img), 0x20000000ULL, 0ULL, Loaded, sizeof (Loaded), &LoadRes) == RETURN_SUCCESS);
  assert (AcMachoTranslateGxfToHvc (Img, sizeof (Img), Loaded, sizeof (Loaded), &Count) == RETURN_SUCCESS);
  assert (Count == 4U);

  memcpy (&W, Loaded + 0x400U, 4U);
  assert (W == 0xD408E002U);
  memcpy (&W, Loaded + 0x404U, 4U);
  assert (W == 0xD408E022U);
  memcpy (&W, Loaded + 0x408U, 4U);
  assert (W == 0xD408E042U);
  memcpy (&W, Loaded + 0x40CU, 4U);
  assert (W == 0xD408FFE2U);
  memcpy (&W, Loaded + 0x410U, 4U);
  assert (W == 0x1400AAAAU);
  memcpy (&W, Loaded + 0x414U, 4U);
  assert (W == 0xBBBB0020U);
  memcpy (&W, Loaded + 0x4000U, 4U);
  assert (W == 0x00201420U);
}

STATIC VOID
TestUndefHvcHookInstallation (VOID)
{
  UINT8                Img[0x1000];
  UINT8                Loaded[0x4000];
  UINTN                CmdOff;
  AC_MACHO_LOAD_RESULT LoadRes;
  BOOLEAN              Installed;
  UINT32               W;

  memset (Img, 0, sizeof (Img));
  memset (Loaded, 0, sizeof (Loaded));
  CmdOff = 32U;

  CmdOff += AppendSegment64 (Img + CmdOff, "__TEXT", 0x100000000ULL, 0x4000ULL, 0ULL, 0x800ULL, 5U, 5U, 0U);
  WriteLe32 (Img + CmdOff + 0U, 0x80000028U);
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe64 (Img + CmdOff + 8U, 0x400ULL);
  CmdOff += 24U;

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 16U, 2U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  // Synthetic AArch32-only branch `tbnz w8, #4, #32` at 0x4A8 (Pos - 92)
  WriteLe32 (Img + 0x4A8U, 0x37200108U);
  // Preceding `cbz w0, +256` at 0x500 -> epilogue at 0x600
  WriteLe32 (Img + 0x500U, 0x34000800U);
  // 10-word undef dispatcher signature at 0x504..0x528
  WriteLe32 (Img + 0x504U, 0xB9400268U);
  WriteLe32 (Img + 0x508U, 0x7100511FU);
  WriteLe32 (Img + 0x50CU, 0x52802208U);
  WriteLe32 (Img + 0x510U, 0x52800909U);
  WriteLe32 (Img + 0x514U, 0x9A880128U);
  WriteLe32 (Img + 0x518U, 0x8B08026AU);
  WriteLe32 (Img + 0x51CU, 0xB94027E8U);
  WriteLe32 (Img + 0x520U, 0x121F7909U);
  WriteLe32 (Img + 0x524U, 0x3940014AU);
  WriteLe32 (Img + 0x528U, 0x721E055FU);
  // Trailing `b.eq +360` at 0x52C
  WriteLe32 (Img + 0x52CU, 0x54000B40U);
  // Synthetic `add x1, x1, #4; str x1, [x0, #264]; bl 0x400` at 0x5D8..0x5E0
  WriteLe32 (Img + 0x5D8U, 0x91001021U);
  WriteLe32 (Img + 0x5DCU, 0xF9008401U);
  WriteLe32 (Img + 0x5E0U, 0x97FFFF88U); // 0x5E0 - 0x1E0 = 0x400

  assert (AcMachoLoad (Img, sizeof (Img), 0x20000000ULL, 0ULL, Loaded, sizeof (Loaded), &LoadRes) == RETURN_SUCCESS);
  assert (AcMachoInstallUndefHvcHook (Img, sizeof (Img), Loaded, sizeof (Loaded), &Installed) == RETURN_SUCCESS);
  assert (Installed == TRUE);

  memcpy (&W, Loaded + 0x4A8U, 4U);
  assert (W == 0xD503201FU); // AArch32 branch neutralized to nop
  memcpy (&W, Loaded + 0x50CU, 4U);
  assert (W == 0xD40BFFE2U); // hvc #0x5FFF
  memcpy (&W, Loaded + 0x510U, 4U);
  assert (W == 0x35FFFDC0U); // cbnz w0, #-72 -> HelperPos (0x4C8)
  memcpy (&W, Loaded + 0x4E4U, 4U);
  assert (W == 0x97FFFFC7U); // bl 0x400 from 0x4E4 (-0xE4 = -57 insns = 0x3FFFFC7)
  memcpy (&W, Loaded + 0x4E8U, 4U);
  assert (W == 0x14000046U); // b 0x600 from 0x4E8 (+0x118 = +70 insns = 0x46)
  memcpy (&W, Loaded + 0x52CU, 4U);
  assert (W == 0x54000B40U); // original b.eq preserved
}

STATIC int gKextLiveAllocs = 0;

STATIC VOID *EFIAPI
KextTestAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  gKextLiveAllocs++;
  return malloc ((size_t)Size);
}

STATIC VOID EFIAPI
KextTestFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    gKextLiveAllocs--;
    free (Buffer);
  }
}

STATIC UINT32
ReadLe32Test (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC UINT64
ReadLe64Test (IN CONST UINT8 *Ptr)
{
  return ((UINT64)ReadLe32Test (Ptr)) | (((UINT64)ReadLe32Test (Ptr + 4U)) << 32);
}

STATIC UINTN
AppendSymtabCmd (OUT UINT8 *Buf, IN UINT32 SymOff, IN UINT32 NumSyms, IN UINT32 StrOff, IN UINT32 StrSize)
{
  WriteLe32 (Buf + 0U, 0x2U); // LC_SYMTAB
  WriteLe32 (Buf + 4U, 24U);
  WriteLe32 (Buf + 8U, SymOff);
  WriteLe32 (Buf + 12U, NumSyms);
  WriteLe32 (Buf + 16U, StrOff);
  WriteLe32 (Buf + 20U, StrSize);
  return 24U;
}

STATIC VOID
WriteNlist64 (OUT UINT8 *Buf, IN UINT32 StrX, IN UINT8 Type, IN UINT8 Sect, IN UINT16 Desc, IN UINT64 Value)
{
  WriteLe32 (Buf + 0U, StrX);
  Buf[4U] = Type;
  Buf[5U] = Sect;
  WriteLe16 (Buf + 6U, Desc);
  WriteLe64 (Buf + 8U, Value);
}

STATIC VOID
TestKextInjection (VOID)
{
  CONST UINT64                BaseVm          = 0xFFFFFE0007000000ULL;
  CONST UINT64                TextExecVm      = BaseVm + 0x4000ULL;
  CONST UINT64                PrelinkInfoVm   = BaseVm + 0x8000ULL;
  CONST UINT64                DataVm          = BaseVm + 0x10000ULL;
  CONST UINT64                LinkeditVm      = BaseVm + 0x14000ULL;
  CONST UINT64                KernelIOLogVm   = TextExecVm + 0x200ULL;
  CONST CHAR8                 BasePrelink[]   = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                                "<plist version=\"1.0\"><dict>"
                                                "<key>_PrelinkInfoDictionary</key><array></array>"
                                                "</dict></plist>\n";
  CONST CHAR8                 DrvPlist[]      = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                                "<plist version=\"1.0\"><dict>"
                                                "<key>CFBundleIdentifier</key><string>com.example.synthdrv</string>"
                                                "<key>CFBundleExecutable</key><string>SynthDrv</string>"
                                                "<key>OSBundleLibraries</key><dict>"
                                                "<key>com.apple.kpi.libkern</key><string>20.0</string>"
                                                "</dict></dict></plist>\n";
  CONST CHAR8                 CodelessPlist[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                                "<plist version=\"1.0\"><dict>"
                                                "<key>CFBundleIdentifier</key><string>com.example.codeless</string>"
                                                "</dict></plist>\n";
  UINT8                      *KcBuf;
  UINT8                      *KextBuf;
  UINT8                      *LoadedBuf;
  UINTN                       CmdOff;
  UINTN                       SubOff;
  UINTN                       SegStart;
  UINT32                      NumCmds;
  UINT8                      *Fixups;
  AC_MACHO_KEXT_INPUT         Inputs[2];
  AC_MACHO_KEXT_PLAN          Plan;
  AC_MACHO_LOAD_RESULT        LoadRes;
  AC_MACHO_MEM_OPS            MemOps;
  AC_MACHO_FILESET_ENTRY_INFO FsEntry;
  AC_MACHO_SEGMENT_INFO       SegInfo;
  UINT32                      InjectedCount;
  UINT32                      AdrpInsn;
  INT64                       AdrpImm;
  UINT64                      AdrpTarget;
  UINT64                      Slot0;
  UINT64                      Slot1;
  UINT64                      NewKextTextVm;
  UINT64                      NewKextExecVm;
  UINT64                      NewKextDataVm;
  CONST CHAR8                *XmlBase;

  KcBuf   = (UINT8 *)calloc (1U, 0x5000U);
  KextBuf = (UINT8 *)calloc (1U, 0x4000U);
  assert ((KcBuf != NULL) && (KextBuf != NULL));

  // Build synthetic ARM64e MH_FILESET matching BootKC layout:
  // __TEXT (0x7000000), __TEXT_EXEC (0x7004000), __PRELINK_INFO (0x7008000..0x7010000),
  // __DATA (0x7010000), __LINKEDIT (0x7014000)
  CmdOff  = 32U;
  NumCmds = 0U;
  CmdOff += AppendSegment64 (KcBuf + CmdOff, "__TEXT", BaseVm, 0x4000ULL, 0ULL, 0x1000ULL, 5U, 5U, 0U);
  NumCmds++;
  CmdOff += AppendSegment64 (KcBuf + CmdOff, "__TEXT_EXEC", TextExecVm, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 0U);
  NumCmds++;

  SegStart = CmdOff;
  CmdOff +=
    AppendSegment64 (KcBuf + CmdOff, "__PRELINK_INFO", PrelinkInfoVm, 0x8000ULL, 0x2000ULL, 0x1000ULL, 1U, 1U, 1U);
  WriteSection64 (KcBuf + SegStart + 72U, "__info", "__PRELINK_INFO", PrelinkInfoVm, (UINT64)sizeof (BasePrelink),
                  0x2000U, 0U, 0U);
  NumCmds++;

  CmdOff += AppendSegment64 (KcBuf + CmdOff, "__DATA", DataVm, 0x4000ULL, 0x3000ULL, 0x1000ULL, 3U, 3U, 0U);
  NumCmds++;
  CmdOff += AppendSegment64 (KcBuf + CmdOff, "__LINKEDIT", LinkeditVm, 0x4000ULL, 0x4000ULL, 0x1000ULL, 1U, 1U, 0U);
  NumCmds++;
  CmdOff += AppendUnixThreadArm64 (KcBuf + CmdOff, TextExecVm + 0x100ULL);
  NumCmds++;
  CmdOff += AppendFilesetEntry (KcBuf + CmdOff, TextExecVm, 0x1000ULL, "com.apple.kernel");
  NumCmds++;
  CmdOff += AppendChainedFixupsCmd (KcBuf + CmdOff, 0x4200U, 0x80U);
  NumCmds++;

  WriteLe32 (KcBuf + 0U, 0xFEEDFACFU);
  WriteLe32 (KcBuf + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (KcBuf + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (KcBuf + 12U, AC_MACHO_FILETYPE_FILESET);
  WriteLe32 (KcBuf + 16U, NumCmds);
  WriteLe32 (KcBuf + 20U, (UINT32)(CmdOff - 32U));

  // Sub-Mach-O: com.apple.kernel at fileoff 0x1000 (VA TextExecVm), with LC_SYMTAB exporting _IOLog
  SubOff = 0x1000U + 32U;
  SubOff += AppendSegment64 (KcBuf + SubOff, "__TEXT_EXEC", TextExecVm, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 0U);
  SubOff += AppendSegment64 (KcBuf + SubOff, "__LINKEDIT", LinkeditVm, 0x4000ULL, 0x4000ULL, 0x1000ULL, 1U, 1U, 0U);
  SubOff += AppendSymtabCmd (KcBuf + SubOff, 0x4000U, 1U, 0x4100U, 0x20U);
  WriteLe32 (KcBuf + 0x1000U + 0U, 0xFEEDFACFU);
  WriteLe32 (KcBuf + 0x1000U + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (KcBuf + 0x1000U + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (KcBuf + 0x1000U + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (KcBuf + 0x1000U + 16U, 3U);
  WriteLe32 (KcBuf + 0x1000U + 20U, (UINT32)(SubOff - (0x1000U + 32U)));

  // Kernel symbol table in __LINKEDIT (fileoff 0x4000, strtab 0x4100)
  WriteNlist64 (KcBuf + 0x4000U, 1U, 0x0FU, 1U, 0U, KernelIOLogVm);
  memcpy (KcBuf + 0x4101U, "_IOLog", 7U);

  // __PRELINK_INFO/__info XML at fileoff 0x2000
  memcpy (KcBuf + 0x2000U, BasePrelink, sizeof (BasePrelink));

  // Existing chained fixup in __DATA (fileoff 0x3000) and top-level LC_DYLD_CHAINED_FIXUPS (fileoff 0x4200)
  // ptr_fmt = 8 (64_KERNEL_CACHE): target = 0x4100 (offset from BaseVm), next = 0
  WriteLe64 (KcBuf + 0x3000U, 0x4100ULL);
  Fixups = KcBuf + 0x4200U;
  WriteLe32 (Fixups + 0U, 0U);
  WriteLe32 (Fixups + 4U, 32U);
  WriteLe32 (Fixups + 8U, 128U);
  WriteLe32 (Fixups + 12U, 128U);
  // starts_in_image: 5 segments (0..4), seg 3 (__DATA) has starts at +24
  WriteLe32 (Fixups + 32U, 5U);
  WriteLe32 (Fixups + 36U, 0U);
  WriteLe32 (Fixups + 40U, 0U);
  WriteLe32 (Fixups + 44U, 0U);
  WriteLe32 (Fixups + 48U, 24U);
  WriteLe32 (Fixups + 52U, 0U);
  // starts_in_segment at Fixups + 56
  WriteLe32 (Fixups + 56U, 24U);
  WriteLe16 (Fixups + 60U, 0x4000U);
  WriteLe16 (Fixups + 62U, AC_MACHO_CHAINED_PTR_64_KERNEL_CACHE);
  WriteLe64 (Fixups + 64U, 0x10000ULL); // DataVm - BaseVm
  WriteLe32 (Fixups + 72U, 0U);
  WriteLe16 (Fixups + 76U, 1U);
  WriteLe16 (Fixups + 78U, 0U);

  // Build synthetic ARM64e MH_KEXT_BUNDLE:
  // __TEXT (0x0000..0x4000), __TEXT_EXEC (0x4000..0x8000), __DATA (0x8000..0xC000), __LINKEDIT (0xC000..0x10000)
  CmdOff  = 32U;
  NumCmds = 0U;
  CmdOff += AppendSegment64 (KextBuf + CmdOff, "__TEXT", 0x0000ULL, 0x4000ULL, 0x0000ULL, 0x1000ULL, 5U, 5U, 0U);
  NumCmds++;

  SegStart = CmdOff;
  CmdOff += AppendSegment64 (KextBuf + CmdOff, "__TEXT_EXEC", 0x4000ULL, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 1U);
  WriteSection64 (KextBuf + SegStart + 72U, "__text", "__TEXT_EXEC", 0x4000ULL, 0x20ULL, 0x1000U, 2U, 0x80000400U);
  NumCmds++;

  CmdOff += AppendSegment64 (KextBuf + CmdOff, "__DATA", 0x8000ULL, 0x4000ULL, 0x2000ULL, 0x1000ULL, 3U, 3U, 0U);
  NumCmds++;
  CmdOff += AppendSegment64 (KextBuf + CmdOff, "__LINKEDIT", 0xC000ULL, 0x4000ULL, 0x3000ULL, 0x1000ULL, 1U, 1U, 0U);
  NumCmds++;
  CmdOff += AppendSymtabCmd (KextBuf + CmdOff, 0x3000U, 1U, 0x3100U, 0x20U);
  NumCmds++;
  CmdOff += AppendChainedFixupsCmd (KextBuf + CmdOff, 0x3200U, 0x100U);
  NumCmds++;

  WriteLe32 (KextBuf + 0U, 0xFEEDFACFU);
  WriteLe32 (KextBuf + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (KextBuf + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (KextBuf + 12U, AC_MACHO_FILETYPE_KEXT_BUNDLE);
  WriteLe32 (KextBuf + 16U, NumCmds);
  WriteLe32 (KextBuf + 20U, (UINT32)(CmdOff - 32U));

  // Kext __TEXT_EXEC __text (at 0x1000, VA 0x4000):
  //   0x4000: ADRP x0, #0x4000 -> targets 0x8000 (__DATA): imm = +4 (immhi=1, immlo=0) -> 0x90000020
  //   0x4004: RET (0xD65F03C0)
  WriteLe32 (KextBuf + 0x1000U, 0x90000020U);
  WriteLe32 (KextBuf + 0x1004U, 0xD65F03C0U);

  // Kext __DATA (fileoff 0x2000, VA 0x8000):
  //   +0x000: ptr_fmt=7 auth bind (auth=1, bind=1, next=2 (+8B), key=0, addrDiv=0, div=0x1234, ordinal=0)
  //   +0x008: ptr_fmt=7 unauth rebase (auth=0, bind=0, next=0, target=0x4000)
  WriteLe64 (KextBuf + 0x2000U, (1ULL << 63) | (1ULL << 62) | (2ULL << 51) | (0x1234ULL << 32) | 0ULL);
  WriteLe64 (KextBuf + 0x2008U, 0x4000ULL);

  // Kext symtab exporting _kmod_info at 0x8100
  WriteNlist64 (KextBuf + 0x3000U, 1U, 0x0FU, 1U, 0U, 0x8100ULL);
  memcpy (KextBuf + 0x3101U, "_kmod_info", 11U);

  // Kext chained fixups (fileoff 0x3200): 4 segments, seg 2 (__DATA) has fmt=7 starts at page 0 offset 0
  Fixups = KextBuf + 0x3200U;
  WriteLe32 (Fixups + 0U, 0U);
  WriteLe32 (Fixups + 4U, 32U);    // starts_offset
  WriteLe32 (Fixups + 8U, 0x80U);  // imports_offset
  WriteLe32 (Fixups + 12U, 0x90U); // symbols_offset
  WriteLe32 (Fixups + 16U, 1U);    // imports_count = 1
  WriteLe32 (Fixups + 20U, 1U);    // DYLD_CHAINED_IMPORT
  WriteLe32 (Fixups + 24U, 0U);    // symbols_format = 0
  // starts_in_image at +32: 4 segments
  WriteLe32 (Fixups + 32U, 4U);
  WriteLe32 (Fixups + 36U, 0U);
  WriteLe32 (Fixups + 40U, 0U);
  WriteLe32 (Fixups + 44U, 20U);
  WriteLe32 (Fixups + 48U, 0U);
  // starts_in_segment at +52
  WriteLe32 (Fixups + 52U, 24U);
  WriteLe16 (Fixups + 56U, 0x1000U); // 4 KiB pages
  WriteLe16 (Fixups + 58U, AC_MACHO_CHAINED_PTR_ARM64E_KERNEL);
  WriteLe64 (Fixups + 60U, 0x2000ULL); // __DATA FileOff
  WriteLe32 (Fixups + 68U, 0U);
  WriteLe16 (Fixups + 72U, 1U);
  WriteLe16 (Fixups + 74U, 0U);
  // imports[0]: name_offset = 1
  WriteLe32 (Fixups + 0x80U, (1U << 9));
  memcpy (Fixups + 0x91U, "_IOLog", 7U);

  memset (Inputs, 0, sizeof (Inputs));
  Inputs[0].BundlePath    = "SynthDrv.kext";
  Inputs[0].ExecutableRel = "Contents/MacOS/SynthDrv";
  Inputs[0].PlistData     = DrvPlist;
  Inputs[0].PlistSize     = sizeof (DrvPlist) - 1U;
  Inputs[0].MachoData     = KextBuf;
  Inputs[0].MachoSize     = 0x4000U;

  Inputs[1].BundlePath = "Codeless.kext";
  Inputs[1].PlistData  = CodelessPlist;
  Inputs[1].PlistSize  = sizeof (CodelessPlist) - 1U;

  assert (AcMachoPlanKextInjection (KcBuf, 0x5000U, Inputs, 2U, NULL, &Plan) == RETURN_SUCCESS);
  assert (Plan.ActiveKextCount == 2U);
  assert (Plan.ExtraExecBytes == 0x8000ULL);
  assert (Plan.ExtraDataBytes == 0x4000ULL);
  assert (Plan.NewImageSize > 0x18000ULL);

  LoadedBuf = (UINT8 *)calloc (1U, (size_t)Plan.NewImageSize);
  assert (LoadedBuf != NULL);
  assert (AcMachoLoad (KcBuf, 0x5000U, 0x80000000ULL, 0ULL, LoadedBuf, (UINTN)Plan.NewImageSize, &LoadRes) ==
          RETURN_SUCCESS);

  MemOps.Alloc   = KextTestAlloc;
  MemOps.Free    = KextTestFree;
  MemOps.Context = NULL;
  InjectedCount  = 0U;
  assert (AcMachoInjectKexts (&MemOps, KcBuf, 0x5000U, LoadedBuf, (UINTN)Plan.NewImageSize, Inputs, 2U, NULL, &Plan,
                              &InjectedCount) == RETURN_SUCCESS);
  assert (InjectedCount == 2U);
  assert (gKextLiveAllocs == 0);

  // Verify LC_FILESET_ENTRY for injected kext
  NewKextTextVm = PrelinkInfoVm;             // 0x7008000
  NewKextExecVm = PrelinkInfoVm + 0x4000ULL; // 0x700C000
  NewKextDataVm = DataVm + 0x4000ULL;        // 0x7014000

  assert (AcMachoFindFilesetEntry (LoadedBuf, (UINTN)Plan.NewImageSize, "com.example.synthdrv", &FsEntry) ==
          RETURN_SUCCESS);
  assert (FsEntry.VmAddr == NewKextTextVm);

  // Verify cross-segment ADRP in injected __TEXT_EXEC now targets NewKextDataVm
  AdrpInsn = ReadLe32Test (LoadedBuf + (UINTN)(NewKextExecVm - BaseVm));
  assert ((AdrpInsn & 0x9F00001FU) == 0x90000000U); // ADRP x0, ...
  AdrpImm = (INT64)((((AdrpInsn >> 5) & 0x7FFFFU) << 2) | ((AdrpInsn >> 29) & 0x3U));
  if ((AdrpImm & (1LL << 20)) != 0) {
    AdrpImm |= ~((1LL << 21) - 1LL);
  }

  AdrpTarget = (NewKextExecVm & ~0xFFFULL) + (UINT64)(AdrpImm * 0x1000LL);
  assert (AdrpTarget == NewKextDataVm);

  // Verify converted ptr_fmt=8 chained fixups in injected __DATA
  Slot0 = ReadLe64Test (LoadedBuf + (UINTN)(NewKextDataVm - BaseVm));
  Slot1 = ReadLe64Test (LoadedBuf + (UINTN)(NewKextDataVm - BaseVm) + 8U);
  // Slot0: auth=1, key=0, addrDiv=0, div=0x1234, next=2 (+8B), target = KernelIOLogVm - BaseVm
  assert ((Slot0 & 0x3FFFFFFFULL) == (KernelIOLogVm - BaseVm));
  assert (((Slot0 >> 63) & 1ULL) == 1ULL);
  assert (((Slot0 >> 32) & 0xFFFFULL) == 0x1234ULL);
  assert (((Slot0 >> 51) & 0xFFFULL) == 2ULL);
  // Slot1: auth=0, next=0, target = NewKextExecVm - BaseVm
  assert ((Slot1 & 0x3FFFFFFFULL) == (NewKextExecVm - BaseVm));
  assert (((Slot1 >> 63) & 1ULL) == 0ULL);
  assert (((Slot1 >> 51) & 0xFFFULL) == 0ULL);

  // Verify relocated __PRELINK_INFO contains both injected bundle IDs and _PrelinkKmodInfo
  assert (AcMachoFindSegment (LoadedBuf, (UINTN)Plan.NewImageSize, "__PRELINK_INFO", &SegInfo) == RETURN_SUCCESS);
  assert (SegInfo.VmAddr > NewKextDataVm);
  XmlBase = (CONST CHAR8 *)(LoadedBuf + (UINTN)(SegInfo.VmAddr - BaseVm));
  assert (strstr (XmlBase, "com.example.synthdrv") != NULL);
  assert (strstr (XmlBase, "_PrelinkKmodInfo") != NULL);
  assert (strstr (XmlBase, "com.example.codeless") != NULL);

  free (LoadedBuf);
  free (KextBuf);
  free (KcBuf);
}

STATIC VOID
TestPauthKeysOffPatch (VOID)
{
  CONST UINT64         BaseVm     = 0xFFFFFE0007000000ULL;
  CONST UINT64         TextExecVm = BaseVm + 0x4000ULL;
  CONST UINTN          SliceSize  = 0x5000U;
  CONST UINTN          LoadedSize = 0x8000U;
  UINT8               *SliceBuf;
  UINT8               *LoadedBuf;
  UINTN                CmdOff;
  UINT32               NumCmds;
  UINTN                S;
  STATIC CONST UINT32  kEl0Slots[4] = {0x400U, 0x480U, 0x500U, 0x580U};
  AC_MACHO_LOAD_RESULT LoadRes;
  BOOLEAN              Installed;
  UINT32               Insn;

  SliceBuf  = (UINT8 *)calloc (1U, SliceSize);
  LoadedBuf = (UINT8 *)calloc (1U, LoadedSize);
  assert ((SliceBuf != NULL) && (LoadedBuf != NULL));

  CmdOff  = 32U;
  NumCmds = 0U;
  CmdOff += AppendSegment64 (SliceBuf + CmdOff, "__TEXT", BaseVm, 0x4000ULL, 0ULL, 0x1000ULL, 5U, 5U, 0U);
  NumCmds++;
  CmdOff += AppendSegment64 (SliceBuf + CmdOff, "__TEXT_EXEC", TextExecVm, 0x4000ULL, 0x1000ULL, 0x4000ULL, 5U, 5U, 0U);
  NumCmds++;
  CmdOff += AppendUnixThreadArm64 (SliceBuf + CmdOff, TextExecVm);
  NumCmds++;

  WriteLe32 (SliceBuf + 0U, 0xFEEDFACFU);
  WriteLe32 (SliceBuf + 4U, 0x0100000CU);
  WriteLe32 (SliceBuf + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (SliceBuf + 12U, AC_MACHO_FILETYPE_FILESET);
  WriteLe32 (SliceBuf + 16U, NumCmds);
  WriteLe32 (SliceBuf + 20U, (UINT32)(CmdOff - 32U));

  /* Populate synthetic VBAR_EL1 at TextExec + 0x0000 (file offset 0x1000). */
  for (S = 0U; S < 4U; S++) {
    UINTN SlotOff = 0x1000U + kEl0Slots[S];
    UINTN N;
    /* b +0x400 (to handler at +0x800..+0x980) */
    WriteLe32 (SliceBuf + SlotOff, 0x14000100U);
    for (N = 1U; N < 10U; N++) {
      WriteLe32 (SliceBuf + SlotOff + (N * 4U), 0xD503201FU); /* nop */
    }
  }

  /* Populate synthetic exception_return_dispatch at TextExec + 0x1000 (file offset 0x2000). */
  WriteLe32 (SliceBuf + 0x2000U, 0xD5384002U); /* mrs  x2, spsr_el1 */
  WriteLe32 (SliceBuf + 0x2004U, 0x927E0442U); /* and  x2, x2, #0xc */
  WriteLe32 (SliceBuf + 0x2008U, 0xF100005FU); /* cmp  x2, #0 */
  WriteLe32 (SliceBuf + 0x200CU, 0x54000101U); /* b.ne +0x20 */
  WriteLe32 (SliceBuf + 0x2010U, 0xD538D082U); /* mrs  x2, tpidr_el1 */
  WriteLe32 (SliceBuf + 0x2014U, 0xB940F841U); /* ldr  w1, [x2, #0xf8] */
  WriteLe32 (SliceBuf + 0x2018U, 0x36000041U); /* tbz  w1, #0, +8 */
  WriteLe32 (SliceBuf + 0x201CU, 0x14000004U); /* b    +0x10 (restore at +0x102c) */

  /* Populate synthetic pmap_switch SCTLR_EL1 PAC clear at TextExec + 0x2000 (file offset 0x3000). */
  WriteLe32 (SliceBuf + 0x3000U, 0x92840009U); /* movn x9, #0x2000 */
  WriteLe32 (SliceBuf + 0x3004U, 0xF2A6FFE9U); /* movk x9, #0x37ff, lsl #16 */
  WriteLe32 (SliceBuf + 0x3008U, 0x8A090108U); /* and  x8, x8, x9 */
  WriteLe32 (SliceBuf + 0x300CU, 0x14000003U); /* b    +12 */
  WriteLe32 (SliceBuf + 0x3010U, 0x3700006AU); /* tbnz w10, #0, +12 */
  WriteLe32 (SliceBuf + 0x3014U, 0xAA090108U); /* orr  x8, x8, x9 */
  WriteLe32 (SliceBuf + 0x3018U, 0xD5181008U); /* msr  sctlr_el1, x8 */

  assert (AcMachoLoad (SliceBuf, SliceSize, 0x80000000ULL, 0ULL, LoadedBuf, LoadedSize, &LoadRes) == RETURN_SUCCESS);

  Installed = FALSE;
  assert (AcMachoPatchPauthKeysOff (SliceBuf, SliceSize, LoadedBuf, LoadedSize, &Installed) == RETURN_SUCCESS);
  assert (Installed == TRUE);

  /* Verify pmap_switch AND -> NOP and B +12 -> B +16 (skips MSR SCTLR_EL1). */
  assert (ReadLe32Test (LoadedBuf + 0x6008U) == 0xD503201FU);
  assert (ReadLe32Test (LoadedBuf + 0x600CU) == 0x14000004U);

  /* Verify EL0->EL1 vectors patched to restore SCTLR_EL1 PAC bits and preserve branch target. */
  for (S = 0U; S < 4U; S++) {
    UINTN SlotOff = 0x4000U + kEl0Slots[S];
    assert (ReadLe32Test (LoadedBuf + SlotOff + 0U) == 0xA9BF07E0U);
    assert (ReadLe32Test (LoadedBuf + SlotOff + 8U) == 0x37F000C0U);
    assert (ReadLe32Test (LoadedBuf + SlotOff + 24U) == 0xD5181000U);
    assert (ReadLe32Test (LoadedBuf + SlotOff + 36U) == (0x14000000U | (0x100U - 9U)));
  }

  /* Verify keys-off stub at VBAR_EL1 + 0x600 and redirected return branch. */
  assert (ReadLe32Test (LoadedBuf + 0x4600U) == 0xD5381001U);
  assert (ReadLe32Test (LoadedBuf + 0x460CU) == 0x8A220021U);
  assert (ReadLe32Test (LoadedBuf + 0x4610U) == 0xD5181001U);
  Insn = ReadLe32Test (LoadedBuf + 0x501CU);
  assert ((Insn & 0xFC000000U) == 0x14000000U);

  free (LoadedBuf);
  free (SliceBuf);
}

STATIC VOID
TestAllowKernelVfsMountPatch (VOID)
{
  UINT8                Img[0x1000];
  UINT8                Loaded[0x4000];
  UINTN                CmdOff;
  UINTN                SymOff;
  UINTN                StrOff;
  AC_MACHO_LOAD_RESULT LoadRes;
  BOOLEAN              Patched;

  memset (Img, 0, sizeof (Img));
  memset (Loaded, 0, sizeof (Loaded));
  CmdOff = 32U;

  /* __TEXT segment (fileoff 0..0x800, vmaddr 0x100000000) */
  CmdOff += AppendSegment64 (Img + CmdOff, "__TEXT", 0x100000000ULL, 0x4000ULL, 0ULL, 0x800ULL, 5U, 5U, 0U);

  /* LC_MAIN */
  WriteLe32 (Img + CmdOff + 0U, 0x80000028U);
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe64 (Img + CmdOff + 8U, 0x400ULL);
  CmdOff += 24U;

  /* LC_SYMTAB with single exported symbol _vfs_mount_at_path at 0x100000400 */
  SymOff = 0x800U;
  StrOff = 0x820U;
  WriteLe32 (Img + CmdOff + 0U, 0x2U); /* LC_SYMTAB */
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe32 (Img + CmdOff + 8U, (UINT32)SymOff);
  WriteLe32 (Img + CmdOff + 12U, 1U);
  WriteLe32 (Img + CmdOff + 16U, (UINT32)StrOff);
  WriteLe32 (Img + CmdOff + 20U, 32U);
  CmdOff += 24U;

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 16U, 3U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  /* nlist_64 entry for _vfs_mount_at_path */
  WriteLe32 (Img + SymOff + 0U, 1U); /* n_strx */
  Img[SymOff + 4U] = 0x0FU;          /* N_SECT | N_EXT */
  Img[SymOff + 5U] = 1U;             /* n_sect */
  WriteLe64 (Img + SymOff + 8U, 0x100000400ULL);
  memcpy (Img + StrOff + 1U, "_vfs_mount_at_path", 19U);

  /* Synthetic _vfs_mount_at_path body at 0x400:
     0x400: nop
     0x404: cbz  w0, 0x410  (imm19 = +3 -> 0x34000060)
     0x408: mov  w20, #45   (0x528005B4)
     0x40C: b    0x420      (imm26 = +5 -> 0x14000005)
     0x410: nop             (kernel_mount call site) */
  WriteLe32 (Img + 0x400U, 0xD503201FU);
  WriteLe32 (Img + 0x404U, 0x34000060U);
  WriteLe32 (Img + 0x408U, 0x528005B4U);
  WriteLe32 (Img + 0x40CU, 0x14000005U);
  WriteLe32 (Img + 0x410U, 0xD503201FU);

  assert (AcMachoLoad (Img, sizeof (Img), 0x20000000ULL, 0ULL, Loaded, sizeof (Loaded), &LoadRes) == RETURN_SUCCESS);
  Patched = FALSE;
  assert (AcMachoAllowKernelVfsMount (Img, sizeof (Img), Loaded, sizeof (Loaded), &Patched) == RETURN_SUCCESS);
  assert (Patched == TRUE);
  assert (ReadLe32Test (Loaded + 0x404U) == 0x34000060U);
  assert (ReadLe32Test (Loaded + 0x408U) == 0xD503201FU);
  assert (ReadLe32Test (Loaded + 0x40CU) == 0xD503201FU);
}

STATIC VOID
TestDisableAksSepWaitPatch (VOID)
{
  UINT8                Img[0x1000];
  UINT8                Loaded[0x4000];
  UINTN                CmdOff;
  UINTN                SymOff;
  UINTN                StrOff;
  AC_MACHO_LOAD_RESULT LoadRes;
  BOOLEAN              Patched;
  CONST CHAR8         *Sym0 = "__ZN13AppleKeyStore3sepEv";
  CONST CHAR8         *Sym1 = "__ZN9IOService22waitForMatchingServiceEP12OSDictionaryy";
  UINT32               Str1Off;

  memset (Img, 0, sizeof (Img));
  memset (Loaded, 0, sizeof (Loaded));
  CmdOff = 32U;

  /* __TEXT segment (fileoff 0..0x800, vmaddr 0x100000000) */
  CmdOff += AppendSegment64 (Img + CmdOff, "__TEXT", 0x100000000ULL, 0x4000ULL, 0ULL, 0x800ULL, 5U, 5U, 0U);

  /* LC_MAIN */
  WriteLe32 (Img + CmdOff + 0U, 0x80000028U);
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe64 (Img + CmdOff + 8U, 0x400ULL);
  CmdOff += 24U;

  /* LC_SYMTAB with AppleKeyStore::sep() @ 0x100000400 and waitForMatchingService @ 0x100000500 */
  SymOff = 0x800U;
  StrOff = 0x840U;
  WriteLe32 (Img + CmdOff + 0U, 0x2U); /* LC_SYMTAB */
  WriteLe32 (Img + CmdOff + 4U, 24U);
  WriteLe32 (Img + CmdOff + 8U, (UINT32)SymOff);
  WriteLe32 (Img + CmdOff + 12U, 2U);
  WriteLe32 (Img + CmdOff + 16U, (UINT32)StrOff);
  WriteLe32 (Img + CmdOff + 20U, 128U);
  CmdOff += 24U;

  WriteLe32 (Img + 0U, 0xFEEDFACFU);
  WriteLe32 (Img + 4U, AC_MACHO_CPU_TYPE_ARM64);
  WriteLe32 (Img + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (Img + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (Img + 16U, 3U);
  WriteLe32 (Img + 20U, (UINT32)(CmdOff - 32U));

  Str1Off = 1U + (UINT32)strlen (Sym0) + 1U;
  memcpy (Img + StrOff + 1U, Sym0, strlen (Sym0) + 1U);
  memcpy (Img + StrOff + Str1Off, Sym1, strlen (Sym1) + 1U);

  /* nlist_64[0]: __ZN13AppleKeyStore3sepEv (private external N_PEXT|N_SECT) */
  WriteLe32 (Img + SymOff + 0U, 1U);
  Img[SymOff + 4U] = 0x1EU;
  Img[SymOff + 5U] = 1U;
  WriteLe64 (Img + SymOff + 8U, 0x100000400ULL);

  /* nlist_64[1]: __ZN9IOService22waitForMatchingServiceEP12OSDictionaryy */
  WriteLe32 (Img + SymOff + 16U, Str1Off);
  Img[SymOff + 20U] = 0x0FU;
  Img[SymOff + 21U] = 1U;
  WriteLe64 (Img + SymOff + 24U, 0x100000500ULL);

  /* Synthetic AppleKeyStore::sep() at 0x400:
     0x400: nop
     0x404: mov  x1, #-1   (0x92800001)
     0x408: bl   0x500     (imm26 = (0x500 - 0x408) / 4 = 0x3E -> 0x9400003E)
     0x40C: ret            (0xD65F03C0) */
  WriteLe32 (Img + 0x400U, 0xD503201FU);
  WriteLe32 (Img + 0x404U, 0x92800001U);
  WriteLe32 (Img + 0x408U, 0x9400003EU);
  WriteLe32 (Img + 0x40CU, 0xD65F03C0U);

  assert (AcMachoLoad (Img, sizeof (Img), 0x20000000ULL, 0ULL, Loaded, sizeof (Loaded), &LoadRes) == RETURN_SUCCESS);
  Patched = FALSE;
  assert (AcMachoDisableAksSepWait (Img, sizeof (Img), Loaded, sizeof (Loaded), &Patched) == RETURN_SUCCESS);
  assert (Patched == TRUE);
  assert (ReadLe32Test (Loaded + 0x404U) == 0xD2800001U);
  assert (ReadLe32Test (Loaded + 0x408U) == 0x9400003EU);
}

STATIC VOID
TestUserPatchHookInstallation (VOID)
{
  CONST UINT64         BaseVm     = 0xFFFFFE0007000000ULL;
  CONST UINT64         KernHdrVm  = BaseVm + 0x1000ULL;
  CONST UINT64         KernExecVm = BaseVm + 0x4000ULL;
  CONST UINT64         KextHdrVm  = BaseVm + 0x8000ULL;
  CONST UINT64         KextExecVm = BaseVm + 0xC000ULL;
  CONST UINTN          BufSize    = 0x10000U;
  UINT8               *SliceBuf;
  UINT8               *LoadedBuf;
  UINT8               *KextBuf;
  UINTN                CmdOff;
  UINT32               NumCmds;
  UINTN                KernCmdOff;
  UINTN                KextCmdOff;
  AC_MACHO_LOAD_RESULT LoadRes;
  AC_MACHO_KEXT_INPUT  KextInput;
  CONST CHAR8         *KextPlist =
    "<plist version=\"1.0\"><dict><key>CFBundleIdentifier</key><string>com.synth.UserPatcher</string></dict></plist>";
  UINT32 HookedSites = 0U;
  UINT32 Insn;
  INT32  Imm26;

  SliceBuf  = (UINT8 *)calloc (1U, BufSize);
  LoadedBuf = (UINT8 *)calloc (1U, BufSize);
  KextBuf   = (UINT8 *)calloc (1U, 0x2000U);
  assert ((SliceBuf != NULL) && (LoadedBuf != NULL) && (KextBuf != NULL));

  /* Top-level MH_FILESET header covering __TEXT (0x0..0x4000) and __TEXT_EXEC (0x4000..0x10000). */
  CmdOff  = 32U;
  NumCmds = 0U;
  CmdOff += AppendSegment64 (SliceBuf + CmdOff, "__TEXT", BaseVm, 0x4000ULL, 0ULL, 0x4000ULL, 5U, 5U, 0U);
  NumCmds++;
  CmdOff += AppendSegment64 (SliceBuf + CmdOff, "__TEXT_EXEC", KernExecVm, 0xC000ULL, 0x4000ULL, 0xC000ULL, 5U, 5U, 0U);
  NumCmds++;
  CmdOff += AppendFilesetEntry (SliceBuf + CmdOff, KernHdrVm, 0x1000ULL, "com.apple.kernel");
  NumCmds++;
  CmdOff += AppendFilesetEntry (SliceBuf + CmdOff, KextHdrVm, 0x8000ULL, "com.synth.UserPatcher");
  NumCmds++;
  CmdOff += AppendUnixThreadArm64 (SliceBuf + CmdOff, KernExecVm);
  NumCmds++;

  WriteLe32 (SliceBuf + 0U, 0xFEEDFACFU);
  WriteLe32 (SliceBuf + 4U, 0x0100000CU);
  WriteLe32 (SliceBuf + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (SliceBuf + 12U, AC_MACHO_FILETYPE_FILESET);
  WriteLe32 (SliceBuf + 16U, NumCmds);
  WriteLe32 (SliceBuf + 20U, (UINT32)(CmdOff - 32U));

  /* Embedded com.apple.kernel header at file offset 0x1000. */
  KernCmdOff = 0x1000U + 32U;
  KernCmdOff += AppendSegment64 (SliceBuf + KernCmdOff, "__TEXT", BaseVm, 0x4000ULL, 0ULL, 0x4000ULL, 5U, 5U, 0U);
  KernCmdOff +=
    AppendSegment64 (SliceBuf + KernCmdOff, "__TEXT_EXEC", KernExecVm, 0x4000ULL, 0x4000ULL, 0x4000ULL, 5U, 5U, 0U);
  WriteLe32 (SliceBuf + 0x1000U + 0U, 0xFEEDFACFU);
  WriteLe32 (SliceBuf + 0x1000U + 4U, 0x0100000CU);
  WriteLe32 (SliceBuf + 0x1000U + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (SliceBuf + 0x1000U + 12U, AC_MACHO_FILETYPE_EXECUTE);
  WriteLe32 (SliceBuf + 0x1000U + 16U, 2U);
  WriteLe32 (SliceBuf + 0x1000U + 20U, (UINT32)(KernCmdOff - (0x1000U + 32U)));

  /* String "vm_page_validate_cs_fast" at BaseVm + 0x2200 (page = BaseVm + 0x2000, off = 0x200). */
  memcpy (SliceBuf + 0x2200U, "vm_page_validate_cs_fast", 25U);

  /*
   * Synthetic com.apple.kernel __TEXT_EXEC (starting at KernExecVm = BaseVm + 0x4000):
   *   +0x000 (0x4000): vm_page_validate_cs_fast:
   *                      pacibsp
   *                      adrp x10, BaseVm+0x2000  (pc=BaseVm+0x4004, delta=-2 pages => imm21=-2)
   *                      add  x10, x10, #0x200
   *                      retab
   *   +0x100 (0x4100): vm_fault_validate_cs:
   *                      bl   0x4000 (fast: delta = -0x40 words)
   *                      bl   0x4200 (vm_page_validate_cs: delta = +0x3F words)
   *                      retab
   *   +0x200 (0x4200): vm_page_validate_cs:
   *                      pacibsp
   *                      bl   0x4400 (cs_validate_page: delta = +0x7F words)   <-- site 1
   *                      retab
   *   +0x300 (0x4300): vm_page_validate_cs_mapped:
   *                      pacibsp
   *                      bl   0x4000 (fast: delta = -0xC1 words)
   *                      bl   0x4400 (cs_validate_page: delta = +0x3E words)   <-- site 2
   *                      retab
   *   +0x400 (0x4400): cs_validate_page:
   *                      pacibsp
   *                      retab
   */
  /* vm_page_validate_cs_fast */
  WriteLe32 (SliceBuf + 0x4000U, 0xD503237FU); /* pacibsp */
  /* adrp x10, -2 pages: imm21 = 0x1FFFFE => immlo=2 (bits 30:29), immhi=0x7FFFF (bits 23:5) */
  WriteLe32 (SliceBuf + 0x4004U, 0xD0FFFFEAU); /* adrp x10, -0x2000 */
  WriteLe32 (SliceBuf + 0x4008U, 0x9108014AU); /* add  x10, x10, #0x200 */
  WriteLe32 (SliceBuf + 0x400CU, 0xD65F0FFFU); /* retab */

  /* vm_fault_validate_cs */
  WriteLe32 (SliceBuf + 0x4100U, 0x94000000U | ((UINT32)(-0x40) & 0x03FFFFFFU)); /* bl 0x4000 */
  WriteLe32 (SliceBuf + 0x4104U, 0x94000000U | (0x3FU & 0x03FFFFFFU));           /* bl 0x4200 */
  WriteLe32 (SliceBuf + 0x4108U, 0xD65F0FFFU);                                   /* retab */

  /* vm_page_validate_cs */
  WriteLe32 (SliceBuf + 0x4200U, 0xD503237FU);                         /* pacibsp */
  WriteLe32 (SliceBuf + 0x4204U, 0x94000000U | (0x7FU & 0x03FFFFFFU)); /* bl 0x4400 */
  WriteLe32 (SliceBuf + 0x4208U, 0xD65F0FFFU);                         /* retab */

  /* vm_page_validate_cs_mapped */
  WriteLe32 (SliceBuf + 0x4300U, 0xD503237FU);                                   /* pacibsp */
  WriteLe32 (SliceBuf + 0x4304U, 0x94000000U | ((UINT32)(-0xC1) & 0x03FFFFFFU)); /* bl 0x4000 */
  WriteLe32 (SliceBuf + 0x4308U, 0x94000000U | (0x3EU & 0x03FFFFFFU));           /* bl 0x4400 */
  WriteLe32 (SliceBuf + 0x430CU, 0xD65F0FFFU);                                   /* retab */

  /* cs_validate_page */
  WriteLe32 (SliceBuf + 0x4400U, 0xD503237FU); /* pacibsp */
  WriteLe32 (SliceBuf + 0x4404U, 0xD65F0FFFU); /* retab */

  /* Embedded relocated kext header at file offset 0x8000 with __TEXT_EXEC at KextExecVm (0xC000). */
  KextCmdOff = 0x8000U + 32U;
  KextCmdOff +=
    AppendSegment64 (SliceBuf + KextCmdOff, "__TEXT_EXEC", KextExecVm, 0x4000ULL, 0xC000ULL, 0x4000ULL, 5U, 5U, 0U);
  WriteLe32 (SliceBuf + 0x8000U + 0U, 0xFEEDFACFU);
  WriteLe32 (SliceBuf + 0x8000U + 4U, 0x0100000CU);
  WriteLe32 (SliceBuf + 0x8000U + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
  WriteLe32 (SliceBuf + 0x8000U + 12U, 0xBU); /* MH_KEXT_BUNDLE */
  WriteLe32 (SliceBuf + 0x8000U + 16U, 1U);
  WriteLe32 (SliceBuf + 0x8000U + 20U, (UINT32)(KextCmdOff - (0x8000U + 32U)));

  /* Kext hook at KextExecVm + 0x100 (0xC100), stub (ret) at KextExecVm + 0x200 (0xC200). */
  WriteLe32 (SliceBuf + 0xC100U, 0xD503237FU); /* pacibsp */
  WriteLe32 (SliceBuf + 0xC104U, 0xD65F0FFFU); /* retab */
  WriteLe32 (SliceBuf + 0xC200U, 0xD65F03C0U); /* ret */

  /* Build raw kext Mach-O (KextBuf) with LC_SEGMENT_64(__TEXT_EXEC @ 0x4000) and LC_SYMTAB exporting both symbols. */
  {
    UINTN        RawOff = 32U;
    UINTN        SymOff = 0x400U;
    UINTN        StrOff = 0x500U;
    CONST CHAR8 *Sym0   = "_ac_user_patcher_cs_validate_page";
    CONST CHAR8 *Sym1   = "_ac_user_patcher_orig_cs_validate_page";
    UINT32       StrPos = 1U;

    RawOff += AppendSegment64 (KextBuf + RawOff, "__TEXT_EXEC", 0x4000ULL, 0x4000ULL, 0x1000ULL, 0x1000ULL, 5U, 5U, 0U);
    WriteLe32 (KextBuf + RawOff + 0U, 0x2U); /* LC_SYMTAB */
    WriteLe32 (KextBuf + RawOff + 4U, 24U);
    WriteLe32 (KextBuf + RawOff + 8U, (UINT32)SymOff);
    WriteLe32 (KextBuf + RawOff + 12U, 2U);
    WriteLe32 (KextBuf + RawOff + 16U, (UINT32)StrOff);
    WriteLe32 (KextBuf + RawOff + 20U, 0x200U);
    RawOff += 24U;

    WriteLe32 (KextBuf + 0U, 0xFEEDFACFU);
    WriteLe32 (KextBuf + 4U, 0x0100000CU);
    WriteLe32 (KextBuf + 8U, AC_MACHO_CPU_SUBTYPE_ARM64E);
    WriteLe32 (KextBuf + 12U, 0xBU);
    WriteLe32 (KextBuf + 16U, 2U);
    WriteLe32 (KextBuf + 20U, (UINT32)(RawOff - 32U));

    WriteLe32 (KextBuf + SymOff + 0U, StrPos);
    KextBuf[SymOff + 4U] = 0x0FU;
    KextBuf[SymOff + 5U] = 1U;
    WriteLe64 (KextBuf + SymOff + 8U, 0x4100ULL);
    memcpy (KextBuf + StrOff + StrPos, Sym0, strlen (Sym0) + 1U);
    StrPos += (UINT32)strlen (Sym0) + 1U;

    WriteLe32 (KextBuf + SymOff + 16U, StrPos);
    KextBuf[SymOff + 20U] = 0x0FU;
    KextBuf[SymOff + 21U] = 1U;
    WriteLe64 (KextBuf + SymOff + 24U, 0x4200ULL);
    memcpy (KextBuf + StrOff + StrPos, Sym1, strlen (Sym1) + 1U);
  }

  memset (&KextInput, 0, sizeof (KextInput));
  KextInput.BundlePath    = "AcUserPatcher.kext";
  KextInput.ExecutableRel = "Contents/MacOS/AcUserPatcher";
  KextInput.PlistData     = KextPlist;
  KextInput.PlistSize     = strlen (KextPlist);
  KextInput.MachoData     = KextBuf;
  KextInput.MachoSize     = 0x2000U;

  assert (AcMachoLoad (SliceBuf, BufSize, 0x80000000ULL, 0ULL, LoadedBuf, BufSize, &LoadRes) == RETURN_SUCCESS);
  assert (AcMachoInstallUserPatchHook (SliceBuf, BufSize, LoadedBuf, BufSize, &KextInput, 1U, &HookedSites) ==
          RETURN_SUCCESS);
  assert (HookedSites == 2U);

  /* Verify site 1 (0x4204) -> BL 0xC100 (delta = (0xC100 - 0x4204) / 4 = +0x1FBF). */
  Insn = ReadLe32Test (LoadedBuf + 0x4204U);
  assert ((Insn & 0xFC000000U) == 0x94000000U);
  Imm26 = (INT32)(Insn & 0x03FFFFFFU);
  assert (Imm26 == (INT32)((0xC100U - 0x4204U) / 4U));

  /* Verify site 2 (0x4308) -> BL 0xC100 (delta = (0xC100 - 0x4308) / 4 = +0x1F7E). */
  Insn = ReadLe32Test (LoadedBuf + 0x4308U);
  assert ((Insn & 0xFC000000U) == 0x94000000U);
  Imm26 = (INT32)(Insn & 0x03FFFFFFU);
  assert (Imm26 == (INT32)((0xC100U - 0x4308U) / 4U));

  /* Verify trampoline stub (0xC200) -> B 0x4400 (delta = (0x4400 - 0xC200) / 4 = -0x1F80). */
  Insn = ReadLe32Test (LoadedBuf + 0xC200U);
  assert ((Insn & 0xFC000000U) == 0x14000000U);
  Imm26 = (INT32)(Insn & 0x03FFFFFFU);
  if ((Imm26 & 0x02000000) != 0) {
    Imm26 |= (INT32)0xFC000000U;
  }
  assert (Imm26 == (INT32)((INT64)(0x4400LL - 0xC200LL) / 4LL));

  free (KextBuf);
  free (LoadedBuf);
  free (SliceBuf);
}

int
main (void)
{
  TestFilesetInspectLoadAndQuery ();
  TestFatSelection ();
  TestExecuteWithPagezeroAndLcMain ();
  TestInvalidInputsRejected ();
  TestKernelPatchEngine ();
  TestGxfToHvcTranslation ();
  TestAllowKernelVfsMountPatch ();
  TestDisableAksSepWaitPatch ();
  TestUserPatchHookInstallation ();
  TestUndefHvcHookInstallation ();
  TestPauthKeysOffPatch ();
  TestKextInjection ();
  printf ("AcMachoLibTest: PASS\n");
  return 0;
}
