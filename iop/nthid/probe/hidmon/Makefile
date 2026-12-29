# hidmon.irx (probe helper: nthid API over SIF RPC for hidprobe.elf)
ROOT := $(abspath ../../../..)
PS2DEV ?= $(abspath ../../../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
D := $(ROOT)/tools/ps2dev-docker
IOP_CC := $(D) mipsel-none-elf-gcc
IOP_STRIP := $(D) mipsel-none-elf-strip
FIXUP := $(D) iopfixup
B := build
CFLAGS := -D_IOP -fno-builtin -G0 -Os -Wall -Wextra -Wno-unused-parameter -msoft-float -mno-explicit-relocs \
	-I$(PS2SDK)/iop/include -I$(PS2SDK)/common/include -I.

all: $(B)/hidmon.irx

$(B)/imports.c: imports.lst
	@mkdir -p $(B)
	printf '#include "irx_imports.h"\n' > $@
	cat $< >> $@

$(B)/imports.o: $(B)/imports.c irx_imports.h
	$(IOP_CC) $(CFLAGS) -Wno-unterminated-string-initialization -fno-toplevel-reorder -c $< -o $@

$(B)/hidmon.o: hidmon.c hidmon.h ../../nthid.h
	@mkdir -p $(B)
	$(IOP_CC) $(CFLAGS) -c $< -o $@

$(B)/hidmon.elf: $(B)/hidmon.o $(B)/imports.o
	$(IOP_CC) $(CFLAGS) -T$(PS2SDK)/iop/startup/linkfile -nostdlib -o $@ $^ -Wl,-dc -Wl,-r

$(B)/hidmon.irx: $(B)/hidmon.elf
	$(IOP_STRIP) --strip-unneeded --remove-section=.pdr --remove-section=.comment \
		--remove-section=.mdebug.abi32 --remove-section=.gnu.attributes -o $(B)/hidmon.stripped.elf $<
	$(FIXUP) --rb --irx1 --allow-zero-text -o $@ $(B)/hidmon.stripped.elf

clean:
	rm -rf $(B)

.PHONY: all clean
