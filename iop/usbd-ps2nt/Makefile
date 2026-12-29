# usbd.irx for ps2nt: the ps2sdk usbd at the commit of the embedded IRX files (b12f8af, 2026-05-16)
# with usbd-ps2nt.patch (hub fixes, see README.md). Only the patch lives here: the upstream source
# is fetched into build/upstream (git, sparse: iop/usb/usbd) or taken from UPSTREAM=<ps2sdk clone>.
#   make                 build/usbd.irx (patched)
#   make PATCHED=0       build/usbd.irx from the plain upstream source (same build flags)
#   make test            host test of the hub state machine (test/hubsim.c, gcc)
ROOT := $(abspath ../..)
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
D := $(ROOT)/tools/ps2dev-docker
IOP_CC := $(D) mipsel-none-elf-gcc
IOP_STRIP := $(D) mipsel-none-elf-strip
FIXUP := $(D) iopfixup
REV := b12f8af37bd42ec13b1bafb7ab6e7bdcfb4b683b
URL ?= https://github.com/ps2dev/ps2sdk.git
UPSTREAM ?= build/upstream
PATCHED ?= 1
B := build
S := $(B)/src/iop/usb/usbd/src
OBJS := exports hub mem timer endpoint io_request hub_resets td_queue hcd usbd_sys usbd_api usbd_main \
	report_descriptor_init device_driver device imports
CFLAGS := -D_IOP -fno-builtin -G0 -Os -Wall -msoft-float -mno-explicit-relocs -I$(S) -I$(S)/../include \
	-I$(PS2SDK)/iop/include -I$(PS2SDK)/common/include
HOSTCC ?= gcc

all: $(B)/usbd.irx

$(B)/upstream/.ok:
	rm -rf $(B)/upstream
	git clone -q --filter=blob:none --no-checkout $(URL) $(B)/upstream
	git -C $(B)/upstream sparse-checkout set iop/usb/usbd
	git -C $(B)/upstream checkout -q $(REV)
	touch $@

$(B)/src/.ok: usbd-ps2nt.patch $(if $(filter build/upstream,$(UPSTREAM)),$(B)/upstream/.ok) $(B)/.patched
	rm -rf $(B)/src
	mkdir -p $(B)/src
	git -C $(UPSTREAM) archive $(REV) iop/usb/usbd | tar -x -C $(B)/src
	if [ "$(PATCHED)" = 1 ]; then patch -s -d $(B)/src -p1 < usbd-ps2nt.patch; fi
	touch $@

$(B)/.patched: FORCE
	@mkdir -p $(B)
	@echo '$(PATCHED)' | cmp -s - $@ || echo '$(PATCHED)' > $@

$(B)/obj/imports.c: $(B)/src/.ok
	@mkdir -p $(@D)
	printf '#include "irx_imports.h"\n' > $@
	cat $(S)/imports.lst >> $@

$(B)/obj/exports.c: $(B)/src/.ok
	@mkdir -p $(@D)
	printf '#include "irx.h"\n' > $@
	cat $(S)/exports.tab >> $@

$(B)/obj/imports.o $(B)/obj/exports.o: $(B)/obj/%.o: $(B)/obj/%.c
	$(IOP_CC) $(CFLAGS) -fno-toplevel-reorder -c $< -o $@

$(B)/obj/%.o: $(B)/src/.ok
	@mkdir -p $(@D)
	$(IOP_CC) $(CFLAGS) -c $(S)/$*.c -o $@

$(B)/usbd.elf: $(addprefix $(B)/obj/,$(addsuffix .o,$(OBJS)))
	$(IOP_CC) $(CFLAGS) -T$(PS2SDK)/iop/startup/linkfile -nostdlib -o $@ $^ -lgcc -Wl,-dc -Wl,-r

$(B)/usbd.irx: $(B)/usbd.elf
	$(IOP_STRIP) --strip-unneeded --remove-section=.pdr --remove-section=.comment \
		--remove-section=.mdebug.abi32 --remove-section=.gnu.attributes -o $(B)/usbd.stripped.elf $<
	$(FIXUP) --rb --irx1 -o $@ $(B)/usbd.stripped.elf

$(B)/hubsim: test/hubsim.c $(B)/src/.ok
	$(HOSTCC) -O1 -g -Wall -fsanitize=address,undefined -I$(S) -o $@ test/hubsim.c

test: $(B)/hubsim
	./$(B)/hubsim

clean:
	rm -rf $(B)/src $(B)/obj $(B)/usbd* $(B)/hubsim $(B)/.patched

FORCE:
.PHONY: all test clean FORCE
