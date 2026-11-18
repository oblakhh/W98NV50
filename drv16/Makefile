# drv16/Makefile - nv50.drv with Open Watcom 16-bit (wcc, wasm, wlink, wrc),
# driven by GNU make on the Linux host; `make win98` at the top calls it.
#
# Recipe from vmdisp9x's makefile (docs/toolchain.md): small model with
# SS != DS (-zu), `system windows dll initglobal`, entry DriverInit_, the DDI
# exports at their ordinals, DIB engine imports from ddi16/dibeng.lbc;
# then the resources (wrc), the expected Windows version 4.0
# (tools/gen/w9xfix.py expver, fixlink -40 in vmdisp9x) and the NE audit
# (tools/gen/check_ne.py, the dangling-fixup trap in docs/toolchain.md).
WATCOM ?= /opt/watcom
ROOT   := ..
OUT    ?= $(ROOT)/build/win98/drv16
PYTHON ?= python3
DEBUG  ?= 1

WENV   := WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win
CFLAGS := -q -wx -we -wcd=303 -fr -s -zu -zls -6 -fp6 -zW -bt=windows -ms
INC    := -I. -Iddi16 -I$(ROOT)/core/include -I$(ROOT)/core -I$(ROOT)/pushbuf -I$(ROOT)/hal32 -I$(ROOT)/hal32/ddi
ifeq ($(DEBUG),1)
CFLAGS += -DDBGPRINT
endif

SRCS   := init enable modes palette control dibcall scrsw vbe nvvxd accel dd hwcur pb pb_nv50
ifeq ($(DEBUG),1)
SRCS   += dbgprint
endif
ASMS   := dibthunk sswhook
OBJS   := $(addprefix $(OUT)/,$(addsuffix .obj,$(SRCS) $(ASMS)))
RES    := config colortab fonts fonts120

all: $(OUT)/nv50.drv

$(OUT)/%.obj: %.c $(wildcard *.h ddi16/*.h) $(ROOT)/core/include/nv50core/api.h $(ROOT)/core/include/nv50core/version.h
	@mkdir -p $(OUT)
	$(WENV) wcc $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/%.obj: $(ROOT)/pushbuf/%.c $(ROOT)/pushbuf/pb.h $(ROOT)/pushbuf/pb_nv50.h
	@mkdir -p $(OUT)
	$(WENV) wcc $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/%.obj: %.asm
	@mkdir -p $(OUT)
	$(WENV) wasm -q -fo=$@ $<
$(OUT)/res/%.bin: res/%.c
	@mkdir -p $(OUT)/res
	$(WENV) wcc -q -bt=windows -fo=$(OUT)/res/$*.obj $(INC) $<
	$(WENV) wlink op quiet disable 1014, 1023 name $@ sys dos output raw file $(OUT)/res/$*.obj

$(OUT)/dibeng.lib: ddi16/dibeng.lbc
	@mkdir -p $(OUT)
	$(WENV) wlib -b -q -n -fo -ii @$< $@

$(OUT)/nv50.res: res/nv50.rc res/display.rcv version.h $(ROOT)/core/include/nv50core/version.h \
                 $(addprefix $(OUT)/res/,$(addsuffix .bin,$(RES)))
	$(WENV) wrc -q -r -ad -bt=windows -fo=$@ -I$(OUT)/res -Ires -I$(ROOT)/core/include -I$(WATCOM)/h/win res/nv50.rc

$(OUT)/nv50.lnk: Makefile nv50.def
	@mkdir -p $(OUT)
	@{ echo "system windows dll initglobal"; \
	   for o in $(OBJS); do echo "file $$o"; done; \
	   echo "name $(OUT)/nv50.drv"; \
	   echo "option map=$(OUT)/nv50.map, quiet, start=DriverInit_"; \
	   echo "library $(OUT)/dibeng.lib"; \
	   echo "library clibs.lib"; \
	   echo "option modname=DISPLAY"; \
	   echo "option description 'DISPLAY : 100, 96, 96 : nv50-legacy NV50 display driver (DIB engine minidriver)'"; \
	   echo "option oneautodata"; \
	   echo "segment type data preload fixed"; \
	   echo "segment '_TEXT' preload shared"; \
	   echo "segment '_INIT' preload moveable"; \
	   sed -n 's/^ *\([A-Za-z_][A-Za-z0-9_]*\) *@\([0-9][0-9]*\).*/export \1.\2/p' nv50.def; \
	   echo "import GlobalSmartPageLock KERNEL.230"; } > $@

$(OUT)/nv50.drv: $(OBJS) $(OUT)/nv50.lnk $(OUT)/dibeng.lib $(OUT)/nv50.res $(ROOT)/tools/gen/w9xfix.py $(ROOT)/tools/gen/check_ne.py
	$(WENV) wlink disable 2055 @$(OUT)/nv50.lnk
	$(WENV) wrc -q $(OUT)/nv50.res $@
	$(PYTHON) -I $(ROOT)/tools/gen/w9xfix.py expver $@ 4.0
	$(PYTHON) -I $(ROOT)/tools/gen/check_ne.py check $@ --min-expver 4.0

clean:
	rm -rf $(OUT)

.PHONY: all clean
