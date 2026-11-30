/** @file
  Apple complzss (LZSS + Adler-32) decompressor.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "Img4Internal.h"

#define LZSS_N         4096U
#define LZSS_F         18U
#define LZSS_THRESHOLD 2U

STATIC
UINT32
ComputeAdler32 (IN CONST UINT8 *Data, IN UINTN Length)
{
  UINT32 LowHalf;
  UINT32 HighHalf;
  UINTN  Idx;

  LowHalf  = 1U;
  HighHalf = 0U;

  for (Idx = 0U; Idx < Length; Idx++) {
    LowHalf  = (LowHalf + Data[Idx]) % 65521U;
    HighHalf = (HighHalf + LowHalf) % 65521U;
  }

  return (HighHalf << 16) | LowHalf;
}

/**
  Decompress an Apple complzss stream (including the 0x180-byte header).
**/
RETURN_STATUS
EFIAPI
AcImg4DecompressLzss (IN CONST VOID *Src, IN UINTN SrcSize, OUT VOID *Dst OPTIONAL, IN OUT UINTN *DstSize)
{
  CONST UINT8 *SrcBytes;
  UINT32       ExpectedAdler;
  UINT32       UncompSize;
  UINT32       CompSize;
  CONST UINT8 *InPtr;
  CONST UINT8 *InEnd;
  UINT8       *OutPtr;
  UINT8       *OutEnd;
  UINT8        Ring[LZSS_N + LZSS_F - 1U];
  UINT32       RingPos;
  UINT32       Flags;
  UINT32       MatchOff;
  UINT32       MatchLen;
  UINT32       Idx;
  UINT8        ByteVal;

  if ((Src == NULL) || (DstSize == NULL) || (SrcSize < AC_IMG4_LZSS_HDR_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  SrcBytes = (CONST UINT8 *)Src;
  if ((Img4ReadBe32 (SrcBytes + 0x00) != AC_IMG4_LZSS_SIG_COMP) ||
      (Img4ReadBe32 (SrcBytes + 0x04) != AC_IMG4_LZSS_SIG_LZSS)) {
    return RETURN_INVALID_PARAMETER;
  }

  ExpectedAdler = Img4ReadBe32 (SrcBytes + 0x08);
  UncompSize    = Img4ReadBe32 (SrcBytes + 0x0C);
  CompSize      = Img4ReadBe32 (SrcBytes + 0x10);

  if ((UINT64)AC_IMG4_LZSS_HDR_SIZE + (UINT64)CompSize > (UINT64)SrcSize) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Dst == NULL) || (*DstSize < UncompSize)) {
    *DstSize = UncompSize;
    return RETURN_BUFFER_TOO_SMALL;
  }

  SetMem (Ring, LZSS_N - LZSS_F, ' ');
  RingPos = LZSS_N - LZSS_F;
  Flags   = 0U;

  InPtr  = SrcBytes + AC_IMG4_LZSS_HDR_SIZE;
  InEnd  = InPtr + CompSize;
  OutPtr = (UINT8 *)Dst;
  OutEnd = OutPtr + UncompSize;

  while ((InPtr < InEnd) && (OutPtr < OutEnd)) {
    Flags >>= 1;
    if ((Flags & 0x100U) == 0U) {
      Flags = (UINT32)(*InPtr++) | 0xFF00U;
      if (InPtr >= InEnd) {
        break;
      }
    }

    if ((Flags & 1U) != 0U) {
      ByteVal         = *InPtr++;
      *OutPtr++       = ByteVal;
      Ring[RingPos++] = ByteVal;
      RingPos &= (LZSS_N - 1U);
    } else {
      if ((InEnd - InPtr) < 2) {
        return RETURN_INVALID_PARAMETER;
      }

      MatchOff = *InPtr++;
      MatchLen = *InPtr++;
      MatchOff |= ((MatchLen & 0xF0U) << 4);
      MatchLen = (MatchLen & 0x0FU) + LZSS_THRESHOLD + 1U;

      for (Idx = 0U; (Idx < MatchLen) && (OutPtr < OutEnd); Idx++) {
        ByteVal         = Ring[(MatchOff + Idx) & (LZSS_N - 1U)];
        *OutPtr++       = ByteVal;
        Ring[RingPos++] = ByteVal;
        RingPos &= (LZSS_N - 1U);
      }
    }
  }

  *DstSize = (UINTN)(OutPtr - (UINT8 *)Dst);
  if (*DstSize != UncompSize) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((ExpectedAdler != 0U) && (ComputeAdler32 ((CONST UINT8 *)Dst, UncompSize) != ExpectedAdler)) {
    return RETURN_CRC_ERROR;
  }

  return RETURN_SUCCESS;
}
