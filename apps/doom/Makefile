# DOOM (doomgeneric) for Windows NT 4.0 MIPS, built with tools/ntpe (gcc + ntlink).
#   make            build/doom.exe
#   make scan       instruction census of doom.exe (FPU, 64-bit, trapped ops)
#   make zip        build/doom.zip (doom.exe, doom1.wad from wad/, README.TXT)
ROOT = ../..
NTCC = $(ROOT)/tools/ntpe/ntcc
OUT = build
SRC = $(filter-out src/i_video.c,$(wildcard src/*.c)) win32/doomnt.c win32/doomsnd.c ../common/ntsnd.c
OBJ = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
CFLAGS = -D__NTMIPS__ -DNORMALUNIX -I src --cflag -w
vpath %.c src win32 ../common

all: $(OUT)/doom.exe

$(ROOT)/ntsdk/lib/libntu.a:
	$(MAKE) -C $(ROOT)/ntsdk lib/libntu.a

$(OUT)/%.o: %.c src/*.h $(ROOT)/ntsdk/uinc/*.h $(ROOT)/apps/common/*.h
	@mkdir -p $(OUT)
	$(NTCC) --subsystem windows -c -o $@ $(CFLAGS) $<

$(OUT)/doom.exe: $(OBJ) $(ROOT)/ntsdk/lib/libntu.a
	$(NTCC) --subsystem windows --stack 0x200000 -o $@ --map $(OUT)/doom.map $(OBJ)

scan: $(OUT)/doom.exe
	python3 $(ROOT)/tools/ntpe/inscan.py $(OUT)/doom.exe --map $(OUT)/doom.map --calls

wad/doom1.wad:
	@echo "put the shareware doom1.wad (4196020 bytes, md5 f0cefca49926d00903cf57551d901abe) in wad/"; exit 1

zip: $(OUT)/doom.exe wad/doom1.wad README.TXT
	rm -rf $(OUT)/zip $(OUT)/doom.zip
	mkdir -p $(OUT)/zip
	cp $(OUT)/doom.exe wad/doom1.wad $(OUT)/zip/
	sed 's/$$/\r/' README.TXT > $(OUT)/zip/README.TXT
	cd $(OUT)/zip && python3 -c 'import zipfile, sys; z = zipfile.ZipFile("../doom.zip", "w", zipfile.ZIP_DEFLATED); [z.write(f) for f in sys.argv[1:]]; z.close()' doom.exe doom1.wad README.TXT

clean:
	rm -rf $(OUT)

.PHONY: all scan zip clean
