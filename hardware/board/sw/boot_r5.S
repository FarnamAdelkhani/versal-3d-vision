// Startup for one Cortex-R5F core running from its own TCM. SPDX-License-Identifier: Apache-2.0
// The MPU stays off. The architectural default map treats DDR4 as normal memory and registers as device.
    .syntax unified
    .arm
    .section .boot, "ax"
    .global _start
_start:
    ldr pc, =reset
    ldr pc, =trap_undef
    ldr pc, =trap_undef
    ldr pc, =trap_prefetch
    ldr pc, =trap_data
    nop
    ldr pc, =trap_undef
    ldr pc, =trap_undef
    .ltorg
reset:
    cpsid if
    mrc p15, 0, r0, c1, c0, 2           // allow the FPU
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #(1 << 30)
    vmsr fpexc, r0
    ldr r1, =__stack_top
    cps #0x17                           // abort mode shares the top of the stack: it never returns
    mov sp, r1
    cps #0x1B
    mov sp, r1
    cps #0x1F
    sub sp, r1, #256
    cpsie a
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:  cmp r0, r1
    strlo r2, [r0], #4
    blo 1b
    mov r0, #5                          // cycle counter: enable and reset
    mcr p15, 0, r0, c9, c12, 0
    mov r0, #0x80000000
    mcr p15, 0, r0, c9, c12, 1
    bl main
2:  wfe
    b 2b
trap_undef:
    mov r0, #1
    mov r2, #0
    b record
trap_prefetch:
    mov r0, #2
    mrc p15, 0, r2, c6, c0, 2
    b record
trap_data:
    mov r0, #3
    mrc p15, 0, r2, c6, c0, 0
record:
    orr r0, r0, #0x80000000
    ldr r3, =(0x40000140 + 32 * CORE)
    str lr, [r3, #16]
    str r2, [r3, #24]
    str r0, [r3, #12]
    dsb
3:  wfe
    b 3b
