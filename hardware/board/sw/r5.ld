/* Cortex-R5F programs run from the core's own 64 KB ATCM, with data in its 64 KB BTCM. */
ENTRY(_start)
MEMORY { ATCM : ORIGIN = 0x0, LENGTH = 64K  BTCM : ORIGIN = 0x20000, LENGTH = 64K }
SECTIONS {
  .text : { KEEP(*(.boot)) *(.text*) *(.rodata*) } > ATCM
  .ARM.exidx : { *(.ARM.exidx*) } > ATCM
  .data : ALIGN(8) { *(.data*) } > BTCM
  .bss (NOLOAD) : ALIGN(8) { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(8); __bss_end = .; } > BTCM
  .stack (NOLOAD) : ALIGN(8) { . += 0x2000; __stack_top = .; } > BTCM
  /DISCARD/ : { *(.comment) *(.note*) }
}
