/** @file
  UEFI Driver Binding implementation for AcApfsDxe.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "AcApfsDxe.h"

#define APFS_NX_MAGIC_U32     0x4253584EU
#define APFS_NX_MAGIC_OFFSET  32U
#define APFS_PROBE_BLOCK_SIZE 4096U

/**
  Convert a raw 16-byte big-endian RFC4122 UUID (APFS disk format) to EFI_GUID.
**/
STATIC
VOID
AcApfsUuidBytesToGuid (IN CONST UINT8 Uuid[16], OUT EFI_GUID *Guid)
{
  Guid->Data1 = ((UINT32)Uuid[0] << 24) | ((UINT32)Uuid[1] << 16) | ((UINT32)Uuid[2] << 8) | (UINT32)Uuid[3];
  Guid->Data2 = (UINT16)(((UINT16)Uuid[4] << 8) | (UINT16)Uuid[5]);
  Guid->Data3 = (UINT16)(((UINT16)Uuid[6] << 8) | (UINT16)Uuid[7]);
  CopyMem (Guid->Data4, &Uuid[8], 8U);
}

/**
  Read arbitrary bytes from a BlockIo/DiskIo backing controller.
**/
STATIC
RETURN_STATUS
EFIAPI
AcApfsDxeReadBytes (IN VOID *Context, IN UINT64 ByteOffset, IN UINTN BufferSize, OUT VOID *Buffer)
{
  AC_APFS_DXE_CONTAINER *DxeContainer;
  EFI_STATUS             Status;
  UINT32                 MediaBlockSize;
  EFI_LBA                StartLba;
  EFI_LBA                EndLba;
  UINTN                  OffsetInFirstBlock;
  UINTN                  TotalBlocks;
  UINTN                  BounceSize;
  UINT8                 *Bounce;

  DxeContainer = (AC_APFS_DXE_CONTAINER *)Context;
  if ((DxeContainer == NULL) || (DxeContainer->BlockIo == NULL) || (Buffer == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (BufferSize == 0U) {
    return RETURN_SUCCESS;
  }

  if (DxeContainer->DiskIo != NULL) {
    Status = DxeContainer->DiskIo->ReadDisk (DxeContainer->DiskIo, DxeContainer->BlockIo->Media->MediaId, ByteOffset,
                                             BufferSize, Buffer);
    return (RETURN_STATUS)Status;
  }

  MediaBlockSize = DxeContainer->BlockIo->Media->BlockSize;
  if (MediaBlockSize == 0U) {
    return RETURN_DEVICE_ERROR;
  }

  StartLba           = ByteOffset / MediaBlockSize;
  OffsetInFirstBlock = (UINTN)(ByteOffset % MediaBlockSize);
  EndLba             = (ByteOffset + (UINT64)BufferSize - 1ULL) / MediaBlockSize;
  TotalBlocks        = (UINTN)(EndLba - StartLba + 1ULL);
  BounceSize         = TotalBlocks * MediaBlockSize;

  if ((OffsetInFirstBlock == 0U) && (BounceSize == BufferSize)) {
    Status = DxeContainer->BlockIo->ReadBlocks (DxeContainer->BlockIo, DxeContainer->BlockIo->Media->MediaId, StartLba,
                                                BufferSize, Buffer);
    return (RETURN_STATUS)Status;
  }

  Bounce = AllocatePool (BounceSize);
  if (Bounce == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  Status = DxeContainer->BlockIo->ReadBlocks (DxeContainer->BlockIo, DxeContainer->BlockIo->Media->MediaId, StartLba,
                                              BounceSize, Bounce);
  if (!EFI_ERROR (Status)) {
    CopyMem (Buffer, Bounce + OffsetInFirstBlock, BufferSize);
  }

  FreePool (Bounce);
  return (RETURN_STATUS)Status;
}

STATIC
VOID *EFIAPI
AcApfsDxeAllocPool (IN VOID *Context, IN UINTN AllocationSize)
{
  (VOID) Context;
  return AllocatePool (AllocationSize);
}

STATIC
VOID EFIAPI
AcApfsDxeFreePool (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    FreePool (Buffer);
  }
}

/**
  Build a unique child DevicePath for an APFS volume under the parent partition.
**/
STATIC
EFI_DEVICE_PATH_PROTOCOL *
AcApfsBuildChildDevicePath (IN EFI_DEVICE_PATH_PROTOCOL *ParentPath, IN CONST UINT8 VolumeUuid[16])
{
  AC_APFS_VOLUME_DEVICE_PATH Node;

  if (ParentPath == NULL) {
    return NULL;
  }

  Node.Header.Header.Type    = MEDIA_DEVICE_PATH;
  Node.Header.Header.SubType = MEDIA_VENDOR_DP;
  SetDevicePathNodeLength (&Node.Header.Header, sizeof (Node));
  CopyGuid (&Node.Header.Guid, &gAcApfsVolumeInfoProtocolGuid);
  CopyMem (Node.VolumeUuid, VolumeUuid, sizeof (Node.VolumeUuid));

  return AppendDevicePathNode (ParentPath, &Node.Header.Header);
}

/**
  Tear down a single mounted child volume handle.
**/
STATIC
VOID
AcApfsDestroyChildVolume (IN AC_APFS_DXE_CONTAINER *DxeContainer, IN AC_APFS_DXE_VOLUME *DxeVol)
{
  if (DxeVol == NULL) {
    return;
  }

  if (DxeVol->ChildHandle != NULL) {
    gBS->CloseProtocol (DxeContainer->ControllerHandle, &gEfiDiskIoProtocolGuid, DxeContainer->DriverBindingHandle,
                        DxeVol->ChildHandle);

    gBS->UninstallMultipleProtocolInterfaces (DxeVol->ChildHandle, &gEfiDevicePathProtocolGuid, DxeVol->DevicePath,
                                              &gEfiSimpleFileSystemProtocolGuid, &DxeVol->SimpleFs,
                                              &gAcApfsVolumeInfoProtocolGuid, &DxeVol->VolumeInfo, NULL);
  }

  if (DxeVol->Volume != NULL) {
    AcApfsCloseVolume (DxeVol->Volume);
  }

  if (DxeVol->DevicePath != NULL) {
    FreePool (DxeVol->DevicePath);
  }

  FreePool (DxeVol);
}

/**
  Test whether ControllerHandle carries an APFS container superblock.
**/
STATIC
EFI_STATUS
EFIAPI
AcApfsDriverBindingSupported (IN EFI_DRIVER_BINDING_PROTOCOL *This, IN EFI_HANDLE ControllerHandle,
                              IN EFI_DEVICE_PATH_PROTOCOL *RemainingDevicePath OPTIONAL)
{
  EFI_STATUS             Status;
  EFI_BLOCK_IO_PROTOCOL *BlockIo;
  EFI_DISK_IO_PROTOCOL  *DiskIo;
  UINT8                 *ProbeBuf;
  UINT32                 ReadSize;
  UINT32                 Magic;

  (VOID) RemainingDevicePath;

  Status = gBS->OpenProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, (VOID **)&DiskIo, This->DriverBindingHandle,
                              ControllerHandle, EFI_OPEN_PROTOCOL_BY_DRIVER);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->OpenProtocol (ControllerHandle, &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo, This->DriverBindingHandle,
                              ControllerHandle, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (Status) || (BlockIo->Media == NULL) || !BlockIo->Media->MediaPresent ||
      (BlockIo->Media->BlockSize == 0U)) {
    gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);
    return EFI_UNSUPPORTED;
  }

  ReadSize = APFS_PROBE_BLOCK_SIZE;
  ProbeBuf = AllocatePool (ReadSize);
  if (ProbeBuf == NULL) {
    gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = DiskIo->ReadDisk (DiskIo, BlockIo->Media->MediaId, 0ULL, ReadSize, ProbeBuf);

  Magic = 0U;
  if (!EFI_ERROR (Status)) {
    CopyMem (&Magic, ProbeBuf + APFS_NX_MAGIC_OFFSET, sizeof (Magic));
  }

  FreePool (ProbeBuf);

  gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);

  if (EFI_ERROR (Status) || (Magic != APFS_NX_MAGIC_U32)) {
    return EFI_UNSUPPORTED;
  }

  return EFI_SUCCESS;
}

