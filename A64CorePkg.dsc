## @file
#  A64Core UEFI Bootloader Package Build Description.
#
#  Copyright (c) 2026, A64Core Contributors. All rights reserved.
#  SPDX-License-Identifier: BSD-3-Clause
##

[Defines]
  PLATFORM_NAME                  = A64CorePkg
  PLATFORM_GUID                  = A64C0002-7E2B-4F3A-9C1D-8B5E2A1F0002
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x0001001B
  OUTPUT_DIRECTORY               = Build/A64CorePkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE|NOOPT
  SKUID_IDENTIFIER               = DEFAULT

!include MdePkg/MdeLibs.dsc.inc

[LibraryClasses]
  AcAcpiLib|A64CorePkg/Library/AcAcpiLib/AcAcpiLib.inf
  AcAdtLib|A64CorePkg/Library/AcAdtLib/AcAdtLib.inf
  AcApfsLib|A64CorePkg/Library/AcApfsLib/AcApfsLib.inf
  AcConfigurationLib|A64CorePkg/Library/AcConfigurationLib/AcConfigurationLib.inf
  AcHandoffLib|A64CorePkg/Library/AcHandoffLib/AcHandoffLib.inf
  AcImg4Lib|A64CorePkg/Library/AcImg4Lib/AcImg4Lib.inf
  AcMachoLib|A64CorePkg/Library/AcMachoLib/AcMachoLib.inf
  AcMainLib|A64CorePkg/Library/AcMainLib/AcMainLib.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  UefiDriverEntryPoint|MdePkg/Library/UefiDriverEntryPoint/UefiDriverEntryPoint.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf

[Components]
  A64CorePkg/Application/A64Core/A64Core.inf
  A64CorePkg/Application/Bootstrap/Bootstrap.inf
  A64CorePkg/Library/AcAcpiLib/AcAcpiLib.inf
  A64CorePkg/Library/AcAdtLib/AcAdtLib.inf
  A64CorePkg/Library/AcApfsLib/AcApfsLib.inf
  A64CorePkg/Library/AcConfigurationLib/AcConfigurationLib.inf
  A64CorePkg/Library/AcHandoffLib/AcHandoffLib.inf
  A64CorePkg/Library/AcImg4Lib/AcImg4Lib.inf
  A64CorePkg/Library/AcMachoLib/AcMachoLib.inf
  A64CorePkg/Library/AcMainLib/AcMainLib.inf
  A64CorePkg/Platform/AcApfsDxe/AcApfsDxe.inf
