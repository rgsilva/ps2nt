# ntbridge.irx (IOP side of the ps2nt bridge), built with the ps2sdk IOP toolchain in the
# ps2dev Docker image (../../tools/ps2dev-docker). See README.md.
#   make        build/ntbridge.irx
ROOT := $(abspath ../..)
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
D := $(ROOT)/tools/ps2dev-docker
IOP_CC := $(D) mipsel-none-elf-gcc
IOP_STRIP := $(D) mipsel-none-elf-strip
FIXUP := $(D) iopfixup
B := build
CFLAGS := -D_IOP -fno-builtin -G0 -Os -Wall -Wextra -Wno-unused-parameter -msoft-float -mno-explicit-relocs \
	-I$(PS2SDK)/iop/include -I$(PS2SDK)/common/include -I. $(if $(DEBUG),-DNTB_DEBUG)

all: $(B)/ntbridge.irx

$(B)/imports.c: imports.lst
	@mkdir -p $(B)
	printf '#include "irx_imports.h"\n' > $@
	cat $< >> $@

$(B)/imports.o: $(B)/imports.c irx_imports.h
	$(IOP_CC) $(CFLAGS) -Wno-unterminated-string-initialization -fno-toplevel-reorder -c $< -o $@

$(B)/ntbridge.o: ntbridge.c ntbridge.h net.h snd.h irx_imports.h
	@mkdir -p $(B)
	$(IOP_CC) $(CFLAGS) -c $< -o $@

$(B)/net.o: net.c net.h ntbridge.h ../ntnet/ntnet.h irx_imports.h
	@mkdir -p $(B)
	$(IOP_CC) $(CFLAGS) -c $< -o $@

$(B)/snd.o: snd.c snd.h net.h ntbridge.h ntbsnd.h irx_imports.h
	@mkdir -p $(B)
	$(IOP_CC) $(CFLAGS) -c $< -o $@

$(B)/ntbridge.elf: $(B)/ntbridge.o $(B)/net.o $(B)/snd.o $(B)/imports.o
	$(IOP_CC) $(CFLAGS) -T$(PS2SDK)/iop/startup/linkfile -nostdlib -o $@ $^ -Wl,-dc -Wl,-r

$(B)/ntbridge.irx: $(B)/ntbridge.elf
	$(IOP_STRIP) --strip-unneeded --remove-section=.pdr --remove-section=.comment \
		--remove-section=.mdebug.abi32 --remove-section=.gnu.attributes -o $(B)/ntbridge.stripped.elf $<
	$(FIXUP) --rb --irx1 --allow-zero-text -o $@ $(B)/ntbridge.stripped.elf

clean:
	rm -rf $(B)

.PHONY: all clean
