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
WATCOM ?= /opt/watcom

# The test tools' result lines go where the driver's go (common/tlog.h:
# port 0xE9 in the VM, nv50core.vxd's log ring on a PC; api.h "log").
TLOG = common/tlog.h ../../core/include/nv50core/api.h
TLOG16 = common/tlog16.h ../../core/include/nv50core/api.h

# Every guest tool, so `make win98` rebuilds them when api.h changes (an
# ABI bump left a stale ddtest whose SCANOUT_STATUS the VxD refused,
# 2026-11-02). hellodll and hello-test are toolchain probes, not tools.
all: nvinfo dispprobe ddtest d3dtest d3d8test gammatest gdibench haltest sehtest iniset nvset nvlog xmmtest inputtest glprobe gltest gldemo regpeek wcopy modlist mklnk dfree

# Toolchain probe for the HAL's link recipe; audited by `make mingw-check`.
hellodll: $(OUT)/hellodll.dll
$(OUT)/hellodll.dll: hellodll/hellodll.c hellodll/hellodll.def ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)
	$(CC) $(DLL_CFLAGS) $(DLL_LDFLAGS) hellodll/hellodll.c hellodll/hellodll.def -o $@

# Win98 load test of the DLL recipe (docs/toolchain.md "Load tests on Windows 98 SE"):
# the probe DLL, a variant with a TLS directory without callbacks, one with
# subsystem/OS version 5.0, and a CRT-free loader that writes D:\HELLO.TXT.
# Copy $(OUT)/hello/ to the transfer disk and run HELLO.EXE in the VM.
LOADER_LDFLAGS = -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,console \
                 -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32
hello-test: $(OUT)/hello/hello.exe $(OUT)/hello/hellodll.dll $(OUT)/hello/hellotls.dll $(OUT)/hello/hellosub5.dll
$(OUT)/hello/hello.exe: hello/loader.c
	@mkdir -p $(OUT)/hello
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra hello/loader.c $(LOADER_LDFLAGS) -o $@
$(OUT)/hello/hellodll.dll: $(OUT)/hellodll.dll
	@mkdir -p $(OUT)/hello
	cp $< $@
$(OUT)/hello/hellotls.dll: hellodll/hellodll.c hellodll/hellodll.def
	@mkdir -p $(OUT)/hello
	$(CC) $(DLL_CFLAGS) -DHELLO_TLS $(DLL_LDFLAGS) hellodll/hellodll.c hellodll/hellodll.def -o $@
$(OUT)/hello/hellosub5.dll: hellodll/hellodll.c hellodll/hellodll.def
	@mkdir -p $(OUT)/hello
	$(CC) $(DLL_CFLAGS) $(DLL_LDFLAGS) -Wl,--major-subsystem-version,5,--minor-subsystem-version,0 \
	    -Wl,--major-os-version,5,--minor-os-version,0 hellodll/hellodll.c hellodll/hellodll.def -o $@

# First nv50core.vxd client (vxd/README.md): loads the VxD from its own
# directory, GET_INFO, REG_PEEK, unloads. CRT-free like the hello loader.
nvinfo: $(OUT)/nvinfo/nvinfo.exe
$(OUT)/nvinfo/nvinfo.exe: nvinfo/nvinfo.c ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h \
                          ../../core/board.c ../../core/board.h
	@mkdir -p $(OUT)/nvinfo
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core nvinfo/nvinfo.c ../../core/board.c $(LOADER_LDFLAGS) -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# SSE state across task switches on Win98 (docs/toolchain.md "SSE2"). Built
# without -msse: XMM only inside the asm blocks.
xmmtest: $(OUT)/xmmtest/xmmtest.exe
$(OUT)/xmmtest/xmmtest.exe: xmmtest/xmmtest.c $(TLOG)
	@mkdir -p $(OUT)/xmmtest
	$(CC) -O2 -march=i686 -mno-sse -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    xmmtest/xmmtest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,console \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# What DirectInput sees (the rcagent repository's docs/architecture.md, its input
