/* IOP modules embedded in the launcher (found through the assembler include path: ps2sdk iop/irx,
   ../iop/nthid/build, ../iop/ntbridge/build, ../iop/nttty/build and ../iop/ntnet/build, see the
   Makefile). libsd.irx is ps2sdk freesd. */
	.section .rodata
#define IRX(name, file) \
	.p2align 6; .globl irx_##name, irx_##name##_end; irx_##name: .incbin file; irx_##name##_end:
	IRX(iomanX, "iomanX.irx")
	IRX(usbd, "usbd.irx")
	IRX(bdm, "bdm.irx")
	IRX(bdmfs_fatfs, "bdmfs_fatfs.irx")
	IRX(usbmass_bd, "usbmass_bd.irx")
	IRX(nthid, "nthid.irx")
	IRX(sio2man, "sio2man.irx")
	IRX(padman, "padman.irx")
	IRX(ntbridge, "ntbridge.irx")
	IRX(nttty, "nttty.irx")
	IRX(ps2dev9, "ps2dev9.irx")
	IRX(netman, "netman.irx")
	IRX(ntnet, "ntnet.irx")
	IRX(smap, "smap.irx")
	IRX(libsd, "libsd.irx")
	IRX(audsrv, "audsrv.irx")
