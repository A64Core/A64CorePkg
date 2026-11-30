/** @file
  ASN.1 DER parser for Apple IMG4 and IM4P containers.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "Img4Internal.h"

#define ASN1_TAG_INTEGER      0x02U
#define ASN1_TAG_OCTET_STRING 0x04U
#define ASN1_TAG_IA5_STRING   0x16U
#define ASN1_TAG_SEQUENCE     0x30U

typedef struct {
  UINT8        Tag;
  CONST UINT8 *Value;
  UINTN        Length;
  UINTN        TotalLength;
} ASN1_ELEM;

/**
  Parse a single ASN.1 DER TLV element from [Buf, Buf + BufSize).
**/
STATIC
RETURN_STATUS
Asn1ReadElem (IN CONST UINT8 *Buf, IN UINTN BufSize, OUT ASN1_ELEM *Elem)
{
  UINT8 LenByte;
  UINTN NumLenBytes;
  UINTN Len;
  UINTN HeaderLen;
  UINTN Idx;

  if ((Buf == NULL) || (BufSize < 2U) || (Elem == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Elem->Tag = Buf[0];
  LenByte   = Buf[1];

  if (LenByte < 0x80U) {
    Len       = LenByte;
    HeaderLen = 2U;
  } else {
    NumLenBytes = (UINTN)(LenByte & 0x7FU);
    if ((NumLenBytes == 0U) || (NumLenBytes > 4U) || ((2U + NumLenBytes) > BufSize)) {
      return RETURN_INVALID_PARAMETER;
    }

    Len = 0U;
    for (Idx = 0U; Idx < NumLenBytes; Idx++) {
      Len = (Len << 8) | Buf[2U + Idx];
    }

    HeaderLen = 2U + NumLenBytes;
  }

  if (Len > (BufSize - HeaderLen)) {
    return RETURN_INVALID_PARAMETER;
  }

  Elem->Value       = Buf + HeaderLen;
  Elem->Length      = Len;
  Elem->TotalLength = HeaderLen + Len;
  return RETURN_SUCCESS;
}

/**
  Parse a non-negative ASN.1 DER INTEGER up to 64 bits.
**/
STATIC
RETURN_STATUS
Asn1ReadUint64 (IN CONST ASN1_ELEM *Elem, OUT UINT64 *Value)
{
  UINTN  Idx;
  UINT64 Acc;

  if ((Elem == NULL) || (Value == NULL) || (Elem->Tag != ASN1_TAG_INTEGER) || (Elem->Length == 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Elem->Value[0] & 0x80U) != 0U) {
    return RETURN_INVALID_PARAMETER;
  }

  Idx = 0U;
  if ((Elem->Value[0] == 0U) && (Elem->Length > 1U)) {
    Idx = 1U;
  }

  if ((Elem->Length - Idx) > 8U) {
    return RETURN_INVALID_PARAMETER;
  }

  Acc = 0ULL;
  for (; Idx < Elem->Length; Idx++) {
    Acc = (Acc << 8) | Elem->Value[Idx];
  }

  *Value = Acc;
  return RETURN_SUCCESS;
}

/**
  Detect payload compression magic.
**/
STATIC
AC_IMG4_COMPRESSION
DetectCompression (IN CONST UINT8 *Data, IN UINTN Size)
{
  UINT32 MagicLe;

  if ((Data == NULL) || (Size < 4U)) {
    return AcImg4CompressionNone;
  }

  if ((Size >= AC_IMG4_LZSS_HDR_SIZE) && (Img4ReadBe32 (Data) == AC_IMG4_LZSS_SIG_COMP) &&
      (Img4ReadBe32 (Data + 4) == AC_IMG4_LZSS_SIG_LZSS)) {
    return AcImg4CompressionLzss;
  }

  MagicLe = Img4ReadLe32 (Data);
  if ((MagicLe == AC_LZFSE_MAGIC_V2) || (MagicLe == AC_LZFSE_MAGIC_V1) || (MagicLe == AC_LZFSE_MAGIC_LZVN) ||
      (MagicLe == AC_LZFSE_MAGIC_RAW)) {
    return AcImg4CompressionLzfse;
  }

  return AcImg4CompressionNone;
}

/**
  Parse the body of an IM4P SEQUENCE (after consuming the outer SEQUENCE tag).
**/
STATIC
RETURN_STATUS
ParseIm4pBody (IN CONST UINT8 *Body, IN UINTN BodySize, OUT AC_IMG4_PAYLOAD_INFO *Info)
{
  RETURN_STATUS Status;
  ASN1_ELEM     Elem;
  UINTN         Pos;
  UINTN         CopyLen;

  Pos = 0U;

  //
  // 1. Magic "IM4P"
  //
  Status = Asn1ReadElem (Body + Pos, BodySize - Pos, &Elem);
  if (RETURN_ERROR (Status) || (Elem.Tag != ASN1_TAG_IA5_STRING) || (Elem.Length != 4U) ||
      (CompareMem (Elem.Value, "IM4P", 4U) != 0)) {
    return RETURN_UNSUPPORTED;
  }

  Pos += Elem.TotalLength;

  //
  // 2. Payload 4CC type (e.g. "krnl", "dtre")
  //
  Status = Asn1ReadElem (Body + Pos, BodySize - Pos, &Elem);
  if (RETURN_ERROR (Status) || (Elem.Tag != ASN1_TAG_IA5_STRING) || (Elem.Length != 4U)) {
    return RETURN_INVALID_PARAMETER;
  }

  CopyMem (Info->Type, Elem.Value, 4U);
  Info->Type[4] = '\0';
  Pos += Elem.TotalLength;

  //
  // 3. Description string
  //
  Status = Asn1ReadElem (Body + Pos, BodySize - Pos, &Elem);
  if (RETURN_ERROR (Status) || (Elem.Tag != ASN1_TAG_IA5_STRING)) {
    return RETURN_INVALID_PARAMETER;
  }

  CopyLen = (Elem.Length < (AC_IMG4_MAX_DESC_SIZE - 1U)) ? Elem.Length : (AC_IMG4_MAX_DESC_SIZE - 1U);
  CopyMem (Info->Description, Elem.Value, CopyLen);
  Info->Description[CopyLen] = '\0';
  Pos += Elem.TotalLength;

  //
  // 4. Payload OCTET STRING
  //
  Status = Asn1ReadElem (Body + Pos, BodySize - Pos, &Elem);
  if (RETURN_ERROR (Status) || (Elem.Tag != ASN1_TAG_OCTET_STRING)) {
    return RETURN_INVALID_PARAMETER;
  }

  Info->RawPayload     = Elem.Value;
  Info->RawPayloadSize = Elem.Length;
  Info->Compression    = DetectCompression (Elem.Value, Elem.Length);
  Pos += Elem.TotalLength;

  //
  // 5. Optional trailing compression metadata SEQUENCE { version, uncompressed_size }.
  //    Skip optional KGBS OCTET STRING if present before compression metadata.
  //
  while (Pos < BodySize) {
    Status = Asn1ReadElem (Body + Pos, BodySize - Pos, &Elem);
    if (RETURN_ERROR (Status)) {
      break;
    }

    Pos += Elem.TotalLength;
    if (Elem.Tag == ASN1_TAG_SEQUENCE) {
      ASN1_ELEM SubVer;
      ASN1_ELEM SubSize;
      UINT64    CompVer;
      UINT64    UncompSize;

      if (!RETURN_ERROR (Asn1ReadElem (Elem.Value, Elem.Length, &SubVer)) && (SubVer.TotalLength < Elem.Length) &&
          !RETURN_ERROR (Asn1ReadElem (Elem.Value + SubVer.TotalLength, Elem.Length - SubVer.TotalLength, &SubSize)) &&
          !RETURN_ERROR (Asn1ReadUint64 (&SubVer, &CompVer)) &&
          !RETURN_ERROR (Asn1ReadUint64 (&SubSize, &UncompSize))) {
        Info->DeclaredUncompressedSize = UncompSize;
        break;
      }
    }
  }

  if ((Info->Compression == AcImg4CompressionLzss) && (Info->RawPayloadSize >= AC_IMG4_LZSS_HDR_SIZE)) {
    Info->DeclaredUncompressedSize = Img4ReadBe32 (Info->RawPayload + 0x0C);
  } else if (Info->Compression == AcImg4CompressionNone) {
    Info->DeclaredUncompressedSize = Info->RawPayloadSize;
  }

  return RETURN_SUCCESS;
}

/**
  Parse an IMG4 or standalone IM4P ASN.1 DER buffer and locate its payload.
**/
RETURN_STATUS
EFIAPI
AcImg4Parse (IN CONST VOID *Buffer, IN UINTN BufferSize, OUT AC_IMG4_PAYLOAD_INFO *PayloadInfo)
{
  RETURN_STATUS Status;
  ASN1_ELEM     Outer;
  ASN1_ELEM     First;
  ASN1_ELEM     Second;

  if ((Buffer == NULL) || (BufferSize < 8U) || (PayloadInfo == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (PayloadInfo, sizeof (AC_IMG4_PAYLOAD_INFO));

  Status = Asn1ReadElem ((CONST UINT8 *)Buffer, BufferSize, &Outer);
  if (RETURN_ERROR (Status) || (Outer.Tag != ASN1_TAG_SEQUENCE)) {
    return RETURN_UNSUPPORTED;
  }

  Status = Asn1ReadElem (Outer.Value, Outer.Length, &First);
  if (RETURN_ERROR (Status) || (First.Tag != ASN1_TAG_IA5_STRING) || (First.Length != 4U)) {
    return RETURN_UNSUPPORTED;
  }

  if (CompareMem (First.Value, "IM4P", 4U) == 0) {
    return ParseIm4pBody (Outer.Value, Outer.Length, PayloadInfo);
  }

  if (CompareMem (First.Value, "IMG4", 4U) == 0) {
    if (First.TotalLength >= Outer.Length) {
      return RETURN_INVALID_PARAMETER;
    }

    Status = Asn1ReadElem (Outer.Value + First.TotalLength, Outer.Length - First.TotalLength, &Second);
    if (RETURN_ERROR (Status) || (Second.Tag != ASN1_TAG_SEQUENCE)) {
      return RETURN_INVALID_PARAMETER;
    }

    return ParseIm4pBody (Second.Value, Second.Length, PayloadInfo);
  }

  return RETURN_UNSUPPORTED;
}

/**
  Extract and decompress the payload from an IMG4 or IM4P buffer into a newly
  allocated buffer.
**/
RETURN_STATUS
EFIAPI
AcImg4ExtractPayload (IN CONST AC_IMG4_MEM_OPS *MemOps, IN CONST VOID *Buffer, IN UINTN BufferSize,
                      OUT AC_IMG4_PAYLOAD_INFO *PayloadInfo OPTIONAL, OUT VOID **OutPayload, OUT UINTN *OutSize)
{
  RETURN_STATUS        Status;
  AC_IMG4_PAYLOAD_INFO Info;
  VOID                *Dst;
  UINTN                DstCap;
  UINTN                DstLen;

  if ((MemOps == NULL) || (MemOps->AllocatePool == NULL) || (MemOps->FreePool == NULL) || (Buffer == NULL) ||
      (BufferSize == 0U) || (OutPayload == NULL) || (OutSize == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  *OutPayload = NULL;
  *OutSize    = 0U;

  Status = AcImg4Parse (Buffer, BufferSize, &Info);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (PayloadInfo != NULL) {
    CopyMem (PayloadInfo, &Info, sizeof (Info));
  }

  if (Info.Compression == AcImg4CompressionNone) {
    Dst = MemOps->AllocatePool (MemOps->Context, (Info.RawPayloadSize > 0U) ? Info.RawPayloadSize : 1U);
    if (Dst == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    if (Info.RawPayloadSize > 0U) {
      CopyMem (Dst, Info.RawPayload, Info.RawPayloadSize);
    }

    *OutPayload = Dst;
    *OutSize    = Info.RawPayloadSize;
    return RETURN_SUCCESS;
  }

  if (Info.Compression == AcImg4CompressionLzss) {
    DstLen = 0U;
    Status = AcImg4DecompressLzss (Info.RawPayload, Info.RawPayloadSize, NULL, &DstLen);
    if ((Status != RETURN_BUFFER_TOO_SMALL) && RETURN_ERROR (Status)) {
      return Status;
    }

    Dst = MemOps->AllocatePool (MemOps->Context, (DstLen > 0U) ? DstLen : 1U);
    if (Dst == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    Status = AcImg4DecompressLzss (Info.RawPayload, Info.RawPayloadSize, Dst, &DstLen);
    if (RETURN_ERROR (Status)) {
      MemOps->FreePool (MemOps->Context, Dst);
      return Status;
    }

    *OutPayload = Dst;
    *OutSize    = DstLen;
    return RETURN_SUCCESS;
  }

  if (Info.Compression == AcImg4CompressionLzfse) {
    if (Info.DeclaredUncompressedSize > 0ULL) {
      DstCap = (UINTN)Info.DeclaredUncompressedSize;
    } else {
      DstCap = Info.RawPayloadSize * 4U;
      if (DstCap < 65536U) {
        DstCap = 65536U;
      }
    }

    for (;;) {
      Dst = MemOps->AllocatePool (MemOps->Context, DstCap);
      if (Dst == NULL) {
        return RETURN_OUT_OF_RESOURCES;
      }

      DstLen = DstCap;
      Status = AcImg4DecompressLzfse (MemOps, Info.RawPayload, Info.RawPayloadSize, Dst, &DstLen);
      if (Status == RETURN_SUCCESS) {
        *OutPayload = Dst;
        *OutSize    = DstLen;
        return RETURN_SUCCESS;
      }

      MemOps->FreePool (MemOps->Context, Dst);
      if ((Status != RETURN_BUFFER_TOO_SMALL) || (DstCap >= (512U * 1024U * 1024U))) {
        return Status;
      }

      DstCap *= 2U;
    }
  }

  return RETURN_UNSUPPORTED;
}
