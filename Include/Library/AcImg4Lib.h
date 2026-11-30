/** @file
  Public IMG4 / IM4P container parser and payload decompression API.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_IMG4_LIB_H_
#define AC_IMG4_LIB_H_

#include <Base.h>

#define AC_IMG4_MAX_DESC_SIZE 64U

typedef enum { AcImg4CompressionNone = 0, AcImg4CompressionLzss, AcImg4CompressionLzfse } AC_IMG4_COMPRESSION;

typedef VOID *(EFIAPI *AC_IMG4_ALLOC_POOL) (IN VOID *Context, IN UINTN AllocationSize);

typedef VOID (EFIAPI *AC_IMG4_FREE_POOL) (IN VOID *Context, IN VOID *Buffer);

typedef struct {
  VOID              *Context;
  AC_IMG4_ALLOC_POOL AllocatePool;
  AC_IMG4_FREE_POOL  FreePool;
} AC_IMG4_MEM_OPS;

typedef struct {
  CHAR8               Type[5];
  CHAR8               Description[AC_IMG4_MAX_DESC_SIZE];
  CONST UINT8        *RawPayload;
  UINTN               RawPayloadSize;
  UINT64              DeclaredUncompressedSize;
  AC_IMG4_COMPRESSION Compression;
} AC_IMG4_PAYLOAD_INFO;

/**
  Parse an IMG4 or standalone IM4P ASN.1 DER buffer and locate its payload.

  @param[in]  Buffer       Pointer to IMG4 or IM4P data.
  @param[in]  BufferSize   Length of Buffer in bytes.
  @param[out] PayloadInfo  Receives parsed payload metadata and slice pointer.

  @retval RETURN_SUCCESS           Valid IMG4/IM4P parsed.
  @retval RETURN_INVALID_PARAMETER Invalid arguments or malformed ASN.1.
  @retval RETURN_UNSUPPORTED       Unrecognized container format.
**/
RETURN_STATUS
EFIAPI
AcImg4Parse (IN CONST VOID *Buffer, IN UINTN BufferSize, OUT AC_IMG4_PAYLOAD_INFO *PayloadInfo);

/**
  Decompress an Apple complzss stream (including the 0x180-byte header).

  @param[in]     Src         Pointer to complzss header and compressed bytes.
  @param[in]     SrcSize     Total size of Src in bytes.
  @param[out]    Dst         Destination buffer (NULL to query required size).
  @param[in,out] DstSize     On input, capacity of Dst; on output, decompressed size.

  @retval RETURN_SUCCESS           Decompression succeeded.
  @retval RETURN_BUFFER_TOO_SMALL  Dst is NULL or too small (DstSize updated).
  @retval RETURN_INVALID_PARAMETER Invalid header or corrupt stream.
**/
RETURN_STATUS
EFIAPI
AcImg4DecompressLzss (IN CONST VOID *Src, IN UINTN SrcSize, OUT VOID *Dst OPTIONAL, IN OUT UINTN *DstSize);

/**
  Decompress an Apple LZFSE stream (bvx- / bvxn / bvx1 / bvx2 / bvx$).

  @param[in]     MemOps      Memory callbacks for temporary decoder workspace.
  @param[in]     Src         Pointer to LZFSE stream.
  @param[in]     SrcSize     Total size of Src in bytes.
  @param[out]    Dst         Destination buffer.
  @param[in,out] DstSize     On input, capacity of Dst; on output, bytes written.

  @retval RETURN_SUCCESS           Decompression succeeded.
  @retval RETURN_BUFFER_TOO_SMALL  Destination buffer too small.
  @retval RETURN_INVALID_PARAMETER Corrupt or unsupported LZFSE stream.
  @retval RETURN_OUT_OF_RESOURCES  Temporary workspace allocation failed.
**/
RETURN_STATUS
EFIAPI
AcImg4DecompressLzfse (IN CONST AC_IMG4_MEM_OPS *MemOps, IN CONST VOID *Src, IN UINTN SrcSize, OUT VOID *Dst,
                       IN OUT UINTN *DstSize);

/**
  Extract and decompress the payload from an IMG4 or IM4P buffer into a newly
  allocated buffer.

  @param[in]  MemOps       Memory allocation callbacks.
  @param[in]  Buffer       Pointer to IMG4 or IM4P data.
  @param[in]  BufferSize   Length of Buffer in bytes.
  @param[out] PayloadInfo  Optional parsed metadata.
  @param[out] OutPayload   Receives newly allocated uncompressed payload buffer.
  @param[out] OutSize      Receives uncompressed payload size in bytes.

  @retval RETURN_SUCCESS           Payload extracted successfully.
  @retval Other                    Parse, allocation, or decompression error.
**/
RETURN_STATUS
EFIAPI
AcImg4ExtractPayload (IN CONST AC_IMG4_MEM_OPS *MemOps, IN CONST VOID *Buffer, IN UINTN BufferSize,
                      OUT AC_IMG4_PAYLOAD_INFO *PayloadInfo OPTIONAL, OUT VOID **OutPayload, OUT UINTN *OutSize);

#endif // AC_IMG4_LIB_H_
