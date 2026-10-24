CC = i686-w64-mingw32-gcc
CFLAGS = -O2 -march=i686 -mno-sse -mfpmath=387 -static-libgcc -Wall -I../../core/include

# DLL recipe proven in docs/toolchain.md ("MinGW DLL recipe"): no MinGW CRT
# startup (-nostartfiles), so no TLS directory, pseudo-relocation code or
# atexit table; our own DllMain is the entry; msvcrt.dll and kernel32.dll
# are still linked for what the code itself calls; libgcc statically.
DLL_CFLAGS  = -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -std=c99 -Wall -Wextra -I../../core/include
DLL_LDFLAGS = -shared -nostartfiles -static-libgcc -Wl,-e,_DllMain@12 \
              -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows -s
OUT ?= ../../build/win98

all:
	@echo "tools/win98: nothing to build yet (phase 2)"

# Toolchain probe for the HAL's link recipe; audited by `make mingw-check`.
hellodll: $(OUT)/hellodll.dll
$(OUT)/hellodll.dll: hellodll/hellodll.c hellodll/hellodll.def ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)
	$(CC) $(DLL_CFLAGS) $(DLL_LDFLAGS) hellodll/hellodll.c hellodll/hellodll.def -o $@

clean:
	rm -f *.exe $(OUT)/hellodll.dll

.PHONY: all hellodll clean
