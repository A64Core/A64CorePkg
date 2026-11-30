/** @file
  ARM64 / ARM64e Mach-O kernelcache parser and physical memory loader.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_MACHO_LIB_H_
#define AC_MACHO_LIB_H_

#include <Base.h>

#define AC_MACHO_PAGE_SIZE 0x4000ULL

#define AC_MACHO_CPU_TYPE_ARM64       0x0100000CU
#define AC_MACHO_CPU_SUBTYPE_MASK     0x00FFFFFFU
#define AC_MACHO_CPU_SUBTYPE_ARM64_V8 1U
#define AC_MACHO_CPU_SUBTYPE_ARM64E   2U

#define AC_MACHO_FILETYPE_EXECUTE     0x2U
#define AC_MACHO_FILETYPE_KEXT_BUNDLE 0xBU
#define AC_MACHO_FILETYPE_FILESET     0xCU

#define AC_MACHO_CHAINED_PTR_NONE            0U
#define AC_MACHO_CHAINED_PTR_ARM64E_KERNEL   7U
#define AC_MACHO_CHAINED_PTR_64_KERNEL_CACHE 8U

typedef struct {
  UINT32  CpuType;
  UINT32  CpuSubType;
  UINT32  FileType;
  UINT32  Flags;
  UINT32  SegmentCount;
  UINT32  FilesetEntryCount;
  UINT64  LowestVmAddr;
  UINT64  HighestVmAddr;
  UINT64  ImageSize;
  BOOLEAN HasEntryPoint;
  UINT64  EntryVmAddr;
  BOOLEAN HasChainedFixups;
  UINT32  ChainedFixupsFileOff;
  UINT32  ChainedFixupsSize;
  UINT16  ChainedPointerFormat;
} AC_MACHO_IMAGE_INFO;

typedef struct {
  UINT64 PhysicalBase;
  UINT64 VirtualBase;
  UINT64 ImageSize;
  UINT64 Slide;
  UINT64 EntryVmAddr;
  UINT64 EntryPhysAddr;
} AC_MACHO_LOAD_RESULT;

typedef struct {
  CHAR8  SegName[17];
  UINT64 VmAddr;
  UINT64 VmSize;
  UINT64 FileOff;
  UINT64 FileSize;
  UINT32 MaxProt;
  UINT32 InitProt;
  UINT32 NumSects;
  UINT32 Flags;
} AC_MACHO_SEGMENT_INFO;

typedef struct {
  CHAR8  SectName[17];
  CHAR8  SegName[17];
  UINT64 Addr;
  UINT64 Size;
  UINT32 Offset;
  UINT32 Align;
  UINT32 Flags;
} AC_MACHO_SECTION_INFO;

typedef struct {
  UINT64 VmAddr;
  UINT64 FileOff;
  CHAR8  EntryId[128];
} AC_MACHO_FILESET_ENTRY_INFO;

typedef struct {
  UINT32 Major;
  UINT32 Minor;
  UINT32 Patch;
} AC_MACHO_KERNEL_VERSION;

typedef struct {
  CONST CHAR8 *Identifier;
  CONST CHAR8 *Arch;
  CONST CHAR8 *Base;
  CONST CHAR8 *MinKernel;
  CONST CHAR8 *MaxKernel;
  CONST UINT8 *Find;
  UINT32       FindSize;
  CONST UINT8 *Mask;
  UINT32       MaskSize;
  CONST UINT8 *Replace;
  UINT32       ReplaceSize;
  CONST UINT8 *ReplaceMask;
  UINT32       ReplaceMaskSize;
  UINT32       Count;
  UINT32       Limit;
  UINT32       Skip;
} AC_MACHO_PATCH_SPEC;

/**
  Select an ARM64 (preferring ARM64e) Mach-O slice from a raw image buffer.

  If the input is a single 64-bit Mach-O image, it is returned directly after
  header validation. If the input is a Fat / Universal Mach-O container, the
  best matching ARM64 slice (ARM64e preferred over generic ARM64) is returned.

  @param[in]  ImageData  Pointer to raw Mach-O or Fat image buffer.
  @param[in]  ImageSize  Size of ImageData in bytes.
  @param[out] SliceData  Receives pointer to the selected Mach-O slice inside ImageData.
  @param[out] SliceSize  Receives size of the selected Mach-O slice in bytes.

  @retval RETURN_SUCCESS            A valid ARM64 Mach-O slice was located.
  @retval RETURN_INVALID_PARAMETER  Malformed header or invalid arguments.
  @retval RETURN_UNSUPPORTED        No compatible ARM64 slice was found.
**/
RETURN_STATUS
EFIAPI
AcMachoSelectSlice (IN CONST VOID *ImageData, IN UINTN ImageSize, OUT CONST VOID **SliceData, OUT UINTN *SliceSize);

