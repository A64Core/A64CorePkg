/** @file
  APFS Object Map (OMAP) and Filesystem B-Tree lookup and range traversal.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "ApfsInternal.h"

/**
  Extract a key/value pointer pair from a validated B-Tree node.
**/
STATIC
RETURN_STATUS
ApfsBtreeGetEntry (IN CONST UINT8 *NodeBuf, IN UINT32 BlockSize, IN UINT32 FixedKeySize, IN UINT32 FixedValSize,
                   IN UINT32 EntryIndex, OUT CONST UINT8 **KeyPtr, OUT UINT16 *KeyLen, OUT CONST UINT8 **ValPtr,
                   OUT UINT16 *ValLen)
{
  CONST APFS_BTREE_NODE_PHYS *Node;
  BOOLEAN                     IsRoot;
  BOOLEAN                     IsLeaf;
  BOOLEAN                     IsFixed;
  UINT32                      DataOffset;
  UINT32                      TableStart;
  UINT32                      KeyAreaStart;
  UINT32                      ValAreaEnd;
  UINT32                      KeyOff;
  UINT32                      ValOff;
  UINT32                      KLen;
  UINT32                      VLen;
  CONST APFS_KVOFF           *KvOff;
  CONST APFS_KVLOC           *KvLoc;

  Node = (CONST APFS_BTREE_NODE_PHYS *)NodeBuf;
  if (EntryIndex >= Node->NKeys) {
    return RETURN_NOT_FOUND;
  }

  IsRoot     = ((Node->Flags & APFS_BTNODE_ROOT) != 0U);
  IsLeaf     = ((Node->Flags & APFS_BTNODE_LEAF) != 0U);
  IsFixed    = ((Node->Flags & APFS_BTNODE_FIXED_KV_SIZE) != 0U);
  DataOffset = (UINT32)OFFSET_OF (APFS_BTREE_NODE_PHYS, Data);

  if (IsRoot && (BlockSize < DataOffset + sizeof (APFS_BTREE_INFO))) {
    return RETURN_VOLUME_CORRUPTED;
  }

  ValAreaEnd   = BlockSize - (IsRoot ? (UINT32)sizeof (APFS_BTREE_INFO) : 0U);
  TableStart   = DataOffset + Node->TableSpace.Off;
  KeyAreaStart = TableStart + Node->TableSpace.Len;

  if ((TableStart > ValAreaEnd) || (KeyAreaStart > ValAreaEnd)) {
    return RETURN_VOLUME_CORRUPTED;
  }

  if (IsFixed) {
    if ((((UINT64)EntryIndex + 1ULL) * sizeof (APFS_KVOFF)) > Node->TableSpace.Len) {
      return RETURN_VOLUME_CORRUPTED;
    }

    KvOff  = (CONST APFS_KVOFF *)(NodeBuf + TableStart) + EntryIndex;
    KeyOff = KeyAreaStart + KvOff->K;
    KLen   = FixedKeySize;
    VLen   = IsLeaf ? FixedValSize : (((Node->Flags & APFS_BTNODE_HASHED) != 0U) ? 40U : 8U);

    if ((KvOff->V > ValAreaEnd) || (VLen > KvOff->V)) {
      return RETURN_VOLUME_CORRUPTED;
    }

    ValOff = ValAreaEnd - KvOff->V;
  } else {
    if ((((UINT64)EntryIndex + 1ULL) * sizeof (APFS_KVLOC)) > Node->TableSpace.Len) {
      return RETURN_VOLUME_CORRUPTED;
    }

    KvLoc  = (CONST APFS_KVLOC *)(NodeBuf + TableStart) + EntryIndex;
    KeyOff = KeyAreaStart + KvLoc->K.Off;
    KLen   = KvLoc->K.Len;
    VLen   = KvLoc->V.Len;

    if ((KvLoc->V.Off > ValAreaEnd) || (VLen > KvLoc->V.Off)) {
      return RETURN_VOLUME_CORRUPTED;
    }

    ValOff = ValAreaEnd - KvLoc->V.Off;
  }

  if ((KeyOff > ValAreaEnd) || (KLen > (ValAreaEnd - KeyOff)) || (KLen > MAX_UINT16) || (VLen > MAX_UINT16)) {
    return RETURN_VOLUME_CORRUPTED;
  }

  if ((ValOff < KeyAreaStart) || (ValOff + VLen > ValAreaEnd)) {
    return RETURN_VOLUME_CORRUPTED;
  }

  *KeyPtr = NodeBuf + KeyOff;
  *KeyLen = (UINT16)KLen;
  *ValPtr = NodeBuf + ValOff;
  *ValLen = (UINT16)VLen;
  return RETURN_SUCCESS;
}

