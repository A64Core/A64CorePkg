/* @file
 * AArch64 SecureLaunch SMC wrapper, D-Cache PoC cleaner, and EL2 transition-back trampoline.
 *
 * Copyright (c) 2026, A64Core Contributors. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

.text
.align 3

/*
 * VOID EFIAPI AcHandoffCleanDcacheRange (
 *   IN UINT64 Start,   // x0
 *   IN UINT64 Length   // x1
 * );
 *
 * Cleans and invalidates D-cache by VA to PoC (dc civac).
 */
.global AcHandoffCleanDcacheRange
.type AcHandoffCleanDcacheRange, %function
AcHandoffCleanDcacheRange:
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
  isb
2:
  ret

/*
 * VOID EFIAPI AcHandoffInvalidateDcacheRange (
 *   IN UINT64 Start,   // x0
 *   IN UINT64 Length   // x1
 * );
 *
 * Invalidates D-cache by VA to PoC (dc ivac).
 */
.global AcHandoffInvalidateDcacheRange
.type AcHandoffInvalidateDcacheRange, %function
AcHandoffInvalidateDcacheRange:
  cbz  x1, 2f
  mrs  x8, ctr_el0
  ubfx x8, x8, #16, #4
  mov  x9, #4
  lsl  x9, x9, x8          /* D-cache line size in bytes */
  sub  x10, x9, #1
  add  x11, x0, x1         /* end */
  bic  x10, x0, x10        /* aligned start */
1:
  dc   ivac, x10
  add  x10, x10, x9
  cmp  x10, x11
  b.lo 1b
  dsb  sy
  isb
2:
  ret

/*
 * VOID EFIAPI AcHandoffFlushIcacheRange (
 *   IN UINT64 Start,   // x0
 *   IN UINT64 Length   // x1
 * );
 *
 * Cleans D-cache to PoU/PoC and invalidates I-cache by VA to PoU so freshly copied
 * trampoline code can be safely fetched on non-coherent ARMv8 cores.
 */
.global AcHandoffFlushIcacheRange
.type AcHandoffFlushIcacheRange, %function
AcHandoffFlushIcacheRange:
  cbz  x1, 3f
  mrs  x8, ctr_el0
  ubfx x9, x8, #16, #4
  mov  x10, #4
  lsl  x10, x10, x9        /* D-cache line size in bytes */
  sub  x11, x10, #1
  add  x12, x0, x1         /* end */
  bic  x11, x0, x11        /* aligned D-cache start */
1:
  dc   cvau, x11
  add  x11, x11, x10
  cmp  x11, x12
  b.lo 1b
  dsb  ish

  and  x9, x8, #0xf
  mov  x10, #4
  lsl  x10, x10, x9        /* I-cache line size in bytes */
  sub  x11, x10, #1
  bic  x11, x0, x11        /* aligned I-cache start */
2:
  ic   ivau, x11
  add  x11, x11, x10
  cmp  x11, x12
  b.lo 2b
  dsb  ish
  isb
3:
  ret

/*
 * UINT64 EFIAPI AcHandoffSlbounceSmc (
 *   IN UINT64 SmcId,   // x0
 *   IN UINT64 Arg1,    // x1
 *   IN UINT64 Arg2,    // x2
 *   IN UINT64 Arg3     // x3
 * );
 */
.global AcHandoffSlbounceSmc
.type AcHandoffSlbounceSmc, %function
AcHandoffSlbounceSmc:
  mov  x3, xzr
  mov  x4, xzr
  mov  x5, xzr
  mov  x6, xzr
  mov  x7, xzr
  dsb  sy
  smc  #0
  ret

/*
 * VOID EFIAPI AcHandoffSlbouncePsciReboot (VOID);
 */
