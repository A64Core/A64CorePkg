/** @file
  UEFI boot pipeline orchestration for AcHandoffLib (Direct EL2 handoff).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>
#include <Guid/Acpi.h>
#include <Library/AcAcpiLib.h>
#include <Library/AcAdtLib.h>
#include <Library/AcHandoffLib.h>
#include <Library/AcImg4Lib.h>
#include <Library/AcMachoLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/GraphicsOutput.h>

extern UINT64 EFIAPI AcHandoffReadCurrentEl (VOID);

extern UINT64 EFIAPI AcHandoffReadCntFrq (VOID);

extern UINT64 EFIAPI AcHandoffReadCntVct (VOID);

extern UINT64 EFIAPI AcHandoffReadMpidr (VOID);

extern VOID EFIAPI AcHandoffDirectJump (IN UINT64 EntryPhys, IN UINT64 Arg0, IN UINT64 CleanStart1, IN UINT64 CleanLen1,
                                        IN UINT64 CleanStart2, IN UINT64 CleanLen2);

extern VOID EFIAPI AcHandoffCleanDcacheRange (IN UINT64 Start, IN UINT64 Length);

extern VOID EFIAPI AcHandoffInvalidateDcacheRange (IN UINT64 Start, IN UINT64 Length);

extern VOID EFIAPI AcHandoffFlushIcacheRange (IN UINT64 Start, IN UINT64 Length);

extern UINT64 EFIAPI AcHandoffSlbounceSmc (IN UINT64 SmcId, IN UINT64 Arg1, IN UINT64 Arg2, IN UINT64 Arg3);

extern VOID EFIAPI AcHandoffSlbounceEnterLaunch (IN UINT64 PrivateStackTop, IN VOID *TargetFn, IN VOID *CtxArg);

extern UINT8 AcHandoffSlbounceTbEntry[];
extern UINT8 AcHandoffSlbounceTbEntryEnd[];

EFI_STATUS
AcHandoffEnumeratePciDevices (OUT AC_ADT_PCI_DEVICE **DevicesOut, OUT UINT32 *CountOut);

#define AC_SL_PRIVATE_STACK_PAGES  4U
#define AC_HANDOFF_BOOT_SCRATCH_SZ (32ULL * 1024ULL * 1024ULL)

typedef struct {
  AC_SL_PE_INFO        PeInfo;
  EFI_PHYSICAL_ADDRESS TcbPePhys;
  UINTN                TcbPePages;
  EFI_PHYSICAL_ADDRESS ControlPhys;
  UINTN                ControlPages;
  EFI_PHYSICAL_ADDRESS BootParamsPhys;
  UINTN                BootParamsPages;
  EFI_PHYSICAL_ADDRESS TbRegionPhys;
  UINTN                TbRegionPages;
  EFI_PHYSICAL_ADDRESS PrivateStackPhys;
  UINTN                PrivateStackPages;
  AC_SL_SMC_PARAMS    *SmcParams;
  AC_SL_TZ_DATA       *TzData;
  UINT64               TzDataPhys;
  UINT64               TzDataSize;
  UINT64               KernelCleanStart;
  UINT64               KernelCleanSize;
  UINT64               MonCleanStart;
  UINT64               MonCleanSize;
} AC_SLBOUNCE_UEFI_CTX;

STATIC
UINT64
SlbounceIssueSmc (IN AC_SL_SMC_PARAMS *SmcParams, IN AC_SL_CMD Cmd, IN UINT64 PePhys, IN UINT64 PeSize,
                  IN UINT64 ArgPhys, IN UINT64 ArgSize)
{
  /*
   * Some firmware versions zero the SMC parameter page after each call,
   * so repopulate every field and flush the 4 KiB page before issuing SMC.
   */
  ZeroMem (SmcParams, sizeof (AC_SL_SMC_PARAMS));
  SmcParams->A       = 1U;
  SmcParams->B       = 0U;
  SmcParams->Version = AC_SL_SMC_VERSION;
  SmcParams->Num     = (UINT32)Cmd;
  SmcParams->PeData  = PePhys;
  SmcParams->PeSize  = PeSize;
  SmcParams->ArgData = ArgPhys;
  SmcParams->ArgSize = ArgSize;

  AcHandoffCleanDcacheRange ((UINT64)(UINTN)SmcParams, 0x1000ULL);
  return AcHandoffSlbounceSmc ((UINT64)AC_SL_SMC_ID, (UINT64)(UINTN)SmcParams, (UINT64)Cmd, 0ULL);
}

STATIC
BOOLEAN
QueryGopVideo (OUT AC_XNU_BOOT_VIDEO *VideoOut);

STATIC
BOOLEAN
ResolveBootVideo (IN CONST AC_HANDOFF_UEFI_PARAMS *Params, OUT AC_XNU_BOOT_VIDEO *VideoOut)
{
  BOOLEAN HasVideo;
  UINT32  RotCode;
  UINT32  ScaleMinus1;

  ZeroMem (VideoOut, sizeof (AC_XNU_BOOT_VIDEO));
  HasVideo = FALSE;

  if ((Params != NULL) && Params->VideoOverride && (Params->VideoOverrideInfo.BaseAddr != 0ULL) &&
      (Params->VideoOverrideInfo.Width != 0ULL) && (Params->VideoOverrideInfo.Height != 0ULL)) {
    CopyMem (VideoOut, &Params->VideoOverrideInfo, sizeof (AC_XNU_BOOT_VIDEO));
    if (VideoOut->RowBytes == 0ULL) {
      VideoOut->RowBytes = VideoOut->Width * 4ULL;
    }

    HasVideo = TRUE;
  } else {
    HasVideo = QueryGopVideo (VideoOut);
    if (!HasVideo && (Params != NULL) && (Params->VideoOverrideInfo.BaseAddr != 0ULL) &&
        (Params->VideoOverrideInfo.Width != 0ULL) && (Params->VideoOverrideInfo.Height != 0ULL)) {
      CopyMem (VideoOut, &Params->VideoOverrideInfo, sizeof (AC_XNU_BOOT_VIDEO));
      if (VideoOut->RowBytes == 0ULL) {
        VideoOut->RowBytes = VideoOut->Width * 4ULL;
      }

      HasVideo = TRUE;
    }
  }

  if (!HasVideo) {
    return FALSE;
  }

  /*
   * On ARM64 XNU, PE_create_console selects kPETextScreen when v_display == 0
   * and kPEGraphicsMode when v_display != 0.
   */
  if ((Params != NULL) && (Params->CommandLine != NULL) && (AsciiStrStr (Params->CommandLine, "-v") != NULL)) {
    VideoOut->Display = 0ULL;
  } else {
    VideoOut->Display = 1ULL;
  }

  RotCode         = (Params != NULL) ? ((Params->VideoRotation / 90U) & 3U) : 0U;
  ScaleMinus1     = ((Params != NULL) && (Params->VideoScale > 1U)) ? ((Params->VideoScale - 1U) & 0xFFU) : 0U;
  VideoOut->Depth = 32ULL | ((UINT64)RotCode << 8) | ((UINT64)ScaleMinus1 << 16);
  return TRUE;
}

STATIC
VOID
SlbounceFreeContext (IN OUT AC_SLBOUNCE_UEFI_CTX *Ctx)
{
  if (Ctx == NULL) {
    return;
  }

  if (Ctx->PrivateStackPhys != 0ULL) {
    gBS->FreePages (Ctx->PrivateStackPhys, Ctx->PrivateStackPages);
    Ctx->PrivateStackPhys = 0ULL;
  }

  if (Ctx->TbRegionPhys != 0ULL) {
    gBS->FreePages (Ctx->TbRegionPhys, Ctx->TbRegionPages);
    Ctx->TbRegionPhys = 0ULL;
  }

  if (Ctx->BootParamsPhys != 0ULL) {
    gBS->FreePages (Ctx->BootParamsPhys, Ctx->BootParamsPages);
    Ctx->BootParamsPhys = 0ULL;
  }

  if (Ctx->ControlPhys != 0ULL) {
    gBS->FreePages (Ctx->ControlPhys, Ctx->ControlPages);
    Ctx->ControlPhys = 0ULL;
  }

  if (Ctx->TcbPePhys != 0ULL) {
    gBS->FreePages (Ctx->TcbPePhys, Ctx->TcbPePages);
    Ctx->TcbPePhys = 0ULL;
  }
}

