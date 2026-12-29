# nthid.irx (USB HID keyboards and mice for ps2nt), built with the ps2sdk IOP toolchain in the
# ps2dev Docker image (../../tools/ps2dev-docker). See README.md.
#   make                       build/nthid.irx
#   make B=build-debug DEBUG=1 build-debug/nthid.irx (descriptor dumps, raw reports)
#   make test                  host unit test of hid.c (gcc)
#   make probe                 probe/hidprobe.elf (console probe, embeds the debug build)
#   make pcsx2test             hidprobe.elf in PCSX2 with XTEST key and mouse input (about 2 min)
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
	-I$(PS2SDK)/iop/include -I$(PS2SDK)/common/include -I. $(if $(DEBUG),-DNTHID_DEBUG)
HOSTCC ?= gcc

all: $(B)/nthid.irx

$(B)/imports.c: imports.lst
	@mkdir -p $(B)
	printf '#include "irx_imports.h"\n' > $@
	cat $< >> $@

$(B)/exports.c: exports.tab
	@mkdir -p $(B)
	printf '#include "irx.h"\n' > $@
	cat $< >> $@

$(B)/imports.o: $(B)/imports.c irx_imports.h
	$(IOP_CC) $(CFLAGS) -Wno-unterminated-string-initialization -fno-toplevel-reorder -c $< -o $@

$(B)/exports.o: $(B)/exports.c
	$(IOP_CC) $(CFLAGS) -fno-toplevel-reorder -c $< -o $@

$(B)/%.o: %.c hid.h nthid.h irx_imports.h
	@mkdir -p $(B)
	$(IOP_CC) $(CFLAGS) -c $< -o $@

$(B)/nthid.elf: $(B)/exports.o $(B)/nthid.o $(B)/hid.o $(B)/imports.o
	$(IOP_CC) $(CFLAGS) -T$(PS2SDK)/iop/startup/linkfile -nostdlib -o $@ $^ -Wl,-dc -Wl,-r

$(B)/nthid.irx: $(B)/nthid.elf
	$(IOP_STRIP) --strip-unneeded --remove-section=.pdr --remove-section=.comment \
		--remove-section=.mdebug.abi32 --remove-section=.gnu.attributes -o $(B)/nthid.stripped.elf $<
	$(FIXUP) --rb --irx1 -o $@ $(B)/nthid.stripped.elf

build-test/hidtest: test/hidtest.c test/fixtures.h hid.c hid.h
	@mkdir -p build-test
	$(HOSTCC) -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -o $@ test/hidtest.c hid.c

test: build-test/hidtest
	./build-test/hidtest

probe:
	$(MAKE) -C probe

pcsx2test: probe
	python3 -I tools/pcsx2test.py

clean:
	rm -rf build build-debug build-test
	$(MAKE) -C probe clean

.PHONY: all test probe pcsx2test clean
