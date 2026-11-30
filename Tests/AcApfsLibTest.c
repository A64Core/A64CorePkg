/** @file
  Cross-platform synthetic in-memory APFS unit tests for AcApfsLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcApfsLib.h>
#include "ApfsInternal.h"

#define TEST_BLOCK_SIZE  4096U
#define TEST_BLOCK_COUNT 8U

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

UINTN
EFIAPI
AsciiStrLen (IN CONST CHAR8 *String)
{
  return strlen (String);
}

STATIC int gLiveAllocs = 0;

typedef struct {
  UINT8 *Image;
  UINT64 ImageSize;
} MEM_DISK_CTX;

STATIC
RETURN_STATUS
EFIAPI
MemReadBytes (IN VOID *Context, IN UINT64 ByteOffset, IN UINTN BufferSize, OUT VOID *Buffer)
{
  MEM_DISK_CTX *Ctx;

  Ctx = (MEM_DISK_CTX *)Context;
  if ((ByteOffset > Ctx->ImageSize) || ((UINT64)BufferSize > (Ctx->ImageSize - ByteOffset))) {
    return RETURN_INVALID_PARAMETER;
  }

  memcpy (Buffer, Ctx->Image + ByteOffset, BufferSize);
  return RETURN_SUCCESS;
}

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
VOID
StampBlockChecksum (IN OUT UINT8 *Block)
{
  APFS_OBJ_PHYS *Obj;

  Obj        = (APFS_OBJ_PHYS *)Block;
  Obj->Cksum = ApfsComputeFletcher64 (Block, TEST_BLOCK_SIZE);
}

/**
  Build a single-entry fixed-KV OMAP root leaf node mapping Oid -> PhysBlock.
**/
STATIC
VOID
BuildSingleOmapNode (OUT UINT8 *Block, IN UINT64 NodeOid, IN UINT64 Xid, IN UINT64 MapOid, IN UINT64 MapPhysBlock)
{
  APFS_BTREE_NODE_PHYS *Node;
  APFS_BTREE_INFO      *Info;
  APFS_KVOFF           *Toc;
  APFS_OMAP_KEY        *Key;
  APFS_OMAP_VAL        *Val;
  UINT32                DataOff;
  UINT32                ValEnd;

  memset (Block, 0, TEST_BLOCK_SIZE);
  Node              = (APFS_BTREE_NODE_PHYS *)Block;
  Node->Obj.Oid     = NodeOid;
  Node->Obj.Xid     = Xid;
  Node->Obj.Type    = APFS_OBJ_PHYSICAL | APFS_OBJECT_TYPE_BTREE;
  Node->Obj.Subtype = APFS_OBJECT_TYPE_OMAP;
  Node->Flags       = APFS_BTNODE_ROOT | APFS_BTNODE_LEAF | APFS_BTNODE_FIXED_KV_SIZE;
  Node->Level       = 0;
  Node->NKeys       = 1;

  Node->TableSpace.Off = 0;
  Node->TableSpace.Len = sizeof (APFS_KVOFF);

  DataOff = (UINT32)OFFSET_OF (APFS_BTREE_NODE_PHYS, Data);
  ValEnd  = TEST_BLOCK_SIZE - (UINT32)sizeof (APFS_BTREE_INFO);

  Toc    = (APFS_KVOFF *)(Block + DataOff);
  Toc->K = 0;
  Toc->V = sizeof (APFS_OMAP_VAL);

  Key      = (APFS_OMAP_KEY *)(Block + DataOff + Node->TableSpace.Len);
  Key->Oid = MapOid;
  Key->Xid = Xid;

  Val        = (APFS_OMAP_VAL *)(Block + ValEnd - Toc->V);
  Val->Flags = 0;
  Val->Size  = TEST_BLOCK_SIZE;
  Val->Paddr = MapPhysBlock;

  Info                 = (APFS_BTREE_INFO *)(Block + ValEnd);
  Info->Fixed.NodeSize = TEST_BLOCK_SIZE;
  Info->Fixed.KeySize  = sizeof (APFS_OMAP_KEY);
  Info->Fixed.ValSize  = sizeof (APFS_OMAP_VAL);
  Info->KeyCount       = 1;
  Info->NodeCount      = 1;

  StampBlockChecksum (Block);
}

