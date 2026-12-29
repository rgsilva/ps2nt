# ps2snd.sys (tools/ntpe/ntcc): wave output device for the stock mmdrv.dll; ps2mix.dll: mixer driver
# for the volume control (README.md).
# make -> build/ps2snd.sys, build/ps2mix.dll; make check-sound -> header check against the DDK and SDK
# (needs ddk/, sdk/)
ROOT := $(abspath ../..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := ps2snd.c ../common/ps2fw.c
HDR := ps2mix.h ../common/ps2fw.h $(ROOT)/firmware/common/ps2nt.h $(wildcard $(ROOT)/ntsdk/inc/*.h)
# no callee-saved registers: ntlink refuses saves after the prologue (tools/ntpe/README.md)
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))

all: $(B)/ps2snd.sys $(B)/ps2mix.dll

$(B)/ps2snd.sys: $(SRC) $(HDR) Makefile
	@mkdir -p $(B)
	$(NTCC) -o $@ --entry DriverEntry --map $(B)/ps2snd.map --keep $(B)/obj $(FIXED) $(SRC)

$(B)/ps2mix.dll: ps2mix.c ps2mix.h ps2mix.def $(wildcard $(ROOT)/ntsdk/uinc/*.h) Makefile
	@mkdir -p $(B)
	$(NTCC) --subsystem windows --dll --def ps2mix.def --base 0x1e800000 -o $@ --map $(B)/ps2mix.map \
		--cflag -fshort-wchar ps2mix.c

check-sound:
	python3 $(ROOT)/ntsdk/tools/soundcheck.py

clean:
	rm -rf $(B)

.PHONY: all clean check-sound