# VxD rcinput.vxd): a DirectInput keyboard and mouse in exclusive foreground mode, and the window messages, logged
# for N seconds (TLOG and a file). DINPUT.DLL is bound at run time (no
# Win98 SE export list for it); libdinput.a gives only the data formats.
inputtest: $(OUT)/inputtest/inputtest.exe
$(OUT)/inputtest/inputtest.exe: inputtest/inputtest.c $(TLOG)
	@mkdir -p $(OUT)/inputtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    inputtest/inputtest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -ldinput -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# INI key writer for test boots (SYSTEM.INI [display] Outputs, ScalingMode...).
iniset: $(OUT)/iniset/iniset.exe
$(OUT)/iniset/iniset.exe: iniset/iniset.c
	@mkdir -p $(OUT)/iniset
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    iniset/iniset.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,console \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The driver's settings through nv50core.vxd (SETTINGS_GET/SET, api.h API 8;
# docs/history/plans/drivertab-plan.md T0) and nv50.drv's NV50_ESC_SETTINGS
# (T2): what the driver tab's Apply does.
nvset: $(OUT)/nvset/nvset.exe
$(OUT)/nvset/nvset.exe: nvset/nvset.c $(TLOG) ../../core/settings.c ../../core/settings.h ../../core/include/nv50core/api.h \
                        ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/nvset
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core nvset/nvset.c ../../core/settings.c $(LOADER_LDFLAGS) -lgdi32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The VxD's log ring into a file (api.h "log", LOG_READ): the driver's log
# on a PC without QEMU's debugcon (INSTALL.md).
wcopy: $(OUT)/wcopy/wcopy.exe
$(OUT)/wcopy/wcopy.exe: wcopy/wcopy.c
	@mkdir -p $(OUT)/wcopy
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    wcopy/wcopy.c $(LOADER_LDFLAGS) -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Shortcuts (.LNK) through the shell's IShellLink, for setting up a PC's
# Start menu from the host; ole32 for COM (its list from the test PC's OLE32.DLL).
mklnk: $(OUT)/mklnk/mklnk.exe
$(OUT)/mklnk/mklnk.exe: mklnk/mklnk.c
	@mkdir -p $(OUT)/mklnk
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    mklnk/mklnk.c $(LOADER_LDFLAGS) -lole32 -luuid -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Free space of a drive, without a DOS box.
dfree: $(OUT)/dfree/dfree.exe
$(OUT)/dfree/dfree.exe: dfree/dfree.c
	@mkdir -p $(OUT)/dfree
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    dfree/dfree.c $(LOADER_LDFLAGS) -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

regpeek: $(OUT)/regpeek/regpeek.exe
$(OUT)/regpeek/regpeek.exe: regpeek/regpeek.c ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/regpeek
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include regpeek/regpeek.c $(LOADER_LDFLAGS) -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The modules of running processes (Toolhelp32) beside a profile
# (tools/vm/eipsample.py): GUI subsystem without a window, so a game in
# full screen keeps the focus.
modlist: $(OUT)/modlist/modlist.exe
$(OUT)/modlist/modlist.exe: modlist/modlist.c $(TLOG)
	@mkdir -p $(OUT)/modlist
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include modlist/modlist.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

nvlog: $(OUT)/nvlog/nvlog.exe
$(OUT)/nvlog/nvlog.exe: nvlog/nvlog.c ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h ../../core/include/nv50core/version.h
	@mkdir -p $(OUT)/nvlog
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include nvlog/nvlog.c $(LOADER_LDFLAGS) -ladvapi32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 3 H3 research: the display start register and vertical blank; output where the driver logs (TLOG).
dispprobe: $(OUT)/dispprobe/dispprobe.exe
$(OUT)/dispprobe/dispprobe.exe: dispprobe/dispprobe.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/dispprobe
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    dispprobe/dispprobe.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 3 (hal32/design.md sections 5-8): DirectDraw through nv50hal.dll;
# results where the driver logs (TLOG).
d3dtest: $(OUT)/d3dtest/d3dtest.exe
$(OUT)/d3dtest/d3dtest.exe: d3dtest/d3dtest.c $(TLOG) ../../core/include/nv50core/api.h ../../core/msaa.c ../../core/msaa.h
	@mkdir -p $(OUT)/d3dtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core d3dtest/d3dtest.c ../../core/msaa.c \
	    -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 5 D7: the DX8 path (DX8 HAL device), results where the driver logs (TLOG).
