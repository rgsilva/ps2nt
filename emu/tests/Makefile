# Host tests for r59emu (x86-64 Linux, gcc).
#   make            build and run all host tests, build and run the PS2 vector generator (no output kept)
#   make genvec     build the PS2 vector generator (used by probes/r59emu)
EMU := ..
SF := $(EMU)/softfloat
CC := gcc
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -fno-stack-protector -I$(EMU) -I$(SF) -I$(SF)/mips
TFLAGS := $(CFLAGS) -frounding-math -fsignaling-nans -ffp-contract=off -fno-builtin -msse2
CORE := $(EMU)/r59emu.c $(EMU)/r59fpu.c $(wildcard $(SF)/*.c) $(SF)/mips/s_mipsnan.c
HDRS := $(EMU)/r59emu.h $(EMU)/r59int.h harness.h

all: run

r59test: main.c harness.c t_int.c t_branch.c t_mem.c t_stats.c t_special.c t_fpu.c $(CORE) $(HDRS)
	$(CC) $(CFLAGS) -c $(CORE)
	$(CC) $(TFLAGS) -o $@ main.c harness.c t_int.c t_branch.c t_mem.c t_stats.c t_special.c t_fpu.c *.o -lm
	rm -f *.o

genvec: genvec.c harness.c $(CORE) $(HDRS)
	$(CC) $(CFLAGS) -o $@ genvec.c harness.c $(CORE)

run: r59test genvec
	./r59test
	./genvec /dev/null /dev/null

clean:
	rm -f r59test genvec *.o

.PHONY: all run clean
