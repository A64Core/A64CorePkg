/** @file
  Public Apple XML Plist parser and A64Core configuration API.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#ifndef AC_CONFIGURATION_LIB_H_
#define AC_CONFIGURATION_LIB_H_

#include <Base.h>

#define AC_CONFIG_MAX_PATH_SIZE    256U
#define AC_CONFIG_MAX_ARGS_SIZE    256U
#define AC_CONFIG_MAX_IDENT_SIZE   128U
#define AC_CONFIG_MAX_BASE_SIZE    128U
#define AC_CONFIG_MAX_COMMENT_SIZE 128U
#define AC_CONFIG_MAX_ARCH_SIZE    16U
#define AC_CONFIG_MAX_VER_SIZE     32U

typedef VOID *(EFIAPI *AC_CONFIG_ALLOC_POOL) (IN VOID *Context, IN UINTN AllocationSize);

typedef VOID (EFIAPI *AC_CONFIG_FREE_POOL) (IN VOID *Context, IN VOID *Buffer);

typedef struct {
  VOID                *Context;
  AC_CONFIG_ALLOC_POOL AllocatePool;
  AC_CONFIG_FREE_POOL  FreePool;
} AC_CONFIG_MEM_OPS;

typedef enum {
  AcPlistTypeDict = 0,
  AcPlistTypeArray,
  AcPlistTypeString,
  AcPlistTypeInteger,
  AcPlistTypeBoolean,
  AcPlistTypeData
} AC_PLIST_TYPE;

typedef struct _AC_PLIST_NODE AC_PLIST_NODE;

typedef struct {
  CHAR8         *Key;
  AC_PLIST_NODE *Value;
} AC_PLIST_DICT_ENTRY;

struct _AC_PLIST_NODE {
  AC_PLIST_TYPE Type;
  union {
    struct {
      UINTN                Count;
      UINTN                Capacity;
      AC_PLIST_DICT_ENTRY *Entries;
    } Dict;
    struct {
      UINTN           Count;
      UINTN           Capacity;
      AC_PLIST_NODE **Items;
    } Array;
    struct {
      CHAR8 *Value;
      UINTN  Length;
    } String;
    INT64   Integer;
    BOOLEAN Boolean;
    struct {
      UINT8 *Bytes;
      UINTN  Size;
    } Data;
  } u;
};

typedef struct {
  CHAR8   Path[AC_CONFIG_MAX_PATH_SIZE];
  CHAR8   Arguments[AC_CONFIG_MAX_ARGS_SIZE];
  BOOLEAN Enabled;
} AC_UEFI_DRIVER_ENTRY;

typedef struct {
  BOOLEAN               ConnectDrivers;
  UINT32                DriverCount;
  AC_UEFI_DRIVER_ENTRY *Drivers;
} AC_UEFI_CONFIG;

typedef enum { AcBootHandoffAuto = 0, AcBootHandoffDirect, AcBootHandoffSlbounce } AC_BOOT_HANDOFF_MODE;

typedef struct {
  AC_BOOT_HANDOFF_MODE HandoffMode;
  CHAR8                MonitorPath[AC_CONFIG_MAX_PATH_SIZE];
  CHAR8                TcbLaunchPath[AC_CONFIG_MAX_PATH_SIZE];
} AC_BOOT_CONFIG;

typedef struct {
  CHAR8   Name[AC_CONFIG_MAX_IDENT_SIZE];
  UINT8  *Data;
  UINT32  Size;
  BOOLEAN IsString;
} AC_NVRAM_ENTRY;

typedef struct {
  UINT32          AddCount;
  AC_NVRAM_ENTRY *Adds;
  UINT32          DeleteCount;
  CHAR8 (*Deletes)[AC_CONFIG_MAX_IDENT_SIZE];
} AC_NVRAM_CONFIG;

typedef struct {
  BOOLEAN Override;
  UINT64  BaseAddress;
  UINT32  Width;
  UINT32  Height;
  UINT32  RowBytes;
  UINT32  Rotation;
  UINT32  Scale;
} AC_VIDEO_CONFIG;

typedef struct {
  CHAR8   Arch[AC_CONFIG_MAX_ARCH_SIZE];
  CHAR8   Base[AC_CONFIG_MAX_BASE_SIZE];
  CHAR8   Comment[AC_CONFIG_MAX_COMMENT_SIZE];
  UINT32  Count;
  BOOLEAN Enabled;
  UINT8  *Find;
  UINT32  FindSize;
  CHAR8   Identifier[AC_CONFIG_MAX_IDENT_SIZE];
  UINT32  Limit;
  UINT8  *Mask;
  UINT32  MaskSize;
  CHAR8   MaxKernel[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   MinKernel[AC_CONFIG_MAX_VER_SIZE];
  UINT8  *Replace;
  UINT32  ReplaceSize;
  UINT8  *ReplaceMask;
  UINT32  ReplaceMaskSize;
  UINT32  Skip;
} AC_KERNEL_PATCH_ENTRY;

typedef struct {
  CHAR8   Arch[AC_CONFIG_MAX_ARCH_SIZE];
  CHAR8   BundlePath[AC_CONFIG_MAX_PATH_SIZE];
  CHAR8   Comment[AC_CONFIG_MAX_COMMENT_SIZE];
  BOOLEAN Enabled;
  CHAR8   ExecutablePath[AC_CONFIG_MAX_PATH_SIZE];
  CHAR8   MaxKernel[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   MinKernel[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   PlistPath[AC_CONFIG_MAX_PATH_SIZE];
} AC_KERNEL_ADD_ENTRY;

typedef struct {
  CHAR8   Path[AC_CONFIG_MAX_PATH_SIZE];
  BOOLEAN Enabled;
} AC_KERNEL_TRUST_CACHE_ENTRY;

typedef struct {
  BOOLEAN TranslateGxfToHvc;
  BOOLEAN AllowKernelVfsMount;
  BOOLEAN DisableAksSepWait;
  BOOLEAN EnableUserPatchHook;
} AC_KERNEL_QUIRKS;

typedef struct {
  UINT32                       AddCount;
  AC_KERNEL_ADD_ENTRY         *Adds;
  UINT32                       PatchCount;
  AC_KERNEL_PATCH_ENTRY       *Patches;
  UINT32                       TrustCacheCount;
  AC_KERNEL_TRUST_CACHE_ENTRY *TrustCaches;
  AC_KERNEL_QUIRKS             Quirks;
} AC_KERNEL_CONFIG;

typedef struct {
  CHAR8  Name[AC_CONFIG_MAX_IDENT_SIZE];
  UINT8 *Data;
  UINT32 Size;
} AC_ADT_OVERLAY_PROP;

typedef struct {
  CHAR8                Path[AC_CONFIG_MAX_PATH_SIZE];
  UINT32               PropertyCount;
  AC_ADT_OVERLAY_PROP *Properties;
} AC_ADT_OVERLAY_NODE;

typedef struct {
  CHAR8   Path[AC_CONFIG_MAX_PATH_SIZE];
  CHAR8   Property[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   File[AC_CONFIG_MAX_PATH_SIZE];
  BOOLEAN Enabled;
} AC_ADT_FILE_ENTRY;

typedef struct {
  UINT32               AddCount;
  AC_ADT_OVERLAY_NODE *Adds;
  UINT32               DeleteCount;
  CHAR8 (*Deletes)[AC_CONFIG_MAX_PATH_SIZE];
  UINT32             FileCount;
  AC_ADT_FILE_ENTRY *Files;
} AC_ADT_OVERLAY_CONFIG;

typedef struct {
  CHAR8   Model[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   Compatible[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   ArmIoCompatible[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   TargetType[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   ProductName[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   ProductDescription[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   SerialNumber[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   MlbSerialNumber[AC_CONFIG_MAX_VER_SIZE];
  CHAR8   PlatformUuid[64];
  BOOLEAN HasChipId;
  UINT32  ChipId;
  BOOLEAN HasUniqueChipId;
  UINT64  UniqueChipId;
  BOOLEAN HasBoardId;
  UINT32  BoardId;
  BOOLEAN HasChipRevision;
  UINT32  ChipRevision;
  BOOLEAN HasSecurityDomain;
  UINT32  SecurityDomain;
  BOOLEAN HasChipEpoch;
  UINT32  ChipEpoch;
  BOOLEAN HasProductionStatus;
  BOOLEAN ProductionStatus;
  BOOLEAN HasSecurityMode;
  BOOLEAN SecurityMode;
  BOOLEAN HasMixNMatchPrevention;
  BOOLEAN MixNMatchPrevention;
  BOOLEAN HasInternalUseOnly;
  BOOLEAN InternalUseOnly;
  BOOLEAN HasEngineeringUseOnly;
  BOOLEAN EngineeringUseOnly;
  BOOLEAN HasResearchEnabled;
  BOOLEAN ResearchEnabled;
  CHAR8   FirmwareVersion[AC_CONFIG_MAX_IDENT_SIZE];
  CHAR8   IBootBuildVariant[AC_CONFIG_MAX_VER_SIZE];
  BOOLEAN DebugEnabled;
  CHAR8   CryptoHashMethod[AC_CONFIG_MAX_VER_SIZE];
  BOOLEAN HasUdidVersion;
  UINT32  UdidVersion;
} AC_PLATFORM_CONFIG;

typedef struct {
  UINT64 Addr;
  UINT32 Mask;
  UINT32 Value;
  UINT32 DelayUs;
  UINT32 Op;
} AC_DEBUG_MMIO_OP;

typedef struct {
  BOOLEAN           Enabled;
  UINT64            ControllerBase;
  UINT64            WrapperBase;
  UINT64            SmmuBase;
  UINT32            Irq;
  UINT32            StreamId;
  BOOLEAN           WaitOnBoot;
  UINT32            Flags;
  UINT32            InitOpCount;
  AC_DEBUG_MMIO_OP *InitOps;
} AC_USB_DEBUG_CONFIG;

typedef struct {
  AC_USB_DEBUG_CONFIG UsbDebug;
} AC_DEBUG_CONFIG;

typedef struct {
  AC_CONFIG_MEM_OPS     MemOps;
  AC_UEFI_CONFIG        Uefi;
  AC_BOOT_CONFIG        Boot;
  AC_NVRAM_CONFIG       Nvram;
  AC_VIDEO_CONFIG       Video;
  AC_KERNEL_CONFIG      Kernel;
  AC_PLATFORM_CONFIG    Platform;
  AC_ADT_OVERLAY_CONFIG Adt;
  AC_DEBUG_CONFIG       Debug;
} AC_GLOBAL_CONFIG;

/**
  Parse an Apple XML Plist v1.0 document from memory into a DOM tree.

  @param[in]  MemOps      Memory allocation callbacks.
  @param[in]  XmlBuffer   Pointer to UTF-8 XML bytes.
  @param[in]  XmlSize     Length of XmlBuffer in bytes.
  @param[out] RootNode    Receives the parsed root plist node.

  @retval RETURN_SUCCESS           Document parsed successfully.
  @retval RETURN_INVALID_PARAMETER Malformed XML or invalid arguments.
  @retval RETURN_OUT_OF_RESOURCES  Memory allocation failure.
**/
RETURN_STATUS
EFIAPI
AcPlistParse (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST VOID *XmlBuffer, IN UINTN XmlSize,
              OUT AC_PLIST_NODE **RootNode);

