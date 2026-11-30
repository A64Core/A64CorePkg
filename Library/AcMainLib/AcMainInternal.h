/** @file
  Internal declarations for AcMainLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_MAIN_INTERNAL_H_
#define AC_MAIN_INTERNAL_H_

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Library/AcApfsLib.h>
#include <Library/AcConfigurationLib.h>
#include <Library/AcHandoffLib.h>
#include <Library/AcMainLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/AcApfsVolumeInfo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

#define AC_MAX_BOOT_ENTRIES     32U
#define AC_MAX_ENTRY_NAME_CHARS 128U
#define AC_MAX_PATH_CHARS       256U

typedef enum { AcBootEntryMacOs = 0, AcBootEntryRecovery, AcBootEntryReboot } AC_BOOT_ENTRY_TYPE;

typedef struct {
  AC_BOOT_ENTRY_TYPE               Type;
  EFI_HANDLE                       FsHandle;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *SimpleFs;
  EFI_HANDLE                       RecoveryFsHandle;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *RecoverySimpleFs;
  EFI_GUID                         ContainerUuid;
  EFI_GUID                         VolumeUuid;
  EFI_GUID                         VolumeGroupUuid;
  UINT16                           VolumeRole;
  CHAR16                           Name[AC_MAX_ENTRY_NAME_CHARS];
  CHAR16                           BootDirPath[AC_MAX_PATH_CHARS];
  CHAR16                           KernelCachePath[AC_MAX_PATH_CHARS];
  CHAR16                           RecoveryDmgPath[AC_MAX_PATH_CHARS];
  CHAR16                           TrustCachePath[AC_MAX_PATH_CHARS];
  CHAR16                           AuxTrustCachePath[AC_MAX_PATH_CHARS];
  BOOLEAN                          HasRootHashBlob;
  UINT8                            RootHashBlob[AC_APFS_ROOT_HASH_BLOB_SIZE];
  CHAR8                            SystemVersion[32];
} AC_BOOT_ENTRY;

typedef struct {
  UINTN         Count;
  AC_BOOT_ENTRY Entries[AC_MAX_BOOT_ENTRIES];
} AC_BOOT_ENTRY_LIST;

VOID AcUtf8ToUnicodeBuf (IN CONST CHAR8 *Src, OUT CHAR16 *Dst, IN UINTN DstChars);

EFI_STATUS
AcGetBaseDirectory (IN EFI_LOADED_IMAGE_PROTOCOL *LoadedImage, OUT CHAR16 *BaseDir, IN UINTN BaseDirChars);

EFI_STATUS
AcReadFileFromRoot (IN EFI_FILE_PROTOCOL *RootDir, IN CONST CHAR16 *FilePath, OUT VOID **Buffer, OUT UINTN *BufferSize);

EFI_STATUS
AcLoadConfiguration (IN EFI_HANDLE ImageHandle, IN CONST CHAR16 *BaseDir, OUT AC_GLOBAL_CONFIG *Config);

VOID AcLoadAndConnectDrivers (IN EFI_HANDLE ImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir,
                              IN CONST AC_GLOBAL_CONFIG *Config);

VOID AcScanBootEntries (OUT AC_BOOT_ENTRY_LIST *List);

VOID AcRunBootMenu (IN EFI_HANDLE ImageHandle, IN EFI_HANDLE DeviceHandle, IN CONST CHAR16 *BaseDir,
                    IN CONST AC_GLOBAL_CONFIG *Config, IN CONST AC_BOOT_ENTRY_LIST *List);

#endif // AC_MAIN_INTERNAL_H_
