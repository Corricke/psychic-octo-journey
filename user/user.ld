OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)

SECTIONS
{
    . = 0x40000000;

    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    /* Not in the same page as code: writing next to code that is running
     * is slow, and terribly slow in QEMU. */
    . = ALIGN(4096);
    .data   : { *(.data*) }
    .bss    : { *(.bss*) *(COMMON) }
}
