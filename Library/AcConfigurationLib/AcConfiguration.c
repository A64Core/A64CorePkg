/** @file
  A64Core config.plist schema parser (UEFI section).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include "PlistInternal.h"

STATIC
VOID
CopyAsciiTrunc (OUT CHAR8 *Dst, IN UINTN DstSize, IN CONST CHAR8 *Src)
{
  UINTN Len;

  if ((Dst == NULL) || (DstSize == 0U)) {
    return;
  }

  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }

  Len = AsciiStrLen (Src);
  if (Len >= DstSize) {
    Len = DstSize - 1U;
  }

  CopyMem (Dst, Src, Len);
  Dst[Len] = '\0';
}

/**
  Initialize AC_GLOBAL_CONFIG with default values.
**/
VOID EFIAPI
AcConfigInitDefaults (IN CONST AC_CONFIG_MEM_OPS *MemOps, OUT AC_GLOBAL_CONFIG *Config)
{
  if (Config == NULL) {
    return;
  }

  ZeroMem (Config, sizeof (AC_GLOBAL_CONFIG));
  if (MemOps != NULL) {
    CopyMem (&Config->MemOps, MemOps, sizeof (AC_CONFIG_MEM_OPS));
  }

  Config->Uefi.ConnectDrivers = TRUE;
  Config->Uefi.DriverCount    = 0U;
  Config->Uefi.Drivers        = NULL;

  Config->Boot.HandoffMode = AcBootHandoffAuto;
  CopyAsciiTrunc (Config->Boot.MonitorPath, sizeof (Config->Boot.MonitorPath), "Monitor/A64CoreMonitor.bin");
  CopyAsciiTrunc (Config->Boot.TcbLaunchPath, sizeof (Config->Boot.TcbLaunchPath), "TcbLaunch/tcblaunch.exe");

  Config->Nvram.AddCount    = 0U;
  Config->Nvram.Adds        = NULL;
  Config->Nvram.DeleteCount = 0U;
  Config->Nvram.Deletes     = NULL;

  Config->Video.Override    = FALSE;
  Config->Video.BaseAddress = 0ULL;
  Config->Video.Width       = 0U;
  Config->Video.Height      = 0U;
  Config->Video.RowBytes    = 0U;
  Config->Video.Rotation    = 0U;
  Config->Video.Scale       = 1U;

  Config->Kernel.PatchCount = 0U;
  Config->Kernel.Patches    = NULL;

  CopyAsciiTrunc (Config->Platform.Model, sizeof (Config->Platform.Model), "ARM64Generic");
  CopyAsciiTrunc (Config->Platform.Compatible, sizeof (Config->Platform.Compatible), "AppleARM");
  CopyAsciiTrunc (Config->Platform.IBootBuildVariant, sizeof (Config->Platform.IBootBuildVariant), "RELEASE");
  Config->Platform.DebugEnabled = TRUE;
  CopyAsciiTrunc (Config->Platform.CryptoHashMethod, sizeof (Config->Platform.CryptoHashMethod), "sha2-384");
}