/**
  Inspect a 64-bit ARM64 Mach-O slice and validate its segments, entry point,
  and optional chained fixups metadata.

  @param[in]  SliceData  Pointer to a 64-bit ARM64 Mach-O slice.
  @param[in]  SliceSize  Size of SliceData in bytes.
  @param[out] Info       Receives parsed image layout and metadata.

  @retval RETURN_SUCCESS            The slice is structurally valid.
  @retval RETURN_INVALID_PARAMETER  Malformed header, out-of-bounds segment, or overlap.
  @retval RETURN_UNSUPPORTED        Unsupported architecture or Mach-O file type.
**/
RETURN_STATUS
EFIAPI
AcMachoInspect (IN CONST VOID *SliceData, IN UINTN SliceSize, OUT AC_MACHO_IMAGE_INFO *Info);

/**
  Load a 64-bit ARM64 Mach-O slice into a caller-provided contiguous buffer.

  Mapped segments are placed at (Segment.VmAddr - LowestVmAddr) with all BSS
  regions and inter-segment gaps zero-initialized. Chained fixups metadata is
  preserved intact so XNU can perform early PAC-signed self-relocation.

  @param[in]  SliceData     Pointer to a 64-bit ARM64 Mach-O slice.
  @param[in]  SliceSize     Size of SliceData in bytes.
  @param[in]  LoadPhysBase  Target physical base address corresponding to DstBuffer.
  @param[in]  Slide         Optional virtual KASLR slide (0 for unslid).
  @param[out] DstBuffer     Caller-allocated destination buffer of at least Info.ImageSize bytes.
  @param[in]  DstSize       Size of DstBuffer in bytes.
  @param[out] Result        Receives final loaded address and entry point information.

  @retval RETURN_SUCCESS            Image loaded successfully.
  @retval RETURN_BUFFER_TOO_SMALL   DstSize is smaller than Info.ImageSize.
  @retval RETURN_INVALID_PARAMETER  Invalid slice, missing entry point, or address overflow.
  @retval RETURN_UNSUPPORTED        Unsupported architecture or Mach-O file type.
**/
RETURN_STATUS
EFIAPI
AcMachoLoad (IN CONST VOID *SliceData, IN UINTN SliceSize, IN UINT64 LoadPhysBase, IN UINT64 Slide, OUT VOID *DstBuffer,
             IN UINTN DstSize, OUT AC_MACHO_LOAD_RESULT *Result);

/**
  Find a top-level LC_SEGMENT_64 command by segment name.

  @param[in]  SliceData  Pointer to a 64-bit ARM64 Mach-O slice.
  @param[in]  SliceSize  Size of SliceData in bytes.
  @param[in]  SegName    Null-terminated ASCII segment name (e.g. "__TEXT_EXEC").
  @param[out] Segment    Receives segment metadata on success.

  @retval RETURN_SUCCESS            Segment found.
  @retval RETURN_NOT_FOUND          No matching segment exists.
  @retval RETURN_INVALID_PARAMETER  Malformed Mach-O slice or invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcMachoFindSegment (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *SegName,
                    OUT AC_MACHO_SEGMENT_INFO *Segment);

/**
  Find a section within a named top-level LC_SEGMENT_64 command.

  @param[in]  SliceData  Pointer to a 64-bit ARM64 Mach-O slice.
  @param[in]  SliceSize  Size of SliceData in bytes.
  @param[in]  SegName    Null-terminated ASCII segment name.
  @param[in]  SectName   Null-terminated ASCII section name (e.g. "__text").
  @param[out] Section    Receives section metadata on success.

  @retval RETURN_SUCCESS            Section found.
  @retval RETURN_NOT_FOUND          No matching section exists.
  @retval RETURN_INVALID_PARAMETER  Malformed Mach-O slice or invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcMachoFindSection (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *SegName, IN CONST CHAR8 *SectName,
                    OUT AC_MACHO_SECTION_INFO *Section);

/**
  Find an LC_FILESET_ENTRY command by bundle / entry identifier.

  @param[in]  SliceData  Pointer to a 64-bit ARM64 Mach-O fileset slice.
  @param[in]  SliceSize  Size of SliceData in bytes.
  @param[in]  EntryId    Null-terminated ASCII fileset entry ID (e.g. "com.apple.kernel").
  @param[out] Entry      Receives fileset entry metadata on success.

  @retval RETURN_SUCCESS            Fileset entry found.
  @retval RETURN_NOT_FOUND          No matching fileset entry exists.
  @retval RETURN_INVALID_PARAMETER  Malformed Mach-O slice or invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcMachoFindFilesetEntry (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST CHAR8 *EntryId,
                         OUT AC_MACHO_FILESET_ENTRY_INFO *Entry);

/**
  Extract the Darwin kernel version (Major.Minor.Patch) from a loaded kernel image
  by scanning for the standard "Darwin Kernel Version X.Y.Z:" banner string.

  @param[in]  LoadedBuffer  Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]  LoadedSize    Size of LoadedBuffer in bytes.
  @param[out] VersionOut    Receives parsed Darwin version triple.

  @retval RETURN_SUCCESS            Darwin kernel version parsed cleanly.
  @retval RETURN_NOT_FOUND          Version banner not present in image.
  @retval RETURN_INVALID_PARAMETER  Invalid arguments.
**/
RETURN_STATUS
EFIAPI
AcMachoParseKernelVersion (IN CONST VOID *LoadedBuffer, IN UINTN LoadedSize, OUT AC_MACHO_KERNEL_VERSION *VersionOut);