.global AcHandoffSlbouncePsciReboot
.type AcHandoffSlbouncePsciReboot, %function
AcHandoffSlbouncePsciReboot:
  movz x0, #0x0009
  movk x0, #0x8400, lsl #16
  smc  #0
  movz x0, #0x0009
  movk x0, #0xC400, lsl #16
  smc  #0
1:
  wfe
  b    1b

.data
.align 3
.global gAcSlbounceFaultStackTop
gAcSlbounceFaultStackTop:
  .quad 0

.text

/*
 * Private 2 KiB-aligned EL1 exception vector table installed after ExitBootServices
 * so SecureLaunch never relies on firmware's VBAR_EL1 and reports EL1 faults clearly.
 */
.macro AC_EL1_VEC idx
  .align 7
  msr  daifset, #0xf
  mov  x0, #\idx
  b    AcHandoffSlbounceEl1FaultTrampoline
.endm

.align 11
.global AcHandoffSlbounceEl1Vectors
AcHandoffSlbounceEl1Vectors:
  AC_EL1_VEC 0
  AC_EL1_VEC 1
  AC_EL1_VEC 2
  AC_EL1_VEC 3
  AC_EL1_VEC 4
  AC_EL1_VEC 5
  AC_EL1_VEC 6
  AC_EL1_VEC 7
  AC_EL1_VEC 8
  AC_EL1_VEC 9
  AC_EL1_VEC 10
  AC_EL1_VEC 11
  AC_EL1_VEC 12
  AC_EL1_VEC 13
  AC_EL1_VEC 14
  AC_EL1_VEC 15

.align 4
AcHandoffSlbounceEl1FaultTrampoline:
  mrs  x1, esr_el1
  mrs  x2, elr_el1
  mrs  x3, far_el1
  msr  spsel, #1
  adrp x10, gAcSlbounceFaultStackTop
  ldr  x10, [x10, :lo12:gAcSlbounceFaultStackTop]
  cbz  x10, 1f
  mov  sp, x10
  mov  x29, xzr
  b    AcHandoffSlbounceEl1Fault
1:
  wfe
  b    1b

/*
 * VOID EFIAPI AcHandoffSlbounceEnterLaunch (
 *   IN UINT64 PrivateStackTop,  // x0
 *   IN VOID  *TargetFn,         // x1
 *   IN VOID  *CtxArg            // x2
 * );
 *
 * Masks DAIF, selects SP_EL1 on a dedicated EfiLoaderData stack, installs our
 * private VBAR_EL1, and transfers control to TargetFn(CtxArg).
 */
.align 4
.global AcHandoffSlbounceEnterLaunch
.type AcHandoffSlbounceEnterLaunch, %function
AcHandoffSlbounceEnterLaunch:
  msr  daifset, #0xf
  msr  spsel, #1
  adrp x10, gAcSlbounceFaultStackTop
  str  x0, [x10, :lo12:gAcSlbounceFaultStackTop]
  mov  sp, x0
  mov  x29, xzr
  adrp x10, AcHandoffSlbounceEl1Vectors
  add  x10, x10, :lo12:AcHandoffSlbounceEl1Vectors
  msr  vbar_el1, x10
  isb
  mov  x0, x2
  br   x1

/*
 * Position-independent SecureLaunch transition-back trampoline.
 * Copied verbatim into an identity-mapped 8 KiB page (TbPhys == TbVirt).
 *
 * Entry state from tcblaunch.exe (EL1):
 *   x0 = &tz_data->TbData (5 x uint64_t):
 *     [x0 +  0] = JumpEntry        (A64CoreMonitor entry phys)
 *     [x0 +  8] = JumpArg0         (AC_MONITOR_HANDOFF phys)
 *     [x0 + 16] = Reserved[0]
 *     [x0 + 24] = Reserved[1]
 *     [x0 + 32] = Reserved[2]
 */
