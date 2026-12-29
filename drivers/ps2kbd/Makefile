# ps2kbd.sys (tools/ntpe/ntcc): keyboard + mouse port driver, shipped as i8042prt.sys. make -> build/ps2kbd.sys
ROOT := $(abspath ../..)
NTCC := $(ROOT)/tools/ntpe/ntcc
B := build
SRC := ps2kbd.c ps2mou.c ../common/ps2fw.c
HDR := ps2kbd.h ../common/ps2fw.h $(ROOT)/firmware/common/ps2nt.h $(wildcard $(ROOT)/ntsdk/inc/*.h)
# no callee-saved registers: ntlink refuses saves after the prologue (tools/ntpe/README.md)
FIXED := $(foreach r,s0 s1 s2 s3 s4 s5 s6 s7 fp,--cflag -ffixed-$(r))

all: $(B)/ps2kbd.sys

$(B)/ps2kbd.sys: $(SRC) $(HDR) Makefile
	@mkdir -p $(B)
	$(NTCC) -o $@ --entry DriverEntry  --map $(B)/ps2kbd.map --keep $(B)/obj $(FIXED) $(SRC)

clean:
	rm -rf $(B)

.PHONY: all clean