/**
  Build a synthetic 8-block APFS container with one System volume containing
  "/hello.bin" ("A64CoreAPFS!").
**/
STATIC
VOID
BuildSyntheticApfsImage (OUT UINT8 *Img)
{
  const UINT64 Xid         = 1ULL;
  const UINT64 VolOid      = 0x400ULL;
  const UINT64 RootTreeOid = 0x500ULL;
  const UINT64 FileIno     = 16ULL;
  const char  *Payload     = "A64CoreAPFS!";
  const UINTN  PayloadLen  = strlen (Payload);

  memset (Img, 0, TEST_BLOCK_SIZE * TEST_BLOCK_COUNT);

  //
  // Block 0: NX container superblock.
  //
  APFS_NX_SUPERBLOCK *Nx = (APFS_NX_SUPERBLOCK *)(Img + 0 * TEST_BLOCK_SIZE);
  Nx->Obj.Oid            = 1ULL;
  Nx->Obj.Xid            = Xid;
  Nx->Obj.Type           = APFS_OBJ_EPHEMERAL | APFS_OBJECT_TYPE_NX_SUPERBLOCK;
  Nx->Magic              = APFS_NX_MAGIC;
  Nx->BlockSize          = TEST_BLOCK_SIZE;
  Nx->BlockCount         = TEST_BLOCK_COUNT;
  Nx->OmapOid            = 1ULL;
  Nx->MaxFileSystems     = 1U;
  Nx->FsOid[0]           = VolOid;
  StampBlockChecksum ((UINT8 *)Nx);

  //
  // Block 1: Container OMAP physical object -> tree at Block 2.
  //
  APFS_OMAP_PHYS *NxOmap = (APFS_OMAP_PHYS *)(Img + 1 * TEST_BLOCK_SIZE);
  NxOmap->Obj.Oid        = 1ULL;
  NxOmap->Obj.Xid        = Xid;
  NxOmap->Obj.Type       = APFS_OBJ_PHYSICAL | APFS_OBJECT_TYPE_OMAP;
  NxOmap->TreeOid        = 2ULL;
  StampBlockChecksum ((UINT8 *)NxOmap);

  //
  // Block 2: Container OMAP B-Tree mapping VolOid -> Block 3.
  //
  BuildSingleOmapNode (Img + 2 * TEST_BLOCK_SIZE, 2ULL, Xid, VolOid, 3ULL);

  //
  // Block 3: Volume superblock (APSB).
  //
  APFS_SUPERBLOCK *Sb      = (APFS_SUPERBLOCK *)(Img + 3 * TEST_BLOCK_SIZE);
  Sb->Obj.Oid              = VolOid;
  Sb->Obj.Xid              = Xid;
  Sb->Obj.Type             = APFS_OBJ_VIRTUAL | APFS_OBJECT_TYPE_FS;
  Sb->Magic                = APFS_VOL_MAGIC;
  Sb->IncompatibleFeatures = APFS_FEATURE_CASE_INSENSITIVE;
  Sb->OmapOid              = 4ULL;
  Sb->RootTreeOid          = RootTreeOid;
  Sb->NumFiles             = 1ULL;
  Sb->NumDirectories       = 1ULL;
  Sb->Role                 = AC_APFS_VOL_ROLE_SYSTEM;
  memcpy (Sb->VolName, "SynthVol", 9);
  StampBlockChecksum ((UINT8 *)Sb);

  //
  // Block 4: Volume OMAP physical object -> tree at Block 5.
  //
  APFS_OMAP_PHYS *VolOmap = (APFS_OMAP_PHYS *)(Img + 4 * TEST_BLOCK_SIZE);
  VolOmap->Obj.Oid        = 4ULL;
  VolOmap->Obj.Xid        = Xid;
  VolOmap->Obj.Type       = APFS_OBJ_PHYSICAL | APFS_OBJECT_TYPE_OMAP;
  VolOmap->TreeOid        = 5ULL;
  StampBlockChecksum ((UINT8 *)VolOmap);

  //
  // Block 5: Volume OMAP B-Tree mapping RootTreeOid -> Block 6.
  //
  BuildSingleOmapNode (Img + 5 * TEST_BLOCK_SIZE, 5ULL, Xid, RootTreeOid, 6ULL);

  //
  // Block 6: Volume FS B-Tree root leaf with 4 sorted records:
  //   [0] (ino=2,  INODE)        root dir
  //   [1] (ino=2,  DIR_REC)      "hello.bin" -> ino=16
  //   [2] (ino=16, INODE)        regular file + DSTREAM (size=12)
  //   [3] (ino=16, FILE_EXTENT)  logical=0 -> phys block 7, len=4096
  //
  UINT8                *FsBlk    = Img + 6 * TEST_BLOCK_SIZE;
  APFS_BTREE_NODE_PHYS *FsNode   = (APFS_BTREE_NODE_PHYS *)FsBlk;
  UINT32                DataOff  = (UINT32)OFFSET_OF (APFS_BTREE_NODE_PHYS, Data);
  UINT32                ValEnd   = TEST_BLOCK_SIZE - (UINT32)sizeof (APFS_BTREE_INFO);
  UINT32                TocBytes = 4U * (UINT32)sizeof (APFS_KVLOC);
  APFS_KVLOC           *Toc      = (APFS_KVLOC *)(FsBlk + DataOff);
  UINT32                KeyCur   = 0U;
  UINT32                ValCur   = 0U;

  FsNode->Obj.Oid        = RootTreeOid;
  FsNode->Obj.Xid        = Xid;
  FsNode->Obj.Type       = APFS_OBJ_VIRTUAL | APFS_OBJECT_TYPE_BTREE;
  FsNode->Flags          = APFS_BTNODE_ROOT | APFS_BTNODE_LEAF;
  FsNode->Level          = 0;
  FsNode->NKeys          = 4;
  FsNode->TableSpace.Off = 0;
  FsNode->TableSpace.Len = (UINT16)TocBytes;

  UINT8 *KeyBase = FsBlk + DataOff + TocBytes;

  // Record 0: root dir inode
  {
    APFS_J_KEY       K = {AC_APFS_ROOT_DIR_INO | ((UINT64)APFS_TYPE_INODE << APFS_OBJ_TYPE_SHIFT)};
    APFS_J_INODE_VAL V;
    memset (&V, 0, sizeof (V));
    V.ParentId  = 1ULL;
    V.PrivateId = AC_APFS_ROOT_DIR_INO;
    V.Mode      = APFS_S_IFDIR | 0755;

    Toc[0].K.Off = (UINT16)KeyCur;
    Toc[0].K.Len = sizeof (K);
    memcpy (KeyBase + KeyCur, &K, sizeof (K));
    KeyCur += sizeof (K);

    ValCur += sizeof (V);
    Toc[0].V.Off = (UINT16)ValCur;
    Toc[0].V.Len = sizeof (V);
    memcpy (FsBlk + ValEnd - ValCur, &V, sizeof (V));
  }

  // Record 1: DIR_REC "hello.bin"
  {
    const char             *Name    = "hello.bin";
    UINT16                  NameLen = (UINT16)(strlen (Name) + 1U);
    UINT16                  KLen    = (UINT16)(sizeof (APFS_J_KEY) + sizeof (UINT32) + NameLen);
    UINT8                   KBuf[64];
    APFS_J_DREC_HASHED_KEY *DK = (APFS_J_DREC_HASHED_KEY *)KBuf;
    APFS_J_DREC_VAL         DV;

    memset (KBuf, 0, sizeof (KBuf));
    DK->Hdr.ObjIdAndType = AC_APFS_ROOT_DIR_INO | ((UINT64)APFS_TYPE_DIR_REC << APFS_OBJ_TYPE_SHIFT);
    DK->NameLenAndHash   = (UINT32)NameLen;
    memcpy (DK->Name, Name, NameLen);

    memset (&DV, 0, sizeof (DV));
    DV.FileId = FileIno;
    DV.Flags  = AC_APFS_ENTRY_TYPE_REG;

    Toc[1].K.Off = (UINT16)KeyCur;
    Toc[1].K.Len = KLen;
    memcpy (KeyBase + KeyCur, KBuf, KLen);
    KeyCur += KLen;

    ValCur += sizeof (DV);
    Toc[1].V.Off = (UINT16)ValCur;
    Toc[1].V.Len = sizeof (DV);
    memcpy (FsBlk + ValEnd - ValCur, &DV, sizeof (DV));
  }

  // Record 2: file inode + DSTREAM extended field
  {
    APFS_J_KEY        K = {FileIno | ((UINT64)APFS_TYPE_INODE << APFS_OBJ_TYPE_SHIFT)};
    UINT8             VBuf[256];
    APFS_J_INODE_VAL *IV;
    APFS_XF_BLOB     *Blob;
    APFS_X_FIELD     *Field;
    APFS_J_DSTREAM   *Ds;
    UINT16            VLen;

    memset (VBuf, 0, sizeof (VBuf));
    IV            = (APFS_J_INODE_VAL *)VBuf;
    IV->ParentId  = AC_APFS_ROOT_DIR_INO;
    IV->PrivateId = FileIno;
    IV->Mode      = APFS_S_IFREG | 0644;

    Blob           = (APFS_XF_BLOB *)(VBuf + sizeof (APFS_J_INODE_VAL));
    Blob->NumExts  = 1;
    Blob->UsedData = sizeof (APFS_J_DSTREAM);

    Field        = (APFS_X_FIELD *)(Blob + 1);
    Field->Type  = APFS_INO_EXT_TYPE_DSTREAM;
    Field->Flags = 0;
    Field->Size  = sizeof (APFS_J_DSTREAM);

    Ds              = (APFS_J_DSTREAM *)(Field + 1);
    Ds->Size        = PayloadLen;
    Ds->AllocedSize = TEST_BLOCK_SIZE;

    VLen =
      (UINT16)(sizeof (APFS_J_INODE_VAL) + sizeof (APFS_XF_BLOB) + sizeof (APFS_X_FIELD) + sizeof (APFS_J_DSTREAM));

    Toc[2].K.Off = (UINT16)KeyCur;
    Toc[2].K.Len = sizeof (K);
    memcpy (KeyBase + KeyCur, &K, sizeof (K));
    KeyCur += sizeof (K);

    ValCur += VLen;
    Toc[2].V.Off = (UINT16)ValCur;
    Toc[2].V.Len = VLen;
    memcpy (FsBlk + ValEnd - ValCur, VBuf, VLen);
  }

  // Record 3: FILE_EXTENT logical 0 -> phys block 7
  {
    APFS_J_FILE_EXTENT_KEY EK;
    APFS_J_FILE_EXTENT_VAL EV;

    EK.Hdr.ObjIdAndType = FileIno | ((UINT64)APFS_TYPE_FILE_EXTENT << APFS_OBJ_TYPE_SHIFT);
    EK.LogicalAddr      = 0ULL;

    EV.LenAndFlags  = TEST_BLOCK_SIZE;
    EV.PhysBlockNum = 7ULL;
    EV.CryptoId     = 0ULL;

    Toc[3].K.Off = (UINT16)KeyCur;
    Toc[3].K.Len = sizeof (EK);
    memcpy (KeyBase + KeyCur, &EK, sizeof (EK));
    KeyCur += sizeof (EK);

    ValCur += sizeof (EV);
    Toc[3].V.Off = (UINT16)ValCur;
    Toc[3].V.Len = sizeof (EV);
    memcpy (FsBlk + ValEnd - ValCur, &EV, sizeof (EV));
  }

  APFS_BTREE_INFO *FsInfo = (APFS_BTREE_INFO *)(FsBlk + ValEnd);
  FsInfo->Fixed.NodeSize  = TEST_BLOCK_SIZE;
  FsInfo->KeyCount        = 4;
  FsInfo->NodeCount       = 1;
  StampBlockChecksum (FsBlk);

  //
  // Block 7: File payload data.
  //
  memcpy (Img + 7 * TEST_BLOCK_SIZE, Payload, PayloadLen);
}

