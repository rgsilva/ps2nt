# sifdump: SIF/DMAC state and the SifSetDma chain of the Sony EE kernel (reference for fw/sif.c).
#   make && python3 ../../../tools/pcsx2/runelf.py sifdump.elf --mode patched --bin patched --until "SIFDUMP END"
PS2DEV ?= $(abspath ../../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
export PATH := $(abspath ../../../tools):$(PATH)
EE_BIN = sifdump.elf
EE_OBJS = sifdump.o
EE_LIBS = -lkernel
EE_DBGINFOFLAGS =
all: $(EE_BIN)
clean:
	rm -f $(EE_BIN) $(EE_OBJS)
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
