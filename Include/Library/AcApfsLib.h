/** @file
  Public read-only APFS container, volume, and filesystem parsing API.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_APFS_LIB_H_
#define AC_APFS_LIB_H_

#include <Base.h>

#define AC_APFS_MAX_VOLUMES         100
#define AC_APFS_MAX_VOLNAME_SIZE    256
#define AC_APFS_MAX_NAME_SIZE       256
#define AC_APFS_ROOT_DIR_INO        2ULL
#define AC_APFS_ROOT_HASH_BLOB_SIZE 208U

//
// APFS volume roles (from Apple File System Reference).
//
#define AC_APFS_VOL_ROLE_NONE       0x0000U
#define AC_APFS_VOL_ROLE_SYSTEM     0x0001U
#define AC_APFS_VOL_ROLE_USER       0x0002U
#define AC_APFS_VOL_ROLE_RECOVERY   0x0004U
#define AC_APFS_VOL_ROLE_VM         0x0008U
#define AC_APFS_VOL_ROLE_PREBOOT    0x0010U
#define AC_APFS_VOL_ROLE_INSTALLER  0x0020U
#define AC_APFS_VOL_ROLE_DATA       0x0040U
#define AC_APFS_VOL_ROLE_BASEBAND   0x0080U
#define AC_APFS_VOL_ROLE_UPDATE     0x00C0U
#define AC_APFS_VOL_ROLE_XART       0x0100U
#define AC_APFS_VOL_ROLE_HARDWARE   0x0140U
#define AC_APFS_VOL_ROLE_BACKUP     0x0180U
#define AC_APFS_VOL_ROLE_ENTERPRISE 0x0240U
#define AC_APFS_VOL_ROLE_PRELOGIN   0x0280U

//
// Entry file types.
//
#define AC_APFS_ENTRY_TYPE_UNKNOWN 0U
#define AC_APFS_ENTRY_TYPE_DIR     4U
#define AC_APFS_ENTRY_TYPE_REG     8U
#define AC_APFS_ENTRY_TYPE_SYMLINK 10U

//
// APFS GPT partition type GUID: 7C3457EF-0000-11AA-AA11-00306543ECAC.
//
#define AC_APFS_PARTITION_TYPE_GUID {0x7C3457EF, 0x0000, 0x11AA, {0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC}}

typedef struct _AC_APFS_CONTAINER AC_APFS_CONTAINER;
typedef struct _AC_APFS_VOLUME    AC_APFS_VOLUME;

/**
  Callback to read raw bytes from the backing storage starting at ByteOffset.

  @param[in]  Context     Caller-supplied opaque context.
  @param[in]  ByteOffset  Byte offset from the start of the APFS container.
  @param[in]  BufferSize  Number of bytes to read.
  @param[out] Buffer      Destination buffer.

  @retval RETURN_SUCCESS  Read completed successfully.
  @retval Other           I/O error occurred.
**/
typedef RETURN_STATUS (EFIAPI *AC_APFS_READ_BYTES) (IN VOID *Context, IN UINT64 ByteOffset, IN UINTN BufferSize,
                                                    OUT VOID *Buffer);

/**
  Callback to allocate zeroed or uninitialized memory.
**/
typedef VOID *(EFIAPI *AC_APFS_ALLOC_POOL) (IN VOID *Context, IN UINTN AllocationSize);

/**
  Callback to free memory allocated by AC_APFS_ALLOC_POOL.
**/
typedef VOID (EFIAPI *AC_APFS_FREE_POOL) (IN VOID *Context, IN VOID *Buffer);

typedef struct {
  VOID              *Context;
  AC_APFS_READ_BYTES ReadBytes;
  AC_APFS_ALLOC_POOL AllocatePool;
  AC_APFS_FREE_POOL  FreePool;
} AC_APFS_IO_OPS;

typedef struct {
  UINT32  Index;
  UINT64  VolumeOid;
  UINT16  Role;
  UINT64  Features;
  UINT64  IncompatFeatures;
  UINT64  BlockCount;
  UINT64  AllocCount;
  UINT64  NumFiles;
  UINT64  NumDirectories;
  UINT64  LastModTimeNs;
  UINT8   VolumeUuid[16];
  UINT8   VolumeGroupUuid[16];
  CHAR8   VolumeName[AC_APFS_MAX_VOLNAME_SIZE];
  BOOLEAN HasRootHashBlob;
  UINT8   RootHashBlob[AC_APFS_ROOT_HASH_BLOB_SIZE];
} AC_APFS_VOLUME_INFO;

