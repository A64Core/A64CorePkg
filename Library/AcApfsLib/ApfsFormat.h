/** @file
  On-disk APFS structure definitions (Apple File System Reference).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_APFS_FORMAT_H_
#define AC_APFS_FORMAT_H_

#include <Base.h>

#pragma pack(1)

#define APFS_MAX_CKSUM_SIZE        8
#define APFS_NX_MAGIC              0x4253584EU // 'NXSB'
#define APFS_VOL_MAGIC             0x42535041U // 'APSB'
#define APFS_NX_MAX_FILE_SYSTEMS   100
#define APFS_NX_DEFAULT_BLOCK_SIZE 4096U
#define APFS_NX_MIN_BLOCK_SIZE     4096U
#define APFS_NX_MAX_BLOCK_SIZE     65536U

#define APFS_NX_XP_DESC_IS_TREE     0x80000000U
#define APFS_NX_XP_DESC_BLOCKS_MASK 0x7FFFFFFFU

//
// Object types and storage flags.
//
#define APFS_OBJECT_TYPE_MASK       0x0000FFFFU
#define APFS_OBJECT_TYPE_FLAGS_MASK 0xFFFF0000U
#define APFS_OBJ_VIRTUAL            0x00000000U
#define APFS_OBJ_EPHEMERAL          0x80000000U
#define APFS_OBJ_PHYSICAL           0x40000000U

#define APFS_OBJECT_TYPE_NX_SUPERBLOCK  0x0001U
#define APFS_OBJECT_TYPE_BTREE          0x0002U
#define APFS_OBJECT_TYPE_BTREE_NODE     0x0003U
#define APFS_OBJECT_TYPE_OMAP           0x000BU
#define APFS_OBJECT_TYPE_CHECKPOINT_MAP 0x000CU
#define APFS_OBJECT_TYPE_FS             0x000DU
#define APFS_OBJECT_TYPE_INTEGRITY_META 0x001EU

//
// B-Tree node flags.
//
#define APFS_BTNODE_ROOT          0x0001U
#define APFS_BTNODE_LEAF          0x0002U
#define APFS_BTNODE_FIXED_KV_SIZE 0x0004U
#define APFS_BTNODE_HASHED        0x0008U
#define APFS_BTNODE_NOHEADER      0x0010U

//
// OMAP value flags.
//
#define APFS_OMAP_VAL_DELETED 0x00000001U

//
// Filesystem object key header masks.
//
#define APFS_OBJ_ID_MASK    0x0FFFFFFFFFFFFFFFULL
#define APFS_OBJ_TYPE_SHIFT 60U

#define APFS_TYPE_INODE       3U
#define APFS_TYPE_XATTR       4U
#define APFS_TYPE_FILE_EXTENT 8U
#define APFS_TYPE_DIR_REC     9U

#define APFS_J_DREC_LEN_MASK 0x000003FFU
#define APFS_DREC_TYPE_MASK  0x000FU

#define APFS_J_FILE_EXTENT_LEN_MASK 0x00FFFFFFFFFFFFFFULL

//
// Inode extended field types.
//
#define APFS_INO_EXT_TYPE_NAME    4U
#define APFS_INO_EXT_TYPE_DSTREAM 8U

//
// Xattr flags.
//
#define APFS_XATTR_DATA_STREAM   0x0001U
#define APFS_XATTR_DATA_EMBEDDED 0x0002U
#define APFS_SYMLINK_XATTR_NAME  "com.apple.fs.symlink"

//
// Volume feature flags.
//
#define APFS_FEATURE_CASE_INSENSITIVE 0x0000000000000001ULL
#define APFS_INCOMPAT_SEALED_VOLUME   0x0000000000000020ULL

//
// Integrity metadata hash algorithms (Apple File System Reference).
//
#define APFS_HASH_SHA256     1U
#define APFS_HASH_SHA512_256 2U
#define APFS_HASH_SHA384     3U
#define APFS_HASH_SHA512     4U

//
// POSIX mode file type mask.
//
#define APFS_S_IFMT  0xF000U
#define APFS_S_IFDIR 0x4000U
#define APFS_S_IFREG 0x8000U
#define APFS_S_IFLNK 0xA000U

typedef struct {
  UINT64 Cksum;
  UINT64 Oid;
  UINT64 Xid;
  UINT32 Type;
  UINT32 Subtype;
} APFS_OBJ_PHYS;

typedef struct {
  UINT16 Off;
  UINT16 Len;
} APFS_NLOC;

typedef struct {
  UINT16 K;
  UINT16 V;
} APFS_KVOFF;

typedef struct {
  APFS_NLOC K;
  APFS_NLOC V;
} APFS_KVLOC;

typedef struct {
  UINT32 Flags;
  UINT32 NodeSize;
  UINT32 KeySize;
  UINT32 ValSize;
} APFS_BTREE_INFO_FIXED;

typedef struct {
  APFS_BTREE_INFO_FIXED Fixed;
  UINT32                KeyCountMax;
  UINT32                ValCountMax;
  UINT64                KeyCount;
  UINT64                NodeCount;
} APFS_BTREE_INFO;

typedef struct {
  APFS_OBJ_PHYS Obj;
  UINT16        Flags;
  UINT16        Level;
  UINT32        NKeys;
  APFS_NLOC     TableSpace;
  APFS_NLOC     FreeSpace;
  APFS_NLOC     KeyFreeList;
  APFS_NLOC     ValFreeList;
  UINT8         Data[1];
} APFS_BTREE_NODE_PHYS;

typedef struct {
  APFS_OBJ_PHYS Obj;
  UINT32        Magic;
  UINT32        BlockSize;
  UINT64        BlockCount;
  UINT64        Features;
  UINT64        ReadOnlyCompatibleFeatures;
  UINT64        IncompatibleFeatures;
  UINT8         Uuid[16];
  UINT64        NextOid;
  UINT64        NextXid;
  UINT32        XpDescBlocks;
  UINT32        XpDataBlocks;
  INT64         XpDescBase;
  INT64         XpDataBase;
  UINT32        XpDescNext;
  UINT32        XpDataNext;
  UINT32        XpDescIndex;
  UINT32        XpDescLen;
  UINT32        XpDataIndex;
  UINT32        XpDataLen;
  UINT64        SpacemanOid;
  UINT64        OmapOid;
  UINT64        ReaperOid;
  UINT32        TestType;
  UINT32        MaxFileSystems;
  UINT64        FsOid[APFS_NX_MAX_FILE_SYSTEMS];
} APFS_NX_SUPERBLOCK;

typedef struct {
  APFS_OBJ_PHYS Obj;
  UINT32        Flags;
  UINT32        SnapCount;
  UINT32        TreeType;
  UINT32        SnapshotTreeType;
  UINT64        TreeOid;
  UINT64        SnapshotTreeOid;
  UINT64        MostRecentSnap;
  UINT64        PendingRevertMin;
  UINT64        PendingRevertMax;
} APFS_OMAP_PHYS;

typedef struct {
  UINT64 Oid;
  UINT64 Xid;
} APFS_OMAP_KEY;

typedef struct {
  UINT32 Flags;
  UINT32 Size;
  UINT64 Paddr;
} APFS_OMAP_VAL;

typedef struct {
  UINT16 MajorVersion;
  UINT16 MinorVersion;
  UINT32 CpFlags;
  UINT32 PersistentClass;
  UINT32 KeyOsVersion;
  UINT16 KeyRevision;
  UINT16 Unused;
} APFS_WRAPPED_META_CRYPTO_STATE;

typedef struct {
  CHAR8  Id[32];
  UINT64 Timestamp;
  UINT64 LastXid;
} APFS_MODIFIED_BY;

typedef struct {
  APFS_OBJ_PHYS                  Obj;
  UINT32                         Magic;
  UINT32                         FsIndex;
  UINT64                         Features;
  UINT64                         ReadOnlyCompatibleFeatures;
  UINT64                         IncompatibleFeatures;
  UINT64                         UnmountTime;
  UINT64                         FsReserveBlockCount;
  UINT64                         FsQuotaBlockCount;
  UINT64                         FsAllocCount;
  APFS_WRAPPED_META_CRYPTO_STATE MetaCrypto;
  UINT32                         RootTreeType;
  UINT32                         ExtentRefTreeType;
  UINT32                         SnapMetaTreeType;
  UINT64                         OmapOid;
  UINT64                         RootTreeOid;
  UINT64                         ExtentRefTreeOid;
  UINT64                         SnapMetaTreeOid;
  UINT64                         RevertToXid;
  UINT64                         RevertToSblockOid;
  UINT64                         NextObjId;
  UINT64                         NumFiles;
  UINT64                         NumDirectories;
  UINT64                         NumSymlinks;
  UINT64                         NumOtherFsObjects;
  UINT64                         NumSnapshots;
  UINT64                         TotalBlocksAlloced;
  UINT64                         TotalBlocksFreed;
  UINT8                          VolUuid[16];
  UINT64                         LastModTime;
  UINT64                         FsFlags;
  APFS_MODIFIED_BY               FormattedBy;
  APFS_MODIFIED_BY               ModifiedBy[8];
  CHAR8                          VolName[256];
  UINT32                         NextDocId;
  UINT16                         Role;
  UINT16                         Reserved;
  UINT64                         RootToXid;
  UINT64                         ErStateOid;
  UINT64                         CloneInfoIdEpoch;
  UINT64                         CloneInfoXid;
  UINT64                         SnapMetaExtOid;
  UINT8                          VolGroupId[16];
  UINT64                         IntegrityMetaOid;
} APFS_SUPERBLOCK;

typedef struct {
  APFS_OBJ_PHYS Obj;
  UINT32        Version;
  UINT32        Flags;
  UINT32        HashType;
  UINT32        RootHashOffset;
  UINT64        BrokenXid;
  UINT64        Reserved[9];
} APFS_INTEGRITY_META_PHYS;

typedef struct {
  UINT64 ObjIdAndType;
} APFS_J_KEY;

typedef struct {
  UINT64 ParentId;
  UINT64 PrivateId;
  UINT64 CreateTime;
  UINT64 ModTime;
  UINT64 ChangeTime;
  UINT64 AccessTime;
  UINT64 InternalFlags;
  UINT32 NChildrenOrNLink;
  UINT32 DefaultProtectionClass;
  UINT32 WriteGenerationCounter;
  UINT32 BsdFlags;
  UINT32 Owner;
  UINT32 Group;
  UINT16 Mode;
  UINT16 Pad1;
  UINT64 UncompressedSize;
} APFS_J_INODE_VAL;

typedef struct {
  UINT16 NumExts;
  UINT16 UsedData;
} APFS_XF_BLOB;

typedef struct {
  UINT8  Type;
  UINT8  Flags;
  UINT16 Size;
} APFS_X_FIELD;

typedef struct {
  UINT64 Size;
  UINT64 AllocedSize;
  UINT64 DefaultCryptoId;
  UINT64 TotalBytesWritten;
  UINT64 TotalBytesRead;
} APFS_J_DSTREAM;

typedef struct {
  APFS_J_KEY Hdr;
  UINT32     NameLenAndHash;
  UINT8      Name[1];
} APFS_J_DREC_HASHED_KEY;

typedef struct {
  APFS_J_KEY Hdr;
  UINT16     NameLen;
  UINT8      Name[1];
} APFS_J_DREC_KEY;

typedef struct {
  UINT64 FileId;
  UINT64 DateAdded;
  UINT16 Flags;
} APFS_J_DREC_VAL;

typedef struct {
  APFS_J_KEY Hdr;
  UINT64     LogicalAddr;
} APFS_J_FILE_EXTENT_KEY;

typedef struct {
  UINT64 LenAndFlags;
  UINT64 PhysBlockNum;
  UINT64 CryptoId;
} APFS_J_FILE_EXTENT_VAL;

typedef struct {
  APFS_J_KEY Hdr;
  UINT16     NameLen;
  UINT8      Name[1];
} APFS_J_XATTR_KEY;

typedef struct {
  UINT16 Flags;
  UINT16 XDataLen;
  UINT8  XData[1];
} APFS_J_XATTR_VAL;

#pragma pack()

#endif // AC_APFS_FORMAT_H_
