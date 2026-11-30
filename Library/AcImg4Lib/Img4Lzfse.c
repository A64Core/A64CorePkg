/** @file
  Apple LZFSE decompressor supporting bvx- (raw), bvxn (LZVN), bvx1, bvx2, and bvx$.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "Img4Internal.h"

#define LZFSE_ENCODE_L_SYMBOLS       20U
#define LZFSE_ENCODE_M_SYMBOLS       20U
#define LZFSE_ENCODE_D_SYMBOLS       64U
#define LZFSE_ENCODE_LITERAL_SYMBOLS 256U

#define LZFSE_ENCODE_L_STATES       64U
#define LZFSE_ENCODE_M_STATES       64U
#define LZFSE_ENCODE_D_STATES       256U
#define LZFSE_ENCODE_LITERAL_STATES 1024U

#define LZFSE_MAX_LITERALS_PER_BLOCK 65536U

typedef struct {
  UINT8 K;
  UINT8 Symbol;
  INT16 Delta;
} FSE_DECODER_ENTRY;

typedef struct {
  UINT8  TotalBits;
  UINT8  ValueBits;
  INT16  Delta;
  UINT32 VBase;
} FSE_VALUE_DECODER_ENTRY;

typedef struct {
  UINT32 NRawBytes;
  UINT32 NPayloadBytes;
  UINT32 NLiterals;
  UINT32 NMatches;
  UINT32 NLiteralPayloadBytes;
  UINT32 NLmdPayloadBytes;
  INT32  LiteralBits;
  UINT16 LiteralState[4];
  INT32  LmdBits;
  UINT16 LState;
  UINT16 MState;
  UINT16 DState;
  UINT16 LFreq[LZFSE_ENCODE_L_SYMBOLS];
  UINT16 MFreq[LZFSE_ENCODE_M_SYMBOLS];
  UINT16 DFreq[LZFSE_ENCODE_D_SYMBOLS];
  UINT16 LiteralFreq[LZFSE_ENCODE_LITERAL_SYMBOLS];
} LZFSE_V1_HEADER;

typedef struct {
  LZFSE_V1_HEADER         Hdr;
  FSE_DECODER_ENTRY       LitTable[LZFSE_ENCODE_LITERAL_STATES];
  FSE_VALUE_DECODER_ENTRY LTable[LZFSE_ENCODE_L_STATES];
  FSE_VALUE_DECODER_ENTRY MTable[LZFSE_ENCODE_M_STATES];
  FSE_VALUE_DECODER_ENTRY DTable[LZFSE_ENCODE_D_STATES];
  UINT8                   Literals[LZFSE_MAX_LITERALS_PER_BLOCK + 64U];
} LZFSE_WORKSPACE;

typedef struct {
  CONST UINT8 *BufStart;
  CONST UINT8 *BufCur;
  UINT64       Accum;
  INT32        AccumBits;
} FSE_IN_STREAM;

STATIC CONST UINT8 mLExtraBits[LZFSE_ENCODE_L_SYMBOLS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 5, 8};

STATIC CONST UINT32 mLBaseValue[LZFSE_ENCODE_L_SYMBOLS] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,
                                                           10, 11, 12, 13, 14, 15, 16, 20, 28, 60};

STATIC CONST UINT8 mMExtraBits[LZFSE_ENCODE_M_SYMBOLS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 8, 11};

STATIC CONST UINT32 mMBaseValue[LZFSE_ENCODE_M_SYMBOLS] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,
                                                           10, 11, 12, 13, 14, 15, 16, 24, 56, 312};

STATIC CONST UINT8 mDExtraBits[LZFSE_ENCODE_D_SYMBOLS] = {
  0,  0,  0,  0,  1,  1,  1,  1,  2,  2,  2,  2,  3,  3,  3,  3,  4,  4,  4,  4,  5,  5,
  5,  5,  6,  6,  6,  6,  7,  7,  7,  7,  8,  8,  8,  8,  9,  9,  9,  9,  10, 10, 10, 10,
  11, 11, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 15};

STATIC CONST UINT32 mDBaseValue[LZFSE_ENCODE_D_SYMBOLS] = {
  0,     1,     2,     3,     4,     6,     8,     10,    12,    16,    20,    24,     28,     36,     44,     52,
  60,    76,    92,    108,   124,   156,   188,   220,   252,   316,   380,   444,    508,    636,    764,    892,
  1020,  1276,  1532,  1788,  2044,  2556,  3068,  3580,  4092,  5116,  6140,  7164,   8188,   10236,  12284,  14332,
  16380, 20476, 24572, 28668, 32764, 40956, 49148, 57340, 65532, 81916, 98300, 114684, 131068, 163836, 196604, 229372};

STATIC CONST UINT8 mFreqNbitsTable[32] = {2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14,
                                          2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14};

STATIC CONST UINT8 mFreqValueTable[32] = {0, 2, 1, 4, 0, 3, 1, 8, 0, 2, 1, 5, 0, 3, 1, 24,
                                          0, 2, 1, 6, 0, 3, 1, 8, 0, 2, 1, 7, 0, 3, 1, 24};

/**
  Return floor(log2(Value)) for Value > 0.
**/
STATIC
UINT32
Log2Floor32 (IN UINT32 Value)
{
  UINT32 Bit;

  Bit = 0U;
  while (Value > 1U) {
    Value >>= 1;
    Bit++;
  }

  return Bit;
}