/**
  Recursively free a plist DOM tree returned by AcPlistParse.

  @param[in] MemOps    Memory allocation callbacks used during AcPlistParse.
  @param[in] RootNode  Root node to free.
**/
VOID EFIAPI AcPlistFree (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN AC_PLIST_NODE *RootNode);

/**
  Look up a child value by key in a plist dictionary node.

  @param[in] DictNode  Plist node of type AcPlistTypeDict.
  @param[in] Key       Case-sensitive UTF-8 key name.

  @return Matching value node, or NULL if not found.
**/
CONST AC_PLIST_NODE *EFIAPI AcPlistDictGet (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key);

/**
  Look up a string value by key in a plist dictionary node.

  @param[in] DictNode  Plist node of type AcPlistTypeDict.
  @param[in] Key       Key name.

  @return NUL-terminated UTF-8 string, or NULL if missing or wrong type.
**/
CONST CHAR8 *EFIAPI AcPlistDictGetString (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key);

/**
  Look up a boolean value by key in a plist dictionary node.

  @param[in]  DictNode  Plist node of type AcPlistTypeDict.
  @param[in]  Key       Key name.
  @param[out] Value     Receives the boolean value when found.

  @retval TRUE   Key exists with boolean type.
  @retval FALSE  Missing or wrong type.
**/
BOOLEAN
EFIAPI
AcPlistDictGetBoolean (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT BOOLEAN *Value);

/**
  Look up an integer value by key in a plist dictionary node.

  @param[in]  DictNode  Plist node of type AcPlistTypeDict.
  @param[in]  Key       Key name.
  @param[out] Value     Receives the signed 64-bit integer when found.

  @retval TRUE   Key exists with integer type.
  @retval FALSE  Missing or wrong type.
**/
BOOLEAN
EFIAPI
AcPlistDictGetInteger (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT INT64 *Value);

/**
  Look up a raw binary data value by key in a plist dictionary node.

  @param[in]  DictNode  Plist node of type AcPlistTypeDict.
  @param[in]  Key       Key name.
  @param[out] DataOut   Receives pointer to decoded bytes (may be NULL if empty).
  @param[out] SizeOut   Receives decoded byte length.

  @retval TRUE   Key exists with data type.
  @retval FALSE  Missing or wrong type.
**/
BOOLEAN
EFIAPI
AcPlistDictGetData (IN CONST AC_PLIST_NODE *DictNode, IN CONST CHAR8 *Key, OUT CONST UINT8 **DataOut,
                    OUT UINTN *SizeOut);

/**
  Initialize AC_GLOBAL_CONFIG with default values.

  @param[in]  MemOps  Memory allocation callbacks.
  @param[out] Config  Configuration structure to initialize.
**/
VOID EFIAPI AcConfigInitDefaults (IN CONST AC_CONFIG_MEM_OPS *MemOps, OUT AC_GLOBAL_CONFIG *Config);

/**
  Parse a config.plist XML buffer into AC_GLOBAL_CONFIG.

  @param[in]  MemOps      Memory allocation callbacks.
  @param[in]  XmlBuffer   Pointer to config.plist bytes.
  @param[in]  XmlSize     Length of XmlBuffer in bytes.
  @param[out] Config      Receives the parsed configuration.

  @retval RETURN_SUCCESS           Configuration parsed successfully.
  @retval RETURN_INVALID_PARAMETER Invalid XML or root is not a dictionary.
  @retval RETURN_OUT_OF_RESOURCES  Memory allocation failure.
**/
RETURN_STATUS
EFIAPI
AcConfigParse (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST VOID *XmlBuffer, IN UINTN XmlSize,
               OUT AC_GLOBAL_CONFIG *Config);

/**
  Release dynamic allocations owned by AC_GLOBAL_CONFIG.

  @param[in,out] Config  Configuration structure to clean up.
**/
VOID EFIAPI AcConfigFree (IN OUT AC_GLOBAL_CONFIG *Config);

#endif // AC_CONFIGURATION_LIB_H_
