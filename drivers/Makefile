# NT drivers for the PS2: ps2disk (SCSI miniport), ps2vid (video miniport), ps2kbd (keyboard and mouse port
# driver), ps2net (NDIS miniport), ps2snd (wave output + mixer). See README.md.
#   make             all drivers
#   make check       text-mode setup in the patched PCSX2 to the partition screen, automatic driver pages
#   make check-stop  bug check screen of the HAL over the frame buffer, block requests that wait
ROOT := $(abspath ..)
DIRS := ps2disk ps2vid ps2kbd ps2net ps2snd

all:
	for d in $(DIRS); do $(MAKE) -C $$d || exit 1; done

check check-stop:
	$(MAKE) -C $(ROOT) build
	tools/$(if $(filter check,$@),check,bugtest).sh

clean:
	for d in $(DIRS); do $(MAKE) -C $$d clean; done

.PHONY: all check check-stop clean
