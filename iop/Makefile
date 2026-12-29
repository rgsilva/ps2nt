# IOP side: modules for the bridge. See README.md.
#   make                  nttty, usbd (patched), nthid, ntbridge, ntnet
#   make check            text-mode setup, driver pages by hand on the USB keyboard, to the partition screen
#   make check-mass       the same from a pendrive image, automatic driver pages
#   make check-mass-diag  ps2arc-diag.elf from a pendrive image: read and write speed, keys while busy
#   make check-install    full installation, installed system, network (about 1 hour; tools/check-install.sh)
ROOT := $(abspath ..)
DIRS := nttty usbd-ps2nt nthid ntbridge ntnet

all:
	for d in $(DIRS); do $(MAKE) -C $$d || exit 1; done

check:
	$(MAKE) -C $(ROOT) build
	tools/check.sh

check-mass:
	$(MAKE) -C $(ROOT) build
	tools/check.sh mass

check-mass-diag:
	$(MAKE) -C $(ROOT) build
	$(MAKE) -C $(ROOT)/firmware diag
	tools/check.sh diag

check-install:
	$(MAKE) -C $(ROOT) build
	tools/check-install.sh

clean:
	for d in $(DIRS); do $(MAKE) -C $$d clean; done
	rm -rf build

.PHONY: all check check-mass check-mass-diag check-install clean
