# Wolfenstein 3D (Wolf4SDL) for Windows NT 4.0 MIPS, built with tools/ntpe (gcc + ntlink).
#   make            build/wolf3d.exe (integer only: --float soft, no FPU instruction)
#   make scan       instruction census of wolf3d.exe (trapping instructions, soft-float call sites)
#   make zip        build/wolf3d.zip (WOLF3D.EXE, the shareware *.WL1 from data/, README.TXT, licences)
ROOT = ../..
NTCC = $(ROOT)/tools/ntpe/ntcc
OUT = build
SRC = $(filter-out src/id_sd.c,$(wildcard src/*.c)) $(wildcard win32/*.c) ../common/ntsnd.c
OBJ = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
CFLAGS = --subsystem windows -D__NTMIPS__ -D_WIN32 -I win32 -I src --cflag -include --cflag win32/wolfnt.h \
	--cflag -std=gnu99 --cflag -w
DATA = audiohed.wl1 audiot.wl1 gamemaps.wl1 maphead.wl1 vgadict.wl1 vgagraph.wl1 vgahead.wl1 vswap.wl1
vpath %.c src win32 ../common

all: $(OUT)/wolf3d.exe

$(ROOT)/ntsdk/lib/libntu.a:
	$(MAKE) -C $(ROOT)/ntsdk lib/libntu.a

$(OUT)/%.o: %.c src/*.h win32/*.h $(ROOT)/ntsdk/uinc/*.h $(ROOT)/apps/common/*.h
	@mkdir -p $(OUT)
	$(NTCC) -c -o $@ $(CFLAGS) $<

$(OUT)/wolf3d.exe: $(OBJ) $(ROOT)/ntsdk/lib/libntu.a
	$(NTCC) --subsystem windows --stack 0x100000 --stack-commit 0x20000 -o $@ --map $(OUT)/wolf3d.map $(OBJ)

scan: $(OUT)/wolf3d.exe
	python3 $(ROOT)/tools/ntpe/inscan.py $(OUT)/wolf3d.exe --map $(OUT)/wolf3d.map --calls

$(addprefix data/,$(DATA)):
	@echo "put the shareware Wolfenstein 3D v1.4 files (*.wl1, see README.md) in data/"; exit 1

zip: $(OUT)/wolf3d.exe $(addprefix data/,$(DATA)) README.TXT
	rm -rf $(OUT)/zip $(OUT)/wolf3d.zip
	mkdir -p $(OUT)/zip
	cp $(OUT)/wolf3d.exe $(OUT)/zip/WOLF3D.EXE
	for f in $(DATA); do cp data/$$f $(OUT)/zip/$$(echo $$f | tr a-z A-Z); done
	sed 's/$$/\r/' README.TXT > $(OUT)/zip/README.TXT
	sed 's/$$/\r/' src/license-gpl.txt > $(OUT)/zip/COPYING.TXT
	[ -f data/vendor.doc ] && cp data/vendor.doc $(OUT)/zip/VENDOR.DOC || true
	cd $(OUT)/zip && python3 -c 'import zipfile, sys, os; z = zipfile.ZipFile("../wolf3d.zip", "w", zipfile.ZIP_DEFLATED); [z.write(f) for f in sys.argv[1:] if os.path.exists(f)]; z.close()' WOLF3D.EXE $$(echo $(DATA) | tr a-z A-Z) README.TXT COPYING.TXT VENDOR.DOC

# test tree for iop/tools/nt.sh (TREE=build/tree/WOLF3D)
tree: $(OUT)/wolf3d.exe
	mkdir -p $(OUT)/tree/WOLF3D
	cp $(OUT)/wolf3d.exe $(OUT)/tree/WOLF3D/WOLF3D.EXE
	for f in $(DATA); do cp data/$$f $(OUT)/tree/WOLF3D/$$(echo $$f | tr a-z A-Z); done

clean:
	rm -rf $(OUT)

.PHONY: all scan zip tree clean
