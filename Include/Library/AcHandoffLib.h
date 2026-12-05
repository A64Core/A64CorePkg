/** @file
  XNU ARM64 boot_args construction, EL2 Monitor ABI, and UEFI-to-EL2 handoff API.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_HANDOFF_LIB_H_
#define AC_HANDOFF_LIB_H_

#include <Base.h>
#include <Library/AcAcpiLib.h>
#include <Library/AcAdtLib.h>
#include <Library/AcMachoLib.h>

#define AC_HANDOFF_PAGE_SIZE  0x4000ULL
#define AC_HANDOFF_ALIGN_2MB  0x200000ULL
#define AC_HANDOFF_ALIGN_32MB 0x2000000ULL

#define AC_XNU_BOOT_ARGS_REVISION2 2U
#define AC_XNU_BOOT_ARGS_VERSION2  2U
#define AC_XNU_BOOT_LINE_LENGTH    1024U
#define AC_XNU_BOOT_ARGS_SIZE      0x480U

#define AC_MONITOR_IMAGE_MAGIC   0x324C4541U // 'AEL2'
#define AC_MONITOR_IMAGE_VERSION 1U
#define AC_MONITOR_HEADER_SIZE   64U

#define AC_MONITOR_HANDOFF_MAGIC   0x4D343641U // 'A64M'
#define AC_MONITOR_HANDOFF_VERSION 1U
#define AC_MONITOR_MAX_CPUS        16U
#define AC_MONITOR_HANDOFF_SIZE    384U

#define AC_MONITOR_MODE_DIRECT   1U
#define AC_MONITOR_MODE_SLBOUNCE 2U

#define AC_MONITOR_FLAG_PSCI_COMPLIANT (1U << 0)
#define AC_MONITOR_FLAG_PSCI_USE_HVC   (1U << 1)

#define AC_MONITOR_USBDBG_FLAG_ENABLED      (1U << 0)
#define AC_MONITOR_USBDBG_FLAG_WAIT_ON_BOOT (1U << 1)
#define AC_MONITOR_USBDBG_FLAG_QCOM_VBUS    (1U << 2)
#define AC_MONITOR_USBDBG_FLAG_POLL_ONLY    (1U << 3)

#define AC_MONITOR_MMIO_OP_WRITE   0U
#define AC_MONITOR_MMIO_OP_POLL_EQ 1U
#define AC_MONITOR_MMIO_OP_DELAY   2U
#define AC_MONITOR_MMIO_OP_SIZE    24U

#define AC_MONITOR_HVC_PING   0xA64C0001ULL
#define AC_MONITOR_VMMIO_SIZE 0x00200000ULL

#define AC_SL_SMC_ID          0xC3000001U
#define AC_SL_SMC_VERSION     0x10U
#define AC_SL_TZ_VERSION      1U
#define AC_SL_CRT_OFFSET      0x1000U
#define AC_SL_CRT_PAGES_COUNT 0x18U
#define AC_SL_CERT_OFFSET     0x19000U
#define AC_SL_TCG_SIZE        0x2000U
#define AC_SL_TCG_VERSION     2U
#define AC_SL_BOOT_PARAMS_SZ  0x3000U
#define AC_SL_TB_REGION_SIZE  0x2000U
#define AC_SL_TZ_DATA_SIZE    0xC8U

#define AC_TRUST_CACHE_V1_VERSION      1U
#define AC_TRUST_CACHE_V2_VERSION      2U
#define AC_TRUST_CACHE_HEADER_SIZE     24U
#define AC_TRUST_CACHE_UUID_SIZE       16U
#define AC_TRUST_CACHE_CDHASH_SIZE     20U
#define AC_TRUST_CACHE_V1_ENTRY_SIZE   22U
#define AC_TRUST_CACHE_V2_ENTRY_SIZE   24U
#define AC_TRUST_CACHE_MAX_INPUTS      16U
#define AC_TRUST_CACHE_MAX_STATIC_MODS 2U

typedef enum {
  AcSlCmdIsAvailable = 1,
  AcSlCmdAuth        = 2,
  AcSlCmdReserveMem  = 3,
  AcSlCmdLaunch      = 4,
  AcSlCmdUnmapAll    = 5
} AC_SL_CMD;

#pragma pack(push, 1)
typedef struct {
  UINT16 A;
  UINT16 B;
  UINT32 Version;
  UINT32 Num;
  UINT32 Pad;
  UINT64 PeData;
  UINT64 PeSize;
  UINT64 ArgData;
  UINT64 ArgSize;
} AC_SL_SMC_PARAMS;

typedef struct {
  UINT64 A;
  UINT64 B;
  UINT64 C;
} AC_SL_DMA_RANGE;

typedef struct {
  UINT64 JumpEntry;
  UINT64 JumpArg0;
  UINT64 Reserved[3];
} AC_SL_TB_DATA;

typedef struct {
  UINT32          Version;
  UINT32          CertOffset;
  UINT32          CertSize;
  UINT32          TcgOffset;
  UINT32          TcgSize;
  UINT32          TcgUsed;
  UINT32          TcgVersion;
  UINT32          Pad1;
  UINT64          ThisSize;
  UINT64          ThisPhys;
  UINT32          CrtOffset;
  UINT32          CrtPagesCount;
  UINT64          BootParams;
  UINT32          BootParamsSize;
  UINT32          Pad2;
  UINT64          TbEntryPoint;
  UINT64          TbVirt;
  UINT64          TbPhys;
  UINT64          TbSize;
  AC_SL_TB_DATA   TbData;
  AC_SL_DMA_RANGE DmaRanges[2];
  UINT32          DmaRangesCount;
  UINT32          Pad3;
} AC_SL_TZ_DATA;
#pragma pack(pop)

typedef struct {
  UINT32 SizeOfHeaders;
  UINT32 SizeOfImage;
  UINT32 ImagePages;
  UINT32 CertFileOffset;
  UINT32 CertSize;
  UINT32 ControlPages;
} AC_SL_PE_INFO;

typedef enum { AcHandoffModeAuto = 0, AcHandoffModeDirect, AcHandoffModeSlbounce } AC_HANDOFF_MODE;

typedef struct {
  UINT64 BaseAddr;
  UINT64 Display;
  UINT64 RowBytes;
  UINT64 Width;
  UINT64 Height;
  UINT64 Depth;
} AC_XNU_BOOT_VIDEO;

typedef struct {
  UINT16            Revision;
  UINT16            Version;
  UINT32            Reserved0;
  UINT64            VirtBase;
  UINT64            PhysBase;
  UINT64            MemSize;
  UINT64            TopOfKernelData;
  AC_XNU_BOOT_VIDEO Video;
  UINT32            MachineType;
  UINT32            Reserved1;
  UINT64            DeviceTreeP;
  UINT32            DeviceTreeLength;
  CHAR8             CommandLine[AC_XNU_BOOT_LINE_LENGTH];
  UINT32            Reserved2;
  UINT64            BootFlags;
  UINT64            MemSizeActual;
} AC_XNU_BOOT_ARGS;

typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT32 HeaderSize;
  UINT32 EntryOffset;
  UINT64 ImageSize;
  UINT64 MemorySize;
  UINT64 Flags;
  UINT64 Reserved[3];
} AC_MONITOR_IMAGE_HEADER;

typedef struct {
  UINT64 Addr;
  UINT32 Mask;
  UINT32 Value;
  UINT32 DelayUs;
  UINT32 Op;
} AC_MONITOR_MMIO_OP;

typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT32 Size;
  UINT32 HandoffMode;
  UINT64 MonitorPhysBase;
  UINT64 MonitorMemorySize;
  UINT64 KernelEntryPhys;
  UINT64 BootArgsPhys;
  UINT64 AdtPhys;
  UINT64 AdtSize;
  UINT64 SerialBase;
  UINT32 SerialType;
  UINT32 GicVersion;
  UINT64 GicdBase;
  UINT64 GicrBase;
  UINT32 CpuCount;
  UINT32 Flags;
  UINT64 BootCpuMpidr;
  UINT64 VirtualMidr;
  UINT64 VirtualMmioBase;
  UINT64 UsbDbgBase;
  UINT64 UsbDbgWrapperBase;
  UINT64 UsbDbgSmmuBase;
  UINT64 UsbDbgInitOpsPhys;
  UINT32 UsbDbgInitOpsCount;
  UINT32 UsbDbgIrq;
  UINT32 UsbDbgStreamId;
  UINT32 UsbDbgFlags;
  UINT64 GicrLength;
  UINT64 SecondaryEntryPhys;
  UINT64 CpuMpidrs[AC_MONITOR_MAX_CPUS];
  UINT32 CpuAdtReg[AC_MONITOR_MAX_CPUS];
} AC_MONITOR_HANDOFF;

typedef struct {
  UINT64 RegionPhysBase;
  UINT64 RegionVirtBase;
  UINT64 KernelPhysAddr;
  UINT64 KernelVirtAddr;
  UINT64 KernelImageSize;
  UINT64 AdtPhysAddr;
  UINT64 AdtVirtAddr;
  UINT64 AdtSize;
  UINT64 BootArgsPhysAddr;
  UINT64 BootArgsVirtAddr;
  UINT64 TopOfKernelData;
  UINT64 TotalRegionSize;
} AC_HANDOFF_LAYOUT;

typedef struct {
  CONST CHAR8 *Name;
  CONST UINT8 *Data;
  UINT32       Size;
} AC_HANDOFF_ADT_PROP;

typedef struct {
  CONST CHAR8               *Path;
  UINT32                     PropertyCount;
  CONST AC_HANDOFF_ADT_PROP *Properties;
} AC_HANDOFF_ADT_NODE;

typedef struct {
  CONST VOID *Data;
  UINTN       Size;
} AC_HANDOFF_TRUST_CACHE;

typedef struct {
  BOOLEAN                   Enabled;
  UINT64                    ControllerBase;
  UINT64                    WrapperBase;
  UINT64                    SmmuBase;
  UINT32                    Irq;
  UINT32                    StreamId;
  UINT32                    Flags;
  UINT32                    InitOpCount;
  CONST AC_MONITOR_MMIO_OP *InitOps;
} AC_HANDOFF_USB_DEBUG;

typedef struct {
  AC_HANDOFF_MODE               Mode;
  CONST CHAR8                  *CommandLine;
  CONST CHAR8                  *BootUuid;
  CONST CHAR8                  *RootMatching;
  CONST CHAR8                  *BootObjectsPath;
  CONST CHAR8                  *OsEnvironment;
  CONST CHAR8                  *SecureBootHashName;
  CONST UINT8                  *SecureBootHashBlob;
  UINT32                        SecureBootHashSize;
  CONST VOID                   *TrustCacheRaw;
  UINTN                         TrustCacheRawSize;
  CONST VOID                   *AuxTrustCacheRaw;
  UINTN                         AuxTrustCacheRawSize;
  UINT32                        ExtraTrustCacheCount;
  CONST AC_HANDOFF_TRUST_CACHE *ExtraTrustCaches;
  UINT64                        Slide;
  UINT64                        VirtualMidr;
  CONST VOID                   *TcbLaunchRaw;
  UINTN                         TcbLaunchRawSize;
  BOOLEAN                       VideoOverride;
  AC_XNU_BOOT_VIDEO             VideoOverrideInfo;
  UINT32                        VideoRotation;
  UINT32                        VideoScale;
  UINT32                        KernelPatchCount;
  CONST AC_MACHO_PATCH_SPEC    *KernelPatches;
  UINT32                        KernelAddCount;
  CONST AC_MACHO_KEXT_INPUT    *KernelAdds;
  BOOLEAN                       TranslateGxfToHvc;
  BOOLEAN                       AllowKernelVfsMount;
  BOOLEAN                       DisableAksSepWait;
  BOOLEAN                       EnableUserPatchHook;
  UINT32                        AdtAddCount;
  CONST AC_HANDOFF_ADT_NODE    *AdtAdds;
  UINT32                        AdtDeleteCount;
  CONST CHAR8 * CONST * AdtDeletes;
  UINT32                    NvramAddCount;
  CONST AC_ADT_NVRAM_ENTRY *NvramAdds;
  UINT32                    NvramDeleteCount;
  CONST CHAR8 * CONST * NvramDeletes;
  AC_ADT_PLATFORM_INFO Platform;
  AC_HANDOFF_USB_DEBUG UsbDebug;
} AC_HANDOFF_UEFI_PARAMS;

/**
  Validate an A64CoreMonitor raw binary image and extract its header.

  @param[in]  RawData    Pointer to raw A64CoreMonitor.bin bytes.
  @param[in]  RawSize    Size of RawData in bytes.
  @param[out] HeaderOut  Receives validated image header.

  @retval RETURN_SUCCESS            Monitor image header is valid.
  @retval RETURN_INVALID_PARAMETER  Truncated or malformed header.
  @retval RETURN_UNSUPPORTED        Unsupported monitor image version.
**/
RETURN_STATUS
EFIAPI
AcHandoffValidateMonitorImage (IN CONST VOID *RawData, IN UINTN RawSize, OUT AC_MONITOR_IMAGE_HEADER *HeaderOut);

