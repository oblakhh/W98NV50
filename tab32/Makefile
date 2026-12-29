# tab32/Makefile - nv50cpl.dll, the driver's pages in Display Properties >
# Settings > Advanced (docs/history/plans/drivertab-plan.md T5), MinGW i686;
# `make win98` at the top calls it.
#
# The recipe the T1 probe (tabprobe, removed 2026-11-14) proved in the VM: a COM server with
# no CRT startup (-nostartfiles) and no C library (-nodefaultlibs, its own
# memset/memcpy), our DllMain as the entry, libgcc statically; the page is
# a windres dialog. An ordinary per-process DLL (not the HAL's shared
# arena), imports from kernel32, user32, gdi32 and advapi32 only, audited against
# Win98 SE's export lists; comctl32, comdlg32 and version.dll are bound at run time (nv50cpl.c).
CC      = i686-w64-mingw32-gcc
WINDRES = i686-w64-mingw32-windres
ROOT    = ..
OUT    ?= $(ROOT)/build/win98/tab32
PYTHON ?= python3
CFLAGS  = -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -std=c99 -Wall -Wextra \
          -I$(ROOT)/core/include -I$(ROOT)/core
LDFLAGS = -shared -nostartfiles -nodefaultlibs -static-libgcc -Wl,-e,_DllMain@12 \
          -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows -s
LIBS    = -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc
HDRS    = nv50cpl.h $(ROOT)/core/include/nv50core/api.h $(ROOT)/core/include/nv50core/types.h $(ROOT)/core/include/nv50core/version.h $(ROOT)/core/board.h $(ROOT)/core/settings.h $(ROOT)/core/profile.h

all: $(OUT)/nv50cpl.dll

$(OUT)/nv50cpl.res.o: nv50cpl.rc nv50cpl.h $(ROOT)/hal32/version.rc $(ROOT)/core/include/nv50core/version.h
	@mkdir -p $(OUT)
	$(WINDRES) -O coff -I$(ROOT)/hal32 -I$(ROOT)/core/include nv50cpl.rc -o $@

$(OUT)/nv50cpl.dll: nv50cpl.c nv50cpl.def $(HDRS) $(OUT)/nv50cpl.res.o $(ROOT)/core/board.c $(ROOT)/core/settings.c $(ROOT)/core/profile.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) nv50cpl.c $(ROOT)/core/board.c $(ROOT)/core/settings.c $(ROOT)/core/profile.c nv50cpl.def $(OUT)/nv50cpl.res.o $(LDFLAGS) $(LIBS) -o $@
	$(PYTHON) -I $(ROOT)/tools/gen/check_imports.py check $@ --exports $(ROOT)/tools/win98/exports/win98se \
	        --only-dlls kernel32.dll,user32.dll,gdi32.dll,advapi32.dll

clean:
	rm -rf $(OUT)

.PHONY: all clean
