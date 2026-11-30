/** @file
  Host-side synthetic unit tests for AcImg4Lib (ASN.1 IMG4/IM4P, LZSS, LZFSE).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcImg4Lib.h>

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

STATIC int gLiveAllocs = 0;

STATIC
VOID *EFIAPI
TestAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  gLiveAllocs++;
  return malloc ((size_t)Size);
}

STATIC
VOID EFIAPI
TestFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    gLiveAllocs--;
    free (Buffer);
  }
}

STATIC
UINTN
DerAppendTlv (OUT UINT8 *Out, IN UINT8 Tag, IN CONST UINT8 *Val, IN UINTN Len)
{
  UINTN Pos;

  Pos        = 0U;
  Out[Pos++] = Tag;
  if (Len < 0x80U) {
    Out[Pos++] = (UINT8)Len;
  } else if (Len <= 0xFFU) {
    Out[Pos++] = 0x81U;
    Out[Pos++] = (UINT8)Len;
  } else {
    Out[Pos++] = 0x82U;
    Out[Pos++] = (UINT8)((Len >> 8) & 0xFFU);
    Out[Pos++] = (UINT8)(Len & 0xFFU);
  }

  if (Len > 0U) {
    memcpy (Out + Pos, Val, Len);
    Pos += Len;
  }

  return Pos;
}

STATIC
UINTN
BuildImg4Wrapper (OUT UINT8 *Out, IN CONST CHAR8 *FourCC, IN CONST CHAR8 *Desc, IN CONST UINT8 *Payload,
                  IN UINTN PayloadLen, IN BOOLEAN WrapInImg4)
{
  UINT8 Im4pBody[2048];
  UINTN BodyPos;
  UINT8 Im4pSeq[2200];
  UINTN Im4pLen;
  UINT8 Img4Body[2300];
  UINTN Img4Pos;

  BodyPos = 0U;
  BodyPos += DerAppendTlv (Im4pBody + BodyPos, 0x16U, (CONST UINT8 *)"IM4P", 4U);
  BodyPos += DerAppendTlv (Im4pBody + BodyPos, 0x16U, (CONST UINT8 *)FourCC, 4U);
  BodyPos += DerAppendTlv (Im4pBody + BodyPos, 0x16U, (CONST UINT8 *)Desc, strlen (Desc));
  BodyPos += DerAppendTlv (Im4pBody + BodyPos, 0x04U, Payload, PayloadLen);

  Im4pLen = DerAppendTlv (Im4pSeq, 0x30U, Im4pBody, BodyPos);
  if (!WrapInImg4) {
    memcpy (Out, Im4pSeq, Im4pLen);
    return Im4pLen;
  }

  Img4Pos = 0U;
  Img4Pos += DerAppendTlv (Img4Body + Img4Pos, 0x16U, (CONST UINT8 *)"IMG4", 4U);
  memcpy (Img4Body + Img4Pos, Im4pSeq, Im4pLen);
  Img4Pos += Im4pLen;

  return DerAppendTlv (Out, 0x30U, Img4Body, Img4Pos);
}

STATIC
VOID
WriteBe32 (OUT UINT8 *Ptr, IN UINT32 Val)
{
  Ptr[0] = (UINT8)((Val >> 24) & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 16) & 0xFFU);
  Ptr[2] = (UINT8)((Val >> 8) & 0xFFU);
  Ptr[3] = (UINT8)(Val & 0xFFU);
}

STATIC
VOID
WriteLe32 (OUT UINT8 *Ptr, IN UINT32 Val)
{
  Ptr[0] = (UINT8)(Val & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 8) & 0xFFU);
  Ptr[2] = (UINT8)((Val >> 16) & 0xFFU);
  Ptr[3] = (UINT8)((Val >> 24) & 0xFFU);
}

int
main (void)
{
  AC_IMG4_MEM_OPS      MemOps = {NULL, TestAlloc, TestFree};
  UINT8                ImgBuf[2500];
  UINTN                ImgLen;
  AC_IMG4_PAYLOAD_INFO Info;
  VOID                *OutBuf;
  UINTN                OutSize;
  RETURN_STATUS        Status;

  //
  // 1. Standalone IM4P with uncompressed payload.
  //
  {
    const char *Raw = "SYNTH_DTRE_PAYLOAD";
    ImgLen          = BuildImg4Wrapper (ImgBuf, "dtre", "SynthDT", (CONST UINT8 *)Raw, strlen (Raw), FALSE);
    Status          = AcImg4ExtractPayload (&MemOps, ImgBuf, ImgLen, &Info, &OutBuf, &OutSize);
    assert (Status == RETURN_SUCCESS);
    assert (strcmp (Info.Type, "dtre") == 0);
    assert (strcmp (Info.Description, "SynthDT") == 0);
    assert (Info.Compression == AcImg4CompressionNone);
    assert ((OutSize == strlen (Raw)) && (memcmp (OutBuf, Raw, OutSize) == 0));
    TestFree (NULL, OutBuf);
    assert (gLiveAllocs == 0);
  }

  //
  // 2. Full IMG4 wrapping a synthetic complzss stream (literal + back-reference).
  //    Encoded bytes: flag=0x07 (3 literals 'A','B','C'), then match off=4078 (0xFEE) len=6 -> "ABCABCABC".
  //
  {
    UINT8       Lzss[0x180 + 6];
    const char *Expected = "ABCABCABC";

    memset (Lzss, 0, sizeof (Lzss));
    memcpy (Lzss, "complzss", 8U);
    WriteBe32 (Lzss + 0x08, 0U); // skip adler check (0)
    WriteBe32 (Lzss + 0x0C, 9U); // uncompressed size
    WriteBe32 (Lzss + 0x10, 6U); // compressed size
    WriteBe32 (Lzss + 0x14, 1U); // version
    Lzss[0x180] = 0x07U;         // bits: 1,1,1,0 (3 literals + 1 match)
    Lzss[0x181] = 'A';
    Lzss[0x182] = 'B';
    Lzss[0x183] = 'C';
    Lzss[0x184] = 0xEEU; // offset low 8 bits (4078 = 0xFEE)
    Lzss[0x185] = 0xF3U; // offset high 4 bits=0xF, len-3=3 -> len=6

    ImgLen = BuildImg4Wrapper (ImgBuf, "krnl", "SynthLZSS", Lzss, sizeof (Lzss), TRUE);
    Status = AcImg4ExtractPayload (&MemOps, ImgBuf, ImgLen, &Info, &OutBuf, &OutSize);
    assert (Status == RETURN_SUCCESS);
    assert (strcmp (Info.Type, "krnl") == 0);
    assert (Info.Compression == AcImg4CompressionLzss);
    assert ((OutSize == 9U) && (memcmp (OutBuf, Expected, 9U) == 0));
    TestFree (NULL, OutBuf);
    assert (gLiveAllocs == 0);
  }

  //
  // 3. Full IMG4 wrapping LZFSE bvx- (raw) + bvxn (LZVN) + bvx$ (eos).
  //
  {
    UINT8       Lzfse[64];
    UINTN       Pos   = 0U;
    const char *Part1 = "A64Core_";
    // LZVN payload: sml_l(4) "TEST", then sml_d(L=0, M=4, D=4) -> "TESTTEST", then eos(0x06)
    UINT8       LzvnPayload[] = {0xE4U, 'T', 'E', 'S', 'T', 0x08U, 0x04U, 0x06U};
    const char *Expected      = "A64Core_TESTTEST";

    // Block 1: bvx- raw block ("A64Core_")
    memcpy (Lzfse + Pos, "bvx-", 4U);
    Pos += 4U;
    WriteLe32 (Lzfse + Pos, 8U);
    Pos += 4U;
    memcpy (Lzfse + Pos, Part1, 8U);
    Pos += 8U;

    // Block 2: bvxn LZVN block ("TESTTEST")
    memcpy (Lzfse + Pos, "bvxn", 4U);
    Pos += 4U;
    WriteLe32 (Lzfse + Pos, 8U);
    Pos += 4U;
    WriteLe32 (Lzfse + Pos, sizeof (LzvnPayload));
    Pos += 4U;
    memcpy (Lzfse + Pos, LzvnPayload, sizeof (LzvnPayload));
    Pos += sizeof (LzvnPayload);

    // Block 3: bvx$ end of stream
    memcpy (Lzfse + Pos, "bvx$", 4U);
    Pos += 4U;

    ImgLen = BuildImg4Wrapper (ImgBuf, "krnl", "SynthLZFSE", Lzfse, Pos, TRUE);
    Status = AcImg4ExtractPayload (&MemOps, ImgBuf, ImgLen, &Info, &OutBuf, &OutSize);
    assert (Status == RETURN_SUCCESS);
    assert (Info.Compression == AcImg4CompressionLzfse);
    assert ((OutSize == strlen (Expected)) && (memcmp (OutBuf, Expected, OutSize) == 0));
    TestFree (NULL, OutBuf);
    assert (gLiveAllocs == 0);
  }

  //
  // 4. Full IMG4 wrapping an LZFSE bvx2 (FSE) compressed synthetic vector (128x repeating pattern).
  //
  {
    STATIC CONST UINT8 Bvx2Payload[] = {
      0x62U, 0x76U, 0x78U, 0x32U, 0x80U, 0x11U, 0x00U, 0x00U, 0x24U, 0x00U, 0x40U, 0x01U, 0x00U, 0x03U, 0x00U, 0x20U,
      0x04U, 0xA1U, 0x43U, 0x8EU, 0x49U, 0x0DU, 0x00U, 0x70U, 0xA4U, 0x00U, 0x00U, 0x00U, 0x37U, 0x90U, 0xB0U, 0x0DU,
      0xE7U, 0xD7U, 0x00U, 0x00U, 0x00U, 0x00U, 0xD7U, 0x5CU, 0x03U, 0x00U, 0x00U, 0x00U, 0xC0U, 0x4FU, 0xF0U, 0x3EU,
      0x7CU, 0x0FU, 0x00U, 0x00U, 0xF0U, 0x3DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
      0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x1FU, 0xC2U, 0x13U, 0x00U, 0x00U,
      0x00U, 0xFCU, 0x17U, 0x00U, 0xF0U, 0x04U, 0xF0U, 0x04U, 0x00U, 0x00U, 0xC0U, 0x13U, 0xC0U, 0x13U, 0xC0U, 0x13U,
      0xF0U, 0x04U, 0x00U, 0x00U, 0x00U, 0x7CU, 0x08U, 0x4FU, 0x00U, 0x4FU, 0x00U, 0x00U, 0x00U, 0xC0U, 0x87U, 0xC0U,
      0x6BU, 0x01U, 0x4FU, 0xC0U, 0x13U, 0x00U, 0xF0U, 0x04U, 0x7CU, 0x08U, 0xF0U, 0x21U, 0x3CU, 0x01U, 0xAFU, 0x05U,
      0xC0U, 0x13U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
      0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
      0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xEEU, 0x4DU, 0x0BU, 0xEEU, 0x69U, 0x5BU, 0xC5U, 0x99U, 0x0EU, 0xC9U,
      0x6FU, 0x9BU, 0xE7U, 0x94U, 0x6BU, 0x97U, 0xB1U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
      0xA8U, 0xDDU, 0xDDU, 0xFFU, 0x1FU, 0x62U, 0x76U, 0x78U, 0x24U};
    const char *Pat    = "A64Core-Synthetic-FSE-Test-Vector! ";
    UINTN       PatLen = strlen (Pat);
    UINTN       Idx;

    ImgLen = BuildImg4Wrapper (ImgBuf, "krnl", "SynthBVX2", Bvx2Payload, sizeof (Bvx2Payload), TRUE);
    Status = AcImg4ExtractPayload (&MemOps, ImgBuf, ImgLen, &Info, &OutBuf, &OutSize);
    assert (Status == RETURN_SUCCESS);
    assert (Info.Compression == AcImg4CompressionLzfse);
    assert (OutSize == PatLen * 128U);
    for (Idx = 0U; Idx < 128U; Idx++) {
      assert (memcmp ((CONST UINT8 *)OutBuf + (Idx * PatLen), Pat, PatLen) == 0);
    }

    TestFree (NULL, OutBuf);
    assert (gLiveAllocs == 0);
  }

  //
  // 5. Reject corrupt input cleanly.
  //
  {
    const UINT8 Bad[] = {0x30, 0x05, 0x16, 0x04, 'B', 'A', 'D'};
    Status            = AcImg4Parse (Bad, sizeof (Bad), &Info);
    assert (RETURN_ERROR (Status));
    assert (gLiveAllocs == 0);
  }

  printf ("AcImg4LibTest: PASS\n");
  return 0;
}
