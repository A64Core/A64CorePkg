/** @file
  Pure-C Qualcomm SecureLaunch (slbounce) PE image loader and TZ parameter builder.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Library/AcHandoffLib.h>
#include <Library/BaseMemoryLib.h>

#define AC_SL_PAGE_SIZE 0x1000U

#define AC_PE_DOS_MAGIC        0x5A4DU
#define AC_PE_NT_SIGNATURE     0x00004550U
#define AC_PE_MACHINE_ARM64    0xAA64U
#define AC_PE_OPT_MAGIC_PE32P  0x020BU
#define AC_PE_SUBSYS_BOOT_APP  16U
#define AC_PE_DIR_SECURITY_IDX 4U
#define AC_PE_MAX_IMAGE_SIZE   (64U * 1024U * 1024U)
#define AC_PE_MAX_SECTIONS     64U

#define AC_WIN_CERT_REVISION_2_0   0x0200U
#define AC_WIN_CERT_TYPE_PKCS_SIGN 0x0002U

#pragma pack(push, 1)
typedef struct {
  UINT16 Magic;
  UINT8  Reserved[58];
  UINT32 LfaNew;
} PE_DOS_HEADER;

typedef struct {
  UINT16 Machine;
  UINT16 NumberOfSections;
  UINT32 TimeDateStamp;
  UINT32 PointerToSymbolTable;
  UINT32 NumberOfSymbols;
  UINT16 SizeOfOptionalHeader;
  UINT16 Characteristics;
} PE_FILE_HEADER;

typedef struct {
  UINT32 VirtualAddress;
  UINT32 Size;
} PE_DATA_DIRECTORY;

typedef struct {
  UINT16            Magic;
  UINT8             MajorLinkerVersion;
  UINT8             MinorLinkerVersion;
  UINT32            SizeOfCode;
  UINT32            SizeOfInitializedData;
  UINT32            SizeOfUninitializedData;
  UINT32            AddressOfEntryPoint;
  UINT32            BaseOfCode;
  UINT64            ImageBase;
  UINT32            SectionAlignment;
  UINT32            FileAlignment;
  UINT16            MajorOperatingSystemVersion;
  UINT16            MinorOperatingSystemVersion;
  UINT16            MajorImageVersion;
  UINT16            MinorImageVersion;
  UINT16            MajorSubsystemVersion;
  UINT16            MinorSubsystemVersion;
  UINT32            Win32VersionValue;
  UINT32            SizeOfImage;
  UINT32            SizeOfHeaders;
  UINT32            CheckSum;
  UINT16            Subsystem;
  UINT16            DllCharacteristics;
  UINT64            SizeOfStackReserve;
  UINT64            SizeOfStackCommit;
  UINT64            SizeOfHeapReserve;
  UINT64            SizeOfHeapCommit;
  UINT32            LoaderFlags;
  UINT32            NumberOfRvaAndSizes;
  PE_DATA_DIRECTORY DataDirectory[16];
} PE_OPT_HEADER_64;

typedef struct {
  UINT8  Name[8];
  UINT32 VirtualSize;
  UINT32 VirtualAddress;
  UINT32 SizeOfRawData;
  UINT32 PointerToRawData;
  UINT32 PointerToRelocations;
  UINT32 PointerToLinenumbers;
  UINT16 NumberOfRelocations;
  UINT16 NumberOfLinenumbers;
  UINT32 Characteristics;
} PE_SECTION_HEADER;

typedef struct {
  UINT32 Length;
  UINT16 Revision;
  UINT16 CertificateType;
} PE_WIN_CERTIFICATE;
#pragma pack(pop)

_Static_assert (sizeof (AC_SL_TZ_DATA) == AC_SL_TZ_DATA_SIZE, "AC_SL_TZ_DATA size mismatch");
_Static_assert (sizeof (AC_SL_SMC_PARAMS) == 48U, "AC_SL_SMC_PARAMS size mismatch");

STATIC
BOOLEAN
PeValidateHeaders (IN CONST UINT8 *Bytes, IN UINTN RawSize, OUT CONST PE_FILE_HEADER **FileHdrOut,
                   OUT CONST PE_OPT_HEADER_64 **OptHdrOut, OUT CONST PE_SECTION_HEADER **SectionsOut)
{
  CONST PE_DOS_HEADER     *Dos;
  UINT32                   NtOff;
  UINT32                   Sig;
  CONST PE_FILE_HEADER    *FileHdr;
  CONST PE_OPT_HEADER_64  *OptHdr;
  UINTN                    SectionsOff;
  UINTN                    SectionsBytes;
  CONST PE_SECTION_HEADER *Sections;

  if ((Bytes == NULL) || (RawSize < sizeof (PE_DOS_HEADER))) {
    return FALSE;
  }

  Dos = (CONST PE_DOS_HEADER *)Bytes;
  if (Dos->Magic != AC_PE_DOS_MAGIC) {
    return FALSE;
  }

  NtOff = Dos->LfaNew;
  if ((NtOff < sizeof (PE_DOS_HEADER)) || ((UINTN)NtOff > RawSize) ||
      ((RawSize - (UINTN)NtOff) < (4U + sizeof (PE_FILE_HEADER) + sizeof (PE_OPT_HEADER_64)))) {
    return FALSE;
  }

  CopyMem (&Sig, Bytes + NtOff, sizeof (Sig));
  if (Sig != AC_PE_NT_SIGNATURE) {
    return FALSE;
  }

  FileHdr = (CONST PE_FILE_HEADER *)(Bytes + NtOff + 4U);
  if ((FileHdr->Machine != AC_PE_MACHINE_ARM64) || (FileHdr->NumberOfSections == 0U) ||
      (FileHdr->NumberOfSections > AC_PE_MAX_SECTIONS) || (FileHdr->SizeOfOptionalHeader < sizeof (PE_OPT_HEADER_64))) {
    return FALSE;
  }

  OptHdr = (CONST PE_OPT_HEADER_64 *)(Bytes + NtOff + 4U + sizeof (PE_FILE_HEADER));
  if ((OptHdr->Magic != AC_PE_OPT_MAGIC_PE32P) || (OptHdr->Subsystem != AC_PE_SUBSYS_BOOT_APP) ||
      (OptHdr->NumberOfRvaAndSizes <= AC_PE_DIR_SECURITY_IDX)) {
    return FALSE;
  }

  if ((OptHdr->SizeOfHeaders == 0U) || (OptHdr->SizeOfImage == 0U) || (OptHdr->SizeOfImage > AC_PE_MAX_IMAGE_SIZE) ||
      (OptHdr->SizeOfHeaders > OptHdr->SizeOfImage) || ((UINTN)OptHdr->SizeOfHeaders > RawSize)) {
    return FALSE;
  }

  SectionsOff = (UINTN)NtOff + 4U + sizeof (PE_FILE_HEADER) + (UINTN)FileHdr->SizeOfOptionalHeader;
  if (SectionsOff > RawSize) {
    return FALSE;
  }

  SectionsBytes = (UINTN)FileHdr->NumberOfSections * sizeof (PE_SECTION_HEADER);
  if ((RawSize - SectionsOff) < SectionsBytes) {
    return FALSE;
  }

  Sections = (CONST PE_SECTION_HEADER *)(Bytes + SectionsOff);

  *FileHdrOut  = FileHdr;
  *OptHdrOut   = OptHdr;
  *SectionsOut = Sections;
  return TRUE;
}

RETURN_STATUS
EFIAPI
AcHandoffSlbounceInspectPe (IN CONST VOID *RawData, IN UINTN RawSize, OUT AC_SL_PE_INFO *PeInfoOut)
{
  CONST UINT8             *Bytes;
  CONST PE_FILE_HEADER    *FileHdr;
  CONST PE_OPT_HEADER_64  *OptHdr;
  CONST PE_SECTION_HEADER *Sections;
  CONST PE_DATA_DIRECTORY *SecDir;
  PE_WIN_CERTIFICATE       CertHdr;
  UINT32                   Idx;
  UINT32                   ImagePages;
  UINT32                   CertPages;
  UINT32                   ControlPages;

  if ((RawData == NULL) || (RawSize == 0U) || (PeInfoOut == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes = (CONST UINT8 *)RawData;
  if (!PeValidateHeaders (Bytes, RawSize, &FileHdr, &OptHdr, &Sections)) {
    return RETURN_INVALID_PARAMETER;
  }

  ImagePages = (OptHdr->SizeOfImage + (AC_SL_PAGE_SIZE - 1U)) / AC_SL_PAGE_SIZE;
  if ((ImagePages == 0U) || (((UINT64)ImagePages * AC_SL_PAGE_SIZE) > (UINT64)AC_PE_MAX_IMAGE_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  /* Match standard 2 MiB minimum SecureLaunch PE workspace expected by firmware. */
  if (ImagePages < 512U) {
    ImagePages = 512U;
  }

  for (Idx = 0U; Idx < FileHdr->NumberOfSections; Idx++) {
    UINT64 RawEnd;
    UINT64 VirtEnd;

    if (Sections[Idx].SizeOfRawData == 0U) {
      continue;
    }

    RawEnd  = (UINT64)Sections[Idx].PointerToRawData + (UINT64)Sections[Idx].SizeOfRawData;
    VirtEnd = (UINT64)Sections[Idx].VirtualAddress + (UINT64)Sections[Idx].SizeOfRawData;
    if ((RawEnd > (UINT64)RawSize) || (VirtEnd > ((UINT64)ImagePages * AC_SL_PAGE_SIZE))) {
      return RETURN_INVALID_PARAMETER;
    }
  }

  SecDir = &OptHdr->DataDirectory[AC_PE_DIR_SECURITY_IDX];
  if ((SecDir->VirtualAddress == 0U) || (SecDir->Size < sizeof (PE_WIN_CERTIFICATE)) ||
      ((UINT64)SecDir->VirtualAddress + (UINT64)SecDir->Size > (UINT64)RawSize)) {
    return RETURN_INVALID_PARAMETER;
  }

  CopyMem (&CertHdr, Bytes + SecDir->VirtualAddress, sizeof (CertHdr));
  if ((CertHdr.Revision != AC_WIN_CERT_REVISION_2_0) || (CertHdr.CertificateType != AC_WIN_CERT_TYPE_PKCS_SIGN) ||
      (CertHdr.Length < sizeof (PE_WIN_CERTIFICATE)) || (CertHdr.Length > SecDir->Size)) {
    return RETURN_INVALID_PARAMETER;
  }

  /*
   * Control buffer page map (4 KiB pages):
   *   Page 0:               Unused guard page
   *   Page 1:               AC_SL_SMC_PARAMS
   *   Page 2:               AC_SL_TZ_DATA (ThisPhys starts here)
   *   Pages 3..26:          CRT workspace (24 pages)
   *   Pages 27..27+C-1:     Authenticode certificate (CertOffset = 0x19000 from Page 2)
   *   Next 2 pages + guard: TCG event log (0x2000) + trailing guard page
   */
  CertPages    = (SecDir->Size / AC_SL_PAGE_SIZE) + 1U;
  ControlPages = 30U + CertPages;

  PeInfoOut->SizeOfHeaders  = OptHdr->SizeOfHeaders;
  PeInfoOut->SizeOfImage    = OptHdr->SizeOfImage;
  PeInfoOut->ImagePages     = ImagePages;
  PeInfoOut->CertFileOffset = SecDir->VirtualAddress;
  PeInfoOut->CertSize       = SecDir->Size;
  PeInfoOut->ControlPages   = ControlPages;
  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
