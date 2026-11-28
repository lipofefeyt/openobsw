/* startup.S — minimal AArch64 bare-metal startup for ZynqMP APU */
.section .text.boot
.global _start

_start:
    /* Stack pointer: top of the first 256 MB of DDR, 16-byte aligned as
     * AArch64 requires when SCTLR_ELx.SA is set (__stack_top, zynqmp.ld) */
    ldr x0, =__stack_top
    mov sp, x0

    /* Vector table for the exception level we start at (EL3 under Renode) */
    ldr x0, =vectors
    mrs x1, CurrentEL
    lsr x1, x1, #2
    cmp x1, #3
    b.ne 3f
    msr VBAR_EL3, x0
    b   5f
3:  cmp x1, #2
    b.ne 4f
    msr VBAR_EL2, x0
    b   5f
4:  msr VBAR_EL1, x0
5:  isb

    /* Clear BSS */
    ldr x0, =__bss_start
    ldr x1, =__bss_end
    mov x2, #0
1:  cmp x0, x1
    bge 2f
    str x2, [x0], #8
    b   1b
2:
    /* Jump to C main */
    bl main

    /* Hang if main returns */
hang:
    b hang

/* ------------------------------------------------------------------ */
/* Exception vectors: 16 entries of 0x80 bytes, table 2 KB aligned.    */
/* Every exception is fatal: report it on the UART, then halt.         */
/* ------------------------------------------------------------------ */
.section .text.vectors, "ax"
.balign 2048
vectors:
    .irp idx, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    .balign 0x80
    mov x0, #\idx
    b   exc_common
    .endr

exc_common:
    /* Own stack: the fault may have come from a corrupt SP */
    ldr x1, =__exc_stack_top
    mov sp, x1
    mrs x4, CurrentEL
    lsr x4, x4, #2
    cmp x4, #3
    b.ne 1f
    mrs x1, ESR_EL3
    mrs x2, ELR_EL3
    mrs x3, FAR_EL3
    b   3f
1:  cmp x4, #2
    b.ne 2f
    mrs x1, ESR_EL2
    mrs x2, ELR_EL2
    mrs x3, FAR_EL2
    b   3f
2:  mrs x1, ESR_EL1
    mrs x2, ELR_EL1
    mrs x3, FAR_EL1
    /* zynqmp_exception(vector, esr, elr, far), main.c */
3:  bl  zynqmp_exception
4:  wfe
    b   4b