/**
  Initialize a backward FSE bitstream over [PayloadStart, PayloadStart + PayloadSize).
**/
STATIC
RETURN_STATUS
FseInInit (OUT FSE_IN_STREAM *Stream, IN CONST UINT8 *PayloadStart, IN UINTN PayloadSize, IN INT32 InitBits)
{
  UINTN  ToRead;
  UINT64 Word;
  UINTN  Idx;

  if ((InitBits < -7) || (InitBits > 0)) {
    return RETURN_INVALID_PARAMETER;
  }

  Stream->BufStart  = PayloadStart;
  Stream->BufCur    = PayloadStart + PayloadSize;
  Stream->Accum     = 0ULL;
  Stream->AccumBits = 0;

  if (InitBits != 0) {
    ToRead = (PayloadSize >= 8U) ? 8U : PayloadSize;
    if ((ToRead * 8U) < (UINTN)(-InitBits)) {
      return RETURN_INVALID_PARAMETER;
    }

    Stream->BufCur -= ToRead;
    Word = 0ULL;
    for (Idx = 0U; Idx < ToRead; Idx++) {
      Word |= ((UINT64)Stream->BufCur[Idx]) << (Idx * 8U);
    }

    Stream->Accum     = Word << (64U - (ToRead * 8U) + (UINTN)(-InitBits));
    Stream->AccumBits = (INT32)(ToRead * 8U) + InitBits;
  }

  return RETURN_SUCCESS;
}

/**
  Refill backward FSE bitstream up to 56..63 bits from BufCur downward.
**/
STATIC
VOID
FseInFlush (IN OUT FSE_IN_STREAM *Stream)
{
  INT32  NeedBytes;
  UINTN  AvailBytes;
  UINTN  ReadBytes;
  UINT64 Word;
  UINTN  Idx;

  NeedBytes = (63 - Stream->AccumBits) >> 3;
  if (NeedBytes <= 0) {
    return;
  }

  AvailBytes = (UINTN)(Stream->BufCur - Stream->BufStart);
  ReadBytes  = ((UINTN)NeedBytes <= AvailBytes) ? (UINTN)NeedBytes : AvailBytes;
  if (ReadBytes == 0U) {
    return;
  }

  Stream->BufCur -= ReadBytes;
  Word = 0ULL;
  for (Idx = 0U; Idx < ReadBytes; Idx++) {
    Word |= ((UINT64)Stream->BufCur[Idx]) << (Idx * 8U);
  }

  Stream->Accum |= Word << (64U - (UINTN)Stream->AccumBits - (ReadBytes * 8U));
  Stream->AccumBits += (INT32)(ReadBytes * 8U);
}

/**
  Pull N bits (0..31) from the MSB end of the FSE accumulator.
**/
STATIC
UINT32
FseInPull (IN OUT FSE_IN_STREAM *Stream, IN UINT32 NBits)
{
  UINT32 Result;

  if (NBits == 0U) {
    return 0U;
  }

  Result = (UINT32)(Stream->Accum >> (64U - NBits));
  Stream->Accum <<= NBits;
  Stream->AccumBits -= (INT32)NBits;
  return Result;
}

