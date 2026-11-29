ENTRY(_start)
PHDRS {
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
  note PT_NOTE FLAGS(4);
  stack PT_GNU_STACK FLAGS(6);
}
SECTIONS {
  . = 0x400000;
  .text : { KEEP(*(.text.start)) *(.text .text.*) } :code
  .rodata : { *(.rodata .rodata.*) } :code
  .note.zenith : { KEEP(*(.note.zenith)) } :code :note
  . = ALIGN(4096);
  .data : { *(.data .data.*) *(.got .got.*) } :data
  .bss : { *(.bss .bss.*) *(COMMON) } :data
  /* PT_GNU_STACK records a size only. The kernel chooses the virtual address. */
  .native_stack 0 (NOLOAD) : { . += 512K; } :stack
  /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note.GNU-stack) }
}