STATIC
RETURN_STATUS
SlbouncePrepareContext (IN CONST VOID *TcbRaw, IN UINTN TcbRawSize, IN UINT64 JumpEntry, IN UINT64 JumpArg0,
                        OUT AC_SLBOUNCE_UEFI_CTX *Ctx)
{
  RETURN_STATUS Status;
  EFI_STATUS    EfiStatus;
  UINTN         TbCodeSize;

  ZeroMem (Ctx, sizeof (AC_SLBOUNCE_UEFI_CTX));

  if ((TcbRaw == NULL) || (TcbRawSize == 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  Status = AcHandoffSlbounceInspectPe (TcbRaw, TcbRawSize, &Ctx->PeInfo);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  TbCodeSize = (UINTN)(AcHandoffSlbounceTbEntryEnd - AcHandoffSlbounceTbEntry);
  if ((TbCodeSize == 0U) || (TbCodeSize > 0x1000U)) {
    return RETURN_INVALID_PARAMETER;
  }

  Ctx->TcbPePages = (UINTN)Ctx->PeInfo.ImagePages;
  EfiStatus       = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, Ctx->TcbPePages, &Ctx->TcbPePhys);
  if (EFI_ERROR (EfiStatus)) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Fail;
  }

  Status = AcHandoffSlbounceLoadPe (TcbRaw, TcbRawSize, &Ctx->PeInfo, (VOID *)(UINTN)Ctx->TcbPePhys,
                                    Ctx->TcbPePages * 0x1000U);
  if (RETURN_ERROR (Status)) {
    goto Fail;
  }

  Ctx->ControlPages = (UINTN)Ctx->PeInfo.ControlPages;
  EfiStatus         = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, Ctx->ControlPages, &Ctx->ControlPhys);
  if (EFI_ERROR (EfiStatus)) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Fail;
  }

  Ctx->BootParamsPages = (UINTN)(AC_SL_BOOT_PARAMS_SZ / 0x1000U);
  EfiStatus = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, Ctx->BootParamsPages, &Ctx->BootParamsPhys);
  if (EFI_ERROR (EfiStatus)) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Fail;
  }

  Ctx->TbRegionPages = (UINTN)(AC_SL_TB_REGION_SIZE / 0x1000U);
  EfiStatus          = gBS->AllocatePages (AllocateAnyPages, EfiLoaderCode, Ctx->TbRegionPages, &Ctx->TbRegionPhys);
  if (EFI_ERROR (EfiStatus)) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Fail;
  }

  Ctx->PrivateStackPages = (UINTN)AC_SL_PRIVATE_STACK_PAGES;
  EfiStatus = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, Ctx->PrivateStackPages, &Ctx->PrivateStackPhys);
  if (EFI_ERROR (EfiStatus)) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Fail;
  }

  ZeroMem ((VOID *)(UINTN)Ctx->PrivateStackPhys, Ctx->PrivateStackPages * 0x1000U);

  ZeroMem ((VOID *)(UINTN)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE);
  CopyMem ((VOID *)(UINTN)Ctx->TbRegionPhys, AcHandoffSlbounceTbEntry, TbCodeSize);

  {
    AC_SL_TB_DATA *TbPayload = (AC_SL_TB_DATA *)(UINTN)(Ctx->TbRegionPhys + 0x1000ULL);

    TbPayload->JumpEntry = JumpEntry;
    TbPayload->JumpArg0  = JumpArg0;
  }

  AcHandoffCleanDcacheRange ((UINT64)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE);
  AcHandoffFlushIcacheRange ((UINT64)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE);

  Status = AcHandoffSlbouncePopulateControl (
    TcbRaw, TcbRawSize, &Ctx->PeInfo, (VOID *)(UINTN)Ctx->ControlPhys, (UINT64)Ctx->ControlPhys,
    Ctx->ControlPages * 0x1000U, (VOID *)(UINTN)Ctx->BootParamsPhys, (UINT64)Ctx->BootParamsPhys, AC_SL_BOOT_PARAMS_SZ,
    (UINT64)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE, (UINT64)Ctx->TbRegionPhys + 0x1000ULL, 0ULL, &Ctx->SmcParams,
    &Ctx->TzData);
  if (RETURN_ERROR (Status)) {
    goto Fail;
  }

  /*
   * Cache TZ data physical address and size before SL_CMD_AUTH: once authenticated,
   * EL2/TZ unmaps TzData and TcbPe from EL1 Stage-2, so dereferencing Ctx->TzData
   * after SL_CMD_AUTH would trigger a Stage-2 Data Abort.
   */
  Ctx->TzDataPhys = Ctx->TzData->ThisPhys;
  Ctx->TzDataSize = Ctx->TzData->ThisSize;

  return RETURN_SUCCESS;

Fail:
  SlbounceFreeContext (Ctx);
  return Status;
}

VOID EFIAPI
AcHandoffSlbounceEl1Fault (IN UINT64 Vec, IN UINT64 Esr, IN UINT64 Elr, IN UINT64 Far)
{
  (VOID) Vec;
  (VOID) Esr;
  (VOID) Elr;
  (VOID) Far;

  for (;;) {
    __asm__ volatile ("wfe");
  }
}

STATIC
VOID EFIAPI
SlbounceExecuteLaunch (IN VOID *Arg)
{
  AC_SLBOUNCE_UEFI_CTX *Ctx;
  UINT64                TcbPePhys;
  UINT64                TcbPeSize;
  UINT64                TzDataPhys;
  UINT64                TzDataSize;
  UINT64                SmcRet;

  Ctx        = (AC_SLBOUNCE_UEFI_CTX *)Arg;
  TcbPePhys  = (UINT64)Ctx->TcbPePhys;
  TcbPeSize  = (UINT64)Ctx->TcbPePages * 0x1000ULL;
  TzDataPhys = Ctx->TzDataPhys;
  TzDataSize = Ctx->TzDataSize;

  if ((Ctx->KernelCleanStart != 0ULL) && (Ctx->KernelCleanSize > 0ULL)) {
    AcHandoffCleanDcacheRange (Ctx->KernelCleanStart, Ctx->KernelCleanSize);
  }

  if ((Ctx->MonCleanStart != 0ULL) && (Ctx->MonCleanSize > 0ULL)) {
    AcHandoffCleanDcacheRange (Ctx->MonCleanStart, Ctx->MonCleanSize);
    AcHandoffFlushIcacheRange (Ctx->MonCleanStart, Ctx->MonCleanSize);
  }

  AcHandoffCleanDcacheRange (TcbPePhys, TcbPeSize);
  AcHandoffCleanDcacheRange ((UINT64)Ctx->ControlPhys, (UINT64)Ctx->ControlPages * 0x1000ULL);
  AcHandoffCleanDcacheRange ((UINT64)Ctx->BootParamsPhys, AC_SL_BOOT_PARAMS_SZ);
  AcHandoffCleanDcacheRange ((UINT64)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE);
  AcHandoffFlushIcacheRange ((UINT64)Ctx->TbRegionPhys, AC_SL_TB_REGION_SIZE);
  AcHandoffCleanDcacheRange ((UINT64)Ctx->PrivateStackPhys, (UINT64)Ctx->PrivateStackPages * 0x1000ULL);

  SmcRet = SlbounceIssueSmc (Ctx->SmcParams, AcSlCmdAuth, TcbPePhys, TcbPeSize, TzDataPhys, TzDataSize);
  if (SmcRet != 0ULL) {
    for (;;) {
      __asm__ volatile ("wfe");
    }
  }

  AcHandoffInvalidateDcacheRange ((UINT64)(UINTN)Ctx->SmcParams, 0x1000ULL);
  (VOID) SlbounceIssueSmc (Ctx->SmcParams, AcSlCmdLaunch, TcbPePhys, TcbPeSize, TzDataPhys, TzDataSize);
  for (;;) {
    __asm__ volatile ("wfe");
  }
}

STATIC
VOID
SlbounceDispatchOnPrivateStack (IN CONST AC_SLBOUNCE_UEFI_CTX *Ctx)
{
  AC_SLBOUNCE_UEFI_CTX *PrivateCtx;
  UINT64                StackTop;

  PrivateCtx = (AC_SLBOUNCE_UEFI_CTX *)(UINTN)Ctx->PrivateStackPhys;
  CopyMem (PrivateCtx, Ctx, sizeof (AC_SLBOUNCE_UEFI_CTX));
  StackTop = (UINT64)Ctx->PrivateStackPhys + ((UINT64)Ctx->PrivateStackPages * 0x1000ULL);

  AcHandoffCleanDcacheRange ((UINT64)Ctx->PrivateStackPhys, (UINT64)Ctx->PrivateStackPages * 0x1000ULL);
  __asm__ volatile ("msr daifset, #0x2" ::: "memory");
  AcHandoffSlbounceEnterLaunch (StackTop, (VOID *)(UINTN)SlbounceExecuteLaunch, PrivateCtx);
}

STATIC
VOID *EFIAPI
UefiLibAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  return AllocatePool (Size);
}

STATIC VOID EFIAPI
UefiLibFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    FreePool (Buffer);
  }
}

/**
  Allocate a contiguous physical memory block aligned to AlignBytes (power of 2 >= 4 KiB).
**/
STATIC
EFI_STATUS
AllocateAlignedPhysicalTyped (IN EFI_MEMORY_TYPE MemType, IN UINT64 SizeBytes, IN UINT64 AlignBytes,
                              OUT EFI_PHYSICAL_ADDRESS *RawAddrOut, OUT UINTN *RawPagesOut, OUT UINT64 *AlignedAddrOut)
{
  UINTN                Pages;
  EFI_PHYSICAL_ADDRESS RawAddr;
  EFI_STATUS           Status;

  Pages   = (UINTN)EFI_SIZE_TO_PAGES (SizeBytes + AlignBytes);
  RawAddr = 0ULL;
  Status  = gBS->AllocatePages (AllocateAnyPages, MemType, Pages, &RawAddr);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  *RawAddrOut     = RawAddr;
  *RawPagesOut    = Pages;
  *AlignedAddrOut = ((UINT64)RawAddr + (AlignBytes - 1ULL)) & ~(AlignBytes - 1ULL);
  return EFI_SUCCESS;
}

/**
  Ensure XNU's [RegionBase, RegionBase + *MemSizeInOut) DRAM span never overlaps a
  persistent EL2 Monitor, virtual MMIO, or SecureLaunch allocation.
**/
STATIC
VOID
ClampDramBelowBuffer (IN UINT64 RegionBase, IN UINT64 MinBytes, IN OUT UINT64 *MemSizeInOut, IN UINT64 BufStart,
                      IN UINT64 BufSize)
{
  UINT64 RegionEnd;
  UINT64 Clamped;

  if ((MemSizeInOut == NULL) || (BufStart == 0ULL) || (BufSize == 0ULL)) {
    return;
  }

  RegionEnd = RegionBase + *MemSizeInOut;
  if ((BufStart < RegionBase) || (BufStart >= RegionEnd)) {
    return;
  }

  Clamped = (BufStart - RegionBase) & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
  if ((Clamped >= MinBytes) && (Clamped < *MemSizeInOut)) {
    *MemSizeInOut = Clamped;
  }
}

STATIC
EFI_STATUS
AllocateAlignedPhysical (IN UINT64 SizeBytes, IN UINT64 AlignBytes, OUT EFI_PHYSICAL_ADDRESS *RawAddrOut,
                         OUT UINTN *RawPagesOut, OUT UINT64 *AlignedAddrOut)
{
  return AllocateAlignedPhysicalTyped (EfiLoaderData, SizeBytes, AlignBytes, RawAddrOut, RawPagesOut, AlignedAddrOut);
}

