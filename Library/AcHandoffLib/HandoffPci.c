/** @file
  UEFI PCIe controller enumeration for AcHandoffLib via EFI_PCI_IO_PROTOCOL.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>
#include <IndustryStandard/Acpi.h>
#include <Library/AcAdtLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/PciIo.h>

#define AC_PCI_STATUS_CAP_LIST 0x0010U
#define AC_PCI_CAP_ID_MSI      0x05U
#define AC_PCI_CAP_ID_MSIX     0x11U
#define AC_PCI_MAX_CAP_STEPS   48U

STATIC
VOID
ScanPciCapabilities (IN EFI_PCI_IO_PROTOCOL *PciIo, IN UINT8 StartOffset, OUT BOOLEAN *HasMsiOut,
                     OUT BOOLEAN *HasMsixOut)
{
  UINT8      CapPtr;
  UINT32     Step;
  UINT16     CapHdr;
  EFI_STATUS Status;

  *HasMsiOut  = FALSE;
  *HasMsixOut = FALSE;
  CapPtr      = StartOffset & 0xFCU;

  for (Step = 0U; (Step < AC_PCI_MAX_CAP_STEPS) && (CapPtr >= 0x40U); Step++) {
    UINT8 CapId;
    UINT8 NextPtr;

    CapHdr = 0U;
    Status = PciIo->Pci.Read (PciIo, EfiPciIoWidthUint16, CapPtr, 1U, &CapHdr);
    if (EFI_ERROR (Status)) {
      break;
    }

    CapId   = (UINT8)(CapHdr & 0xFFU);
    NextPtr = (UINT8)((CapHdr >> 8) & 0xFCU);

    if (CapId == AC_PCI_CAP_ID_MSI) {
      *HasMsiOut = TRUE;
    } else if (CapId == AC_PCI_CAP_ID_MSIX) {
      *HasMsixOut = TRUE;
    }

    if ((NextPtr == 0U) || (NextPtr == CapPtr)) {
      break;
    }

    CapPtr = NextPtr;
  }
}

/**
  Enumerate all live PCIe/PCI controllers exposed by UEFI firmware via
  EFI_PCI_IO_PROTOCOL and capture their BDF, IDs, class code, MSI/MSI-X
  capabilities, and firmware-assigned BARs.

  The caller owns *DevicesOut and must release it with FreePool() when non-NULL.
**/
EFI_STATUS
AcHandoffEnumeratePciDevices (OUT AC_ADT_PCI_DEVICE **DevicesOut, OUT UINT32 *CountOut)
{
  EFI_STATUS         Status;
  UINTN              HandleCount;
  EFI_HANDLE        *Handles;
  AC_ADT_PCI_DEVICE *Devices;
  UINT32             OutCount;
  UINTN              Idx;

  if ((DevicesOut == NULL) || (CountOut == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *DevicesOut = NULL;
  *CountOut   = 0U;

  HandleCount = 0U;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status) || (HandleCount == 0U) || (Handles == NULL)) {
    return EFI_SUCCESS;
  }

  Devices = (AC_ADT_PCI_DEVICE *)AllocateZeroPool (HandleCount * sizeof (AC_ADT_PCI_DEVICE));
  if (Devices == NULL) {
    FreePool (Handles);
    return EFI_OUT_OF_RESOURCES;
  }

  OutCount = 0U;
  for (Idx = 0U; Idx < HandleCount; Idx++) {
    EFI_PCI_IO_PROTOCOL *PciIo;
    UINTN                Seg;
    UINTN                Bus;
    UINTN                Dev;
    UINTN                Func;
    UINT32               Cfg[16];
    UINT16               VendorId;
    UINT16               DeviceId;
    UINT16               StatusReg;
    UINT8                HeaderType;
    UINT8                MaxBars;
    UINT8                BarIdx;
    AC_ADT_PCI_DEVICE   *Out;

    PciIo  = NULL;
    Status = gBS->HandleProtocol (Handles[Idx], &gEfiPciIoProtocolGuid, (VOID **)&PciIo);
    if (EFI_ERROR (Status) || (PciIo == NULL)) {
      continue;
    }

    Status = PciIo->GetLocation (PciIo, &Seg, &Bus, &Dev, &Func);
    if (EFI_ERROR (Status)) {
      continue;
    }

    ZeroMem (Cfg, sizeof (Cfg));
    Status = PciIo->Pci.Read (PciIo, EfiPciIoWidthUint32, 0U, 16U, Cfg);
    if (EFI_ERROR (Status)) {
      continue;
    }

    VendorId = (UINT16)(Cfg[0] & 0xFFFFU);
    DeviceId = (UINT16)((Cfg[0] >> 16) & 0xFFFFU);
    if ((VendorId == 0xFFFFU) || (VendorId == 0x0000U)) {
      continue;
    }

    StatusReg  = (UINT16)((Cfg[1] >> 16) & 0xFFFFU);
    HeaderType = (UINT8)((Cfg[3] >> 16) & 0x7FU);

    Out             = &Devices[OutCount];
    Out->Segment    = (UINT16)Seg;
    Out->Bus        = (UINT8)Bus;
    Out->Device     = (UINT8)Dev;
    Out->Function   = (UINT8)Func;
    Out->VendorId   = VendorId;
    Out->DeviceId   = DeviceId;
    Out->RevisionId = (UINT8)(Cfg[2] & 0xFFU);
    Out->ProgIf     = (UINT8)((Cfg[2] >> 8) & 0xFFU);
    Out->SubClass   = (UINT8)((Cfg[2] >> 16) & 0xFFU);
    Out->BaseClass  = (UINT8)((Cfg[2] >> 24) & 0xFFU);
    Out->HeaderType = HeaderType;

    if (HeaderType == 0x00U) {
      Out->SubsystemVendorId = (UINT16)(Cfg[11] & 0xFFFFU);
      Out->SubsystemId       = (UINT16)((Cfg[11] >> 16) & 0xFFFFU);
      Out->InterruptLine     = (UINT8)(Cfg[15] & 0xFFU);
      Out->InterruptPin      = (UINT8)((Cfg[15] >> 8) & 0xFFU);
      MaxBars                = 6U;
    } else if (HeaderType == 0x01U) {
      Out->InterruptLine = (UINT8)(Cfg[15] & 0xFFU);
      Out->InterruptPin  = (UINT8)((Cfg[15] >> 8) & 0xFFU);
      MaxBars            = 2U;
    } else {
      MaxBars = 0U;
    }

    if (((StatusReg & AC_PCI_STATUS_CAP_LIST) != 0U) && ((HeaderType == 0x00U) || (HeaderType == 0x01U))) {
      UINT8 CapPtr = (UINT8)(Cfg[13] & 0xFFU);

      ScanPciCapabilities (PciIo, CapPtr, &Out->HasMsi, &Out->HasMsix);
    }

    for (BarIdx = 0U; (BarIdx < MaxBars) && (Out->BarCount < AC_ADT_MAX_PCI_BARS); BarIdx++) {
      VOID                                    *Resources;
      CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *Desc;
      BOOLEAN                                  Is64Bit;

      Resources = NULL;
      Status    = PciIo->GetBarAttributes (PciIo, BarIdx, NULL, &Resources);
      if (EFI_ERROR (Status) || (Resources == NULL)) {
        continue;
      }

      Desc    = (CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *)Resources;
      Is64Bit = FALSE;

      if ((Desc->Desc == ACPI_ADDRESS_SPACE_DESCRIPTOR) && (Desc->AddrLen > 0ULL) &&
          ((Desc->ResType == ACPI_ADDRESS_SPACE_TYPE_MEM) || (Desc->ResType == ACPI_ADDRESS_SPACE_TYPE_IO))) {
        AC_ADT_PCI_BAR *Bar = &Out->Bars[Out->BarCount++];

        Bar->BarIndex    = BarIdx;
        Bar->BaseAddress = Desc->AddrRangeMin;
        Bar->Length      = Desc->AddrLen;
        Bar->Flags       = 0U;

        if (Desc->ResType == ACPI_ADDRESS_SPACE_TYPE_IO) {
          Bar->Flags |= AC_ADT_PCI_BAR_FLAG_IO;
        } else {
          if (Desc->AddrSpaceGranularity == 64ULL) {
            Bar->Flags |= AC_ADT_PCI_BAR_FLAG_64BIT;
            Is64Bit = TRUE;
          }

          if ((Desc->SpecificFlag & 0x06U) == 0x06U) {
            Bar->Flags |= AC_ADT_PCI_BAR_FLAG_PREFETCH;
          }
        }
      }

      FreePool (Resources);

      if (Is64Bit) {
        BarIdx++;
      }
    }

    OutCount++;
  }

  FreePool (Handles);

  if (OutCount == 0U) {
    FreePool (Devices);
    return EFI_SUCCESS;
  }

  *DevicesOut = Devices;
  *CountOut   = OutCount;
  return EFI_SUCCESS;
}
