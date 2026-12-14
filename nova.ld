ENTRY(nova_entry)
/* slim phase 2: .data is linked to run OUTSIDE the file image (VMA after the image, LMA inside it) and copied by nova_entry
 * on a fresh start. The loader copies GX80LDR.BIN to RAM again at every card mount (also while NOVA runs, on re-insertion):
 * that re-copy now only rewrites code, constants and the .data initialiser, never live variables. .loadmark is one word in
 * the image that reads 'LOAD' right after a copy (nova_entry clears it). */
SECTIONS { . = NOVA_BASE;
  .text : { *(.text.entry) *(.text*) *(.rodata*) }
  .loadmark : { KEEP(*(.loadmark)) }
  . = ALIGN(4); __data_load = .;
  .data ALIGN(__data_load + SIZEOF(.data), 64) : AT(__data_load) { __data_start = .; *(.data*) . = ALIGN(4); __data_end = .; }
  ASSERT(__data_end - __data_start <= 0x2000, ".data grew past its 8 KiB slot: raise the gap in the linker scripts")
  . = ALIGN(4); __bss_start = .; .bss : { *(.bss*) *(COMMON) } . = ALIGN(4); __bss_end = .; _end = .;
  ASSERT(_end <= 0x910000, "NOVA overlaps the PC tools' scratch area at 0x910000")
  ASSERT(_end <= 0x90a800, "NOVA overlaps the warm-restart journal at 0x90a800 (src/unhook.h)")
  .far 0x7dd300 (NOLOAD) : { __far_start = .; *(.far) . = ALIGN(4); __far_end = .; }
  ASSERT(__far_end <= 0x800000, "FAR region overlaps the SD monitor at 0x800000")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) *(.note*) } }
