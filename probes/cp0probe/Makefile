# cp0probe: build with the ps2dev toolchain (Docker wrappers in ../../tools).
#   make                      all cases
#   make CASES="1 2 3"        only these cases
#   make CACHE_SKIP=0x2000    skip CACHE op 0x0d in case 13 (bit n = op n)
#   make SKIP="4c 7a"         skip these sub-cases (their line says "skipped")
#   make EE_BIN=x.elf ...     other output name (for variants)
PS2DEV ?= $(abspath ../../tools/ps2dev)
PS2SDK ?= $(PS2DEV)/ps2sdk
export PS2DEV PS2SDK
TOOLS := $(abspath ../../tools)
export PATH := $(TOOLS):$(PATH)

CASES ?= 1 2 3 4 5 6 7 8 9 10 11 12 13 14
CASE_MASK := $(shell m=0; for c in $(CASES); do m=$$((m | (1 << c))); done; printf 0x%x $$m)
CACHE_SKIP ?= 0
SKIP ?=
PAGE_SECS ?= 15

EE_BIN = cp0probe.elf
EE_OBJS = cp0probe.o probe_asm.o
EE_LIBS = -ldebug -lpad -lkernel
EE_CFLAGS = -DCASE_MASK=$(CASE_MASK) -DCACHE_SKIP=$(CACHE_SKIP) -DPAGE_SECS=$(PAGE_SECS) -DSKIP='"$(SKIP)"' $(EXTRA)
EE_DBGINFOFLAGS =

all: $(EE_BIN)

$(EE_OBJS): probe.h Makefile .flags

.flags: FORCE
	@echo '$(EE_CFLAGS)' | cmp -s - $@ || echo '$(EE_CFLAGS)' > $@

FORCE:
.PHONY: all clean dis FORCE

clean:
	rm -f cp0probe*.elf $(EE_OBJS) cp0probe.dis .flags

dis: $(EE_BIN)
	mips64r5900el-ps2-elf-objdump -d $(EE_BIN) > cp0probe.dis

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