/**
  Build a literal FSE decoding table.
**/
STATIC
RETURN_STATUS
FseInitLiteralTable (IN UINT32 NStates, IN UINT32 NSymbols, IN CONST UINT16 *Freq, OUT FSE_DECODER_ENTRY *Table)
{
  UINT32 Total;
  UINT32 Sym;
  UINT32 StateIdx;
  UINT32 F;
  UINT32 K;
  UINT32 J0;
  UINT32 J;
  UINT32 LogNStates;

  Total = 0U;
  for (Sym = 0U; Sym < NSymbols; Sym++) {
    Total += Freq[Sym];
  }

  if (Total != NStates) {
    return RETURN_INVALID_PARAMETER;
  }

  LogNStates = Log2Floor32 (NStates);
  StateIdx   = 0U;

  for (Sym = 0U; Sym < NSymbols; Sym++) {
    F = Freq[Sym];
    if (F == 0U) {
      continue;
    }

    K  = LogNStates - Log2Floor32 (F);
    J0 = ((2U * NStates) >> K) - F;

    for (J = 0U; J < F; J++) {
      if (J < J0) {
        Table[StateIdx].K      = (UINT8)K;
        Table[StateIdx].Symbol = (UINT8)Sym;
        Table[StateIdx].Delta  = (INT16)(((F + J) << K) - NStates);
      } else {
        Table[StateIdx].K      = (UINT8)(K - 1U);
        Table[StateIdx].Symbol = (UINT8)Sym;
        Table[StateIdx].Delta  = (INT16)((J - J0) << (K - 1U));
      }

      StateIdx++;
    }
  }

  return (StateIdx == NStates) ? RETURN_SUCCESS : RETURN_INVALID_PARAMETER;
}

/**
  Build an L/M/D FSE value decoding table combining FSE state bits and extra value bits.
**/
STATIC
RETURN_STATUS
FseInitValueTable (IN UINT32 NStates, IN UINT32 NSymbols, IN CONST UINT16 *Freq, IN CONST UINT8 *ExtraBits,
                   IN CONST UINT32 *BaseValues, OUT FSE_VALUE_DECODER_ENTRY *Table)
{
  UINT32 Total;
  UINT32 Sym;
  UINT32 StateIdx;
  UINT32 F;
  UINT32 K;
  UINT32 J0;
  UINT32 J;
  UINT32 LogNStates;
  UINT8  KBits;
  INT16  Delta;

  Total = 0U;
  for (Sym = 0U; Sym < NSymbols; Sym++) {
    Total += Freq[Sym];
  }

  if (Total != NStates) {
    return RETURN_INVALID_PARAMETER;
  }

  LogNStates = Log2Floor32 (NStates);
  StateIdx   = 0U;

  for (Sym = 0U; Sym < NSymbols; Sym++) {
    F = Freq[Sym];
    if (F == 0U) {
      continue;
    }

    K  = LogNStates - Log2Floor32 (F);
    J0 = ((2U * NStates) >> K) - F;

    for (J = 0U; J < F; J++) {
      if (J < J0) {
        KBits = (UINT8)K;
        Delta = (INT16)(((F + J) << K) - NStates);
      } else {
        KBits = (UINT8)(K - 1U);
        Delta = (INT16)((J - J0) << (K - 1U));
      }

      Table[StateIdx].TotalBits = (UINT8)(KBits + ExtraBits[Sym]);
      Table[StateIdx].ValueBits = ExtraBits[Sym];
      Table[StateIdx].Delta     = Delta;
      Table[StateIdx].VBase     = BaseValues[Sym];
      StateIdx++;
    }
  }

  return (StateIdx == NStates) ? RETURN_SUCCESS : RETURN_INVALID_PARAMETER;
}

/**
  Decode a single value from an L/M/D value FSE table and advance state.
**/
STATIC
UINT32
FseValueDecode (IN OUT UINT16 *State, IN CONST FSE_VALUE_DECODER_ENTRY *Table, IN OUT FSE_IN_STREAM *Stream)
{
  CONST FSE_VALUE_DECODER_ENTRY *Entry;
  UINT32                         StateBits;
  UINT32                         ValBits;
  UINT32                         Extra;

  Entry     = &Table[*State];
  StateBits = (UINT32)(Entry->TotalBits - Entry->ValueBits);
  ValBits   = Entry->ValueBits;

  *State = (UINT16)((INT32)Entry->Delta + (INT32)FseInPull (Stream, StateBits));
  Extra  = FseInPull (Stream, ValBits);
  return Entry->VBase + Extra;
}