/**
  Check whether a parsed Darwin kernel version falls within [MinKernel, MaxKernel].
  Empty or NULL bounds are treated as unconstrained.
**/
BOOLEAN
EFIAPI
AcMachoKernelVersionInRange (IN CONST AC_MACHO_KERNEL_VERSION *Version, IN CONST CHAR8 *MinKernel OPTIONAL,
                             IN CONST CHAR8 *MaxKernel OPTIONAL);

/**
  Apply a single OpenCore-compatible binary patch specification in-place to a loaded
  ARM64/ARM64e Mach-O kernel or fileset image.

  @param[in]     SliceData        Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize        Size of SliceData in bytes.
  @param[in,out] LoadedBuffer     Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize       Size of LoadedBuffer in bytes.
  @param[in]     Spec             Patch specification (Identifier, Find/Mask/Replace/ReplaceMask, etc.).
  @param[in]     KernelVersion    Optional parsed Darwin version for MinKernel/MaxKernel gating.
  @param[out]    PatchedCountOut  Optional count of replacements performed.

  @retval RETURN_SUCCESS            Patch evaluated cleanly (check *PatchedCountOut for hit count).
  @retval RETURN_NOT_FOUND          Target Identifier or Base symbol/offset was not found.
  @retval RETURN_INVALID_PARAMETER  Malformed slice, invalid Spec, or mismatched mask sizes.
**/
RETURN_STATUS
EFIAPI
AcMachoApplyPatch (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                   IN CONST AC_MACHO_PATCH_SPEC *Spec, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                   OUT UINT32 *PatchedCountOut OPTIONAL);

