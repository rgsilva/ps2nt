# Duke Nukem 3D (Chocolate Duke3D: Build engine + Duke3D game) for Windows NT 4.0 MIPS, built with
# tools/ntpe (gcc + ntlink). Integer only (--float soft).
#   make            build/duke3d.exe
#   make scan       instruction census of duke3d.exe (trapping instructions, soft-float call sites)
#   make zip        build/duke3d.zip (DUKE3D.EXE, DUKE3D.GRP from data/, README.TXT, licences)
#   make tree       build/tree/DUKE3D (for iop/tools/nt.sh)
ROOT = ../..
NTCC = $(ROOT)/tools/ntpe/ntcc
OUT = build
ENGINE = $(wildcard Engine/src/*.c)
GAME = $(filter-out Game/src/dummy_audiolib.c,$(wildcard Game/src/*.c))
SRC = $(ENGINE) $(GAME) $(wildcard win32/*.c) ../common/ntsnd.c
OBJ = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
CFLAGS = --subsystem windows -D__NTMIPS__ -I Engine/src -I Game/src -I win32 --cflag -include --cflag Engine/src/ntmips_compat.h --cflag -std=gnu99 --cflag -w \
	--cflag -fno-strict-overflow --cflag -fcommon --cflag -U__linux__ --cflag -U__unix__ --cflag -Ulinux --cflag -Uunix
vpath %.c Engine/src Game/src win32 ../common

all: $(OUT)/duke3d.exe

$(ROOT)/ntsdk/lib/libntu.a:
	$(MAKE) -C $(ROOT)/ntsdk lib/libntu.a

HDRS = Engine/src/*.h Game/src/*.h win32/*.h $(ROOT)/ntsdk/uinc/*.h $(ROOT)/apps/common/*.h

$(OUT)/%.o: %.c $(HDRS)
	@mkdir -p $(OUT)
	$(NTCC) -c -o $@ $(CFLAGS) $<

# upstream: premap.c crashes at new game when optimized (Chocolate Duke3D builds it with -O0)
$(OUT)/premap.o: Game/src/premap.c $(HDRS)
	@mkdir -p $(OUT)
	$(NTCC) -c -O0 -o $@ $(CFLAGS) --cflag -fomit-frame-pointer $<

$(OUT)/duke3d.exe: $(OBJ) $(ROOT)/ntsdk/lib/libntu.a
	$(NTCC) --subsystem windows --stack 0x200000 --stack-commit 0x40000 -o $@ --map $(OUT)/duke3d.map $(OBJ)

scan: $(OUT)/duke3d.exe
	python3 $(ROOT)/tools/ntpe/inscan.py $(OUT)/duke3d.exe --map $(OUT)/duke3d.map --calls

data/DUKE3D.GRP:
	@echo "put the shareware DUKE3D.GRP v1.3D (11035779 bytes, see README.md) in data/"; exit 1

tree: $(OUT)/duke3d.exe data/DUKE3D.GRP
	mkdir -p $(OUT)/tree/DUKE3D
	cp $(OUT)/duke3d.exe $(OUT)/tree/DUKE3D/DUKE3D.EXE
	cp data/DUKE3D.GRP $(OUT)/tree/DUKE3D/DUKE3D.GRP

zip: $(OUT)/duke3d.exe data/DUKE3D.GRP README.TXT
	mkdir -p $(OUT)/zip
	cp $(OUT)/duke3d.exe $(OUT)/zip/DUKE3D.EXE
	cp data/DUKE3D.GRP $(OUT)/zip/DUKE3D.GRP
	sed 's/$$/\r/' README.TXT > $(OUT)/zip/README.TXT
	sed 's/$$/\r/' COPYING > $(OUT)/zip/COPYING.TXT
	sed 's/$$/\r/' BUILDLIC.TXT > $(OUT)/zip/BUILDLIC.TXT
	[ -f data/LICENSE.TXT ] && cp data/LICENSE.TXT $(OUT)/zip/LICENSE.TXT || true
	cd $(OUT)/zip && python3 -c 'import zipfile, sys, os; z = zipfile.ZipFile("../duke3d.zip", "w", zipfile.ZIP_DEFLATED); [z.write(f) for f in sys.argv[1:] if os.path.exists(f)]; z.close()' DUKE3D.EXE DUKE3D.GRP README.TXT COPYING.TXT BUILDLIC.TXT LICENSE.TXT

# division speed test (test/divbench.c): __divdi3 against nt_div64_32
$(OUT)/divbench.exe: test/divbench.c Engine/src/fixedPoint_math.c Engine/src/*.h
	@mkdir -p $(OUT)
	$(NTCC) --subsystem console -o $@ --map $(OUT)/divbench.map -D__NTMIPS__ -I Engine/src \
		--cflag -include --cflag Engine/src/ntmips_compat.h --cflag -w test/divbench.c Engine/src/fixedPoint_math.c

divbench: $(OUT)/divbench.exe

clean:
	rm -rf $(OUT)

.PHONY: all scan zip tree divbench clean
