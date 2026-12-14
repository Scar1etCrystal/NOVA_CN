ENTRY(fwdisp_entry)
/* card dispatcher (port13, src/fwdisp.c): a:\GX80LDR.BIN, loaded to 0x800000, entered at 0x800009 like every payload.
 * Must fit in the 2 KiB that nova_payload.ld reserves at the start of every NOVA payload (header + nova_entry). */
SECTIONS { . = 0x800000;
  .hdr  : { LONG(0x444c5847) LONG(__end - 0x800000) }
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) }
  . = ALIGN(4); __end = .;
  ASSERT(__end <= 0x800800, "dispatcher larger than the 2 KiB reserved at the start of the NOVA payload")
  ASSERT(fwdisp_stub_end - fwdisp_stub_start <= 0xc0, "dispatcher stub > 0xc0 (parameters follow at STUB_AT + 0xc0, fwdisp.c)")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) *(.note*) } }
