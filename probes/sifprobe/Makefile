# sifprobe: the firmware SIF layer (../../firmware/fw/sif.c) tested under the Sony EE kernel.
#   make        sifprobe.elf (embeds ntbridge.irx built with DEBUG=1: IOP-side SIF lines)
#   ./run.sh    PCSX2 runs (patched and stock), logs in logs/
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
ROOT := $(abspath ../..)
export PATH := $(ROOT)/tools:$(PATH)
NTB_IRX := $(ROOT)/iop/ntbridge/build-debug/ntbridge.irx

EE_BIN = sifprobe.elf
EE_OBJS = sifprobe.o sif.o glue.o
EE_LIBS = -ldebug -lpatches -lkernel
EE_DBGINFOFLAGS =

all: $(EE_BIN)
	@mips64r5900el-ps2-elf-objdump -d $(EE_BIN) > sifprobe.dis
	@python3 $(ROOT)/firmware/tools/shortloops.py sifprobe.dis
	mips64r5900el-ps2-elf-strip $(EE_BIN)

sif.o: $(ROOT)/firmware/fw/sif.c $(ROOT)/firmware/fw/sif.h $(ROOT)/firmware/fw/fw.h
	$(EE_CC) $(EE_CFLAGS) -ffreestanding -fno-builtin -Wno-unused-parameter -c $< -o $@

sifprobe.o: $(ROOT)/firmware/fw/sif.h $(ROOT)/iop/ntbridge/ntbridge.h

glue.o: glue.S $(NTB_IRX)
	$(EE_CC) $(EE_CFLAGS) -DNTB_IRX='"$(NTB_IRX)"' -c $< -o $@

$(NTB_IRX): FORCE
	$(MAKE) -C $(ROOT)/iop/ntbridge B=build-debug DEBUG=1

clean:
	rm -f $(EE_BIN) $(EE_OBJS) sifprobe.dis

FORCE:
.PHONY: all clean FORCE

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