/**
  Translate 4-byte aligned Apple GXF instructions (GENTER #imm5 and GEXIT) inside
  executable Mach-O segments into EL2 HVC traps (HVC #0x4700..#0x471F and HVC #0x47FF)
  for virtualization by A64CoreMonitor.

  Only top-level LC_SEGMENT_64 segments with VM_PROT_EXECUTE (InitProt & 0x4) are
  scanned, strictly at 4-byte instruction boundaries.

  @param[in]     SliceData           Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize           Size of SliceData in bytes.
  @param[in,out] LoadedBuffer        Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize          Size of LoadedBuffer in bytes.
  @param[out]    TranslatedCountOut  Optional count of translated instructions.

  @retval RETURN_SUCCESS             Translation completed cleanly.
  @retval RETURN_INVALID_PARAMETER   Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL    LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoTranslateGxfToHvc (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT UINT32 *TranslatedCountOut OPTIONAL);

/**
  Relax the filesystem-type allowlist in the kernel's exported _vfs_mount_at_path
  so prelinked kernel extensions can mount custom read-only virtual filesystems
  during early boot without modifying the sealed root volume.

  @param[in]     SliceData    Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize    Size of SliceData in bytes.
  @param[in,out] LoadedBuffer Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize   Size of LoadedBuffer in bytes.
  @param[out]    PatchedOut   Optional flag set to TRUE if the allowlist was patched.

  @retval RETURN_SUCCESS            Scan completed cleanly (check *PatchedOut).
  @retval RETURN_INVALID_PARAMETER  Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL   LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoAllowKernelVfsMount (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                            IN UINTN LoadedSize, OUT BOOLEAN *PatchedOut OPTIONAL);

/**
  Patch com.apple.driver.AppleSEPKeyStore's AppleKeyStore::sep() lookup so its
  IOService::waitForMatchingService("AppleSEPManager", UINT64_MAX) call uses a
  zero timeout instead of sleeping forever while holding AppleKeyStore's
  IOWorkLoop gate lock on platforms without AppleSEPManager.

  @param[in]     SliceData    Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize    Size of SliceData in bytes.
  @param[in,out] LoadedBuffer Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize   Size of LoadedBuffer in bytes.
  @param[out]    PatchedOut   Optional flag set to TRUE if the timeout was patched.

  @retval RETURN_SUCCESS            Scan completed cleanly (check *PatchedOut).
  @retval RETURN_INVALID_PARAMETER  Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL   LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoDisableAksSepWait (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT BOOLEAN *PatchedOut OPTIONAL);

/**
  Install a thin HVC #0x5FFF forwarding hook into the kernel's EL0/EL1 undefined
  instruction dispatcher so A64CoreMonitor can transparently emulate unsupported
  post-ARMv8.2 instructions (e.g. FEAT_SHA3, FEAT_SHA512) for both kernel and
  userspace before SIGILL or kernel panic.

  @param[in]     SliceData      Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize      Size of SliceData in bytes.
  @param[in,out] LoadedBuffer   Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize     Size of LoadedBuffer in bytes.
  @param[out]    InstalledOut   Optional flag set to TRUE if the hook was installed.

  @retval RETURN_SUCCESS            Scan completed cleanly (check *InstalledOut).
  @retval RETURN_INVALID_PARAMETER  Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL   LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoInstallUndefHvcHook (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                            IN UINTN LoadedSize, OUT BOOLEAN *InstalledOut OPTIONAL);

/**
  Install standard ARMv8.3-PAuth EL0/EL1 boundary hooks so keys-off userspace
  processes (pmap->disable_jop / thread->jop_disabled) can run with PAC disabled
  at EL0 while keeping EL1 kernel PAC enabled on CPUs without Apple APCTL_EL1
  kernel-key override.

  @param[in]     SliceData      Pointer to raw validated 64-bit ARM64 Mach-O slice.
  @param[in]     SliceSize      Size of SliceData in bytes.
  @param[in,out] LoadedBuffer   Loaded Mach-O image buffer produced by AcMachoLoad.
  @param[in]     LoadedSize     Size of LoadedBuffer in bytes.
  @param[out]    InstalledOut   Optional flag set to TRUE if all hooks were installed.

  @retval RETURN_SUCCESS            Scan completed cleanly (check *InstalledOut).
  @retval RETURN_INVALID_PARAMETER  Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL   LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoPatchPauthKeysOff (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize,
                          OUT BOOLEAN *InstalledOut OPTIONAL);

typedef struct {
  CONST CHAR8 *BundlePath;
  CONST CHAR8 *ExecutableRel;
  CONST VOID  *PlistData;
  UINTN        PlistSize;
  CONST VOID  *MachoData;
  UINTN        MachoSize;
  CONST CHAR8 *MinKernel;
  CONST CHAR8 *MaxKernel;
} AC_MACHO_KEXT_INPUT;

typedef struct {
  UINT64 ExtraExecBytes;
  UINT64 ExtraDataBytes;
  UINT64 NewPrelinkInfoSize;
  UINT64 NewLinkeditSize;
  UINT64 NewImageSize;
  UINT32 ActiveKextCount;
} AC_MACHO_KEXT_PLAN;

typedef struct {
  VOID *(EFIAPI *Alloc) (IN VOID *Context, IN UINTN Size);
  VOID (EFIAPI *Free) (IN VOID *Context, IN VOID *Buffer);
  VOID *Context;
} AC_MACHO_MEM_OPS;

/**
  Compute memory footprint and verify feasibility for injecting one or more ARM64e
  MH_KEXT_BUNDLE (or codeless) kexts into an MH_FILESET kernelcache.

  @param[in]  SliceData      Raw validated ARM64e MH_FILESET kernelcache slice.
  @param[in]  SliceSize      Size of SliceData in bytes.
  @param[in]  Kexts          Array of kext inputs to inject.
  @param[in]  KextCount      Number of entries in Kexts.
  @param[in]  KernelVersion  Optional parsed Darwin kernel version for MinKernel/MaxKernel filtering.
  @param[out] PlanOut        Receives required expanded image size and segment deltas.

  @retval RETURN_SUCCESS            Injection plan computed cleanly.
  @retval RETURN_INVALID_PARAMETER  Malformed kernelcache or kext input.
  @retval RETURN_UNSUPPORTED        Non-fileset kernelcache or unsupported kext format.
  @retval RETURN_BUFFER_TOO_SMALL   Insufficient __PRELINK_INFO slack or header load-command slack.
**/
RETURN_STATUS
EFIAPI
AcMachoPlanKextInjection (IN CONST VOID *SliceData, IN UINTN SliceSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts,
                          IN UINT32 KextCount, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                          OUT AC_MACHO_KEXT_PLAN *PlanOut);