/**
  Compute 16 KiB-aligned contiguous physical and virtual layout for Kernel, ADT,
  and boot_args.

  @param[in]  RegionPhysBase   Physical base address for the contiguous region (16 KiB aligned).
  @param[in]  KernelLowestVm   Unslid lowest virtual address of the Mach-O kernel.
  @param[in]  KernelImageSize  Page-aligned kernel image footprint in bytes.
  @param[in]  Slide            Optional KASLR slide added to virtual base.
  @param[in]  AdtSize          Serialized ADT length in bytes.
  @param[out] LayoutOut        Receives computed layout offsets and bounds.

  @retval RETURN_SUCCESS            Layout computed cleanly.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments, misaligned base, or integer overflow.
**/
RETURN_STATUS
EFIAPI
AcHandoffComputeLayout (IN UINT64 RegionPhysBase, IN UINT64 KernelLowestVm, IN UINT64 KernelImageSize, IN UINT64 Slide,
                        IN UINT64 AdtSize, OUT AC_HANDOFF_LAYOUT *LayoutOut);

/**
  Populate an XNU ARM64 boot_args structure from a computed layout and platform parameters.
**/
RETURN_STATUS
EFIAPI
AcHandoffBuildBootArgs (IN CONST AC_HANDOFF_LAYOUT *Layout, IN UINT64 MemSize,
                        IN CONST AC_XNU_BOOT_VIDEO *Video OPTIONAL, IN CONST CHAR8 *CommandLine OPTIONAL,
                        OUT AC_XNU_BOOT_ARGS *BootArgsOut);

