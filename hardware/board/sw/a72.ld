/* Cortex-A72 programs run from write-back DDR4. ORIGIN is set per core. */
ENTRY(_start)
SECTIONS {
  . = LOAD_ADDRESS;
  .text   : { KEEP(*(.boot)) *(.text*) }
  .rodata : ALIGN(4096) { *(.rodata*) }
  .data   : ALIGN(64) { *(.data*) }
  .bss (NOLOAD) : ALIGN(64) { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(64); __bss_end = .; }
  .stack (NOLOAD) : ALIGN(64) { . += 0x10000; __stack_top = .; }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
