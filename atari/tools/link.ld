/* Everything starts at 0; the relocations kept by --emit-relocs become the relocation table of the TOS program */
ENTRY(_start)
SECTIONS
{
  . = 0;
  .text : { *support.o(.text) *(.text .text.* .rodata .rodata.*) . = ALIGN(16); }
  .data : { *(.data .data.*) . = ALIGN(16); }
  .bss : ALIGN(16) { *(.bss .bss.* COMMON) . = ALIGN(4); }
  /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