/**
  Populate an AC_MONITOR_HANDOFF structure for A64CoreMonitor EL2 entry.
**/
RETURN_STATUS
EFIAPI
AcHandoffBuildMonitorHandoff (IN UINT32 HandoffMode, IN UINT64 MonitorPhysBase, IN UINT64 MonitorMemorySize,
                              IN UINT64 KernelEntryPhys, IN CONST AC_HANDOFF_LAYOUT *Layout,
                              IN CONST AC_ACPI_PLATFORM_INFO *Acpi OPTIONAL, IN UINT64 BootCpuMpidr,
                              IN UINT64 VirtualMidr, OUT AC_MONITOR_HANDOFF *HandoffOut);

/**
  Inspect and validate an ARM64 Windows Boot Application PE image (e.g. tcblaunch.exe)
  for Qualcomm SecureLaunch, extracting Authenticode certificate bounds and page counts.
**/
RETURN_STATUS
EFIAPI
AcHandoffSlbounceInspectPe (IN CONST VOID *RawData, IN UINTN RawSize, OUT AC_SL_PE_INFO *PeInfoOut);

/**
  Load a validated ARM64 PE image into a zero-initialized buffer without relocating it,
  preserving raw header and section bytes for SecureLaunch signature verification.
**/
RETURN_STATUS
EFIAPI
AcHandoffSlbounceLoadPe (IN CONST VOID *RawData, IN UINTN RawSize, IN CONST AC_SL_PE_INFO *PeInfo, OUT VOID *LoadBuf,
                         IN UINTN LoadBufSize);

