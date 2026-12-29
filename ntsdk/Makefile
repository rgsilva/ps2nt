# Builds the runtime library and the samples with tools/ntpe/ntcc.
NTCC = ../tools/ntpe/ntcc
AR = mipsel-linux-gnu-ar
OUT = build

all: lib/libntrt.a $(OUT)/hal.dll $(OUT)/null.sys lib/libntu.a lib/libntuf.a $(OUT)/hello.exe $(OUT)/msgbox.exe

# user-mode runtime: process entry, 64-bit integer and soft-float helpers, C library extras
SF = ../emu/softfloat
URT = urt/crt0con.c urt/crt0win.c urt/int64.c urt/softfp.c urt/libc.c
URT_SF = $(wildcard $(SF)/*.c) $(SF)/mips/s_mipsnan.c
UOBJ = $(patsubst urt/%.c,$(OUT)/urt/%.o,$(URT)) $(patsubst %.c,$(OUT)/urt/sf/%.o,$(notdir $(URT_SF)))

$(OUT)/urt/%.o: urt/%.c uinc/*.h
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console -c -o $@ -I $(SF) -I $(SF)/mips $<

$(OUT)/urt/sf/%.o: $(SF)/%.c
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console -c -o $@ -I $(SF) -I $(SF)/mips --cflag -w $<

$(OUT)/urt/sf/s_mipsnan.o: $(SF)/mips/s_mipsnan.c
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console -c -o $@ -I $(SF) -I $(SF)/mips --cflag -w $<

$(OUT)/urt/setjmp.o: urt/setjmp.S
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console -c -o $@ $<

lib/libntu.a: $(UOBJ) $(OUT)/urt/setjmp.o
	rm -f $@
	$(AR) rcs $@ $(UOBJ) $(OUT)/urt/setjmp.o

# the same runtime for --float single (FP-register ABI for float), plus float math
UFOBJ = $(subst $(OUT)/urt/,$(OUT)/urtf/,$(UOBJ)) $(OUT)/urtf/mathf.o $(OUT)/urtf/setjmp.o

$(OUT)/urtf/%.o: urt/%.c uinc/*.h
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console --float single -c -o $@ -I $(SF) -I $(SF)/mips $<

$(OUT)/urtf/sf/%.o: $(SF)/%.c
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console --float single -c -o $@ -I $(SF) -I $(SF)/mips --cflag -w $<

$(OUT)/urtf/sf/s_mipsnan.o: $(SF)/mips/s_mipsnan.c
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console --float single -c -o $@ -I $(SF) -I $(SF)/mips --cflag -w $<

$(OUT)/urtf/setjmp.o: urt/setjmp.S
	@mkdir -p $(dir $@)
	$(NTCC) --subsystem console --float single -c -o $@ $<

lib/libntuf.a: $(UFOBJ)
	rm -f $@
	$(AR) rcs $@ $(UFOBJ)

$(OUT)/hello.exe: samples/hello/hello.c lib/libntu.a uinc/*.h
	$(NTCC) --subsystem console -o $@ --map $(OUT)/hello.map samples/hello/hello.c

$(OUT)/msgbox.exe: samples/msgbox/msgbox.c lib/libntu.a uinc/*.h
	$(NTCC) --subsystem windows -o $@ --map $(OUT)/msgbox.map samples/msgbox/msgbox.c

lib/libntrt.a: rt/ntrt.S
	mkdir -p $(OUT)
	$(NTCC) -c -o $(OUT)/ntrt.o rt/ntrt.S
	rm -f $@
	$(AR) rcs $@ $(OUT)/ntrt.o

$(OUT)/hal.dll: samples/hal/hal.c samples/hal/halasm.S samples/hal/hal.def lib/libntrt.a inc/*.h
	$(NTCC) --dll -o $@ --def samples/hal/hal.def --entry HalInitSystem --map $(OUT)/hal.map \
		--keep $(OUT)/hal.obj samples/hal/hal.c samples/hal/halasm.S

$(OUT)/null.sys: samples/null/null.c lib/libntrt.a inc/*.h
	$(NTCC) -o $@ --entry DriverEntry --map $(OUT)/null.map --keep $(OUT)/null.obj \
		samples/null/null.c

clean:
	rm -rf $(OUT) lib/libntrt.a lib/libntu.a lib/libntuf.a

.PHONY: all clean urttest

# host test of urt/int64.c and urt/softfp.c against the host's arithmetic
urttest:
	@mkdir -p $(OUT)
	gcc -O2 -w -I$(SF) -I$(SF)/mips -o $(OUT)/urthost tests/urthost.c $(wildcard $(SF)/*.c) $(SF)/mips/s_mipsnan.c -lm
	$(OUT)/urthost

.PHONY: urttest

# host test of urt/mathf.c (float math of libntuf.a) against the host's double libm
mathftest:
	@mkdir -p $(OUT)
	gcc -O1 -ffp-contract=off -o $(OUT)/mathfhost tests/mathfhost.c -lm
	$(OUT)/mathfhost

.PHONY: mathftest
