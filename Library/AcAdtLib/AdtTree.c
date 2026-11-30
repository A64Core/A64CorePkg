/** @file
  Apple Device Tree DOM lifecycle, path resolution, and property mutation.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AdtInternal.h"

/**
  Compare two null-terminated ASCII strings for equality.
**/
STATIC
BOOLEAN
AdtAsciiEquals (IN CONST CHAR8 *Left, IN CONST CHAR8 *Right)
{
  while ((*Left != '\0') && (*Right != '\0')) {
    if (*Left != *Right) {
      return FALSE;
    }

    Left++;
    Right++;
  }

  return (*Left == *Right);
}

/**
  Compute length of a null-terminated ASCII string.
**/
STATIC
UINTN
AdtAsciiLen (IN CONST CHAR8 *Str)
{
  UINTN Len;

  Len = 0U;
  while (Str[Len] != '\0') {
    Len++;
  }

  return Len;
}

/**
  Allocate a zero-initialized buffer using MemOps.
**/
VOID *
AdtAllocZero (IN CONST AC_ADT_MEM_OPS *MemOps, IN UINTN Size)
{
  VOID *Ptr;

  Ptr = MemOps->Alloc (MemOps->Context, Size);
  if (Ptr != NULL) {
    ZeroMem (Ptr, Size);
  }

  return Ptr;
}

/**
  Allocate an empty ADT node.
**/
AC_ADT_NODE *
AdtCreateEmptyNode (IN CONST AC_ADT_MEM_OPS *MemOps)
{
  return (AC_ADT_NODE *)AdtAllocZero (MemOps, sizeof (AC_ADT_NODE));
}

/**
  Append a child node to Parent's child list.
**/
VOID
AdtAppendChild (IN OUT AC_ADT_NODE *Parent, IN AC_ADT_NODE *Child)
{
  Child->NextSibling = NULL;
  if (Parent->ChildTail == NULL) {
    Parent->ChildHead = Child;
    Parent->ChildTail = Child;
  } else {
    Parent->ChildTail->NextSibling = Child;
    Parent->ChildTail              = Child;
  }

  Parent->ChildCount++;
}

/**
  Recursively free a node and all its properties and child subtrees.
**/
VOID
AdtFreeNodeRecursive (IN CONST AC_ADT_MEM_OPS *MemOps, IN AC_ADT_NODE *Node)
{
  AC_ADT_PROP *Prop;
  AC_ADT_PROP *NextProp;
  AC_ADT_NODE *Child;
  AC_ADT_NODE *NextChild;

  if (Node == NULL) {
    return;
  }

  Prop = Node->PropHead;
  while (Prop != NULL) {
    NextProp = Prop->Next;
    if (Prop->Value != NULL) {
      MemOps->Free (MemOps->Context, Prop->Value);
    }

    MemOps->Free (MemOps->Context, Prop);
    Prop = NextProp;
  }

  Child = Node->ChildHead;
  while (Child != NULL) {
    NextChild = Child->NextSibling;
    AdtFreeNodeRecursive (MemOps, Child);
    Child = NextChild;
  }

  MemOps->Free (MemOps->Context, Node);
}

/**
  Return the ASCII name of a node (from its "name" property), or NULL if absent.
**/
STATIC
CONST CHAR8 *
AdtGetNodeName (IN CONST AC_ADT_NODE *Node)
{
  CONST AC_ADT_PROP *Prop;

  for (Prop = Node->PropHead; Prop != NULL; Prop = Prop->Next) {
    if (AdtAsciiEquals (Prop->Name, "name")) {
      if ((Prop->Value != NULL) && (Prop->Size > 0U) && (Prop->Value[Prop->Size - 1U] == 0U)) {
        return (CONST CHAR8 *)Prop->Value;
      }

      return NULL;
    }
  }

  return NULL;
}

/**
  Find an immediate child of Parent matching Name[0..NameLen-1].
**/
STATIC
AC_ADT_NODE *
AdtFindChild (IN AC_ADT_NODE *Parent, IN CONST CHAR8 *Name, IN UINTN NameLen)
{
  AC_ADT_NODE *Child;
  CONST CHAR8 *ChildName;

  for (Child = Parent->ChildHead; Child != NULL; Child = Child->NextSibling) {
    ChildName = AdtGetNodeName (Child);
    if ((ChildName != NULL) && (AdtAsciiLen (ChildName) == NameLen) && (CompareMem (ChildName, Name, NameLen) == 0)) {
      return Child;
    }
  }

  return NULL;
}

