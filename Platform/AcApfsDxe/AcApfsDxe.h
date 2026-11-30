/** @file
  Internal declarations for the AcApfsDxe UEFI driver.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_APFS_DXE_H_
#define AC_APFS_DXE_H_

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Guid/FileSystemInfo.h>
#include <Guid/FileSystemVolumeLabelInfo.h>
#include <Library/AcApfsLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/AcApfsVolumeInfo.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/DiskIo.h>
#include <Protocol/DriverBinding.h>
#include <Protocol/SimpleFileSystem.h>

#define AC_APFS_CONTAINER_SIGNATURE SIGNATURE_32 ('A', 'P', 'C', 'T')
#define AC_APFS_VOLUME_SIGNATURE    SIGNATURE_32 ('A', 'P', 'V', 'L')
#define AC_APFS_FILE_SIGNATURE      SIGNATURE_32 ('A', 'P', 'F', 'L')

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH Header;
  UINT8              VolumeUuid[16];
} AC_APFS_VOLUME_DEVICE_PATH;
#pragma pack()

typedef struct _AC_APFS_DXE_CONTAINER AC_APFS_DXE_CONTAINER;
typedef struct _AC_APFS_DXE_VOLUME    AC_APFS_DXE_VOLUME;

struct _AC_APFS_DXE_VOLUME {
  UINT32                          Signature;
  EFI_HANDLE                      ChildHandle;
  AC_APFS_DXE_CONTAINER          *Parent;
  AC_APFS_VOLUME                 *Volume;
  EFI_DEVICE_PATH_PROTOCOL       *DevicePath;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL SimpleFs;
  AC_APFS_VOLUME_INFO_PROTOCOL    VolumeInfo;
  UINT32                          ContainerBlockSize;
  UINT64                          ContainerBlockCount;
  CHAR16                          VolumeLabel[AC_APFS_MAX_VOLNAME_SIZE];
};

struct _AC_APFS_DXE_CONTAINER {
  UINT32                 Signature;
  EFI_HANDLE             ControllerHandle;
  EFI_HANDLE             DriverBindingHandle;
  EFI_BLOCK_IO_PROTOCOL *BlockIo;
  EFI_DISK_IO_PROTOCOL  *DiskIo;
  AC_APFS_CONTAINER     *Container;
  UINT32                 VolumeCount;
  AC_APFS_DXE_VOLUME   **Volumes;
};

typedef struct {
  UINT32              Signature;
  EFI_FILE_PROTOCOL   FileProtocol;
  AC_APFS_DXE_VOLUME *DxeVolume;
  AC_APFS_FILE_INFO   FileInfo;
  UINT64              Position;
  CHAR16              Name[AC_APFS_MAX_NAME_SIZE];
} AC_APFS_DXE_FILE;

#define AC_APFS_VOLUME_FROM_SIMPLE_FS(Ptr) CR ((Ptr), AC_APFS_DXE_VOLUME, SimpleFs, AC_APFS_VOLUME_SIGNATURE)

#define AC_APFS_FILE_FROM_PROTOCOL(Ptr) CR ((Ptr), AC_APFS_DXE_FILE, FileProtocol, AC_APFS_FILE_SIGNATURE)

VOID AcApfsUtf8ToUnicode (IN CONST CHAR8 *Src, OUT CHAR16 *Dst, IN UINTN DstChars);

VOID AcApfsUnicodeToUtf8 (IN CONST CHAR16 *Src, OUT CHAR8 *Dst, IN UINTN DstBytes);

EFI_STATUS
EFIAPI
AcApfsSimpleFsOpenVolume (IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, OUT EFI_FILE_PROTOCOL **Root);

#endif // AC_APFS_DXE_H_