# Phase 6: its vertex and pixel shader scenes take their tokens from
# shaders.h, assembled at build time from d3d8test/shaders.asm by the test
# assembler tools/gen/d3dasm.c built for the host (no d3dx8 on Win98).
HOSTCC ?= cc
$(OUT)/d3dasm: ../gen/d3dasm.c ../gen/d3dasm.h ../../shader/frontend/d3dtok.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)
	$(HOSTCC) -O1 -std=c99 -Wall -Wextra -D_GNU_SOURCE -DNV50_HOST_LINUX=1 -DD3DASM_MAIN \
	    -I../../core/include -I../../shader ../gen/d3dasm.c -o $@
$(OUT)/d3d8test/shaders.h: d3d8test/shaders.asm $(OUT)/d3dasm
	@mkdir -p $(OUT)/d3d8test
	$(OUT)/d3dasm -h tools/win98/d3d8test/shaders.asm < d3d8test/shaders.asm > $@.tmp && mv $@.tmp $@
# T3: "d3d8test present" (also at the end of the full run) talks to
# nv50core.vxd for the settings and the line counter (api.h).
d3d8test: $(OUT)/d3d8test/d3d8test.exe
$(OUT)/d3d8test/d3d8test.exe: d3d8test/d3d8test.c $(TLOG) $(OUT)/d3d8test/shaders.h ../../core/include/nv50core/api.h \
                              ../../core/msaa.c ../../core/msaa.h
	@mkdir -p $(OUT)/d3d8test
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I$(OUT)/d3d8test -I../../core/include -I../../core d3d8test/d3d8test.c ../../core/msaa.c \
	    -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