/**
  Compare two OMAP keys by (Oid, Xid) ascending.
**/
STATIC
INTN
ApfsCompareOmapKey (IN CONST APFS_OMAP_KEY *A, IN UINT64 TargetOid, IN UINT64 MaxXid)
{
  if (A->Oid < TargetOid) {
    return -1;
  }

  if (A->Oid > TargetOid) {
    return 1;
  }

  if (A->Xid < MaxXid) {
    return -1;
  }

  if (A->Xid > MaxXid) {
    return 1;
  }

  return 0;
}

/**
  Look up a virtual OID in an APFS Object Map B-Tree.

  @param[in]  Container      Opened container.
  @param[in]  OmapTreePaddr  Physical block number of the OMAP B-Tree root node.
  @param[in]  TargetOid      Virtual object ID to resolve.
  @param[in]  MaxXid         Maximum transaction ID allowed.
  @param[out] PhysBlock      Resolved physical block number.

  @retval RETURN_SUCCESS    Mapping found.
  @retval RETURN_NOT_FOUND  No live mapping <= MaxXid found.
**/
RETURN_STATUS
ApfsOmapLookup (IN AC_APFS_CONTAINER *Container, IN UINT64 OmapTreePaddr, IN UINT64 TargetOid, IN UINT64 MaxXid,
                OUT UINT64 *PhysBlock)
{
  RETURN_STATUS               Status;
  UINT8                      *NodeBuf;
  UINT64                      CurPaddr;
  UINT32                      Depth;
  UINT32                      FixedKeySize;
  UINT32                      FixedValSize;
  CONST APFS_BTREE_NODE_PHYS *Node;
  CONST APFS_BTREE_INFO      *Info;
  UINT32                      Index;
  INTN                        FoundIdx;
  CONST UINT8                *KeyPtr;
  CONST UINT8                *ValPtr;
  UINT16                      KeyLen;
  UINT16                      ValLen;
  CONST APFS_OMAP_KEY        *OmapKey;
  CONST APFS_OMAP_VAL        *OmapVal;

  if ((Container == NULL) || (PhysBlock == NULL) || (OmapTreePaddr == 0ULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  NodeBuf = (UINT8 *)ApfsAlloc (&Container->IoOps, Container->BlockSize);
  if (NodeBuf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  CurPaddr     = OmapTreePaddr;
  FixedKeySize = (UINT32)sizeof (APFS_OMAP_KEY);
  FixedValSize = (UINT32)sizeof (APFS_OMAP_VAL);
  Status       = RETURN_NOT_FOUND;

  for (Depth = 0; Depth < APFS_MAX_BTREE_DEPTH; Depth++) {
    Status = ApfsReadBlock (Container, CurPaddr, NodeBuf);
    if (RETURN_ERROR (Status)) {
      break;
    }

    if (!ApfsVerifyObjectChecksum (NodeBuf, Container->BlockSize)) {
      Status = RETURN_VOLUME_CORRUPTED;
      break;
    }

    Node = (CONST APFS_BTREE_NODE_PHYS *)NodeBuf;
    if ((Depth == 0U) && ((Node->Flags & APFS_BTNODE_ROOT) != 0U)) {
      Info         = (CONST APFS_BTREE_INFO *)(NodeBuf + Container->BlockSize - sizeof (APFS_BTREE_INFO));
      FixedKeySize = Info->Fixed.KeySize;
      FixedValSize = Info->Fixed.ValSize;
    }

    if (Node->NKeys == 0U) {
      Status = RETURN_NOT_FOUND;
      break;
    }

    //
    // Find the last entry whose key <= (TargetOid, MaxXid).
    //
    FoundIdx = -1;
    for (Index = 0; Index < Node->NKeys; Index++) {
      Status = ApfsBtreeGetEntry (NodeBuf, Container->BlockSize, FixedKeySize, FixedValSize, Index, &KeyPtr, &KeyLen,
                                  &ValPtr, &ValLen);
      if (RETURN_ERROR (Status)) {
        break;
      }

      if (KeyLen < sizeof (APFS_OMAP_KEY)) {
        Status = RETURN_VOLUME_CORRUPTED;
        break;
      }

      OmapKey = (CONST APFS_OMAP_KEY *)KeyPtr;
      if (ApfsCompareOmapKey (OmapKey, TargetOid, MaxXid) <= 0) {
        FoundIdx = (INTN)Index;
      } else {
        break;
      }
    }

    if (RETURN_ERROR (Status)) {
      break;
    }

    if (FoundIdx < 0) {
      Status = RETURN_NOT_FOUND;
      break;
    }

    Status = ApfsBtreeGetEntry (NodeBuf, Container->BlockSize, FixedKeySize, FixedValSize, (UINT32)FoundIdx, &KeyPtr,
                                &KeyLen, &ValPtr, &ValLen);
    if (RETURN_ERROR (Status)) {
      break;
    }

    if ((Node->Flags & APFS_BTNODE_LEAF) != 0U) {
      OmapKey = (CONST APFS_OMAP_KEY *)KeyPtr;
      if ((OmapKey->Oid != TargetOid) || (OmapKey->Xid > MaxXid)) {
        Status = RETURN_NOT_FOUND;
        break;
      }

      if (ValLen < sizeof (APFS_OMAP_VAL)) {
        Status = RETURN_VOLUME_CORRUPTED;
        break;
      }

      OmapVal = (CONST APFS_OMAP_VAL *)ValPtr;
      if (((OmapVal->Flags & APFS_OMAP_VAL_DELETED) != 0U) || (OmapVal->Paddr == 0ULL)) {
        Status = RETURN_NOT_FOUND;
        break;
      }

      *PhysBlock = OmapVal->Paddr;
      Status     = RETURN_SUCCESS;
      break;
    }

    if (ValLen < sizeof (UINT64)) {
      Status = RETURN_VOLUME_CORRUPTED;
      break;
    }

    CurPaddr = *(CONST UINT64 *)ValPtr;
    if (CurPaddr == 0ULL) {
      Status = RETURN_VOLUME_CORRUPTED;
      break;
    }
  }

  ApfsFree (&Container->IoOps, NodeBuf);
  return Status;
}

/**
  Compare an FS B-Tree key header against (TargetObjId, TargetObjType).
**/
STATIC
INTN
ApfsCompareFsObjType (IN CONST UINT8 *KeyPtr, IN UINT16 KeyLen, IN UINT64 TargetObjId, IN UINT8 TargetObjType)
{
  UINT64 Raw;
  UINT64 ObjId;
  UINT8  ObjType;

  if (KeyLen < sizeof (APFS_J_KEY)) {
    return -1;
  }

  Raw     = ((CONST APFS_J_KEY *)KeyPtr)->ObjIdAndType;
  ObjId   = Raw & APFS_OBJ_ID_MASK;
  ObjType = (UINT8)(Raw >> APFS_OBJ_TYPE_SHIFT);

  if (ObjId < TargetObjId) {
    return -1;
  }

  if (ObjId > TargetObjId) {
    return 1;
  }

  if (ObjType < TargetObjType) {
    return -1;
  }

  if (ObjType > TargetObjType) {
    return 1;
  }

  return 0;
}

typedef struct {
  AC_APFS_VOLUME       *Volume;
  UINT64                TargetObjId;
  UINT8                 TargetObjType;
  UINT32                FixedKeySize;
  UINT32                FixedValSize;
  APFS_FS_SCAN_CALLBACK Callback;
  VOID                 *CallbackContext;
  BOOLEAN               Stop;
} APFS_FS_SCAN_STATE;

/**
  Recursively walk all FS B-Tree subtrees that overlap (TargetObjId, TargetObjType).
**/
STATIC
RETURN_STATUS
ApfsFsScanNode (IN APFS_FS_SCAN_STATE *State, IN UINT64 NodeOid, IN UINT32 Depth)
{
  RETURN_STATUS               Status;
  UINT64                      NodePaddr;
  UINT8                      *NodeBuf;
  CONST APFS_BTREE_NODE_PHYS *Node;
  CONST APFS_BTREE_INFO      *Info;
  UINT32                      Index;
  CONST UINT8                *KeyPtr;
  CONST UINT8                *ValPtr;
  UINT16                      KeyLen;
  UINT16                      ValLen;
  CONST UINT8                *NextKeyPtr;
  CONST UINT8                *NextValPtr;
  UINT16                      NextKeyLen;
  UINT16                      NextValLen;
  INTN                        Cmp;
  INTN                        NextCmp;
  UINT64                      ChildOid;

  if (Depth >= APFS_MAX_BTREE_DEPTH) {
    return RETURN_VOLUME_CORRUPTED;
  }

  Status =
    ApfsOmapLookup (State->Volume->Container, State->Volume->OmapTreePaddr, NodeOid, State->Volume->MaxXid, &NodePaddr);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  NodeBuf = (UINT8 *)ApfsAlloc (&State->Volume->Container->IoOps, State->Volume->Container->BlockSize);
  if (NodeBuf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Status = ApfsReadBlock (State->Volume->Container, NodePaddr, NodeBuf);
  if (RETURN_ERROR (Status)) {
    ApfsFree (&State->Volume->Container->IoOps, NodeBuf);
    return Status;
  }

  if (!ApfsVerifyObjectChecksum (NodeBuf, State->Volume->Container->BlockSize)) {
    ApfsFree (&State->Volume->Container->IoOps, NodeBuf);
    return RETURN_VOLUME_CORRUPTED;
  }

  Node = (CONST APFS_BTREE_NODE_PHYS *)NodeBuf;
  if ((Depth == 0U) && ((Node->Flags & APFS_BTNODE_ROOT) != 0U)) {
    Info = (CONST APFS_BTREE_INFO *)(NodeBuf + State->Volume->Container->BlockSize - sizeof (APFS_BTREE_INFO));
    State->FixedKeySize = Info->Fixed.KeySize;
    State->FixedValSize = Info->Fixed.ValSize;
  }

  if ((Node->Flags & APFS_BTNODE_LEAF) != 0U) {
    for (Index = 0; Index < Node->NKeys; Index++) {
      Status = ApfsBtreeGetEntry (NodeBuf, State->Volume->Container->BlockSize, State->FixedKeySize,
                                  State->FixedValSize, Index, &KeyPtr, &KeyLen, &ValPtr, &ValLen);
      if (RETURN_ERROR (Status)) {
        break;
      }

      Cmp = ApfsCompareFsObjType (KeyPtr, KeyLen, State->TargetObjId, State->TargetObjType);
      if (Cmp < 0) {
        continue;
      }

      if (Cmp > 0) {
        break;
      }

      if (!State->Callback (KeyPtr, KeyLen, ValPtr, ValLen, State->CallbackContext)) {
        State->Stop = TRUE;
        break;
      }
    }
  } else {
    for (Index = 0; (Index < Node->NKeys) && !State->Stop; Index++) {
      Status = ApfsBtreeGetEntry (NodeBuf, State->Volume->Container->BlockSize, State->FixedKeySize,
                                  State->FixedValSize, Index, &KeyPtr, &KeyLen, &ValPtr, &ValLen);
      if (RETURN_ERROR (Status)) {
        break;
      }

      Cmp = ApfsCompareFsObjType (KeyPtr, KeyLen, State->TargetObjId, State->TargetObjType);
      if (Cmp > 0) {
        break;
      }

      if (Index + 1U < Node->NKeys) {
        Status =
          ApfsBtreeGetEntry (NodeBuf, State->Volume->Container->BlockSize, State->FixedKeySize, State->FixedValSize,
                             Index + 1U, &NextKeyPtr, &NextKeyLen, &NextValPtr, &NextValLen);
        if (RETURN_ERROR (Status)) {
          break;
        }

        NextCmp = ApfsCompareFsObjType (NextKeyPtr, NextKeyLen, State->TargetObjId, State->TargetObjType);
        if (NextCmp < 0) {
          continue;
        }
      }

      if (ValLen < sizeof (UINT64)) {
        Status = RETURN_VOLUME_CORRUPTED;
        break;
      }

      ChildOid = *(CONST UINT64 *)ValPtr;
      Status   = ApfsFsScanNode (State, ChildOid, Depth + 1U);
      if (RETURN_ERROR (Status)) {
        break;
      }
    }
  }

  ApfsFree (&State->Volume->Container->IoOps, NodeBuf);
  return Status;
}

/**
  Scan all records in a volume FS B-Tree matching (ObjId, ObjType).
**/
RETURN_STATUS
ApfsFsScanObjType (IN AC_APFS_VOLUME *Volume, IN UINT64 ObjId, IN UINT8 ObjType, IN APFS_FS_SCAN_CALLBACK Callback,
                   IN VOID *Context)
{
  APFS_FS_SCAN_STATE State;

  if ((Volume == NULL) || (Callback == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (&State, sizeof (State));
  State.Volume          = Volume;
  State.TargetObjId     = ObjId;
  State.TargetObjType   = ObjType;
  State.Callback        = Callback;
  State.CallbackContext = Context;
  State.Stop            = FALSE;

  return ApfsFsScanNode (&State, Volume->RootTreeOid, 0U);
}

/**
  Compare an FS B-Tree key against (PrivateId, APFS_TYPE_FILE_EXTENT, LogicalAddr).
**/
STATIC
INTN
ApfsCompareExtentKey (IN CONST UINT8 *KeyPtr, IN UINT16 KeyLen, IN UINT64 PrivateId, IN UINT64 LogicalAddr)
{
  INTN                          Cmp;
  CONST APFS_J_FILE_EXTENT_KEY *ExtKey;

  Cmp = ApfsCompareFsObjType (KeyPtr, KeyLen, PrivateId, APFS_TYPE_FILE_EXTENT);
  if (Cmp != 0) {
    return Cmp;
  }

  if (KeyLen < sizeof (APFS_J_FILE_EXTENT_KEY)) {
    return -1;
  }

  ExtKey = (CONST APFS_J_FILE_EXTENT_KEY *)KeyPtr;
  if (ExtKey->LogicalAddr < LogicalAddr) {
    return -1;
  }

  if (ExtKey->LogicalAddr > LogicalAddr) {
    return 1;
  }

  return 0;
}

/**
  Point-lookup the file extent covering LogicalAddr in O(log N) time.
**/
RETURN_STATUS
ApfsFsFindExtent (IN AC_APFS_VOLUME *Volume, IN UINT64 PrivateId, IN UINT64 LogicalAddr, OUT UINT64 *ExtentLogicalStart,
                  OUT UINT64 *ExtentLengthBytes, OUT UINT64 *ExtentPhysBlock)
{
  RETURN_STATUS                 Status;
  UINT8                        *NodeBuf;
  UINT64                        CurOid;
  UINT64                        CurPaddr;
  UINT32                        Depth;
  UINT32                        FixedKeySize;
  UINT32                        FixedValSize;
  CONST APFS_BTREE_NODE_PHYS   *Node;
  CONST APFS_BTREE_INFO        *Info;
  UINT32                        Index;
  INTN                          FoundIdx;
  CONST UINT8                  *KeyPtr;
  CONST UINT8                  *ValPtr;
  UINT16                        KeyLen;
  UINT16                        ValLen;
  CONST APFS_J_FILE_EXTENT_KEY *ExtKey;
  CONST APFS_J_FILE_EXTENT_VAL *ExtVal;
  UINT64                        ExtLen;

  if ((Volume == NULL) || (ExtentLogicalStart == NULL) || (ExtentLengthBytes == NULL) || (ExtentPhysBlock == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  NodeBuf = (UINT8 *)ApfsAlloc (&Volume->Container->IoOps, Volume->Container->BlockSize);
  if (NodeBuf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  CurOid       = Volume->RootTreeOid;
  FixedKeySize = 0U;
  FixedValSize = 0U;
  Status       = RETURN_NOT_FOUND;

  for (Depth = 0; Depth < APFS_MAX_BTREE_DEPTH; Depth++) {
    Status = ApfsOmapLookup (Volume->Container, Volume->OmapTreePaddr, CurOid, Volume->MaxXid, &CurPaddr);
    if (RETURN_ERROR (Status)) {
      break;
    }

    Status = ApfsReadBlock (Volume->Container, CurPaddr, NodeBuf);
    if (RETURN_ERROR (Status)) {
      break;
    }

    if (!ApfsVerifyObjectChecksum (NodeBuf, Volume->Container->BlockSize)) {
      Status = RETURN_VOLUME_CORRUPTED;
      break;
    }

    Node = (CONST APFS_BTREE_NODE_PHYS *)NodeBuf;
    if ((Depth == 0U) && ((Node->Flags & APFS_BTNODE_ROOT) != 0U)) {
      Info         = (CONST APFS_BTREE_INFO *)(NodeBuf + Volume->Container->BlockSize - sizeof (APFS_BTREE_INFO));
      FixedKeySize = Info->Fixed.KeySize;
      FixedValSize = Info->Fixed.ValSize;
    }

    if (Node->NKeys == 0U) {
      Status = RETURN_NOT_FOUND;
      break;
    }

    FoundIdx = -1;
    for (Index = 0; Index < Node->NKeys; Index++) {
      Status = ApfsBtreeGetEntry (NodeBuf, Volume->Container->BlockSize, FixedKeySize, FixedValSize, Index, &KeyPtr,
                                  &KeyLen, &ValPtr, &ValLen);
      if (RETURN_ERROR (Status)) {
        break;
      }

      if (ApfsCompareExtentKey (KeyPtr, KeyLen, PrivateId, LogicalAddr) <= 0) {
        FoundIdx = (INTN)Index;
      } else {
        break;
      }
    }

    if (RETURN_ERROR (Status)) {
      break;
    }

    if (FoundIdx < 0) {
      Status = RETURN_NOT_FOUND;
      break;
    }

    Status = ApfsBtreeGetEntry (NodeBuf, Volume->Container->BlockSize, FixedKeySize, FixedValSize, (UINT32)FoundIdx,
                                &KeyPtr, &KeyLen, &ValPtr, &ValLen);
    if (RETURN_ERROR (Status)) {
      break;
    }

    if ((Node->Flags & APFS_BTNODE_LEAF) != 0U) {
      if ((ApfsCompareFsObjType (KeyPtr, KeyLen, PrivateId, APFS_TYPE_FILE_EXTENT) != 0) ||
          (KeyLen < sizeof (APFS_J_FILE_EXTENT_KEY)) || (ValLen < sizeof (APFS_J_FILE_EXTENT_VAL))) {
        Status = RETURN_NOT_FOUND;
        break;
      }

      ExtKey = (CONST APFS_J_FILE_EXTENT_KEY *)KeyPtr;
      ExtVal = (CONST APFS_J_FILE_EXTENT_VAL *)ValPtr;
      ExtLen = ExtVal->LenAndFlags & APFS_J_FILE_EXTENT_LEN_MASK;

      if ((LogicalAddr < ExtKey->LogicalAddr) || (LogicalAddr >= ExtKey->LogicalAddr + ExtLen)) {
        Status = RETURN_NOT_FOUND;
        break;
      }

      *ExtentLogicalStart = ExtKey->LogicalAddr;
      *ExtentLengthBytes  = ExtLen;
      *ExtentPhysBlock    = ExtVal->PhysBlockNum;
      Status              = RETURN_SUCCESS;
      break;
    }

    if (ValLen < sizeof (UINT64)) {
      Status = RETURN_VOLUME_CORRUPTED;
      break;
    }

    CurOid = *(CONST UINT64 *)ValPtr;
  }

  ApfsFree (&Volume->Container->IoOps, NodeBuf);
  return Status;
}
