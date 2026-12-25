// Startup for one Cortex-A72 core at EL3. SPDX-License-Identifier: Apache-2.0
// Caches start clean after reset, so nothing here invalidates the L2 cache the two cores share.
    .section .boot, "ax"
    .global _start
_start:
    ldr  x0, =__stack_top
    mov  sp, x0
    msr  cptr_el3, xzr                  // FP and SIMD on
    mrs  x0, S3_1_C15_C2_1              // CPUECTLR: join the coherency domain
    orr  x0, x0, #(1 << 6)
    msr  S3_1_C15_C2_1, x0
    isb
    ldr  x0, =vectors
    msr  vbar_el3, x0
    mov  x0, #0xC08                     // aborts and SErrors come to EL3; lower levels are AArch64
    msr  scr_el3, x0
    tlbi alle3
    ic   iallu
    dsb  sy
    isb
    ldr  x0, =0x0444FF                  // 0 write-back, 1 non-cacheable, 2 device
    msr  mair_el3, x0
    ldr  x0, =0x80843519                // 39-bit addresses, 4 KB granule, walks write-back
    msr  tcr_el3, x0
    ldr  x0, =l1_table
    msr  ttbr0_el3, x0
    isb
    mov  x0, #0x100D                    // I-cache, D-cache, SP alignment check, MMU
    movk x0, #0x30C5, lsl #16           // RES1 bits
    msr  sctlr_el3, x0
    isb
    ldr  x0, =__bss_start
    ldr  x1, =__bss_end
1:  cmp  x0, x1
    b.hs 2f
    stp  xzr, xzr, [x0], #16
    b    1b
2:  msr  daifclr, #4
    bl   main
3:  wfe
    b    3b

    .align 11
vectors:
    .rept 16
    .align 7
    b    trap
    .endr
trap:                                   // record the fault where the host can read it, then stop
    mrs  x0, esr_el3
    mrs  x1, elr_el3
    mrs  x2, far_el3
    ldr  x3, =(0x40000140 + 32 * CORE)
    lsr  w0, w0, #26
    orr  w0, w0, #0x80000000
    stp  x1, x2, [x3, #16]
    str  w0, [x3, #12]
    dsb  sy
4:  wfe
    b    4b

    .section .rodata.tables, "a"
    .align 12
l1_table:                               // 1 GB blocks
    .quad 0x0000000000000701            // DDR4, write-back: code, stacks, kernel buffers
    .quad 0x0040000040000705            // DDR4, non-cacheable: shared with host and R5F
    .quad 0x0040000080000409            // device: fabric registers
    .quad 0x00400000C0000409            // device: processing system
    .fill 508, 8, 0
