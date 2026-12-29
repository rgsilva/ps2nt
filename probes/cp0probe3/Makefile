# cp0probe3: build with the ps2dev toolchain (Docker wrappers in ../../tools).
#   make                      cp0probe3.elf (cases 30 31 32 33 34 35 37; 31 without the Config-changing step)
#   make risky                cp0probe3-risky.elf (cases 31 35 36, RESREG=1 RISKY=1)
#   make both                 both ELFs
#   make CASES="30 34"        only these cases
#   make SKIP="30q 33b"       skip these sub-cases (their line says "skipped")
#   make dis                  disassembly (check that the generated/copied loops have no added nop)
#   make hosttest             host check of the loop generator and the simulator
#   make EE_BIN=x.elf ...     other output name
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
TOOLS := $(abspath ../../tools)
export PATH := $(TOOLS):$(PATH)

CASES ?= 30 31 32 33 34 35 37
CASE_MASK := $(shell m=0; for c in $(CASES); do m=$$((m | (1 << (c - 30)))); done; printf 0x%x $$m)
SKIP ?=
PAGE_SECS ?= 15
RESREG ?= 0
RISKY ?= 0
OPTS :=
ifeq ($(RESREG),1)
OPTS += -DRESREG
endif
ifeq ($(RISKY),1)
OPTS += -DRISKY
endif

EE_BIN = cp0probe3.elf
EE_OBJS = cp0probe3.o loopgen.o probe_asm.o
EE_LIBS = -ldebug -lpad -lkernel
EE_CFLAGS = -DCASE_MASK=$(CASE_MASK) -DPAGE_SECS=$(PAGE_SECS) -DSKIP='"$(SKIP)"' $(OPTS) $(EXTRA)
EE_ASFLAGS = $(OPTS)
EE_DBGINFOFLAGS =

all: $(EE_BIN)

risky:
	$(MAKE) CASES="31 35 36" RESREG=1 RISKY=1 EE_BIN=cp0probe3-risky.elf

both:
	$(MAKE) EE_BIN=cp0probe3.elf
	$(MAKE) risky

$(EE_OBJS): probe.h loopgen.h Makefile .flags
loopgen.o: ntcode.h

.flags: FORCE
	@echo '$(EE_CFLAGS)' | cmp -s - $@ || echo '$(EE_CFLAGS)' > $@

FORCE:
.PHONY: all risky both clean dis hosttest FORCE

clean:
	rm -f cp0probe3*.elf $(EE_OBJS) cp0probe3.dis .flags hosttest

dis: $(EE_BIN)
	mips64r5900el-ps2-elf-objdump -d $(EE_BIN) > cp0probe3.dis

hosttest: hosttest.c loopgen.c loopgen.h ntcode.h
	cc -DHOST -O2 -Wall -o hosttest hosttest.c loopgen.c && ./hosttest

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal

# NT kernel code from the user's own CD
ntcode.h: gen_ntcode.py
	python3 gen_ntcode.py > $@.tmp && mv $@.tmp $@
