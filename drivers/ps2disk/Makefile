# ps2disk.sys (tools/ntpe/ntcc). make -> build/ps2disk.sys
ROOT := $(abspath ../..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := ps2disk.c fpfilter.c ../common/ps2fw.c
HDR := fpfilter.h fptable.h ../common/ps2fw.h $(ROOT)/firmware/common/ps2nt.h $(wildcard $(ROOT)/ntsdk/inc/*.h)
# no callee-saved registers: ntlink refuses saves after the prologue (tools/ntpe/README.md)
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))

all: $(B)/ps2disk.sys

$(B)/ps2disk.sys: $(SRC) $(HDR) Makefile
	@mkdir -p $(B)
	$(NTCC) -o $@ --entry DriverEntry --lib $(ROOT)/ntsdk/lib/scsiport.def --map $(B)/ps2disk.map --keep $(B)/obj $(FIXED) $(SRC)

clean:
	rm -rf $(B)

.PHONY: all clean
