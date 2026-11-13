# tools/win98/nvinput/Makefile - nvinput.vxd, the test tools' input
# injection VxD (nvinput.c), with vxd/Makefile's recipe: wcc386 with the
# VxD flags, wlink's win_vxd dynamic format, every segment preloaded and
# non-discardable, the DDB as ordinal 1, then tools/gen/w9xfix.py vxd.
# No C library at all (not even clib3s's 64-bit helpers). Checked after
# the link: LE objects fixed, the DDB exported, no library module linked.
# tools/win98/Makefile (`make win98`) calls this.
WATCOM ?= /opt/watcom
ROOT   := ../../..
OUT    ?= $(ROOT)/build/win98/nvinput
PYTHON ?= python3

WENV   := WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h
CFLAGS := -q -wx -we -wcd=303 -fr -s -zl -zls -mf -fpi87 -ei -6s -fp6 -oeatxhn -d0 -zastd=c99 -bt=vxd
INC    := -I$(ROOT)/vxd -I$(ROOT)/core/include -I.

all: $(OUT)/nvinput.vxd

$(OUT)/nvinput.obj: nvinput.c nvinput.h $(ROOT)/vxd/vmm9x.h $(ROOT)/core/include/nv50core/types.h
	@mkdir -p $(OUT)
	$(WENV) wcc386 $(CFLAGS) $(INC) -fo=$@ $<

$(OUT)/nvinput.lnk: Makefile
	@mkdir -p $(OUT)
	@{ echo "system win_vxd dynamic"; \
	   echo "option nodefaultlibs, quiet, map=$(OUT)/nvinput.map"; \
	   echo "name $(OUT)/nvinput.vxd"; \
	   echo "file $(OUT)/nvinput.obj"; \
	   for s in _TEXT _DATA CONST CONST2 _BSS; do echo "segment '$$s' PRELOAD NONDISCARDABLE"; done; \
	   echo "export NVINPUT_DDB.1"; } > $@

$(OUT)/nvinput.vxd: $(OUT)/nvinput.obj $(OUT)/nvinput.lnk $(ROOT)/tools/gen/w9xfix.py
	$(WENV) wlink @$(OUT)/nvinput.lnk
	$(PYTHON) -I $(ROOT)/tools/gen/w9xfix.py vxd $@
	$(PYTHON) -I $(ROOT)/tools/gen/w9xfix.py check-vxd $@
	@grep -Eq '^[^ ]+[ ]+NVINPUT_DDB$$' $(OUT)/nvinput.map || { echo "nvinput.vxd: NVINPUT_DDB missing from the map"; exit 1; }
	@! grep -Eq '\.lib\(' $(OUT)/nvinput.map || { echo "nvinput.vxd: a library module was linked:"; grep -E '\.lib\(' $(OUT)/nvinput.map; exit 1; }

clean:
	rm -rf $(OUT)

.PHONY: all clean