/**
  Create an empty Apple Device Tree containing a root "device-tree" node.
**/
RETURN_STATUS
EFIAPI
AcAdtCreate (IN CONST AC_ADT_MEM_OPS *MemOps, OUT AC_ADT_TREE **TreeOut)
{
  AC_ADT_TREE  *Tree;
  RETURN_STATUS Status;

  if ((MemOps == NULL) || (MemOps->Alloc == NULL) || (MemOps->Free == NULL) || (TreeOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Tree = (AC_ADT_TREE *)AdtAllocZero (MemOps, sizeof (AC_ADT_TREE));
  if (Tree == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Tree->MemOps = *MemOps;
  Tree->Root   = AdtCreateEmptyNode (&Tree->MemOps);
  if (Tree->Root == NULL) {
    MemOps->Free (MemOps->Context, Tree);
    return RETURN_OUT_OF_RESOURCES;
  }

  Status = AcAdtSetPropertyString (Tree, Tree->Root, "name", "device-tree");
  if (RETURN_ERROR (Status)) {
    AcAdtDestroy (Tree);
    return Status;
  }

  *TreeOut = Tree;
  return RETURN_SUCCESS;
}

/**
  Destroy an Apple Device Tree and release all owned memory.
**/
VOID EFIAPI
AcAdtDestroy (IN AC_ADT_TREE *Tree)
{
  AC_ADT_MEM_OPS MemOps;

  if (Tree == NULL) {
    return;
  }

  MemOps = Tree->MemOps;
  AdtFreeNodeRecursive (&MemOps, Tree->Root);
  MemOps.Free (MemOps.Context, Tree);
}

/**
  Return the root node of an ADT tree.
**/
AC_ADT_NODE *EFIAPI
AcAdtGetRoot (IN AC_ADT_TREE *Tree)
{
  if (Tree == NULL) {
    return NULL;
  }

  return Tree->Root;
}

/**
  Find an existing node by slash-separated path (e.g. "/chosen/memory-map").
**/
AC_ADT_NODE *EFIAPI
AcAdtFindNodeByPath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path)
{
  AC_ADT_NODE *Cur;
  CONST CHAR8 *Ptr;
  CONST CHAR8 *SegStart;
  UINTN        SegLen;

  if ((Tree == NULL) || (Tree->Root == NULL) || (Path == NULL)) {
    return NULL;
  }

  Cur = Tree->Root;
  Ptr = Path;
  while (*Ptr == '/') {
    Ptr++;
  }

  while (*Ptr != '\0') {
    SegStart = Ptr;
    while ((*Ptr != '\0') && (*Ptr != '/')) {
      Ptr++;
    }

    SegLen = (UINTN)(Ptr - SegStart);
    Cur    = AdtFindChild (Cur, SegStart, SegLen);
    if (Cur == NULL) {
      return NULL;
    }

    while (*Ptr == '/') {
      Ptr++;
    }
  }

  return Cur;
}

/**
  Find or create all nodes along a slash-separated path.
**/
RETURN_STATUS
EFIAPI
AcAdtEnsurePath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path, OUT AC_ADT_NODE **NodeOut)
{
  AC_ADT_NODE  *Cur;
  AC_ADT_NODE  *Child;
  CONST CHAR8  *Ptr;
  CONST CHAR8  *SegStart;
  UINTN         SegLen;
  CHAR8         NameBuf[AC_ADT_PROP_NAME_MAX];
  RETURN_STATUS Status;

  if ((Tree == NULL) || (Tree->Root == NULL) || (Path == NULL) || (NodeOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Cur = Tree->Root;
  Ptr = Path;
  while (*Ptr == '/') {
    Ptr++;
  }

  while (*Ptr != '\0') {
    SegStart = Ptr;
    while ((*Ptr != '\0') && (*Ptr != '/')) {
      Ptr++;
    }

    SegLen = (UINTN)(Ptr - SegStart);
    if ((SegLen == 0U) || (SegLen >= AC_ADT_PROP_NAME_MAX)) {
      return RETURN_INVALID_PARAMETER;
    }

    Child = AdtFindChild (Cur, SegStart, SegLen);
    if (Child == NULL) {
      Child = AdtCreateEmptyNode (&Tree->MemOps);
      if (Child == NULL) {
        return RETURN_OUT_OF_RESOURCES;
      }

      CopyMem (NameBuf, SegStart, SegLen);
      NameBuf[SegLen] = '\0';
      Status          = AcAdtSetPropertyString (Tree, Child, "name", NameBuf);
      if (RETURN_ERROR (Status)) {
        AdtFreeNodeRecursive (&Tree->MemOps, Child);
        return Status;
      }

      AdtAppendChild (Cur, Child);
    }

    Cur = Child;
    while (*Ptr == '/') {
      Ptr++;
    }
  }

  *NodeOut = Cur;
  return RETURN_SUCCESS;
}

/**
  Create or replace a raw binary property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetProperty (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN CONST VOID *Data OPTIONAL,
                  IN UINT32 Size)
{
  UINTN        NameLen;
  AC_ADT_PROP *Prop;
  UINT8       *NewVal;

  if ((Tree == NULL) || (Node == NULL) || (Name == NULL) || ((Size > 0U) && (Data == NULL))) {
    return RETURN_INVALID_PARAMETER;
  }

  NameLen = AdtAsciiLen (Name);
  if ((NameLen == 0U) || (NameLen >= AC_ADT_PROP_NAME_MAX) || (Size > ADT_PROP_LEN_MASK)) {
    return RETURN_INVALID_PARAMETER;
  }

  NewVal = NULL;
  if (Size > 0U) {
    NewVal = (UINT8 *)Tree->MemOps.Alloc (Tree->MemOps.Context, (UINTN)Size);
    if (NewVal == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    CopyMem (NewVal, Data, (UINTN)Size);
  }

  for (Prop = Node->PropHead; Prop != NULL; Prop = Prop->Next) {
    if (AdtAsciiEquals (Prop->Name, Name)) {
      if (Prop->Value != NULL) {
        Tree->MemOps.Free (Tree->MemOps.Context, Prop->Value);
      }

      Prop->Value = NewVal;
      Prop->Size  = Size;
      return RETURN_SUCCESS;
    }
  }

  Prop = (AC_ADT_PROP *)AdtAllocZero (&Tree->MemOps, sizeof (AC_ADT_PROP));
  if (Prop == NULL) {
    if (NewVal != NULL) {
      Tree->MemOps.Free (Tree->MemOps.Context, NewVal);
    }

    return RETURN_OUT_OF_RESOURCES;
  }

  CopyMem (Prop->Name, Name, NameLen + 1U);
  Prop->Size  = Size;
  Prop->Value = NewVal;

  if (Node->PropTail == NULL) {
    Node->PropHead = Prop;
    Node->PropTail = Prop;
  } else {
    Node->PropTail->Next = Prop;
    Node->PropTail       = Prop;
  }

  Node->PropCount++;
  return RETURN_SUCCESS;
}

/**
  Create or replace a little-endian UINT32 property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyU32 (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN UINT32 Value)
{
  UINT8 Buf[4];

  AdtWriteLe32 (Buf, Value);
  return AcAdtSetProperty (Tree, Node, Name, Buf, sizeof (Buf));
}

/**
  Create or replace a little-endian UINT64 property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyU64 (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN UINT64 Value)
{
  UINT8 Buf[8];

  AdtWriteLe64 (Buf, Value);
  return AcAdtSetProperty (Tree, Node, Name, Buf, sizeof (Buf));
}

/**
  Create or replace a null-terminated ASCII string property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyString (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name, IN CONST CHAR8 *Value)
{
  UINTN Len;

  if (Value == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  Len = AdtAsciiLen (Value) + 1U;
  if (Len > ADT_PROP_LEN_MASK) {
    return RETURN_INVALID_PARAMETER;
  }

  return AcAdtSetProperty (Tree, Node, Name, Value, (UINT32)Len);
}

/**
  Create or replace a NUL-separated ASCII string-list property (e.g. "compatible").
**/
RETURN_STATUS
EFIAPI
AcAdtSetPropertyStringList (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name,
                            IN CONST CHAR8 * CONST * Strings, IN UINT32 Count)
{
  UINTN         TotalSize;
  UINT32        Idx;
  UINT8        *Buf;
  UINTN         Cursor;
  RETURN_STATUS Status;

  if ((Tree == NULL) || (Node == NULL) || (Name == NULL) || (Strings == NULL) || (Count == 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  TotalSize = 0U;
  for (Idx = 0U; Idx < Count; Idx++) {
    UINTN Len;

    if (Strings[Idx] == NULL) {
      return RETURN_INVALID_PARAMETER;
    }

    Len = AdtAsciiLen (Strings[Idx]) + 1U;
    if ((TotalSize > ADT_PROP_LEN_MASK) || (Len > (ADT_PROP_LEN_MASK - TotalSize))) {
      return RETURN_INVALID_PARAMETER;
    }

    TotalSize += Len;
  }

  Buf = (UINT8 *)AdtAllocZero (&Tree->MemOps, TotalSize);
  if (Buf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Cursor = 0U;
  for (Idx = 0U; Idx < Count; Idx++) {
    UINTN Len = AdtAsciiLen (Strings[Idx]) + 1U;

    CopyMem (Buf + Cursor, Strings[Idx], Len);
    Cursor += Len;
  }

  Status = AcAdtSetProperty (Tree, Node, Name, Buf, (UINT32)TotalSize);
  Tree->MemOps.Free (Tree->MemOps.Context, Buf);
  return Status;
}

/**
  Query a raw property on a node.
**/
RETURN_STATUS
EFIAPI
AcAdtGetProperty (IN CONST AC_ADT_NODE *Node, IN CONST CHAR8 *Name, OUT CONST VOID **DataOut OPTIONAL,
                  OUT UINT32 *SizeOut OPTIONAL)
{
  CONST AC_ADT_PROP *Prop;

  if ((Node == NULL) || (Name == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  for (Prop = Node->PropHead; Prop != NULL; Prop = Prop->Next) {
    if (AdtAsciiEquals (Prop->Name, Name)) {
      if (DataOut != NULL) {
        *DataOut = Prop->Value;
      }

      if (SizeOut != NULL) {
        *SizeOut = Prop->Size;
      }

      return RETURN_SUCCESS;
    }
  }

  return RETURN_NOT_FOUND;
}

/**
  Remove an existing non-root node (and its subtree) by slash-separated path.
**/
RETURN_STATUS
EFIAPI
AcAdtRemoveNodeByPath (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *Path)
{
  AC_ADT_NODE *Parent;
  AC_ADT_NODE *Cur;
  AC_ADT_NODE *Prev;
  CONST CHAR8 *Ptr;
  CONST CHAR8 *SegStart;
  UINTN        SegLen;

  if ((Tree == NULL) || (Tree->Root == NULL) || (Path == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Parent = NULL;
  Cur    = Tree->Root;
  Ptr    = Path;
  while (*Ptr == '/') {
    Ptr++;
  }

  if (*Ptr == '\0') {
    return RETURN_INVALID_PARAMETER;
  }

  while (*Ptr != '\0') {
    SegStart = Ptr;
    while ((*Ptr != '\0') && (*Ptr != '/')) {
      Ptr++;
    }

    SegLen = (UINTN)(Ptr - SegStart);
    Parent = Cur;
    Cur    = AdtFindChild (Cur, SegStart, SegLen);
    if (Cur == NULL) {
      return RETURN_NOT_FOUND;
    }

    while (*Ptr == '/') {
      Ptr++;
    }
  }

  if ((Parent == NULL) || (Cur == Tree->Root)) {
    return RETURN_INVALID_PARAMETER;
  }

  Prev = NULL;
  for (AC_ADT_NODE *Iter = Parent->ChildHead; Iter != NULL; Iter = Iter->NextSibling) {
    if (Iter == Cur) {
      if (Prev == NULL) {
        Parent->ChildHead = Cur->NextSibling;
      } else {
        Prev->NextSibling = Cur->NextSibling;
      }

      if (Parent->ChildTail == Cur) {
        Parent->ChildTail = Prev;
      }

      Parent->ChildCount--;
      AdtFreeNodeRecursive (&Tree->MemOps, Cur);
      return RETURN_SUCCESS;
    }

    Prev = Iter;
  }

  return RETURN_NOT_FOUND;
}

/**
  Remove a property by name from a node.
**/
RETURN_STATUS
EFIAPI
AcAdtRemoveProperty (IN AC_ADT_TREE *Tree, IN AC_ADT_NODE *Node, IN CONST CHAR8 *Name)
{
  AC_ADT_PROP *Prev;
  AC_ADT_PROP *Cur;

  if ((Tree == NULL) || (Node == NULL) || (Name == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Prev = NULL;
  Cur  = Node->PropHead;
  while (Cur != NULL) {
    if (AdtAsciiEquals (Cur->Name, Name)) {
      if (Prev == NULL) {
        Node->PropHead = Cur->Next;
      } else {
        Prev->Next = Cur->Next;
      }

      if (Node->PropTail == Cur) {
        Node->PropTail = Prev;
      }

      if (Cur->Value != NULL) {
        Tree->MemOps.Free (Tree->MemOps.Context, Cur->Value);
      }

      Tree->MemOps.Free (Tree->MemOps.Context, Cur);
      Node->PropCount--;
      return RETURN_SUCCESS;
    }

    Prev = Cur;
    Cur  = Cur->Next;
  }

  return RETURN_NOT_FOUND;
}

/**
  Register or update a {PhysAddr, Size} entry under /chosen/memory-map.
**/
RETURN_STATUS
EFIAPI
AcAdtAddMemoryMapEntry (IN AC_ADT_TREE *Tree, IN CONST CHAR8 *EntryName, IN UINT64 PhysAddr, IN UINT64 Size)
{
  AC_ADT_NODE  *MemMapNode;
  UINT8         Entry[16];
  RETURN_STATUS Status;

  if ((Tree == NULL) || (EntryName == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcAdtEnsurePath (Tree, "/chosen/memory-map", &MemMapNode);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  AdtWriteLe64 (Entry, PhysAddr);
  AdtWriteLe64 (Entry + 8U, Size);
  return AcAdtSetProperty (Tree, MemMapNode, EntryName, Entry, sizeof (Entry));
}