/**
  Allocate a 32 MiB-aligned contiguous kernel region near the start of the largest
  EfiConventionalMemory block so XNU's 32 MiB L2 block mapping covers real DRAM cleanly.
**/
STATIC
EFI_STATUS
AllocateKernelRegion32M (IN UINT64 NeededBytes, OUT EFI_PHYSICAL_ADDRESS *AllocAddrOut, OUT UINTN *AllocPagesOut,
                         OUT UINT64 *RegionBaseOut, OUT UINT64 *UsableDramBytesOut)
{
  EFI_STATUS             Status;
  UINTN                  MapSize;
  EFI_MEMORY_DESCRIPTOR *Map;
  UINTN                  MapKey;
  UINTN                  DescSize;
  UINT32                 DescVer;
  UINTN                  Offset;
  UINT64                 BestStart;
  UINT64                 BestSpan;
  UINTN                  Pages;
  EFI_PHYSICAL_ADDRESS   Target;

  BestStart = 0ULL;
  BestSpan  = 0ULL;
  MapSize   = 0U;
  Map       = NULL;

  Status = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
  if (Status == EFI_BUFFER_TOO_SMALL) {
    MapSize += (DescSize * 8U);
    Map = (EFI_MEMORY_DESCRIPTOR *)AllocatePool (MapSize);
    if (Map != NULL) {
      Status = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
      if (!EFI_ERROR (Status) && (DescSize > 0U)) {
        for (Offset = 0U; Offset < MapSize; Offset += DescSize) {
          CONST EFI_MEMORY_DESCRIPTOR *Desc = (CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)Map + Offset);
          UINT64                       Start;
          UINT64                       End;
          UINT64                       AlignedStart;
          UINT64                       Avail;

          if (Desc->Type != EfiConventionalMemory) {
            continue;
          }

          Start        = (UINT64)Desc->PhysicalStart;
          End          = Start + (Desc->NumberOfPages * EFI_PAGE_SIZE);
          AlignedStart = (Start + (AC_HANDOFF_ALIGN_32MB - 1ULL)) & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
          if ((AlignedStart >= End) || ((End - AlignedStart) < NeededBytes)) {
            continue;
          }

          Avail = End - AlignedStart;
          if (Avail > BestSpan) {
            BestStart = AlignedStart;
            BestSpan  = Avail;
          }
        }
      }

      FreePool (Map);
    }
  }

  if (BestSpan >= NeededBytes) {
    Pages  = (UINTN)EFI_SIZE_TO_PAGES (NeededBytes);
    Target = (EFI_PHYSICAL_ADDRESS)BestStart;
    Status = gBS->AllocatePages (AllocateAddress, EfiLoaderData, Pages, &Target);
    if (!EFI_ERROR (Status)) {
      *AllocAddrOut       = Target;
      *AllocPagesOut      = Pages;
      *RegionBaseOut      = BestStart;
      *UsableDramBytesOut = BestSpan & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
      if (*UsableDramBytesOut < NeededBytes) {
        *UsableDramBytesOut = (NeededBytes + (AC_HANDOFF_ALIGN_32MB - 1ULL)) & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
      }

      return EFI_SUCCESS;
    }
  }

  Status = AllocateAlignedPhysical (NeededBytes, AC_HANDOFF_ALIGN_32MB, AllocAddrOut, AllocPagesOut, RegionBaseOut);
  if (!EFI_ERROR (Status)) {
    *UsableDramBytesOut = (NeededBytes + (AC_HANDOFF_ALIGN_32MB - 1ULL)) & ~(AC_HANDOFF_ALIGN_32MB - 1ULL);
  }

  return Status;
}
STATIC
CONST VOID *
FindAcpi20Rsdp (VOID)
{
  UINTN Idx;

  if ((gST == NULL) || (gST->ConfigurationTable == NULL)) {
    return NULL;
  }

  for (Idx = 0U; Idx < gST->NumberOfTableEntries; Idx++) {
    if (CompareGuid (&gST->ConfigurationTable[Idx].VendorGuid, &gEfiAcpi20TableGuid)) {
      return gST->ConfigurationTable[Idx].VendorTable;
    }
  }

  return NULL;
}

/**
  Query UEFI Graphics Output Protocol (GOP) framebuffer geometry if available.
**/
STATIC
BOOLEAN
QueryGopVideo (OUT AC_XNU_BOOT_VIDEO *VideoOut)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_STATUS                    Status;

  ZeroMem (VideoOut, sizeof (AC_XNU_BOOT_VIDEO));
  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || (Gop == NULL) || (Gop->Mode == NULL) || (Gop->Mode->Info == NULL)) {
    return FALSE;
  }

  if (Gop->Mode->FrameBufferBase == 0ULL) {
    return FALSE;
  }

  VideoOut->BaseAddr = (UINT64)Gop->Mode->FrameBufferBase;
  VideoOut->Display  = 1ULL;
  VideoOut->Width    = (UINT64)Gop->Mode->Info->HorizontalResolution;
  VideoOut->Height   = (UINT64)Gop->Mode->Info->VerticalResolution;
  VideoOut->RowBytes = (UINT64)Gop->Mode->Info->PixelsPerScanLine * 4ULL;
  VideoOut->Depth    = 32ULL;
  return TRUE;
}

/**
  Compute total usable physical RAM size from the current UEFI memory map.
**/
STATIC
UINT64
QueryTotalMemoryBytes (VOID)
{
  EFI_STATUS             Status;
  UINTN                  MapSize;
  EFI_MEMORY_DESCRIPTOR *Map;
  UINTN                  MapKey;
  UINTN                  DescSize;
  UINT32                 DescVer;
  UINTN                  Offset;
  UINT64                 TotalBytes;

  MapSize = 0U;
  Map     = NULL;
  Status  = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return 0ULL;
  }

  MapSize += (DescSize * 8U);
  Map = (EFI_MEMORY_DESCRIPTOR *)AllocatePool (MapSize);
  if (Map == NULL) {
    return 0ULL;
  }

  TotalBytes = 0ULL;
  Status     = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
  if (!EFI_ERROR (Status) && (DescSize > 0U)) {
    for (Offset = 0U; Offset < MapSize; Offset += DescSize) {
      CONST EFI_MEMORY_DESCRIPTOR *Desc = (CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)Map + Offset);

      switch (Desc->Type) {
        case EfiLoaderCode:
        case EfiLoaderData:
        case EfiBootServicesCode:
        case EfiBootServicesData:
        case EfiRuntimeServicesCode:
        case EfiRuntimeServicesData:
        case EfiConventionalMemory:
        case EfiACPIReclaimMemory:
        case EfiACPIMemoryNVS:
          TotalBytes += (Desc->NumberOfPages * EFI_PAGE_SIZE);
          break;
        default:
          break;
      }
    }
  }

  FreePool (Map);
  return TotalBytes;
}

/**
  Exit UEFI Boot Services cleanly with standard GetMemoryMap retry loop.
**/
STATIC
EFI_STATUS
ExitUefiBootServices (IN EFI_HANDLE ImageHandle)
{
  EFI_STATUS             Status;
  UINTN                  MapSize;
  EFI_MEMORY_DESCRIPTOR *Map;
  UINTN                  MapKey;
  UINTN                  DescSize;
  UINT32                 DescVer;
  UINTN                  Attempt;

  Map     = NULL;
  MapSize = 0U;

  for (Attempt = 0U; Attempt < 8U; Attempt++) {
    Status = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
    if (Status == EFI_BUFFER_TOO_SMALL) {
      if (Map != NULL) {
        FreePool (Map);
      }

      MapSize += (DescSize * 16U);
      Map = (EFI_MEMORY_DESCRIPTOR *)AllocatePool (MapSize);
      if (Map == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }

      Status = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
    }

    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = gBS->ExitBootServices (ImageHandle, MapKey);
    if (!EFI_ERROR (Status)) {
      return EFI_SUCCESS;
    }
  }

  if (Map != NULL) {
    FreePool (Map);
  }

  return EFI_ABORTED;
}

STATIC
BOOLEAN
AcUefiTimeToUnixSec (IN CONST EFI_TIME *Time, OUT UINT64 *UnixSecOut)
{
  INT64  Year;
  UINT32 Month;
  UINT32 Day;
  INT64  Era;
  UINT64 Yoe;
  UINT64 Doy;
  UINT64 Doe;
  INT64  Days;
  INT64  Secs;

  if ((Time == NULL) || (UnixSecOut == NULL)) {
    return FALSE;
  }

  if ((Time->Year < 1970U) || (Time->Year > 2099U) || (Time->Month < 1U) || (Time->Month > 12U) || (Time->Day < 1U) ||
      (Time->Day > 31U) || (Time->Hour > 23U) || (Time->Minute > 59U) || (Time->Second > 59U)) {
    return FALSE;
  }

  Year  = (INT64)Time->Year;
  Month = (UINT32)Time->Month;
  Day   = (UINT32)Time->Day;
  if (Month <= 2U) {
    Year -= 1LL;
  }

  Era  = (Year >= 0LL ? Year : (Year - 399LL)) / 400LL;
  Yoe  = (UINT64)(Year - Era * 400LL);
  Doy  = (153ULL * (UINT64)(Month > 2U ? (Month - 3U) : (Month + 9U)) + 2ULL) / 5ULL + (UINT64)Day - 1ULL;
  Doe  = Yoe * 365ULL + Yoe / 4ULL - Yoe / 100ULL + Doy;
  Days = Era * 146097LL + (INT64)Doe - 719468LL;
  if (Days < 0LL) {
    return FALSE;
  }

  Secs = Days * 86400LL + (INT64)Time->Hour * 3600LL + (INT64)Time->Minute * 60LL + (INT64)Time->Second;
  if ((Time->TimeZone != EFI_UNSPECIFIED_TIMEZONE) && (Time->TimeZone >= -1440) && (Time->TimeZone <= 1440)) {
    /* UEFI Spec: LocalTime = UTC - TimeZone => UTC = LocalTime + TimeZone. */
    Secs += (INT64)Time->TimeZone * 60LL;
  }

  if (Secs < 0LL) {
    return FALSE;
  }

  *UnixSecOut = (UINT64)Secs;
  return TRUE;
}

