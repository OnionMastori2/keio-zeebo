ENTRY(AEEMod_Load)
SECTIONS
{
  . = 0;
  .text : { KEEP(*(.text.AEEMod_Load)) *(.text .text.*) *(.glue_7 .glue_7t) *(.rodata .rodata.*) }
  . = ALIGN(4);
  .data : { *(.data .data.*) }
  . = ALIGN(4);
  __bss_start = .;
  .bss : { *(.bss .bss.*) *(COMMON) }
  . = ALIGN(4);
  __bss_end = .;
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
