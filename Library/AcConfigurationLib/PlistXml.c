/** @file
  Lightweight Apple XML Plist v1.0 DOM parser.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "PlistInternal.h"

typedef struct {
  CONST AC_CONFIG_MEM_OPS *MemOps;
  CONST CHAR8             *Buf;
  UINTN                    Len;
  UINTN                    Pos;
} XML_PARSER;

VOID *
AcConfigAllocZero (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN UINTN Size)
{
  VOID *Ptr;

  if ((MemOps == NULL) || (MemOps->AllocatePool == NULL) || (Size == 0U)) {
    return NULL;
  }

  Ptr = MemOps->AllocatePool (MemOps->Context, Size);
  if (Ptr != NULL) {
    ZeroMem (Ptr, Size);
  }

  return Ptr;
}

VOID
AcConfigFreeBuf (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN VOID *Buffer)
{
  if ((MemOps != NULL) && (MemOps->FreePool != NULL) && (Buffer != NULL)) {
    MemOps->FreePool (MemOps->Context, Buffer);
  }
}

STATIC
BOOLEAN
IsXmlSpace (IN CHAR8 Ch)
{
  return (Ch == ' ') || (Ch == '\t') || (Ch == '\r') || (Ch == '\n');
}

STATIC
BOOLEAN
XmlStartsWith (IN CONST XML_PARSER *P, IN CONST CHAR8 *Literal)
{
  UINTN LitLen;

  LitLen = AsciiStrLen (Literal);
  if ((P->Pos + LitLen) > P->Len) {
    return FALSE;
  }

  return (CompareMem (P->Buf + P->Pos, Literal, LitLen) == 0);
}

/**
  Skip whitespace, XML comments (<!-- ... -->), processing instructions
  (<? ... ?>), and DOCTYPE declarations (<!DOCTYPE ...>).
**/
STATIC
RETURN_STATUS
XmlSkipTrivia (IN OUT XML_PARSER *P)
{
  while (P->Pos < P->Len) {
    if (IsXmlSpace (P->Buf[P->Pos])) {
      P->Pos++;
      continue;
    }

    if (XmlStartsWith (P, "<!--")) {
      P->Pos += 4U;
      while ((P->Pos < P->Len) && !XmlStartsWith (P, "-->")) {
        P->Pos++;
      }

      if (!XmlStartsWith (P, "-->")) {
        return RETURN_INVALID_PARAMETER;
      }

      P->Pos += 3U;
      continue;
    }

    if (XmlStartsWith (P, "<?")) {
      P->Pos += 2U;
      while ((P->Pos < P->Len) && !XmlStartsWith (P, "?>")) {
        P->Pos++;
      }

      if (!XmlStartsWith (P, "?>")) {
        return RETURN_INVALID_PARAMETER;
      }

      P->Pos += 2U;
      continue;
    }

    if (XmlStartsWith (P, "<!")) {
      P->Pos += 2U;
      while ((P->Pos < P->Len) && (P->Buf[P->Pos] != '>')) {
        P->Pos++;
      }

      if (P->Pos >= P->Len) {
        return RETURN_INVALID_PARAMETER;
      }

      P->Pos++;
      continue;
    }

    break;
  }

  return RETURN_SUCCESS;
}

