/* 外付けアップデーター: 0x07500000 に置いて先頭（ext_entry）から呼ぶ */
ENTRY(ext_entry)
SECTIONS
{
    . = 0x07500000;
    .text : { KEEP(*(.text.entry)) *(.text .text.* .gnu.linkonce.t.*) *(.glue_7) *(.glue_7t) }
    .rodata : ALIGN(8) { *(.rodata .rodata.* .gnu.linkonce.r.*) }
    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
    .ARM.exidx : { __exidx_start = .; *(.ARM.exidx* .gnu.linkonce.armexidx.*) __exidx_end = .; }
    .preinit_array : ALIGN(4) { PROVIDE(__preinit_array_start = .); KEEP(*(.preinit_array)) PROVIDE(__preinit_array_end = .); }
    .init_array : ALIGN(4) { PROVIDE(__init_array_start = .); KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) PROVIDE(__init_array_end = .); }
    .fini_array : ALIGN(4) { PROVIDE(__fini_array_start = .); KEEP(*(.fini_array)) KEEP(*(SORT(.fini_array.*))) PROVIDE(__fini_array_end = .); }
    .data : ALIGN(8) { *(.data .data.* .gnu.linkonce.d.*) }
    .tdata : ALIGN(8) { __tdata_lma = .; *(.tdata .tdata.*) }
    .tbss : ALIGN(8) { *(.tbss .tbss.*) }
    __tls_start = ADDR(.tdata); __tls_end = .; __tdata_align = 8;
    __tdata_lma_end = __tdata_lma + SIZEOF(.tdata);
    .bss (NOLOAD) : ALIGN(8) { __bss_start__ = .; *(.bss .bss.* .gnu.linkonce.b.*) *(COMMON) . = ALIGN(8); __bss_end__ = .; }
    __end__ = ALIGN(0x1000); end = __end__;
    /DISCARD/ : { *(.comment) *(.ARM.attributes) }
}
