/** @file
  Internal declarations for AcApfsLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_APFS_INTERNAL_H_
#define AC_APFS_INTERNAL_H_

#include <Library/AcApfsLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include "ApfsFormat.h"

#define APFS_MAX_BTREE_DEPTH   16U
#define APFS_MAX_SYMLINK_DEPTH 16U

typedef struct {
  UINT64              VolumeOid;
  UINT64              SuperblockPaddr;
  UINT64              OmapTreePaddr;
  UINT64              RootTreeOid;
  UINT64              RootTreeXid;
  AC_APFS_VOLUME_INFO Info;
} APFS_VOLUME_RECORD;

struct _AC_APFS_CONTAINER {
  AC_APFS_IO_OPS     IoOps;
  UINT32             BlockSize;
  UINT64             BlockCount;
  UINT64             Xid;
  UINT64             OmapTreePaddr;
  UINT8              Uuid[16];
  UINT32             VolumeCount;
  APFS_VOLUME_RECORD Volumes[AC_APFS_MAX_VOLUMES];
};

struct _AC_APFS_VOLUME {
  AC_APFS_CONTAINER  *Container;
  UINT32              VolumeIndex;
  UINT64              OmapTreePaddr;
  UINT64              RootTreeOid;
  UINT64              MaxXid;
  BOOLEAN             CaseInsensitive;
  AC_APFS_VOLUME_INFO Info;
};

typedef BOOLEAN (EFIAPI *APFS_FS_SCAN_CALLBACK) (IN CONST VOID *Key, IN UINT16 KeyLen, IN CONST VOID *Val,
                                                 IN UINT16 ValLen, IN VOID *Context);

VOID *ApfsAlloc (IN CONST AC_APFS_IO_OPS *IoOps, IN UINTN Size);

VOID ApfsFree (IN CONST AC_APFS_IO_OPS *IoOps, IN VOID *Buffer);

RETURN_STATUS
ApfsReadBlock (IN AC_APFS_CONTAINER *Container, IN UINT64 BlockNum, OUT VOID *Buffer);

UINT64
ApfsComputeFletcher64 (IN CONST VOID *Block, IN UINT32 BlockSize);

BOOLEAN
ApfsVerifyObjectChecksum (IN CONST VOID *Block, IN UINT32 BlockSize);

RETURN_STATUS
ApfsOmapLookup (IN AC_APFS_CONTAINER *Container, IN UINT64 OmapTreePaddr, IN UINT64 TargetOid, IN UINT64 MaxXid,
                OUT UINT64 *PhysBlock);

RETURN_STATUS
ApfsFsScanObjType (IN AC_APFS_VOLUME *Volume, IN UINT64 ObjId, IN UINT8 ObjType, IN APFS_FS_SCAN_CALLBACK Callback,
                   IN VOID *Context);

RETURN_STATUS
ApfsFsFindExtent (IN AC_APFS_VOLUME *Volume, IN UINT64 PrivateId, IN UINT64 LogicalAddr, OUT UINT64 *ExtentLogicalStart,
                  OUT UINT64 *ExtentLengthBytes, OUT UINT64 *ExtentPhysBlock);

#endif // AC_APFS_INTERNAL_H_
