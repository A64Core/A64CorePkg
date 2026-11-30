/* @file
 * AArch64 low-level system register readers and Direct EL2/EL1 MMU-off jump trampoline.
 *
 * Copyright (c) 2026, A64Core Contributors. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

.text
.align 3

.global AcHandoffReadCurrentEl
.type AcHandoffReadCurrentEl, %function
AcHandoffReadCurrentEl:
  mrs x0, CurrentEL
  ubfx x0, x0, #2, #2
  ret

.global AcHandoffReadCntFrq
.type AcHandoffReadCntFrq, %function
AcHandoffReadCntFrq:
  mrs x0, cntfrq_el0
  ret

.global AcHandoffReadCntVct
.type AcHandoffReadCntVct, %function
AcHandoffReadCntVct:
  isb
  mrs x0, cntvct_el0
  ret

.global AcHandoffReadMpidr
.type AcHandoffReadMpidr, %function
AcHandoffReadMpidr:
  mrs x0, mpidr_el1
  ret

/*
 * Helper: Clean and invalidate D-Cache to PoC over [x0, x0 + x1).
 * Clobbers: x8, x9, x10, x11.
 */
.align 2
AcHandoffCleanRange:
  cbz  x1, 2f
  mrs  x8, ctr_el0
  ubfx x8, x8, #16, #4
  mov  x9, #4
  lsl  x9, x9, x8          /* D-cache line size in bytes */
  sub  x10, x9, #1
  add  x11, x0, x1         /* end */
  bic  x10, x0, x10        /* aligned start */
1:
  dc   civac, x10
  add  x10, x10, x9
  cmp  x10, x11
  b.lo 1b
  dsb  sy
2:
  ret

/*
 * VOID EFIAPI AcHandoffDirectJump (
 *   IN UINT64 EntryPhys,    // x0
 *   IN UINT64 Arg0,         // x1
 *   IN UINT64 CleanStart1,  // x2
 *   IN UINT64 CleanLen1,    // x3
 *   IN UINT64 CleanStart2,  // x4
 *   IN UINT64 CleanLen2     // x5
 * );
 */
.global AcHandoffDirectJump
.type AcHandoffDirectJump, %function
AcHandoffDirectJump:
  msr  daifset, #0xf

  mov  x20, x0             /* EntryPhys */
  mov  x19, x1             /* Arg0 */
  mov  x21, x4             /* CleanStart2 */
  mov  x22, x5             /* CleanLen2 */

  /* Clean region 1 (Kernel + ADT + BootArgs). */
  mov  x0, x2
  mov  x1, x3
  bl   AcHandoffCleanRange

  /* Clean region 2 (Monitor + MonitorHandoff). */
  mov  x0, x21
  mov  x1, x22
  bl   AcHandoffCleanRange

  /* Clean this trampoline code page to PoC before disabling MMU. */
  adr  x0, AcHandoffDirectJump
  mov  x1, #0x1000
  bl   AcHandoffCleanRange

  /* Disable MMU (M), Data Cache (C), and Instruction Cache (I) at current EL. */
  mrs  x8, CurrentEL
  ubfx x8, x8, #2, #2
  cmp  x8, #2
  b.eq 3f

  mrs  x9, sctlr_el1
  bic  x9, x9, #(1 << 0)   /* M */
  bic  x9, x9, #(1 << 2)   /* C */
  bic  x9, x9, #(1 << 12)  /* I */
  msr  sctlr_el1, x9
  b    4f

3:
  mrs  x9, sctlr_el2
  bic  x9, x9, #(1 << 0)   /* M */
  bic  x9, x9, #(1 << 2)   /* C */
  bic  x9, x9, #(1 << 12)  /* I */
  msr  sctlr_el2, x9

4:
  dsb  sy
  isb

  /* Clean & invalidate all data/unified cache levels up to LoC by Set/Way. */
  mrs  x0, clidr_el1
  ubfx x3, x0, #24, #3        /* LoC */
  cbz  x3, 9f
  lsl  x3, x3, #1             /* LoC * 2 */
  mov  x10, #0                /* level * 2 */
5:
  add  x2, x10, x10, lsr #1   /* 3 * level */
  lsr  x1, x0, x2
  and  x1, x1, #7             /* Ctype */
  cmp  x1, #2
  b.lt 8f
  msr  csselr_el1, x10
  isb
  mrs  x1, ccsidr_el1
  and  x2, x1, #7
  add  x2, x2, #4             /* LineSize shift */
  mrs  x11, id_aa64mmfr2_el1
  ubfx x11, x11, #20, #4      /* CCIDX */
  cbnz x11, 6f
  ubfx x4, x1, #3, #10        /* MaxWay (10-bit) */
  ubfx x7, x1, #13, #15       /* MaxSet (15-bit) */
  b    7f
6:
  ubfx x4, x1, #3, #21        /* MaxWay (21-bit, FEAT_CCIDX) */
  ubfx x7, x1, #32, #24       /* MaxSet (24-bit, FEAT_CCIDX) */
7:
  clz  w5, w4                 /* Way shift */
10:
  mov  x6, x7                 /* Set index */
  lsl  w9, w4, w5
  orr  x9, x9, x10
11:
  lsl  x11, x6, x2
  orr  x11, x9, x11
  dc   cisw, x11
  subs x6, x6, #1
  b.ge 11b
  subs x4, x4, #1
  b.ge 10b
8:
  add  x10, x10, #2
  cmp  x10, x3
  b.lt 5b
9:
  msr  csselr_el1, xzr
  dsb  sy
  ic   iallu
  cmp  x8, #2
  b.ne 12f
  tlbi alle2
  tlbi vmalls12e1
  b    13f
12:
  tlbi vmalle1
13:
  dsb  sy
  isb

  mov  x0, x19
  mov  x1, xzr
  mov  x2, xzr
  mov  x3, xzr
  br   x20
