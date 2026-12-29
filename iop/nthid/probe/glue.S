/* IOP modules embedded in hidprobe.elf */
	.section .rodata
#define IRX(name, file) \
	.p2align 6; .globl irx_##name, irx_##name##_end; irx_##name: .incbin file; irx_##name##_end:
	IRX(usbd, USBD_IRX)
	IRX(nthid, NTHID_IRX)
	IRX(hidmon, HIDMON_IRX)
