# ps2arc: ARC firmware for the PS2.
#   make                 build/ps2arc.elf (launcher + firmware) and ps2arc.elf here
#   make ARCTRACE=0      no firmware call trace on the EE SIO (1: trace, 2: also every console read)
#   make KEYS='\r'       scripted console input (C string; PS2KEYS in nvram.txt replaces it)
#   make PAUSE=3         3 s pause before the takeover and after the firmware banner (screenshots)
#   make diag            ps2arc-diag.elf: diagnostics of the hardware, NT is not started
#   make check           self test of the emulator and ps2arc-diag.elf in the patched PCSX2 (no NT files)
#   make font            regenerates common/font.c
ROOT := $(abspath ..)
export PATH := $(ROOT)/tools:$(PATH)
PS2DEV ?= $(abspath ../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK

CC := mips64r5900el-ps2-elf-gcc
OBJCOPY := mips64r5900el-ps2-elf-objcopy
OBJDUMP := mips64r5900el-ps2-elf-objdump
B := build

ARCTRACE ?= 1
KEYS ?=
PAUSE ?= 0
DIAG ?= 0
# USBD=ps2nt (default): usbd.irx of iop/usbd-ps2nt (ps2sdk usbd + hub fixes); USBD=stock: the SDK's
USBD ?= ps2nt

FW_CFLAGS := -O2 -G0 -Wall -Wextra -Wno-unused-parameter -msoft-float -ffreestanding -fno-builtin -nostdlib \
	-mno-abicalls -fno-pic -fno-tree-loop-distribute-patterns -fno-strict-aliasing \
	-DARCTRACE=$(ARCTRACE) -DPS2ARC_KEYS='"$(KEYS)"' -DPS2ARC_PAUSE=$(PAUSE) -DPS2ARC_DIAG=$(DIAG)
FW_SRC := fw/main.c fw/arc.c fw/cfg.c fw/mem.c fw/dev.c fw/blk.c fw/fat.c fw/env.c fw/coff.c fw/exc.c \
	fw/cons.c fw/cpu.c fw/lib.c fw/nt.c fw/ntdev.c fw/sif.c fw/bridge.c fw/net.c fw/snd.c fw/iso.c fw/mouse.c fw/stats.c fw/wd.c fw/video.c \
	common/gscons.c common/gsvideo.c common/font.c
FW_OBJ := $(B)/fw/start.o $(B)/fw/ntvec.o $(patsubst %.c,$(B)/fw/%.o,$(notdir $(FW_SRC))) $(B)/fw/r59stub.o $(B)/fw/r59fast.o
EMU := $(ROOT)/emu

LA_CFLAGS := -D_EE -G0 -O2 -Wall -I$(PS2SDK)/ee/include -I$(PS2SDK)/common/include -DPS2ARC_PAUSE=$(PAUSE) \
	-DPS2ARC_DIAG=$(DIAG) -DPS2ARC_USBD='"$(USBD)"'
LA_OBJ := $(B)/la/main.o $(B)/la/gscons.o $(B)/la/gsvideo.o $(B)/la/font.o $(B)/la/takeover.o $(B)/la/irx.o
NTB_B ?= build
NTB_IRX := $(ROOT)/iop/ntbridge/$(NTB_B)/ntbridge.irx
NTHID_IRX := $(ROOT)/iop/nthid/$(NTB_B)/nthid.irx
NTTTY_IRX := $(ROOT)/iop/nttty/build/nttty.irx
USBD_IRX := $(if $(filter ps2nt,$(USBD)),$(ROOT)/iop/usbd-ps2nt/build/usbd.irx)
comma := ,
USBD_INC := $(if $(USBD_IRX),-Wa$(comma)-I$(dir $(USBD_IRX)))
NTNET_IRX := $(ROOT)/iop/ntnet/build/ntnet.irx

all: ps2arc.elf

vpath %.c fw common

$(B)/fw/%.o: %.c fw/fw.h fw/arc.h fw/sif.h common/bootinfo.h common/gscons.h common/gsvideo.h common/ps2nt.h ../iop/ntbridge/ntbridge.h \
		../iop/ntnet/ntnet.h ../iop/ntbridge/ntbsnd.h \
		$(EMU)/r59emu.h $(B)/.fwflags
	@mkdir -p $(@D)
	$(CC) $(FW_CFLAGS) -c $< -o $@

$(B)/fw/start.o: fw/start.S
	@mkdir -p $(@D)
	$(CC) $(FW_CFLAGS) -c $< -o $@

$(B)/fw/ntvec.o: fw/ntvec.S $(EMU)/r59emu.h
	@mkdir -p $(@D)
	$(CC) $(FW_CFLAGS) -I$(EMU) -c $< -o $@

$(B)/fw/r59stub.o: $(EMU)/r59stub.S $(EMU)/r59emu.h
	@mkdir -p $(@D)
	$(CC) $(FW_CFLAGS) -Wa,-mhard-float -I$(EMU) -c $< -o $@.tmp
	$(OBJCOPY) -R .gnu.attributes -R .MIPS.abiflags $@.tmp $@
	@rm -f $@.tmp

$(B)/fw/r59fast.o: $(EMU)/r59fast.S $(EMU)/r59emu.h
	@mkdir -p $(@D)
	$(CC) $(FW_CFLAGS) -DR59FAST_CAUSE=-16 -Wa,-mhard-float -I$(EMU) -c $< -o $@.tmp
	$(OBJCOPY) -R .gnu.attributes -R .MIPS.abiflags $@.tmp $@
	@rm -f $@.tmp

$(EMU)/libr59emu.a: $(wildcard $(EMU)/*.c $(EMU)/*.h $(EMU)/softfloat/*.[ch] $(EMU)/softfloat/mips/*.[ch])
	$(MAKE) -C $(EMU)

$(B)/ps2arc-fw.elf: $(FW_OBJ) fw/fw.ld $(EMU)/libr59emu.a
	$(CC) $(FW_CFLAGS) -T fw/fw.ld -Wl,--gc-sections -Wl,-Map,$(B)/ps2arc-fw.map -o $@ $(FW_OBJ) \
		$(EMU)/libr59emu.a

# R5900 short-loop erratum: no loop of <= 6 instructions with a filled delay slot in our code
$(B)/ps2arc-fw.bin: $(B)/ps2arc-fw.elf
	@$(OBJDUMP) -d $< > $(B)/ps2arc-fw.dis
	@python3 tools/shortloops.py $(B)/ps2arc-fw.dis
	$(OBJCOPY) -O binary $< $@

$(B)/la/%.o: launcher/%.c common/bootinfo.h common/gscons.h common/gsvideo.h ../iop/ntbridge/ntbridge.h ../iop/ntbridge/ntbsnd.h $(B)/.laflags
	@mkdir -p $(@D)
	$(CC) $(LA_CFLAGS) -c $< -o $@

$(B)/la/%.o: common/%.c common/gscons.h common/gsvideo.h
	@mkdir -p $(@D)
	$(CC) $(LA_CFLAGS) -c $< -o $@

$(NTB_IRX): FORCE
	$(MAKE) -C $(ROOT)/iop/ntbridge B=$(NTB_B) $(if $(filter build-debug,$(NTB_B)),DEBUG=1)

$(NTHID_IRX): FORCE
	$(MAKE) -C $(ROOT)/iop/nthid B=$(NTB_B) $(if $(filter build-debug,$(NTB_B)),DEBUG=1)

$(NTTTY_IRX): FORCE
	$(MAKE) -C $(ROOT)/iop/nttty B=build

$(ROOT)/iop/usbd-ps2nt/build/usbd.irx: FORCE
	$(MAKE) -C $(ROOT)/iop/usbd-ps2nt B=build PATCHED=1

$(NTNET_IRX): FORCE
	$(MAKE) -C $(ROOT)/iop/ntnet B=build

$(B)/la/irx.o: launcher/irx.S $(NTB_IRX) $(NTHID_IRX) $(NTTTY_IRX) $(USBD_IRX) $(NTNET_IRX) $(B)/.laflags
	@mkdir -p $(@D)
	$(CC) $(LA_CFLAGS) $(USBD_INC) -Wa,-I$(PS2SDK)/iop/irx -Wa,-I$(dir $(NTB_IRX)) \
		-Wa,-I$(dir $(NTHID_IRX)) -Wa,-I$(dir $(NTTTY_IRX)) -Wa,-I$(dir $(NTNET_IRX)) -c $< -o $@

$(B)/la/takeover.o: launcher/takeover.S $(B)/ps2arc-fw.bin
	@mkdir -p $(@D)
	$(CC) $(LA_CFLAGS) -DFW_BIN='"$(abspath $(B)/ps2arc-fw.bin)"' -c $< -o $@

$(B)/ps2arc.elf: $(LA_OBJ)
	@$(OBJDUMP) -d $(B)/la/takeover.o > $(B)/la/takeover.dis
	@python3 tools/shortloops.py $(B)/la/takeover.dis
	$(CC) -T$(PS2SDK)/ee/startup/linkfile -O2 -o $@ $(LA_OBJ) -L$(PS2SDK)/ee/lib -Wl,-zmax-page-size=128 \
		-lgraph -lpatches -lkernel

ps2arc.elf: $(B)/ps2arc.elf
	mips64r5900el-ps2-elf-strip -o $@ $<

# diagnostics build: takeover, SIF, bridge, units, keyboard, read speed; NT is not started.
# ntbridge.irx with DEBUG=1: the IOP prints its SIF command buffer and DMA 9/10 (host log);
# nthid.irx with DEBUG=1: device and report descriptors, first raw reports (host log).
diag:
	$(MAKE) B=build-diag DIAG=1 ARCTRACE=0 NTB_B=build-debug build-diag/ps2arc.elf
	mips64r5900el-ps2-elf-strip -o ps2arc-diag.elf build-diag/ps2arc.elf

# rebuild when the flags change
$(B)/.fwflags: FORCE
	@mkdir -p $(B)
	@echo '$(FW_CFLAGS)' | cmp -s - $@ || echo '$(FW_CFLAGS)' > $@
$(B)/.laflags: FORCE
	@mkdir -p $(B)
	@echo '$(LA_CFLAGS)' | cmp -s - $@ || echo '$(LA_CFLAGS)' > $@


font:
	python3 tools/fontgen.py common/font.c

check: ps2arc.elf diag
	$(MAKE) -C $(ROOT)/probes/r59emu
	tools/check.sh

clean:
	rm -rf $(B) build-diag ps2arc.elf ps2arc-diag.elf

FORCE:
.PHONY: all font check clean diag FORCE