/**
  Bind to an APFS container controller and mount all discovered APFS volumes.
**/
STATIC
EFI_STATUS
EFIAPI
AcApfsDriverBindingStart (IN EFI_DRIVER_BINDING_PROTOCOL *This, IN EFI_HANDLE ControllerHandle,
                          IN EFI_DEVICE_PATH_PROTOCOL *RemainingDevicePath OPTIONAL)
{
  EFI_STATUS                Status;
  RETURN_STATUS             ApfsStatus;
  EFI_BLOCK_IO_PROTOCOL    *BlockIo;
  EFI_DISK_IO_PROTOCOL     *DiskIo;
  EFI_DEVICE_PATH_PROTOCOL *ParentPath;
  AC_APFS_DXE_CONTAINER    *DxeContainer;
  AC_APFS_IO_OPS            IoOps;
  UINT32                    BlockSize;
  UINT64                    BlockCount;
  UINT8                     ContainerUuid[16];
  UINT32                    VolumeCount;
  UINT32                    Index;
  AC_APFS_VOLUME           *ApfsVol;
  AC_APFS_VOLUME_INFO       VolInfo;
  AC_APFS_DXE_VOLUME       *DxeVol;
  EFI_DISK_IO_PROTOCOL     *ChildDiskIo;

  (VOID) RemainingDevicePath;

  Status = gBS->OpenProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, (VOID **)&DiskIo, This->DriverBindingHandle,
                              ControllerHandle, EFI_OPEN_PROTOCOL_BY_DRIVER);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->OpenProtocol (ControllerHandle, &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo, This->DriverBindingHandle,
                              ControllerHandle, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (Status)) {
    gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);
    return Status;
  }

  ParentPath = NULL;
  Status     = gBS->OpenProtocol (ControllerHandle, &gEfiDevicePathProtocolGuid, (VOID **)&ParentPath,
                                  This->DriverBindingHandle, ControllerHandle, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (Status)) {
    ParentPath = NULL;
  }

  DxeContainer = AllocateZeroPool (sizeof (AC_APFS_DXE_CONTAINER));
  if (DxeContainer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto FailClose;
  }

  DxeContainer->Signature           = AC_APFS_CONTAINER_SIGNATURE;
  DxeContainer->ControllerHandle    = ControllerHandle;
  DxeContainer->DriverBindingHandle = This->DriverBindingHandle;
  DxeContainer->BlockIo             = BlockIo;
  DxeContainer->DiskIo              = DiskIo;

  IoOps.Context      = DxeContainer;
  IoOps.ReadBytes    = AcApfsDxeReadBytes;
  IoOps.AllocatePool = AcApfsDxeAllocPool;
  IoOps.FreePool     = AcApfsDxeFreePool;

  ApfsStatus = AcApfsOpenContainer (&IoOps, &DxeContainer->Container);
  if (RETURN_ERROR (ApfsStatus)) {
    Status = (EFI_STATUS)ApfsStatus;
    goto FailContainer;
  }

  BlockSize   = 0U;
  BlockCount  = 0ULL;
  VolumeCount = 0U;
  ZeroMem (ContainerUuid, sizeof (ContainerUuid));

  AcApfsGetContainerInfo (DxeContainer->Container, &BlockSize, &BlockCount, ContainerUuid, &VolumeCount);

  if (VolumeCount > 0U) {
    DxeContainer->Volumes = AllocateZeroPool (VolumeCount * sizeof (AC_APFS_DXE_VOLUME *));
    if (DxeContainer->Volumes == NULL) {
      Status = EFI_OUT_OF_RESOURCES;
      goto FailContainer;
    }
  }

  for (Index = 0; Index < VolumeCount; Index++) {
    ApfsVol    = NULL;
    ApfsStatus = AcApfsOpenVolume (DxeContainer->Container, Index, &ApfsVol);
    if (RETURN_ERROR (ApfsStatus)) {
      continue;
    }

    ZeroMem (&VolInfo, sizeof (VolInfo));
    AcApfsQueryVolumeInfo (ApfsVol, &VolInfo);

    DxeVol = AllocateZeroPool (sizeof (AC_APFS_DXE_VOLUME));
    if (DxeVol == NULL) {
      AcApfsCloseVolume (ApfsVol);
      continue;
    }

    DxeVol->Signature           = AC_APFS_VOLUME_SIGNATURE;
    DxeVol->Parent              = DxeContainer;
    DxeVol->Volume              = ApfsVol;
    DxeVol->ContainerBlockSize  = BlockSize;
    DxeVol->ContainerBlockCount = BlockCount;
    DxeVol->SimpleFs.Revision   = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_REVISION;
    DxeVol->SimpleFs.OpenVolume = AcApfsSimpleFsOpenVolume;

    DxeVol->VolumeInfo.Revision    = AC_APFS_VOLUME_INFO_PROTOCOL_REVISION;
    DxeVol->VolumeInfo.Role        = VolInfo.Role;
    DxeVol->VolumeInfo.VolumeIndex = VolInfo.Index;
    AcApfsUuidBytesToGuid (ContainerUuid, &DxeVol->VolumeInfo.ContainerUuid);
    AcApfsUuidBytesToGuid (VolInfo.VolumeUuid, &DxeVol->VolumeInfo.VolumeUuid);
    AcApfsUuidBytesToGuid (VolInfo.VolumeGroupUuid, &DxeVol->VolumeInfo.VolumeGroupUuid);
    CopyMem (DxeVol->VolumeInfo.VolumeName, VolInfo.VolumeName, sizeof (DxeVol->VolumeInfo.VolumeName));
    DxeVol->VolumeInfo.HasRootHashBlob = VolInfo.HasRootHashBlob;
    if (VolInfo.HasRootHashBlob) {
      CopyMem (DxeVol->VolumeInfo.RootHashBlob, VolInfo.RootHashBlob, sizeof (DxeVol->VolumeInfo.RootHashBlob));
    }
    AcApfsUtf8ToUnicode (VolInfo.VolumeName, DxeVol->VolumeLabel, AC_APFS_MAX_VOLNAME_SIZE);

    if (ParentPath != NULL) {
      DxeVol->DevicePath = AcApfsBuildChildDevicePath (ParentPath, VolInfo.VolumeUuid);
    }

    Status = gBS->InstallMultipleProtocolInterfaces (
      &DxeVol->ChildHandle, &gEfiDevicePathProtocolGuid, DxeVol->DevicePath, &gEfiSimpleFileSystemProtocolGuid,
      &DxeVol->SimpleFs, &gAcApfsVolumeInfoProtocolGuid, &DxeVol->VolumeInfo, NULL);
    if (EFI_ERROR (Status)) {
      AcApfsDestroyChildVolume (DxeContainer, DxeVol);
      continue;
    }

    Status = gBS->OpenProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, (VOID **)&ChildDiskIo,
                                This->DriverBindingHandle, DxeVol->ChildHandle, EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER);
    if (EFI_ERROR (Status)) {
      AcApfsDestroyChildVolume (DxeContainer, DxeVol);
      continue;
    }

    DxeContainer->Volumes[DxeContainer->VolumeCount++] = DxeVol;
  }

  Status = gBS->InstallProtocolInterface (&ControllerHandle, &gEfiCallerIdGuid, EFI_NATIVE_INTERFACE, DxeContainer);
  if (EFI_ERROR (Status)) {
    goto FailVolumes;
  }

  return EFI_SUCCESS;

