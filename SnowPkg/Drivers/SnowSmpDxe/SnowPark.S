//  Where the second core waits: the ACPI parking protocol, version 1. This code is copied to offset 0x800 of the core's mailbox page and
//  entered there from the boot ROM, with the MMU and the caches off.
//  SPDX-License-Identifier: BSD-2-Clause-Patent
#include <AsmMacroLib.h>

.text
.arm
.align 5
ASM_GLOBAL ASM_PFX(SnowParkStart)
ASM_PFX(SnowParkStart):
  cpsid aif
  mov   r0, #0
  mcr   p15, 0, r0, c7, c5, 0    // ICIALLU
  mcr   p15, 0, r0, c7, c5, 6    // BPIALL
  mcr   p15, 0, r0, c8, c7, 0    // TLBIALL
  dsb
  isb
  ldr   r0, 9f                   // CNTFRQ, only secure code can set it
  mcr   p15, 0, r0, c14, c0, 0
  adr   r4, SnowParkStart
  bfc   r4, #0, #12              // the mailbox
  ldr   r5, 9f + 4               // GIC, distributor
  ldr   r6, 9f + 8               // GIC, this core's interface
  mov   r0, #1
  str   r0, [r5, #0x100]         // interrupt 0 between the cores
  mov   r0, #0xFF
  str   r0, [r6, #4]             // PMR
  mov   r0, #1
  str   r0, [r6, #0]             // CTLR
  mrc   p15, 0, r7, c0, c0, 5    // MPIDR
  and   r7, r7, #0xFF
  ldr   r0, 9f + 12
  str   r0, [r4, #0xFF0]         // here we are
  dsb
1:
  dsb
  wfi                            // masked interrupts wake it as well
  ldr   r0, [r6, #0x0C]          // IAR
  ubfx  r1, r0, #0, #10
  cmp   r1, #1020
  strlo r0, [r6, #0x10]          // EOIR
  dsb
  ldr   r0, [r4, #0]
  cmp   r0, r7
  bne   1b
  dmb
  ldr   r8, [r4, #8]
  cmp   r8, #0
  beq   1b
  mov   r0, #0
  str   r0, [r4, #8]             // leaving
  dsb
  isb
  bx    r8
.align 2
9:
  .long 24000000
  .long 0x10481000
  .long 0x10482000
  .long 0x4B524150               // "PARK"
ASM_GLOBAL ASM_PFX(SnowParkEnd)
ASM_PFX(SnowParkEnd):
