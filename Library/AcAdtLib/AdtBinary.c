/** @file
  Apple Device Tree binary deserializer (AcAdtParse) and serializer (AcAdtSerialize).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

/**
  Recursively parse a single serialized ADT node from [Buf + *Offset, Buf + Size).
**/
STATIC
RETURN_STATUS
AdtParseNode (IN AC_ADT_TREE *Tree, IN CONST UINT8 *Buf, IN UINTN Size, IN OUT UINTN *Offset, IN UINT32 Depth,
              OUT AC_ADT_NODE **NodeOut)
{
  UINT32        NProps;
  UINT32        NChildren;
  AC_ADT_NODE  *Node;
  UINT32        Idx;
  RETURN_STATUS Status;

  if (Depth >= ADT_MAX_DEPTH) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((*Offset > Size) || ((Size - *Offset) < ADT_NODE_HDR_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  NProps    = AdtReadLe32 (Buf + *Offset);
  NChildren = AdtReadLe32 (Buf + *Offset + 4U);
  *Offset += ADT_NODE_HDR_SIZE;

  if ((NProps > ((Size - *Offset) / ADT_PROP_HDR_SIZE)) || (NChildren > ((Size - *Offset) / ADT_NODE_HDR_SIZE))) {
    return RETURN_INVALID_PARAMETER;
  }

  Node = AdtCreateEmptyNode (&Tree->MemOps);
  if (Node == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  for (Idx = 0U; Idx < NProps; Idx++) {
    CHAR8  PropName[AC_ADT_PROP_NAME_MAX];
    UINT32 RawLen;
    UINT32 PropLen;
    UINTN  PaddedLen;
    UINTN  NameIdx;

    if ((Size - *Offset) < ADT_PROP_HDR_SIZE) {
      AdtFreeNodeRecursive (&Tree->MemOps, Node);
      return RETURN_INVALID_PARAMETER;
    }

    ZeroMem (PropName, sizeof (PropName));
    for (NameIdx = 0U; NameIdx < (AC_ADT_PROP_NAME_MAX - 1U); NameIdx++) {
      UINT8 Ch = Buf[*Offset + NameIdx];
      if (Ch == 0U) {
        break;
      }

      PropName[NameIdx] = (CHAR8)Ch;
    }

    RawLen = AdtReadLe32 (Buf + *Offset + AC_ADT_PROP_NAME_MAX);
    *Offset += ADT_PROP_HDR_SIZE;

    PropLen   = RawLen & ADT_PROP_LEN_MASK;
    PaddedLen = AdtAlign4 ((UINTN)PropLen);
    if ((PaddedLen < (UINTN)PropLen) || (PaddedLen > (Size - *Offset))) {
      AdtFreeNodeRecursive (&Tree->MemOps, Node);
      return RETURN_INVALID_PARAMETER;
    }

    Status = AcAdtSetProperty (Tree, Node, PropName, (PropLen > 0U) ? (Buf + *Offset) : NULL, PropLen);
    if (RETURN_ERROR (Status)) {
      AdtFreeNodeRecursive (&Tree->MemOps, Node);
      return Status;
    }

    *Offset += PaddedLen;
  }

  for (Idx = 0U; Idx < NChildren; Idx++) {
    AC_ADT_NODE *Child;

    Status = AdtParseNode (Tree, Buf, Size, Offset, Depth + 1U, &Child);
    if (RETURN_ERROR (Status)) {
      AdtFreeNodeRecursive (&Tree->MemOps, Node);
      return Status;
    }

    AdtAppendChild (Node, Child);
  }

  *NodeOut = Node;
  return RETURN_SUCCESS;
}

/**
  Compute exact serialized byte size of Node and all its descendants.
**/
STATIC
RETURN_STATUS
AdtMeasureNode (IN CONST AC_ADT_NODE *Node, IN UINT32 Depth, IN OUT UINTN *TotalSize)
{
  CONST AC_ADT_PROP *Prop;
  CONST AC_ADT_NODE *Child;
  UINTN              EntryBytes;
  RETURN_STATUS      Status;

  if (Depth >= ADT_MAX_DEPTH) {
    return RETURN_INVALID_PARAMETER;
  }

  if (*TotalSize > (MAX_UINTN - ADT_NODE_HDR_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  *TotalSize += ADT_NODE_HDR_SIZE;

  for (Prop = Node->PropHead; Prop != NULL; Prop = Prop->Next) {
    EntryBytes = ADT_PROP_HDR_SIZE + AdtAlign4 ((UINTN)Prop->Size);
    if (*TotalSize > (MAX_UINTN - EntryBytes)) {
      return RETURN_INVALID_PARAMETER;
    }

    *TotalSize += EntryBytes;
  }

  for (Child = Node->ChildHead; Child != NULL; Child = Child->NextSibling) {
    Status = AdtMeasureNode (Child, Depth + 1U, TotalSize);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  return RETURN_SUCCESS;
}

/**
  Recursively serialize Node into Dst starting at *Offset (buffer already sized).
**/
STATIC
VOID
AdtEmitNode (IN CONST AC_ADT_NODE *Node, OUT UINT8 *Dst, IN OUT UINTN *Offset)
{
  CONST AC_ADT_PROP *Prop;
  CONST AC_ADT_NODE *Child;
  UINTN              PaddedLen;

  AdtWriteLe32 (Dst + *Offset, Node->PropCount);
  AdtWriteLe32 (Dst + *Offset + 4U, Node->ChildCount);
  *Offset += ADT_NODE_HDR_SIZE;

  for (Prop = Node->PropHead; Prop != NULL; Prop = Prop->Next) {
    ZeroMem (Dst + *Offset, AC_ADT_PROP_NAME_MAX);
    CopyMem (Dst + *Offset, Prop->Name, AC_ADT_PROP_NAME_MAX);
    AdtWriteLe32 (Dst + *Offset + AC_ADT_PROP_NAME_MAX, Prop->Size);
    *Offset += ADT_PROP_HDR_SIZE;

    PaddedLen = AdtAlign4 ((UINTN)Prop->Size);
    if (PaddedLen > 0U) {
      ZeroMem (Dst + *Offset, PaddedLen);
      if (Prop->Size > 0U) {
        CopyMem (Dst + *Offset, Prop->Value, (UINTN)Prop->Size);
      }

      *Offset += PaddedLen;
    }
  }

  for (Child = Node->ChildHead; Child != NULL; Child = Child->NextSibling) {
    AdtEmitNode (Child, Dst, Offset);
  }
}

/**
  Parse a serialized binary Apple Device Tree into an editable DOM tree.
**/
RETURN_STATUS
EFIAPI
AcAdtParse (IN CONST AC_ADT_MEM_OPS *MemOps, IN CONST VOID *Data, IN UINTN Size, OUT AC_ADT_TREE **TreeOut)
{
  AC_ADT_TREE  *Tree;
  UINTN         Offset;
  RETURN_STATUS Status;

  if ((MemOps == NULL) || (MemOps->Alloc == NULL) || (MemOps->Free == NULL) || (Data == NULL) || (TreeOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Tree = (AC_ADT_TREE *)AdtAllocZero (MemOps, sizeof (AC_ADT_TREE));
  if (Tree == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Tree->MemOps = *MemOps;
  Offset       = 0U;
  Status       = AdtParseNode (Tree, (CONST UINT8 *)Data, Size, &Offset, 0U, &Tree->Root);
  if (RETURN_ERROR (Status)) {
    AcAdtDestroy (Tree);
    return Status;
  }

  *TreeOut = Tree;
  return RETURN_SUCCESS;
}

/**
  Serialize an ADT DOM tree into XNU binary Apple Device Tree format.
**/
RETURN_STATUS
EFIAPI
AcAdtSerialize (IN CONST AC_ADT_TREE *Tree, OUT VOID *Dst OPTIONAL, IN OUT UINTN *DstSize)
{
  UINTN         RequiredSize;
  UINTN         Offset;
  RETURN_STATUS Status;

  if ((Tree == NULL) || (Tree->Root == NULL) || (DstSize == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  RequiredSize = 0U;
  Status       = AdtMeasureNode (Tree->Root, 0U, &RequiredSize);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((Dst == NULL) || (*DstSize < RequiredSize)) {
    *DstSize = RequiredSize;
    return RETURN_BUFFER_TOO_SMALL;
  }

  Offset = 0U;
  AdtEmitNode (Tree->Root, (UINT8 *)Dst, &Offset);
  *DstSize = Offset;
  return RETURN_SUCCESS;
}