FailVolumes:
  for (Index = 0; Index < DxeContainer->VolumeCount; Index++) {
    AcApfsDestroyChildVolume (DxeContainer, DxeContainer->Volumes[Index]);
  }

FailContainer:
  if (DxeContainer->Volumes != NULL) {
    FreePool (DxeContainer->Volumes);
  }

  if (DxeContainer->Container != NULL) {
    AcApfsCloseContainer (DxeContainer->Container);
  }

  FreePool (DxeContainer);

FailClose:
  gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);
  return Status;
}

/**
  Stop managing an APFS container controller and unmount its child volumes.
**/
STATIC
EFI_STATUS
EFIAPI
AcApfsDriverBindingStop (IN EFI_DRIVER_BINDING_PROTOCOL *This, IN EFI_HANDLE ControllerHandle,
                         IN UINTN NumberOfChildren, IN EFI_HANDLE *ChildHandleBuffer OPTIONAL)
{
  EFI_STATUS             Status;
  AC_APFS_DXE_CONTAINER *DxeContainer;
  UINT32                 Index;
  UINTN                  ChildIdx;

  Status = gBS->OpenProtocol (ControllerHandle, &gEfiCallerIdGuid, (VOID **)&DxeContainer, This->DriverBindingHandle,
                              ControllerHandle, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (Status) || (DxeContainer == NULL) || (DxeContainer->Signature != AC_APFS_CONTAINER_SIGNATURE)) {
    return EFI_DEVICE_ERROR;
  }

  if (NumberOfChildren > 0U) {
    for (ChildIdx = 0; ChildIdx < NumberOfChildren; ChildIdx++) {
      for (Index = 0; Index < DxeContainer->VolumeCount; Index++) {
        if ((DxeContainer->Volumes[Index] != NULL) &&
            (DxeContainer->Volumes[Index]->ChildHandle == ChildHandleBuffer[ChildIdx])) {
          AcApfsDestroyChildVolume (DxeContainer, DxeContainer->Volumes[Index]);
          DxeContainer->Volumes[Index] = NULL;
          break;
        }
      }
    }

    return EFI_SUCCESS;
  }

  for (Index = 0; Index < DxeContainer->VolumeCount; Index++) {
    if (DxeContainer->Volumes[Index] != NULL) {
      AcApfsDestroyChildVolume (DxeContainer, DxeContainer->Volumes[Index]);
      DxeContainer->Volumes[Index] = NULL;
    }
  }

  gBS->UninstallProtocolInterface (ControllerHandle, &gEfiCallerIdGuid, DxeContainer);

  gBS->CloseProtocol (ControllerHandle, &gEfiDiskIoProtocolGuid, This->DriverBindingHandle, ControllerHandle);

  if (DxeContainer->Volumes != NULL) {
    FreePool (DxeContainer->Volumes);
  }

  if (DxeContainer->Container != NULL) {
    AcApfsCloseContainer (DxeContainer->Container);
  }

  FreePool (DxeContainer);
  return EFI_SUCCESS;
}

STATIC EFI_DRIVER_BINDING_PROTOCOL mAcApfsDriverBinding = {
  AcApfsDriverBindingSupported, AcApfsDriverBindingStart, AcApfsDriverBindingStop, 0x10, NULL, NULL};

/**
  Entry point for AcApfsDxe UEFI Driver.
**/
EFI_STATUS
EFIAPI
AcApfsDxeEntryPoint (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  return EfiLibInstallDriverBinding (ImageHandle, SystemTable, &mAcApfsDriverBinding, ImageHandle);
}