typedef struct {
  UINT64 InodeId;
  UINT64 ParentId;
  UINT64 PrivateId;
  UINT64 FileSize;
  UINT64 CreateTimeNs;
  UINT64 ModTimeNs;
  UINT64 AccessTimeNs;
  UINT16 Mode;
  UINT8  EntryType;
} AC_APFS_FILE_INFO;

typedef struct {
  UINT64 FileId;
  UINT64 DateAddedNs;
  UINT8  EntryType;
  CHAR8  Name[AC_APFS_MAX_NAME_SIZE];
} AC_APFS_DIR_ENTRY;

/**
  Probe and open an APFS container using the latest valid checkpoint superblock.

  @param[in]  IoOps       Storage and memory callbacks.
  @param[out] Container   Receives the opened container handle.

  @retval RETURN_SUCCESS           Valid APFS container opened.
  @retval RETURN_UNSUPPORTED       Not an APFS container or unsupported layout.
  @retval RETURN_INVALID_PARAMETER Invalid arguments.
  @retval RETURN_OUT_OF_RESOURCES  Memory allocation failure.
**/
RETURN_STATUS
EFIAPI
AcApfsOpenContainer (IN CONST AC_APFS_IO_OPS *IoOps, OUT AC_APFS_CONTAINER **Container);

/**
  Close an APFS container and release its resources.

  @param[in] Container  Container handle previously returned by AcApfsOpenContainer.
**/
VOID EFIAPI AcApfsCloseContainer (IN AC_APFS_CONTAINER *Container);

/**
  Query basic properties of an opened APFS container.

  @param[in]  Container      Opened container handle.
  @param[out] BlockSize      Optional container block size in bytes.
  @param[out] BlockCount     Optional total container block count.
  @param[out] ContainerUuid  Optional 16-byte container UUID buffer.
  @param[out] VolumeCount    Optional number of discovered volumes.

  @retval RETURN_SUCCESS           Properties returned.
  @retval RETURN_INVALID_PARAMETER Container is NULL.
**/
RETURN_STATUS
EFIAPI
AcApfsGetContainerInfo (IN AC_APFS_CONTAINER *Container, OUT UINT32 *BlockSize OPTIONAL,
                        OUT UINT64 *BlockCount OPTIONAL, OUT UINT8 *ContainerUuid OPTIONAL,
                        OUT UINT32 *VolumeCount OPTIONAL);

/**
  Retrieve metadata for a discovered volume by 0-based index.

  @param[in]  Container   Opened container handle.
  @param[in]  Index       Volume index in [0, VolumeCount - 1].
  @param[out] VolumeInfo  Receives volume metadata.

  @retval RETURN_SUCCESS           Volume info populated.
  @retval RETURN_NOT_FOUND         Index out of range.
  @retval RETURN_INVALID_PARAMETER Invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcApfsGetVolumeInfo (IN AC_APFS_CONTAINER *Container, IN UINT32 Index, OUT AC_APFS_VOLUME_INFO *VolumeInfo);

/**
  Open a volume inside an opened container by 0-based index.

  @param[in]  Container  Opened container handle.
  @param[in]  Index      Volume index in [0, VolumeCount - 1].
  @param[out] Volume     Receives the opened volume handle.

  @retval RETURN_SUCCESS           Volume opened.
  @retval RETURN_NOT_FOUND         Index out of range.
  @retval RETURN_OUT_OF_RESOURCES  Memory allocation failure.
**/
RETURN_STATUS
EFIAPI
AcApfsOpenVolume (IN AC_APFS_CONTAINER *Container, IN UINT32 Index, OUT AC_APFS_VOLUME **Volume);

/**
  Close an opened APFS volume.

  @param[in] Volume  Volume handle previously returned by AcApfsOpenVolume.
**/
VOID EFIAPI AcApfsCloseVolume (IN AC_APFS_VOLUME *Volume);

