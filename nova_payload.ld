ENTRY(nova_entry)
/* SD-boot payload (a:\GX80LDR.BIN, loaded by the flashed loader v6 to 0x800000, entered at 0x800009). Same layout rules
 * as nova.ld (.data runs outside the file image). The header size word is informative only (loader v6 reads the file). */
SECTIONS { . = 0x800000;
  .hdr  : { LONG(0x444c5847) LONG(__data_load + (__data_end - __data_start) - 0x800000) }
  .text : { *(.text.entry) . = ALIGN(0x800); *(.text*) *(.rodata*) }   /* port13: first 2 KiB = header + nova_entry only (card dispatcher, src/fwdisp.c) */
  .loadmark : { KEEP(*(.loadmark)) }
  . = ALIGN(4); __data_load = .;
  .data ALIGN(__data_load + SIZEOF(.data), 64) : AT(__data_load) { __data_start = .; *(.data*) . = ALIGN(4); __data_end = .; }
  ASSERT(__data_end - __data_start <= 0x2000, ".data grew past its 8 KiB slot: raise the gap in the linker scripts")
  . = ALIGN(4); __bss_start = .; .bss : { *(.bss*) *(COMMON) } . = ALIGN(4); __bss_end = .; _end = .;
  ASSERT(_end <= 0x910000, "NOVA overlaps the USB helper area")
  ASSERT(_end <= 0x90a800, "NOVA overlaps the warm-restart journal at 0x90a800 (src/unhook.h)")
  ASSERT(_end <= 0x90ff00, "NOVA payload overlaps the card dispatcher stub at 0x90ff00 (src/fwdisp.c)")
  ASSERT(__data_load + (__data_end - __data_start) - 0x800000 <= 0x100000, "payload file > 1 MiB: loader v6 reads at most 1 MiB")
  .far 0x7dd300 (NOLOAD) : { __far_start = .; *(.far) . = ALIGN(4); __far_end = .; }
  ASSERT(__far_end <= 0x800000, "FAR region overlaps the SD monitor at 0x800000")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) *(.note*) } }
