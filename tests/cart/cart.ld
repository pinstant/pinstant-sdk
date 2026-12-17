/* SPDX-License-Identifier: MIT */
ENTRY(cart_main)
SECTIONS {
    . = 0;
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) *(.got*) . = ALIGN(4); }
    image_end = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    memory_end = .;
    .rel.dyn : { *(.rel.dyn) }
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.eh_frame*) }
}
