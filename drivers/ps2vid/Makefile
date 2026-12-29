# ps2vid.sys (tools/ntpe/ntcc). make -> build/ps2vid.sys
ROOT := $(abspath ../..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := ps2vid.c ../common/ps2fw.c
HDR := ../common/ps2fw.h $(ROOT)/firmware/common/ps2nt.h $(wildcard $(ROOT)/ntsdk/inc/*.h)
# no callee-saved registers: ntlink refuses saves after the prologue (tools/ntpe/README.md)
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))

all: $(B)/ps2vid.sys

$(B)/ps2vid.sys: $(SRC) $(HDR) Makefile
	@mkdir -p $(B)
	$(NTCC) -o $@ --entry DriverEntry --lib $(ROOT)/ntsdk/lib/videoprt.def --map $(B)/ps2vid.map --keep $(B)/obj $(FIXED) $(SRC)

clean:
	rm -rf $(B)

.PHONY: all clean
