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
all: nvinfo nvblit dispprobe ddtest d3dtest d3d8test gammatest gdibench pm16test iniset tabprobe nvset nvlog xmmtest nvagent nvinput inputtest

# Toolchain probe for the HAL's link recipe; audited by `make mingw-check`.
hellodll: $(OUT)/hellodll.dll
$(OUT)/hellodll.dll: hellodll/hellodll.c hellodll/hellodll.def ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)
	$(CC) $(DLL_CFLAGS) $(DLL_LDFLAGS) hellodll/hellodll.c hellodll/hellodll.def -o $@

# Win98 load test of the DLL recipe (docs/toolchain.md open questions 1 and 5):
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
$(OUT)/nvinfo/nvinfo.exe: nvinfo/nvinfo.c ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/nvinfo
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include nvinfo/nvinfo.c $(LOADER_LDFLAGS) -o $@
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

# Remote control agent for a bare-metal Win98 PC (tools/remote/README.md):
# GUI subsystem without a window, CRT-free; WSOCK32.DLL is bound at run
# time (no Win98 SE export list for it in exports/ yet), the rest audited.
# The .reg files (Run/RunServices entries) go next to the exe.
nvagent: $(OUT)/nvagent/nvagent.exe $(OUT)/nvagent/nvagent.reg $(OUT)/nvagent/nvagent-remove.reg
$(OUT)/nvagent/nvagent.exe: nvagent/nvagent.c nvinput/nvinput.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/nvagent
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -Invinput \
	    nvagent/nvagent.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se
$(OUT)/nvagent/%.reg: nvagent/%.reg
	@mkdir -p $(OUT)/nvagent
	cp $< $@

# nvagent's input injection VxD (tools/remote/README.md "Input through
# nvinput.vxd"): Open Watcom, vxd/Makefile's recipe, its own Makefile.
nvinput:
	$(MAKE) -C nvinput OUT=$(abspath $(OUT))/nvinput WATCOM=$(WATCOM)

# What DirectInput sees (tools/remote/README.md): a DirectInput keyboard
# and mouse in exclusive foreground mode, and the window messages, logged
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

# Driver tab T1 (docs/plans/drivertab-plan.md): a shell extension DLL registered
# by tabprobe.reg under the three candidate keys at once; it logs (where the driver does, TLOG,
# and C:\TABPROBE.LOG) which one Display Properties > Settings > Advanced
# loads and what Initialize gets. COM server without a CRT (-nodefaultlibs,
# its own memset/memcpy), comctl32 bound at run time; the page is a windres
# dialog. The .reg files go next to the DLL, so package.sh takes all three.
WINDRES ?= i686-w64-mingw32-windres
TAB_LDFLAGS = -shared -nostartfiles -nodefaultlibs -static-libgcc -Wl,-e,_DllMain@12 \
              -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows -s
tabprobe: $(OUT)/tabprobe/tabprobe.dll $(OUT)/tabprobe/tabprobe.reg $(OUT)/tabprobe/tabprobe-remove.reg
$(OUT)/tabprobe/tabprobe.res.o: tabprobe/tabprobe.rc tabprobe/tabprobe.h
	@mkdir -p $(OUT)/tabprobe
	$(WINDRES) -O coff tabprobe/tabprobe.rc -o $@
$(OUT)/tabprobe/tabprobe.dll: tabprobe/tabprobe.c tabprobe/tabprobe.h tabprobe/tabprobe.def $(OUT)/tabprobe/tabprobe.res.o $(TLOG)
	@mkdir -p $(OUT)/tabprobe
	$(CC) $(DLL_CFLAGS) tabprobe/tabprobe.c tabprobe/tabprobe.def $(OUT)/tabprobe/tabprobe.res.o $(TAB_LDFLAGS) \
	    -lkernel32 -luser32 -ladvapi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se
$(OUT)/tabprobe/%.reg: tabprobe/%.reg
	@mkdir -p $(OUT)/tabprobe
	cp $< $@

# The driver's settings through nv50core.vxd (SETTINGS_GET/SET, api.h API 8;
# docs/plans/drivertab-plan.md T0) and nv50.drv's NV50_ESC_SETTINGS (T2): what
# the driver tab's Apply does.
nvset: $(OUT)/nvset/nvset.exe
$(OUT)/nvset/nvset.exe: nvset/nvset.c $(TLOG) ../../core/settings.c ../../core/settings.h ../../core/include/nv50core/api.h \
                        ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/nvset
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core nvset/nvset.c ../../core/settings.c $(LOADER_LDFLAGS) -lgdi32 -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The VxD's log ring into a file (api.h "log", LOG_READ): the driver's log
# on a PC without QEMU's debugcon (install/BAREMETAL.md).
nvlog: $(OUT)/nvlog/nvlog.exe
$(OUT)/nvlog/nvlog.exe: nvlog/nvlog.c ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/nvlog
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include nvlog/nvlog.c $(LOADER_LDFLAGS) -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase-2 milestone test: our fills and a blit on the desktop through
# nv50core.vxd, pushbuffer written in ring 3 (pushbuf/pb.c, pb_nv50.c).
PB_DIR = ../../pushbuf
nvblit: $(OUT)/nvblit/nvblit.exe
$(OUT)/nvblit/nvblit.exe: nvblit/nvblit.c $(PB_DIR)/pb.c $(PB_DIR)/pb_nv50.c $(PB_DIR)/pb.h $(PB_DIR)/pb_nv50.h \
                          ../../core/include/nv50core/api.h
	@mkdir -p $(OUT)/nvblit
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core -I$(PB_DIR) nvblit/nvblit.c $(PB_DIR)/pb.c $(PB_DIR)/pb_nv50.c \
	    $(LOADER_LDFLAGS) -lgdi32 -lmsvcrt -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 3 H3 research: the display start register and vertical blank; output where the driver logs (TLOG).
