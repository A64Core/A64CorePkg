/** @file
  Host-side synthetic unit tests for AcAdtLib (ADT DOM, binary codec, ACPI mapping).

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NULL
#include <Library/AcAdtLib.h>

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

VOID *EFIAPI
SetMem (OUT VOID *Buffer, IN UINTN Length, IN UINT8 Value)
{
  return memset (Buffer, Value, Length);
}

INTN EFIAPI
CompareMem (IN CONST VOID *DestinationBuffer, IN CONST VOID *SourceBuffer, IN UINTN Length)
{
  return memcmp (DestinationBuffer, SourceBuffer, Length);
}

STATIC int gLiveAllocs = 0;

STATIC VOID *EFIAPI
TestAlloc (IN VOID *Context, IN UINTN Size)
{
  (VOID) Context;
  gLiveAllocs++;
  return malloc ((size_t)Size);
}

STATIC VOID EFIAPI
TestFree (IN VOID *Context, IN VOID *Buffer)
{
  (VOID) Context;
  if (Buffer != NULL) {
    gLiveAllocs--;
    free (Buffer);
  }
}

STATIC UINT32
ReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC UINT64
ReadLe64 (IN CONST UINT8 *Ptr)
{
  return ((UINT64)ReadLe32 (Ptr)) | (((UINT64)ReadLe32 (Ptr + 4U)) << 32);
}

STATIC VOID
TestDomAndBinaryRoundTrip (VOID)
{
  AC_ADT_MEM_OPS MemOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE   *Tree;
  AC_ADT_TREE   *Parsed;
  AC_ADT_NODE   *Node;
  CONST VOID    *PropData;
  UINT32         PropSize;
  UINT8         *Bin1;
  UINT8         *Bin2;
  UINTN          Size1;
  UINTN          Size2;
  UINT8          UnalignedVal[5] = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U};
  RETURN_STATUS  Status;

  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtEnsurePath (Tree, "/alpha/beta", &Node) == RETURN_SUCCESS);
  assert (AcAdtSetProperty (Tree, Node, "odd-bytes", UnalignedVal, sizeof (UnalignedVal)) == RETURN_SUCCESS);
  assert (AcAdtSetPropertyU32 (Tree, Node, "answer", 42U) == RETURN_SUCCESS);
  assert (AcAdtSetPropertyU32 (Tree, Node, "answer", 99U) == RETURN_SUCCESS); // upsert
  assert (AcAdtSetPropertyString (Tree, Node, "temp", "remove-me") == RETURN_SUCCESS);
  assert (AcAdtRemoveProperty (Tree, Node, "temp") == RETURN_SUCCESS);
  assert (AcAdtRemoveProperty (Tree, Node, "temp") == RETURN_NOT_FOUND);

  // Test node removal (root rejected, missing returns NOT_FOUND, valid child subtree removed cleanly)
  assert (AcAdtEnsurePath (Tree, "/alpha/remove-me/grandchild", &Node) == RETURN_SUCCESS);
  assert (AcAdtSetPropertyU32 (Tree, Node, "flag", 1U) == RETURN_SUCCESS);
  assert (AcAdtRemoveNodeByPath (Tree, "/") == RETURN_INVALID_PARAMETER);
  assert (AcAdtRemoveNodeByPath (Tree, "/alpha/missing") == RETURN_NOT_FOUND);
  assert (AcAdtRemoveNodeByPath (Tree, "/alpha/remove-me") == RETURN_SUCCESS);
  assert (AcAdtFindNodeByPath (Tree, "/alpha/remove-me") == NULL);
  assert (AcAdtFindNodeByPath (Tree, "/alpha/remove-me/grandchild") == NULL);
  assert (AcAdtFindNodeByPath (Tree, "/alpha/beta") != NULL);

  // Measure size
  Size1  = 0U;
  Status = AcAdtSerialize (Tree, NULL, &Size1);
  assert ((Status == RETURN_BUFFER_TOO_SMALL) && (Size1 > 0U) && ((Size1 & 3U) == 0U));

  Bin1   = (UINT8 *)malloc (Size1);
  Status = AcAdtSerialize (Tree, Bin1, &Size1);
  assert (Status == RETURN_SUCCESS);

  // Parse back and verify values
  assert (AcAdtParse (&MemOps, Bin1, Size1, &Parsed) == RETURN_SUCCESS);
  Node = AcAdtFindNodeByPath (Parsed, "/alpha/beta");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "odd-bytes", &PropData, &PropSize) == RETURN_SUCCESS);
  assert ((PropSize == 5U) && (memcmp (PropData, UnalignedVal, 5U) == 0));
  assert (AcAdtGetProperty (Node, "answer", &PropData, &PropSize) == RETURN_SUCCESS);
  assert ((PropSize == 4U) && (ReadLe32 ((CONST UINT8 *)PropData) == 99U));
  assert (AcAdtGetProperty (Node, "temp", &PropData, &PropSize) == RETURN_NOT_FOUND);

  // Re-serialize and confirm byte-for-byte identity
  Size2 = Size1;
  Bin2  = (UINT8 *)malloc (Size2);
  assert (AcAdtSerialize (Parsed, Bin2, &Size2) == RETURN_SUCCESS);
  assert ((Size2 == Size1) && (memcmp (Bin1, Bin2, Size1) == 0));

  free (Bin1);
  free (Bin2);
  AcAdtDestroy (Tree);
  AcAdtDestroy (Parsed);
  assert (gLiveAllocs == 0);
}

STATIC VOID
BuildSyntheticAcpiInfo (OUT AC_ACPI_PLATFORM_INFO *Acpi)
{
  memset (Acpi, 0, sizeof (*Acpi));
  Acpi->HasFadt       = TRUE;
  Acpi->PsciCompliant = TRUE;
  Acpi->PsciUseHvc    = TRUE;

  Acpi->HasMadt                       = TRUE;
  Acpi->Gic.HasGicd                   = TRUE;
  Acpi->Gic.GicVersion                = 3U;
  Acpi->Gic.GicdBaseAddress           = 0x17A00000ULL;
  Acpi->Gic.GicrRangeCount            = 1U;
  Acpi->Gic.GicrRanges[0].BaseAddress = 0x17A60000ULL;
  Acpi->Gic.GicrRanges[0].Length      = 0x00100000U;
  Acpi->Gic.ItsCount                  = 1U;
  Acpi->Gic.Its[0].ItsId              = 0U;
  Acpi->Gic.Its[0].BaseAddress        = 0x17A20000ULL;

  Acpi->CpuCount                     = 4U;
  Acpi->ClusterCount                 = 2U;
  Acpi->HasPpttTopology              = TRUE;
  Acpi->Cpus[0].Mpidr                = 0x0000ULL;
  Acpi->Cpus[0].ClusterId            = 0U;
  Acpi->Cpus[0].PowerEfficiencyClass = 0U;
  Acpi->Cpus[0].L1ICacheSize         = 65536U;
  Acpi->Cpus[0].L1DCacheSize         = 65536U;
  Acpi->Cpus[0].L2CacheSize          = 1048576U;
  Acpi->Cpus[0].L3CacheSize          = 8388608U;
  Acpi->Cpus[0].CacheLineSize        = 64U;
  Acpi->Cpus[1]                      = Acpi->Cpus[0];
  Acpi->Cpus[1].Mpidr                = 0x0001ULL;
  Acpi->Cpus[2]                      = Acpi->Cpus[0];
  Acpi->Cpus[2].Mpidr                = 0x0100ULL;
  Acpi->Cpus[2].ClusterId            = 1U;
  Acpi->Cpus[2].PowerEfficiencyClass = 1U;
  Acpi->Cpus[3]                      = Acpi->Cpus[2];
  Acpi->Cpus[3].Mpidr                = 0x0101ULL;

  Acpi->HasGtdt                = TRUE;
  Acpi->Timer.NonSecureEl1Gsiv = 30U;
  Acpi->Timer.VirtualTimerGsiv = 27U;
  Acpi->Timer.NonSecureEl2Gsiv = 26U;
  Acpi->Timer.SecureEl1Gsiv    = 29U;

  Acpi->HasSerial            = TRUE;
  Acpi->Serial.InterfaceType = AC_ACPI_UART_PL011;
  Acpi->Serial.BaseAddress   = 0x09000000ULL;
  Acpi->Serial.BaudRate      = 115200U;
  Acpi->Serial.InterruptGsiv = 33U;

  Acpi->HasMcfg                               = TRUE;
  Acpi->HasIort                               = TRUE;
  Acpi->PcieSegmentCount                      = 1U;
  Acpi->PcieSegments[0].BaseAddress           = 0x4010000000ULL;
  Acpi->PcieSegments[0].SegmentGroup          = 0U;
  Acpi->PcieSegments[0].StartBus              = 0U;
  Acpi->PcieSegments[0].EndBus                = 0xFFU;
  Acpi->PcieSegments[0].HasCca                = TRUE;
  Acpi->PcieSegments[0].DmaCoherent           = TRUE;
  Acpi->PcieSegments[0].HasIort               = TRUE;
  Acpi->PcieSegments[0].IortItsId             = 7U;
  Acpi->PcieSegments[0].WindowCount           = 1U;
  Acpi->PcieSegments[0].Windows[0].Type       = AcAcpiPcieWindowMem32;
  Acpi->PcieSegments[0].Windows[0].PciAddress = 0x10000000ULL;
  Acpi->PcieSegments[0].Windows[0].CpuAddress = 0x10000000ULL;
  Acpi->PcieSegments[0].Windows[0].Length     = 0x2EFF0000ULL;
  Acpi->PcieSegments[0].PrtCount              = 1U;
  Acpi->PcieSegments[0].Prt[0].Device         = 2U;
  Acpi->PcieSegments[0].Prt[0].Pin            = 0U;
  Acpi->PcieSegments[0].Prt[0].Gsiv           = 36U;

  Acpi->HasAmlTopology      = TRUE;
  Acpi->PlatformDeviceCount = 1U;
  strcpy (Acpi->PlatformDevices[0].Name, "USB0");
  strcpy (Acpi->PlatformDevices[0].Hid, "PNP0D10");
  strcpy (Acpi->PlatformDevices[0].Uid, "1");
  Acpi->PlatformDevices[0].HasCca              = TRUE;
  Acpi->PlatformDevices[0].DmaCoherent         = TRUE;
  Acpi->PlatformDevices[0].MmioCount           = 1U;
  Acpi->PlatformDevices[0].Mmio[0].BaseAddress = 0x0A000000ULL;
  Acpi->PlatformDevices[0].Mmio[0].Length      = 0x10000ULL;
  Acpi->PlatformDevices[0].IrqCount            = 1U;
  Acpi->PlatformDevices[0].Irqs[0].Gsiv        = 48U;
  Acpi->PlatformDevices[0].Irqs[0].Flags       = AC_ACPI_IRQ_FLAG_ACTIVE_LOW;
}

STATIC VOID
TestAcpiMappingAndOverlay (VOID)
{
  AC_ADT_MEM_OPS        MemOps = {NULL, TestAlloc, TestFree};
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_ADT_BOOT_CONTEXT   BootCtx;
  AC_ADT_TREE          *Tree;
  AC_ADT_TREE          *Parsed;
  AC_ADT_NODE          *Node;
  CONST VOID           *Data;
  UINT32                Size;
  UINT8                 Seed[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  AC_ADT_PCI_DEVICE     SynthPci;
  UINT8                *Bin;
  UINTN                 BinSize;

  BuildSyntheticAcpiInfo (&Acpi);
  memset (&SynthPci, 0, sizeof (SynthPci));
  SynthPci.Segment             = 0U;
  SynthPci.Bus                 = 0U;
  SynthPci.Device              = 2U;
  SynthPci.Function            = 0U;
  SynthPci.VendorId            = 0x1AF4U;
  SynthPci.DeviceId            = 0x1001U;
  SynthPci.RevisionId          = 1U;
  SynthPci.BaseClass           = 0x01U;
  SynthPci.SubClass            = 0x00U;
  SynthPci.ProgIf              = 0x00U;
  SynthPci.SubsystemVendorId   = 0x1AF4U;
  SynthPci.SubsystemId         = 0x0002U;
  SynthPci.InterruptPin        = 1U;
  SynthPci.HasMsix             = TRUE;
  SynthPci.BarCount            = 1U;
  SynthPci.Bars[0].BarIndex    = 0U;
  SynthPci.Bars[0].Flags       = AC_ADT_PCI_BAR_FLAG_64BIT;
  SynthPci.Bars[0].BaseAddress = 0x10040000ULL;
  SynthPci.Bars[0].Length      = 0x4000ULL;

  memset (&BootCtx, 0, sizeof (BootCtx));
  BootCtx.TimebaseFrequency          = 24000000ULL;
  BootCtx.MemorySize                 = 0x200000000ULL;
  BootCtx.Compatible                 = "synth,arm64-platform";
  BootCtx.Model                      = "SynthARM64";
  BootCtx.BootUuid                   = "11111111-2222-3333-4444-555555555555";
  BootCtx.RandomSeed                 = Seed;
  BootCtx.RandomSeedSize             = sizeof (Seed);
  BootCtx.PciDevices                 = &SynthPci;
  BootCtx.PciDeviceCount             = 1U;
  BootCtx.VirtualMmioBase            = 0x30000000ULL;
  BootCtx.HasBootTimeUtc             = TRUE;
  BootCtx.BootTimeUtc                = 1767225600ULL;
  BootCtx.BootTimeCntvct             = 0x123456789ULL;
  BootCtx.BootTimeZoneMinutes        = -480;
  BootCtx.Platform.ArmIoCompatible   = "arm-io,synth";
  BootCtx.Platform.TargetType        = "S100";
  BootCtx.Platform.SerialNumber      = "SYNTH0000001";
  BootCtx.Platform.MlbSerialNumber   = "SYNTHMLB000000001";
  BootCtx.Platform.HasChipId         = TRUE;
  BootCtx.Platform.ChipId            = 0x8103U;
  BootCtx.Platform.HasUniqueChipId   = TRUE;
  BootCtx.Platform.UniqueChipId      = 0x0123456789ABCDEFULL;
  BootCtx.Platform.HasBoardId        = TRUE;
  BootCtx.Platform.BoardId           = 0x12U;
  BootCtx.Platform.HasChipRevision   = TRUE;
  BootCtx.Platform.ChipRevision      = 0x10U;
  BootCtx.Platform.FirmwareVersion   = "A64Core-0.1";
  BootCtx.Platform.IBootBuildVariant = "RELEASE";
  BootCtx.Platform.HasDebugEnabled   = TRUE;
  BootCtx.Platform.DebugEnabled      = TRUE;
  BootCtx.Platform.CryptoHashMethod  = "sha2-384";
  BootCtx.Platform.HasUdidVersion    = TRUE;
  BootCtx.Platform.UdidVersion       = 2U;

  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);

  // Add pre-existing custom node & chosen property to verify overlay preservation
  assert (AcAdtEnsurePath (Tree, "/custom-base", &Node) == RETURN_SUCCESS);
  assert (AcAdtSetPropertyString (Tree, Node, "keep", "yes") == RETURN_SUCCESS);
  assert (AcAdtEnsurePath (Tree, "/chosen", &Node) == RETURN_SUCCESS);
  assert (AcAdtSetPropertyString (Tree, Node, "existing-prop", "preserved") == RETURN_SUCCESS);

  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, &BootCtx) == RETURN_SUCCESS);
  assert (AcAdtAddMemoryMapEntry (Tree, "DeviceTree", 0x82000000ULL, 0x10000ULL) == RETURN_SUCCESS);

  // Serialize and parse back
  BinSize = 0U;
  assert (AcAdtSerialize (Tree, NULL, &BinSize) == RETURN_BUFFER_TOO_SMALL);
  Bin = (UINT8 *)malloc (BinSize);
  assert (AcAdtSerialize (Tree, Bin, &BinSize) == RETURN_SUCCESS);
  assert (AcAdtParse (&MemOps, Bin, BinSize, &Parsed) == RETURN_SUCCESS);

  // Verify preserved base nodes
  Node = AcAdtFindNodeByPath (Parsed, "/custom-base");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "keep", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "yes") == 0);

  // Verify /chosen and /chosen/memory-map
  Node = AcAdtFindNodeByPath (Parsed, "/chosen");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "existing-prop", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "preserved") == 0);
  assert (AcAdtGetProperty (Node, "boot-uuid", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "11111111-2222-3333-4444-555555555555") == 0);

  Node = AcAdtFindNodeByPath (Parsed, "/chosen/memory-map");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "DeviceTree", &Data, &Size) == RETURN_SUCCESS);
  assert ((Size == 16U) && (ReadLe64 ((CONST UINT8 *)Data) == 0x82000000ULL) &&
          (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));

  // Verify root platform identity, /chosen identity + CHRP NVRAM bank, /chosen/iBoot, and /product/udid-version
  Node = AcAdtGetRoot (Parsed);
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "target-type", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "S100") == 0));
  assert ((AcAdtGetProperty (Node, "serial-number", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "SYNTH0000001") == 0));
  assert ((AcAdtGetProperty (Node, "mlb-serial-number", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "SYNTHMLB000000001") == 0));

  Node = AcAdtFindNodeByPath (Parsed, "/chosen");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "nvram-proxy-data", &Data, &Size) == RETURN_SUCCESS) &&
          (Size == 0x2000U) && (((CONST UINT8 *)Data)[0] == 0x5AU) && (((CONST UINT8 *)Data)[0x20] == 0x70U));
  assert ((AcAdtGetProperty (Node, "chip-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0x8103U));
  assert ((AcAdtGetProperty (Node, "unique-chip-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 8U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x0123456789ABCDEFULL));
  assert ((AcAdtGetProperty (Node, "board-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0x12U));
  assert ((AcAdtGetProperty (Node, "chip-revision", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0x10U));
  assert ((AcAdtGetProperty (Node, "firmware-version", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "A64Core-0.1") == 0));
  assert ((AcAdtGetProperty (Node, "boot-time-utc", &Data, &Size) == RETURN_SUCCESS) && (Size == 8U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 1767225600ULL));
  assert ((AcAdtGetProperty (Node, "boot-time-cntvct", &Data, &Size) == RETURN_SUCCESS) && (Size == 8U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x123456789ULL));
  assert ((AcAdtGetProperty (Node, "boot-time-zone", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          ((INT32)ReadLe32 ((CONST UINT8 *)Data) == -480));

  Node = AcAdtFindNodeByPath (Parsed, "/chosen/iBoot");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "iboot-build-variant", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "RELEASE") == 0));

  Node = AcAdtFindNodeByPath (Parsed, "/product");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "udid-version", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 2U));

  // Verify /cpus/cpu0 is running (E cluster) and /cpus/cpu2 is standby (P cluster)
  Node = AcAdtFindNodeByPath (Parsed, "/cpus/cpu0");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "state", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "running") == 0);
  assert (AcAdtGetProperty (Node, "cluster-type", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "E") == 0);
  assert ((AcAdtGetProperty (Node, "cpu-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30000000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert ((AcAdtGetProperty (Node, "acc-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30100000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert ((AcAdtGetProperty (Node, "cpm-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30180000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert (AcAdtGetProperty (Node, "no-aic-ipi-required", &Data, &Size) == RETURN_SUCCESS);
  assert (AcAdtGetProperty (Node, "function-enable_core", &Data, &Size) == RETURN_NOT_FOUND);

  Node = AcAdtFindNodeByPath (Parsed, "/cpus/cpu2");
  assert (Node != NULL);
  assert ((AcAdtGetProperty (Node, "cpu-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30020000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert ((AcAdtGetProperty (Node, "acc-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30110000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert ((AcAdtGetProperty (Node, "cpm-impl-reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x30190000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));
  assert (AcAdtGetProperty (Node, "no-aic-ipi-required", &Data, &Size) == RETURN_SUCCESS);
  assert ((AcAdtGetProperty (Node, "function-enable_core", &Data, &Size) == RETURN_SUCCESS) && (Size == 12U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 0U) == 3U) && (ReadLe32 ((CONST UINT8 *)Data + 4U) == 0x436F7265U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 8U) == 2U));
  assert (AcAdtGetProperty (Node, "state", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "standby") == 0);
  assert (AcAdtGetProperty (Node, "cluster-type", &Data, &Size) == RETURN_SUCCESS);
  assert (strcmp ((CONST CHAR8 *)Data, "P") == 0);
  assert (AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS);
  assert ((Size == 4U) && (ReadLe32 ((CONST UINT8 *)Data) == 0x0100U));
  assert ((AcAdtGetProperty (Node, "interrupt-parent", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 2U));
  assert ((AcAdtGetProperty (Node, "interrupts", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0U));
  assert (AcAdtGetProperty (Node, "cluster-id", &Data, &Size) == RETURN_SUCCESS);
  assert ((Size == 4U) && (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert (AcAdtGetProperty (Node, "l3-cache-size", &Data, &Size) == RETURN_SUCCESS);
  assert ((Size == 4U) && (ReadLe32 ((CONST UINT8 *)Data) == 8388608U));

  // Verify /psci, /arm-io (1:1 identity ranges), /arm-io/gic, /arm-io/timer, /arm-io/uart0
  Node = AcAdtFindNodeByPath (Parsed, "/psci");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "method", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "hvc") == 0));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "ranges", &Data, &Size) == RETURN_SUCCESS) && (Size == 24U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x09000000ULL) &&
          (ReadLe64 ((CONST UINT8 *)Data + 16U) == (0x10000000000ULL - 0x09000000ULL)));
  assert ((AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "arm-io,synth") == 0));
  assert ((AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 32U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x301D0000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 16U) == 0x301D1000ULL));
  assert (AcAdtGetProperty (Node, "no-clock-gate", &Data, &Size) == RETURN_SUCCESS);
  assert (AcAdtGetProperty (Node, "no-power-gate", &Data, &Size) == RETURN_SUCCESS);
  assert ((AcAdtGetProperty (Node, "usbphy-frequency", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 24000000U));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/aic");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "aic,1") == 0));
  assert ((AcAdtGetProperty (Node, "interrupt-controller", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "master") == 0));
  assert ((AcAdtGetProperty (Node, "#main-cpus", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 4U));
  assert ((AcAdtGetProperty (Node, "ipid-mask", &Data, &Size) == RETURN_SUCCESS) && (Size == 124U));
  assert ((AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == (0x301E0000ULL - 0x09000000ULL)) &&
          (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000ULL));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/ac-smp");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "a64core,arm-smp") == 0));
  assert ((AcAdtGetProperty (Node, "AAPL,phandle", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 3U));
  assert ((AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == (0x301F0000ULL - 0x09000000ULL)) &&
          (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x1000ULL));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/gic");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 32U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == (0x17A00000ULL - 0x09000000ULL)) &&
          (ReadLe64 ((CONST UINT8 *)Data + 16U) == (0x17A60000ULL - 0x09000000ULL)));
  assert ((AcAdtGetProperty (Node, "#interrupt-cells", &Data, &Size) == RETURN_SUCCESS) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 3U));
  assert ((AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "arm,gic-v3") == 0));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/timer");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "interrupts", &Data, &Size) == RETURN_SUCCESS) && (Size == 48U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 0U) == 1U) && (ReadLe32 ((CONST UINT8 *)Data + 4U) == 13U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 12U) == 1U) && (ReadLe32 ((CONST UINT8 *)Data + 16U) == 14U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 24U) == 1U) && (ReadLe32 ((CONST UINT8 *)Data + 28U) == 11U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 36U) == 1U) && (ReadLe32 ((CONST UINT8 *)Data + 40U) == 10U));

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/uart0");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0ULL));
  assert ((AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "arm,pl011") == 0));
  assert ((AcAdtGetProperty (Node, "interrupts", &Data, &Size) == RETURN_SUCCESS) && (Size == 12U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 0U) == 0U) && (ReadLe32 ((CONST UINT8 *)Data + 4U) == 1U));

  // Verify virtual MMIO /arm-io/sep/iop-sep-nub/InvalidateHmac node
  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/sep/iop-sep-nub/InvalidateHmac");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "config", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "reg-block", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0x301FC000ULL) && (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x1000ULL));
  assert ((AcAdtGetProperty (Node, "sio-hmac1-offset", &Data, &Size) == RETURN_SUCCESS) && (Size == 8U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 0ULL));
  assert ((AcAdtGetProperty (Node, "sio-hmac1-disable-mask", &Data, &Size) == RETURN_SUCCESS) && (Size == 8U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == 1ULL));

  // Verify /arm-io/pcie0 (ranges, interrupt-map, dma-coherent, iort-its-id) and PCI child device
  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/pcie0");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == (0x4010000000ULL - 0x09000000ULL)) &&
          (ReadLe64 ((CONST UINT8 *)Data + 8U) == 0x10000000ULL));
  assert ((AcAdtGetProperty (Node, "ranges", &Data, &Size) == RETURN_SUCCESS) && (Size == 28U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 0U) == 0x02000000U) &&
          (ReadLe64 ((CONST UINT8 *)Data + 4U) == 0x10000000ULL) &&
          (ReadLe64 ((CONST UINT8 *)Data + 12U) == (0x10000000ULL - 0x09000000ULL)) &&
          (ReadLe64 ((CONST UINT8 *)Data + 20U) == 0x2EFF0000ULL));
  assert ((AcAdtGetProperty (Node, "interrupt-map", &Data, &Size) == RETURN_SUCCESS) && (Size == 24U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 16U) == 2U) && (ReadLe32 ((CONST UINT8 *)Data + 20U) == 4U));
  assert ((AcAdtGetProperty (Node, "interrupt-parent", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 2U));
  assert ((AcAdtGetProperty (Node, "interrupts", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 4U));
  assert ((AcAdtGetProperty (Node, "iort-its-id", &Data, &Size) == RETURN_SUCCESS) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 7U));
  assert (AcAdtGetProperty (Node, "dma-coherent", &Data, &Size) == RETURN_SUCCESS);

  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/pcie0/pci1af4,1001@00,02,0");
  assert (Node != NULL);
  assert ((AcAdtGetProperty (Node, "vendor-id", &Data, &Size) == RETURN_SUCCESS) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0x1AF4U));
  assert ((AcAdtGetProperty (Node, "assigned-addresses", &Data, &Size) == RETURN_SUCCESS) && (Size == 20U) &&
          (ReadLe64 ((CONST UINT8 *)Data + 4U) == 0x10040000ULL) &&
          (ReadLe64 ((CONST UINT8 *)Data + 12U) == 0x4000ULL));
  assert (AcAdtGetProperty (Node, "msix-capable", &Data, &Size) == RETURN_SUCCESS);

  // Verify /arm-io/acpi-dev0
  Node = AcAdtFindNodeByPath (Parsed, "/arm-io/acpi-dev0");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "acpi-hid", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "PNP0D10") == 0));
  assert ((AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 16U) &&
          (ReadLe64 ((CONST UINT8 *)Data) == (0x0A000000ULL - 0x09000000ULL)));
  assert ((AcAdtGetProperty (Node, "interrupts", &Data, &Size) == RETURN_SUCCESS) && (Size == 12U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 0U) == 0U) && (ReadLe32 ((CONST UINT8 *)Data + 4U) == 16U) &&
          (ReadLe32 ((CONST UINT8 *)Data + 8U) == 8U));

  free (Bin);
  AcAdtDestroy (Tree);
  AcAdtDestroy (Parsed);
  assert (gLiveAllocs == 0);
}

STATIC VOID
TestPlatformCompatibleListAndSecurityProps (VOID)
{
  AC_ADT_MEM_OPS        MemOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE          *Tree   = NULL;
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_ADT_BOOT_CONTEXT   BootCtx;
  AC_ADT_NODE          *Node;
  CONST VOID           *Data;
  UINT32                Size;
  CONST CHAR8           ExpectedCompat[] = "S100AP\0SynthBook1,1\0AppleARM";

  memset (&Acpi, 0, sizeof (Acpi));
  memset (&BootCtx, 0, sizeof (BootCtx));

  BootCtx.Platform.Model                  = "SynthBook1,1";
  BootCtx.Platform.Compatible             = "S100AP; SynthBook1,1; AppleARM";
  BootCtx.Platform.TargetType             = "S100";
  BootCtx.Platform.ProductName            = "SynthBook Air";
  BootCtx.Platform.ProductDescription     = "SynthBook Air (Synthetic)";
  BootCtx.Platform.HasSecurityDomain      = TRUE;
  BootCtx.Platform.SecurityDomain         = 1U;
  BootCtx.Platform.HasChipEpoch           = TRUE;
  BootCtx.Platform.ChipEpoch              = 0U;
  BootCtx.Platform.HasProductionStatus    = TRUE;
  BootCtx.Platform.ProductionStatus       = TRUE;
  BootCtx.Platform.HasSecurityMode        = TRUE;
  BootCtx.Platform.SecurityMode           = TRUE;
  BootCtx.Platform.HasMixNMatchPrevention = TRUE;
  BootCtx.Platform.MixNMatchPrevention    = TRUE;
  BootCtx.Platform.HasInternalUseOnly     = TRUE;
  BootCtx.Platform.InternalUseOnly        = FALSE;
  BootCtx.Platform.HasEngineeringUseOnly  = TRUE;
  BootCtx.Platform.EngineeringUseOnly     = FALSE;
  BootCtx.Platform.HasResearchEnabled     = TRUE;
  BootCtx.Platform.ResearchEnabled        = FALSE;

  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, &BootCtx) == RETURN_SUCCESS);

  Node = AcAdtGetRoot (Tree);
  assert ((AcAdtGetProperty (Node, "compatible", &Data, &Size) == RETURN_SUCCESS) &&
          (Size == sizeof (ExpectedCompat)) && (memcmp (Data, ExpectedCompat, sizeof (ExpectedCompat)) == 0));
  assert ((AcAdtGetProperty (Node, "target-type", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "S100") == 0));

  Node = AcAdtFindNodeByPath (Tree, "/product");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "product-name", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "SynthBook Air") == 0));
  assert ((AcAdtGetProperty (Node, "product-description", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "SynthBook Air (Synthetic)") == 0));

  Node = AcAdtFindNodeByPath (Tree, "/chosen");
  assert (Node != NULL);
  assert ((AcAdtGetProperty (Node, "security-domain", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "chip-epoch", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0U));
  assert ((AcAdtGetProperty (Node, "certificate-production-status", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "effective-production-status-ap", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "certificate-security-mode", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "effective-security-mode-ap", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "mix-n-match-prevention-status", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 1U));
  assert ((AcAdtGetProperty (Node, "internal-use-only-unit", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0U));
  assert ((AcAdtGetProperty (Node, "engineering-use-only-unit", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0U));
  assert ((AcAdtGetProperty (Node, "research-enabled", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
          (ReadLe32 ((CONST UINT8 *)Data) == 0U));

  AcAdtDestroy (Tree);
  assert (gLiveAllocs == 0);
}

STATIC VOID
TestHeteroMtClusterSplit (VOID)
{
  AC_ADT_MEM_OPS        MemOps = {NULL, TestAlloc, TestFree};
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_ADT_TREE          *Tree;
  AC_ADT_NODE          *Node;
  CONST VOID           *Data;
  UINT32                Size;
  UINT32                Idx;
  CHAR8                 PathBuf[32];

  memset (&Acpi, 0, sizeof (Acpi));
  Acpi.HasMadt  = TRUE;
  Acpi.CpuCount = 8U;
  for (Idx = 0U; Idx < 8U; Idx++) {
    Acpi.Cpus[Idx].Mpidr                = ((UINT64)Idx << 8);
    Acpi.Cpus[Idx].PowerEfficiencyClass = (Idx < 4U) ? 0U : 1U;
  }

  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, NULL) == RETURN_SUCCESS);

  for (Idx = 0U; Idx < 8U; Idx++) {
    UINT32       ExpectedCluster = (Idx < 4U) ? 0U : 1U;
    UINT32       ExpectedCore    = Idx & 3U;
    UINT32       ExpectedReg     = (ExpectedCluster << 8) | ExpectedCore;
    CONST CHAR8 *ExpectedType    = (Idx < 4U) ? "E" : "P";

    snprintf (PathBuf, sizeof (PathBuf), "/cpus/cpu%u", Idx);
    Node = AcAdtFindNodeByPath (Tree, PathBuf);
    assert (Node != NULL);
    assert ((AcAdtGetProperty (Node, "cluster-type", &Data, &Size) == RETURN_SUCCESS) &&
            (strcmp ((CONST CHAR8 *)Data, ExpectedType) == 0));
    assert ((AcAdtGetProperty (Node, "cluster-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
            (ReadLe32 ((CONST UINT8 *)Data) == ExpectedCluster));
    assert ((AcAdtGetProperty (Node, "die-cluster-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
            (ReadLe32 ((CONST UINT8 *)Data) == ExpectedCluster));
    assert ((AcAdtGetProperty (Node, "l2-cache-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
            (ReadLe32 ((CONST UINT8 *)Data) == ExpectedCluster));
    assert ((AcAdtGetProperty (Node, "cluster-core-id", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
            (ReadLe32 ((CONST UINT8 *)Data) == ExpectedCore));
    assert ((AcAdtGetProperty (Node, "reg", &Data, &Size) == RETURN_SUCCESS) && (Size == 4U) &&
            (ReadLe32 ((CONST UINT8 *)Data) == ExpectedReg));
  }

  AcAdtDestroy (Tree);
  assert (gLiveAllocs == 0);
}

STATIC VOID
TestPcieSegmentFiltering (VOID)
{
  AC_ADT_MEM_OPS        MemOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE          *Tree   = NULL;
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_ADT_BOOT_CONTEXT   BootCtx;
  AC_ADT_PCI_DEVICE     LiveDev;

  memset (&Acpi, 0, sizeof (Acpi));
  memset (&BootCtx, 0, sizeof (BootCtx));
  memset (&LiveDev, 0, sizeof (LiveDev));

  Acpi.HasMcfg          = TRUE;
  Acpi.PcieSegmentCount = 3U;

  // Segment 0: explicitly disabled via ACPI _STA = 0
  Acpi.PcieSegments[0].BaseAddress  = 0x30000000ULL;
  Acpi.PcieSegments[0].SegmentGroup = 0U;
  Acpi.PcieSegments[0].StartBus     = 0U;
  Acpi.PcieSegments[0].EndBus       = 1U;
  Acpi.PcieSegments[0].HasSta       = TRUE;
  Acpi.PcieSegments[0].Sta          = 0U;

  // Segment 1: no _STA, but zero UEFI-enumerated devices (unpowered/empty)
  Acpi.PcieSegments[1].BaseAddress  = 0x38000000ULL;
  Acpi.PcieSegments[1].SegmentGroup = 1U;
  Acpi.PcieSegments[1].StartBus     = 0U;
  Acpi.PcieSegments[1].EndBus       = 1U;

  // Segment 2: active segment with a live UEFI PCIe device
  Acpi.PcieSegments[2].BaseAddress  = 0x3C000000ULL;
  Acpi.PcieSegments[2].SegmentGroup = 2U;
  Acpi.PcieSegments[2].StartBus     = 0U;
  Acpi.PcieSegments[2].EndBus       = 1U;
  Acpi.PcieSegments[2].HasSta       = TRUE;
  Acpi.PcieSegments[2].Sta          = 0x0FU;

  LiveDev.Segment   = 2U;
  LiveDev.Bus       = 1U;
  LiveDev.Device    = 0U;
  LiveDev.Function  = 0U;
  LiveDev.VendorId  = 0x1AF4U;
  LiveDev.DeviceId  = 0x1042U;
  LiveDev.BaseClass = 0x01U;
  LiveDev.SubClass  = 0x08U;
  LiveDev.ProgIf    = 0x02U;

  BootCtx.PciDevices     = &LiveDev;
  BootCtx.PciDeviceCount = 1U;

  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, &BootCtx) == RETURN_SUCCESS);

  // Disabled segment 0 and empty segment 1 are skipped; active segment 2 keeps stable /arm-io/pcie2 path
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie0") == NULL);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie1") == NULL);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie2") != NULL);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie2/pci1af4,1042@01,00,0") != NULL);

  AcAdtDestroy (Tree);
  assert (gLiveAllocs == 0);

  // Without UEFI PCIe enumeration, only explicitly _STA-disabled segment 0 is skipped
  Tree = NULL;
  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, NULL) == RETURN_SUCCESS);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie0") == NULL);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie1") != NULL);
  assert (AcAdtFindNodeByPath (Tree, "/arm-io/pcie2") != NULL);

  AcAdtDestroy (Tree);
  assert (gLiveAllocs == 0);
}

STATIC VOID
TestChrpNvramAddDelete (VOID)
{
  AC_ADT_MEM_OPS        MemOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE          *Tree   = NULL;
  AC_ACPI_PLATFORM_INFO Acpi;
  AC_ADT_BOOT_CONTEXT   BootCtx;
  AC_ADT_NODE          *Node;
  CONST VOID           *Data;
  UINT32                Size;
  CONST UINT8           BootArgsVal[] = "-v keepsyms=1";
  CONST UINT8           BinVal[]      = {0x00U, 0x00U, 0x41U, 0x80U, 0xFFU};
  CONST UINT8           KeepVal[]     = "keep";
  CONST UINT8           DropVal[]     = "drop";
  AC_ADT_NVRAM_ENTRY    InitAdds[2]   = {
    {"keep-var", KeepVal, sizeof (KeepVal), TRUE},
    {"drop-var", DropVal, sizeof (DropVal), TRUE},
  };
  CONST CHAR8       *Deletes[2] = {"drop-var", "boot-args"};
  AC_ADT_NVRAM_ENTRY Adds[2]    = {
    {"boot-args", BootArgsVal, sizeof (BootArgsVal), TRUE},
    {"bin-var", BinVal, sizeof (BinVal), FALSE},
  };
  CONST UINT8 *Bank;
  UINT32       S1;
  UINT32       S2;
  UINT32       Idx;
  CONST CHAR8 *P;
  BOOLEAN      SawKeep;
  BOOLEAN      SawBootArgs;
  BOOLEAN      SawBin;

  memset (&Acpi, 0, sizeof (Acpi));
  Acpi.CpuCount      = 1U;
  Acpi.Cpus[0].Mpidr = 0ULL;

  // Pass 1: seed initial CHRP NVRAM bank with keep-var and drop-var.
  assert (AcAdtCreate (&MemOps, &Tree) == RETURN_SUCCESS);
  memset (&BootCtx, 0, sizeof (BootCtx));
  BootCtx.NvramAdds     = InitAdds;
  BootCtx.NvramAddCount = 2U;
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, &BootCtx) == RETURN_SUCCESS);

  // Pass 2: delete drop-var (and pre-existing boot-args), add boot-args + bin-var.
  BootCtx.NvramDeletes     = Deletes;
  BootCtx.NvramDeleteCount = 2U;
  BootCtx.NvramAdds        = Adds;
  BootCtx.NvramAddCount    = 2U;
  assert (AcAdtPopulateFromAcpi (Tree, &Acpi, &BootCtx) == RETURN_SUCCESS);

  // Verify /options properties reflect Delete-then-Add.
  Node = AcAdtFindNodeByPath (Tree, "/options");
  assert (Node != NULL);
  assert (AcAdtGetProperty (Node, "drop-var", &Data, &Size) == RETURN_NOT_FOUND);
  assert ((AcAdtGetProperty (Node, "keep-var", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "keep") == 0));
  assert ((AcAdtGetProperty (Node, "boot-args", &Data, &Size) == RETURN_SUCCESS) &&
          (strcmp ((CONST CHAR8 *)Data, "-v keepsyms=1") == 0));
  assert ((AcAdtGetProperty (Node, "bin-var", &Data, &Size) == RETURN_SUCCESS) && (Size == sizeof (BinVal)) &&
          (memcmp (Data, BinVal, sizeof (BinVal)) == 0));

  // Verify CHRP v1 bank structure, Adler-32, and escaped common-partition entries.
  Node = AcAdtFindNodeByPath (Tree, "/chosen");
  assert ((Node != NULL) && (AcAdtGetProperty (Node, "nvram-proxy-data", &Data, &Size) == RETURN_SUCCESS) &&
          (Size == 0x2000U));
  Bank = (CONST UINT8 *)Data;
  assert ((Bank[0] == 0x5AU) && (Bank[0x20] == 0x70U));

  S1 = 1U;
  S2 = 0U;
  for (Idx = 20U; Idx < Size; Idx++) {
    S1 = (S1 + (UINT32)Bank[Idx]) % 65521U;
    S2 = (S2 + S1) % 65521U;
  }
  assert (ReadLe32 (Bank + 16U) == ((S2 << 16) | S1));

  SawKeep     = FALSE;
  SawBootArgs = FALSE;
  SawBin      = FALSE;
  P           = (CONST CHAR8 *)(Bank + 0x30U);
  while (((UINT32)((CONST UINT8 *)P - Bank) < Size) && (*P != '\0')) {
    if (strcmp (P, "keep-var=keep") == 0) {
      SawKeep = TRUE;
    } else if (strcmp (P, "boot-args=-v keepsyms=1") == 0) {
      SawBootArgs = TRUE;
    } else if (strncmp (P, "drop-var=", 9U) == 0) {
      assert (0 && "drop-var must be deleted from CHRP NVRAM");
    } else if (strncmp (P, "bin-var=", 8U) == 0) {
      // Expected CHRP escaping for {0x00,0x00,0x41,0x80,0xFF}: FF 82 41 FF 00 FF 7F
      CONST UINT8 ExpEsc[] = {0xFFU, 0x82U, 0x41U, 0xFFU, 0x00U, 0xFFU, 0x7FU, 0x00U};
      assert (memcmp (P + 8, ExpEsc, sizeof (ExpEsc)) == 0);
      SawBin = TRUE;
    }

    P += strlen (P) + 1U;
  }
  assert (SawKeep && SawBootArgs && SawBin);

  AcAdtDestroy (Tree);
  assert (gLiveAllocs == 0);
}

STATIC VOID
TestCorruptBinaryRejectedWithoutLeaks (VOID)
{
  AC_ADT_MEM_OPS MemOps = {NULL, TestAlloc, TestFree};
  AC_ADT_TREE   *Parsed;
  UINT8          Truncated[12] = {1, 0, 0, 0, 0, 0, 0, 0, 'x', 0, 0, 0};

  assert (AcAdtParse (&MemOps, Truncated, sizeof (Truncated), &Parsed) == RETURN_INVALID_PARAMETER);
  assert (gLiveAllocs == 0);
}

int
main (void)
{
  TestDomAndBinaryRoundTrip ();
  TestAcpiMappingAndOverlay ();
  TestHeteroMtClusterSplit ();
  TestPlatformCompatibleListAndSecurityProps ();
  TestPcieSegmentFiltering ();
  TestChrpNvramAddDelete ();
  TestCorruptBinaryRejectedWithoutLeaks ();
  printf ("AcAdtLibTest: PASS\n");
  return 0;
}
