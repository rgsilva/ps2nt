# cp0probe2: build with the ps2dev toolchain (Docker wrappers in ../../tools).
#   make                      cp0probe2.elf (cases 20 21 23 24 25 26 27)
#   make cache                cp0probe2-cache.elf (case 22 only, CASE22=1)
#   make both                 both ELFs
#   make CASES="20 21"        only these cases
#   make SKIP="21j 26b"       skip these sub-cases (their line says "skipped")
#   make RESREG=1             case 27c: write CP0 regs 17-19 (risk: may change Config)
#   make EXTRA=-DPREFLIGHT    step-by-step enter/leave check with printf before the cases
#   make EE_BIN=x.elf ...     other output name (for variants)
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
TOOLS := $(abspath ../../tools)
export PATH := $(TOOLS):$(PATH)

CASES ?= 20 21 23 24 25 26 27
CASE_MASK := $(shell m=0; for c in $(CASES); do m=$$((m | (1 << c))); done; printf 0x%x $$m)
SKIP ?=
PAGE_SECS ?= 15
CASE22 ?= 0
RESREG ?= 0
OPTS :=
ifeq ($(CASE22),1)
OPTS += -DCASE22
endif
ifeq ($(RESREG),1)
OPTS += -DRESREG
endif

EE_BIN = cp0probe2.elf
EE_OBJS = cp0probe2.o probe_asm.o ntcode.o
EE_LIBS = -ldebug -lpad -lkernel
EE_CFLAGS = -DCASE_MASK=$(CASE_MASK) -DPAGE_SECS=$(PAGE_SECS) -DSKIP='"$(SKIP)"' $(OPTS) $(EXTRA)
EE_DBGINFOFLAGS =

all: $(EE_BIN)

cache:
	$(MAKE) CASES=22 CASE22=1 EE_BIN=cp0probe2-cache.elf

both:
	$(MAKE) EE_BIN=cp0probe2.elf
	$(MAKE) cache

$(EE_OBJS): probe.h Makefile .flags

.flags: FORCE
	@echo '$(EE_CFLAGS)' | cmp -s - $@ || echo '$(EE_CFLAGS)' > $@

FORCE:
.PHONY: all cache both clean dis FORCE

clean:
	rm -f cp0probe2*.elf $(EE_OBJS) cp0probe2.dis .flags

dis: $(EE_BIN)
	mips64r5900el-ps2-elf-objdump -d $(EE_BIN) > cp0probe2.dis

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal

# NT kernel functions from the user's own CD
ntcode.S: gen_ntcode.py
	python3 gen_ntcode.py > $@.tmp && mv $@.tmp $@