AcHandoffSlbounceLoadPe (IN CONST VOID *RawData, IN UINTN RawSize, IN CONST AC_SL_PE_INFO *PeInfo, OUT VOID *LoadBuf,
                         IN UINTN LoadBufSize)
{
  CONST UINT8             *Bytes;
  CONST PE_FILE_HEADER    *FileHdr;
  CONST PE_OPT_HEADER_64  *OptHdr;
  CONST PE_SECTION_HEADER *Sections;
  UINT8                   *Dst;
  UINT32                   Idx;
  UINTN                    RequiredBytes;

  if ((RawData == NULL) || (RawSize == 0U) || (PeInfo == NULL) || (LoadBuf == NULL)) {
    return RETURN_INVALID_PARAMETER;
  }

  RequiredBytes = (UINTN)PeInfo->ImagePages * AC_SL_PAGE_SIZE;
  if ((RequiredBytes == 0U) || (LoadBufSize < RequiredBytes)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes = (CONST UINT8 *)RawData;
  if (!PeValidateHeaders (Bytes, RawSize, &FileHdr, &OptHdr, &Sections)) {
    return RETURN_INVALID_PARAMETER;
  }

  Dst = (UINT8 *)LoadBuf;
  ZeroMem (Dst, LoadBufSize);
  CopyMem (Dst, Bytes, OptHdr->SizeOfHeaders);

  for (Idx = 0U; Idx < FileHdr->NumberOfSections; Idx++) {
    UINT64 RawEnd;
    UINT64 VirtEnd;

    if (Sections[Idx].SizeOfRawData == 0U) {
      continue;
    }

    RawEnd  = (UINT64)Sections[Idx].PointerToRawData + (UINT64)Sections[Idx].SizeOfRawData;
    VirtEnd = (UINT64)Sections[Idx].VirtualAddress + (UINT64)Sections[Idx].SizeOfRawData;
    if ((RawEnd > (UINT64)RawSize) || (VirtEnd > (UINT64)LoadBufSize)) {
      return RETURN_INVALID_PARAMETER;
    }

    CopyMem (Dst + Sections[Idx].VirtualAddress, Bytes + Sections[Idx].PointerToRawData, Sections[Idx].SizeOfRawData);
  }

  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
AcHandoffSlbouncePopulateControl (IN CONST VOID *RawData, IN UINTN RawSize, IN CONST AC_SL_PE_INFO *PeInfo,
                                  OUT VOID *ControlBuf, IN UINT64 ControlBufPhys, IN UINTN ControlBufSize,
                                  OUT VOID *BootParamsBuf, IN UINT64 BootParamsPhys, IN UINTN BootParamsSize,
                                  IN UINT64 TbEntryPhys, IN UINT64 TbSize, IN UINT64 JumpEntry, IN UINT64 JumpArg0,
                                  OUT AC_SL_SMC_PARAMS **SmcParamsOut, OUT AC_SL_TZ_DATA **TzDataOut)
{
  UINTN             RequiredControlBytes;
  UINT8            *CtrlBytes;
  AC_SL_SMC_PARAMS *SmcParams;
  AC_SL_TZ_DATA    *TzData;
  UINT64            ThisSize;
  UINT64            TbPageBase;

  if ((RawData == NULL) || (PeInfo == NULL) || (ControlBuf == NULL) || (BootParamsBuf == NULL) ||
      (SmcParamsOut == NULL) || (TzDataOut == NULL) || (ControlBufPhys == 0ULL) || (BootParamsPhys == 0ULL) ||
      (TbEntryPhys == 0ULL) || (TbSize < AC_SL_PAGE_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (((ControlBufPhys & (AC_SL_PAGE_SIZE - 1U)) != 0ULL) || ((BootParamsPhys & (AC_SL_PAGE_SIZE - 1U)) != 0ULL) ||
      (BootParamsSize < AC_SL_BOOT_PARAMS_SZ)) {
    return RETURN_INVALID_PARAMETER;
  }

  if (((UINT64)PeInfo->CertFileOffset + (UINT64)PeInfo->CertSize) > (UINT64)RawSize) {
    return RETURN_INVALID_PARAMETER;
  }

  RequiredControlBytes = (UINTN)PeInfo->ControlPages * AC_SL_PAGE_SIZE;
  if ((PeInfo->ControlPages < 31U) || (ControlBufSize < RequiredControlBytes)) {
    return RETURN_INVALID_PARAMETER;
  }

  CtrlBytes = (UINT8 *)ControlBuf;
  ZeroMem (CtrlBytes, RequiredControlBytes);

  SmcParams = (AC_SL_SMC_PARAMS *)(CtrlBytes + AC_SL_PAGE_SIZE);
  TzData    = (AC_SL_TZ_DATA *)(CtrlBytes + (2U * AC_SL_PAGE_SIZE));
  ThisSize  = (UINT64)(PeInfo->ControlPages - 3U) * AC_SL_PAGE_SIZE;

  if ((ThisSize <= (UINT64)AC_SL_CERT_OFFSET) ||
      ((ThisSize - (UINT64)AC_SL_CERT_OFFSET) < ((UINT64)PeInfo->CertSize + (UINT64)AC_SL_TCG_SIZE))) {
    return RETURN_INVALID_PARAMETER;
  }

  TzData->Version        = AC_SL_TZ_VERSION;
  TzData->CertOffset     = AC_SL_CERT_OFFSET;
  TzData->CertSize       = PeInfo->CertSize;
  TzData->TcgOffset      = AC_SL_CERT_OFFSET + PeInfo->CertSize;
  TzData->TcgSize        = AC_SL_TCG_SIZE;
  TzData->TcgUsed        = 0U;
  TzData->TcgVersion     = AC_SL_TCG_VERSION;
  TzData->ThisSize       = ThisSize;
  TzData->ThisPhys       = ControlBufPhys + (2ULL * AC_SL_PAGE_SIZE);
  TzData->CrtOffset      = AC_SL_CRT_OFFSET;
  TzData->CrtPagesCount  = AC_SL_CRT_PAGES_COUNT;
  TzData->BootParams     = BootParamsPhys;
  TzData->BootParamsSize = AC_SL_BOOT_PARAMS_SZ;

  TbPageBase           = TbEntryPhys & ~((UINT64)AC_SL_PAGE_SIZE - 1ULL);
  TzData->TbEntryPoint = TbEntryPhys;
  TzData->TbVirt       = TbPageBase;
  TzData->TbPhys       = TbPageBase;
  TzData->TbSize       = TbSize;

  TzData->TbData.JumpEntry = JumpEntry;
  TzData->TbData.JumpArg0  = JumpArg0;

  CopyMem ((UINT8 *)TzData + TzData->CertOffset, (CONST UINT8 *)RawData + PeInfo->CertFileOffset, PeInfo->CertSize);

  /*
   * Fill boot parameters with 0xFF so tcblaunch.exe fails early signature/size
   * validation and transitions back to TbEntryPoint with EL2 HVC vector intact.
   */
  SetMem (BootParamsBuf, AC_SL_BOOT_PARAMS_SZ, 0xFFU);

  *SmcParamsOut = SmcParams;
  *TzDataOut    = TzData;
  return RETURN_SUCCESS;
}