/**
  Prelink and inject one or more ARM64e MH_KEXT_BUNDLE (or codeless) kexts in-place
  into a loaded MH_FILESET kernelcache buffer allocated with Plan->NewImageSize bytes.

  Relocates __PRELINK_INFO and __LINKEDIT cleanly, places injected kext text/data into
  expanded __TEXT_EXEC and __DATA, rewrites cross-segment ADRP/B/BL instructions, resolves
  imports against BootKC and previously-injected kexts, converts DYLD_CHAINED_PTR_ARM64E_KERNEL
  fixups to DYLD_CHAINED_PTR_64_KERNEL_CACHE for native XNU runtime PAC signing, appends
  LC_FILESET_ENTRY commands, and updates __PRELINK_INFO/__info XML.

  @param[in]     MemOps           Temporary heap allocation callbacks.
  @param[in]     SliceData        Original validated ARM64e MH_FILESET slice.
  @param[in]     SliceSize        Size of SliceData in bytes.
  @param[in,out] LoadedBuffer     Loaded kernelcache buffer of size >= Plan->NewImageSize.
  @param[in]     LoadedSize       Capacity of LoadedBuffer in bytes.
  @param[in]     Kexts            Array of kext inputs to inject.
  @param[in]     KextCount        Number of entries in Kexts.
  @param[in]     KernelVersion    Optional Darwin kernel version for gating.
  @param[in]     Plan             Plan produced by AcMachoPlanKextInjection.
  @param[out]    InjectedCountOut Optional count of injected kexts.

  @retval RETURN_SUCCESS            All active kexts prelinked and injected cleanly.
  @retval RETURN_NOT_FOUND          An imported symbol or _kmod_info could not be resolved.
  @retval RETURN_INVALID_PARAMETER  Malformed input or inconsistent plan.
  @retval RETURN_OUT_OF_RESOURCES   Temporary allocation failed.
**/
RETURN_STATUS
EFIAPI
AcMachoInjectKexts (IN CONST AC_MACHO_MEM_OPS *MemOps, IN CONST VOID *SliceData, IN UINTN SliceSize,
                    IN OUT VOID *LoadedBuffer, IN UINTN LoadedSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts,
                    IN UINT32 KextCount, IN CONST AC_MACHO_KERNEL_VERSION *KernelVersion OPTIONAL,
                    IN CONST AC_MACHO_KEXT_PLAN *Plan, OUT UINT32 *InjectedCountOut OPTIONAL);

/**
  Dynamically locate the kernel's page code-signing validator (cs_validate_page)
  and wire all call sites to an injected userspace patcher kext exporting
  _ac_user_patcher_cs_validate_page and _ac_user_patcher_orig_cs_validate_page.

  @param[in]     SliceData         Raw validated ARM64e Mach-O kernel slice.
  @param[in]     SliceSize         Size of SliceData in bytes.
  @param[in,out] LoadedBuffer      Loaded kernelcache buffer (after AcMachoInjectKexts).
  @param[in]     LoadedSize        Size of LoadedBuffer in bytes.
  @param[in]     Kexts             Array of kext inputs passed to AcMachoInjectKexts.
  @param[in]     KextCount         Number of entries in Kexts.
  @param[out]    HookedSitesOut    Optional count of hooked cs_validate_page call sites.

  @retval RETURN_SUCCESS            Scan completed cleanly (check *HookedSitesOut).
  @retval RETURN_INVALID_PARAMETER  Malformed slice or invalid arguments.
  @retval RETURN_BUFFER_TOO_SMALL   LoadedSize is smaller than Info.ImageSize.
**/
RETURN_STATUS
EFIAPI
AcMachoInstallUserPatchHook (IN CONST VOID *SliceData, IN UINTN SliceSize, IN OUT VOID *LoadedBuffer,
                             IN UINTN LoadedSize, IN CONST AC_MACHO_KEXT_INPUT *Kexts, IN UINT32 KextCount,
                             OUT UINT32 *HookedSitesOut OPTIONAL);

#endif // AC_MACHO_LIB_H_
