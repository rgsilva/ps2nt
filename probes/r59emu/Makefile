# r59emu PS2 test ELF.
#   make              r59emu.elf: the instructions trap for real (console)
#   make SELFTRAP=1   r59emu-selftrap.elf: each instruction is a break, the stub takes it as RI (stock PCSX2)
# Needs: ../../emu (core, built here with its freestanding check), ../../emu/tests/genvec (host gcc).
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
TOOLS := $(abspath ../../tools)
export PATH := $(TOOLS):$(PATH)
EMU := ../../emu

ifeq ($(filter 1 yes,$(SELFTRAP)),)
EE_BIN = r59emu.elf
OBJDIR = obj-hw
VFLAGS =
else
EE_BIN = r59emu-selftrap.elf
OBJDIR = obj-st
VFLAGS = -DSELFTRAP -DR59EMU_SELFTRAP
endif

EE_OBJS = $(OBJDIR)/r59test.o $(OBJDIR)/r59test_asm.o $(OBJDIR)/vec_gen.o $(OBJDIR)/r59stub.o $(OBJDIR)/r59fast.o
EE_LIBS = $(EMU)/libr59emu.a -ldebug -lkernel
EE_INCS = -I$(EMU) -I.
EE_CFLAGS = $(VFLAGS) -Wno-format
EE_ASFLAGS = $(VFLAGS)
EE_DBGINFOFLAGS =

all: $(EE_BIN)

$(EMU)/libr59emu.a: FORCE
	$(MAKE) -C $(EMU)

$(EMU)/tests/genvec: FORCE
	$(MAKE) -C $(EMU)/tests genvec

vec_gen.S vec_gen.h: $(EMU)/tests/genvec
	$(EMU)/tests/genvec vec_gen.S vec_gen.h

$(OBJDIR)/r59test.o: r59test.c vec_gen.h vio.h r59test.h $(EMU)/r59emu.h
	@mkdir -p $(OBJDIR)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@

$(OBJDIR)/r59test_asm.o: r59test_asm.S vecmac.h vio.h r59test.h $(EMU)/r59emu.h
	@mkdir -p $(OBJDIR)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@

$(OBJDIR)/vec_gen.o: vec_gen.S vecmac.h vio.h
	@mkdir -p $(OBJDIR)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@

$(OBJDIR)/r59stub.o: $(EMU)/r59stub.S $(EMU)/r59emu.h
	@mkdir -p $(OBJDIR)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -DR59EMU_ALIAS=0x80000000 -DR59EMU_TIMING -c $< -o $@

$(OBJDIR)/r59fast.o: $(EMU)/r59fast.S $(EMU)/r59emu.h
	@mkdir -p $(OBJDIR)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -DR59EMU_ALIAS=0x80000000 -c $< -o $@

$(EE_BIN): $(EMU)/libr59emu.a

dis: $(EE_BIN)
	mips64r5900el-ps2-elf-objdump -d $(EE_BIN) > $(basename $(EE_BIN)).dis

clean:
	rm -f r59emu.elf r59emu-selftrap.elf obj-hw/*.o obj-st/*.o *.dis

FORCE:
.PHONY: all clean dis FORCE

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