int
main (void)
{
  UINT8               Img[TEST_BLOCK_SIZE * TEST_BLOCK_COUNT];
  MEM_DISK_CTX        DiskCtx = {Img, sizeof (Img)};
  AC_APFS_IO_OPS      IoOps   = {&DiskCtx, MemReadBytes, TestAlloc, TestFree};
  AC_APFS_CONTAINER  *Container;
  AC_APFS_VOLUME     *Volume;
  AC_APFS_VOLUME_INFO VolInfo;
  AC_APFS_FILE_INFO   FileInfo;
  UINT64              Ino;
  UINT32              BlockSize;
  UINT32              VolCount;
  CHAR8               ReadBuf[32];
  UINTN               ReadLen;
  RETURN_STATUS       Status;

  BuildSyntheticApfsImage (Img);

  //
  // 1. Open container, verify volume metadata, case-insensitive path & file read.
  //
  Status = AcApfsOpenContainer (&IoOps, &Container);
  assert (Status == RETURN_SUCCESS);

  AcApfsGetContainerInfo (Container, &BlockSize, NULL, NULL, &VolCount);
  assert ((BlockSize == TEST_BLOCK_SIZE) && (VolCount == 1U));

  Status = AcApfsGetVolumeInfo (Container, 0U, &VolInfo);
  assert (Status == RETURN_SUCCESS);
  assert (strcmp (VolInfo.VolumeName, "SynthVol") == 0);
  assert (VolInfo.Role == AC_APFS_VOL_ROLE_SYSTEM);

  Status = AcApfsOpenVolume (Container, 0U, &Volume);
  assert (Status == RETURN_SUCCESS);

  Status = AcApfsResolvePath (Volume, AC_APFS_ROOT_DIR_INO, "/HELLO.BIN", &Ino, &FileInfo);
  assert (Status == RETURN_SUCCESS);
  assert ((Ino == 16ULL) && (FileInfo.FileSize == 12ULL));

  memset (ReadBuf, 0, sizeof (ReadBuf));
  ReadLen = sizeof (ReadBuf);
  Status  = AcApfsReadFile (Volume, &FileInfo, 0ULL, &ReadLen, ReadBuf);
  assert (Status == RETURN_SUCCESS);
  assert ((ReadLen == 12U) && (memcmp (ReadBuf, "A64CoreAPFS!", 12U) == 0));

  AcApfsCloseVolume (Volume);
  AcApfsCloseContainer (Container);
  assert (gLiveAllocs == 0);

  //
  // 2. Corrupt NXSB checksum and confirm container probe rejects it cleanly.
  //
  Img[40] ^= 0xFFU;
  Status = AcApfsOpenContainer (&IoOps, &Container);
  assert (RETURN_ERROR (Status));
  assert (gLiveAllocs == 0);

  printf ("AcApfsLibTest: PASS\n");
  return 0;
}
