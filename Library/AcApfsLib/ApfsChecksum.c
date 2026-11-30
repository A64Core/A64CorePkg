/** @file
  APFS Fletcher-64 block checksum implementation.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "ApfsInternal.h"

/**
  Compute the APFS Fletcher-64 checksum over a metadata block.

  @param[in] Block      Pointer to the raw APFS block.
  @param[in] BlockSize  Block size in bytes (must be >= 16 and multiple of 4).

  @return 64-bit Fletcher checksum matching obj_phys_t.o_cksum.
**/
UINT64
ApfsComputeFletcher64 (IN CONST VOID *Block, IN UINT32 BlockSize)
{
  CONST UINT32 *Words;
  UINT32        WordCount;
  UINT32        Index;
  UINT64        Sum1;
  UINT64        Sum2;
  UINT64        Check1;
  UINT64        Check2;

  if ((Block == NULL) || (BlockSize < 16U) || ((BlockSize & 3U) != 0U)) {
    return 0ULL;
  }

  Words     = (CONST UINT32 *)((CONST UINT8 *)Block + sizeof (UINT64));
  WordCount = (BlockSize - (UINT32)sizeof (UINT64)) / (UINT32)sizeof (UINT32);
  Sum1      = 0ULL;
  Sum2      = 0ULL;

  for (Index = 0; Index < WordCount; Index++) {
    Sum1 += (UINT64)Words[Index];
    Sum2 += Sum1;

    //
    // Periodically reduce modulo 0xFFFFFFFF to prevent 64-bit overflow while
    // keeping inner-loop cost low.
    //
    if ((Index & 0x3FFU) == 0x3FFU) {
      Sum1 %= 0xFFFFFFFFULL;
      Sum2 %= 0xFFFFFFFFULL;
    }
  }

  Sum1 %= 0xFFFFFFFFULL;
  Sum2 %= 0xFFFFFFFFULL;

  Check1 = 0xFFFFFFFFULL - ((Sum1 + Sum2) % 0xFFFFFFFFULL);
  Check2 = 0xFFFFFFFFULL - ((Sum1 + Check1) % 0xFFFFFFFFULL);

  return (Check2 << 32) | Check1;
}

/**
  Verify the APFS object header checksum for a block.

  @param[in] Block      Pointer to the raw APFS block.
  @param[in] BlockSize  Block size in bytes.

  @retval TRUE   Checksum is valid.
  @retval FALSE  Checksum mismatch or invalid parameters.
**/
BOOLEAN
ApfsVerifyObjectChecksum (IN CONST VOID *Block, IN UINT32 BlockSize)
{
  CONST APFS_OBJ_PHYS *Obj;

  if ((Block == NULL) || (BlockSize < sizeof (APFS_OBJ_PHYS))) {
    return FALSE;
  }

  Obj = (CONST APFS_OBJ_PHYS *)Block;
  if ((Obj->Cksum == 0ULL) || (Obj->Cksum == MAX_UINT64)) {
    return FALSE;
  }

  return (ApfsComputeFletcher64 (Block, BlockSize) == Obj->Cksum);
}