/**
  Decode a compressed LZFSE v2 block header ('bvx2') into an unpacked v1 header.
**/
STATIC
RETURN_STATUS
DecodeV2Header (IN CONST UINT8 *Src, IN UINTN SrcAvail, OUT LZFSE_V1_HEADER *Out, OUT UINT32 *HeaderSizeOut)
{
  UINT64       P0;
  UINT64       P1;
  UINT64       P2;
  UINT32       HeaderSize;
  CONST UINT8 *FreqPtr;
  CONST UINT8 *FreqEnd;
  UINT32       Accum;
  UINT32       AccumBits;
  UINT16       AllFreqs[360];
  UINT32       Idx;
  UINT32       Low5;
  UINT32       NBits;
  UINT32       Val;

  if (SrcAvail < 32U) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (Out, sizeof (LZFSE_V1_HEADER));
  Out->NRawBytes = Img4ReadLe32 (Src + 4);
  P0             = Img4ReadLe64 (Src + 8);
  P1             = Img4ReadLe64 (Src + 16);
  P2             = Img4ReadLe64 (Src + 24);

  Out->NLiterals            = (UINT32)(P0 & 0xFFFFFULL);
  Out->NLiteralPayloadBytes = (UINT32)((P0 >> 20) & 0xFFFFFULL);
  Out->NMatches             = (UINT32)((P0 >> 40) & 0xFFFFFULL);
  Out->LiteralBits          = (INT32)((P0 >> 60) & 0x7ULL) - 7;

  Out->LiteralState[0]  = (UINT16)(P1 & 0x3FFULL);
  Out->LiteralState[1]  = (UINT16)((P1 >> 10) & 0x3FFULL);
  Out->LiteralState[2]  = (UINT16)((P1 >> 20) & 0x3FFULL);
  Out->LiteralState[3]  = (UINT16)((P1 >> 30) & 0x3FFULL);
  Out->NLmdPayloadBytes = (UINT32)((P1 >> 40) & 0xFFFFFULL);
  Out->LmdBits          = (INT32)((P1 >> 60) & 0x7ULL) - 7;

  HeaderSize  = (UINT32)(P2 & 0xFFFFFFFFULL);
  Out->LState = (UINT16)((P2 >> 32) & 0x3FFULL);
  Out->MState = (UINT16)((P2 >> 42) & 0x3FFULL);
  Out->DState = (UINT16)((P2 >> 52) & 0x3FFULL);

  Out->NPayloadBytes = Out->NLiteralPayloadBytes + Out->NLmdPayloadBytes;

  if ((HeaderSize < 32U) || (HeaderSize > SrcAvail)) {
    return RETURN_INVALID_PARAMETER;
  }

  FreqPtr   = Src + 32U;
  FreqEnd   = Src + HeaderSize;
  Accum     = 0U;
  AccumBits = 0U;

  for (Idx = 0U; Idx < 360U; Idx++) {
    while ((AccumBits < 16U) && (FreqPtr < FreqEnd)) {
      Accum |= ((UINT32)(*FreqPtr++)) << AccumBits;
      AccumBits += 8U;
    }

    Low5  = Accum & 0x1FU;
    NBits = mFreqNbitsTable[Low5];
    if (AccumBits < NBits) {
      return RETURN_INVALID_PARAMETER;
    }

    if (NBits == 8U) {
      Val = 8U + ((Accum >> 4) & 0x0FU);
    } else if (NBits == 14U) {
      Val = 24U + ((Accum >> 4) & 0x3FFU);
    } else {
      Val = mFreqValueTable[Low5];
    }

    Accum >>= NBits;
    AccumBits -= NBits;
    AllFreqs[Idx] = (UINT16)Val;
  }

  CopyMem (Out->LFreq, &AllFreqs[0], sizeof (Out->LFreq));
  CopyMem (Out->MFreq, &AllFreqs[20], sizeof (Out->MFreq));
  CopyMem (Out->DFreq, &AllFreqs[40], sizeof (Out->DFreq));
  CopyMem (Out->LiteralFreq, &AllFreqs[104], sizeof (Out->LiteralFreq));

  *HeaderSizeOut = HeaderSize;
  return RETURN_SUCCESS;
}