STATIC
RETURN_STATUS
DupDataBytes (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST UINT8 *Src, IN UINTN Size, OUT UINT8 **DstOut,
              OUT UINT32 *SizeOut)
{
  UINT8 *Buf;

  *DstOut  = NULL;
  *SizeOut = 0U;

  if ((Src == NULL) || (Size == 0U)) {
    return RETURN_SUCCESS;
  }

  if (Size > MAX_UINT32) {
    return RETURN_INVALID_PARAMETER;
  }

  Buf = (UINT8 *)AcConfigAllocZero (MemOps, Size);
  if (Buf == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  CopyMem (Buf, Src, Size);
  *DstOut  = Buf;
  *SizeOut = (UINT32)Size;
  return RETURN_SUCCESS;
}

/**
  Parse the optional Kernel section (Kernel.Add and Kernel.Patch arrays) from the root plist dictionary.
**/
STATIC
RETURN_STATUS
ParseKernelSection (IN CONST AC_PLIST_NODE *KernelDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST AC_PLIST_NODE *AddNode;
  CONST AC_PLIST_NODE *PatchNode;
  UINTN                Count;
  UINTN                Idx;
  UINT32               OutIdx;

  if ((KernelDict == NULL) || (KernelDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  AddNode = AcPlistDictGet (KernelDict, "Add");
  if ((AddNode != NULL) && (AddNode->Type == AcPlistTypeArray) && (AddNode->u.Array.Count > 0U)) {
    Count = AddNode->u.Array.Count;
    if (Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Kernel.Adds =
      (AC_KERNEL_ADD_ENTRY *)AcConfigAllocZero (&Config->MemOps, Count * sizeof (AC_KERNEL_ADD_ENTRY));
    if (Config->Kernel.Adds == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    OutIdx = 0U;
    for (Idx = 0U; Idx < Count; Idx++) {
      CONST AC_PLIST_NODE *Item;
      AC_KERNEL_ADD_ENTRY *Entry;
      CONST CHAR8         *Str;
      BOOLEAN              Enabled;

      Item = AddNode->u.Array.Items[Idx];
      if ((Item == NULL) || (Item->Type != AcPlistTypeDict)) {
        continue;
      }

      Str = AcPlistDictGetString (Item, "BundlePath");
      if ((Str == NULL) || (Str[0] == '\0')) {
        continue;
      }

      Entry = &Config->Kernel.Adds[OutIdx];
      CopyAsciiTrunc (Entry->BundlePath, sizeof (Entry->BundlePath), Str);

      Str = AcPlistDictGetString (Item, "Arch");
      CopyAsciiTrunc (Entry->Arch, sizeof (Entry->Arch), ((Str != NULL) && (Str[0] != '\0')) ? Str : "Any");

      Str = AcPlistDictGetString (Item, "Comment");
      CopyAsciiTrunc (Entry->Comment, sizeof (Entry->Comment), Str);

      Str = AcPlistDictGetString (Item, "ExecutablePath");
      CopyAsciiTrunc (Entry->ExecutablePath, sizeof (Entry->ExecutablePath), Str);

      Str = AcPlistDictGetString (Item, "PlistPath");
      CopyAsciiTrunc (Entry->PlistPath, sizeof (Entry->PlistPath),
                      ((Str != NULL) && (Str[0] != '\0')) ? Str : "Contents/Info.plist");

      Str = AcPlistDictGetString (Item, "MinKernel");
      CopyAsciiTrunc (Entry->MinKernel, sizeof (Entry->MinKernel), Str);

      Str = AcPlistDictGetString (Item, "MaxKernel");
      CopyAsciiTrunc (Entry->MaxKernel, sizeof (Entry->MaxKernel), Str);

      Enabled = TRUE;
      AcPlistDictGetBoolean (Item, "Enabled", &Enabled);
      Entry->Enabled = Enabled;
      OutIdx++;
    }

    Config->Kernel.AddCount = OutIdx;
  }

  PatchNode = AcPlistDictGet (KernelDict, "Patch");
  if ((PatchNode != NULL) && (PatchNode->Type == AcPlistTypeArray) && (PatchNode->u.Array.Count > 0U)) {
    Count = PatchNode->u.Array.Count;
    if (Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Kernel.Patches =
      (AC_KERNEL_PATCH_ENTRY *)AcConfigAllocZero (&Config->MemOps, Count * sizeof (AC_KERNEL_PATCH_ENTRY));
    if (Config->Kernel.Patches == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    OutIdx = 0U;
    for (Idx = 0U; Idx < Count; Idx++) {
      CONST AC_PLIST_NODE   *Item;
      AC_KERNEL_PATCH_ENTRY *Entry;
      CONST UINT8           *FindBytes;
      UINTN                  FindSize;
      CONST UINT8           *ReplaceBytes;
      UINTN                  ReplaceSize;
      CONST UINT8           *MaskBytes;
      UINTN                  MaskSize;
      CONST UINT8           *ReplaceMaskBytes;
      UINTN                  ReplaceMaskSize;
      CONST CHAR8           *Str;
      INT64                  IntVal;
      BOOLEAN                Enabled;
      RETURN_STATUS          Status;

      Item = PatchNode->u.Array.Items[Idx];
      if ((Item == NULL) || (Item->Type != AcPlistTypeDict)) {
        continue;
      }

      FindBytes    = NULL;
      FindSize     = 0U;
      ReplaceBytes = NULL;
      ReplaceSize  = 0U;
      if (!AcPlistDictGetData (Item, "Find", &FindBytes, &FindSize) ||
          !AcPlistDictGetData (Item, "Replace", &ReplaceBytes, &ReplaceSize) || (FindSize == 0U) ||
          (FindSize != ReplaceSize)) {
        continue;
      }

      MaskBytes = NULL;
      MaskSize  = 0U;
      if (AcPlistDictGetData (Item, "Mask", &MaskBytes, &MaskSize) && (MaskSize != 0U) && (MaskSize != FindSize)) {
        continue;
      }

      ReplaceMaskBytes = NULL;
      ReplaceMaskSize  = 0U;
      if (AcPlistDictGetData (Item, "ReplaceMask", &ReplaceMaskBytes, &ReplaceMaskSize) && (ReplaceMaskSize != 0U) &&
          (ReplaceMaskSize != ReplaceSize)) {
        continue;
      }

      Entry = &Config->Kernel.Patches[OutIdx];

      Str = AcPlistDictGetString (Item, "Arch");
      CopyAsciiTrunc (Entry->Arch, sizeof (Entry->Arch), ((Str != NULL) && (Str[0] != '\0')) ? Str : "Any");

      Str = AcPlistDictGetString (Item, "Base");
      CopyAsciiTrunc (Entry->Base, sizeof (Entry->Base), Str);

      Str = AcPlistDictGetString (Item, "Comment");
      CopyAsciiTrunc (Entry->Comment, sizeof (Entry->Comment), Str);

      Str = AcPlistDictGetString (Item, "Identifier");
      CopyAsciiTrunc (Entry->Identifier, sizeof (Entry->Identifier),
                      ((Str != NULL) && (Str[0] != '\0')) ? Str : "kernel");

      Str = AcPlistDictGetString (Item, "MinKernel");
      CopyAsciiTrunc (Entry->MinKernel, sizeof (Entry->MinKernel), Str);

      Str = AcPlistDictGetString (Item, "MaxKernel");
      CopyAsciiTrunc (Entry->MaxKernel, sizeof (Entry->MaxKernel), Str);

      Enabled = FALSE;
      AcPlistDictGetBoolean (Item, "Enabled", &Enabled);
      Entry->Enabled = Enabled;

      if (AcPlistDictGetInteger (Item, "Count", &IntVal) && (IntVal > 0) && (IntVal <= MAX_UINT32)) {
        Entry->Count = (UINT32)IntVal;
      }

      if (AcPlistDictGetInteger (Item, "Limit", &IntVal) && (IntVal > 0) && (IntVal <= MAX_UINT32)) {
        Entry->Limit = (UINT32)IntVal;
      }

      if (AcPlistDictGetInteger (Item, "Skip", &IntVal) && (IntVal > 0) && (IntVal <= MAX_UINT32)) {
        Entry->Skip = (UINT32)IntVal;
      }

      Status = DupDataBytes (&Config->MemOps, FindBytes, FindSize, &Entry->Find, &Entry->FindSize);
      if (!RETURN_ERROR (Status)) {
        Status = DupDataBytes (&Config->MemOps, ReplaceBytes, ReplaceSize, &Entry->Replace, &Entry->ReplaceSize);
      }

      if (!RETURN_ERROR (Status) && (MaskSize > 0U)) {
        Status = DupDataBytes (&Config->MemOps, MaskBytes, MaskSize, &Entry->Mask, &Entry->MaskSize);
      }

      if (!RETURN_ERROR (Status) && (ReplaceMaskSize > 0U)) {
        Status = DupDataBytes (&Config->MemOps, ReplaceMaskBytes, ReplaceMaskSize, &Entry->ReplaceMask,
                               &Entry->ReplaceMaskSize);
      }

      if (RETURN_ERROR (Status)) {
        Config->Kernel.PatchCount = OutIdx + 1U;
        return Status;
      }

      OutIdx++;
    }

    Config->Kernel.PatchCount = OutIdx;
  }

  {
    CONST AC_PLIST_NODE *TcNode = AcPlistDictGet (KernelDict, "TrustCaches");

    if ((TcNode != NULL) && (TcNode->Type == AcPlistTypeArray) && (TcNode->u.Array.Count > 0U)) {
      Count = TcNode->u.Array.Count;
      if (Count > MAX_UINT32) {
        return RETURN_INVALID_PARAMETER;
      }

      Config->Kernel.TrustCaches = (AC_KERNEL_TRUST_CACHE_ENTRY *)AcConfigAllocZero (
        &Config->MemOps, Count * sizeof (AC_KERNEL_TRUST_CACHE_ENTRY));
      if (Config->Kernel.TrustCaches == NULL) {
        return RETURN_OUT_OF_RESOURCES;
      }

      OutIdx = 0U;
      for (Idx = 0U; Idx < Count; Idx++) {
        CONST AC_PLIST_NODE *Item = TcNode->u.Array.Items[Idx];

        if (Item == NULL) {
          continue;
        }

        if (Item->Type == AcPlistTypeString) {
          if ((Item->u.String.Value == NULL) || (Item->u.String.Value[0] == '\0')) {
            continue;
          }
          CopyAsciiTrunc (Config->Kernel.TrustCaches[OutIdx].Path, sizeof (Config->Kernel.TrustCaches[OutIdx].Path),
                          Item->u.String.Value);
          Config->Kernel.TrustCaches[OutIdx].Enabled = TRUE;
          OutIdx++;
        } else if (Item->Type == AcPlistTypeDict) {
          CONST CHAR8 *Path    = AcPlistDictGetString (Item, "Path");
          BOOLEAN      Enabled = TRUE;

          if ((Path == NULL) || (Path[0] == '\0')) {
            continue;
          }
          AcPlistDictGetBoolean (Item, "Enabled", &Enabled);
          CopyAsciiTrunc (Config->Kernel.TrustCaches[OutIdx].Path, sizeof (Config->Kernel.TrustCaches[OutIdx].Path),
                          Path);
          Config->Kernel.TrustCaches[OutIdx].Enabled = Enabled;
          OutIdx++;
        }
      }

      Config->Kernel.TrustCacheCount = OutIdx;
    }
  }

  {
    CONST AC_PLIST_NODE *QuirksNode = AcPlistDictGet (KernelDict, "Quirks");

    if ((QuirksNode != NULL) && (QuirksNode->Type == AcPlistTypeDict)) {
      AcPlistDictGetBoolean (QuirksNode, "TranslateGxfToHvc", &Config->Kernel.Quirks.TranslateGxfToHvc);
      AcPlistDictGetBoolean (QuirksNode, "AllowKernelVfsMount", &Config->Kernel.Quirks.AllowKernelVfsMount);
      AcPlistDictGetBoolean (QuirksNode, "DisableAksSepWait", &Config->Kernel.Quirks.DisableAksSepWait);
      AcPlistDictGetBoolean (QuirksNode, "EnableUserPatchHook", &Config->Kernel.Quirks.EnableUserPatchHook);
    }
  }

  return RETURN_SUCCESS;
}

/**
  Parse the optional Video section from the root plist dictionary.
**/
STATIC
VOID
ParseVideoSection (IN CONST AC_PLIST_NODE *VideoDict, OUT AC_GLOBAL_CONFIG *Config)
{
  INT64 Val;

  if ((VideoDict == NULL) || (VideoDict->Type != AcPlistTypeDict)) {
    return;
  }

  AcPlistDictGetBoolean (VideoDict, "Override", &Config->Video.Override);

  if (AcPlistDictGetInteger (VideoDict, "BaseAddress", &Val) && (Val > 0)) {
    Config->Video.BaseAddress = (UINT64)Val;
  }

  if (AcPlistDictGetInteger (VideoDict, "Width", &Val) && (Val > 0) && (Val <= MAX_UINT32)) {
    Config->Video.Width = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (VideoDict, "Height", &Val) && (Val > 0) && (Val <= MAX_UINT32)) {
    Config->Video.Height = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (VideoDict, "RowBytes", &Val) && (Val > 0) && (Val <= MAX_UINT32)) {
    Config->Video.RowBytes = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (VideoDict, "Rotation", &Val) && (Val >= 0) && (Val <= 270)) {
    Config->Video.Rotation = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (VideoDict, "Scale", &Val) && (Val >= 1) && (Val <= 4)) {
    Config->Video.Scale = (UINT32)Val;
  }
}

/**
  Parse the optional Platform section from the root plist dictionary.
**/
STATIC
VOID
ParsePlatformSection (IN CONST AC_PLIST_NODE *PlatformDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST CHAR8 *Str;
  INT64        Val;

  if ((PlatformDict == NULL) || (PlatformDict->Type != AcPlistTypeDict)) {
    return;
  }

  Str = AcPlistDictGetString (PlatformDict, "Model");
  if ((Str != NULL) && (Str[0] != '\0')) {
    CopyAsciiTrunc (Config->Platform.Model, sizeof (Config->Platform.Model), Str);
  }

  {
    CONST AC_PLIST_NODE *CompatNode = AcPlistDictGet (PlatformDict, "Compatible");

    if ((CompatNode != NULL) && (CompatNode->Type == AcPlistTypeString) && (CompatNode->u.String.Value != NULL) &&
        (CompatNode->u.String.Value[0] != '\0')) {
      CopyAsciiTrunc (Config->Platform.Compatible, sizeof (Config->Platform.Compatible), CompatNode->u.String.Value);
    } else if ((CompatNode != NULL) && (CompatNode->Type == AcPlistTypeArray) && (CompatNode->u.Array.Count > 0U)) {
      UINTN OutPos = 0U;
      UINTN Idx;

      for (Idx = 0U; Idx < CompatNode->u.Array.Count; Idx++) {
        CONST AC_PLIST_NODE *Item = CompatNode->u.Array.Items[Idx];
        UINTN                Len;

        if ((Item == NULL) || (Item->Type != AcPlistTypeString) || (Item->u.String.Value == NULL) ||
            (Item->u.String.Value[0] == '\0')) {
          continue;
        }
        Len = Item->u.String.Length;
        if ((OutPos > 0U) && ((OutPos + 1U) < sizeof (Config->Platform.Compatible))) {
          Config->Platform.Compatible[OutPos++] = ';';
        }
        if ((OutPos + Len) >= sizeof (Config->Platform.Compatible)) {
          Len = sizeof (Config->Platform.Compatible) - 1U - OutPos;
        }
        if (Len > 0U) {
          CopyMem (Config->Platform.Compatible + OutPos, Item->u.String.Value, Len);
          OutPos += Len;
        }
      }
      if (OutPos > 0U) {
        Config->Platform.Compatible[OutPos] = '\0';
      }
    }
  }

  Str = AcPlistDictGetString (PlatformDict, "ArmIoCompatible");
  if ((Str != NULL) && (Str[0] != '\0')) {
    CopyAsciiTrunc (Config->Platform.ArmIoCompatible, sizeof (Config->Platform.ArmIoCompatible), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "TargetType");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.TargetType, sizeof (Config->Platform.TargetType), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "ProductName");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.ProductName, sizeof (Config->Platform.ProductName), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "ProductDescription");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.ProductDescription, sizeof (Config->Platform.ProductDescription), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "SerialNumber");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.SerialNumber, sizeof (Config->Platform.SerialNumber), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "MlbSerialNumber");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.MlbSerialNumber, sizeof (Config->Platform.MlbSerialNumber), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "PlatformUuid");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.PlatformUuid, sizeof (Config->Platform.PlatformUuid), Str);
  }

  if (AcPlistDictGetInteger (PlatformDict, "ChipId", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasChipId = TRUE;
    Config->Platform.ChipId    = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (PlatformDict, "UniqueChipId", &Val)) {
    Config->Platform.HasUniqueChipId = TRUE;
    Config->Platform.UniqueChipId    = (UINT64)Val;
  }

  if (AcPlistDictGetInteger (PlatformDict, "BoardId", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasBoardId = TRUE;
    Config->Platform.BoardId    = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (PlatformDict, "ChipRevision", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasChipRevision = TRUE;
    Config->Platform.ChipRevision    = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (PlatformDict, "SecurityDomain", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasSecurityDomain = TRUE;
    Config->Platform.SecurityDomain    = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (PlatformDict, "ChipEpoch", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasChipEpoch = TRUE;
    Config->Platform.ChipEpoch    = (UINT32)Val;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "ProductionStatus", &Config->Platform.ProductionStatus)) {
    Config->Platform.HasProductionStatus = TRUE;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "SecurityMode", &Config->Platform.SecurityMode)) {
    Config->Platform.HasSecurityMode = TRUE;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "MixNMatchPrevention", &Config->Platform.MixNMatchPrevention)) {
    Config->Platform.HasMixNMatchPrevention = TRUE;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "InternalUseOnly", &Config->Platform.InternalUseOnly)) {
    Config->Platform.HasInternalUseOnly = TRUE;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "EngineeringUseOnly", &Config->Platform.EngineeringUseOnly)) {
    Config->Platform.HasEngineeringUseOnly = TRUE;
  }

  if (AcPlistDictGetBoolean (PlatformDict, "ResearchEnabled", &Config->Platform.ResearchEnabled)) {
    Config->Platform.HasResearchEnabled = TRUE;
  }

  Str = AcPlistDictGetString (PlatformDict, "FirmwareVersion");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Platform.FirmwareVersion, sizeof (Config->Platform.FirmwareVersion), Str);
  }

  Str = AcPlistDictGetString (PlatformDict, "IBootBuildVariant");
  if ((Str != NULL) && (Str[0] != '\0')) {
    CopyAsciiTrunc (Config->Platform.IBootBuildVariant, sizeof (Config->Platform.IBootBuildVariant), Str);
  }

  AcPlistDictGetBoolean (PlatformDict, "DebugEnabled", &Config->Platform.DebugEnabled);

  Str = AcPlistDictGetString (PlatformDict, "CryptoHashMethod");
  if ((Str != NULL) && (Str[0] != '\0')) {
    CopyAsciiTrunc (Config->Platform.CryptoHashMethod, sizeof (Config->Platform.CryptoHashMethod), Str);
  }

  if (AcPlistDictGetInteger (PlatformDict, "UdidVersion", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Platform.HasUdidVersion = TRUE;
    Config->Platform.UdidVersion    = (UINT32)Val;
  }
}

