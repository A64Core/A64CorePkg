/** @file
  Protocol exposing APFS volume metadata on SimpleFileSystem child handles.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_APFS_VOLUME_INFO_PROTOCOL_H_
#define AC_APFS_VOLUME_INFO_PROTOCOL_H_

#include <Uefi.h>
#include <Library/AcApfsLib.h>

#define AC_APFS_VOLUME_INFO_PROTOCOL_GUID {0xA64C0100, 0x7E2B, 0x4F3A, {0x9C, 0x1D, 0x8B, 0x5E, 0x2A, 0x1F, 0x01, 0x00}}

#define AC_APFS_VOLUME_INFO_PROTOCOL_REVISION 0x00010000U

typedef struct {
  UINT32   Revision;
  EFI_GUID ContainerUuid;
  EFI_GUID VolumeUuid;
  EFI_GUID VolumeGroupUuid;
  UINT16   Role;
  UINT16   Reserved;
  UINT32   VolumeIndex;
  CHAR8    VolumeName[AC_APFS_MAX_VOLNAME_SIZE];
  BOOLEAN  HasRootHashBlob;
  UINT8    RootHashBlob[AC_APFS_ROOT_HASH_BLOB_SIZE];
} AC_APFS_VOLUME_INFO_PROTOCOL;

extern EFI_GUID gAcApfsVolumeInfoProtocolGuid;

#endif // AC_APFS_VOLUME_INFO_PROTOCOL_H_
