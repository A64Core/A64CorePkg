/** @file
  APFS container probing, checkpoint resolution, and volume enumeration.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "ApfsInternal.h"

/**
  Allocate zero-initialized memory through caller I/O callbacks.
**/
VOID *
ApfsAlloc (IN CONST AC_APFS_IO_OPS *IoOps, IN UINTN Size)
{
  VOID *Ptr;

  if ((IoOps == NULL) || (IoOps->AllocatePool == NULL) || (Size == 0U)) {
    return NULL;
  }

  Ptr = IoOps->AllocatePool (IoOps->Context, Size);
  if (Ptr != NULL) {
    ZeroMem (Ptr, Size);
  }

  return Ptr;
}

/**
  Free memory through caller I/O callbacks.
**/
VOID
ApfsFree (IN CONST AC_APFS_IO_OPS *IoOps, IN VOID *Buffer)
{
  if ((IoOps != NULL) || (Buffer != NULL)) {
    if ((IoOps != NULL) && (IoOps->FreePool != NULL) && (Buffer != NULL)) {
      IoOps->FreePool (IoOps->Context, Buffer);
    }
  }
}

/**
  Read a single APFS block by container physical block number.
**/
RETURN_STATUS
ApfsReadBlock (IN AC_APFS_CONTAINER *Container, IN UINT64 BlockNum, OUT VOID *Buffer)
{
  UINT64 ByteOffset;

  if ((Container == NULL) || (Buffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((Container->BlockCount != 0ULL) && (BlockNum >= Container->BlockCount)) {
    return RETURN_INVALID_PARAMETER;
  }

  ByteOffset = BlockNum * (UINT64)Container->BlockSize;
  return Container->IoOps.ReadBytes (Container->IoOps.Context, ByteOffset, Container->BlockSize, Buffer);
}

/**
  Validate whether a raw block is a well-formed NX container superblock.
**/
STATIC
BOOLEAN
ApfsValidateNxSuperblock (IN CONST VOID *Block, IN UINT32 BlockSize)
{
  CONST APFS_NX_SUPERBLOCK *Nx;

  if ((Block == NULL) || (BlockSize < sizeof (APFS_NX_SUPERBLOCK))) {
    return FALSE;
  }

  Nx = (CONST APFS_NX_SUPERBLOCK *)Block;
  if (Nx->Magic != APFS_NX_MAGIC) {
    return FALSE;
  }

  if ((Nx->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_NX_SUPERBLOCK) {
    return FALSE;
  }

  if (Nx->BlockSize != BlockSize) {
    return FALSE;
  }

  if ((Nx->BlockCount == 0ULL) || (Nx->OmapOid == 0ULL)) {
    return FALSE;
  }

  return ApfsVerifyObjectChecksum (Block, BlockSize);
}

/**
  Check if BlockSize is a valid APFS power-of-two block size.
**/
STATIC
BOOLEAN
ApfsIsValidBlockSize (IN UINT32 BlockSize)
{
  if ((BlockSize < APFS_NX_MIN_BLOCK_SIZE) || (BlockSize > APFS_NX_MAX_BLOCK_SIZE)) {
    return FALSE;
  }

  return ((BlockSize & (BlockSize - 1U)) == 0U);
}

/**
  Map an APFS integrity hash algorithm ID to its digest byte length.
**/
STATIC
UINT32
ApfsHashTypeToSize (IN UINT32 HashType)
{
  switch (HashType) {
    case APFS_HASH_SHA256:
    case APFS_HASH_SHA512_256:
      return 32U;
    case APFS_HASH_SHA384:
      return 48U;
    case APFS_HASH_SHA512:
      return 64U;
    default:
      return 0U;
  }
}

/**
  Write a little-endian UINT32 into a byte buffer.
**/
STATIC
VOID
ApfsWriteLe32 (OUT UINT8 *Dst, IN UINT32 Value)
{
  Dst[0] = (UINT8)(Value & 0xFFU);
  Dst[1] = (UINT8)((Value >> 8) & 0xFFU);
  Dst[2] = (UINT8)((Value >> 16) & 0xFFU);
  Dst[3] = (UINT8)((Value >> 24) & 0xFFU);
}

/**
  Try to read a sealed volume's on-disk integrity metadata and pack it into the
  208-byte auth blob layout expected by XNU's APFS root-hash validator.
**/
STATIC
VOID
ApfsTryLoadRootHashBlob (IN AC_APFS_CONTAINER *Container, IN UINT64 OmapTreePaddr, IN UINT64 MaxXid,
                         IN UINT64 IntegrityMetaOid, IN OUT UINT8 *ScratchBlock, OUT AC_APFS_VOLUME_INFO *Info)
{
  RETURN_STATUS                   Status;
  UINT64                          ImPaddr;
  CONST APFS_INTEGRITY_META_PHYS *Im;
  UINT32                          HashSize;
  UINT32                          SlotOffset;

  if ((Container == NULL) || (ScratchBlock == NULL) || (Info == NULL) || (IntegrityMetaOid == 0ULL)) {
    return;
  }

  Status = ApfsOmapLookup (Container, OmapTreePaddr, IntegrityMetaOid, MaxXid, &ImPaddr);
  if (RETURN_ERROR (Status)) {
    return;
  }

  Status = ApfsReadBlock (Container, ImPaddr, ScratchBlock);
  if (RETURN_ERROR (Status) || !ApfsVerifyObjectChecksum (ScratchBlock, Container->BlockSize)) {
    return;
  }

  Im = (CONST APFS_INTEGRITY_META_PHYS *)ScratchBlock;
  if ((Im->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_INTEGRITY_META) {
    return;
  }

  HashSize = ApfsHashTypeToSize (Im->HashType);
  if ((HashSize == 0U) || (HashSize > 64U)) {
    return;
  }

  if ((Im->RootHashOffset < sizeof (APFS_OBJ_PHYS)) || (Im->RootHashOffset > Container->BlockSize) ||
      ((Container->BlockSize - Im->RootHashOffset) < HashSize)) {
    return;
  }

  ZeroMem (Info->RootHashBlob, sizeof (Info->RootHashBlob));
  ApfsWriteLe32 (Info->RootHashBlob + 0U, Im->Version);
  ApfsWriteLe32 (Info->RootHashBlob + 4U, 0U);
  ApfsWriteLe32 (Info->RootHashBlob + 8U, Im->HashType);
  ApfsWriteLe32 (Info->RootHashBlob + 12U, HashSize);

  if (Container->BlockSize == 8192U) {
    SlotOffset = 80U;
  } else if (Container->BlockSize == 16384U) {
    SlotOffset = 144U;
  } else {
    SlotOffset = 16U;
  }

  CopyMem (Info->RootHashBlob + SlotOffset, ScratchBlock + Im->RootHashOffset, HashSize);
  Info->HasRootHashBlob = TRUE;
}

/**
  Enumerate all live APFS volumes referenced by the latest NX superblock.
**/
STATIC
RETURN_STATUS
ApfsDiscoverVolumes (IN AC_APFS_CONTAINER *Container, IN CONST APFS_NX_SUPERBLOCK *Nx)
{
  RETURN_STATUS          Status;
  UINT8                 *VolBuf;
  UINT8                 *OmapBuf;
  UINT32                 MaxFs;
  UINT32                 Index;
  UINT64                 VolOid;
  UINT64                 VolPaddr;
  CONST APFS_SUPERBLOCK *Sb;
  CONST APFS_OMAP_PHYS  *VolOmap;
  APFS_VOLUME_RECORD    *Rec;

  VolBuf  = (UINT8 *)ApfsAlloc (&Container->IoOps, Container->BlockSize);
  OmapBuf = (UINT8 *)ApfsAlloc (&Container->IoOps, Container->BlockSize);
  if ((VolBuf == NULL) || (OmapBuf == NULL)) {
    ApfsFree (&Container->IoOps, VolBuf);
    ApfsFree (&Container->IoOps, OmapBuf);
    return RETURN_OUT_OF_RESOURCES;
  }

  MaxFs = Nx->MaxFileSystems;
  if (MaxFs > APFS_NX_MAX_FILE_SYSTEMS) {
    MaxFs = APFS_NX_MAX_FILE_SYSTEMS;
  }

  Container->VolumeCount = 0U;

  for (Index = 0; Index < MaxFs; Index++) {
    VolOid = Nx->FsOid[Index];
    if (VolOid == 0ULL) {
      continue;
    }

    Status = ApfsOmapLookup (Container, Container->OmapTreePaddr, VolOid, Container->Xid, &VolPaddr);
    if (RETURN_ERROR (Status)) {
      continue;
    }

    Status = ApfsReadBlock (Container, VolPaddr, VolBuf);
    if (RETURN_ERROR (Status)) {
      continue;
    }

    if (!ApfsVerifyObjectChecksum (VolBuf, Container->BlockSize)) {
      continue;
    }

    Sb = (CONST APFS_SUPERBLOCK *)VolBuf;
    if ((Sb->Magic != APFS_VOL_MAGIC) || ((Sb->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_FS) ||
        (Sb->OmapOid == 0ULL) || (Sb->RootTreeOid == 0ULL)) {
      continue;
    }

    Status = ApfsReadBlock (Container, Sb->OmapOid, OmapBuf);
    if (RETURN_ERROR (Status)) {
      continue;
    }

    if (!ApfsVerifyObjectChecksum (OmapBuf, Container->BlockSize)) {
      continue;
    }

    VolOmap = (CONST APFS_OMAP_PHYS *)OmapBuf;
    if (((VolOmap->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_OMAP) || (VolOmap->TreeOid == 0ULL)) {
      continue;
    }

    Rec                  = &Container->Volumes[Container->VolumeCount];
    Rec->VolumeOid       = VolOid;
    Rec->SuperblockPaddr = VolPaddr;
    Rec->OmapTreePaddr   = VolOmap->TreeOid;
    Rec->RootTreeOid     = Sb->RootTreeOid;
    Rec->RootTreeXid     = (Sb->Obj.Xid != 0ULL) ? Sb->Obj.Xid : Container->Xid;

    Rec->Info.Index            = Container->VolumeCount;
    Rec->Info.VolumeOid        = VolOid;
    Rec->Info.Role             = Sb->Role;
    Rec->Info.Features         = Sb->Features;
    Rec->Info.IncompatFeatures = Sb->IncompatibleFeatures;
    Rec->Info.BlockCount       = Container->BlockCount;
    Rec->Info.AllocCount       = Sb->FsAllocCount;
    Rec->Info.NumFiles         = Sb->NumFiles;
    Rec->Info.NumDirectories   = Sb->NumDirectories;
    Rec->Info.LastModTimeNs    = Sb->LastModTime;
    CopyMem (Rec->Info.VolumeUuid, Sb->VolUuid, sizeof (Rec->Info.VolumeUuid));
    CopyMem (Rec->Info.VolumeGroupUuid, Sb->VolGroupId, sizeof (Rec->Info.VolumeGroupUuid));
    CopyMem (Rec->Info.VolumeName, Sb->VolName, sizeof (Rec->Info.VolumeName) - 1U);
    Rec->Info.VolumeName[sizeof (Rec->Info.VolumeName) - 1U] = '\0';

    if (((Sb->IncompatibleFeatures & APFS_INCOMPAT_SEALED_VOLUME) != 0ULL) && (Sb->IntegrityMetaOid != 0ULL)) {
      ApfsTryLoadRootHashBlob (Container, Rec->OmapTreePaddr, Rec->RootTreeXid, Sb->IntegrityMetaOid, OmapBuf,
                               &Rec->Info);
    }

    Container->VolumeCount++;
  }

  ApfsFree (&Container->IoOps, VolBuf);
  ApfsFree (&Container->IoOps, OmapBuf);
  return RETURN_SUCCESS;
}

/**
  Probe and open an APFS container using the latest valid checkpoint superblock.
**/
RETURN_STATUS
EFIAPI
AcApfsOpenContainer (IN CONST AC_APFS_IO_OPS *IoOps, OUT AC_APFS_CONTAINER **Container)
{
  RETURN_STATUS             Status;
  UINT8                    *ProbeBuf;
  UINT8                    *BestNxBuf;
  UINT8                    *CurBuf;
  CONST APFS_NX_SUPERBLOCK *ProbeNx;
  CONST APFS_NX_SUPERBLOCK *BestNx;
  CONST APFS_NX_SUPERBLOCK *CurNx;
  CONST APFS_OMAP_PHYS     *NxOmap;
  UINT32                    BlockSize;
  UINT32                    DescBlocks;
  UINT64                    DescBase;
  UINT32                    Index;
  AC_APFS_CONTAINER        *Ctx;

  if ((IoOps == NULL) || (IoOps->ReadBytes == NULL) || (IoOps->AllocatePool == NULL) || (IoOps->FreePool == NULL) ||
      (Container == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  *Container = NULL;

  //
  // Read block 0 using the default 4 KiB probe size to discover block geometry.
  //
  ProbeBuf = (UINT8 *)ApfsAlloc (IoOps, APFS_NX_DEFAULT_BLOCK_SIZE);
  if (ProbeBuf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Status = IoOps->ReadBytes (IoOps->Context, 0ULL, APFS_NX_DEFAULT_BLOCK_SIZE, ProbeBuf);
  if (RETURN_ERROR (Status)) {
    ApfsFree (IoOps, ProbeBuf);
    return Status;
  }

  ProbeNx = (CONST APFS_NX_SUPERBLOCK *)ProbeBuf;
  if ((ProbeNx->Magic != APFS_NX_MAGIC) ||
      ((ProbeNx->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_NX_SUPERBLOCK) ||
      !ApfsIsValidBlockSize (ProbeNx->BlockSize)) {
    ApfsFree (IoOps, ProbeBuf);
    return RETURN_UNSUPPORTED;
  }

  BlockSize = ProbeNx->BlockSize;
  ApfsFree (IoOps, ProbeBuf);

  BestNxBuf = (UINT8 *)ApfsAlloc (IoOps, BlockSize);
  CurBuf    = (UINT8 *)ApfsAlloc (IoOps, BlockSize);
  if ((BestNxBuf == NULL) || (CurBuf == NULL)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return RETURN_OUT_OF_RESOURCES;
  }

  //
  // Read full block 0 with the actual container block size and validate it.
  //
  Status = IoOps->ReadBytes (IoOps->Context, 0ULL, BlockSize, BestNxBuf);
  if (RETURN_ERROR (Status)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return Status;
  }

  if (!ApfsValidateNxSuperblock (BestNxBuf, BlockSize)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return RETURN_UNSUPPORTED;
  }

  BestNx = (CONST APFS_NX_SUPERBLOCK *)BestNxBuf;

  //
  // Scan the contiguous checkpoint descriptor ring for the newest valid NXSB.
  //
  if (((BestNx->XpDescBlocks & APFS_NX_XP_DESC_IS_TREE) == 0U) && (BestNx->XpDescBase > 0)) {
    DescBlocks = BestNx->XpDescBlocks & APFS_NX_XP_DESC_BLOCKS_MASK;
    DescBase   = (UINT64)BestNx->XpDescBase;

    //
    // Cap scan length for safety against malformed images.
    //
    if (DescBlocks > 4096U) {
      DescBlocks = 4096U;
    }

    for (Index = 0; Index < DescBlocks; Index++) {
      if ((DescBase + Index) >= BestNx->BlockCount) {
        break;
      }

      Status = IoOps->ReadBytes (IoOps->Context, (DescBase + Index) * (UINT64)BlockSize, BlockSize, CurBuf);
      if (RETURN_ERROR (Status)) {
        continue;
      }

      if (!ApfsValidateNxSuperblock (CurBuf, BlockSize)) {
        continue;
      }

      CurNx = (CONST APFS_NX_SUPERBLOCK *)CurBuf;
      if (CurNx->Obj.Xid > BestNx->Obj.Xid) {
        CopyMem (BestNxBuf, CurBuf, BlockSize);
      }
    }
  }

  BestNx = (CONST APFS_NX_SUPERBLOCK *)BestNxBuf;

  //
  // Read and verify the container physical OMAP object.
  //
  Status = IoOps->ReadBytes (IoOps->Context, BestNx->OmapOid * (UINT64)BlockSize, BlockSize, CurBuf);
  if (RETURN_ERROR (Status)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return Status;
  }

  if (!ApfsVerifyObjectChecksum (CurBuf, BlockSize)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return RETURN_VOLUME_CORRUPTED;
  }

  NxOmap = (CONST APFS_OMAP_PHYS *)CurBuf;
  if (((NxOmap->Obj.Type & APFS_OBJECT_TYPE_MASK) != APFS_OBJECT_TYPE_OMAP) || (NxOmap->TreeOid == 0ULL)) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return RETURN_VOLUME_CORRUPTED;
  }

  Ctx = (AC_APFS_CONTAINER *)ApfsAlloc (IoOps, sizeof (AC_APFS_CONTAINER));
  if (Ctx == NULL) {
    ApfsFree (IoOps, BestNxBuf);
    ApfsFree (IoOps, CurBuf);
    return RETURN_OUT_OF_RESOURCES;
  }

  CopyMem (&Ctx->IoOps, IoOps, sizeof (AC_APFS_IO_OPS));
  Ctx->BlockSize     = BlockSize;
  Ctx->BlockCount    = BestNx->BlockCount;
  Ctx->Xid           = BestNx->Obj.Xid;
  Ctx->OmapTreePaddr = NxOmap->TreeOid;
  CopyMem (Ctx->Uuid, BestNx->Uuid, sizeof (Ctx->Uuid));

  Status = ApfsDiscoverVolumes (Ctx, BestNx);

  ApfsFree (IoOps, BestNxBuf);
  ApfsFree (IoOps, CurBuf);

  if (RETURN_ERROR (Status)) {
    ApfsFree (IoOps, Ctx);
    return Status;
  }

  *Container = Ctx;
  return RETURN_SUCCESS;
}

/**
  Close an APFS container and release its resources.
**/
VOID EFIAPI
AcApfsCloseContainer (IN AC_APFS_CONTAINER *Container)
{
  AC_APFS_IO_OPS IoOps;

  if (Container == NULL) {
    return;
  }

  CopyMem (&IoOps, &Container->IoOps, sizeof (IoOps));
  ApfsFree (&IoOps, Container);
}

/**
  Query basic properties of an opened APFS container.
**/
RETURN_STATUS
EFIAPI
AcApfsGetContainerInfo (IN AC_APFS_CONTAINER *Container, OUT UINT32 *BlockSize OPTIONAL,
                        OUT UINT64 *BlockCount OPTIONAL, OUT UINT8 *ContainerUuid OPTIONAL,
                        OUT UINT32 *VolumeCount OPTIONAL)
{
  if (Container == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  if (BlockSize != NULL) {
    *BlockSize = Container->BlockSize;
  }

  if (BlockCount != NULL) {
    *BlockCount = Container->BlockCount;
  }

  if (ContainerUuid != NULL) {
    CopyMem (ContainerUuid, Container->Uuid, sizeof (Container->Uuid));
  }

  if (VolumeCount != NULL) {
    *VolumeCount = Container->VolumeCount;
  }

  return RETURN_SUCCESS;
}

/**
  Retrieve metadata for a discovered volume by 0-based index.
**/
RETURN_STATUS
EFIAPI
AcApfsGetVolumeInfo (IN AC_APFS_CONTAINER *Container, IN UINT32 Index, OUT AC_APFS_VOLUME_INFO *VolumeInfo)
{
  if ((Container == NULL) || (VolumeInfo == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (Index >= Container->VolumeCount) {
    return RETURN_NOT_FOUND;
  }

  CopyMem (VolumeInfo, &Container->Volumes[Index].Info, sizeof (AC_APFS_VOLUME_INFO));
  return RETURN_SUCCESS;
}

/**
  Open a volume inside an opened container by 0-based index.
**/
RETURN_STATUS
EFIAPI
AcApfsOpenVolume (IN AC_APFS_CONTAINER *Container, IN UINT32 Index, OUT AC_APFS_VOLUME **Volume)
{
  AC_APFS_VOLUME           *Vol;
  CONST APFS_VOLUME_RECORD *Rec;

  if ((Container == NULL) || (Volume == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  *Volume = NULL;

  if (Index >= Container->VolumeCount) {
    return RETURN_NOT_FOUND;
  }

  Rec = &Container->Volumes[Index];
  Vol = (AC_APFS_VOLUME *)ApfsAlloc (&Container->IoOps, sizeof (AC_APFS_VOLUME));
  if (Vol == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Vol->Container       = Container;
  Vol->VolumeIndex     = Index;
  Vol->OmapTreePaddr   = Rec->OmapTreePaddr;
  Vol->RootTreeOid     = Rec->RootTreeOid;
  Vol->MaxXid          = (Rec->RootTreeXid > Container->Xid) ? Rec->RootTreeXid : Container->Xid;
  Vol->CaseInsensitive = ((Rec->Info.IncompatFeatures & APFS_FEATURE_CASE_INSENSITIVE) != 0ULL);
  CopyMem (&Vol->Info, &Rec->Info, sizeof (AC_APFS_VOLUME_INFO));

  *Volume = Vol;
  return RETURN_SUCCESS;
}

/**
  Close an opened APFS volume.
**/
VOID EFIAPI
AcApfsCloseVolume (IN AC_APFS_VOLUME *Volume)
{
  if ((Volume == NULL) || (Volume->Container == NULL)) {
    return;
  }

  ApfsFree (&Volume->Container->IoOps, Volume);
}

/**
  Retrieve metadata for an opened volume.
**/
RETURN_STATUS
EFIAPI
AcApfsQueryVolumeInfo (IN AC_APFS_VOLUME *Volume, OUT AC_APFS_VOLUME_INFO *VolumeInfo)
{
  if ((Volume == NULL) || (VolumeInfo == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  CopyMem (VolumeInfo, &Volume->Info, sizeof (AC_APFS_VOLUME_INFO));
  return RETURN_SUCCESS;
}
