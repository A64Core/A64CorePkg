/** @file
  Internal Mach-O on-disk binary constants and byte-order helpers for AcMachoLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_MACHO_FORMAT_H_
#define AC_MACHO_FORMAT_H_

#include <Library/AcMachoLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#define MACHO_MAGIC_64     0xFEEDFACFU
#define MACHO_FAT_MAGIC    0xCAFEBABEU
#define MACHO_FAT_MAGIC_64 0xCAFEBABFU

#define MACHO_LC_REQ_DYLD            0x80000000U
#define MACHO_LC_SYMTAB              0x00000002U
#define MACHO_LC_UNIXTHREAD          0x00000005U
#define MACHO_LC_SEGMENT_64          0x00000019U
#define MACHO_LC_MAIN                (0x00000028U | MACHO_LC_REQ_DYLD)
#define MACHO_LC_DYLD_CHAINED_FIXUPS (0x00000034U | MACHO_LC_REQ_DYLD)
#define MACHO_LC_FILESET_ENTRY       (0x00000035U | MACHO_LC_REQ_DYLD)

#define MACHO_ARM_THREAD_STATE64        6U
#define MACHO_ARM_THREAD_STATE64_COUNT  68U
#define MACHO_ARM_THREAD_STATE64_PC_OFF 256U

#define MACHO_HEADER_64_SIZE         32U
#define MACHO_LOAD_COMMAND_SIZE      8U
#define MACHO_SEGMENT_64_SIZE        72U
#define MACHO_SECTION_64_SIZE        80U
#define MACHO_ENTRY_POINT_CMD_SIZE   24U
#define MACHO_LINKEDIT_DATA_CMD_SIZE 16U
#define MACHO_FILESET_ENTRY_CMD_SIZE 32U

#define MACHO_FAT_HEADER_SIZE  8U
#define MACHO_FAT_ARCH_SIZE    20U
#define MACHO_FAT_ARCH_64_SIZE 32U

#define MACHO_CHAINED_HDR_SIZE     28U
#define MACHO_CHAINED_SEG_MIN_SIZE 22U

STATIC
inline UINT16
MachoReadLe16 (IN CONST UINT8 *Ptr)
{
  return (UINT16)((UINT16)Ptr[0] | ((UINT16)Ptr[1] << 8));
}

STATIC
inline UINT32
MachoReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline UINT64
MachoReadLe64 (IN CONST UINT8 *Ptr)
{
  return ((UINT64)MachoReadLe32 (Ptr)) | (((UINT64)MachoReadLe32 (Ptr + 4)) << 32);
}

STATIC
inline UINT32
MachoReadBe32 (IN CONST UINT8 *Ptr)
{
  return (((UINT32)Ptr[0]) << 24) | (((UINT32)Ptr[1]) << 16) | (((UINT32)Ptr[2]) << 8) | ((UINT32)Ptr[3]);
}

STATIC
inline UINT64
MachoReadBe64 (IN CONST UINT8 *Ptr)
{
  return (((UINT64)MachoReadBe32 (Ptr)) << 32) | ((UINT64)MachoReadBe32 (Ptr + 4));
}

/**
  Validate the 64-bit ARM64 Mach-O header and return command table bounds.
**/
RETURN_STATUS
MachoValidateHeader (IN CONST UINT8 *Data, IN UINTN Size, OUT UINT32 *NumCmds, OUT UINT32 *SizeOfCmds);

/**
  Check whether a segment should be skipped for physical memory mapping.
**/
BOOLEAN
MachoIsSkippedSegment (IN CONST UINT8 *SegCmd);

#endif // AC_MACHO_FORMAT_H_