/**
  Execute full UEFI boot pipeline: unpack IMG4, inspect/load Mach-O kernelcache,
  parse ACPI, synthesize ADT, load optional EL2 Monitor, ExitBootServices, and
  jump into EL2 (Direct mode).
**/
RETURN_STATUS
EFIAPI
AcHandoffBootUefi (IN VOID *ImageHandle, IN CONST VOID *KernelRaw, IN UINTN KernelRawSize,
                   IN CONST VOID *MonitorRaw OPTIONAL, IN UINTN MonitorRawSize, IN CONST AC_HANDOFF_UEFI_PARAMS *Params)
{
  RETURN_STATUS           Status;
  EFI_STATUS              EfiStatus;
  AC_IMG4_MEM_OPS         Img4MemOps;
  AC_ADT_MEM_OPS          AdtMemOps;
  AC_IMG4_PAYLOAD_INFO    Img4Info;
  VOID                   *DecompressedKernel;
  UINTN                   DecompressedSize;
  VOID                   *TrustCacheMods[16];
  UINTN                   TrustCacheModSizes[16];
  BOOLEAN                 TrustCacheModOwned[16];
  UINT32                  TrustCacheModCount;
  UINT32                  TrustCacheOffsets[16];
  UINT64                  TrustCacheContainerSize;
  UINT64                  TrustCacheSpan;
  UINT64                  TrustCachePhysAddr;
  CONST VOID             *MachoInput;
  UINTN                   MachoInputSize;
  CONST VOID             *SliceData;
  UINTN                   SliceSize;
  AC_MACHO_IMAGE_INFO     MachoInfo;
  AC_MACHO_KERNEL_VERSION KernelVer;
  BOOLEAN                 HasKernelVer;
  AC_MACHO_KEXT_PLAN      KextPlan;
  UINT64                  EffectiveKernelSize;
  AC_MACHO_LOAD_RESULT    LoadResult;
  AC_ACPI_PLATFORM_INFO  *AcpiInfo;
  CONST VOID             *Rsdp;
  AC_ADT_PCI_DEVICE      *PciDevices;
  UINT32                  PciDeviceCount;
  AC_ADT_TREE            *AdtTree;
  AC_ADT_BOOT_CONTEXT     BootCtx;
  AC_XNU_BOOT_VIDEO       Video;
  BOOLEAN                 HasVideo;
  UINT64                  MemSize;
  UINT64                  CurrentEl;
  UINT64                  CntFrq;
  UINT64                  Mpidr;
  UINT8                   Seed[256];
  UINTN                   SeedIdx;
  UINTN                   AdtSize;
  AC_HANDOFF_LAYOUT       Layout;
  EFI_PHYSICAL_ADDRESS    KernelRegionRaw;
  UINTN                   KernelRegionPages;
  UINT64                  KernelRegionBase;
  AC_MONITOR_IMAGE_HEADER MonHeader;
  EFI_PHYSICAL_ADDRESS    MonRegionRaw;
  UINTN                   MonRegionPages;
  UINT64                  MonPhysBase;
  UINT64                  MonTotalBytes;
  UINT64                  MonHandoffPhys;
  EFI_PHYSICAL_ADDRESS    VmmioRegionRaw;
  UINTN                   VmmioRegionPages;
  UINT64                  VmmioPhysBase;
  UINT64                  JumpEntry;
  UINT64                  JumpArg0;
  AC_HANDOFF_MODE         EffectiveMode;
  AC_SLBOUNCE_UEFI_CTX    SlCtx;
  BOOLEAN                 HasSlCtx;

  if ((ImageHandle == NULL) || (Params == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  CurrentEl     = AcHandoffReadCurrentEl ();
  EffectiveMode = Params->Mode;
  if (EffectiveMode == AcHandoffModeAuto) {
    EffectiveMode = (CurrentEl == 2ULL) ? AcHandoffModeDirect : AcHandoffModeSlbounce;
  }

  if (EffectiveMode == AcHandoffModeSlbounce) {
    if (CurrentEl != 1ULL) {
      return RETURN_UNSUPPORTED;
    }

    if ((Params->TcbLaunchRaw == NULL) || (Params->TcbLaunchRawSize == 0U)) {
      return RETURN_NOT_FOUND;
    }
  }

  if ((KernelRaw == NULL) || (KernelRawSize == 0U)) {
    return RETURN_INVALID_PARAMETER;
  }

  HasSlCtx = FALSE;
  ZeroMem (&SlCtx, sizeof (SlCtx));
  DecompressedKernel = NULL;
  DecompressedSize   = 0U;
  ZeroMem (TrustCacheMods, sizeof (TrustCacheMods));
  ZeroMem (TrustCacheModSizes, sizeof (TrustCacheModSizes));
  ZeroMem (TrustCacheModOwned, sizeof (TrustCacheModOwned));
  TrustCacheModCount = 0U;
  ZeroMem (TrustCacheOffsets, sizeof (TrustCacheOffsets));
  TrustCacheContainerSize = 0ULL;
  TrustCacheSpan          = 0ULL;
  TrustCachePhysAddr      = 0ULL;
  AcpiInfo                = NULL;
  PciDevices              = NULL;
  PciDeviceCount          = 0U;
  AdtTree                 = NULL;
  KernelRegionRaw         = 0ULL;
  KernelRegionPages       = 0U;
  MonRegionRaw            = 0ULL;
  MonRegionPages          = 0U;
  MonPhysBase             = 0ULL;
  MonTotalBytes           = 0ULL;
  MonHandoffPhys          = 0ULL;
  VmmioRegionRaw          = 0ULL;
  VmmioRegionPages        = 0U;
  VmmioPhysBase           = 0ULL;
  JumpEntry               = 0ULL;
  JumpArg0                = 0ULL;

  Img4MemOps.Context      = NULL;
  Img4MemOps.AllocatePool = UefiLibAlloc;
  Img4MemOps.FreePool     = UefiLibFree;

  AdtMemOps.Context = NULL;
  AdtMemOps.Alloc   = UefiLibAlloc;
  AdtMemOps.Free    = UefiLibFree;

  //
  // 1. Extract and decompress kernelcache if wrapped in IMG4/IM4P; otherwise accept raw Mach-O.
  //
  Status = AcImg4Parse (KernelRaw, KernelRawSize, &Img4Info);
  if (!RETURN_ERROR (Status)) {
    Status =
      AcImg4ExtractPayload (&Img4MemOps, KernelRaw, KernelRawSize, &Img4Info, &DecompressedKernel, &DecompressedSize);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    MachoInput     = DecompressedKernel;
    MachoInputSize = DecompressedSize;
  } else {
    MachoInput     = KernelRaw;
    MachoInputSize = KernelRawSize;
  }

  //
  // 2. Select ARM64/ARM64e Mach-O slice and inspect memory footprint.
  //
  Status = AcMachoSelectSlice (MachoInput, MachoInputSize, &SliceData, &SliceSize);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  Status = AcMachoInspect (SliceData, SliceSize, &MachoInfo);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  ZeroMem (&KernelVer, sizeof (KernelVer));
  HasKernelVer = !RETURN_ERROR (AcMachoParseKernelVersion (SliceData, SliceSize, &KernelVer));
  ZeroMem (&KextPlan, sizeof (KextPlan));
  EffectiveKernelSize = MachoInfo.ImageSize;

  if ((Params->KernelAddCount > 0U) && (Params->KernelAdds != NULL)) {
    Status = AcMachoPlanKextInjection (SliceData, SliceSize, Params->KernelAdds, Params->KernelAddCount,
                                       HasKernelVer ? &KernelVer : NULL, &KextPlan);
    if (RETURN_ERROR (Status)) {
      Print (L"[1/7] Kernel.Add plan failed: 0x%lx\r\n", (UINT64)Status);
      goto Cleanup;
    }

    if (KextPlan.ActiveKextCount > 0U) {
      EffectiveKernelSize = KextPlan.NewImageSize;
    }
  }

  Print (L"[1/7] Kernel: Slice=%u B Image=0x%lx LowestVm=0x%lx (Kexts=%u)\r\n", (UINT32)SliceSize, EffectiveKernelSize,
         MachoInfo.LowestVmAddr, KextPlan.ActiveKextCount);

  //
  // 3. Parse platform ACPI tables (gracefully optional if firmware has no ACPI).
  //
  AcpiInfo = (AC_ACPI_PLATFORM_INFO *)AllocateZeroPool (sizeof (AC_ACPI_PLATFORM_INFO));
  if (AcpiInfo == NULL) {
    Status = RETURN_OUT_OF_RESOURCES;
    goto Cleanup;
  }

  Rsdp = FindAcpi20Rsdp ();
  if (Rsdp != NULL) {
    (VOID) AcAcpiParsePlatform (Rsdp, AcpiInfo);
  }

  (VOID) AcHandoffEnumeratePciDevices (&PciDevices, &PciDeviceCount);

  Print (L"[2/7] ACPI: RSDP=0x%lx GICv%u GICD=0x%lx GICR=0x%lx Serial=0x%lx(t=%u) PCIe=%u(%u devs) AcpiDev=%u\r\n",
         (UINT64)(UINTN)Rsdp, (UINT32)AcpiInfo->Gic.GicVersion, AcpiInfo->Gic.GicdBaseAddress,
         (AcpiInfo->Gic.GicrRangeCount > 0U) ? AcpiInfo->Gic.GicrRanges[0].BaseAddress : 0ULL,
         AcpiInfo->Serial.BaseAddress, (UINT32)AcpiInfo->Serial.InterfaceType, AcpiInfo->PcieSegmentCount,
         PciDeviceCount, AcpiInfo->PlatformDeviceCount);

  if ((MonitorRaw != NULL) && (MonitorRawSize > 0U)) {
    EfiStatus = AllocateAlignedPhysicalTyped (EfiReservedMemoryType, AC_MONITOR_VMMIO_SIZE, AC_MONITOR_VMMIO_SIZE,
                                              &VmmioRegionRaw, &VmmioRegionPages, &VmmioPhysBase);
    if (EFI_ERROR (EfiStatus)) {
      VmmioPhysBase = 0ULL;
    }

    /*
     * Validate and allocate A64CoreMonitor (plus SecureLaunch buffers when active)
     * BEFORE AllocateKernelRegion32M so GetMemoryMap already excludes them from XNU's
     * contiguous DRAM span.
     */
    Status = AcHandoffValidateMonitorImage (MonitorRaw, MonitorRawSize, &MonHeader);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }

    MonTotalBytes = MonHeader.MemorySize + AC_HANDOFF_PAGE_SIZE;
    EfiStatus = AllocateAlignedPhysicalTyped (EfiReservedMemoryType, MonTotalBytes, AC_HANDOFF_PAGE_SIZE, &MonRegionRaw,
                                              &MonRegionPages, &MonPhysBase);
    if (EFI_ERROR (EfiStatus)) {
      Status = RETURN_OUT_OF_RESOURCES;
      goto Cleanup;
    }

    ZeroMem ((VOID *)(UINTN)MonPhysBase, (UINTN)MonTotalBytes);
    CopyMem ((VOID *)(UINTN)MonPhysBase, MonitorRaw, (UINTN)MonHeader.ImageSize);

    MonHandoffPhys = MonPhysBase + MonHeader.MemorySize;
    JumpEntry      = MonPhysBase + (UINT64)MonHeader.EntryOffset;
    JumpArg0       = MonHandoffPhys;

    if (EffectiveMode == AcHandoffModeSlbounce) {
      Status = SlbouncePrepareContext (Params->TcbLaunchRaw, Params->TcbLaunchRawSize, JumpEntry, JumpArg0, &SlCtx);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      HasSlCtx = TRUE;
    }
  }

  //
  // 4. Collect GOP framebuffer, DRAM size, CNTFRQ_EL0, MPIDR_EL1, and basic boot seed.
  //
  HasVideo = ResolveBootVideo (Params, &Video);

  Print (L"[3/7] Video: %s Base=0x%lx %ux%u RowBytes=%u Disp=%u Depth=0x%lx\r\n", HasVideo ? L"OK" : L"NONE",
         Video.BaseAddr, (UINT32)Video.Width, (UINT32)Video.Height, (UINT32)Video.RowBytes, (UINT32)Video.Display,
         Video.Depth);
  MemSize = QueryTotalMemoryBytes ();
  CntFrq  = AcHandoffReadCntFrq ();
  Mpidr   = AcHandoffReadMpidr ();

  for (SeedIdx = 0U; SeedIdx < sizeof (Seed); SeedIdx++) {
    UINT64 Mix;

    Mix           = (CntFrq ^ Mpidr ^ ((UINT64)SeedIdx * 0x9E3779B97F4A7C15ULL)) + (UINT64)(SeedIdx * 37U + 13U);
    Seed[SeedIdx] = (UINT8)((Mix ^ (Mix >> 17) ^ (Mix >> 33)) & 0xFFU);
  }

  //
  // 5. Build Apple Device Tree from ACPI topology + boot context.
  //
  Status = AcAdtCreate (&AdtMemOps, &AdtTree);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  ZeroMem (&BootCtx, sizeof (BootCtx));
  BootCtx.TimebaseFrequency  = CntFrq;
  BootCtx.MemorySize         = MemSize;
  BootCtx.BootCpuMpidr       = Mpidr;
  BootCtx.BootUuid           = Params->BootUuid;
  BootCtx.RootMatching       = Params->RootMatching;
  BootCtx.BootObjectsPath    = Params->BootObjectsPath;
  BootCtx.OsEnvironment      = Params->OsEnvironment;
  BootCtx.SecureBootHashName = Params->SecureBootHashName;
  BootCtx.SecureBootHashBlob = Params->SecureBootHashBlob;
  BootCtx.SecureBootHashSize = Params->SecureBootHashSize;
  BootCtx.RandomSeed         = Seed;
  BootCtx.RandomSeedSize     = sizeof (Seed);
  BootCtx.PciDevices         = PciDevices;
  BootCtx.PciDeviceCount     = PciDeviceCount;
  BootCtx.VirtualMmioBase    = VmmioPhysBase;
  BootCtx.NvramAdds          = Params->NvramAdds;
  BootCtx.NvramAddCount      = Params->NvramAddCount;
  BootCtx.NvramDeletes       = Params->NvramDeletes;
  BootCtx.NvramDeleteCount   = Params->NvramDeleteCount;
  BootCtx.Platform           = Params->Platform;

  if ((gST != NULL) && (gST->RuntimeServices != NULL) && (gST->RuntimeServices->GetTime != NULL)) {
    EFI_TIME EfiTime;
    UINT64   UnixUtc;

    ZeroMem (&EfiTime, sizeof (EfiTime));
    if (!EFI_ERROR (gST->RuntimeServices->GetTime (&EfiTime, NULL)) && AcUefiTimeToUnixSec (&EfiTime, &UnixUtc)) {
      BootCtx.HasBootTimeUtc      = TRUE;
      BootCtx.BootTimeUtc         = UnixUtc;
      BootCtx.BootTimeCntvct      = AcHandoffReadCntVct ();
      BootCtx.BootTimeZoneMinutes = (INT32)EfiTime.TimeZone;
    }
  }

  /* Scan ADT.Add /arm-io/ nodes with reg-phys so /arm-io SocBase covers every added device. */
  if ((Params->AdtAddCount > 0U) && (Params->AdtAdds != NULL)) {
    UINT32 AddIdx;
    UINT32 PropIdx;

    for (AddIdx = 0U; AddIdx < Params->AdtAddCount; AddIdx++) {
      CONST AC_HANDOFF_ADT_NODE *OvNode = &Params->AdtAdds[AddIdx];

      if ((OvNode->Path == NULL) || (AsciiStrnCmp (OvNode->Path, "/arm-io/", 8U) != 0)) {
        continue;
      }

      for (PropIdx = 0U; PropIdx < OvNode->PropertyCount; PropIdx++) {
        CONST AC_HANDOFF_ADT_PROP *OvProp = &OvNode->Properties[PropIdx];

        if ((OvProp->Name == NULL) || (AsciiStrCmp (OvProp->Name, "reg-phys") != 0) || (OvProp->Data == NULL) ||
            (OvProp->Size < 16U) || ((OvProp->Size % 16U) != 0U)) {
          continue;
        }

        for (UINT32 Off = 0U; Off < OvProp->Size; Off += 16U) {
          UINT64 PhysAddr;

          CopyMem (&PhysAddr, (CONST UINT8 *)OvProp->Data + Off, sizeof (UINT64));
          if ((PhysAddr != 0ULL) && ((BootCtx.MinArmIoPhysBase == 0ULL) || (PhysAddr < BootCtx.MinArmIoPhysBase))) {
            BootCtx.MinArmIoPhysBase = PhysAddr;
          }
        }
      }
    }
  }

  Status = AcAdtPopulateFromAcpi (AdtTree, AcpiInfo, &BootCtx);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  if ((Params->AdtDeleteCount > 0U) && (Params->AdtDeletes != NULL)) {
    UINT32 DelIdx;

    for (DelIdx = 0U; DelIdx < Params->AdtDeleteCount; DelIdx++) {
      if ((Params->AdtDeletes[DelIdx] != NULL) && (Params->AdtDeletes[DelIdx][0] != '\0')) {
        (VOID) AcAdtRemoveNodeByPath (AdtTree, Params->AdtDeletes[DelIdx]);
      }
    }
  }

  if ((Params->AdtAddCount > 0U) && (Params->AdtAdds != NULL)) {
    UINT32       AddIdx;
    UINT32       PropIdx;
    AC_ADT_NODE *ArmIoNode;
    CONST VOID  *RangesData;
    UINT32       RangesSize;
    BOOLEAN      HasArmIoSocBase;
    UINT64       ArmIoSocBase;

    HasArmIoSocBase = FALSE;
    ArmIoSocBase    = 0ULL;
    ArmIoNode       = AcAdtFindNodeByPath (AdtTree, "/arm-io");
    if ((ArmIoNode != NULL) && !RETURN_ERROR (AcAdtGetProperty (ArmIoNode, "ranges", &RangesData, &RangesSize)) &&
        (RangesData != NULL) && (RangesSize >= 16U)) {
      CopyMem (&ArmIoSocBase, (CONST UINT8 *)RangesData + 8U, sizeof (UINT64));
      HasArmIoSocBase = TRUE;
    }

    for (AddIdx = 0U; AddIdx < Params->AdtAddCount; AddIdx++) {
      CONST AC_HANDOFF_ADT_NODE *OvNode = &Params->AdtAdds[AddIdx];
      AC_ADT_NODE               *TargetNode;
      BOOLEAN                    IsArmIoChild;

      if ((OvNode->Path == NULL) || (OvNode->Path[0] == '\0')) {
        continue;
      }

      IsArmIoChild = (AsciiStrnCmp (OvNode->Path, "/arm-io/", 8U) == 0);
      Status       = AcAdtEnsurePath (AdtTree, OvNode->Path, &TargetNode);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      for (PropIdx = 0U; PropIdx < OvNode->PropertyCount; PropIdx++) {
        CONST AC_HANDOFF_ADT_PROP *OvProp = &OvNode->Properties[PropIdx];

        if ((OvProp->Name == NULL) || (OvProp->Name[0] == '\0')) {
          continue;
        }

        if (IsArmIoChild && HasArmIoSocBase && (AsciiStrCmp (OvProp->Name, "reg-phys") == 0) &&
            (OvProp->Data != NULL) && (OvProp->Size >= 16U) && ((OvProp->Size % 16U) == 0U)) {
          UINT8 *RelBuf = (UINT8 *)AllocatePool (OvProp->Size);
          if (RelBuf == NULL) {
            Status = RETURN_OUT_OF_RESOURCES;
            goto Cleanup;
          }

          for (UINT32 Off = 0U; Off < OvProp->Size; Off += 16U) {
            UINT64 PhysAddr;
            UINT64 RegLen;
            UINT64 RelAddr;

            CopyMem (&PhysAddr, (CONST UINT8 *)OvProp->Data + Off, sizeof (UINT64));
            CopyMem (&RegLen, (CONST UINT8 *)OvProp->Data + Off + 8U, sizeof (UINT64));
            RelAddr = (PhysAddr >= ArmIoSocBase) ? (PhysAddr - ArmIoSocBase) : 0ULL;
            CopyMem (RelBuf + Off, &RelAddr, sizeof (UINT64));
            CopyMem (RelBuf + Off + 8U, &RegLen, sizeof (UINT64));
          }

          Status = AcAdtSetProperty (AdtTree, TargetNode, "reg", RelBuf, OvProp->Size);
          FreePool (RelBuf);
          if (RETURN_ERROR (Status)) {
            goto Cleanup;
          }

          continue;
        }

        Status = AcAdtSetProperty (AdtTree, TargetNode, OvProp->Name, OvProp->Data, OvProp->Size);
        if (RETURN_ERROR (Status)) {
          goto Cleanup;
        }
      }
    }
  }

  //
  // Unwrap optional static trust cache module(s) (IMG4/IM4P or raw trust cache v1/v2).
  //
  {
    CONST VOID *RawInputs[16];
    UINTN       RawSizes[16];
    UINT32      RawCount;
    UINT32      TcIdx;

    RawCount = 0U;
    if ((Params->TrustCacheRaw != NULL) && (Params->TrustCacheRawSize > 0U)) {
      RawInputs[RawCount] = Params->TrustCacheRaw;
      RawSizes[RawCount]  = Params->TrustCacheRawSize;
      RawCount++;
    }
    if ((Params->AuxTrustCacheRaw != NULL) && (Params->AuxTrustCacheRawSize > 0U)) {
      RawInputs[RawCount] = Params->AuxTrustCacheRaw;
      RawSizes[RawCount]  = Params->AuxTrustCacheRawSize;
      RawCount++;
    }
    if ((Params->ExtraTrustCacheCount > 0U) && (Params->ExtraTrustCaches != NULL)) {
      for (TcIdx = 0U; (TcIdx < Params->ExtraTrustCacheCount) && (RawCount < 16U); TcIdx++) {
        if ((Params->ExtraTrustCaches[TcIdx].Data != NULL) && (Params->ExtraTrustCaches[TcIdx].Size > 0U)) {
          RawInputs[RawCount] = Params->ExtraTrustCaches[TcIdx].Data;
          RawSizes[RawCount]  = Params->ExtraTrustCaches[TcIdx].Size;
          RawCount++;
        }
      }
    }

    for (TcIdx = 0U; TcIdx < RawCount; TcIdx++) {
      AC_IMG4_PAYLOAD_INFO TcImg4;
      VOID                *Extracted;
      UINTN                ExtractedSize;

      Extracted     = NULL;
      ExtractedSize = 0U;
      if (!RETURN_ERROR (AcImg4Parse (RawInputs[TcIdx], RawSizes[TcIdx], &TcImg4)) &&
          !RETURN_ERROR (AcImg4ExtractPayload (&Img4MemOps, RawInputs[TcIdx], RawSizes[TcIdx], &TcImg4, &Extracted,
                                               &ExtractedSize)) &&
          (Extracted != NULL) && (ExtractedSize > 0U)) {
        TrustCacheMods[TrustCacheModCount]     = Extracted;
        TrustCacheModSizes[TrustCacheModCount] = ExtractedSize;
        TrustCacheModOwned[TrustCacheModCount] = TRUE;
        TrustCacheModCount++;
      } else {
        TrustCacheMods[TrustCacheModCount]     = (VOID *)RawInputs[TcIdx];
        TrustCacheModSizes[TrustCacheModCount] = RawSizes[TcIdx];
        TrustCacheModOwned[TrustCacheModCount] = FALSE;
        TrustCacheModCount++;
      }
    }

    if (TrustCacheModCount > AC_TRUST_CACHE_MAX_STATIC_MODS) {
      AC_HANDOFF_TRUST_CACHE MergeInputs[AC_TRUST_CACHE_MAX_INPUTS];
      UINT32                 MergeCount;
      UINTN                  MergedSize;
      VOID                  *MergedBuf;
      RETURN_STATUS          MergeStatus;

      MergeCount = TrustCacheModCount - 1U;
      for (TcIdx = 0U; TcIdx < MergeCount; TcIdx++) {
        MergeInputs[TcIdx].Data = TrustCacheMods[TcIdx + 1U];
        MergeInputs[TcIdx].Size = TrustCacheModSizes[TcIdx + 1U];
      }

      MergedSize  = 0U;
      MergeStatus = AcHandoffMergeTrustCaches (MergeInputs, MergeCount, NULL, &MergedSize);
      if ((MergeStatus == RETURN_BUFFER_TOO_SMALL) && (MergedSize >= AC_TRUST_CACHE_HEADER_SIZE)) {
        MergedBuf = AllocatePool (MergedSize);
        if (MergedBuf != NULL) {
          MergeStatus = AcHandoffMergeTrustCaches (MergeInputs, MergeCount, MergedBuf, &MergedSize);
          if (!RETURN_ERROR (MergeStatus)) {
            UINT8 *MergedBytes;
            UINT32 MergedEntries;

            MergedBytes = (UINT8 *)MergedBuf;
            if ((TrustCacheModSizes[0] >= AC_TRUST_CACHE_HEADER_SIZE) &&
                (CompareMem (MergedBytes + 4U, (CONST UINT8 *)TrustCacheMods[0] + 4U, AC_TRUST_CACHE_UUID_SIZE) == 0)) {
              MergedBytes[4] ^= 0xA6U;
            }

            for (TcIdx = 1U; TcIdx < TrustCacheModCount; TcIdx++) {
              if (TrustCacheModOwned[TcIdx] && (TrustCacheMods[TcIdx] != NULL)) {
                FreePool (TrustCacheMods[TcIdx]);
              }
              TrustCacheMods[TcIdx]     = NULL;
              TrustCacheModSizes[TcIdx] = 0U;
              TrustCacheModOwned[TcIdx] = FALSE;
            }

            TrustCacheMods[1]     = MergedBuf;
            TrustCacheModSizes[1] = MergedSize;
            TrustCacheModOwned[1] = TRUE;
            TrustCacheModCount    = AC_TRUST_CACHE_MAX_STATIC_MODS;

            MergedEntries = (UINT32)((MergedSize - AC_TRUST_CACHE_HEADER_SIZE) / AC_TRUST_CACHE_V2_ENTRY_SIZE);
            Print (L"[4/7] TrustCache: merged %u mod(s) into slot 1 (%u entries, 0x%lx bytes)\r\n", MergeCount,
                   MergedEntries, (UINT64)MergedSize);
          } else {
            FreePool (MergedBuf);
            Print (L"[4/7] Warning: TrustCache merge failed (0x%lx); keeping %u raw mod(s)\r\n", (UINT64)MergeStatus,
                   TrustCacheModCount);
          }
        } else {
          Print (L"[4/7] Warning: TrustCache merge OOM (%lu bytes); keeping %u raw mod(s)\r\n", (UINT64)MergedSize,
                 TrustCacheModCount);
        }
      } else {
        Print (L"[4/7] Warning: TrustCache merge skipped (0x%lx); keeping %u raw mod(s)\r\n", (UINT64)MergeStatus,
               TrustCacheModCount);
      }
    }

    if (TrustCacheModCount > 0U) {
      UINT64 CurOff;

      CurOff = ((4ULL + ((UINT64)TrustCacheModCount * 4ULL)) + 7ULL) & ~7ULL;
      for (TcIdx = 0U; TcIdx < TrustCacheModCount; TcIdx++) {
        TrustCacheOffsets[TcIdx] = (UINT32)CurOff;
        CurOff += (UINT64)TrustCacheModSizes[TcIdx];
        if ((TcIdx + 1U) < TrustCacheModCount) {
          CurOff = (CurOff + 7ULL) & ~7ULL;
        }
      }

      TrustCacheContainerSize = CurOff;
      TrustCacheSpan = (TrustCacheContainerSize + (AC_HANDOFF_PAGE_SIZE - 1ULL)) & ~(AC_HANDOFF_PAGE_SIZE - 1ULL);
    }
  }

  //
  // Register placeholder memory-map entries before sizing serialized ADT.
  //
  Status = AcAdtAddMemoryMapEntry (AdtTree, "DeviceTree", 0ULL, 0ULL);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  if (TrustCacheModCount > 0U) {
    Status = AcAdtAddMemoryMapEntry (AdtTree, "TrustCache", 0ULL, 0ULL);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }
  }

  AdtSize = 0U;
  Status  = AcAdtSerialize (AdtTree, NULL, &AdtSize);
  if ((Status != RETURN_BUFFER_TOO_SMALL) || (AdtSize == 0U)) {
    Status = RETURN_INVALID_PARAMETER;
    goto Cleanup;
  }

  //
  // 6. Compute layout with temporary base 0 to learn TotalRegionSize, then allocate 32 MiB-aligned block.
  //
  Status =
    AcHandoffComputeLayout (0ULL, MachoInfo.LowestVmAddr, EffectiveKernelSize, Params->Slide, (UINT64)AdtSize, &Layout);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  {
    UINT64 UsableDramBytes;

    UsableDramBytes = 0ULL;
    EfiStatus       = AllocateKernelRegion32M (Layout.TotalRegionSize, &KernelRegionRaw, &KernelRegionPages,
                                               &KernelRegionBase, &UsableDramBytes);
    if (EFI_ERROR (EfiStatus)) {
      Status = RETURN_OUT_OF_RESOURCES;
      goto Cleanup;
    }

    if (UsableDramBytes > 0ULL) {
      MemSize = UsableDramBytes;
    }

    /* Defensively ensure XNU DRAM never overlaps VMMIO, EL2 Monitor, or SecureLaunch regions. */
    ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, VmmioPhysBase, AC_MONITOR_VMMIO_SIZE);
    ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, MonPhysBase, MonTotalBytes);
    if (HasSlCtx) {
      ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, (UINT64)SlCtx.TcbPePhys,
                            (UINT64)SlCtx.TcbPePages * 0x1000ULL);
      ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, (UINT64)SlCtx.ControlPhys,
                            (UINT64)SlCtx.ControlPages * 0x1000ULL);
      ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, (UINT64)SlCtx.BootParamsPhys,
                            (UINT64)SlCtx.BootParamsPages * 0x1000ULL);
      ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, (UINT64)SlCtx.TbRegionPhys,
                            (UINT64)SlCtx.TbRegionPages * 0x1000ULL);
      ClampDramBelowBuffer (KernelRegionBase, Layout.TotalRegionSize, &MemSize, (UINT64)SlCtx.PrivateStackPhys,
                            (UINT64)SlCtx.PrivateStackPages * 0x1000ULL);
    }
  }

  Status = AcHandoffComputeLayout (KernelRegionBase, MachoInfo.LowestVmAddr, EffectiveKernelSize, Params->Slide,
                                   (UINT64)AdtSize, &Layout);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  //
  // 7. Update /chosen DRAM bounds and /chosen/memory-map with final physical addresses and serialize ADT.
  //
  {
    AC_ADT_NODE *ChosenNode;

    ChosenNode = AcAdtFindNodeByPath (AdtTree, "/chosen");
    if (ChosenNode != NULL) {
      Status = AcAdtSetPropertyU64 (AdtTree, ChosenNode, "dram-base", Layout.RegionPhysBase);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      Status = AcAdtSetPropertyU64 (AdtTree, ChosenNode, "dram-size", MemSize);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      Status = AcAdtSetPropertyU64 (AdtTree, ChosenNode, "memory-size", MemSize);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }
    }
  }

  Status = AcAdtAddMemoryMapEntry (AdtTree, "DeviceTree", Layout.AdtPhysAddr, Layout.AdtSize);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  if (TrustCacheModCount > 0U) {
    UINT64 LeadBytes;

    LeadBytes = Layout.KernelPhysAddr - Layout.RegionPhysBase;
    if (TrustCacheSpan <= LeadBytes) {
      UINT8 *TcDst;
      UINT32 TcIdx;

      TrustCachePhysAddr = Layout.KernelPhysAddr - TrustCacheSpan;
      TcDst              = (UINT8 *)(UINTN)TrustCachePhysAddr;
      ZeroMem (TcDst, (UINTN)TrustCacheSpan);
      CopyMem (TcDst, &TrustCacheModCount, sizeof (UINT32));
      for (TcIdx = 0U; TcIdx < TrustCacheModCount; TcIdx++) {
        CopyMem (TcDst + 4U + (TcIdx * 4U), &TrustCacheOffsets[TcIdx], sizeof (UINT32));
        CopyMem (TcDst + TrustCacheOffsets[TcIdx], TrustCacheMods[TcIdx], TrustCacheModSizes[TcIdx]);
      }

      Status = AcAdtAddMemoryMapEntry (AdtTree, "TrustCache", TrustCachePhysAddr, TrustCacheSpan);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      Print (L"[4/7] TrustCache: %u mod(s) Phys=0x%lx Size=0x%lx\r\n", TrustCacheModCount, TrustCachePhysAddr,
             TrustCacheSpan);
    } else {
      Print (L"[4/7] TrustCache: skipped (size 0x%lx exceeds lead gap 0x%lx)\r\n", TrustCacheSpan, LeadBytes);
    }
  }

  Status = AcAdtSerialize (AdtTree, (VOID *)(UINTN)Layout.AdtPhysAddr, &AdtSize);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  //
  // 8. Load Mach-O kernel segments and XNU boot_args.
  //
  Status = AcMachoLoad (SliceData, SliceSize, Layout.KernelPhysAddr, Params->Slide,
                        (VOID *)(UINTN)Layout.KernelPhysAddr, (UINTN)Layout.KernelImageSize, &LoadResult);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  if ((Params->KernelPatchCount > 0U) && (Params->KernelPatches != NULL)) {
    UINT32 PatchIdx;
    UINT32 TotalHits;

    if (!HasKernelVer) {
      HasKernelVer = !RETURN_ERROR (
        AcMachoParseKernelVersion ((VOID *)(UINTN)Layout.KernelPhysAddr, (UINTN)MachoInfo.ImageSize, &KernelVer));
    }
    TotalHits = 0U;

    for (PatchIdx = 0U; PatchIdx < Params->KernelPatchCount; PatchIdx++) {
      UINT32        Hits = 0U;
      RETURN_STATUS PatchStatus;

      PatchStatus =
        AcMachoApplyPatch (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr, (UINTN)MachoInfo.ImageSize,
                           &Params->KernelPatches[PatchIdx], HasKernelVer ? &KernelVer : NULL, &Hits);
      if (!RETURN_ERROR (PatchStatus)) {
        TotalHits += Hits;
      }
    }

    Print (L"[4/7] Kernel.Patch: %u rules, %u hits (Darwin %u.%u.%u)\r\n", Params->KernelPatchCount, TotalHits,
           HasKernelVer ? KernelVer.Major : 0U, HasKernelVer ? KernelVer.Minor : 0U,
           HasKernelVer ? KernelVer.Patch : 0U);
  }

  if (KextPlan.ActiveKextCount > 0U) {
    AC_MACHO_MEM_OPS MachoMemOps;
    UINT32           InjectedCount;

    MachoMemOps.Context = NULL;
    MachoMemOps.Alloc   = UefiLibAlloc;
    MachoMemOps.Free    = UefiLibFree;
    InjectedCount       = 0U;

    Status = AcMachoInjectKexts (&MachoMemOps, SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                 (UINTN)Layout.KernelImageSize, Params->KernelAdds, Params->KernelAddCount,
                                 HasKernelVer ? &KernelVer : NULL, &KextPlan, &InjectedCount);
    if (RETURN_ERROR (Status)) {
      Print (L"[4/7] Kernel.Add inject failed: 0x%lx\r\n", (UINT64)Status);
      goto Cleanup;
    }

    Print (L"[4/7] Kernel.Add: %u kexts prelinked (+0x%lx exec, +0x%lx data)\r\n", InjectedCount,
           KextPlan.ExtraExecBytes, KextPlan.ExtraDataBytes);
  }

  if (Params->AllowKernelVfsMount) {
    BOOLEAN VfsMountPatched = FALSE;

    Status = AcMachoAllowKernelVfsMount (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                         (UINTN)Layout.KernelImageSize, &VfsMountPatched);
    if (!RETURN_ERROR (Status) && VfsMountPatched) {
      Print (L"[4/7] Kernel.Quirks: AllowKernelVfsMount patched _vfs_mount_at_path\r\n");
    } else {
      Print (L"[4/7] Warning: AllowKernelVfsMount did not match _vfs_mount_at_path (0x%lx)\r\n", (UINT64)Status);
    }
  }

  if (Params->DisableAksSepWait) {
    BOOLEAN AksSepPatched = FALSE;

    Status = AcMachoDisableAksSepWait (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                       (UINTN)Layout.KernelImageSize, &AksSepPatched);
    if (!RETURN_ERROR (Status) && AksSepPatched) {
      Print (L"[4/7] Kernel.Quirks: DisableAksSepWait patched AppleKeyStore::sep\r\n");
    } else {
      Print (L"[4/7] Warning: DisableAksSepWait did not match AppleKeyStore::sep (0x%lx)\r\n", (UINT64)Status);
    }
  }

  if (Params->EnableUserPatchHook && (Params->KernelAddCount > 0U) && (Params->KernelAdds != NULL)) {
    UINT32 HookedSites = 0U;

    Status = AcMachoInstallUserPatchHook (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                          (UINTN)Layout.KernelImageSize, Params->KernelAdds, Params->KernelAddCount,
                                          &HookedSites);
    if (!RETURN_ERROR (Status) && (HookedSites > 0U)) {
      Print (L"[4/7] Kernel.Quirks: EnableUserPatchHook hooked cs_validate_page (%u site(s))\r\n", HookedSites);
    } else {
      Print (L"[4/7] Warning: EnableUserPatchHook did not hook cs_validate_page (0x%lx)\r\n", (UINT64)Status);
    }
  }

  if ((MonitorRaw != NULL) && (MonitorRawSize > 0U)) {
    UINT32  GxfCount       = 0U;
    BOOLEAN UndefHookReady = FALSE;
    BOOLEAN PauthHookReady = FALSE;

    if (Params->TranslateGxfToHvc) {
      Status = AcMachoTranslateGxfToHvc (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                         (UINTN)Layout.KernelImageSize, &GxfCount);
      if (!RETURN_ERROR (Status) && (GxfCount > 0U)) {
        Print (L"[4/7] GXF->HVC: %u instructions translated for EL2 monitor\r\n", GxfCount);
      }
    }

    Status = AcMachoInstallUndefHvcHook (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                         (UINTN)Layout.KernelImageSize, &UndefHookReady);
    if (!RETURN_ERROR (Status) && UndefHookReady) {
      Print (L"[4/7] Undef->HVC: EL0/EL1 emulation hook installed for EL2 monitor\r\n");
    }

    Status = AcMachoPatchPauthKeysOff (SliceData, SliceSize, (VOID *)(UINTN)Layout.KernelPhysAddr,
                                       (UINTN)Layout.KernelImageSize, &PauthHookReady);
    if (!RETURN_ERROR (Status) && PauthHookReady) {
      Print (L"[4/7] PAuth: EL0/EL1 keys-off boundary hooks installed\r\n");
    }
  }

  ZeroMem ((VOID *)(UINTN)Layout.BootArgsPhysAddr, AC_HANDOFF_PAGE_SIZE);
  Status = AcHandoffBuildBootArgs (&Layout, MemSize, HasVideo ? &Video : NULL, Params->CommandLine,
                                   (AC_XNU_BOOT_ARGS *)(UINTN)Layout.BootArgsPhysAddr);
  if (RETURN_ERROR (Status)) {
    goto Cleanup;
  }

  Print (L"[4/7] Layout: Region=0x%lx Size=0x%lx Entry=0x%lx BootArgs=0x%lx\r\n", Layout.RegionPhysBase,
         Layout.TotalRegionSize, LoadResult.EntryPhysAddr, Layout.BootArgsPhysAddr);

  //
  // 9. Populate A64CoreMonitor handoff block (or direct kernel jump target).
  //
  if ((MonitorRaw != NULL) && (MonitorRawSize > 0U)) {
    Status = AcHandoffBuildMonitorHandoff (
      (EffectiveMode == AcHandoffModeSlbounce) ? AC_MONITOR_MODE_SLBOUNCE : AC_MONITOR_MODE_DIRECT, MonPhysBase,
      MonHeader.MemorySize, LoadResult.EntryPhysAddr, &Layout, AcpiInfo, Mpidr, Params->VirtualMidr,
      (AC_MONITOR_HANDOFF *)(UINTN)MonHandoffPhys);
    if (RETURN_ERROR (Status)) {
      goto Cleanup;
    }

    ((AC_MONITOR_HANDOFF *)(UINTN)MonHandoffPhys)->VirtualMmioBase = VmmioPhysBase;

    if (Params->UsbDebug.Enabled && (Params->UsbDebug.ControllerBase != 0ULL)) {
      AC_MONITOR_HANDOFF *MonHandoff = (AC_MONITOR_HANDOFF *)(UINTN)MonHandoffPhys;

      MonHandoff->UsbDbgBase        = Params->UsbDebug.ControllerBase;
      MonHandoff->UsbDbgWrapperBase = Params->UsbDebug.WrapperBase;
      MonHandoff->UsbDbgSmmuBase    = Params->UsbDebug.SmmuBase;
      MonHandoff->UsbDbgIrq         = Params->UsbDebug.Irq;
      MonHandoff->UsbDbgStreamId    = Params->UsbDebug.StreamId;
      MonHandoff->UsbDbgFlags       = Params->UsbDebug.Flags | AC_MONITOR_USBDBG_FLAG_ENABLED;

      if ((Params->UsbDebug.InitOpCount > 0U) && (Params->UsbDebug.InitOps != NULL)) {
        UINT32 MaxOps = (UINT32)((AC_HANDOFF_PAGE_SIZE - 0x400ULL) / sizeof (AC_MONITOR_MMIO_OP));
        UINT32 OpCnt  = (Params->UsbDebug.InitOpCount <= MaxOps) ? Params->UsbDebug.InitOpCount : MaxOps;
        UINT64 OpsPa  = MonHandoffPhys + 0x400ULL;

        CopyMem ((VOID *)(UINTN)OpsPa, Params->UsbDebug.InitOps, (UINTN)OpCnt * sizeof (AC_MONITOR_MMIO_OP));
        MonHandoff->UsbDbgInitOpsPhys  = OpsPa;
        MonHandoff->UsbDbgInitOpsCount = OpCnt;
      }

      Print (L"[5/7] UsbDebug: Base=0x%lx Wrap=0x%lx Smmu=0x%lx Irq=%u Sid=0x%x Ops=%u Flags=0x%x\r\n",
             MonHandoff->UsbDbgBase, MonHandoff->UsbDbgWrapperBase, MonHandoff->UsbDbgSmmuBase, MonHandoff->UsbDbgIrq,
             MonHandoff->UsbDbgStreamId, MonHandoff->UsbDbgInitOpsCount, MonHandoff->UsbDbgFlags);
    }

    Print (L"[5/7] Monitor: Base=0x%lx Size=0x%lx Entry=0x%lx Handoff=0x%lx VMMIO=0x%lx\r\n", MonPhysBase,
           MonTotalBytes, JumpEntry, JumpArg0, VmmioPhysBase);
  } else {
    JumpEntry = LoadResult.EntryPhysAddr;
    JumpArg0  = Layout.BootArgsPhysAddr;
    Print (L"[5/7] Monitor: NONE (direct kernel entry=0x%lx)\r\n", JumpEntry);
  }

  //
  // 9b. For SecureLaunch mode without an EL2 Monitor, prepare PE/TZ buffers now.
  //
  if (EffectiveMode == AcHandoffModeSlbounce) {
    if (!HasSlCtx) {
      Status = SlbouncePrepareContext (Params->TcbLaunchRaw, Params->TcbLaunchRawSize, JumpEntry, JumpArg0, &SlCtx);
      if (RETURN_ERROR (Status)) {
        goto Cleanup;
      }

      HasSlCtx = TRUE;
    }

    Print (L"[6/7] SL: TcbPe=0x%lx Ctrl=0x%lx BP=0x%lx Tb=0x%lx Stk=0x%lx\r\n", (UINT64)SlCtx.TcbPePhys,
           (UINT64)SlCtx.ControlPhys, (UINT64)SlCtx.BootParamsPhys, (UINT64)SlCtx.TbRegionPhys,
           (UINT64)SlCtx.PrivateStackPhys);
  }

  //
  // Free temporary heap allocations before exiting UEFI Boot Services.
  //
  AcAdtDestroy (AdtTree);
  AdtTree = NULL;
  if (PciDevices != NULL) {
    FreePool (PciDevices);
    PciDevices = NULL;
  }

  FreePool (AcpiInfo);
  AcpiInfo = NULL;
  if (DecompressedKernel != NULL) {
    FreePool (DecompressedKernel);
    DecompressedKernel = NULL;
  }

  for (UINT32 TcIdx = 0U; TcIdx < TrustCacheModCount; TcIdx++) {
    if (TrustCacheModOwned[TcIdx] && (TrustCacheMods[TcIdx] != NULL)) {
      FreePool (TrustCacheMods[TcIdx]);
      TrustCacheMods[TcIdx]     = NULL;
      TrustCacheModOwned[TcIdx] = FALSE;
    }
  }

  {
    UINT64 CleanKernelSize;

    CleanKernelSize = Layout.TotalRegionSize + AC_HANDOFF_BOOT_SCRATCH_SZ;
    if (CleanKernelSize > MemSize) {
      CleanKernelSize = MemSize;
    }

    if (EffectiveMode == AcHandoffModeSlbounce) {
      SlCtx.KernelCleanStart = Layout.RegionPhysBase;
      SlCtx.KernelCleanSize  = CleanKernelSize;
      SlCtx.MonCleanStart    = MonPhysBase;
      SlCtx.MonCleanSize     = MonTotalBytes;

      //
      // Flush all kernel, post-kernel MMU-off scratch, monitor, and SecureLaunch buffers to PoC
      // before ExitBootServices and again right after ExitBootServices inside SlbounceExecuteLaunch.
      //
      AcHandoffCleanDcacheRange (Layout.RegionPhysBase, CleanKernelSize);
      AcHandoffFlushIcacheRange (Layout.KernelPhysAddr, Layout.KernelImageSize);
      if ((MonPhysBase != 0ULL) && (MonTotalBytes > 0ULL)) {
        AcHandoffCleanDcacheRange (MonPhysBase, MonTotalBytes);
        AcHandoffFlushIcacheRange (MonPhysBase, MonTotalBytes);
      }

      AcHandoffCleanDcacheRange ((UINT64)SlCtx.TcbPePhys, (UINT64)SlCtx.TcbPePages * 0x1000ULL);
      AcHandoffCleanDcacheRange ((UINT64)SlCtx.ControlPhys, (UINT64)SlCtx.ControlPages * 0x1000ULL);
      AcHandoffCleanDcacheRange ((UINT64)SlCtx.BootParamsPhys, AC_SL_BOOT_PARAMS_SZ);
      AcHandoffCleanDcacheRange ((UINT64)SlCtx.TbRegionPhys, AC_SL_TB_REGION_SIZE);
    }

    Print (L"[7/7] CurrentEL=%u Mode=%s: Exiting UEFI BootServices...\r\n", (UINT32)CurrentEl,
           (EffectiveMode == AcHandoffModeSlbounce) ? L"Slbounce" : L"Direct");

    //
    // 10. Exit UEFI Boot Services and perform EL2 handoff (Direct or SecureLaunch).
    //
    EfiStatus = ExitUefiBootServices ((EFI_HANDLE)ImageHandle);
    if (EFI_ERROR (EfiStatus)) {
      Print (L"ExitBootServices failed: %r\r\n", EfiStatus);
      return RETURN_ABORTED;
    }

    if (EffectiveMode == AcHandoffModeSlbounce) {
      SlbounceDispatchOnPrivateStack (&SlCtx);
      return RETURN_ABORTED;
    }

    AcHandoffDirectJump (JumpEntry, JumpArg0, Layout.RegionPhysBase, CleanKernelSize, MonPhysBase, MonTotalBytes);
  }

  return RETURN_ABORTED;

Cleanup:
  if (HasSlCtx) {
    SlbounceFreeContext (&SlCtx);
  }

  if (MonRegionRaw != 0ULL) {
    gBS->FreePages (MonRegionRaw, MonRegionPages);
  }

  if (VmmioRegionRaw != 0ULL) {
    gBS->FreePages (VmmioRegionRaw, VmmioRegionPages);
  }

  if (KernelRegionRaw != 0ULL) {
    gBS->FreePages (KernelRegionRaw, KernelRegionPages);
  }

  if (AdtTree != NULL) {
    AcAdtDestroy (AdtTree);
  }

  if (PciDevices != NULL) {
    FreePool (PciDevices);
  }

  if (AcpiInfo != NULL) {
    FreePool (AcpiInfo);
  }

  if (DecompressedKernel != NULL) {
    FreePool (DecompressedKernel);
  }

  for (UINT32 TcIdx = 0U; TcIdx < TrustCacheModCount; TcIdx++) {
    if (TrustCacheModOwned[TcIdx] && (TrustCacheMods[TcIdx] != NULL)) {
      FreePool (TrustCacheMods[TcIdx]);
    }
  }

  return Status;
}
