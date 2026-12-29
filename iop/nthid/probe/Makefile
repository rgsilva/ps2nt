# hidprobe.elf: USB HID probe for the console (ps2link), Sony kernel kept. See ../README.md.
#   make        hidprobe.elf (embeds usbd.irx, ../build-debug/nthid.irx, hidmon/build/hidmon.irx)
#   make -C .. pcsx2test   PCSX2 run with key and mouse input (../tools/pcsx2test.py)
PS2DEV ?= $(abspath ../../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
ROOT := $(abspath ../../..)
export PATH := $(ROOT)/tools:$(PATH)
NTHID_IRX := $(abspath ..)/build-debug/nthid.irx
HIDMON_IRX := $(abspath hidmon)/build/hidmon.irx
USBD_IRX := $(PS2SDK)/iop/irx/usbd.irx

EE_BIN = hidprobe.elf
EE_OBJS = hidprobe.o glue.o
EE_LIBS = -ldebug -lpatches -lkernel
EE_DBGINFOFLAGS =

all: $(EE_BIN)
	mips64r5900el-ps2-elf-strip $(EE_BIN)

hidprobe.o: hidmon/hidmon.h ../nthid.h

glue.o: glue.S $(NTHID_IRX) $(HIDMON_IRX)
	$(EE_CC) $(EE_CFLAGS) -DUSBD_IRX='"$(USBD_IRX)"' -DNTHID_IRX='"$(NTHID_IRX)"' -DHIDMON_IRX='"$(HIDMON_IRX)"' -c $< -o $@

$(NTHID_IRX): FORCE
	$(MAKE) -C .. B=build-debug DEBUG=1

$(HIDMON_IRX): FORCE
	$(MAKE) -C hidmon

clean:
	rm -f $(EE_BIN) $(EE_OBJS)
	$(MAKE) -C hidmon clean

FORCE:
.PHONY: all clean FORCE

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
