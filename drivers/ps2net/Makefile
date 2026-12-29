# ps2net.sys (tools/ntpe/ntcc): NDIS 4.0 Ethernet miniport on the firmware network entries.
# make -> build/ps2net.sys
ROOT := $(abspath ../..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := ps2net.c ../common/ps2fw.c
HDR := ../common/ps2fw.h $(ROOT)/firmware/common/ps2nt.h $(wildcard $(ROOT)/ntsdk/inc/*.h)
# no callee-saved registers: ntlink refuses saves after the prologue (tools/ntpe/README.md)
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))

all: $(B)/ps2net.sys

$(B)/ps2net.sys: $(SRC) $(HDR) Makefile $(ROOT)/ntsdk/lib/ndis.def
	@mkdir -p $(B)
	$(NTCC) -o $@ --entry DriverEntry --lib $(ROOT)/ntsdk/lib/ndis.def --map $(B)/ps2net.map --keep $(B)/obj \
		$(FIXED) $(SRC)

# header check against the DDK (needs ddk/)
check-ndis:
	python3 $(ROOT)/ntsdk/tools/ndischeck.py

clean:
	rm -rf $(B)

.PHONY: all clean check-ndis