ddtest: $(OUT)/ddtest/ddtest.exe
$(OUT)/ddtest/ddtest.exe: ddtest/ddtest.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/ddtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include ddtest/ddtest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lddraw -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The HAL from several processes at once: the HAL lock (stabilisation item
# 11, docs/history/plans/hal-lock-plan.md section 8); results where the driver logs
# (TLOG). advapi32: `haltest set` and LockTest write the HAL's registry
# switches.
haltest: $(OUT)/haltest/haltest.exe
$(OUT)/haltest/haltest.exe: haltest/haltest.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/haltest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include haltest/haltest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -ladvapi32 -lddraw -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The HAL's structured-exception frame (hal32/seh.h, stabilisation item 12,
# docs/history/plans/seh-plan.md step 0) in an ordinary process: faults caught
# and answered, registers and fs:[0] afterwards, RtlUnwind or the CONTEXT
# variant (`sehtest ctx`); results where the driver logs (TLOG).
sehtest: $(OUT)/sehtest/sehtest.exe
$(OUT)/sehtest/sehtest.exe: sehtest/sehtest.c ../../hal32/seh.h ../../core/include/nv50core/types.h $(TLOG)
	@mkdir -p $(OUT)/sehtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../hal32 sehtest/sehtest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 \
	    -Wl,--subsystem,windows -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The gamma ramp through GDI, DirectDraw and Direct3D 8, checked against
# nv50core.vxd's GAMMA_GET/GAMMA_LUT (hal32/design.md "9. Gamma"); results
# where the driver logs (TLOG).
gammatest: $(OUT)/gammatest/gammatest.exe
$(OUT)/gammatest/gammatest.exe: gammatest/gammatest.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/gammatest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include gammatest/gammatest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lddraw -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The GDI measurement (drv16/design.md section 3): GDI operations timed with nv50.drv's GPU
# drawing on and off (escape NV50_ESC_ACCEL); results where the driver logs (TLOG).
gdibench: $(OUT)/gdibench/gdibench.exe
$(OUT)/gdibench/gdibench.exe: gdibench/gdibench.c $(TLOG)
	@mkdir -p $(OUT)/gdibench
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    gdibench/gdibench.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lmsvcrt -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 8 G0 (docs/history/plans/opengl-plan.md section 8): what Windows 98's
# OPENGL32.DLL and GDI offer an ICD, read-only; results where the driver logs
# (TLOG) and in C:\GLPROBE.TXT. OPENGL32.DLL and GetRandomRgn are bound at
# run time (no Win98 SE export list for OPENGL32; its absence is an answer).
glprobe: $(OUT)/glprobe/glprobe.exe
$(OUT)/glprobe/glprobe.exe: glprobe/glprobe.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/glprobe
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    glprobe/glprobe.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 8 G2 (docs/history/plans/opengl-plan.md section 6): the conformance
# scenes of gl/tests/scenes.c through GDI and the system's OPENGL32.DLL (bound
# at run time, as the games bind it), the pixel formats and a first swap;
# results where the driver logs (TLOG). SSE2 like gl-gpu's host build, so
# the scenes' model computes what it computes there; hal32/crt.c for the
# memset and memcpy GCC emits.
# The scenes are scenes.c and the packages' scenes_*.c (docs/history/plans/gl11-plan.md 3.4), with
# dxtref.c, the tests' S3TC reference decoder (docs/history/plans/s3tc-plan.md 3.8).
GLTEST_SCENES = $(wildcard ../../gl/tests/scenes*.c) ../../gl/tests/dxtref.c
GLTEST_DEPS = gltest/gltest.c $(GLTEST_SCENES) $(wildcard ../../gl/tests/scenes*.h) ../../gl/tests/dxtref.h ../../gl/glapi.h ../../gl/gen/gl_entries.h \
              ../../hal32/crt.c ../../core/msaa.c ../../core/msaa.h
gltest: $(OUT)/gltest/gltest.exe
$(OUT)/gltest/gltest.exe: $(GLTEST_DEPS) $(TLOG)
	@mkdir -p $(OUT)/gltest
	$(CC) -O2 -march=pentium4 -msse2 -mfpmath=sse -mtune=generic -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -D__USE_MINGW_ANSI_STDIO=0 -I../../core/include -I../../core -I../../gl -I../../gl/tests \
	    gltest/gltest.c $(GLTEST_SCENES) ../../core/msaa.c ../../hal32/crt.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 \
	    -Wl,--subsystem,windows -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 8 G6/G7: a small visible GL program doing what a game does with
# its window and the display (a window or full screen at a mode, a swap
# interval, a gamma ramp), checking its own picture on the screen.
gldemo: $(OUT)/gldemo/gldemo.exe
$(OUT)/gldemo/gldemo.exe: gldemo/gldemo.c ../../gl/glapi.h ../../gl/gen/gl_entries.h ../../hal32/crt.c $(TLOG)
	@mkdir -p $(OUT)/gldemo
	$(CC) -O2 -march=pentium4 -msse2 -mfpmath=sse -mtune=generic -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -D__USE_MINGW_ANSI_STDIO=0 -I../../core/include -I../../gl \
	    gldemo/gldemo.c ../../hal32/crt.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 \
	    -Wl,--subsystem,windows -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# drv16/vbe.c from a Win16 app: VBE mode list and the VBE/DDC EDID read
# (4F15h, VBE_DDC) through DPMI, sets no mode.
vbetest: $(OUT)/vbetest/vbetest.exe
$(OUT)/vbetest/vbetest.exe: vbetest/vbetest.c $(TLOG16) ../../drv16/vbe.c ../../drv16/vbe.h
	@mkdir -p $(OUT)/vbetest
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win \
	    wcl -q -bt=windows -l=windows -3 -DVBE_DDC -I../../drv16 -I../../core/include -fo=$(OUT)/vbetest/ -fe=$@ vbetest/vbetest.c ../../drv16/vbe.c
	python3 -I ../gen/check_ne.py check $@

clean:
	rm -f *.exe $(OUT)/hellodll.dll $(OUT)/d3dasm
	rm -rf $(OUT)/hello $(OUT)/nvinfo $(OUT)/vbetest $(OUT)/gdibench $(OUT)/ddtest $(OUT)/d3dtest $(OUT)/d3d8test $(OUT)/gammatest $(OUT)/haltest $(OUT)/sehtest $(OUT)/dispprobe $(OUT)/iniset $(OUT)/nvset $(OUT)/nvlog $(OUT)/xmmtest $(OUT)/inputtest $(OUT)/glprobe $(OUT)/gltest $(OUT)/gldemo $(OUT)/regpeek $(OUT)/wcopy $(OUT)/modlist

.PHONY: all hellodll hello-test iniset nvset nvlog xmmtest inputtest nvinfo vbetest gdibench ddtest d3dtest d3d8test gammatest haltest sehtest dispprobe glprobe gltest gldemo regpeek wcopy modlist clean