/**
  Decode an uncompressed LZFSE v1 block header ('bvx1').
**/
STATIC
RETURN_STATUS
DecodeV1Header (IN CONST UINT8 *Src, IN UINTN SrcAvail, OUT LZFSE_V1_HEADER *Out, OUT UINT32 *HeaderSizeOut)
{
  CONST UINT32 V1Size = 48U + (360U * 2U);
  UINT32       Idx;

  if (SrcAvail < V1Size) {
    return RETURN_INVALID_PARAMETER;
  }

  Out->NRawBytes            = Img4ReadLe32 (Src + 4);
  Out->NPayloadBytes        = Img4ReadLe32 (Src + 8);
  Out->NLiterals            = Img4ReadLe32 (Src + 12);
  Out->NMatches             = Img4ReadLe32 (Src + 16);
  Out->NLiteralPayloadBytes = Img4ReadLe32 (Src + 20);
  Out->NLmdPayloadBytes     = Img4ReadLe32 (Src + 24);
  Out->LiteralBits          = (INT32)Img4ReadLe32 (Src + 28);
  Out->LiteralState[0]      = Img4ReadLe16 (Src + 32);
  Out->LiteralState[1]      = Img4ReadLe16 (Src + 34);
  Out->LiteralState[2]      = Img4ReadLe16 (Src + 36);
  Out->LiteralState[3]      = Img4ReadLe16 (Src + 38);
  Out->LmdBits              = (INT32)Img4ReadLe32 (Src + 40);
  Out->LState               = Img4ReadLe16 (Src + 44);
  Out->MState               = Img4ReadLe16 (Src + 46);
  Out->DState               = Img4ReadLe16 (Src + 48);

  //
  // V1 header has 50 fixed bytes followed by 360 uint16 frequencies (770 bytes total).
  //
  if (SrcAvail < (50U + (360U * 2U))) {
    return RETURN_INVALID_PARAMETER;
  }

  for (Idx = 0U; Idx < LZFSE_ENCODE_L_SYMBOLS; Idx++) {
    Out->LFreq[Idx] = Img4ReadLe16 (Src + 50U + (Idx * 2U));
  }

  for (Idx = 0U; Idx < LZFSE_ENCODE_M_SYMBOLS; Idx++) {
    Out->MFreq[Idx] = Img4ReadLe16 (Src + 50U + ((20U + Idx) * 2U));
  }

  for (Idx = 0U; Idx < LZFSE_ENCODE_D_SYMBOLS; Idx++) {
    Out->DFreq[Idx] = Img4ReadLe16 (Src + 50U + ((40U + Idx) * 2U));
  }

  for (Idx = 0U; Idx < LZFSE_ENCODE_LITERAL_SYMBOLS; Idx++) {
    Out->LiteralFreq[Idx] = Img4ReadLe16 (Src + 50U + ((104U + Idx) * 2U));
  }

  *HeaderSizeOut = 50U + (360U * 2U);
  return RETURN_SUCCESS;
}

