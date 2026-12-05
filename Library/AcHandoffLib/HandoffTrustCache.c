/** @file
  Pure BASE TrustCache v1/v2 payload validator and k-way merger.

  Copyright (c) 2026, A64Core Contributors. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Library/AcHandoffLib.h>
#include <Library/BaseMemoryLib.h>

typedef struct {
  CONST UINT8 *Base;
  CONST UINT8 *Entries;
  UINT32       Version;
  UINT32       EntrySize;
  UINT32       EntryCount;
  BOOLEAN      IsSorted;
} AC_TC_PARSED_MOD;

STATIC
inline UINT32
TcReadLe32 (IN CONST UINT8 *Ptr)
{
  return ((UINT32)Ptr[0]) | ((UINT32)Ptr[1] << 8) | ((UINT32)Ptr[2] << 16) | ((UINT32)Ptr[3] << 24);
}

STATIC
inline VOID
TcWriteLe32 (OUT UINT8 *Ptr, IN UINT32 Val)
{
  Ptr[0] = (UINT8)(Val & 0xFFU);
  Ptr[1] = (UINT8)((Val >> 8) & 0xFFU);
  Ptr[2] = (UINT8)((Val >> 16) & 0xFFU);
  Ptr[3] = (UINT8)((Val >> 24) & 0xFFU);
}

STATIC
inline CONST UINT8 *
TcEntryAt (IN CONST AC_TC_PARSED_MOD *Mod, IN UINT32 Index)
{
  return Mod->Entries + ((UINTN)Index * (UINTN)Mod->EntrySize);
}

STATIC
VOID
TcEmitEntryAsV2 (OUT UINT8 *Dst, IN CONST AC_TC_PARSED_MOD *Mod, IN UINT32 Index)
{
  CONST UINT8 *Src;

  Src = TcEntryAt (Mod, Index);
  if (Mod->Version == AC_TRUST_CACHE_V2_VERSION) {
    CopyMem (Dst, Src, AC_TRUST_CACHE_V2_ENTRY_SIZE);
  } else {
    CopyMem (Dst, Src, AC_TRUST_CACHE_V1_ENTRY_SIZE);
    Dst[22] = 0U;
    Dst[23] = 0U;
  }
}

STATIC
VOID
TcSwapV2Entry (IN OUT UINT8 *Entries, IN UINT32 IndexA, IN UINT32 IndexB)
{
  UINT8  Temp[AC_TRUST_CACHE_V2_ENTRY_SIZE];
  UINT8 *PtrA;
  UINT8 *PtrB;

  if (IndexA == IndexB) {
    return;
  }

  PtrA = Entries + ((UINTN)IndexA * AC_TRUST_CACHE_V2_ENTRY_SIZE);
  PtrB = Entries + ((UINTN)IndexB * AC_TRUST_CACHE_V2_ENTRY_SIZE);
  CopyMem (Temp, PtrA, AC_TRUST_CACHE_V2_ENTRY_SIZE);
  CopyMem (PtrA, PtrB, AC_TRUST_CACHE_V2_ENTRY_SIZE);
  CopyMem (PtrB, Temp, AC_TRUST_CACHE_V2_ENTRY_SIZE);
}

STATIC
VOID
TcHeapSiftDown (IN OUT UINT8 *Entries, IN UINT32 Root, IN UINT32 Count)
{
  UINT32 Cur;

  Cur = Root;
  while (TRUE) {
    UINT32 Left;
    UINT32 Right;
    UINT32 Largest;

    if (Cur > ((MAX_UINT32 - 1U) / 2U)) {
      break;
    }

    Left = (Cur * 2U) + 1U;
    if (Left >= Count) {
      break;
    }

    Largest = Cur;
    if (CompareMem (Entries + ((UINTN)Left * AC_TRUST_CACHE_V2_ENTRY_SIZE),
                    Entries + ((UINTN)Largest * AC_TRUST_CACHE_V2_ENTRY_SIZE), AC_TRUST_CACHE_CDHASH_SIZE) > 0) {
      Largest = Left;
    }

    Right = Left + 1U;
    if ((Right < Count) &&
        (CompareMem (Entries + ((UINTN)Right * AC_TRUST_CACHE_V2_ENTRY_SIZE),
                     Entries + ((UINTN)Largest * AC_TRUST_CACHE_V2_ENTRY_SIZE), AC_TRUST_CACHE_CDHASH_SIZE) > 0)) {
      Largest = Right;
    }

    if (Largest == Cur) {
      break;
    }

    TcSwapV2Entry (Entries, Cur, Largest);
    Cur = Largest;
  }
}

STATIC
VOID
TcHeapSortV2Entries (IN OUT UINT8 *Entries, IN UINT32 Count)
{
  UINT32 Idx;

  if (Count < 2U) {
    return;
  }

  Idx = Count / 2U;
  while (Idx > 0U) {
    Idx--;
    TcHeapSiftDown (Entries, Idx, Count);
  }

  Idx = Count - 1U;
  while (Idx > 0U) {
    TcSwapV2Entry (Entries, 0U, Idx);
    TcHeapSiftDown (Entries, 0U, Idx);
    Idx--;
  }
}

STATIC
RETURN_STATUS
TcParseModule (IN CONST AC_HANDOFF_TRUST_CACHE *Mod, OUT AC_TC_PARSED_MOD *ParsedOut)
{
  CONST UINT8 *Bytes;
  UINT32       Version;
  UINT32       EntrySize;
  UINT32       EntryCount;
  UINTN        ExpectedSize;
  BOOLEAN      IsSorted;
  UINT32       Idx;

  if ((Mod == NULL) || (ParsedOut == NULL) || (Mod->Data == NULL) || (Mod->Size < AC_TRUST_CACHE_HEADER_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  Bytes   = (CONST UINT8 *)Mod->Data;
  Version = TcReadLe32 (Bytes + 0U);
  if (Version == AC_TRUST_CACHE_V2_VERSION) {
    EntrySize = AC_TRUST_CACHE_V2_ENTRY_SIZE;
  } else if (Version == AC_TRUST_CACHE_V1_VERSION) {
    EntrySize = AC_TRUST_CACHE_V1_ENTRY_SIZE;
  } else {
    return RETURN_UNSUPPORTED;
  }

  EntryCount = TcReadLe32 (Bytes + 20U);
  if ((UINTN)EntryCount > ((MAX_UINTN - AC_TRUST_CACHE_HEADER_SIZE) / (UINTN)EntrySize)) {
    return RETURN_INVALID_PARAMETER;
  }

  ExpectedSize = AC_TRUST_CACHE_HEADER_SIZE + ((UINTN)EntryCount * (UINTN)EntrySize);
  if (ExpectedSize != Mod->Size) {
    return RETURN_INVALID_PARAMETER;
  }

  ParsedOut->Base       = Bytes;
  ParsedOut->Entries    = Bytes + AC_TRUST_CACHE_HEADER_SIZE;
  ParsedOut->Version    = Version;
  ParsedOut->EntrySize  = EntrySize;
  ParsedOut->EntryCount = EntryCount;

  IsSorted = TRUE;
  for (Idx = 1U; Idx < EntryCount; Idx++) {
    if (CompareMem (TcEntryAt (ParsedOut, Idx - 1U), TcEntryAt (ParsedOut, Idx), AC_TRUST_CACHE_CDHASH_SIZE) > 0) {
      IsSorted = FALSE;
      break;
    }
  }

  ParsedOut->IsSorted = IsSorted;
  return RETURN_SUCCESS;
}

/**
  Merge one or more raw TrustCache v1/v2 payloads into a single strictly ascending,
  deduplicated TrustCache v2 payload.
**/
RETURN_STATUS
EFIAPI
AcHandoffMergeTrustCaches (IN CONST AC_HANDOFF_TRUST_CACHE *Modules, IN UINT32 ModuleCount, OUT VOID *OutBuf OPTIONAL,
                           IN OUT UINTN *OutSize)
{
  AC_TC_PARSED_MOD Parsed[AC_TRUST_CACHE_MAX_INPUTS];
  UINT32           ModIdx;
  UINT32           TotalEntries;
  BOOLEAN          AllSorted;
  UINTN            MaxRequiredSize;
  UINT8           *OutBytes;
  UINT8           *OutEntries;
  UINT8            MergedUuid[AC_TRUST_CACHE_UUID_SIZE];
  BOOLEAN          UuidNonZero;
  UINT32           ByteIdx;
  UINT32           UniqueCount;

  if ((Modules == NULL) || (OutSize == NULL) || (ModuleCount == 0U) || (ModuleCount > AC_TRUST_CACHE_MAX_INPUTS)) {
    return RETURN_INVALID_PARAMETER;
  }

  TotalEntries = 0U;
  AllSorted    = TRUE;
  for (ModIdx = 0U; ModIdx < ModuleCount; ModIdx++) {
    RETURN_STATUS Status;

    Status = TcParseModule (&Modules[ModIdx], &Parsed[ModIdx]);
    if (RETURN_ERROR (Status)) {
      return Status;
    }

    if (Parsed[ModIdx].EntryCount > (MAX_UINT32 - TotalEntries)) {
      return RETURN_INVALID_PARAMETER;
    }

    TotalEntries += Parsed[ModIdx].EntryCount;
    if (!Parsed[ModIdx].IsSorted) {
      AllSorted = FALSE;
    }
  }

  if ((UINTN)TotalEntries > ((MAX_UINTN - AC_TRUST_CACHE_HEADER_SIZE) / AC_TRUST_CACHE_V2_ENTRY_SIZE)) {
    return RETURN_INVALID_PARAMETER;
  }

  MaxRequiredSize = AC_TRUST_CACHE_HEADER_SIZE + ((UINTN)TotalEntries * AC_TRUST_CACHE_V2_ENTRY_SIZE);
  if ((OutBuf == NULL) || (*OutSize < MaxRequiredSize)) {
    *OutSize = MaxRequiredSize;
    return RETURN_BUFFER_TOO_SMALL;
  }

  ZeroMem (MergedUuid, sizeof (MergedUuid));
  for (ModIdx = 0U; ModIdx < ModuleCount; ModIdx++) {
    for (ByteIdx = 0U; ByteIdx < AC_TRUST_CACHE_UUID_SIZE; ByteIdx++) {
      MergedUuid[ByteIdx] ^= Parsed[ModIdx].Base[4U + ByteIdx];
    }
  }

  UuidNonZero = FALSE;
  for (ByteIdx = 0U; ByteIdx < AC_TRUST_CACHE_UUID_SIZE; ByteIdx++) {
    if (MergedUuid[ByteIdx] != 0U) {
      UuidNonZero = TRUE;
      break;
    }
  }

  if (!UuidNonZero) {
    MergedUuid[0] = 0xA6U;
    MergedUuid[1] = 0x4CU;
  }

  OutBytes   = (UINT8 *)OutBuf;
  OutEntries = OutBytes + AC_TRUST_CACHE_HEADER_SIZE;
  TcWriteLe32 (OutBytes + 0U, AC_TRUST_CACHE_V2_VERSION);
  CopyMem (OutBytes + 4U, MergedUuid, AC_TRUST_CACHE_UUID_SIZE);

  UniqueCount = 0U;
  if (AllSorted) {
    UINT32 Cursor[AC_TRUST_CACHE_MAX_INPUTS];

    ZeroMem (Cursor, sizeof (Cursor));
    while (TRUE) {
      UINT32       BestMod;
      CONST UINT8 *BestHash;
      UINT8       *DstEntry;

      BestMod = ModuleCount;
      for (ModIdx = 0U; ModIdx < ModuleCount; ModIdx++) {
        if (Cursor[ModIdx] >= Parsed[ModIdx].EntryCount) {
          continue;
        }

        if ((BestMod == ModuleCount) ||
            (CompareMem (TcEntryAt (&Parsed[ModIdx], Cursor[ModIdx]), TcEntryAt (&Parsed[BestMod], Cursor[BestMod]),
                         AC_TRUST_CACHE_CDHASH_SIZE) < 0)) {
          BestMod = ModIdx;
        }
      }

      if (BestMod == ModuleCount) {
        break;
      }

      DstEntry = OutEntries + ((UINTN)UniqueCount * AC_TRUST_CACHE_V2_ENTRY_SIZE);
      TcEmitEntryAsV2 (DstEntry, &Parsed[BestMod], Cursor[BestMod]);
      BestHash = DstEntry;
      UniqueCount++;

      for (ModIdx = 0U; ModIdx < ModuleCount; ModIdx++) {
        while ((Cursor[ModIdx] < Parsed[ModIdx].EntryCount) &&
               (CompareMem (TcEntryAt (&Parsed[ModIdx], Cursor[ModIdx]), BestHash, AC_TRUST_CACHE_CDHASH_SIZE) == 0)) {
          Cursor[ModIdx]++;
        }
      }
    }
  } else {
    UINT32 WriteIdx;
    UINT32 ReadIdx;

    WriteIdx = 0U;
    for (ModIdx = 0U; ModIdx < ModuleCount; ModIdx++) {
      UINT32 EntryIdx;

      for (EntryIdx = 0U; EntryIdx < Parsed[ModIdx].EntryCount; EntryIdx++) {
        TcEmitEntryAsV2 (OutEntries + ((UINTN)WriteIdx * AC_TRUST_CACHE_V2_ENTRY_SIZE), &Parsed[ModIdx], EntryIdx);
        WriteIdx++;
      }
    }

    TcHeapSortV2Entries (OutEntries, TotalEntries);

    if (TotalEntries > 0U) {
      UniqueCount = 1U;
      for (ReadIdx = 1U; ReadIdx < TotalEntries; ReadIdx++) {
        if (CompareMem (OutEntries + ((UINTN)(UniqueCount - 1U) * AC_TRUST_CACHE_V2_ENTRY_SIZE),
                        OutEntries + ((UINTN)ReadIdx * AC_TRUST_CACHE_V2_ENTRY_SIZE),
                        AC_TRUST_CACHE_CDHASH_SIZE) != 0) {
          if (UniqueCount != ReadIdx) {
            CopyMem (OutEntries + ((UINTN)UniqueCount * AC_TRUST_CACHE_V2_ENTRY_SIZE),
                     OutEntries + ((UINTN)ReadIdx * AC_TRUST_CACHE_V2_ENTRY_SIZE), AC_TRUST_CACHE_V2_ENTRY_SIZE);
          }

          UniqueCount++;
        }
      }
    }
  }

  TcWriteLe32 (OutBytes + 20U, UniqueCount);
  *OutSize = AC_TRUST_CACHE_HEADER_SIZE + ((UINTN)UniqueCount * AC_TRUST_CACHE_V2_ENTRY_SIZE);
  return RETURN_SUCCESS;
}
