# halps2: NT 4.0 MIPS HAL for the PS2.
#   make          build/halps2.dll (tools/ntpe/ntcc)
#   make check    boots SETUPLDR + the stock kernel of the user's CD + this HAL in the patched PCSX2 (README.md)
ROOT := $(abspath ..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := init.c intr.c time.c display.c misc.c fw.c trace.c selftest.c cache.S
# phase 1 self test of the emulator fault delivery (selftest.c); SELFTEST=0 to leave it out
SELFTEST ?= 1
# s0-s8 never used: no callee-saved saves after the prologue (ntlink unwind rule), s8 kept
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))
HDR := halp.h traceids.h ../firmware/common/ps2nt.h $(wildcard ../ntsdk/inc/*.h) $(B)/kbuilds.h
KDATA := $(wildcard $(ROOT)/tools/ntpatch/ntoskrnl-*.patches) $(ROOT)/tools/ntpatch/kcatalog.py

all: $(B)/halps2.dll

$(B)/kbuilds.h: $(KDATA) $(ROOT)/tools/ntpatch/mkhaltab.py
	@mkdir -p $(B)
	python3 $(ROOT)/tools/ntpatch/mkhaltab.py $@

$(B)/halps2.dll: $(SRC) $(HDR) hal.def
	@mkdir -p $(B)
	$(NTCC) --dll -o $@ --def hal.def --entry HalInitSystem --map $(B)/halps2.map --keep $(B)/obj \
		-I ../firmware/common -I $(B) $(FIXED) $(if $(filter 1,$(SELFTEST)),-D HALPS2_SELFTEST) $(SRC)

check:
	$(MAKE) -C $(ROOT) build
	tools/check.sh

clean:
	rm -rf $(B)

.PHONY: all check clean