/**
  Read an XML tag name starting at '<' and advance past the matching '>'.
**/
STATIC
RETURN_STATUS
XmlReadTag (IN OUT XML_PARSER *P, OUT CHAR8 *TagName, IN UINTN TagNameCap, OUT BOOLEAN *IsClosing,
            OUT BOOLEAN *IsSelfClosing)
{
  UINTN   Idx;
  BOOLEAN InQuote;
  CHAR8   QuoteChar;

  *IsClosing     = FALSE;
  *IsSelfClosing = FALSE;

  if ((P->Pos >= P->Len) || (P->Buf[P->Pos] != '<')) {
    return RETURN_INVALID_PARAMETER;
  }

  P->Pos++;
  if ((P->Pos < P->Len) && (P->Buf[P->Pos] == '/')) {
    *IsClosing = TRUE;
    P->Pos++;
  }

  Idx = 0U;
  while ((P->Pos < P->Len) && !IsXmlSpace (P->Buf[P->Pos]) && (P->Buf[P->Pos] != '>') && (P->Buf[P->Pos] != '/')) {
    if ((Idx + 1U) < TagNameCap) {
      TagName[Idx++] = P->Buf[P->Pos];
    }

    P->Pos++;
  }

  TagName[Idx] = '\0';
  if (Idx == 0U) {
    return RETURN_INVALID_PARAMETER;
  }

  //
  // Skip attributes until closing '>' or '/>'.
  //
  InQuote   = FALSE;
  QuoteChar = '\0';
  while (P->Pos < P->Len) {
    if (InQuote) {
      if (P->Buf[P->Pos] == QuoteChar) {
        InQuote = FALSE;
      }

      P->Pos++;
      continue;
    }

    if ((P->Buf[P->Pos] == '"') || (P->Buf[P->Pos] == '\'')) {
      InQuote   = TRUE;
      QuoteChar = P->Buf[P->Pos];
      P->Pos++;
      continue;
    }

    if ((P->Buf[P->Pos] == '/') && ((P->Pos + 1U) < P->Len) && (P->Buf[P->Pos + 1U] == '>')) {
      *IsSelfClosing = TRUE;
      P->Pos += 2U;
      return RETURN_SUCCESS;
    }

    if (P->Buf[P->Pos] == '>') {
      P->Pos++;
      return RETURN_SUCCESS;
    }

    P->Pos++;
  }

  return RETURN_INVALID_PARAMETER;
}

/**
  Verify and consume an expected closing tag </ExpectedTag>.
**/
STATIC
RETURN_STATUS
XmlExpectClosingTag (IN OUT XML_PARSER *P, IN CONST CHAR8 *ExpectedTag)
{
  RETURN_STATUS Status;
  CHAR8         Tag[32];
  BOOLEAN       IsClosing;
  BOOLEAN       IsSelfClosing;

  Status = XmlReadTag (P, Tag, sizeof (Tag), &IsClosing, &IsSelfClosing);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!IsClosing || IsSelfClosing || (AsciiStrCmp (Tag, ExpectedTag) != 0)) {
    return RETURN_INVALID_PARAMETER;
  }

  return RETURN_SUCCESS;
}

