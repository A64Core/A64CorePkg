/** @file
  APFS directory traversal, inode inspection, path resolution, and file reads.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "ApfsInternal.h"

/**
  Compare two UTF-8 names with optional ASCII case-insensitivity.
**/
STATIC
BOOLEAN
ApfsNamesEqual (IN CONST CHAR8 *A, IN UINTN ALen, IN CONST CHAR8 *B, IN UINTN BLen, IN BOOLEAN CaseInsensitive)
{
  UINTN Index;
  CHAR8 Ca;
  CHAR8 Cb;

  if (ALen != BLen) {
    return FALSE;
  }

  for (Index = 0; Index < ALen; Index++) {
    Ca = A[Index];
    Cb = B[Index];
    if (CaseInsensitive) {
      if ((Ca >= 'A') && (Ca <= 'Z')) {
        Ca = (CHAR8)(Ca - 'A' + 'a');
      }

      if ((Cb >= 'A') && (Cb <= 'Z')) {
        Cb = (CHAR8)(Cb - 'A' + 'a');
      }
    }

    if (Ca != Cb) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  Extract UTF-8 entry name pointer and length (excluding trailing NUL) from a DIR_REC key.
**/
STATIC
BOOLEAN
ApfsExtractDirRecName (IN CONST VOID *Key, IN UINT16 KeyLen, OUT CONST CHAR8 **NamePtr, OUT UINTN *NameLen)
{
  CONST APFS_J_DREC_HASHED_KEY *HashedKey;
  CONST APFS_J_DREC_KEY        *PlainKey;
  UINTN                         PayloadLen;
  UINTN                         RawLen;

  if ((Key == NULL) || (KeyLen <= sizeof (APFS_J_KEY))) {
    return FALSE;
  }

  PayloadLen = KeyLen - sizeof (APFS_J_KEY);

  //
  // Check modern hashed directory record key first.
  //
  if (PayloadLen >= sizeof (UINT32)) {
    HashedKey = (CONST APFS_J_DREC_HASHED_KEY *)Key;
    RawLen    = (UINTN)(HashedKey->NameLenAndHash & APFS_J_DREC_LEN_MASK);
    if ((RawLen > 0U) && (PayloadLen == sizeof (UINT32) + RawLen)) {
      *NamePtr = (CONST CHAR8 *)HashedKey->Name;
      *NameLen = (HashedKey->Name[RawLen - 1U] == '\0') ? (RawLen - 1U) : RawLen;
      return TRUE;
    }
  }

  //
  // Fallback to legacy unhashed directory record key.
  //
  if (PayloadLen >= sizeof (UINT16)) {
    PlainKey = (CONST APFS_J_DREC_KEY *)Key;
    RawLen   = PlainKey->NameLen;
    if ((RawLen > 0U) && (PayloadLen == sizeof (UINT16) + RawLen)) {
      *NamePtr = (CONST CHAR8 *)PlainKey->Name;
      *NameLen = (PlainKey->Name[RawLen - 1U] == '\0') ? (RawLen - 1U) : RawLen;
      return TRUE;
    }
  }

  return FALSE;
}

typedef struct {
  CONST CHAR8      *TargetName;
  UINTN             TargetNameLen;
  BOOLEAN           CaseInsensitive;
  BOOLEAN           Found;
  AC_APFS_DIR_ENTRY Entry;
} APFS_DIR_LOOKUP_CTX;

STATIC
BOOLEAN
EFIAPI
ApfsDirLookupCb (IN CONST VOID *Key, IN UINT16 KeyLen, IN CONST VOID *Val, IN UINT16 ValLen, IN VOID *Context)
{
  APFS_DIR_LOOKUP_CTX   *Ctx;
  CONST CHAR8           *NamePtr;
  UINTN                  NameLen;
  CONST APFS_J_DREC_VAL *DrecVal;
  UINTN                  CopyLen;

  Ctx = (APFS_DIR_LOOKUP_CTX *)Context;
  if (ValLen < sizeof (APFS_J_DREC_VAL)) {
    return TRUE;
  }

  if (!ApfsExtractDirRecName (Key, KeyLen, &NamePtr, &NameLen)) {
    return TRUE;
  }

  if (!ApfsNamesEqual (NamePtr, NameLen, Ctx->TargetName, Ctx->TargetNameLen, Ctx->CaseInsensitive)) {
    return TRUE;
  }

  DrecVal                = (CONST APFS_J_DREC_VAL *)Val;
  Ctx->Entry.FileId      = DrecVal->FileId;
  Ctx->Entry.DateAddedNs = DrecVal->DateAdded;
  Ctx->Entry.EntryType   = (UINT8)(DrecVal->Flags & APFS_DREC_TYPE_MASK);

  CopyLen = (NameLen < (AC_APFS_MAX_NAME_SIZE - 1U)) ? NameLen : (AC_APFS_MAX_NAME_SIZE - 1U);
  CopyMem (Ctx->Entry.Name, NamePtr, CopyLen);
  Ctx->Entry.Name[CopyLen] = '\0';
  Ctx->Found               = TRUE;
  return FALSE;
}

/**
  Look up a single child entry in a directory.
**/
RETURN_STATUS
EFIAPI
AcApfsLookupDirEntry (IN AC_APFS_VOLUME *Volume, IN UINT64 DirInodeId, IN CONST CHAR8 *Name,
                      OUT AC_APFS_DIR_ENTRY *Entry)
{
  RETURN_STATUS       Status;
  APFS_DIR_LOOKUP_CTX Ctx;

  if ((Volume == NULL) || (Name == NULL) || (Entry == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (&Ctx, sizeof (Ctx));
  Ctx.TargetName      = Name;
  Ctx.TargetNameLen   = AsciiStrLen (Name);
  Ctx.CaseInsensitive = Volume->CaseInsensitive;
  Ctx.Found           = FALSE;

  Status = ApfsFsScanObjType (Volume, DirInodeId, APFS_TYPE_DIR_REC, ApfsDirLookupCb, &Ctx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!Ctx.Found) {
    return RETURN_NOT_FOUND;
  }

  CopyMem (Entry, &Ctx.Entry, sizeof (AC_APFS_DIR_ENTRY));
  return RETURN_SUCCESS;
}

typedef struct {
  UINTN             TargetIndex;
  UINTN             CurrentIndex;
  BOOLEAN           Found;
  AC_APFS_DIR_ENTRY Entry;
} APFS_DIR_READAT_CTX;

STATIC
BOOLEAN
EFIAPI
ApfsDirReadAtCb (IN CONST VOID *Key, IN UINT16 KeyLen, IN CONST VOID *Val, IN UINT16 ValLen, IN VOID *Context)
{
  APFS_DIR_READAT_CTX   *Ctx;
  CONST CHAR8           *NamePtr;
  UINTN                  NameLen;
  CONST APFS_J_DREC_VAL *DrecVal;
  UINTN                  CopyLen;

  Ctx = (APFS_DIR_READAT_CTX *)Context;
  if (ValLen < sizeof (APFS_J_DREC_VAL)) {
    return TRUE;
  }

  if (!ApfsExtractDirRecName (Key, KeyLen, &NamePtr, &NameLen)) {
    return TRUE;
  }

  if (Ctx->CurrentIndex < Ctx->TargetIndex) {
    Ctx->CurrentIndex++;
    return TRUE;
  }

  DrecVal                = (CONST APFS_J_DREC_VAL *)Val;
  Ctx->Entry.FileId      = DrecVal->FileId;
  Ctx->Entry.DateAddedNs = DrecVal->DateAdded;
  Ctx->Entry.EntryType   = (UINT8)(DrecVal->Flags & APFS_DREC_TYPE_MASK);

  CopyLen = (NameLen < (AC_APFS_MAX_NAME_SIZE - 1U)) ? NameLen : (AC_APFS_MAX_NAME_SIZE - 1U);
  CopyMem (Ctx->Entry.Name, NamePtr, CopyLen);
  Ctx->Entry.Name[CopyLen] = '\0';
  Ctx->Found               = TRUE;
  return FALSE;
}

/**
  Read the N-th directory entry in a directory (0-based index).
**/
RETURN_STATUS
EFIAPI
AcApfsReadDirEntryAt (IN AC_APFS_VOLUME *Volume, IN UINT64 DirInodeId, IN UINTN EntryIndex,
                      OUT AC_APFS_DIR_ENTRY *Entry)
{
  RETURN_STATUS       Status;
  APFS_DIR_READAT_CTX Ctx;

  if ((Volume == NULL) || (Entry == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (&Ctx, sizeof (Ctx));
  Ctx.TargetIndex  = EntryIndex;
  Ctx.CurrentIndex = 0U;
  Ctx.Found        = FALSE;

  Status = ApfsFsScanObjType (Volume, DirInodeId, APFS_TYPE_DIR_REC, ApfsDirReadAtCb, &Ctx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!Ctx.Found) {
    return RETURN_NOT_FOUND;
  }

  CopyMem (Entry, &Ctx.Entry, sizeof (AC_APFS_DIR_ENTRY));
  return RETURN_SUCCESS;
}

typedef struct {
  UINT64            InodeId;
  BOOLEAN           Found;
  AC_APFS_FILE_INFO Info;
} APFS_INODE_CTX;

/**
  Parse optional APFS inode extended fields (xf_blob_t) to locate data stream size.
**/
STATIC
VOID
ApfsParseInodeXFields (IN CONST UINT8 *BlobPtr, IN UINTN BlobLen, OUT AC_APFS_FILE_INFO *Info)
{
  CONST APFS_XF_BLOB   *Blob;
  CONST APFS_X_FIELD   *Fields;
  UINTN                 HeaderBytes;
  UINTN                 DataOffset;
  UINT16                Index;
  UINTN                 FieldSize;
  UINTN                 AlignedSize;
  CONST APFS_J_DSTREAM *Dstream;

  if (BlobLen < sizeof (APFS_XF_BLOB)) {
    return;
  }

  Blob        = (CONST APFS_XF_BLOB *)BlobPtr;
  HeaderBytes = sizeof (APFS_XF_BLOB) + ((UINTN)Blob->NumExts * sizeof (APFS_X_FIELD));
  if (HeaderBytes > BlobLen) {
    return;
  }

  Fields     = (CONST APFS_X_FIELD *)(BlobPtr + sizeof (APFS_XF_BLOB));
  DataOffset = HeaderBytes;

  for (Index = 0; Index < Blob->NumExts; Index++) {
    FieldSize   = Fields[Index].Size;
    AlignedSize = (FieldSize + 7U) & ~((UINTN)7U);

    if ((DataOffset + FieldSize) > BlobLen) {
      break;
    }

    if ((Fields[Index].Type == APFS_INO_EXT_TYPE_DSTREAM) && (FieldSize >= sizeof (APFS_J_DSTREAM))) {
      Dstream        = (CONST APFS_J_DSTREAM *)(BlobPtr + DataOffset);
      Info->FileSize = Dstream->Size;
    }

    if ((DataOffset + AlignedSize) > BlobLen) {
      break;
    }

    DataOffset += AlignedSize;
  }
}

STATIC
BOOLEAN
EFIAPI
ApfsInodeCb (IN CONST VOID *Key, IN UINT16 KeyLen, IN CONST VOID *Val, IN UINT16 ValLen, IN VOID *Context)
{
  APFS_INODE_CTX         *Ctx;
  CONST APFS_J_INODE_VAL *Inode;
  UINT16                  ModeType;

  (VOID) Key;
  (VOID) KeyLen;

  Ctx = (APFS_INODE_CTX *)Context;
  if (ValLen < sizeof (APFS_J_INODE_VAL)) {
    return TRUE;
  }

  Inode                  = (CONST APFS_J_INODE_VAL *)Val;
  Ctx->Info.InodeId      = Ctx->InodeId;
  Ctx->Info.ParentId     = Inode->ParentId;
  Ctx->Info.PrivateId    = Inode->PrivateId;
  Ctx->Info.FileSize     = Inode->UncompressedSize;
  Ctx->Info.CreateTimeNs = Inode->CreateTime;
  Ctx->Info.ModTimeNs    = Inode->ModTime;
  Ctx->Info.AccessTimeNs = Inode->AccessTime;
  Ctx->Info.Mode         = Inode->Mode;

  ModeType = (UINT16)(Inode->Mode & APFS_S_IFMT);
  if (ModeType == APFS_S_IFDIR) {
    Ctx->Info.EntryType = AC_APFS_ENTRY_TYPE_DIR;
  } else if (ModeType == APFS_S_IFREG) {
    Ctx->Info.EntryType = AC_APFS_ENTRY_TYPE_REG;
  } else if (ModeType == APFS_S_IFLNK) {
    Ctx->Info.EntryType = AC_APFS_ENTRY_TYPE_SYMLINK;
  } else {
    Ctx->Info.EntryType = AC_APFS_ENTRY_TYPE_UNKNOWN;
  }

  if (ValLen > sizeof (APFS_J_INODE_VAL)) {
    ApfsParseInodeXFields ((CONST UINT8 *)Val + sizeof (APFS_J_INODE_VAL), ValLen - sizeof (APFS_J_INODE_VAL),
                           &Ctx->Info);
  }

  Ctx->Found = TRUE;
  return FALSE;
}

/**
  Query inode metadata for a file, directory, or symlink.
**/
RETURN_STATUS
EFIAPI
AcApfsGetFileInfo (IN AC_APFS_VOLUME *Volume, IN UINT64 InodeId, OUT AC_APFS_FILE_INFO *FileInfo)
{
  RETURN_STATUS  Status;
  APFS_INODE_CTX Ctx;

  if ((Volume == NULL) || (FileInfo == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (&Ctx, sizeof (Ctx));
  Ctx.InodeId = InodeId;
  Ctx.Found   = FALSE;

  Status = ApfsFsScanObjType (Volume, InodeId, APFS_TYPE_INODE, ApfsInodeCb, &Ctx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!Ctx.Found) {
    return RETURN_NOT_FOUND;
  }

  CopyMem (FileInfo, &Ctx.Info, sizeof (AC_APFS_FILE_INFO));
  return RETURN_SUCCESS;
}

typedef struct {
  BOOLEAN       Found;
  RETURN_STATUS Result;
  UINTN         BufferCapacity;
  UINTN         TargetSize;
  CHAR8        *Buffer;
} APFS_SYMLINK_CTX;

STATIC
BOOLEAN
EFIAPI
ApfsSymlinkXattrCb (IN CONST VOID *Key, IN UINT16 KeyLen, IN CONST VOID *Val, IN UINT16 ValLen, IN VOID *Context)
{
  APFS_SYMLINK_CTX       *Ctx;
  CONST APFS_J_XATTR_KEY *XKey;
  CONST APFS_J_XATTR_VAL *XVal;
  UINTN                   NameLen;
  UINTN                   ExpectedLen;
  UINTN                   DataLen;
  UINTN                   CopyLen;

  Ctx = (APFS_SYMLINK_CTX *)Context;
  if ((KeyLen <= sizeof (APFS_J_KEY) + sizeof (UINT16)) || (ValLen < (UINT16)OFFSET_OF (APFS_J_XATTR_VAL, XData))) {
    return TRUE;
  }

  XKey        = (CONST APFS_J_XATTR_KEY *)Key;
  NameLen     = XKey->NameLen;
  ExpectedLen = AsciiStrLen (APFS_SYMLINK_XATTR_NAME);

  if ((sizeof (APFS_J_KEY) + sizeof (UINT16) + NameLen) > KeyLen) {
    return TRUE;
  }

  if ((NameLen > 0U) && (XKey->Name[NameLen - 1U] == '\0')) {
    NameLen--;
  }

  if (!ApfsNamesEqual ((CONST CHAR8 *)XKey->Name, NameLen, APFS_SYMLINK_XATTR_NAME, ExpectedLen, FALSE)) {
    return TRUE;
  }

  XVal = (CONST APFS_J_XATTR_VAL *)Val;
  if ((XVal->Flags & APFS_XATTR_DATA_EMBEDDED) == 0U) {
    Ctx->Found  = TRUE;
    Ctx->Result = RETURN_UNSUPPORTED;
    return FALSE;
  }

  DataLen = XVal->XDataLen;
  if ((OFFSET_OF (APFS_J_XATTR_VAL, XData) + DataLen) > ValLen) {
    Ctx->Found  = TRUE;
    Ctx->Result = RETURN_VOLUME_CORRUPTED;
    return FALSE;
  }

  CopyLen = DataLen;
  if ((CopyLen > 0U) && (XVal->XData[CopyLen - 1U] == '\0')) {
    CopyLen--;
  }

  Ctx->Found      = TRUE;
  Ctx->TargetSize = CopyLen + 1U;
  if ((Ctx->Buffer == NULL) || (Ctx->BufferCapacity < Ctx->TargetSize)) {
    Ctx->Result = RETURN_BUFFER_TOO_SMALL;
    return FALSE;
  }

  CopyMem (Ctx->Buffer, XVal->XData, CopyLen);
  Ctx->Buffer[CopyLen] = '\0';
  Ctx->Result          = RETURN_SUCCESS;
  return FALSE;
}

/**
  Read a symbolic link target path into a caller buffer.
**/
RETURN_STATUS
EFIAPI
AcApfsReadSymlink (IN AC_APFS_VOLUME *Volume, IN UINT64 InodeId, IN OUT UINTN *BufferSize, OUT CHAR8 *Buffer)
{
  RETURN_STATUS    Status;
  APFS_SYMLINK_CTX Ctx;

  if ((Volume == NULL) || (BufferSize == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  ZeroMem (&Ctx, sizeof (Ctx));
  Ctx.BufferCapacity = *BufferSize;
  Ctx.Buffer         = Buffer;
  Ctx.Result         = RETURN_NOT_FOUND;

  Status = ApfsFsScanObjType (Volume, InodeId, APFS_TYPE_XATTR, ApfsSymlinkXattrCb, &Ctx);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (!Ctx.Found) {
    return RETURN_NOT_FOUND;
  }

  *BufferSize = Ctx.TargetSize;
  return Ctx.Result;
}

STATIC
RETURN_STATUS
ApfsResolvePathInternal (IN AC_APFS_VOLUME *Volume, IN UINT64 StartInode, IN CONST CHAR8 *Path, IN UINT32 SymlinkDepth,
                         OUT UINT64 *TargetInode, OUT AC_APFS_FILE_INFO *FileInfo OPTIONAL)
{
  RETURN_STATUS     Status;
  UINT64            CurInode;
  CONST CHAR8      *Cursor;
  CONST CHAR8      *SegStart;
  UINTN             SegLen;
  CHAR8             Segment[AC_APFS_MAX_NAME_SIZE];
  AC_APFS_DIR_ENTRY DirEntry;
  AC_APFS_FILE_INFO CurInfo;
  CHAR8             LinkBuf[512];
  UINTN             LinkSize;

  if ((Volume == NULL) || (Path == NULL) || (TargetInode == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (SymlinkDepth > APFS_MAX_SYMLINK_DEPTH) {
    return RETURN_VOLUME_CORRUPTED;
  }

  CurInode = StartInode;
  Cursor   = Path;

  if ((*Cursor == '/') || (*Cursor == '\\')) {
    CurInode = AC_APFS_ROOT_DIR_INO;
  }

  while (*Cursor != '\0') {
    while ((*Cursor == '/') || (*Cursor == '\\')) {
      Cursor++;
    }

    if (*Cursor == '\0') {
      break;
    }

    SegStart = Cursor;
    while ((*Cursor != '\0') && (*Cursor != '/') && (*Cursor != '\\')) {
      Cursor++;
    }

    SegLen = (UINTN)(Cursor - SegStart);
    if ((SegLen == 1U) && (SegStart[0] == '.')) {
      continue;
    }

    if ((SegLen == 2U) && (SegStart[0] == '.') && (SegStart[1] == '.')) {
      Status = AcApfsGetFileInfo (Volume, CurInode, &CurInfo);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      CurInode = (CurInfo.ParentId != 0ULL) ? CurInfo.ParentId : AC_APFS_ROOT_DIR_INO;
      continue;
    }

    if (SegLen >= sizeof (Segment)) {
      return RETURN_INVALID_PARAMETER;
    }

    CopyMem (Segment, SegStart, SegLen);
    Segment[SegLen] = '\0';

    Status = AcApfsLookupDirEntry (Volume, CurInode, Segment, &DirEntry);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (DirEntry.EntryType == AC_APFS_ENTRY_TYPE_SYMLINK) {
      LinkSize = sizeof (LinkBuf);
      Status   = AcApfsReadSymlink (Volume, DirEntry.FileId, &LinkSize, LinkBuf);
      if (RETURN_ERROR (Status)) {
        return Status;
      }

      Status = ApfsResolvePathInternal (Volume, CurInode, LinkBuf, SymlinkDepth + 1U, &CurInode, NULL);
      if (RETURN_ERROR (Status)) {
        return Status;
      }
    } else {
      CurInode = DirEntry.FileId;
    }
  }

  if (FileInfo != NULL) {
    Status = AcApfsGetFileInfo (Volume, CurInode, FileInfo);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  *TargetInode = CurInode;
  return RETURN_SUCCESS;
}

/**
  Resolve a slash-separated path from StartInode.
**/
RETURN_STATUS
EFIAPI
AcApfsResolvePath (IN AC_APFS_VOLUME *Volume, IN UINT64 StartInode, IN CONST CHAR8 *Path, OUT UINT64 *TargetInode,
                   OUT AC_APFS_FILE_INFO *FileInfo OPTIONAL)
{
  return ApfsResolvePathInternal (Volume, StartInode, Path, 0U, TargetInode, FileInfo);
}

/**
  Read bytes from a regular file starting at FileOffset.
**/
RETURN_STATUS
EFIAPI
AcApfsReadFile (IN AC_APFS_VOLUME *Volume, IN CONST AC_APFS_FILE_INFO *FileInfo, IN UINT64 FileOffset,
                IN OUT UINTN *BufferSize, OUT VOID *Buffer)
{
  RETURN_STATUS Status;
  UINT64        Remaining;
  UINT64        CurOffset;
  UINT8        *Dst;
  UINTN         TotalRead;
  UINT64        ExtLogical;
  UINT64        ExtLength;
  UINT64        ExtPhysBlock;
  UINT64        OffsetInExt;
  UINT64        ChunkBytes;
  UINT64        DiskByteOffset;
  UINT32        BlockSize;

  if ((Volume == NULL) || (FileInfo == NULL) || (BufferSize == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((*BufferSize > 0U) && (Buffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if ((FileInfo->EntryType != AC_APFS_ENTRY_TYPE_REG) && (FileInfo->EntryType != AC_APFS_ENTRY_TYPE_UNKNOWN)) {
    return RETURN_UNSUPPORTED;
  }

  if ((FileOffset >= FileInfo->FileSize) || (*BufferSize == 0U)) {
    *BufferSize = 0U;
    return RETURN_SUCCESS;
  }

  Remaining = FileInfo->FileSize - FileOffset;
  if ((UINT64)(*BufferSize) < Remaining) {
    Remaining = (UINT64)(*BufferSize);
  }

  BlockSize = Volume->Container->BlockSize;
  CurOffset = FileOffset;
  Dst       = (UINT8 *)Buffer;
  TotalRead = 0U;

  while (Remaining > 0ULL) {
    Status = ApfsFsFindExtent (Volume, FileInfo->PrivateId, CurOffset, &ExtLogical, &ExtLength, &ExtPhysBlock);
    if (Status == RETURN_NOT_FOUND) {
      //
      // Sparse hole: zero-fill up to the next block boundary.
      //
      ChunkBytes = (UINT64)BlockSize - (CurOffset % (UINT64)BlockSize);
      if (ChunkBytes > Remaining) {
        ChunkBytes = Remaining;
      }

      ZeroMem (Dst, (UINTN)ChunkBytes);
    } else if (RETURN_ERROR (Status)) {
      *BufferSize = TotalRead;
      return Status;
    } else {
      OffsetInExt = CurOffset - ExtLogical;
      ChunkBytes  = ExtLength - OffsetInExt;
      if (ChunkBytes > Remaining) {
        ChunkBytes = Remaining;
      }

      if (ExtPhysBlock == 0ULL) {
        ZeroMem (Dst, (UINTN)ChunkBytes);
      } else {
        DiskByteOffset = (ExtPhysBlock * (UINT64)BlockSize) + OffsetInExt;
        Status =
          Volume->Container->IoOps.ReadBytes (Volume->Container->IoOps.Context, DiskByteOffset, (UINTN)ChunkBytes, Dst);
        if (RETURN_ERROR (Status)) {
          *BufferSize = TotalRead;
          return Status;
        }
      }
    }

    Dst += (UINTN)ChunkBytes;
    CurOffset += ChunkBytes;
    Remaining -= ChunkBytes;
    TotalRead += (UINTN)ChunkBytes;
  }

  *BufferSize = TotalRead;
  return RETURN_SUCCESS;
}
