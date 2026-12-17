ENTRY(cart_main)
SECTIONS {
    . = 0;
    .game ALIGN(4096) : { *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(16); }
    .state : { *(.got*) }
    .rel.dyn : { *(.rel.dyn) }
    .rela.dyn : { *(.rela.dyn) }
    ASSERT(SIZEOF(.state) == 0, "cart cannot require a GOT")
    ASSERT(SIZEOF(.rel.dyn) + SIZEOF(.rela.dyn) == 0, "test cart requires PIC")
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.eh_frame*) }
}