dispprobe: $(OUT)/dispprobe/dispprobe.exe
$(OUT)/dispprobe/dispprobe.exe: dispprobe/dispprobe.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/dispprobe
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    dispprobe/dispprobe.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# Phase 3 (hal32/README.md): DirectDraw through nv50hal.dll; results where the driver logs (TLOG).
d3dtest: $(OUT)/d3dtest/d3dtest.exe
$(OUT)/d3dtest/d3dtest.exe: d3dtest/d3dtest.c $(TLOG) ../../core/include/nv50core/api.h ../../core/msaa.c ../../core/msaa.h
	@mkdir -p $(OUT)/d3dtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include -I../../core d3dtest/d3dtest.c ../../core/msaa.c \
	    -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgcc -o $@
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
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

ddtest: $(OUT)/ddtest/ddtest.exe
$(OUT)/ddtest/ddtest.exe: ddtest/ddtest.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/ddtest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include ddtest/ddtest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lddraw -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# The gamma ramp through GDI, DirectDraw and Direct3D 8, checked against
# nv50core.vxd's GAMMA_GET/GAMMA_LUT (hal32/README.md "Gamma"); results where the driver logs (TLOG).
gammatest: $(OUT)/gammatest/gammatest.exe
$(OUT)/gammatest/gammatest.exe: gammatest/gammatest.c ../../core/include/nv50core/api.h $(TLOG)
	@mkdir -p $(OUT)/gammatest
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra \
	    -I../../core/include gammatest/gammatest.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lddraw -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# D3 measurement (drv16/README.md): GDI operations timed with nv50.drv's GPU
# drawing on and off (escape NV50_ESC_ACCEL); results where the driver logs (TLOG).
gdibench: $(OUT)/gdibench/gdibench.exe
$(OUT)/gdibench/gdibench.exe: gdibench/gdibench.c $(TLOG)
	@mkdir -p $(OUT)/gdibench
	$(CC) -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables -Wall -Wextra -I../../core/include \
	    gdibench/gdibench.c -nostartfiles -nodefaultlibs -Wl,-e,_start@0 -Wl,--subsystem,windows \
	    -Wl,--disable-dynamicbase,--disable-nxcompat -s -lkernel32 -luser32 -lgdi32 -lmsvcrt -lgcc -o $@
	python3 -I ../gen/check_imports.py check $@ --exports exports/win98se

# D0 test (drv16/README.md): a Win16 caller reaches nv50core.vxd through its
# PM API entry (api.h "16-bit callers"). Run "nvinfo /hold" first.
pm16test: $(OUT)/pm16test/pm16test.exe
$(OUT)/pm16test/pm16test.exe: pm16test/pm16test.c $(TLOG16) ../../core/include/nv50core/api.h ../../core/include/nv50core/types.h
	@mkdir -p $(OUT)/pm16test
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win \
	    wcl -q -bt=windows -l=windows -3 -I../../core/include -fo=$(OUT)/pm16test/pm16test.obj -fe=$@ pm16test/pm16test.c
	python3 -I ../gen/check_ne.py check $@

# drv16/vbe.c from a Win16 app: VBE mode list through DPMI, sets no mode.
vbetest: $(OUT)/vbetest/vbetest.exe
$(OUT)/vbetest/vbetest.exe: vbetest/vbetest.c $(TLOG16) ../../drv16/vbe.c ../../drv16/vbe.h
	@mkdir -p $(OUT)/vbetest
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win \
	    wcl -q -bt=windows -l=windows -3 -I../../drv16 -I../../core/include -fo=$(OUT)/vbetest/ -fe=$@ vbetest/vbetest.c ../../drv16/vbe.c
	python3 -I ../gen/check_ne.py check $@

# Win16 probe: port 0xE9 as nv50.drv's log channel (docs/toolchain.md
# "16-bit driver logging"). Open Watcom; copy E9TEST.EXE to the transfer
# disk and run it in the VM, the line lands in ~/win98/debugcon.log.
e9test: $(OUT)/e9test/e9test.exe
$(OUT)/e9test/e9test.exe: e9test/e9test.c
	@mkdir -p $(OUT)/e9test
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win \
	    wcl -q -bt=windows -l=windows -fo=$(OUT)/e9test/e9test.obj -fe=$@ e9test/e9test.c
	python3 -I ../gen/check_ne.py check $@

clean:
	rm -f *.exe $(OUT)/hellodll.dll $(OUT)/d3dasm
	rm -rf $(OUT)/hello $(OUT)/e9test $(OUT)/nvinfo $(OUT)/nvblit $(OUT)/pm16test $(OUT)/vbetest $(OUT)/gdibench $(OUT)/ddtest $(OUT)/d3dtest $(OUT)/d3d8test $(OUT)/gammatest $(OUT)/dispprobe $(OUT)/iniset $(OUT)/tabprobe $(OUT)/nvset $(OUT)/nvlog $(OUT)/xmmtest $(OUT)/nvagent $(OUT)/nvinput $(OUT)/inputtest

.PHONY: all hellodll hello-test iniset tabprobe nvset nvlog xmmtest nvagent nvinput inputtest nvinfo nvblit pm16test vbetest e9test gdibench ddtest d3dtest d3d8test gammatest dispprobe clean
