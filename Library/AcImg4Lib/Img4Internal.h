/** @file
  Internal declarations for AcImg4Lib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_IMG4_INTERNAL_H_
#define AC_IMG4_INTERNAL_H_

#include <Library/AcImg4Lib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#define AC_IMG4_LZSS_SIG_COMP 0x636F6D70U // 'comp' (big-endian)
#define AC_IMG4_LZSS_SIG_LZSS 0x6C7A7373U // 'lzss' (big-endian)
#define AC_IMG4_LZSS_HDR_SIZE 0x180U

#define AC_LZFSE_MAGIC_EOS  0x24787662U // 'bvx$' (little-endian)
#define AC_LZFSE_MAGIC_RAW  0x2D787662U // 'bvx-'
#define AC_LZFSE_MAGIC_LZVN 0x6E787662U // 'bvxn'
#define AC_LZFSE_MAGIC_V1   0x31787662U // 'bvx1'
#define AC_LZFSE_MAGIC_V2   0x32787662U // 'bvx2'

STATIC
inline UINT32
Img4ReadBe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0] << 24) | ((UINT32)Ptr[1] << 16) | ((UINT32)Ptr[2] << 8) | (UINT32)Ptr[3];
}

STATIC
inline UINT16
Img4ReadLe16 (IN CONST UINT8 *Ptr)
{
  return (UINT16)((UINT16)Ptr[0] | ((UINT16)Ptr[1] << 8));
}

STATIC
inline UINT32
Img4ReadLe32 (IN CONST UINT8 *Ptr)
{
  return (UINT32)Ptr[0] | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline UINT64
Img4ReadLe64 (IN CONST UINT8 *Ptr)
{
  return (UINT64)Img4ReadLe32 (Ptr) | ((UINT64)Img4ReadLe32 (Ptr + 4) << 32);
}

#endif // AC_IMG4_INTERNAL_H_
