# Quake (quakegeneric, WinQuake software renderer) for Windows NT 4.0 MIPS, built with tools/ntpe.
#   make            build/quake.exe (native R5900 single float: ntcc --float single)
#   make scan       instruction census of quake.exe (trapping FP forms, soft-float call sites)
#   make zip        build/quake.zip (QUAKE.EXE, ID1/PAK0.PAK from id1/, README.TXT, SLICNSE.TXT)
#   make fptest     build/fptest.exe (FP registers across threads, system calls, callbacks)
ROOT = ../..
NTCC = $(ROOT)/tools/ntpe/ntcc
OUT = build
SRC = $(wildcard src/*.c) win32/qnt.c win32/qdiag.c win32/qsnd.c ../common/ntsnd.c
OBJ = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
CFLAGS = --subsystem windows --float single -D__NTMIPS__ -I src --cflag -w
vpath %.c src win32 ../common

all: $(OUT)/quake.exe

$(ROOT)/ntsdk/lib/libntuf.a:
	$(MAKE) -C $(ROOT)/ntsdk lib/libntuf.a

$(OUT)/%.o: %.c src/*.h $(ROOT)/ntsdk/uinc/*.h $(ROOT)/apps/common/*.h
	@mkdir -p $(OUT)
	$(NTCC) -c -o $@ $(CFLAGS) $<

$(OUT)/quake.exe: $(OBJ) $(ROOT)/ntsdk/lib/libntuf.a
	$(NTCC) --subsystem windows --float single --stack 0x400000 --stack-commit 0x200000 -o $@ --map $(OUT)/quake.map $(OBJ)

$(OUT)/fptest.exe: test/fptest.c test/fpasm.S $(ROOT)/ntsdk/lib/libntuf.a
	@mkdir -p $(OUT)
	$(NTCC) --subsystem console --float single -o $@ --map $(OUT)/fptest.map test/fptest.c test/fpasm.S

fptest: $(OUT)/fptest.exe

scan: $(OUT)/quake.exe
	python3 $(ROOT)/tools/ntpe/inscan.py $(OUT)/quake.exe --map $(OUT)/quake.map --calls

id1/pak0.pak:
	@echo "put the shareware pak0.pak (18689235 bytes, md5 5906e5998fc3d896ddaf5e6a62e03abb) in id1/"; exit 1

zip: $(OUT)/quake.exe id1/pak0.pak README.TXT
	rm -rf $(OUT)/zip $(OUT)/quake.zip
	mkdir -p $(OUT)/zip/ID1
	cp $(OUT)/quake.exe $(OUT)/zip/QUAKE.EXE
	cp id1/pak0.pak $(OUT)/zip/ID1/PAK0.PAK
	sed 's/$$/\r/' README.TXT > $(OUT)/zip/README.TXT
	[ -f id1/slicnse.txt ] && cp id1/slicnse.txt $(OUT)/zip/SLICNSE.TXT || true
	cd $(OUT)/zip && python3 -c 'import zipfile, sys, os; z = zipfile.ZipFile("../quake.zip", "w", zipfile.ZIP_DEFLATED); [z.write(f) for f in sys.argv[1:] if os.path.exists(f)]; z.close()' QUAKE.EXE ID1 ID1/PAK0.PAK README.TXT SLICNSE.TXT

clean:
	rm -rf $(OUT)

.PHONY: all scan zip fptest clean
