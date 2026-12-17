ENTRY(cart_main)
SECTIONS {
    . = 0;
    .game ALIGN(4096) : { *(.text*) *(.rodata*) . = ALIGN(16); }
    .state : { *(.data*) *(.bss*) *(.got*) *(COMMON) }
    .rel.dyn : { *(.rel.dyn) }
    .rela.dyn : { *(.rela.dyn) }
    ASSERT(SIZEOF(.state) == 0, "test cart must have no writable globals")
    ASSERT(SIZEOF(.rel.dyn) + SIZEOF(.rela.dyn) == 0, "test cart requires PIC")
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.eh_frame*) }
}