/**
  Decode a single LZVN payload ('bvxn') into [DstCur, DstEnd).
**/
STATIC
RETURN_STATUS
DecodeLzvnBlock (IN CONST UINT8 *Src, IN UINTN SrcSize, IN UINT8 *DstStart, IN OUT UINT8 **DstCurPtr, IN UINT8 *DstEnd,
                 IN UINT32 ExpectedRawBytes)
{
  CONST UINT8 *InPtr;
  CONST UINT8 *InEnd;
  UINT8       *OutPtr;
  UINT8       *BlockStart;
  UINT32       PrevD;
  UINT8        Opc;
  UINT32       L;
  UINT32       M;
  UINT32       D;
  UINT32       Idx;

  InPtr      = Src;
  InEnd      = Src + SrcSize;
  OutPtr     = *DstCurPtr;
  BlockStart = OutPtr;
  PrevD      = 0U;

  if ((UINTN)(DstEnd - OutPtr) < ExpectedRawBytes) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  while (InPtr < InEnd) {
    Opc = *InPtr++;

    if (Opc == 0x06U) {
      break;
    }

    if ((Opc == 0x0EU) || (Opc == 0x16U)) {
      continue;
    }

    if (Opc == 0xE0U) {
      if (InPtr >= InEnd) {
        return RETURN_INVALID_PARAMETER;
      }

      L = (UINT32)(*InPtr++) + 16U;
      M = 0U;
      D = PrevD;
    } else if ((Opc >= 0xE1U) && (Opc <= 0xEFU)) {
      L = (UINT32)(Opc & 0x0FU);
      M = 0U;
      D = PrevD;
    } else if (Opc == 0xF0U) {
      if (InPtr >= InEnd) {
        return RETURN_INVALID_PARAMETER;
      }

      L = 0U;
      M = (UINT32)(*InPtr++) + 16U;
      D = PrevD;
    } else if (Opc >= 0xF1U) {
      L = 0U;
      M = (UINT32)(Opc & 0x0FU);
      D = PrevD;
    } else if (((Opc & 0xF0U) == 0x70U) || ((Opc & 0xF0U) == 0xD0U)) {
      return RETURN_INVALID_PARAMETER;
    } else if ((Opc >= 0xA0U) && (Opc <= 0xBFU)) {
      if ((InEnd - InPtr) < 2) {
        return RETURN_INVALID_PARAMETER;
      }

      L = (UINT32)((Opc >> 3) & 0x03U);
      M = (UINT32)(((Opc & 0x07U) << 2) | (InPtr[0] & 0x03U)) + 3U;
      D = (UINT32)((InPtr[0] >> 2) | ((UINT32)InPtr[1] << 6));
      InPtr += 2;
      PrevD = D;
    } else if ((Opc & 0x07U) == 0x07U) {
      if ((InEnd - InPtr) < 2) {
        return RETURN_INVALID_PARAMETER;
      }

      L = (UINT32)((Opc >> 6) & 0x03U);
      M = (UINT32)((Opc >> 3) & 0x07U) + 3U;
      D = (UINT32)InPtr[0] | ((UINT32)InPtr[1] << 8);
      InPtr += 2;
      PrevD = D;
    } else if ((Opc & 0x07U) == 0x06U) {
      L = (UINT32)((Opc >> 6) & 0x03U);
      M = (UINT32)((Opc >> 3) & 0x07U) + 3U;
      D = PrevD;
    } else {
      if (InPtr >= InEnd) {
        return RETURN_INVALID_PARAMETER;
      }

      L     = (UINT32)((Opc >> 6) & 0x03U);
      M     = (UINT32)((Opc >> 3) & 0x07U) + 3U;
      D     = (((UINT32)Opc & 0x07U) << 8) | (UINT32)(*InPtr++);
      PrevD = D;
    }

    if ((L > (UINTN)(InEnd - InPtr)) || (L > (UINTN)(DstEnd - OutPtr))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (L > 0U) {
      CopyMem (OutPtr, InPtr, L);
      InPtr += L;
      OutPtr += L;
    }

    if (M > 0U) {
      if ((D == 0U) || (D > (UINTN)(OutPtr - DstStart)) || (M > (UINTN)(DstEnd - OutPtr))) {
        return RETURN_INVALID_PARAMETER;
      }

      for (Idx = 0U; Idx < M; Idx++) {
        OutPtr[Idx] = OutPtr[(INTN)Idx - (INTN)D];
      }

      OutPtr += M;
    }
  }

  if ((UINTN)(OutPtr - BlockStart) != ExpectedRawBytes) {
    return RETURN_INVALID_PARAMETER;
  }

  *DstCurPtr = OutPtr;
  return RETURN_SUCCESS;
}

/**
  Decode a single FSE block (unpacked v1 header + literal payload + LMD payload).
**/
STATIC
RETURN_STATUS
DecodeFseBlock (IN LZFSE_WORKSPACE *Ws, IN CONST UINT8 *LitPayload, IN CONST UINT8 *LmdPayload, IN UINT8 *DstStart,
                IN OUT UINT8 **DstCurPtr, IN UINT8 *DstEnd)
{
  RETURN_STATUS            Status;
  CONST LZFSE_V1_HEADER   *Hdr;
  FSE_IN_STREAM            Stream;
  UINT16                   S0;
  UINT16                   S1;
  UINT16                   S2;
  UINT16                   S3;
  UINT32                   Idx;
  UINT16                   LState;
  UINT16                   MState;
  UINT16                   DState;
  UINT32                   LitPos;
  UINT32                   PrevD;
  UINT32                   L;
  UINT32                   M;
  UINT32                   D;
  UINT32                   CopyIdx;
  UINT8                   *OutPtr;
  UINT8                   *BlockStart;
  CONST FSE_DECODER_ENTRY *E;

  Hdr = &Ws->Hdr;

  if ((Hdr->NLiterals > LZFSE_MAX_LITERALS_PER_BLOCK) || ((Hdr->NLiterals & 3U) != 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Hdr->LiteralState[0] >= LZFSE_ENCODE_LITERAL_STATES) || (Hdr->LiteralState[1] >= LZFSE_ENCODE_LITERAL_STATES) ||
      (Hdr->LiteralState[2] >= LZFSE_ENCODE_LITERAL_STATES) || (Hdr->LiteralState[3] >= LZFSE_ENCODE_LITERAL_STATES) ||
      (Hdr->LState >= LZFSE_ENCODE_L_STATES) || (Hdr->MState >= LZFSE_ENCODE_M_STATES) ||
      (Hdr->DState >= LZFSE_ENCODE_D_STATES)) {
    return RETURN_INVALID_PARAMETER;
  }

  OutPtr     = *DstCurPtr;
  BlockStart = OutPtr;
  if ((UINTN)(DstEnd - OutPtr) < Hdr->NRawBytes) {
    return RETURN_BUFFER_TOO_SMALL;
  }

  Status =
    FseInitLiteralTable (LZFSE_ENCODE_LITERAL_STATES, LZFSE_ENCODE_LITERAL_SYMBOLS, Hdr->LiteralFreq, Ws->LitTable);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status =
    FseInitValueTable (LZFSE_ENCODE_L_STATES, LZFSE_ENCODE_L_SYMBOLS, Hdr->LFreq, mLExtraBits, mLBaseValue, Ws->LTable);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status =
    FseInitValueTable (LZFSE_ENCODE_M_STATES, LZFSE_ENCODE_M_SYMBOLS, Hdr->MFreq, mMExtraBits, mMBaseValue, Ws->MTable);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status =
    FseInitValueTable (LZFSE_ENCODE_D_STATES, LZFSE_ENCODE_D_SYMBOLS, Hdr->DFreq, mDExtraBits, mDBaseValue, Ws->DTable);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  //
  // Phase 1: Decode 4 interleaved literal FSE streams.
  //
  Status = FseInInit (&Stream, LitPayload, Hdr->NLiteralPayloadBytes, Hdr->LiteralBits);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  S0 = Hdr->LiteralState[0];
  S1 = Hdr->LiteralState[1];
  S2 = Hdr->LiteralState[2];
  S3 = Hdr->LiteralState[3];

  for (Idx = 0U; Idx < Hdr->NLiterals; Idx += 4U) {
    FseInFlush (&Stream);

    E                 = &Ws->LitTable[S0];
    Ws->Literals[Idx] = E->Symbol;
    S0                = (UINT16)((INT32)E->Delta + (INT32)FseInPull (&Stream, E->K));

    E                     = &Ws->LitTable[S1];
    Ws->Literals[Idx + 1] = E->Symbol;
    S1                    = (UINT16)((INT32)E->Delta + (INT32)FseInPull (&Stream, E->K));

    E                     = &Ws->LitTable[S2];
    Ws->Literals[Idx + 2] = E->Symbol;
    S2                    = (UINT16)((INT32)E->Delta + (INT32)FseInPull (&Stream, E->K));

    E                     = &Ws->LitTable[S3];
    Ws->Literals[Idx + 3] = E->Symbol;
    S3                    = (UINT16)((INT32)E->Delta + (INT32)FseInPull (&Stream, E->K));
  }

  //
  // Phase 2: Decode L/M/D match stream and emit raw output bytes.
  //
  Status = FseInInit (&Stream, LmdPayload, Hdr->NLmdPayloadBytes, Hdr->LmdBits);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  LState = Hdr->LState;
  MState = Hdr->MState;
  DState = Hdr->DState;
  LitPos = 0U;
  PrevD  = 0U;

  for (Idx = 0U; Idx < Hdr->NMatches; Idx++) {
    FseInFlush (&Stream);
    L = FseValueDecode (&LState, Ws->LTable, &Stream);
    M = FseValueDecode (&MState, Ws->MTable, &Stream);
    D = FseValueDecode (&DState, Ws->DTable, &Stream);

    if (D != 0U) {
      PrevD = D;
    }

    if ((L > (Hdr->NLiterals - LitPos)) || (L > (UINTN)(DstEnd - OutPtr))) {
      return RETURN_INVALID_PARAMETER;
    }

    if (L > 0U) {
      CopyMem (OutPtr, &Ws->Literals[LitPos], L);
      LitPos += L;
      OutPtr += L;
    }

    if (M > 0U) {
      if ((PrevD == 0U) || (PrevD > (UINTN)(OutPtr - DstStart)) || (M > (UINTN)(DstEnd - OutPtr))) {
        return RETURN_INVALID_PARAMETER;
      }

      for (CopyIdx = 0U; CopyIdx < M; CopyIdx++) {
        OutPtr[CopyIdx] = OutPtr[(INTN)CopyIdx - (INTN)PrevD];
      }

      OutPtr += M;
    }
  }

  if ((UINTN)(OutPtr - BlockStart) != Hdr->NRawBytes) {
    return RETURN_INVALID_PARAMETER;
  }

  *DstCurPtr = OutPtr;
  return RETURN_SUCCESS;
}

/**
  Decompress an Apple LZFSE stream (bvx- / bvxn / bvx1 / bvx2 / bvx$).
**/
RETURN_STATUS
EFIAPI
AcImg4DecompressLzfse (IN CONST AC_IMG4_MEM_OPS *MemOps, IN CONST VOID *Src, IN UINTN SrcSize, OUT VOID *Dst,
                       IN OUT UINTN *DstSize)
{
  RETURN_STATUS    Status;
  LZFSE_WORKSPACE *Ws;
  CONST UINT8     *InPtr;
  CONST UINT8     *InEnd;
  UINT8           *DstStart;
  UINT8           *DstCur;
  UINT8           *DstEnd;
  UINT32           Magic;
  UINT32           NRaw;
  UINT32           NPayload;
  UINT32           HdrSize;
  CONST UINT8     *LitPtr;
  CONST UINT8     *LmdPtr;

  if ((MemOps == NULL) || (MemOps->AllocatePool == NULL) || (MemOps->FreePool == NULL) || (Src == NULL) ||
      (SrcSize < 4U) || (Dst == NULL) || (DstSize == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Ws = (LZFSE_WORKSPACE *)MemOps->AllocatePool (MemOps->Context, sizeof (LZFSE_WORKSPACE));
  if (Ws == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  InPtr    = (CONST UINT8 *)Src;
  InEnd    = InPtr + SrcSize;
  DstStart = (UINT8 *)Dst;
  DstCur   = DstStart;
  DstEnd   = DstStart + *DstSize;
  Status   = RETURN_INVALID_PARAMETER;

  while ((InEnd - InPtr) >= 4) {
    Magic = Img4ReadLe32 (InPtr);

    if (Magic == AC_LZFSE_MAGIC_EOS) {
      *DstSize = (UINTN)(DstCur - DstStart);
      Status   = RETURN_SUCCESS;
      break;
    }

    if (Magic == AC_LZFSE_MAGIC_RAW) {
      if ((InEnd - InPtr) < 8) {
        Status = RETURN_INVALID_PARAMETER;
        break;
      }

      NRaw = Img4ReadLe32 (InPtr + 4);
      InPtr += 8;
      if ((UINTN)(InEnd - InPtr) < NRaw) {
        Status = RETURN_INVALID_PARAMETER;
        break;
      }

      if ((UINTN)(DstEnd - DstCur) < NRaw) {
        Status = RETURN_BUFFER_TOO_SMALL;
        break;
      }

      CopyMem (DstCur, InPtr, NRaw);
      InPtr += NRaw;
      DstCur += NRaw;
      continue;
    }

    if (Magic == AC_LZFSE_MAGIC_LZVN) {
      if ((InEnd - InPtr) < 12) {
        Status = RETURN_INVALID_PARAMETER;
        break;
      }

      NRaw     = Img4ReadLe32 (InPtr + 4);
      NPayload = Img4ReadLe32 (InPtr + 8);
      InPtr += 12;
      if ((UINTN)(InEnd - InPtr) < NPayload) {
        Status = RETURN_INVALID_PARAMETER;
        break;
      }

      Status = DecodeLzvnBlock (InPtr, NPayload, DstStart, &DstCur, DstEnd, NRaw);
      if (RETURN_ERROR (Status)) {
        break;
      }

      InPtr += NPayload;
      continue;
    }

    if ((Magic == AC_LZFSE_MAGIC_V1) || (Magic == AC_LZFSE_MAGIC_V2)) {
      if (Magic == AC_LZFSE_MAGIC_V2) {
        Status = DecodeV2Header (InPtr, (UINTN)(InEnd - InPtr), &Ws->Hdr, &HdrSize);
      } else {
        Status = DecodeV1Header (InPtr, (UINTN)(InEnd - InPtr), &Ws->Hdr, &HdrSize);
      }

      if (RETURN_ERROR (Status)) {
        break;
      }

      InPtr += HdrSize;
      if ((UINTN)(InEnd - InPtr) < (UINTN)(Ws->Hdr.NLiteralPayloadBytes + Ws->Hdr.NLmdPayloadBytes)) {
        Status = RETURN_INVALID_PARAMETER;
        break;
      }

      LitPtr = InPtr;
      LmdPtr = InPtr + Ws->Hdr.NLiteralPayloadBytes;

      Status = DecodeFseBlock (Ws, LitPtr, LmdPtr, DstStart, &DstCur, DstEnd);
      if (RETURN_ERROR (Status)) {
        break;
      }

      InPtr += Ws->Hdr.NLiteralPayloadBytes + Ws->Hdr.NLmdPayloadBytes;
      continue;
    }

    Status = RETURN_INVALID_PARAMETER;
    break;
  }

  MemOps->FreePool (MemOps->Context, Ws);
  return Status;
}
