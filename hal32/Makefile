# hal32/Makefile - nv50hal.dll, the DirectDraw/Direct3D HAL (MinGW i686).
#
# Link recipe (docs/toolchain.md "MinGW DLL recipe"): no CRT startup, our
# DllMain as the entry, kernel32/user32 only for what the code calls,
# libgcc statically; image base in the Win9x shared arena and every section
# shared (w9xfix.py shared), so one copy serves all processes, as a
# DirectDraw HAL needs; imports audited against Win98 SE's export lists.
# -nodefaultlibs: the gcc driver otherwise adds -lmsvcrt, and a call GCC
# emits itself (memset for a large zeroing, memcmp) then binds to msvcrt.dll,
# which is per process; check_imports --only-dlls keeps it that way.
CC      = i686-w64-mingw32-gcc
WINDRES = i686-w64-mingw32-windres
ROOT    = ..
OUT    ?= $(ROOT)/build/win98/hal32
CFLAGS  = -O2 -march=pentium4 -msse2 -mfpmath=sse -mtune=generic -fno-asynchronous-unwind-tables \
          -Wall -Wextra -std=gnu99 -fno-strict-aliasing \
          -I$(ROOT)/core/include -I$(ROOT)/core -I$(ROOT)/pushbuf -I$(ROOT)/shader/include -I$(ROOT)/shader -Iddi -I. \
          -D__USE_MINGW_ANSI_STDIO=0
BASE    = 0xB0100000
LDFLAGS = -shared -nostartfiles -nodefaultlibs -static-libgcc -Wl,-e,_DllMain@12 \
          -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows,--image-base,$(BASE) -s \
          -Wl,-Map,$(OUT)/nv50hal.map
# The map file (not installed) turns the EIP of a FAULT line (nv50hal+off,
# guard.c) into a function: the image is stripped (-s).
# advapi32: the PsDebug registry value (d3d/context.c). Like kernel32 and
# user32 it sits in the shared arena on Win98 SE (image base 0xBFE80000),
# so the one import table holds in every process.
LIBS    = -lkernel32 -luser32 -ladvapi32 -lgcc

# the shader compiler (phase 5 D2: fixed-function programs), without the IR
# printer (debug only) and the ISA simulator; crt.c gives it its C library
SHADER  = $(filter-out $(ROOT)/shader/ir/print.c,$(wildcard $(ROOT)/shader/ir/*.c)) \
          $(wildcard $(ROOT)/shader/frontend/*.c) $(wildcard $(ROOT)/shader/backend/nv50/*.c)
SRCS    = nv50hal.c vxd.c guard.c prof.c surface.c blt.c flip.c crt.c $(wildcard d3d/*.c) $(ROOT)/core/settings.c $(ROOT)/core/profile.c $(ROOT)/core/msaa.c \
          $(ROOT)/pushbuf/pb.c $(ROOT)/pushbuf/pb_nv50.c \
          $(ROOT)/pushbuf/g3d.c $(ROOT)/pushbuf/g3d_tex.c $(ROOT)/pushbuf/g3d_pal.c $(SHADER)
HDRS    = $(wildcard $(ROOT)/core/include/nv50core/*.h) $(ROOT)/core/settings.h $(ROOT)/core/profile.h games.h $(ROOT)/core/msaa.h $(wildcard $(ROOT)/shader/include/*.h $(ROOT)/shader/*/*.h $(ROOT)/shader/backend/nv50/*.h) hal.h seh.h lock.h prof.h nv50dd.h $(wildcard d3d/*.h) $(wildcard ddi/*.h) $(ROOT)/pushbuf/pb.h $(ROOT)/pushbuf/pb_nv50.h $(ROOT)/pushbuf/g3d.h $(ROOT)/pushbuf/pcache.h $(ROOT)/pushbuf/g3d_tex.h $(ROOT)/pushbuf/g3d_pal.h

all: $(OUT)/nv50hal.dll

# KERNEL32's nameless exports the HAL calls (k32ord.def: ordinal 96,
# _ConfirmWin16Lock, for LockCensus); the audit sees "KERNEL32.dll #96"
$(OUT)/libk32ord.a: k32ord.def
	@mkdir -p $(OUT)
	i686-w64-mingw32-dlltool --input-def k32ord.def --output-lib $@

# the version resource (version.rc; the numbers from nv50core/version.h)
$(OUT)/nv50hal.res.o: nv50hal.rc version.rc $(ROOT)/core/include/nv50core/version.h
	@mkdir -p $(OUT)
	$(WINDRES) -O coff -I$(ROOT)/core/include nv50hal.rc -o $@

$(OUT)/nv50hal.dll: $(SRCS) $(HDRS) nv50hal.def $(OUT)/libk32ord.a $(OUT)/nv50hal.res.o
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(SRCS) nv50hal.def $(OUT)/nv50hal.res.o $(LDFLAGS) -L$(OUT) -lk32ord $(LIBS) -o $@
	python3 -I $(ROOT)/tools/gen/w9xfix.py shared $@ > /dev/null
	python3 -I $(ROOT)/tools/gen/w9xfix.py check-shared $@
	python3 -I $(ROOT)/tools/gen/check_imports.py check $@ --exports $(ROOT)/tools/win98/exports/win98se \
	        --only-dlls kernel32.dll,user32.dll,advapi32.dll

clean:
	rm -rf $(OUT)

.PHONY: all clean
