# vxd/Makefile - nv50core.vxd with Open Watcom (wcc386, wlink), driven by GNU
# make on the Linux host. `make win98` at the top calls this.
#
# Compiler flags: the VxD flags tools/gen/watcom_check.py proves the
# portable core compiles with (docs/toolchain.md). Link: wlink's win_vxd
# dynamic format, every segment preloaded and non-discardable, the DDB as
# ordinal 1, only clib3s's 64-bit helpers from the C library; then
# tools/gen/w9xfix.py vxd (object flags and bases, what fixlink -vxd32 did
# for vmdisp9x).
WATCOM ?= /opt/watcom
ROOT   := ..
OUT    ?= $(ROOT)/build/win98/vxd
PYTHON ?= python3

WENV   := WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h
CFLAGS := -q -wx -we -wcd=303 -fr -s -zl -zls -mf -fpi87 -ei -6s -fp6 -oeatxhn -d0 -zastd=c99 -bt=vxd
INC    := -I$(ROOT)/core/include -I$(ROOT)/core -I$(ROOT)/pushbuf -I.

CORE   := bar board bo clk comptag fence fifo gr grctx grctx_nv50 instmem intr logring mmu mode_vbe owner screen settings shadowfb therm vram
# core/bios (VBIOS tables and init-script interpreter, M0) and core/disp
BIOS   := tables init devinit
DISP   := i2c disp evo mode edid native curs
# main.obj first: the DDB is the first thing in the data object
OBJS   := $(OUT)/main.obj $(OUT)/ioctl.obj $(OUT)/log.obj $(OUT)/dostrace.obj $(OUT)/shadow.obj $(OUT)/minivdd.obj $(OUT)/process.obj $(OUT)/registry.obj $(OUT)/vmm9x.obj $(OUT)/win9x_vxd.obj \
          $(addprefix $(OUT)/core_,$(addsuffix .obj,$(CORE))) \
          $(addprefix $(OUT)/bios_,$(addsuffix .obj,$(BIOS))) \
          $(addprefix $(OUT)/disp_,$(addsuffix .obj,$(DISP)))
HDRS   := vmm9x.h vxd.h vxdlog.h $(wildcard $(ROOT)/core/include/nv50core/*.h) $(ROOT)/core/os/os.h \
          $(wildcard $(ROOT)/core/hw/*.h) $(wildcard $(ROOT)/core/*.h) \
          $(wildcard $(ROOT)/core/bios/*.h) $(wildcard $(ROOT)/core/disp/*.h)

all: $(OUT)/nv50core.vxd

$(OUT)/%.obj: %.c $(HDRS)
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/win9x_vxd.obj: $(ROOT)/core/os/win9x_vxd.c $(HDRS)
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/core_%.obj: $(ROOT)/core/%.c $(HDRS)
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/bios_%.obj: $(ROOT)/core/bios/%.c $(HDRS)
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<
$(OUT)/disp_%.obj: $(ROOT)/core/disp/%.c $(HDRS)
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<

$(OUT)/nv50core.lnk: Makefile
	@mkdir -p $(OUT)
	@{ echo "system win_vxd dynamic"; \
	   echo "option nodefaultlibs, quiet, map=$(OUT)/nv50core.map"; \
	   echo "name $(OUT)/nv50core.vxd"; \
	   for o in $(OBJS); do echo "file $$o"; done; \
	   echo "library $(WATCOM)/lib386/nt/clib3s.lib"; \
	   for s in _TEXT _DATA CONST CONST2 _BSS; do echo "segment '$$s' PRELOAD NONDISCARDABLE"; done; \
	   echo "export NV50CORE_DDB.1"; } > $@

$(OUT)/nv50core.vxd: $(OBJS) $(OUT)/nv50core.lnk $(ROOT)/tools/gen/w9xfix.py
	$(WENV) wlink @$(OUT)/nv50core.lnk
	$(PYTHON) -I $(ROOT)/tools/gen/w9xfix.py vxd $@

clean:
	rm -rf $(OUT)

.PHONY: all clean
