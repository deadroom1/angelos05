ENTRY(_start)

/* A user program is a flat image mapped at 0x40000000 by the kernel. */
SECTIONS {
    . = 0x40000000;

    .text : {
        *(.entry)
        *(.text*)
    }

    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { *(COMMON) *(.bss*) }
}
