# gl32/Makefile - nv50gl.dll, the OpenGL installable client driver (MinGW
# i686; docs/history/plans/opengl-plan.md 4.1).
#
# The HAL's link recipe (hal32/Makefile, docs/toolchain.md "MinGW DLL
# recipe") without what the shared arena asks of the HAL: an ordinary DLL
# that OPENGL32.DLL loads into each application, with private data and
# relocations. No CRT startup, our DllMain as the entry, no C runtime:
# hal32/crt.c (compiled here as it is; the HAL's objects stay what they
# were) gives the shader compiler and GCC their few functions. Imports
# audited against Win98 SE's export lists.
CC      = i686-w64-mingw32-gcc
WINDRES = i686-w64-mingw32-windres
ROOT    = ..
OUT    ?= $(ROOT)/build/win98/gl32
CFLAGS  = -O2 -march=pentium4 -msse2 -mfpmath=sse -mtune=generic -fno-asynchronous-unwind-tables \
          -Wall -Wextra -Wno-unused-parameter -std=gnu99 -fno-strict-aliasing \
          -I$(ROOT)/core/include -I$(ROOT)/core -I$(ROOT)/pushbuf -I$(ROOT)/shader/include -I$(ROOT)/shader \
          -I$(ROOT)/gl -I$(ROOT)/hal32/d3d -I. -D__USE_MINGW_ANSI_STDIO=0
# 0x6A000000: below the system DLLs, above what applications usually load
BASE    = 0x6A000000
LDFLAGS = -shared -nostartfiles -nodefaultlibs -static-libgcc -Wl,-e,_DllMain@12 \
          -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows,--image-base,$(BASE) -s \
          -Wl,-Map,$(OUT)/nv50gl.map
# The map file (not installed) turns the EIP of a FAULT line (nv50gl+off,
# icd.c) into a function: the image is stripped (-s).
LIBS    = -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc

SHADER  = $(filter-out $(ROOT)/shader/ir/print.c,$(wildcard $(ROOT)/shader/ir/*.c)) \
          $(wildcard $(ROOT)/shader/frontend/*.c) $(wildcard $(ROOT)/shader/backend/nv50/*.c)
GL      = $(wildcard $(ROOT)/gl/*.c $(ROOT)/gl/gen/*.c)
SRCS    = icd.c wgl.c vxd.c $(ROOT)/hal32/crt.c $(GL) $(ROOT)/core/msaa.c $(ROOT)/core/board.c $(ROOT)/core/settings.c $(ROOT)/core/profile.c \
          $(ROOT)/pushbuf/pb.c $(ROOT)/pushbuf/pb_nv50.c $(ROOT)/pushbuf/g3d.c $(ROOT)/pushbuf/g3d_tex.c $(ROOT)/pushbuf/g3d_pal.c $(SHADER)
HDRS    = gl32.h $(wildcard $(ROOT)/gl/*.h $(ROOT)/gl/gen/*.h) $(wildcard $(ROOT)/core/include/nv50core/*.h) \
          $(ROOT)/core/msaa.h $(ROOT)/core/board.h $(ROOT)/core/settings.h $(ROOT)/core/profile.h $(ROOT)/hal32/games.h $(wildcard $(ROOT)/shader/include/*.h $(ROOT)/shader/*/*.h $(ROOT)/shader/backend/nv50/*.h) \
          $(wildcard $(ROOT)/pushbuf/*.h) $(wildcard $(ROOT)/hal32/d3d/*.h)

all: $(OUT)/nv50gl.dll

# KERNEL32 ordinal 96, _ConfirmWin16Lock (hal32/k32ord.def): the lock
# census in the exports' log lines
$(OUT)/libk32ord.a: $(ROOT)/hal32/k32ord.def
	@mkdir -p $(OUT)
	i686-w64-mingw32-dlltool --input-def $(ROOT)/hal32/k32ord.def --output-lib $@

# the version resource (hal32/version.rc; the numbers from nv50core/version.h)
$(OUT)/nv50gl.res.o: nv50gl.rc $(ROOT)/hal32/version.rc $(ROOT)/core/include/nv50core/version.h
	@mkdir -p $(OUT)
	$(WINDRES) -O coff -I$(ROOT)/hal32 -I$(ROOT)/core/include nv50gl.rc -o $@

$(OUT)/nv50gl.dll: $(SRCS) $(HDRS) nv50gl.def $(OUT)/libk32ord.a $(OUT)/nv50gl.res.o
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(SRCS) nv50gl.def $(OUT)/nv50gl.res.o $(LDFLAGS) -L$(OUT) -lk32ord $(LIBS) -o $@
	python3 -I $(ROOT)/tools/gen/check_imports.py check $@ --exports $(ROOT)/tools/win98/exports/win98se

clean:
	rm -rf $(OUT)

.PHONY: all clean
