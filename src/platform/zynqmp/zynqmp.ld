/* zynqmp.ld — linker script for ZynqMP APU bare-metal
 * Single DDR region so objcopy -O binary produces a compact flat image.
 * Loads at 0x00400000 (matches Renode ddrLowApu).
 * The stack grows down from __stack_top (top of 256 MB DDR, 16-byte
 * aligned); exception handlers run on their own stack in .bss.
 */
ENTRY(_start)

__stack_top = 0x10000000;

MEMORY {
    DDR (rwx) : ORIGIN = 0x00400000, LENGTH = 64M
}

SECTIONS {
    .text : {
        *(.text.boot)
        *(.text*)
        *(.rodata*)
    } > DDR

    .data : {
        *(.data*)
    } > DDR

    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        __exc_stack_bottom = .;
        . += 0x1000;
        __exc_stack_top = .;
        __bss_end = .;
    } > DDR
}
