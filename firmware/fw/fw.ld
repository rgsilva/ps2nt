/* ps2arc firmware: kseg0 0x81f00000 (physical 0x01f00000) to the end of RAM. */
OUTPUT_ARCH(mips)
ENTRY(_start)
SECTIONS
{
	. = 0x81f00000;
	_fw_start = .;
	.text : { *(.text.start) *(.text .text.*) }
	.rodata : { *(.rodata .rodata.*) }
	_data_start = .;
	.data : { *(.data .data.*) *(.sdata .sdata.*) }
	_data_end = .;
	. = ALIGN(64);
	_bss_start = .;
	.bss (NOLOAD) : { *(.sbss .sbss.*) *(.bss .bss.*) *(COMMON) }
	. = ALIGN(64);
	_end = .;
	/* kept over a firmware restart: initial .data copy, boot info */
	.persist (NOLOAD) : { *(.persist) }
	. = ALIGN(64);
	_persist_end = .;
	_stack_top = 0x82000000 - 64;
	ASSERT(_persist_end <= 0x81fe0000, "firmware image + bss overlaps the stack (0x81fe0000)")
	/DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.comment) *(.pdr) *(.mdebug*) *(.gnu.attributes) *(.MIPS.options) }
}