/**
  Retrieve metadata for an opened volume.

  @param[in]  Volume      Opened volume handle.
  @param[out] VolumeInfo  Receives volume metadata.

  @retval RETURN_SUCCESS           Volume info populated.
  @retval RETURN_INVALID_PARAMETER Invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcApfsQueryVolumeInfo (IN AC_APFS_VOLUME *Volume, OUT AC_APFS_VOLUME_INFO *VolumeInfo);

/**
  Look up a single child entry in a directory.

  @param[in]  Volume      Opened volume handle.
  @param[in]  DirInodeId  Parent directory inode ID.
  @param[in]  Name        UTF-8 child name.
  @param[out] Entry       Receives matched directory entry.

  @retval RETURN_SUCCESS    Entry found.
  @retval RETURN_NOT_FOUND  No matching child entry exists.
**/
RETURN_STATUS
EFIAPI
AcApfsLookupDirEntry (IN AC_APFS_VOLUME *Volume, IN UINT64 DirInodeId, IN CONST CHAR8 *Name,
                      OUT AC_APFS_DIR_ENTRY *Entry);

/**
  Read the N-th directory entry in a directory (0-based index).

  @param[in]  Volume      Opened volume handle.
  @param[in]  DirInodeId  Directory inode ID.
  @param[in]  EntryIndex  0-based entry index.
  @param[out] Entry       Receives the directory entry.

  @retval RETURN_SUCCESS    Entry returned.
  @retval RETURN_NOT_FOUND  No more entries at or beyond EntryIndex.
**/
RETURN_STATUS
EFIAPI
AcApfsReadDirEntryAt (IN AC_APFS_VOLUME *Volume, IN UINT64 DirInodeId, IN UINTN EntryIndex,
                      OUT AC_APFS_DIR_ENTRY *Entry);

/**
  Query inode metadata for a file, directory, or symlink.

  @param[in]  Volume    Opened volume handle.
  @param[in]  InodeId   Target inode ID.
  @param[out] FileInfo  Receives inode metadata.

  @retval RETURN_SUCCESS    Inode metadata populated.
  @retval RETURN_NOT_FOUND  Inode does not exist.
**/
RETURN_STATUS
EFIAPI
AcApfsGetFileInfo (IN AC_APFS_VOLUME *Volume, IN UINT64 InodeId, OUT AC_APFS_FILE_INFO *FileInfo);

/**
  Resolve a slash-separated path (accepting '/' or '\\') from a starting directory.
  Follows symbolic links up to a bounded depth.

  @param[in]  Volume       Opened volume handle.
  @param[in]  StartInode   Starting directory inode (use AC_APFS_ROOT_DIR_INO for root).
  @param[in]  Path         UTF-8 relative or absolute path.
  @param[out] TargetInode  Receives the resolved target inode ID.
  @param[out] FileInfo     Optional resolved inode metadata.

  @retval RETURN_SUCCESS    Path resolved.
  @retval RETURN_NOT_FOUND  Path component not found.
**/
RETURN_STATUS
EFIAPI
AcApfsResolvePath (IN AC_APFS_VOLUME *Volume, IN UINT64 StartInode, IN CONST CHAR8 *Path, OUT UINT64 *TargetInode,
                   OUT AC_APFS_FILE_INFO *FileInfo OPTIONAL);

/**
  Read bytes from a regular file starting at FileOffset.

  @param[in]     Volume      Opened volume handle.
  @param[in]     FileInfo    File metadata obtained from AcApfsGetFileInfo / AcApfsResolvePath.
  @param[in]     FileOffset  Byte offset inside the file.
  @param[in,out] BufferSize  On input, bytes requested; on output, bytes actually read.
  @param[out]    Buffer      Destination buffer.

  @retval RETURN_SUCCESS  Read completed (BufferSize == 0 indicates EOF).
  @retval Other           I/O or corruption error.
**/
RETURN_STATUS
EFIAPI
AcApfsReadFile (IN AC_APFS_VOLUME *Volume, IN CONST AC_APFS_FILE_INFO *FileInfo, IN UINT64 FileOffset,
                IN OUT UINTN *BufferSize, OUT VOID *Buffer);

/**
  Read a symbolic link target path into a caller buffer.

  @param[in]     Volume      Opened volume handle.
  @param[in]     InodeId     Symlink inode ID.
  @param[in,out] BufferSize  On input, capacity in bytes; on output, bytes written including NUL.
  @param[out]    Buffer      Receives NUL-terminated UTF-8 target path.

  @retval RETURN_SUCCESS           Target read.
  @retval RETURN_BUFFER_TOO_SMALL  Buffer too small (required size written to BufferSize).
  @retval RETURN_NOT_FOUND         Symlink target xattr missing.
**/
RETURN_STATUS
EFIAPI
AcApfsReadSymlink (IN AC_APFS_VOLUME *Volume, IN UINT64 InodeId, IN OUT UINTN *BufferSize, OUT CHAR8 *Buffer);

#endif // AC_APFS_LIB_H_
