# r59emu core for the R5900 (freestanding).
#   make          libr59emu.a (core + SoftFloat), then the checks below
#   make check    no FP / LL / SC / 64-bit mul-div instructions, only hook symbols undefined; stack use
#   make -C tests host tests
export PATH := $(abspath ../tools):$(PATH)
CC := mips64r5900el-ps2-elf-gcc
AR := mips64r5900el-ps2-elf-ar
OBJDUMP := mips64r5900el-ps2-elf-objdump
NM := mips64r5900el-ps2-elf-nm
SF := softfloat
CFLAGS := -O2 -G0 -Wall -msoft-float -ffreestanding -fno-builtin -nostdlib -mno-abicalls -fno-pic \
	-fstack-usage -I. -I$(SF) -I$(SF)/mips
SRC := r59emu.c r59fpu.c $(wildcard $(SF)/*.c) $(SF)/mips/s_mipsnan.c
OBJ := $(patsubst %.c,build/%.o,$(notdir $(SRC)))
vpath %.c . $(SF) $(SF)/mips

all: libr59emu.a check

build/%.o: %.c r59emu.h r59int.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

libr59emu.a: $(OBJ)
	$(AR) rcs $@ $(OBJ)

# Fails if the core uses an FPU, LL/SC or 64-bit multiply/divide instruction, or needs any
# symbol other than its hooks.
FORBID := \s(ll|sc|lld|scd|dmult|dmultu|ddiv|ddivu|mfc1|mtc1|dmfc1|dmtc1|cfc1|ctc1|lwc1|swc1|ldc1|sdc1|bc1[ft]l?|[a-z0-9]+\.[sdwl])\s
check: libr59emu.a
	@$(OBJDUMP) -d libr59emu.a > build/core.dis
	@if grep -E '$(FORBID)' build/core.dis; then echo "check: forbidden instruction in the core"; exit 1; fi
	@$(NM) -u libr59emu.a | grep -v ':' | awk '{print $$2}' | sort -u > build/undef.txt
	@$(NM) --defined-only libr59emu.a | grep -v ':' | awk '{print $$3}' | sort -u > build/def.txt
	@comm -23 build/undef.txt build/def.txt > build/extern.txt
	@if grep -v -E '^r59emu_(fetch|load|store|hw_getfpr|hw_setfpr|hw_getfcsr|hw_setfcsr)$$' build/extern.txt; then \
		echo "check: unexpected external symbol"; exit 1; fi
	@echo "check: ok; externals: $$(tr '\n' ' ' < build/extern.txt)"
	@cat build/*.su | sort -t'	' -k2 -n -r | head -4 | sed 's/^/stack: /'
	@$(NM) -S libr59emu.a | awk 'NF == 4 && $$3 ~ /[TtRrDdBb]/ {s += strtonum("0x" $$2)} END {print "size: " s " bytes"}'

clean:
	rm -f build/*.o build/*.su build/*.txt build/*.dis libr59emu.a

.PHONY: all check clean
