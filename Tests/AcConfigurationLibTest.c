/** @file
  Host-side synthetic unit tests for AcConfigurationLib.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcConfigurationLib.h>

VOID *EFIAPI
CopyMem (OUT VOID *DestinationBuffer, IN CONST VOID *SourceBuffer, IN UINTN Length)
{
  return memcpy (DestinationBuffer, SourceBuffer, Length);
}

VOID *EFIAPI
ZeroMem (OUT VOID *Buffer, IN UINTN Length)
{
  return memset (Buffer, 0, Length);
}

INTN EFIAPI
CompareMem (IN CONST VOID *DestinationBuffer, IN CONST VOID *SourceBuffer, IN UINTN Length)
{
  return memcmp (DestinationBuffer, SourceBuffer, Length);
}

UINTN
EFIAPI
AsciiStrLen (IN CONST CHAR8 *String)
{
  return strlen (String);
}

INTN EFIAPI
AsciiStrCmp (IN CONST CHAR8 *FirstString, IN CONST CHAR8 *SecondString)
{
  return strcmp (FirstString, SecondString);
}

STATIC int gLiveAllocs = 0;

STATIC
VOID *EFIAPI
TestAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  gLiveAllocs++;
  return malloc ((size_t)Size);
}

STATIC
VOID EFIAPI
TestFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    gLiveAllocs--;
    free (Buffer);
  }
}

int
main (void)
{
  AC_CONFIG_MEM_OPS    MemOps = {NULL, TestAlloc, TestFree};
  AC_GLOBAL_CONFIG     Cfg;
  RETURN_STATUS        Status;
  AC_PLIST_NODE       *Root;
  INT64                IntVal;
  CONST AC_PLIST_NODE *BlobNode;

  //
  // 1. Parse synthetic config.plist with UEFI section.
  //
  const char *SampleConfig =
    "\xEF\xBB\xBF"
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n"
    "<!-- Synthetic test configuration -->\n"
    "<dict>\n"
    "  <key>UEFI</key>\n"
    "  <dict>\n"
    "    <key>ConnectDrivers</key>\n"
    "    <false/>\n"
    "    <key>Drivers</key>\n"
    "    <array>\n"
    "      <dict>\n"
    "        <key>Path</key>\n"
    "        <string>AcApfsDxe.efi</string>\n"
    "        <key>Arguments</key>\n"
    "        <string>--mode=ro &amp; verbose</string>\n"
    "        <key>Enabled</key>\n"
    "        <true/>\n"
    "      </dict>\n"
    "      <dict>\n"
    "        <key>Path</key>\n"
    "        <string>DisabledDxe.efi</string>\n"
    "        <key>Enabled</key>\n"
    "        <false/>\n"
    "      </dict>\n"
    "      <string>ShorthandDxe.efi</string>\n"
    "    </array>\n"
    "  </dict>\n"
    "  <key>Boot</key>\n"
    "  <dict>\n"
    "    <key>HandoffMode</key>\n"
    "    <string>Direct</string>\n"
    "    <key>MonitorPath</key>\n"
    "    <string>Monitor/A64CoreMonitor.bin</string>\n"
    "  </dict>\n"
    "  <key>NVRAM</key>\n"
    "  <dict>\n"
    "    <key>Add</key>\n"
    "    <dict>\n"
    "      <key>boot-args</key>\n"
    "      <string>-v serial=3</string>\n"
    "      <key>prev-lang:kbd</key>\n"
    "      <string>en-US:0</string>\n"
    "      <key>SystemAudioVolume</key>\n"
    "      <data>IA==</data>\n"
    "      <key>StartupMute</key>\n"
    "      <true/>\n"
    "    </dict>\n"
    "    <key>Delete</key>\n"
    "    <array>\n"
    "      <string>boot-args</string>\n"
    "      <string>obsolete-var</string>\n"
    "    </array>\n"
    "  </dict>\n"
    "  <key>Video</key>\n"
    "  <dict>\n"
    "    <key>Override</key>\n"
    "    <true/>\n"
    "    <key>BaseAddress</key>\n"
    "    <integer>1342177280</integer>\n"
    "    <key>Width</key>\n"
    "    <integer>1280</integer>\n"
    "    <key>Height</key>\n"
    "    <integer>800</integer>\n"
    "    <key>RowBytes</key>\n"
    "    <integer>5120</integer>\n"
    "    <key>Rotation</key>\n"
    "    <integer>90</integer>\n"
    "    <key>Scale</key>\n"
    "    <integer>2</integer>\n"
    "  </dict>\n"
    "  <key>Platform</key>\n"
    "  <dict>\n"
    "    <key>Model</key>\n"
    "    <string>SynthBook1,1</string>\n"
    "    <key>Compatible</key>\n"
    "    <string>AppleARM</string>\n"
    "    <key>ArmIoCompatible</key>\n"
    "    <string>arm-io,synth</string>\n"
    "    <key>TargetType</key>\n"
    "    <string>S100</string>\n"
    "    <key>ProductName</key>\n"
    "    <string>SynthBook Air</string>\n"
    "    <key>ProductDescription</key>\n"
    "    <string>SynthBook Air (Synthetic)</string>\n"
    "    <key>SerialNumber</key>\n"
    "    <string>SYNTH0000001</string>\n"
    "    <key>MlbSerialNumber</key>\n"
    "    <string>SYNTHMLB000000001</string>\n"
    "    <key>PlatformUuid</key>\n"
    "    <string>AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE</string>\n"
    "    <key>ChipId</key>\n"
    "    <integer>0x8103</integer>\n"
    "    <key>UniqueChipId</key>\n"
    "    <integer>0x0123456789ABCDEF</integer>\n"
    "    <key>BoardId</key>\n"
    "    <integer>0x12</integer>\n"
    "    <key>ChipRevision</key>\n"
    "    <integer>0x10</integer>\n"
    "    <key>SecurityDomain</key>\n"
    "    <integer>1</integer>\n"
    "    <key>ChipEpoch</key>\n"
    "    <integer>0</integer>\n"
    "    <key>ProductionStatus</key>\n"
    "    <true/>\n"
    "    <key>SecurityMode</key>\n"
    "    <true/>\n"
    "    <key>MixNMatchPrevention</key>\n"
    "    <true/>\n"
    "    <key>InternalUseOnly</key>\n"
    "    <false/>\n"
    "    <key>EngineeringUseOnly</key>\n"
    "    <false/>\n"
    "    <key>ResearchEnabled</key>\n"
    "    <false/>\n"
    "    <key>FirmwareVersion</key>\n"
    "    <string>A64Core-0.1</string>\n"
    "    <key>IBootBuildVariant</key>\n"
    "    <string>DEVELOPMENT</string>\n"
    "    <key>DebugEnabled</key>\n"
    "    <false/>\n"
    "    <key>CryptoHashMethod</key>\n"
    "    <string>sha2-512</string>\n"
    "    <key>UdidVersion</key>\n"
    "    <integer>2</integer>\n"
    "  </dict>\n"
    "  <key>Kernel</key>\n"
    "  <dict>\n"
    "    <key>Add</key>\n"
    "    <array>\n"
    "      <dict>\n"
    "        <key>Arch</key>\n"
    "        <string>arm64e</string>\n"
    "        <key>BundlePath</key>\n"
    "        <string>SynthDriver.kext</string>\n"
    "        <key>Comment</key>\n"
    "        <string>Synthetic kext</string>\n"
    "        <key>Enabled</key>\n"
    "        <true/>\n"
    "        <key>ExecutablePath</key>\n"
    "        <string>Contents/MacOS/SynthDriver</string>\n"
    "        <key>MinKernel</key>\n"
    "        <string>24.0.0</string>\n"
    "        <key>MaxKernel</key>\n"
    "        <string>26.99.99</string>\n"
    "        <key>PlistPath</key>\n"
    "        <string>Contents/Info.plist</string>\n"
    "      </dict>\n"
    "      <dict>\n"
    "        <key>BundlePath</key>\n"
    "        <string>DisabledCodeless.kext</string>\n"
    "        <key>Enabled</key>\n"
    "        <false/>\n"
    "      </dict>\n"
    "    </array>\n"
    "    <key>Patch</key>\n"
    "    <array>\n"
    "      <dict>\n"
    "        <key>Arch</key>\n"
    "        <string>arm64</string>\n"
    "        <key>Base</key>\n"
    "        <string>0x1000</string>\n"
    "        <key>Comment</key>\n"
    "        <string>Synthetic masked patch</string>\n"
    "        <key>Count</key>\n"
    "        <integer>2</integer>\n"
    "        <key>Enabled</key>\n"
    "        <true/>\n"
    "        <key>Find</key>\n"
    "        <data>QUJDRA==</data>\n"
    "        <key>Identifier</key>\n"
    "        <string>kernel</string>\n"
    "        <key>Limit</key>\n"
    "        <integer>4096</integer>\n"
    "        <key>Mask</key>\n"
    "        <data>//8A/w==</data>\n"
    "        <key>MinKernel</key>\n"
    "        <string>23.0.0</string>\n"
    "        <key>MaxKernel</key>\n"
    "        <string>26.99.99</string>\n"
    "        <key>Replace</key>\n"
    "        <data>RVFHSA==</data>\n"
    "        <key>ReplaceMask</key>\n"
    "        <data>/////w==</data>\n"
    "        <key>Skip</key>\n"
    "        <integer>1</integer>\n"
    "      </dict>\n"
    "      <dict>\n"
    "        <key>Comment</key>\n"
    "        <string>Disabled patch</string>\n"
    "        <key>Find</key>\n"
    "        <data>QUE=</data>\n"
    "        <key>Replace</key>\n"
    "        <data>QkI=</data>\n"
    "      </dict>\n"
    "    </array>\n"
    "    <key>Quirks</key>\n"
    "    <dict>\n"
    "      <key>TranslateGxfToHvc</key>\n"
    "      <true/>\n"
    "      <key>AllowKernelVfsMount</key>\n"
    "      <true/>\n"
    "      <key>DisableAksSepWait</key>\n"
    "      <true/>\n"
    "      <key>EnableUserPatchHook</key>\n"
    "      <true/>\n"
    "    </dict>\n"
    "  </dict>\n"
    "  <key>ADT</key>\n"
    "  <dict>\n"
    "    <key>Add</key>\n"
    "    <dict>\n"
    "      <key>/arm-io/synth-usb</key>\n"
    "      <dict>\n"
    "        <key>compatible</key>\n"
    "        <string>vendor,synth-usb</string>\n"
    "        <key>reg</key>\n"
    "        <data>QUJDRA==</data>\n"
    "        <key>stream-id</key>\n"
    "        <integer>2080</integer>\n"
    "        <key>enabled</key>\n"
    "        <true/>\n"
    "      </dict>\n"
    "    </dict>\n"
    "    <key>Delete</key>\n"
    "    <array>\n"
    "      <string>/arm-io/obsolete</string>\n"
    "    </array>\n"
    "    <key>Files</key>\n"
    "    <array>\n"
    "      <dict>\n"
    "        <key>Path</key>\n"
    "        <string>/arm-io/synth-gpu</string>\n"
    "        <key>Property</key>\n"
    "        <string>firmware-blob</string>\n"
    "        <key>File</key>\n"
    "        <string>Firmware/synth.bin</string>\n"
    "        <key>Enabled</key>\n"
    "        <true/>\n"
    "      </dict>\n"
    "      <dict>\n"
    "        <key>Path</key>\n"
    "        <string>/arm-io/synth-gpu</string>\n"
    "        <key>Property</key>\n"
    "        <string>disabled-blob</string>\n"
    "        <key>File</key>\n"
    "        <string>Firmware/disabled.bin</string>\n"
    "        <key>Enabled</key>\n"
    "        <false/>\n"
    "      </dict>\n"
    "    </array>\n"
    "  </dict>\n"
    "</dict>\n"
    "</plist>\n";

  Status = AcConfigParse (&MemOps, SampleConfig, strlen (SampleConfig), &Cfg);
  assert (Status == RETURN_SUCCESS);
  assert (Cfg.Uefi.ConnectDrivers == FALSE);
  assert (Cfg.Uefi.DriverCount == 3U);
  assert (strcmp (Cfg.Uefi.Drivers[0].Path, "AcApfsDxe.efi") == 0);
  assert (strcmp (Cfg.Uefi.Drivers[0].Arguments, "--mode=ro & verbose") == 0);
  assert (Cfg.Uefi.Drivers[0].Enabled == TRUE);
  assert (strcmp (Cfg.Uefi.Drivers[1].Path, "DisabledDxe.efi") == 0);
  assert (Cfg.Uefi.Drivers[1].Enabled == FALSE);
  assert (strcmp (Cfg.Uefi.Drivers[2].Path, "ShorthandDxe.efi") == 0);
  assert (Cfg.Uefi.Drivers[2].Enabled == TRUE);
  assert (Cfg.Boot.HandoffMode == AcBootHandoffDirect);
  assert (strcmp (Cfg.Boot.MonitorPath, "Monitor/A64CoreMonitor.bin") == 0);
  assert (strcmp (Cfg.Boot.TcbLaunchPath, "TcbLaunch/tcblaunch.exe") == 0);
  assert (Cfg.Nvram.AddCount == 4U);
  assert ((strcmp (Cfg.Nvram.Adds[0].Name, "boot-args") == 0) && (Cfg.Nvram.Adds[0].IsString == TRUE) &&
          (strcmp ((CONST CHAR8 *)Cfg.Nvram.Adds[0].Data, "-v serial=3") == 0));
  assert ((strcmp (Cfg.Nvram.Adds[1].Name, "prev-lang:kbd") == 0) && (Cfg.Nvram.Adds[1].IsString == TRUE) &&
          (strcmp ((CONST CHAR8 *)Cfg.Nvram.Adds[1].Data, "en-US:0") == 0));
  assert ((strcmp (Cfg.Nvram.Adds[2].Name, "SystemAudioVolume") == 0) && (Cfg.Nvram.Adds[2].IsString == FALSE) &&
          (Cfg.Nvram.Adds[2].Size == 1U) && (Cfg.Nvram.Adds[2].Data[0] == 0x20U));
  assert ((strcmp (Cfg.Nvram.Adds[3].Name, "StartupMute") == 0) && (Cfg.Nvram.Adds[3].IsString == FALSE) &&
          (Cfg.Nvram.Adds[3].Size == 4U) && (Cfg.Nvram.Adds[3].Data[0] == 1U));
  assert (Cfg.Nvram.DeleteCount == 2U);
  assert (strcmp (Cfg.Nvram.Deletes[0], "boot-args") == 0);
  assert (strcmp (Cfg.Nvram.Deletes[1], "obsolete-var") == 0);
  assert (Cfg.Video.Override == TRUE);
  assert (Cfg.Video.BaseAddress == 0x50000000ULL);
  assert ((Cfg.Video.Width == 1280U) && (Cfg.Video.Height == 800U) && (Cfg.Video.RowBytes == 5120U));
  assert ((Cfg.Video.Rotation == 90U) && (Cfg.Video.Scale == 2U));
  assert (strcmp (Cfg.Platform.Model, "SynthBook1,1") == 0);
  assert (strcmp (Cfg.Platform.Compatible, "AppleARM") == 0);
  assert (strcmp (Cfg.Platform.ArmIoCompatible, "arm-io,synth") == 0);
  assert (strcmp (Cfg.Platform.TargetType, "S100") == 0);
  assert (strcmp (Cfg.Platform.SerialNumber, "SYNTH0000001") == 0);
  assert (strcmp (Cfg.Platform.MlbSerialNumber, "SYNTHMLB000000001") == 0);
  assert (strcmp (Cfg.Platform.PlatformUuid, "AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE") == 0);
  assert ((Cfg.Platform.HasChipId == TRUE) && (Cfg.Platform.ChipId == 0x8103U));
  assert ((Cfg.Platform.HasUniqueChipId == TRUE) && (Cfg.Platform.UniqueChipId == 0x0123456789ABCDEFULL));
  assert ((Cfg.Platform.HasBoardId == TRUE) && (Cfg.Platform.BoardId == 0x12U));
  assert ((Cfg.Platform.HasChipRevision == TRUE) && (Cfg.Platform.ChipRevision == 0x10U));
  assert (strcmp (Cfg.Platform.ProductName, "SynthBook Air") == 0);
  assert (strcmp (Cfg.Platform.ProductDescription, "SynthBook Air (Synthetic)") == 0);
  assert ((Cfg.Platform.HasSecurityDomain == TRUE) && (Cfg.Platform.SecurityDomain == 1U));
  assert ((Cfg.Platform.HasChipEpoch == TRUE) && (Cfg.Platform.ChipEpoch == 0U));
  assert ((Cfg.Platform.HasProductionStatus == TRUE) && (Cfg.Platform.ProductionStatus == TRUE));
  assert ((Cfg.Platform.HasSecurityMode == TRUE) && (Cfg.Platform.SecurityMode == TRUE));
  assert ((Cfg.Platform.HasMixNMatchPrevention == TRUE) && (Cfg.Platform.MixNMatchPrevention == TRUE));
  assert ((Cfg.Platform.HasInternalUseOnly == TRUE) && (Cfg.Platform.InternalUseOnly == FALSE));
  assert ((Cfg.Platform.HasEngineeringUseOnly == TRUE) && (Cfg.Platform.EngineeringUseOnly == FALSE));
  assert ((Cfg.Platform.HasResearchEnabled == TRUE) && (Cfg.Platform.ResearchEnabled == FALSE));
  assert (strcmp (Cfg.Platform.FirmwareVersion, "A64Core-0.1") == 0);
  assert (strcmp (Cfg.Platform.IBootBuildVariant, "DEVELOPMENT") == 0);
  assert (Cfg.Platform.DebugEnabled == FALSE);
  assert (strcmp (Cfg.Platform.CryptoHashMethod, "sha2-512") == 0);
  assert ((Cfg.Platform.HasUdidVersion == TRUE) && (Cfg.Platform.UdidVersion == 2U));
  assert (Cfg.Kernel.AddCount == 2U);
  assert (Cfg.Kernel.Adds[0].Enabled == TRUE);
  assert (strcmp (Cfg.Kernel.Adds[0].Arch, "arm64e") == 0);
  assert (strcmp (Cfg.Kernel.Adds[0].BundlePath, "SynthDriver.kext") == 0);
  assert (strcmp (Cfg.Kernel.Adds[0].ExecutablePath, "Contents/MacOS/SynthDriver") == 0);
  assert (strcmp (Cfg.Kernel.Adds[0].PlistPath, "Contents/Info.plist") == 0);
  assert ((strcmp (Cfg.Kernel.Adds[0].MinKernel, "24.0.0") == 0) &&
          (strcmp (Cfg.Kernel.Adds[0].MaxKernel, "26.99.99") == 0));
  assert (Cfg.Kernel.Adds[1].Enabled == FALSE);
  assert (strcmp (Cfg.Kernel.Adds[1].BundlePath, "DisabledCodeless.kext") == 0);
  assert (strcmp (Cfg.Kernel.Adds[1].PlistPath, "Contents/Info.plist") == 0);
  assert (Cfg.Kernel.PatchCount == 2U);
  assert (Cfg.Kernel.Patches[0].Enabled == TRUE);
  assert (strcmp (Cfg.Kernel.Patches[0].Identifier, "kernel") == 0);
  assert (strcmp (Cfg.Kernel.Patches[0].Arch, "arm64") == 0);
  assert (strcmp (Cfg.Kernel.Patches[0].Base, "0x1000") == 0);
  assert (strcmp (Cfg.Kernel.Patches[0].Comment, "Synthetic masked patch") == 0);
  assert ((Cfg.Kernel.Patches[0].Count == 2U) && (Cfg.Kernel.Patches[0].Limit == 4096U) &&
          (Cfg.Kernel.Patches[0].Skip == 1U));
  assert ((Cfg.Kernel.Patches[0].FindSize == 4U) && (memcmp (Cfg.Kernel.Patches[0].Find, "ABCD", 4U) == 0));
  assert ((Cfg.Kernel.Patches[0].MaskSize == 4U) && (Cfg.Kernel.Patches[0].Mask[2] == 0x00U));
  assert ((Cfg.Kernel.Patches[0].ReplaceSize == 4U) && (memcmp (Cfg.Kernel.Patches[0].Replace, "EQGH", 4U) == 0));
  assert ((Cfg.Kernel.Patches[0].ReplaceMaskSize == 4U) && (Cfg.Kernel.Patches[0].ReplaceMask[0] == 0xFFU));
  assert ((strcmp (Cfg.Kernel.Patches[0].MinKernel, "23.0.0") == 0) &&
          (strcmp (Cfg.Kernel.Patches[0].MaxKernel, "26.99.99") == 0));
  assert (Cfg.Kernel.Patches[1].Enabled == FALSE);
  assert (strcmp (Cfg.Kernel.Patches[1].Identifier, "kernel") == 0);
  assert (strcmp (Cfg.Kernel.Patches[1].Arch, "Any") == 0);
  assert (Cfg.Kernel.Quirks.TranslateGxfToHvc == TRUE);
  assert (Cfg.Kernel.Quirks.AllowKernelVfsMount == TRUE);
  assert (Cfg.Kernel.Quirks.DisableAksSepWait == TRUE);
  assert (Cfg.Kernel.Quirks.EnableUserPatchHook == TRUE);
  assert (Cfg.Adt.AddCount == 1U);
  assert (strcmp (Cfg.Adt.Adds[0].Path, "/arm-io/synth-usb") == 0);
  assert (Cfg.Adt.Adds[0].PropertyCount == 4U);
  assert ((strcmp (Cfg.Adt.Adds[0].Properties[0].Name, "compatible") == 0) &&
          (Cfg.Adt.Adds[0].Properties[0].Size == 17U) &&
          (strcmp ((CONST CHAR8 *)Cfg.Adt.Adds[0].Properties[0].Data, "vendor,synth-usb") == 0));
  assert ((strcmp (Cfg.Adt.Adds[0].Properties[1].Name, "reg") == 0) && (Cfg.Adt.Adds[0].Properties[1].Size == 4U) &&
          (memcmp (Cfg.Adt.Adds[0].Properties[1].Data, "ABCD", 4U) == 0));
  assert ((strcmp (Cfg.Adt.Adds[0].Properties[2].Name, "stream-id") == 0) &&
          (Cfg.Adt.Adds[0].Properties[2].Size == 4U) && (Cfg.Adt.Adds[0].Properties[2].Data[0] == 0x20U) &&
          (Cfg.Adt.Adds[0].Properties[2].Data[1] == 0x08U));
  assert ((strcmp (Cfg.Adt.Adds[0].Properties[3].Name, "enabled") == 0) && (Cfg.Adt.Adds[0].Properties[3].Size == 4U) &&
          (Cfg.Adt.Adds[0].Properties[3].Data[0] == 1U));
  assert ((Cfg.Adt.DeleteCount == 1U) && (strcmp (Cfg.Adt.Deletes[0], "/arm-io/obsolete") == 0));
  assert (Cfg.Adt.FileCount == 2U);
  assert ((strcmp (Cfg.Adt.Files[0].Path, "/arm-io/synth-gpu") == 0) &&
          (strcmp (Cfg.Adt.Files[0].Property, "firmware-blob") == 0) &&
          (strcmp (Cfg.Adt.Files[0].File, "Firmware/synth.bin") == 0) && (Cfg.Adt.Files[0].Enabled == TRUE));
  assert ((strcmp (Cfg.Adt.Files[1].Property, "disabled-blob") == 0) && (Cfg.Adt.Files[1].Enabled == FALSE));
  AcConfigFree (&Cfg);
  assert (gLiveAllocs == 0);

  //
  // 2. Parse generic Plist DOM (strings, signed/hex integers, base64 data).
  //
  const char *SampleDom = "<plist version=\"1.0\"><dict>"
                          "<key>ProductVersion</key><string>99.1</string>"
                          "<key>Count</key><integer>-42</integer>"
                          "<key>Hex</key><integer>0x1234</integer>"
                          "<key>Blob</key><data>QUJDRA==</data>"
                          "<key>EmptyStr</key><string/>"
                          "</dict></plist>";

  Root   = NULL;
  Status = AcPlistParse (&MemOps, SampleDom, strlen (SampleDom), &Root);
  assert (Status == RETURN_SUCCESS);
  assert (strcmp (AcPlistDictGetString (Root, "ProductVersion"), "99.1") == 0);
  assert (AcPlistDictGetInteger (Root, "Count", &IntVal) && (IntVal == -42));
  assert (AcPlistDictGetInteger (Root, "Hex", &IntVal) && (IntVal == 0x1234));
  BlobNode = AcPlistDictGet (Root, "Blob");
  assert ((BlobNode != NULL) && (BlobNode->Type == AcPlistTypeData));
  assert ((BlobNode->u.Data.Size == 4U) && (memcmp (BlobNode->u.Data.Bytes, "ABCD", 4U) == 0));
  assert (strcmp (AcPlistDictGetString (Root, "EmptyStr"), "") == 0);
  AcPlistFree (&MemOps, Root);
  assert (gLiveAllocs == 0);

  //
  // 2b. Verify Kernel.Quirks default to FALSE and Platform.Compatible accepts string arrays.
  //
  const char *MinimalConfig = "<plist version=\"1.0\"><dict>"
                              "<key>Platform</key><dict><key>Compatible</key><array>"
                              "<string>S100AP</string><string>SynthBook1,1</string><string>AppleARM</string>"
                              "</array></dict>"
                              "<key>Kernel</key><dict></dict>"
                              "</dict></plist>";
  Status                    = AcConfigParse (&MemOps, MinimalConfig, strlen (MinimalConfig), &Cfg);
  assert (Status == RETURN_SUCCESS);
  assert (strcmp (Cfg.Platform.Compatible, "S100AP;SynthBook1,1;AppleARM") == 0);
  assert (Cfg.Kernel.Quirks.TranslateGxfToHvc == FALSE);
  assert (Cfg.Kernel.Quirks.AllowKernelVfsMount == FALSE);
  assert (Cfg.Kernel.Quirks.DisableAksSepWait == FALSE);
  assert (Cfg.Kernel.Quirks.EnableUserPatchHook == FALSE);
  AcConfigFree (&Cfg);
  assert (gLiveAllocs == 0);

  //
  // 3. Reject malformed XML cleanly without leaking memory.
  //
  const char *BadXml = "<plist><dict><key>UEFI</key><array><string>unclosed</dict></plist>";
  Status             = AcConfigParse (&MemOps, BadXml, strlen (BadXml), &Cfg);
  assert (RETURN_ERROR (Status));
  assert (gLiveAllocs == 0);

  printf ("AcConfigurationLibTest: PASS\n");
  return 0;
}