/**
  Decode XML text content up to the next '<', unescaping standard XML entities.
**/
STATIC
RETURN_STATUS
XmlReadTextContent (IN OUT XML_PARSER *P, OUT CHAR8 **OutStr, OUT UINTN *OutLen)
{
  UINTN  Start;
  UINTN  RawLen;
  CHAR8 *Dst;
  UINTN  SrcIdx;
  UINTN  DstIdx;

  Start = P->Pos;
  while ((P->Pos < P->Len) && (P->Buf[P->Pos] != '<')) {
    P->Pos++;
  }

  if (P->Pos >= P->Len) {
    return RETURN_INVALID_PARAMETER;
  }

  RawLen = P->Pos - Start;
  Dst    = (CHAR8 *)AcConfigAllocZero (P->MemOps, RawLen + 1U);
  if (Dst == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  SrcIdx = 0U;
  DstIdx = 0U;
  while (SrcIdx < RawLen) {
    if (P->Buf[Start + SrcIdx] == '&') {
      CONST CHAR8 *Ent = P->Buf + Start + SrcIdx;
      UINTN        Rem = RawLen - SrcIdx;

      if ((Rem >= 5U) && (CompareMem (Ent, "&amp;", 5U) == 0)) {
        Dst[DstIdx++] = '&';
        SrcIdx += 5U;
        continue;
      }

      if ((Rem >= 4U) && (CompareMem (Ent, "&lt;", 4U) == 0)) {
        Dst[DstIdx++] = '<';
        SrcIdx += 4U;
        continue;
      }

      if ((Rem >= 4U) && (CompareMem (Ent, "&gt;", 4U) == 0)) {
        Dst[DstIdx++] = '>';
        SrcIdx += 4U;
        continue;
      }

      if ((Rem >= 6U) && (CompareMem (Ent, "&quot;", 6U) == 0)) {
        Dst[DstIdx++] = '"';
        SrcIdx += 6U;
        continue;
      }

      if ((Rem >= 6U) && (CompareMem (Ent, "&apos;", 6U) == 0)) {
        Dst[DstIdx++] = '\'';
        SrcIdx += 6U;
        continue;
      }
    }

    Dst[DstIdx++] = P->Buf[Start + SrcIdx];
    SrcIdx++;
  }

  Dst[DstIdx] = '\0';
  *OutStr     = Dst;
  if (OutLen != NULL) {
    *OutLen = DstIdx;
  }

  return RETURN_SUCCESS;
}

/**
  Parse a signed 64-bit decimal or 0x-prefixed hexadecimal integer string.
**/
STATIC
RETURN_STATUS
ParseInt64Text (IN CONST CHAR8 *Text, OUT INT64 *Value)
{
  CONST CHAR8 *Ptr;
  BOOLEAN      Negative;
  UINT64       Accum;
  UINT32       Base;
  UINT32       Digit;
  BOOLEAN      HasDigits;

  Ptr      = Text;
  Negative = FALSE;
  Accum    = 0ULL;
  Base     = 10U;

  while (IsXmlSpace (*Ptr)) {
    Ptr++;
  }

  if (*Ptr == '-') {
    Negative = TRUE;
    Ptr++;
  } else if (*Ptr == '+') {
    Ptr++;
  }

  if ((Ptr[0] == '0') && ((Ptr[1] == 'x') || (Ptr[1] == 'X'))) {
    Base = 16U;
    Ptr += 2;
  }

  HasDigits = FALSE;
  while ((*Ptr != '\0') && !IsXmlSpace (*Ptr)) {
    if ((*Ptr >= '0') && (*Ptr <= '9')) {
      Digit = (UINT32)(*Ptr - '0');
    } else if ((Base == 16U) && (*Ptr >= 'a') && (*Ptr <= 'f')) {
      Digit = (UINT32)(*Ptr - 'a' + 10);
    } else if ((Base == 16U) && (*Ptr >= 'A') && (*Ptr <= 'F')) {
      Digit = (UINT32)(*Ptr - 'A' + 10);
    } else {
      return RETURN_INVALID_PARAMETER;
    }

    Accum     = (Accum * Base) + Digit;
    HasDigits = TRUE;
    Ptr++;
  }

  while (IsXmlSpace (*Ptr)) {
    Ptr++;
  }

  if (!HasDigits || (*Ptr != '\0')) {
    return RETURN_INVALID_PARAMETER;
  }

  *Value = Negative ? -(INT64)Accum : (INT64)Accum;
  return RETURN_SUCCESS;
}

/**
  Decode a Base64 character into its 6-bit value, or -1 if invalid.
**/
STATIC
INTN
Base64Val (IN CHAR8 Ch)
{
  if ((Ch >= 'A') && (Ch <= 'Z')) {
    return (INTN)(Ch - 'A');
  }

  if ((Ch >= 'a') && (Ch <= 'z')) {
    return (INTN)(Ch - 'a' + 26);
  }

  if ((Ch >= '0') && (Ch <= '9')) {
    return (INTN)(Ch - '0' + 52);
  }

  if (Ch == '+') {
    return 62;
  }

  if (Ch == '/') {
    return 63;
  }

  return -1;
}

/**
  Decode Base64 text (ignoring whitespace) into a newly allocated byte buffer.
**/
STATIC
RETURN_STATUS
DecodeBase64 (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST CHAR8 *Src, IN UINTN SrcLen, OUT UINT8 **OutBytes,
              OUT UINTN *OutSize)
{
  UINT8 *Buf;
  UINTN  MaxBytes;
  UINTN  OutIdx;
  UINTN  SrcIdx;
  INTN   Quad[4];
  UINTN  QCount;
  UINTN  PadCount;
  CHAR8  Ch;

  MaxBytes = ((SrcLen / 4U) + 1U) * 3U;
  Buf      = (UINT8 *)AcConfigAllocZero (MemOps, (MaxBytes > 0U) ? MaxBytes : 1U);
  if (Buf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  OutIdx   = 0U;
  QCount   = 0U;
  PadCount = 0U;

  for (SrcIdx = 0U; SrcIdx < SrcLen; SrcIdx++) {
    Ch = Src[SrcIdx];
    if (IsXmlSpace (Ch)) {
      continue;
    }

    if (Ch == '=') {
      Quad[QCount++] = 0;
      PadCount++;
    } else {
      INTN V = Base64Val (Ch);
      if ((V < 0) || (PadCount > 0U)) {
        AcConfigFreeBuf (MemOps, Buf);
        return RETURN_INVALID_PARAMETER;
      }

      Quad[QCount++] = V;
    }

    if (QCount == 4U) {
      if (PadCount > 2U) {
        AcConfigFreeBuf (MemOps, Buf);
        return RETURN_INVALID_PARAMETER;
      }

      Buf[OutIdx++] = (UINT8)((Quad[0] << 2) | (Quad[1] >> 4));
      if (PadCount < 2U) {
        Buf[OutIdx++] = (UINT8)(((Quad[1] & 0x0F) << 4) | (Quad[2] >> 2));
      }

      if (PadCount < 1U) {
        Buf[OutIdx++] = (UINT8)(((Quad[2] & 0x03) << 6) | Quad[3]);
      }

      QCount   = 0U;
      PadCount = 0U;
    }
  }

  if (QCount != 0U) {
    AcConfigFreeBuf (MemOps, Buf);
    return RETURN_INVALID_PARAMETER;
  }

  *OutBytes = Buf;
  *OutSize  = OutIdx;
  return RETURN_SUCCESS;
}

STATIC
RETURN_STATUS
PlistParseValue (IN OUT XML_PARSER *P, IN UINT32 Depth, OUT AC_PLIST_NODE **OutNode);

STATIC
RETURN_STATUS
DictAppend (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN OUT AC_PLIST_NODE *Dict, IN CHAR8 *Key, IN AC_PLIST_NODE *Val)
{
  UINTN                NewCap;
  AC_PLIST_DICT_ENTRY *NewArr;

  if (Dict->u.Dict.Count >= Dict->u.Dict.Capacity) {
    NewCap = (Dict->u.Dict.Capacity == 0U) ? 8U : (Dict->u.Dict.Capacity * 2U);
    NewArr = (AC_PLIST_DICT_ENTRY *)AcConfigAllocZero (MemOps, NewCap * sizeof (AC_PLIST_DICT_ENTRY));
    if (NewArr == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    if (Dict->u.Dict.Count > 0U) {
      CopyMem (NewArr, Dict->u.Dict.Entries, Dict->u.Dict.Count * sizeof (AC_PLIST_DICT_ENTRY));
    }

    AcConfigFreeBuf (MemOps, Dict->u.Dict.Entries);
    Dict->u.Dict.Entries  = NewArr;
    Dict->u.Dict.Capacity = NewCap;
  }

  Dict->u.Dict.Entries[Dict->u.Dict.Count].Key   = Key;
  Dict->u.Dict.Entries[Dict->u.Dict.Count].Value = Val;
  Dict->u.Dict.Count++;
  return RETURN_SUCCESS;
}

STATIC
RETURN_STATUS
ArrayAppend (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN OUT AC_PLIST_NODE *Arr, IN AC_PLIST_NODE *Item)
{
  UINTN           NewCap;
  AC_PLIST_NODE **NewItems;

  if (Arr->u.Array.Count >= Arr->u.Array.Capacity) {
    NewCap   = (Arr->u.Array.Capacity == 0U) ? 8U : (Arr->u.Array.Capacity * 2U);
    NewItems = (AC_PLIST_NODE **)AcConfigAllocZero (MemOps, NewCap * sizeof (AC_PLIST_NODE *));
    if (NewItems == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    if (Arr->u.Array.Count > 0U) {
      CopyMem (NewItems, Arr->u.Array.Items, Arr->u.Array.Count * sizeof (AC_PLIST_NODE *));
    }

    AcConfigFreeBuf (MemOps, Arr->u.Array.Items);
    Arr->u.Array.Items    = NewItems;
    Arr->u.Array.Capacity = NewCap;
  }

  Arr->u.Array.Items[Arr->u.Array.Count++] = Item;
  return RETURN_SUCCESS;
}

STATIC
RETURN_STATUS
PlistParseValue (IN OUT XML_PARSER *P, IN UINT32 Depth, OUT AC_PLIST_NODE **OutNode)
{
  RETURN_STATUS  Status;
  CHAR8          Tag[32];
  BOOLEAN        IsClosing;
  BOOLEAN        IsSelfClosing;
  AC_PLIST_NODE *Node;
  CHAR8         *Text;
  UINTN          TextLen;

  if (Depth >= AC_PLIST_MAX_DEPTH) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = XmlSkipTrivia (P);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = XmlReadTag (P, Tag, sizeof (Tag), &IsClosing, &IsSelfClosing);
  if (RETURN_ERROR (Status) || IsClosing) {
    return RETURN_INVALID_PARAMETER;
  }

  Node = (AC_PLIST_NODE *)AcConfigAllocZero (P->MemOps, sizeof (AC_PLIST_NODE));
  if (Node == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  if (AsciiStrCmp (Tag, "true") == 0) {
    Node->Type      = AcPlistTypeBoolean;
    Node->u.Boolean = TRUE;
    if (!IsSelfClosing) {
      Status = XmlExpectClosingTag (P, "true");
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "false") == 0) {
    Node->Type      = AcPlistTypeBoolean;
    Node->u.Boolean = FALSE;
    if (!IsSelfClosing) {
      Status = XmlExpectClosingTag (P, "false");
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "string") == 0) {
    Node->Type = AcPlistTypeString;
    if (IsSelfClosing) {
      Node->u.String.Value = (CHAR8 *)AcConfigAllocZero (P->MemOps, 1U);
      if (Node->u.String.Value == NULL) {
        Status = RETURN_OUT_OF_RESOURCES;
        goto Fail;
      }

      Node->u.String.Length = 0U;
      *OutNode              = Node;
      return RETURN_SUCCESS;
    }

    Status = XmlReadTextContent (P, &Node->u.String.Value, &Node->u.String.Length);
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    Status = XmlExpectClosingTag (P, "string");
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "integer") == 0) {
    Node->Type = AcPlistTypeInteger;
    if (IsSelfClosing) {
      Status = RETURN_INVALID_PARAMETER;
      goto Fail;
    }

    Status = XmlReadTextContent (P, &Text, NULL);
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    Status = ParseInt64Text (Text, &Node->u.Integer);
    AcConfigFreeBuf (P->MemOps, Text);
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    Status = XmlExpectClosingTag (P, "integer");
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "data") == 0) {
    Node->Type = AcPlistTypeData;
    if (IsSelfClosing) {
      Node->u.Data.Bytes = NULL;
      Node->u.Data.Size  = 0U;
      *OutNode           = Node;
      return RETURN_SUCCESS;
    }

    Status = XmlReadTextContent (P, &Text, &TextLen);
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    Status = DecodeBase64 (P->MemOps, Text, TextLen, &Node->u.Data.Bytes, &Node->u.Data.Size);
    AcConfigFreeBuf (P->MemOps, Text);
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    Status = XmlExpectClosingTag (P, "data");
    if (RETURN_ERROR (Status)) {
      goto Fail;
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "dict") == 0) {
    Node->Type = AcPlistTypeDict;
    if (IsSelfClosing) {
      *OutNode = Node;
      return RETURN_SUCCESS;
    }

    for (;;) {
      CHAR8          KeyTag[32];
      BOOLEAN        KeyClose;
      BOOLEAN        KeySelf;
      CHAR8         *KeyStr;
      AC_PLIST_NODE *ValNode;

      Status = XmlSkipTrivia (P);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      Status = XmlReadTag (P, KeyTag, sizeof (KeyTag), &KeyClose, &KeySelf);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      if (KeyClose && !KeySelf && (AsciiStrCmp (KeyTag, "dict") == 0)) {
        break;
      }

      if (KeyClose || KeySelf || (AsciiStrCmp (KeyTag, "key") != 0)) {
        Status = RETURN_INVALID_PARAMETER;
        goto Fail;
      }

      Status = XmlReadTextContent (P, &KeyStr, NULL);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      Status = XmlExpectClosingTag (P, "key");
      if (RETURN_ERROR (Status)) {
        AcConfigFreeBuf (P->MemOps, KeyStr);
        goto Fail;
      }

      ValNode = NULL;
      Status  = PlistParseValue (P, Depth + 1U, &ValNode);
      if (RETURN_ERROR (Status)) {
        AcConfigFreeBuf (P->MemOps, KeyStr);
        goto Fail;
      }

      Status = DictAppend (P->MemOps, Node, KeyStr, ValNode);
      if (RETURN_ERROR (Status)) {
        AcConfigFreeBuf (P->MemOps, KeyStr);
        AcPlistFree (P->MemOps, ValNode);
        goto Fail;
      }
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  if (AsciiStrCmp (Tag, "array") == 0) {
    Node->Type = AcPlistTypeArray;
    if (IsSelfClosing) {
      *OutNode = Node;
      return RETURN_SUCCESS;
    }

    for (;;) {
      UINTN          SavedPos;
      CHAR8          PeekTag[32];
      BOOLEAN        PeekClose;
      BOOLEAN        PeekSelf;
      AC_PLIST_NODE *ItemNode;

      Status = XmlSkipTrivia (P);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      SavedPos = P->Pos;
      Status   = XmlReadTag (P, PeekTag, sizeof (PeekTag), &PeekClose, &PeekSelf);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      if (PeekClose && !PeekSelf && (AsciiStrCmp (PeekTag, "array") == 0)) {
        break;
      }

      P->Pos   = SavedPos;
      ItemNode = NULL;
      Status   = PlistParseValue (P, Depth + 1U, &ItemNode);
      if (RETURN_ERROR (Status)) {
        goto Fail;
      }

      Status = ArrayAppend (P->MemOps, Node, ItemNode);
      if (RETURN_ERROR (Status)) {
        AcPlistFree (P->MemOps, ItemNode);
        goto Fail;
      }
    }

    *OutNode = Node;
    return RETURN_SUCCESS;
  }

  Status = RETURN_INVALID_PARAMETER;

Fail:
  AcPlistFree (P->MemOps, Node);
  return Status;
}

/**
  Parse an Apple XML Plist v1.0 document from memory into a DOM tree.
**/
RETURN_STATUS
EFIAPI
AcPlistParse (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST VOID *XmlBuffer, IN UINTN XmlSize,
              OUT AC_PLIST_NODE **RootNode)
{
  XML_PARSER     Parser;
  RETURN_STATUS  Status;
  CHAR8          Tag[32];
  BOOLEAN        IsClosing;
  BOOLEAN        IsSelfClosing;
  AC_PLIST_NODE *Root;

  if ((MemOps == NULL) || (MemOps->AllocatePool == NULL) || (MemOps->FreePool == NULL) || (XmlBuffer == NULL) ||
      (XmlSize == 0U) || (RootNode == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  *RootNode     = NULL;
  Parser.MemOps = MemOps;
  Parser.Buf    = (CONST CHAR8 *)XmlBuffer;
  Parser.Len    = XmlSize;
  Parser.Pos    = 0U;

  //
  // Skip optional UTF-8 BOM.
  //
  if ((Parser.Len >= 3U) && ((UINT8)Parser.Buf[0] == 0xEFU) && ((UINT8)Parser.Buf[1] == 0xBBU) &&
      ((UINT8)Parser.Buf[2] == 0xBFU)) {
    Parser.Pos = 3U;
  }

  Status = XmlSkipTrivia (&Parser);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = XmlReadTag (&Parser, Tag, sizeof (Tag), &IsClosing, &IsSelfClosing);
  if (RETURN_ERROR (Status) || IsClosing || IsSelfClosing || (AsciiStrCmp (Tag, "plist") != 0)) {
    return RETURN_INVALID_PARAMETER;
  }

  Root   = NULL;
  Status = PlistParseValue (&Parser, 0U, &Root);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = XmlSkipTrivia (&Parser);
  if (RETURN_ERROR (Status)) {
    AcPlistFree (MemOps, Root);
    return Status;
  }

  Status = XmlExpectClosingTag (&Parser, "plist");
  if (RETURN_ERROR (Status)) {
    AcPlistFree (MemOps, Root);
    return Status;
  }

  *RootNode = Root;
  return RETURN_SUCCESS;
}

/**
  Recursively free a plist DOM tree returned by AcPlistParse.
**/
VOID EFIAPI
AcPlistFree (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN AC_PLIST_NODE *RootNode)
{
  UINTN Idx;

  if ((MemOps == NULL) || (RootNode == NULL)) {
    return;
  }

  switch (RootNode->Type) {
    case AcPlistTypeDict:
      for (Idx = 0U; Idx < RootNode->u.Dict.Count; Idx++) {
        AcConfigFreeBuf (MemOps, RootNode->u.Dict.Entries[Idx].Key);
        AcPlistFree (MemOps, RootNode->u.Dict.Entries[Idx].Value);
      }

      AcConfigFreeBuf (MemOps, RootNode->u.Dict.Entries);
      break;

    case AcPlistTypeArray:
      for (Idx = 0U; Idx < RootNode->u.Array.Count; Idx++) {
        AcPlistFree (MemOps, RootNode->u.Array.Items[Idx]);
      }

      AcConfigFreeBuf (MemOps, RootNode->u.Array.Items);
      break;

    case AcPlistTypeString:
      AcConfigFreeBuf (MemOps, RootNode->u.String.Value);
      break;

    case AcPlistTypeData:
      AcConfigFreeBuf (MemOps, RootNode->u.Data.Bytes);
      break;

    case AcPlistTypeInteger:
    case AcPlistTypeBoolean:
    default:
      break;
  }

  AcConfigFreeBuf (MemOps, RootNode);
}

/**
  Look up a child value by key in a plist dictionary node.
**/
CONST AC_PLIST_NODE *EFIAPI
AcPlistDictGet (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key)
{
  UINTN Idx;

  if ((DictNode == NULL) || (Key == NULL) || (DictNode->Type != AcPlistTypeDict)) {
    return NULL;
  }

  for (Idx = 0U; Idx < DictNode->u.Dict.Count; Idx++) {
    if ((DictNode->u.Dict.Entries[Idx].Key != NULL) && (AsciiStrCmp (DictNode->u.Dict.Entries[Idx].Key, Key) == 0)) {
      return DictNode->u.Dict.Entries[Idx].Value;
    }
  }

  return NULL;
}

/**
  Look up a string value by key in a plist dictionary node.
**/
CONST CHAR8 *EFIAPI
AcPlistDictGetString (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key)
{
  CONST AC_PLIST_NODE *Val;

  Val = AcPlistDictGet (DictNode, Key);
  if ((Val == NULL) || (Val->Type != AcPlistTypeString)) {
    return NULL;
  }

  return Val->u.String.Value;
}

/**
  Look up a boolean value by key in a plist dictionary node.
**/
BOOLEAN
EFIAPI
AcPlistDictGetBoolean (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT BOOLEAN *Value)
{
  CONST AC_PLIST_NODE *Val;

  if (Value == NULL) {
    return FALSE;
  }

  Val = AcPlistDictGet (DictNode, Key);
  if ((Val == NULL) || (Val->Type != AcPlistTypeBoolean)) {
    return FALSE;
  }

  *Value = Val->u.Boolean;
  return TRUE;
}

/**
  Look up an integer value by key in a plist dictionary node.
**/
BOOLEAN
EFIAPI
AcPlistDictGetInteger (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT INT64 *Value)
{
  CONST AC_PLIST_NODE *Val;

  if (Value == NULL) {
    return FALSE;
  }

  Val = AcPlistDictGet (DictNode, Key);
  if ((Val == NULL) || (Val->Type != AcPlistTypeInteger)) {
    return FALSE;
  }

  *Value = Val->u.Integer;
  return TRUE;
}

/**
  Look up a raw binary data value by key in a plist dictionary node.
**/
BOOLEAN
EFIAPI
AcPlistDictGetData (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT CONST UINT8 **DataOut,
                    OUT UINTN *SizeOut)
{
  CONST AC_PLIST_NODE *Val;

  if ((DataOut == NULL) || (SizeOut == NULL)) {
    return FALSE;
  }

  Val = AcPlistDictGet (DictNode, Key);
  if ((Val == NULL) || (Val->Type != AcPlistTypeData)) {
    return FALSE;
  }

  *DataOut = Val->u.Data.Bytes;
  *SizeOut = Val->u.Data.Size;
  return TRUE;
}
