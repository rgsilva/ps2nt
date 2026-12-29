# ps2nt: Windows NT 4.0 (MIPS) on the PlayStation 2.
#   make                all: firmware (ps2arc.elf, ps2arc-diag.elf with the IOP modules), HAL, drivers,
#                       setup disk out/ps2nt-oem.img
#   make release        out/release/PS2NT/: the files for the user (no Microsoft file)
#   make test           host tests: emulator core, PE tools, FP tables, USB input, USB hub (no PCSX2)
#   make check          test + the quick runs in the patched PCSX2 (about 30 minutes)
#   make check-install  full installation, installed system, network in PCSX2 (about 1 hour)
#   make clean
# The checks need the user's own Windows NT 4.0 Workstation CD image: NTWKS40A.ISO in this folder, or
# NTCD=/path/to/image. `make -C firmware check` and `make test` do not.
all: build
	$(MAKE) -C firmware diag

build:
	$(MAKE) -C iop
	$(MAKE) -C firmware
	$(MAKE) -C hal
	$(MAKE) -C drivers
	tools/mkoem/mkoem.sh -o out/ps2nt-oem.img

release: build
	tools/release/mkrelease.sh

test:
	$(MAKE) -C emu/tests
	python3 tools/ntpe/tests/run_tests.py
	python3 tools/fpscan/test/test_fpclass.py
	$(MAKE) -C iop/nthid test
	$(MAKE) -C iop/usbd-ps2nt test

cd:
	@python3 tools/ntpatch/kcatalog.py iso

check: cd test all
	$(MAKE) -C firmware check
	$(MAKE) -C hal check
	$(MAKE) -C drivers check
	$(MAKE) -C iop check
	$(MAKE) -C iop check-mass
	$(MAKE) -C iop check-mass-diag

check-install: cd
	$(MAKE) -C iop check-install

clean:
	for d in firmware hal drivers iop; do $(MAKE) -C $$d clean; done
	rm -rf out/ps2nt-oem.img out/release

.PHONY: all build release test cd check check-install clean