.align 4
.global AcHandoffSlbounceTbEntry
.type AcHandoffSlbounceTbEntry, %function
AcHandoffSlbounceTbEntry:
  /* Preserve &tz_data->TbData across HVC #1 into EL2. */
  mov  x9, x0

  /* Elevate from EL1 back into EL2 via tcblaunch.exe's retained VBAR_EL2 vector. */
  hvc  #1

  /* Now executing in EL2: mask all interrupts and disable EL2 MMU/caches cleanly. */
  msr  daifset, #0xf
  dsb  sy
  mrs  x10, sctlr_el2
  bic  x10, x10, #(1 << 0)    /* M: disable EL2 MMU */
  bic  x10, x10, #(1 << 2)    /* C: disable EL2 D-cache */
  bic  x10, x10, #(1 << 12)   /* I: disable EL2 I-cache */
  msr  sctlr_el2, x10
  isb

  /*
   * Clean & invalidate all data/unified cache levels up to LoC by Set/Way so no
   * stale dirty UEFI or SecureLaunch cache lines remain when EL2/EL1 execute
   * with caches disabled before XNU re-enables SCTLR_EL1.M/C.
   */
  mrs  x0, clidr_el1
  ubfx x3, x0, #24, #3        /* LoC */
  cbz  x3, 6f
  lsl  x3, x3, #1             /* LoC * 2 */
  mov  x10, #0                /* level * 2 */
1:
  add  x2, x10, x10, lsr #1   /* 3 * level */
  lsr  x1, x0, x2
  and  x1, x1, #7             /* Ctype */
  cmp  x1, #2
  b.lt 5f
  msr  csselr_el1, x10
  isb
  mrs  x1, ccsidr_el1
  and  x2, x1, #7
  add  x2, x2, #4             /* LineSize shift */
  mrs  x11, id_aa64mmfr2_el1
  ubfx x11, x11, #20, #4      /* CCIDX */
  cbnz x11, 2f
  ubfx x4, x1, #3, #10        /* MaxWay (10-bit) */
  ubfx x7, x1, #13, #15       /* MaxSet (15-bit) */
  b    7f
2:
  ubfx x4, x1, #3, #21        /* MaxWay (21-bit, FEAT_CCIDX) */
  ubfx x7, x1, #32, #24       /* MaxSet (24-bit, FEAT_CCIDX) */
7:
  clz  w5, w4                 /* Way shift */
8:
  mov  x6, x7                 /* Set index */
  lsl  w9, w4, w5
  orr  x9, x9, x10
9:
  lsl  x11, x6, x2
  orr  x11, x9, x11
  dc   cisw, x11
  subs x6, x6, #1
  b.ge 9b
  subs x4, x4, #1
  b.ge 8b
5:
  add  x10, x10, #2
  cmp  x10, x3
  b.lt 1b
6:
  msr  csselr_el1, xzr
  dsb  sy
  ic   iallu
  tlbi alle2
  tlbi vmalls12e1
  dsb  sy
  isb
  msr  spsel, #1

  /* Load trampoline payload directly from Page 1 of the identity-mapped TbRegion (TbPhys + 0x1000). */
  adr  x10, AcHandoffSlbounceTbEntry
  add  x10, x10, #0x1000
  ldr  x19, [x10, #0]         /* x19 = JumpEntry */
  ldr  x20, [x10, #8]         /* x20 = JumpArg0 */
  cbz  x19, 3f

  /* Direct handoff to A64CoreMonitor in EL2 (MMU off). */
  mov  x0, x20
  mov  x1, xzr
  mov  x2, xzr
  mov  x3, xzr
  br   x19

3:
  movz x0, #0x0009
  movk x0, #0x8400, lsl #16
  mov  x1, xzr
  mov  x2, xzr
  mov  x3, xzr
  dsb  sy
  smc  #0
  movz x0, #0x0009
  movk x0, #0xC400, lsl #16
  dsb  sy
  smc  #0
4:
  wfe
  b    4b

.global AcHandoffSlbounceTbEntryEnd
AcHandoffSlbounceTbEntryEnd:
