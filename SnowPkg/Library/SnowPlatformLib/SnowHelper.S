//  SPDX-License-Identifier: BSD-2-Clause-Patent
#include <AsmMacroLib.h>

// Runs before there is a stack. U-Boot's bootm enters us like a Linux kernel:
// r0 = 0, r1 = machine id, r2 = device tree. Stash r2 before it is lost.
ASM_FUNC(ArmPlatformPeiBootAction)
  cpsid aif
  mov   r0, #0                   // drop whatever U-Boot's MMU left behind
  mcr   p15, 0, r0, c8, c7, 0    // TLBIALL
  mcr   p15, 0, r0, c7, c5, 6    // BPIALL
  mcr   p15, 0, r0, c7, c5, 0    // ICIALLU
  dsb
  isb
  ldr   r0, =SnowVectors         // report faults instead of hanging silently
  mcr   p15, 0, r0, c12, c0, 0   // VBAR
  ldr   r0, =0x40100000          // SNOW_SCRATCH_FDT_PTR
  str   r2, [r0]
  mov   r1, #0
  str   r1, [r0, #4]             // invalidate framebuffer console state
  mrc   p15, 0, r0, c1, c0, 1    // ACTLR.SMP must be set before the
  orr   r0, r0, #(1 << 6)        // Cortex-A15 caches and MMU go on
  mcr   p15, 0, r0, c1, c0, 1
  isb
  mrc   p15, 0, r0, c1, c0, 0    // SCTLR: no alignment traps
  bic   r0, r0, #2
  bic   r0, r0, #(1 << 13)         // V: vectors at VBAR
  bic   r0, r0, #(1 << 30)         // TE: take exceptions in ARM state
  mcr   p15, 0, r0, c1, c0, 0
  ldr   r0, =24000000            // CNTFRQ (we are in secure SVC)
  mcr   p15, 0, r0, c14, c0, 0
  isb
  bx    lr

// Exception vectors for SEC and early DXE (CpuDxe installs its own later).
.macro SNOW_VECTOR type
  mov   r0, #\type
  mov   r1, lr
  b     SnowFaultEntry
.endm

.text
.arm
.align 5
SnowVectors:
  b     0f
  b     1f
  b     2f
  b     3f
  b     4f
  b     5f
  b     6f
  b     7f
0: SNOW_VECTOR 0
1: SNOW_VECTOR 1
2: SNOW_VECTOR 2
3: SNOW_VECTOR 3
4: SNOW_VECTOR 4
5: SNOW_VECTOR 5
6: SNOW_VECTOR 6
7: SNOW_VECTOR 7

SnowFaultEntry:
  ldr   sp, =0x401FFF00          // scratch region, not used by anything else
  ldr   r2, =SnowFaultReport
  blx   r2
8: b    8b