/**
  Parse the optional Boot section from the root plist dictionary.
**/
STATIC
VOID
ParseBootSection (IN CONST AC_PLIST_NODE *BootDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST CHAR8 *ModeStr;
  CONST CHAR8 *Str;

  if ((BootDict == NULL) || (BootDict->Type != AcPlistTypeDict)) {
    return;
  }

  ModeStr = AcPlistDictGetString (BootDict, "HandoffMode");
  if (ModeStr != NULL) {
    if (AsciiStrCmp (ModeStr, "Direct") == 0) {
      Config->Boot.HandoffMode = AcBootHandoffDirect;
    } else if (AsciiStrCmp (ModeStr, "Slbounce") == 0) {
      Config->Boot.HandoffMode = AcBootHandoffSlbounce;
    } else if (AsciiStrCmp (ModeStr, "Auto") == 0) {
      Config->Boot.HandoffMode = AcBootHandoffAuto;
    }
  }

  Str = AcPlistDictGetString (BootDict, "MonitorPath");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Boot.MonitorPath, sizeof (Config->Boot.MonitorPath), Str);
  }

  Str = AcPlistDictGetString (BootDict, "TcbLaunchPath");
  if (Str != NULL) {
    CopyAsciiTrunc (Config->Boot.TcbLaunchPath, sizeof (Config->Boot.TcbLaunchPath), Str);
  }
}

/**
  Parse the optional NVRAM section (NVRAM.Add flat dictionary and NVRAM.Delete key array).
**/
STATIC
RETURN_STATUS
ParseNvramSection (IN CONST AC_PLIST_NODE *NvramDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST AC_PLIST_NODE *AddDict;
  CONST AC_PLIST_NODE *DelArr;
  UINTN                Idx;
  UINT32               AddOut;
  UINT32               DelOut;
  RETURN_STATUS        Status;

  if ((NvramDict == NULL) || (NvramDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  AddDict = AcPlistDictGet (NvramDict, "Add");
  if ((AddDict != NULL) && (AddDict->Type == AcPlistTypeDict) && (AddDict->u.Dict.Count > 0U)) {
    if (AddDict->u.Dict.Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Nvram.Adds =
      (AC_NVRAM_ENTRY *)AcConfigAllocZero (&Config->MemOps, AddDict->u.Dict.Count * sizeof (AC_NVRAM_ENTRY));
    if (Config->Nvram.Adds == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    AddOut = 0U;
    for (Idx = 0U; Idx < AddDict->u.Dict.Count; Idx++) {
      CONST CHAR8         *VarName = AddDict->u.Dict.Entries[Idx].Key;
      CONST AC_PLIST_NODE *ValNode = AddDict->u.Dict.Entries[Idx].Value;
      AC_NVRAM_ENTRY      *Dst;
      UINT8                IntBuf[8];

      if ((VarName == NULL) || (VarName[0] == '\0') || (ValNode == NULL)) {
        continue;
      }

      Dst = &Config->Nvram.Adds[AddOut];
      CopyAsciiTrunc (Dst->Name, sizeof (Dst->Name), VarName);
      Dst->IsString = FALSE;
      Status        = RETURN_SUCCESS;

      if (ValNode->Type == AcPlistTypeString) {
        CONST CHAR8 *StrVal = (ValNode->u.String.Value != NULL) ? ValNode->u.String.Value : "";
        Dst->IsString       = TRUE;
        Status =
          DupDataBytes (&Config->MemOps, (CONST UINT8 *)StrVal, ValNode->u.String.Length + 1U, &Dst->Data, &Dst->Size);
      } else if (ValNode->Type == AcPlistTypeData) {
        Status = DupDataBytes (&Config->MemOps, ValNode->u.Data.Bytes, ValNode->u.Data.Size, &Dst->Data, &Dst->Size);
      } else if (ValNode->Type == AcPlistTypeInteger) {
        UINT64 UVal = (UINT64)ValNode->u.Integer;
        UINTN  ByteLen;

        if ((ValNode->u.Integer >= 0) && (UVal <= 0xFFFFFFFFULL)) {
          IntBuf[0] = (UINT8)(UVal & 0xFFULL);
          IntBuf[1] = (UINT8)((UVal >> 8) & 0xFFULL);
          IntBuf[2] = (UINT8)((UVal >> 16) & 0xFFULL);
          IntBuf[3] = (UINT8)((UVal >> 24) & 0xFFULL);
          ByteLen   = 4U;
        } else {
          IntBuf[0] = (UINT8)(UVal & 0xFFULL);
          IntBuf[1] = (UINT8)((UVal >> 8) & 0xFFULL);
          IntBuf[2] = (UINT8)((UVal >> 16) & 0xFFULL);
          IntBuf[3] = (UINT8)((UVal >> 24) & 0xFFULL);
          IntBuf[4] = (UINT8)((UVal >> 32) & 0xFFULL);
          IntBuf[5] = (UINT8)((UVal >> 40) & 0xFFULL);
          IntBuf[6] = (UINT8)((UVal >> 48) & 0xFFULL);
          IntBuf[7] = (UINT8)((UVal >> 56) & 0xFFULL);
          ByteLen   = 8U;
        }

        Status = DupDataBytes (&Config->MemOps, IntBuf, ByteLen, &Dst->Data, &Dst->Size);
      } else if (ValNode->Type == AcPlistTypeBoolean) {
        IntBuf[0] = ValNode->u.Boolean ? 1U : 0U;
        IntBuf[1] = 0U;
        IntBuf[2] = 0U;
        IntBuf[3] = 0U;
        Status    = DupDataBytes (&Config->MemOps, IntBuf, 4U, &Dst->Data, &Dst->Size);
      } else {
        continue;
      }

      if (RETURN_ERROR (Status)) {
        Config->Nvram.AddCount = AddOut + 1U;
        return Status;
      }

      AddOut++;
    }

    Config->Nvram.AddCount = AddOut;
  }

  DelArr = AcPlistDictGet (NvramDict, "Delete");
  if ((DelArr != NULL) && (DelArr->Type == AcPlistTypeArray) && (DelArr->u.Array.Count > 0U)) {
    if (DelArr->u.Array.Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Nvram.Deletes = (CHAR8 (*)[AC_CONFIG_MAX_IDENT_SIZE])AcConfigAllocZero (
      &Config->MemOps, DelArr->u.Array.Count * sizeof (*Config->Nvram.Deletes));
    if (Config->Nvram.Deletes == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    DelOut = 0U;
    for (Idx = 0U; Idx < DelArr->u.Array.Count; Idx++) {
      CONST AC_PLIST_NODE *Item = DelArr->u.Array.Items[Idx];

      if ((Item == NULL) || (Item->Type != AcPlistTypeString) || (Item->u.String.Value == NULL) ||
          (Item->u.String.Value[0] == '\0')) {
        continue;
      }

      CopyAsciiTrunc (Config->Nvram.Deletes[DelOut], sizeof (Config->Nvram.Deletes[DelOut]), Item->u.String.Value);
      DelOut++;
    }

    Config->Nvram.DeleteCount = DelOut;
  }

  return RETURN_SUCCESS;
}

/**
  Parse the UEFI section from the root plist dictionary.
**/
STATIC
RETURN_STATUS
ParseUefiSection (IN CONST AC_PLIST_NODE *UefiDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST AC_PLIST_NODE *DriversNode;
  UINTN                Count;
  UINTN                Idx;
  UINT32               OutIdx;
  CONST AC_PLIST_NODE *Item;
  CONST CHAR8         *Path;
  CONST CHAR8         *Args;
  BOOLEAN              Enabled;

  if ((UefiDict == NULL) || (UefiDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  AcPlistDictGetBoolean (UefiDict, "ConnectDrivers", &Config->Uefi.ConnectDrivers);

  DriversNode = AcPlistDictGet (UefiDict, "Drivers");
  if ((DriversNode == NULL) || (DriversNode->Type != AcPlistTypeArray) || (DriversNode->u.Array.Count == 0U)) {
    return RETURN_SUCCESS;
  }

  Count = DriversNode->u.Array.Count;
  if (Count > MAX_UINT32) {
    return RETURN_INVALID_PARAMETER;
  }

  Config->Uefi.Drivers =
    (AC_UEFI_DRIVER_ENTRY *)AcConfigAllocZero (&Config->MemOps, Count * sizeof (AC_UEFI_DRIVER_ENTRY));
  if (Config->Uefi.Drivers == NULL) {
    return RETURN_OUT_OF_RESOURCES;
  }

  OutIdx = 0U;
  for (Idx = 0U; Idx < Count; Idx++) {
    Item = DriversNode->u.Array.Items[Idx];
    if (Item == NULL) {
      continue;
    }

    if (Item->Type == AcPlistTypeString) {
      if ((Item->u.String.Value == NULL) || (Item->u.String.Value[0] == '\0')) {
        continue;
      }

      CopyAsciiTrunc (Config->Uefi.Drivers[OutIdx].Path, sizeof (Config->Uefi.Drivers[OutIdx].Path),
                      Item->u.String.Value);
      Config->Uefi.Drivers[OutIdx].Arguments[0] = '\0';
      Config->Uefi.Drivers[OutIdx].Enabled      = TRUE;
      OutIdx++;
    } else if (Item->Type == AcPlistTypeDict) {
      Path = AcPlistDictGetString (Item, "Path");
      if ((Path == NULL) || (Path[0] == '\0')) {
        continue;
      }

      Args    = AcPlistDictGetString (Item, "Arguments");
      Enabled = TRUE;
      AcPlistDictGetBoolean (Item, "Enabled", &Enabled);

      CopyAsciiTrunc (Config->Uefi.Drivers[OutIdx].Path, sizeof (Config->Uefi.Drivers[OutIdx].Path), Path);
      CopyAsciiTrunc (Config->Uefi.Drivers[OutIdx].Arguments, sizeof (Config->Uefi.Drivers[OutIdx].Arguments), Args);
      Config->Uefi.Drivers[OutIdx].Enabled = Enabled;
      OutIdx++;
    }
  }

  Config->Uefi.DriverCount = OutIdx;
  return RETURN_SUCCESS;
}

/**
  Parse the optional ADT section (ADT.Add dictionary and ADT.Delete path array).
**/
STATIC
RETURN_STATUS
ParseAdtSection (IN CONST AC_PLIST_NODE *AdtDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST AC_PLIST_NODE *AddDict;
  CONST AC_PLIST_NODE *DelArr;
  UINTN                Idx;
  UINTN                PropIdx;
  UINT32               NodeOut;
  UINT32               DelOut;
  RETURN_STATUS        Status;

  if ((AdtDict == NULL) || (AdtDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  AddDict = AcPlistDictGet (AdtDict, "Add");
  if ((AddDict != NULL) && (AddDict->Type == AcPlistTypeDict) && (AddDict->u.Dict.Count > 0U)) {
    if (AddDict->u.Dict.Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Adt.Adds =
      (AC_ADT_OVERLAY_NODE *)AcConfigAllocZero (&Config->MemOps, AddDict->u.Dict.Count * sizeof (AC_ADT_OVERLAY_NODE));
    if (Config->Adt.Adds == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    NodeOut = 0U;
    for (Idx = 0U; Idx < AddDict->u.Dict.Count; Idx++) {
      CONST CHAR8         *NodePath = AddDict->u.Dict.Entries[Idx].Key;
      CONST AC_PLIST_NODE *PropDict = AddDict->u.Dict.Entries[Idx].Value;
      AC_ADT_OVERLAY_NODE *DstNode;
      UINT32               PropOut;

      if ((NodePath == NULL) || (NodePath[0] == '\0') || (PropDict == NULL) || (PropDict->Type != AcPlistTypeDict)) {
        continue;
      }

      DstNode = &Config->Adt.Adds[NodeOut];
      CopyAsciiTrunc (DstNode->Path, sizeof (DstNode->Path), NodePath);

      if (PropDict->u.Dict.Count > 0U) {
        if (PropDict->u.Dict.Count > MAX_UINT32) {
          Config->Adt.AddCount = NodeOut + 1U;
          return RETURN_INVALID_PARAMETER;
        }

        DstNode->Properties = (AC_ADT_OVERLAY_PROP *)AcConfigAllocZero (
          &Config->MemOps, PropDict->u.Dict.Count * sizeof (AC_ADT_OVERLAY_PROP));
        if (DstNode->Properties == NULL) {
          Config->Adt.AddCount = NodeOut + 1U;
          return RETURN_OUT_OF_RESOURCES;
        }

        PropOut = 0U;
        for (PropIdx = 0U; PropIdx < PropDict->u.Dict.Count; PropIdx++) {
          CONST CHAR8         *PropName = PropDict->u.Dict.Entries[PropIdx].Key;
          CONST AC_PLIST_NODE *ValNode  = PropDict->u.Dict.Entries[PropIdx].Value;
          AC_ADT_OVERLAY_PROP *DstProp;
          UINT8                IntBuf[8];

          if ((PropName == NULL) || (PropName[0] == '\0') || (ValNode == NULL)) {
            continue;
          }

          DstProp = &DstNode->Properties[PropOut];
          CopyAsciiTrunc (DstProp->Name, sizeof (DstProp->Name), PropName);
          Status = RETURN_SUCCESS;

          if (ValNode->Type == AcPlistTypeString) {
            CONST CHAR8 *StrVal = (ValNode->u.String.Value != NULL) ? ValNode->u.String.Value : "";
            Status              = DupDataBytes (&Config->MemOps, (CONST UINT8 *)StrVal, ValNode->u.String.Length + 1U,
                                                &DstProp->Data, &DstProp->Size);
          } else if (ValNode->Type == AcPlistTypeData) {
            Status = DupDataBytes (&Config->MemOps, ValNode->u.Data.Bytes, ValNode->u.Data.Size, &DstProp->Data,
                                   &DstProp->Size);
          } else if (ValNode->Type == AcPlistTypeInteger) {
            UINT64 UVal = (UINT64)ValNode->u.Integer;
            UINTN  ByteLen;

            if ((ValNode->u.Integer >= 0) && (UVal <= 0xFFFFFFFFULL)) {
              IntBuf[0] = (UINT8)(UVal & 0xFFULL);
              IntBuf[1] = (UINT8)((UVal >> 8) & 0xFFULL);
              IntBuf[2] = (UINT8)((UVal >> 16) & 0xFFULL);
              IntBuf[3] = (UINT8)((UVal >> 24) & 0xFFULL);
              ByteLen   = 4U;
            } else {
              IntBuf[0] = (UINT8)(UVal & 0xFFULL);
              IntBuf[1] = (UINT8)((UVal >> 8) & 0xFFULL);
              IntBuf[2] = (UINT8)((UVal >> 16) & 0xFFULL);
              IntBuf[3] = (UINT8)((UVal >> 24) & 0xFFULL);
              IntBuf[4] = (UINT8)((UVal >> 32) & 0xFFULL);
              IntBuf[5] = (UINT8)((UVal >> 40) & 0xFFULL);
              IntBuf[6] = (UINT8)((UVal >> 48) & 0xFFULL);
              IntBuf[7] = (UINT8)((UVal >> 56) & 0xFFULL);
              ByteLen   = 8U;
            }

            Status = DupDataBytes (&Config->MemOps, IntBuf, ByteLen, &DstProp->Data, &DstProp->Size);
          } else if (ValNode->Type == AcPlistTypeBoolean) {
            IntBuf[0] = ValNode->u.Boolean ? 1U : 0U;
            IntBuf[1] = 0U;
            IntBuf[2] = 0U;
            IntBuf[3] = 0U;
            Status    = DupDataBytes (&Config->MemOps, IntBuf, 4U, &DstProp->Data, &DstProp->Size);
          } else {
            continue;
          }

          if (RETURN_ERROR (Status)) {
            DstNode->PropertyCount = PropOut + 1U;
            Config->Adt.AddCount   = NodeOut + 1U;
            return Status;
          }

          PropOut++;
        }

        DstNode->PropertyCount = PropOut;
      }

      NodeOut++;
    }

    Config->Adt.AddCount = NodeOut;
  }

  DelArr = AcPlistDictGet (AdtDict, "Delete");
  if ((DelArr != NULL) && (DelArr->Type == AcPlistTypeArray) && (DelArr->u.Array.Count > 0U)) {
    if (DelArr->u.Array.Count > MAX_UINT32) {
      return RETURN_INVALID_PARAMETER;
    }

    Config->Adt.Deletes = (CHAR8 (*)[AC_CONFIG_MAX_PATH_SIZE])AcConfigAllocZero (
      &Config->MemOps, DelArr->u.Array.Count * AC_CONFIG_MAX_PATH_SIZE);
    if (Config->Adt.Deletes == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    DelOut = 0U;
    for (Idx = 0U; Idx < DelArr->u.Array.Count; Idx++) {
      CONST AC_PLIST_NODE *Item = DelArr->u.Array.Items[Idx];

      if ((Item != NULL) && (Item->Type == AcPlistTypeString) && (Item->u.String.Value != NULL) &&
          (Item->u.String.Value[0] != '\0')) {
        CopyAsciiTrunc (Config->Adt.Deletes[DelOut], AC_CONFIG_MAX_PATH_SIZE, Item->u.String.Value);
        DelOut++;
      }
    }

    Config->Adt.DeleteCount = DelOut;
  }

  {
    CONST AC_PLIST_NODE *FilesArr = AcPlistDictGet (AdtDict, "Files");

    if ((FilesArr != NULL) && (FilesArr->Type == AcPlistTypeArray) && (FilesArr->u.Array.Count > 0U)) {
      UINT32 FileOut;

      if (FilesArr->u.Array.Count > MAX_UINT32) {
        return RETURN_INVALID_PARAMETER;
      }

      Config->Adt.Files =
        (AC_ADT_FILE_ENTRY *)AcConfigAllocZero (&Config->MemOps, FilesArr->u.Array.Count * sizeof (AC_ADT_FILE_ENTRY));
      if (Config->Adt.Files == NULL) {
        return RETURN_OUT_OF_RESOURCES;
      }

      FileOut = 0U;
      for (Idx = 0U; Idx < FilesArr->u.Array.Count; Idx++) {
        CONST AC_PLIST_NODE *Item = FilesArr->u.Array.Items[Idx];
        CONST CHAR8         *NodePath;
        CONST CHAR8         *PropName;
        CONST CHAR8         *FilePath;
        BOOLEAN              Enabled;

        if ((Item == NULL) || (Item->Type != AcPlistTypeDict)) {
          continue;
        }

        NodePath = AcPlistDictGetString (Item, "Path");
        PropName = AcPlistDictGetString (Item, "Property");
        FilePath = AcPlistDictGetString (Item, "File");
        if ((NodePath == NULL) || (NodePath[0] == '\0') || (PropName == NULL) || (PropName[0] == '\0') ||
            (FilePath == NULL) || (FilePath[0] == '\0')) {
          continue;
        }

        Enabled = TRUE;
        AcPlistDictGetBoolean (Item, "Enabled", &Enabled);

        CopyAsciiTrunc (Config->Adt.Files[FileOut].Path, sizeof (Config->Adt.Files[FileOut].Path), NodePath);
        CopyAsciiTrunc (Config->Adt.Files[FileOut].Property, sizeof (Config->Adt.Files[FileOut].Property), PropName);
        CopyAsciiTrunc (Config->Adt.Files[FileOut].File, sizeof (Config->Adt.Files[FileOut].File), FilePath);
        Config->Adt.Files[FileOut].Enabled = Enabled;
        FileOut++;
      }

      Config->Adt.FileCount = FileOut;
    }
  }

  return RETURN_SUCCESS;
}

/**
  Parse the optional Debug section (Debug.UsbDebug and InitOps array).
**/
STATIC
RETURN_STATUS
ParseDebugSection (IN CONST AC_PLIST_NODE *DebugDict, OUT AC_GLOBAL_CONFIG *Config)
{
  CONST AC_PLIST_NODE *UsbDict;
  CONST AC_PLIST_NODE *OpsArr;
  INT64                Val;
  UINTN                Idx;
  UINT32               OutIdx;

  if ((DebugDict == NULL) || (DebugDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  UsbDict = AcPlistDictGet (DebugDict, "UsbDebug");
  if ((UsbDict == NULL) || (UsbDict->Type != AcPlistTypeDict)) {
    return RETURN_SUCCESS;
  }

  AcPlistDictGetBoolean (UsbDict, "Enabled", &Config->Debug.UsbDebug.Enabled);
  AcPlistDictGetBoolean (UsbDict, "WaitOnBoot", &Config->Debug.UsbDebug.WaitOnBoot);

  if (AcPlistDictGetInteger (UsbDict, "ControllerBase", &Val) && (Val > 0)) {
    Config->Debug.UsbDebug.ControllerBase = (UINT64)Val;
  }

  if (AcPlistDictGetInteger (UsbDict, "WrapperBase", &Val) && (Val > 0)) {
    Config->Debug.UsbDebug.WrapperBase = (UINT64)Val;
  }

  if (AcPlistDictGetInteger (UsbDict, "SmmuBase", &Val) && (Val > 0)) {
    Config->Debug.UsbDebug.SmmuBase = (UINT64)Val;
  }

  if (AcPlistDictGetInteger (UsbDict, "Irq", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Debug.UsbDebug.Irq = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (UsbDict, "StreamId", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Debug.UsbDebug.StreamId = (UINT32)Val;
  }

  if (AcPlistDictGetInteger (UsbDict, "Flags", &Val) && (Val >= 0) && (Val <= MAX_UINT32)) {
    Config->Debug.UsbDebug.Flags = (UINT32)Val;
  }

  OpsArr = AcPlistDictGet (UsbDict, "InitOps");
  if ((OpsArr != NULL) && (OpsArr->Type == AcPlistTypeArray) && (OpsArr->u.Array.Count > 0U)) {
    UINTN Count = OpsArr->u.Array.Count;

    if (Count > 512U) {
      Count = 512U;
    }

    Config->Debug.UsbDebug.InitOps =
      (AC_DEBUG_MMIO_OP *)AcConfigAllocZero (&Config->MemOps, Count * sizeof (AC_DEBUG_MMIO_OP));
    if (Config->Debug.UsbDebug.InitOps == NULL) {
      return RETURN_OUT_OF_RESOURCES;
    }

    OutIdx = 0U;
    for (Idx = 0U; Idx < Count; Idx++) {
      CONST AC_PLIST_NODE *Item = OpsArr->u.Array.Items[Idx];
      AC_DEBUG_MMIO_OP    *Dst;
      CONST CHAR8         *OpStr;
      INT64                IntVal;

      if ((Item == NULL) || (Item->Type != AcPlistTypeDict)) {
        continue;
      }

      Dst       = &Config->Debug.UsbDebug.InitOps[OutIdx];
      Dst->Mask = 0xFFFFFFFFU;
      Dst->Op   = 0U;

      OpStr = AcPlistDictGetString (Item, "Op");
      if (OpStr != NULL) {
        if (AsciiStrCmp (OpStr, "PollEq") == 0) {
          Dst->Op = 1U;
        } else if (AsciiStrCmp (OpStr, "Delay") == 0) {
          Dst->Op = 2U;
        }
      }

      if (AcPlistDictGetInteger (Item, "Addr", &IntVal) && (IntVal > 0)) {
        Dst->Addr = (UINT64)IntVal;
      }

      if (AcPlistDictGetInteger (Item, "Mask", &IntVal)) {
        Dst->Mask = (UINT32)(UINT64)IntVal;
      }

      if (AcPlistDictGetInteger (Item, "Value", &IntVal)) {
        Dst->Value = (UINT32)(UINT64)IntVal;
      }

      if (AcPlistDictGetInteger (Item, "DelayUs", &IntVal) && (IntVal >= 0) && (IntVal <= MAX_UINT32)) {
        Dst->DelayUs = (UINT32)IntVal;
      }

      if ((Dst->Op == 2U) || (Dst->Addr != 0ULL)) {
        OutIdx++;
      }
    }

    Config->Debug.UsbDebug.InitOpCount = OutIdx;
  }

  return RETURN_SUCCESS;
}

/**
  Parse a config.plist XML buffer into AC_GLOBAL_CONFIG.
**/
RETURN_STATUS
EFIAPI
AcConfigParse (IN CONST AC_CONFIG_MEM_OPS *MemOps, IN CONST VOID *XmlBuffer, IN UINTN XmlSize,
               OUT AC_GLOBAL_CONFIG *Config)
{
  RETURN_STATUS        Status;
  AC_PLIST_NODE       *Root;
  CONST AC_PLIST_NODE *UefiNode;

  if ((MemOps == NULL) || (XmlBuffer == NULL) || (XmlSize == 0U) || (Config == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  AcConfigInitDefaults (MemOps, Config);

  Root   = NULL;
  Status = AcPlistParse (MemOps, XmlBuffer, XmlSize, &Root);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((Root == NULL) || (Root->Type != AcPlistTypeDict)) {
    AcPlistFree (MemOps, Root);
    return RETURN_INVALID_PARAMETER;
  }

  UefiNode = AcPlistDictGet (Root, "UEFI");
  Status   = ParseUefiSection (UefiNode, Config);
  if (!RETURN_ERROR (Status)) {
    ParseBootSection (AcPlistDictGet (Root, "Boot"), Config);
    ParseVideoSection (AcPlistDictGet (Root, "Video"), Config);
    ParsePlatformSection (AcPlistDictGet (Root, "Platform"), Config);
    Status = ParseKernelSection (AcPlistDictGet (Root, "Kernel"), Config);
  }

  if (!RETURN_ERROR (Status)) {
    Status = ParseNvramSection (AcPlistDictGet (Root, "NVRAM"), Config);
  }

  if (!RETURN_ERROR (Status)) {
    Status = ParseAdtSection (AcPlistDictGet (Root, "ADT"), Config);
  }

  if (!RETURN_ERROR (Status)) {
    Status = ParseDebugSection (AcPlistDictGet (Root, "Debug"), Config);
  }

  AcPlistFree (MemOps, Root);
  if (RETURN_ERROR (Status)) {
    AcConfigFree (Config);
  }

  return Status;
}

/**
  Release dynamic allocations owned by AC_GLOBAL_CONFIG.
**/
VOID EFIAPI
AcConfigFree (IN OUT AC_GLOBAL_CONFIG *Config)
{
  UINT32 Idx;
  UINT32 SubIdx;

  if (Config == NULL) {
    return;
  }

  if (Config->Uefi.Drivers != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Uefi.Drivers);
    Config->Uefi.Drivers     = NULL;
    Config->Uefi.DriverCount = 0U;
  }

  if (Config->Kernel.Adds != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Kernel.Adds);
    Config->Kernel.Adds     = NULL;
    Config->Kernel.AddCount = 0U;
  }

  if (Config->Kernel.Patches != NULL) {
    for (Idx = 0U; Idx < Config->Kernel.PatchCount; Idx++) {
      AC_KERNEL_PATCH_ENTRY *Entry = &Config->Kernel.Patches[Idx];

      AcConfigFreeBuf (&Config->MemOps, Entry->Find);
      AcConfigFreeBuf (&Config->MemOps, Entry->Mask);
      AcConfigFreeBuf (&Config->MemOps, Entry->Replace);
      AcConfigFreeBuf (&Config->MemOps, Entry->ReplaceMask);
    }

    AcConfigFreeBuf (&Config->MemOps, Config->Kernel.Patches);
    Config->Kernel.Patches    = NULL;
    Config->Kernel.PatchCount = 0U;
  }

  if (Config->Kernel.TrustCaches != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Kernel.TrustCaches);
    Config->Kernel.TrustCaches     = NULL;
    Config->Kernel.TrustCacheCount = 0U;
  }

  if (Config->Nvram.Adds != NULL) {
    for (Idx = 0U; Idx < Config->Nvram.AddCount; Idx++) {
      AcConfigFreeBuf (&Config->MemOps, Config->Nvram.Adds[Idx].Data);
    }

    AcConfigFreeBuf (&Config->MemOps, Config->Nvram.Adds);
    Config->Nvram.Adds     = NULL;
    Config->Nvram.AddCount = 0U;
  }

  if (Config->Nvram.Deletes != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Nvram.Deletes);
    Config->Nvram.Deletes     = NULL;
    Config->Nvram.DeleteCount = 0U;
  }

  if (Config->Adt.Adds != NULL) {
    for (Idx = 0U; Idx < Config->Adt.AddCount; Idx++) {
      AC_ADT_OVERLAY_NODE *Node = &Config->Adt.Adds[Idx];

      if (Node->Properties != NULL) {
        for (SubIdx = 0U; SubIdx < Node->PropertyCount; SubIdx++) {
          AcConfigFreeBuf (&Config->MemOps, Node->Properties[SubIdx].Data);
        }

        AcConfigFreeBuf (&Config->MemOps, Node->Properties);
      }
    }

    AcConfigFreeBuf (&Config->MemOps, Config->Adt.Adds);
    Config->Adt.Adds     = NULL;
    Config->Adt.AddCount = 0U;
  }

  if (Config->Adt.Deletes != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Adt.Deletes);
    Config->Adt.Deletes     = NULL;
    Config->Adt.DeleteCount = 0U;
  }

  if (Config->Adt.Files != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Adt.Files);
    Config->Adt.Files     = NULL;
    Config->Adt.FileCount = 0U;
  }

  if (Config->Debug.UsbDebug.InitOps != NULL) {
    AcConfigFreeBuf (&Config->MemOps, Config->Debug.UsbDebug.InitOps);
    Config->Debug.UsbDebug.InitOps     = NULL;
    Config->Debug.UsbDebug.InitOpCount = 0U;
  }
}
