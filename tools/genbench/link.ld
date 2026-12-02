ENTRY(bench_entry)
SECTIONS {
  . = 0x02000000;
  .text : { KEEP(*(.text.bench_entry)) *(.text*) *(.glue_7*) *(.vfp11_veneer) *(.v4_bx) }
  .rodata : { *(.rodata*) }
  .ARM.exidx : { *(.ARM.exidx*) }
  . = ALIGN(4);
  __init_array_start = .;
  .init_array : { KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) }
  __init_array_end = .;
  .data : { *(.data*) }
  . = ALIGN(4);
  __bss_start = .;
  .bss : { *(.bss*) *(COMMON) }
  __bss_end = .;
  . = ALIGN(16);
  __heap_start = .;
  /DISCARD/ : { *(.ARM.attributes) *(.comment) }
}