/**
  Populate the SecureLaunch control buffer (SMC page, TZ data, CRT workspace, Authenticode
  certificate, TCG log area) and intentionally invalid boot parameters buffer.
**/
RETURN_STATUS
EFIAPI
AcHandoffSlbouncePopulateControl (IN CONST VOID *RawData, IN UINTN RawSize, IN CONST AC_SL_PE_INFO *PeInfo,
                                  OUT VOID *ControlBuf, IN UINT64 ControlBufPhys, IN UINTN ControlBufSize,
                                  OUT VOID *BootParamsBuf, IN UINT64 BootParamsPhys, IN UINTN BootParamsSize,
                                  IN UINT64 TbEntryPhys, IN UINT64 TbSize, IN UINT64 JumpEntry, IN UINT64 JumpArg0,
                                  OUT AC_SL_SMC_PARAMS **SmcParamsOut, OUT AC_SL_TZ_DATA **TzDataOut);

/**
  Merge one or more raw TrustCache v1/v2 payloads into a single strictly ascending,
  deduplicated TrustCache v2 payload.

  When OutBuf is NULL or *OutSize is smaller than the upper-bound output size,
  *OutSize is updated to the required buffer size and RETURN_BUFFER_TOO_SMALL is
  returned. On success, *OutSize is updated to the exact deduplicated payload size.

  @param[in]     Modules      Array of raw TrustCache v1/v2 payload views.
  @param[in]     ModuleCount  Number of entries in Modules (1..AC_TRUST_CACHE_MAX_INPUTS).
  @param[out]    OutBuf       Optional destination buffer for the merged v2 payload.
  @param[in,out] OutSize      On input, OutBuf capacity in bytes; on output, required
                              or actual merged payload size in bytes.

  @retval RETURN_SUCCESS            Merged TrustCache v2 payload written to OutBuf.
  @retval RETURN_BUFFER_TOO_SMALL   OutBuf is NULL or smaller than *OutSize.
  @retval RETURN_INVALID_PARAMETER  Malformed input size, zero ModuleCount, or overflow.
  @retval RETURN_UNSUPPORTED        Input module version is neither v1 nor v2.
**/
RETURN_STATUS
EFIAPI
AcHandoffMergeTrustCaches (IN CONST AC_HANDOFF_TRUST_CACHE *Modules, IN UINT32 ModuleCount, OUT VOID *OutBuf OPTIONAL,
                           IN OUT UINTN *OutSize);

/**
  Execute full UEFI boot pipeline: unpack IMG4, inspect/load Mach-O kernelcache,
  parse ACPI, synthesize ADT, load optional EL2 Monitor, ExitBootServices, and
  jump into EL2 (Direct or SecureLaunch mode).
**/
RETURN_STATUS
EFIAPI
AcHandoffBootUefi (IN VOID *ImageHandle, IN CONST VOID *KernelRaw, IN UINTN KernelRawSize,
                   IN CONST VOID *MonitorRaw OPTIONAL, IN UINTN MonitorRawSize,
                   IN CONST AC_HANDOFF_UEFI_PARAMS *Params);

#endif // AC_HANDOFF_LIB_H_
