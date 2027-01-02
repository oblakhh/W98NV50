# W98NV50 top-level Makefile
#
#   make            Linux side: libnv50core.a, libshader.a, nv50tool, test binaries
#   make test       unit tests, no hardware needed (includes the two below)
#   make watcom-check  Open Watcom portability and api.h ABI-layout checks
#   make mingw-check   MinGW DLL recipe and Win98 import audit
#   make doc-check  the documents' links and citations (tools/gen/doccheck.py)
#   make gen-gl     the GL entry table (gl/gen/) from its committed input
#   make gen-bios   the nvbios listing of test_bios's synthetic ROM (needs ref/envytools)
#   make hw-test    tests that need the GTS 250 bound to vfio-pci
#   make dxtc-check gl/'s S3TC encoder against Mesa's (needs ref/mesa; DXTC_CORPUS=dir adds images)
#   make win98      drv16 + vxd (Open Watcom), hal32, tab32 and gl32 (MinGW) into install/out/
#   make deploy     copy install/out/ to the VM share (tools/vm/deploy/)
#   make baremetal  win98, then the kit for a real PC in install/out/baremetal/ and a zip (INSTALL.md)
#   make clean

CC      ?= gcc
AR      ?= ar
PYTHON  ?= python3
BUILD   := build

# Flags shared by every Linux object. -std=c99 and the warnings keep the
# portable directories honest about the Open Watcom subset.
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c99 -Wall -Wextra -Wpedantic -Wno-unused-parameter \
           -Wstrict-prototypes -Wmissing-prototypes -Wvla \
           -D_GNU_SOURCE -DNV50_HOST_LINUX=1
INC     := -Icore/include -Icore -Ipushbuf -Ishader/include -Ishader

# ---------------------------------------------------------------- core
CORE_SRC := $(wildcard core/*.c core/bios/*.c core/disp/*.c) core/os/linux_vfio.c
CORE_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(CORE_SRC))
CORE_LIB := $(BUILD)/libnv50core.a

# The core again with NV50_OS_MMIO_FUNCS (core/os/os.h): register access
# through extern functions, for the unit-test fake (core/tests/fake_os.c)
# and the simgpu OS layer (core/os/sim_os.c). No OS layer in this library.
MMIO_OBJ := $(patsubst core/%.c,$(BUILD)/mmio/core/%.o,$(wildcard core/*.c core/bios/*.c core/disp/*.c))
MMIO_LIB := $(BUILD)/libnv50core_mmio.a
FAKE_OS  := $(BUILD)/mmio/core/tests/fake_os.o
# build/libnv50core_sim.a = the same objects + sim_os.o, once tools/simgpu exists
SIM_LIB  := $(if $(wildcard tools/simgpu/simgpu.h),$(BUILD)/libnv50core_sim.a)
SIM_TESTS := $(if $(SIM_LIB),$(patsubst core/tests/sim/%.c,$(BUILD)/core/tests/sim/%,$(wildcard core/tests/sim/test_*.c)))

# ---------------------------------------------------------------- shader
SHADER_SRC := $(wildcard shader/ir/*.c shader/frontend/*.c shader/backend/nv50/*.c shader/interp/*.c)
SHADER_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(SHADER_SRC))
SHADER_LIB := $(BUILD)/libshader.a

# ---------------------------------------------------------------- pushbuf
PB_SRC := $(wildcard pushbuf/*.c)
PB_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(PB_SRC))

# ---------------------------------------------------------------- gl (the OpenGL driver, docs/history/plans/opengl-plan.md 4.1)
# Portable C behind gl/gl_drv.h, GCC here and MinGW in nv50gl.dll; not Open
# Watcom (rule 2 names core/ and shader/). gl/gen/ is generated from its
# committed input by tools/gen/gldispatch.py (rule 4, gen-stale below).
GL_SRC := $(wildcard gl/*.c gl/gen/*.c)
GL_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(GL_SRC))
GL_LIB := $(BUILD)/libgl.a
GL_TESTS := $(patsubst gl/tests/%.c,$(BUILD)/gl/tests/%,$(wildcard gl/tests/test_*.c))
# the scenes: scenes.c and the packages' scenes_*.c (docs/history/plans/gl11-plan.md 3.4), with the
# tests' S3TC reference decoder their models take (dxtref.c, docs/history/plans/s3tc-plan.md 3.8)
GL_SCENES  := $(wildcard gl/tests/scenes*.c) gl/tests/dxtref.c
GL_TEST_SUPPORT := gl/tests/fake.c $(GL_SCENES) core/msaa.c core/board.c
GL_GPU     := $(BUILD)/gl-gpu
# g3d3d.c (the 3D texture storage probe) runs on the shader runner's 3D driver and judges by the fake's layout
GL_GPU_SRC := $(wildcard tools/linux/gl-gpu/*.c) $(GL_SCENES) tools/linux/bringup.c shader/tests/gpu/gpu3d.c gl/tests/fake.c
# the scenes on the host's own OpenGL (Mesa's llvmpipe through EGL): a check of their models
GL_REF     := $(BUILD)/gl-ref
GL_REF_SRC := $(wildcard tools/linux/gl-ref/*.c) $(GL_SCENES) core/msaa.c

# ---------------------------------------------------------------- simgpu (Linux-only device model, tools/simgpu)
SIMGPU_SRC := $(wildcard tools/simgpu/*.c)
SIMGPU_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(SIMGPU_SRC))
SIMGPU_LIB := $(BUILD)/libsimgpu.a
SIMGPU_TESTS := $(patsubst tools/simgpu/tests/%.c,$(BUILD)/tools/simgpu/tests/%,$(wildcard tools/simgpu/tests/test_*.c))

# ---------------------------------------------------------------- tools and tests
NV50TOOL     := $(BUILD)/nv50tool
# the card-information report (tools/cardinfo): its portable code joins nv50tool's sources
CARDINFO_SRC := tools/cardinfo/report.c tools/cardinfo/biosinfo.c tools/cardinfo/pkg.c
NV50TOOL_SRC := $(wildcard tools/linux/*.c) $(CARDINFO_SRC)
SHADER_GPU     := $(BUILD)/shader-gpu
SHADER_GPU_SRC := $(wildcard shader/tests/gpu/*.c) tools/linux/bringup.c tools/gen/d3dasm.c $(wildcard shader/backend/nv50/sim/*.c)

CORE_TESTS   := $(patsubst core/tests/%.c,$(BUILD)/core/tests/%,$(wildcard core/tests/test_*.c))
# nouveau's programs for the two confirmed masks (make gen-ctxprog): test data
# the core's generator is held to, linked into the core's tests only
CTXPROG_REF  := $(patsubst %.c,$(BUILD)/%.o,$(wildcard core/tests/ctxprog/*.c))
SHADER_TESTS := $(patsubst shader/tests/%.c,$(BUILD)/shader/tests/%,$(wildcard shader/tests/test_*.c))
PB_TESTS     := $(patsubst pushbuf/tests/%.c,$(BUILD)/pushbuf/tests/%,$(wildcard pushbuf/tests/test_*.c))
# tools/cardinfo's portable code on the fake card (built like the core tests; Open Watcom builds it too: watcom-check)
CARDINFO_TESTS := $(patsubst tools/cardinfo/tests/%.c,$(BUILD)/tools/cardinfo/tests/%,$(wildcard tools/cardinfo/tests/test_*.c))
# the HAL's portable pieces (hal32/d3d/*.h, hal32/lock.h, hal32/seh.h: no Windows types), on Linux, with pushbuf/ (g3d_tex for texmap.h)
HAL_TESTS    := $(patsubst hal32/tests/%.c,$(BUILD)/hal32/tests/%,$(wildcard hal32/tests/test_*.c))

.PHONY: gl-ref-check
.PHONY: all test hw-test win98 deploy baremetal clean gen gen-ctxprog gen-gl gen-bios gen-check gen-stale watcom-check mingw-check doc-check gen-traces shader-hw-check ddi-check drv16-check dxtc-check ctxprog-check

all: $(CORE_LIB) $(MMIO_LIB) $(SIM_LIB) $(SHADER_LIB) $(NV50TOOL) $(SHADER_GPU) $(CORE_TESTS) $(CARDINFO_TESTS) $(BUILD)/tools/cardinfo/regdecode $(SHADER_TESTS) $(PB_TESTS) $(HAL_TESTS) $(SIMGPU_LIB) $(SIMGPU_TESTS) $(SIM_TESTS) $(GL_LIB) $(GL_TESTS) $(GL_GPU) $(GL_REF)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(CORE_LIB): $(CORE_OBJ)
	$(AR) rcs $@ $^

$(BUILD)/mmio/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -MMD -MP -c $< -o $@

$(MMIO_LIB): $(MMIO_OBJ)
	$(AR) rcs $@ $^

$(BUILD)/libnv50core_sim.a: $(MMIO_OBJ) $(BUILD)/mmio/core/os/sim_os.o
	$(AR) rcs $@ $^

$(BUILD)/mmio/core/os/sim_os.o: INC += -Itools/simgpu

# Integration tests: the core over simgpu, running nv50tool's bring-up
# checks (tools/linux/bringup.c). Only when tools/simgpu exists.
$(BUILD)/core/tests/sim/%: core/tests/sim/%.c tools/linux/bringup.c tools/linux/stress.c tools/linux/bringup.h $(SIM_LIB) $(SIMGPU_LIB) $(PB_OBJ) $(CTXPROG_REF)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -Itools/simgpu -Itools/linux $< tools/linux/bringup.c tools/linux/stress.c $(PB_OBJ) $(CTXPROG_REF) $(SIM_LIB) $(SIMGPU_LIB) -o $@

$(SHADER_LIB): $(SHADER_OBJ)
	$(AR) rcs $@ $^

$(SIMGPU_LIB): $(SIMGPU_OBJ)
	$(AR) rcs $@ $^

$(GL_OBJ): INC += -Igl -Ihal32/d3d

$(GL_LIB): $(GL_OBJ)
	$(AR) rcs $@ $^

$(NV50TOOL): $(NV50TOOL_SRC) $(wildcard tools/linux/*.h tools/cardinfo/*.h) $(CORE_LIB) $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Itools/cardinfo $(NV50TOOL_SRC) $(PB_OBJ) $(CORE_LIB) $(SHADER_LIB) -o $@

# Phase 4: the shader tests on the card (shader/tests/gpu/README.md). Built
# with everything else, run only by hw-test (needs the card on vfio-pci).
$(SHADER_GPU): $(SHADER_GPU_SRC) $(wildcard shader/tests/gpu/*.h) tools/linux/bringup.h tools/gen/d3dasm.h shader/tests/test_fixtures.c shader/tests/test_ff.c shader/tests/test_nv50.c shader/tests/nv50_modes.h $(wildcard shader/backend/nv50/sim/*.h) $(CORE_LIB) $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Itools/linux -Itools/gen -Ishader/tests $(SHADER_GPU_SRC) $(PB_OBJ) $(CORE_LIB) $(SHADER_LIB) -lm -o $@

# G1 of phase 8: gl/ on the card (tools/linux/gl-gpu), run only by hw-test.
$(GL_GPU): $(GL_GPU_SRC) $(wildcard gl/tests/*.h tools/linux/gl-gpu/*.h) shader/tests/gpu/gpu3d.h tools/linux/bringup.h $(GL_LIB) $(CORE_LIB) $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Igl -Igl/tests -Itools/linux -Ishader/tests/gpu $(GL_GPU_SRC) $(GL_LIB) $(PB_OBJ) $(CORE_LIB) $(SHADER_LIB) -lm -o $@

# Tests link the libraries; test files are self-contained and print "ok" or fail non-zero.
# Core tests run the MMIO-function build of the core over the fake OS layer.
$(BUILD)/core/tests/%: core/tests/%.c $(MMIO_LIB) $(FAKE_OS) $(PB_OBJ) $(CTXPROG_REF)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -Icore/tests $< $(FAKE_OS) $(PB_OBJ) $(CTXPROG_REF) $(MMIO_LIB) -o $@

# The context program generator's test (core/tests/test_ctxprog.c) also
# links pkg.c's SHA-256 for the golden digests.
$(BUILD)/core/tests/test_ctxprog: core/tests/test_ctxprog.c tools/cardinfo/pkg.c tools/cardinfo/pkg.h $(MMIO_LIB) $(FAKE_OS) $(PB_OBJ) $(CTXPROG_REF)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -Icore/tests -Itools/cardinfo $< tools/cardinfo/pkg.c $(FAKE_OS) $(PB_OBJ) $(CTXPROG_REF) $(MMIO_LIB) -o $@

# check's second decoder of a package's registers: the core on the fake card
$(BUILD)/tools/cardinfo/regdecode: tools/cardinfo/regdecode.c $(MMIO_LIB) $(FAKE_OS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -Icore/tests $< $(FAKE_OS) $(MMIO_LIB) -o $@

$(BUILD)/tools/cardinfo/tests/%: tools/cardinfo/tests/%.c $(CARDINFO_SRC) $(wildcard tools/cardinfo/*.h) $(MMIO_LIB) $(FAKE_OS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNV50_OS_MMIO_FUNCS=1 $(INC) -Icore/tests -Itools/cardinfo $< $(CARDINFO_SRC) $(FAKE_OS) $(MMIO_LIB) -o $@

# Shader tests also link the test assembler, the NV50 ISA simulator and
# libm (the interpreter).
SHADER_TEST_SUPPORT := tools/gen/d3dasm.c $(wildcard shader/backend/nv50/sim/*.c)
$(BUILD)/shader/tests/%: shader/tests/%.c $(SHADER_LIB) $(SHADER_TEST_SUPPORT) tools/gen/d3dasm.h $(wildcard shader/backend/nv50/sim/*.h) shader/tests/test_fixtures.c shader/tests/test_ff.c shader/tests/nv50_modes.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Itools/gen $< $(SHADER_TEST_SUPPORT) $(SHADER_LIB) -lm -o $@

$(BUILD)/pushbuf/tests/%: pushbuf/tests/%.c $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(PB_OBJ) -o $@

$(BUILD)/hal32/tests/%: hal32/tests/%.c $(wildcard hal32/d3d/*.h hal32/tests/*.h) hal32/lock.h hal32/seh.h hal32/slots.h $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Ihal32 $< $(SHADER_LIB) $(PB_OBJ) -lm -lpthread -o $@

# G8: the GL scenes on the host's Mesa (software, offscreen; no card, no
# GL headers: libEGL is opened at run time). Not part of `make test`: its
# results follow the host's Mesa (docs/testing.md 2.7).
$(GL_REF): $(GL_REF_SRC) $(wildcard gl/tests/*.h) gl/glapi.h gl/gen/gl_entries.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Igl -Igl/tests $(GL_REF_SRC) -ldl -o $@

gl-ref-check: $(GL_REF)
	$(GL_REF)

# gl/'s host tests over the fake OS layer (gl/tests/fake.c), with the scenes and the interpreter
$(BUILD)/gl/tests/%: gl/tests/%.c $(GL_TEST_SUPPORT) $(wildcard gl/tests/*.h) $(GL_LIB) $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Igl -Igl/tests $< $(GL_TEST_SUPPORT) $(GL_LIB) $(SHADER_LIB) $(PB_OBJ) -lm -o $@

$(BUILD)/tools/simgpu/tests/%: tools/simgpu/tests/%.c tools/simgpu/tests/sgt.h $(SIMGPU_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Itools/simgpu $< $(SIMGPU_LIB) -o $@

test: all gen-stale
	@set -e; for t in $(CORE_TESTS) $(CARDINFO_TESTS) $(SHADER_TESTS) $(PB_TESTS) $(HAL_TESTS) $(SIMGPU_TESTS) $(SIM_TESTS) $(GL_TESTS); do echo "== $$t"; NV50_TRACE_DIR=$(BUILD)/traces $$t; done
	@echo "== golden MMIO traces (core/tests/traces)"; $(PYTHON) -I tools/gen/mmt2trace.py check core/tests/traces $(BUILD)/traces
	@echo "== golden MMIO traces, NV92 with 7 TPCs (core/tests/traces/nv92-tpc7)"; \
	    rm -rf $(BUILD)/traces-nv92-tpc7 && $(TRACE_NV92_TPC7) $(BUILD)/core/tests/test_trace && \
	    $(PYTHON) -I tools/gen/mmt2trace.py check core/tests/traces/nv92-tpc7 $(BUILD)/traces-nv92-tpc7
	@$(PYTHON) -I tools/gen/mmt2trace.py selftest
	@$(PYTHON) -I tools/gen/nvapeek2dump.py selftest
	@if [ -d ref/linux/drivers/gpu/drm/nouveau/nvkm ]; then \
	    $(PYTHON) -I tools/gen/mmt2trace.py srccheck ref/linux/drivers/gpu/drm/nouveau/nvkm core/tests/traces/*.trace core/tests/traces/nv92-tpc7/*.trace; \
	else echo "srccheck: SKIP (no ref/linux; tools/gen/fetch-refs.sh)"; fi
	@$(PYTHON) -I tools/gen/check_portable.py core shader pushbuf tools/cardinfo
	@$(PYTHON) -I tools/gen/check_version.py
	@BUILD=$(BUILD) HOSTCC="$(CC)" tools/gen/extract-ctxprog.sh --check
	@BUILD=$(BUILD) $(PYTHON) -I tools/cardinfo/tests/test_check.py
	@$(PYTHON) -I tools/gen/tests/test_gen_tools.py
	@$(PYTHON) -I tools/gen/tests/test_setversion.py
	@BUILD=$(BUILD) $(PYTHON) -I tools/remote/test_shim.py
	@BUILD=$(BUILD) $(PYTHON) -I tools/linux/tests/test_glstrings.py
	@$(MAKE) --no-print-directory watcom-check
	@$(MAKE) --no-print-directory mingw-check
	@BUILD=$(BUILD) tools/gen/ddi_layout_check.sh --layout-only
	@$(PYTHON) -I tools/gen/tests/test_doccheck.py
	@$(MAKE) --no-print-directory doc-check
	@echo "all tests passed"

# Disassembles every program the backend emits in the shader tests with
# envydis and round-trips through envyas; needs ref/envytools built.
# UPDATE=1 rewrites the key listings in shader/tests/nv50 (review the diff).
ENVYTOOLS ?= ref/envytools/build/envydis
shader-hw-check: all
	@rm -rf $(BUILD)/nv50-dump && mkdir -p $(BUILD)/nv50-dump
	-NV50_DUMP_DIR=$(BUILD)/nv50-dump $(BUILD)/shader/tests/test_nv50_fixtures > /dev/null
	-NV50_DUMP_DIR=$(BUILD)/nv50-dump $(BUILD)/shader/tests/test_nv50 > /dev/null
	-NV50_DUMP_DIR=$(BUILD)/nv50-dump $(BUILD)/shader/tests/test_aps > /dev/null
	$(PYTHON) -I shader/tests/nv50_hw_check.py $(ENVYTOOLS) $(BUILD)/nv50-dump shader/tests/nv50 $(if $(UPDATE),--update)

# Open Watcom facts, VxD/16-bit compiles of the portable code and the api.h
# layout diff across all four compilers (docs/toolchain.md). Skips with a
# message when neither $$WATCOM nor /opt/watcom holds Open Watcom.
watcom-check:
	@$(PYTHON) -I tools/gen/watcom_check.py

# Builds the MinGW probe DLL with the HAL's link recipe and audits its
# imports (docs/architecture.md direction 17). Uses the real Win98 SE export lists
# once they are committed in tools/win98/exports/win98se/.
MINGW_CC     := i686-w64-mingw32-gcc
WIN98_EXPORTS := tools/win98/exports/win98se
mingw-check:
	@if ! command -v $(MINGW_CC) >/dev/null 2>&1; then \
	    echo "mingw-check: SKIP: $(MINGW_CC) not found"; exit 0; fi; \
	$(MAKE) --no-print-directory -C tools/win98 hellodll OUT=$(CURDIR)/$(BUILD)/win98 >/dev/null && \
	$(PYTHON) -I tools/gen/check_imports.py check $(BUILD)/win98/hellodll.dll \
	    $$(ls $(WIN98_EXPORTS)/*.txt >/dev/null 2>&1 && echo --exports $(WIN98_EXPORTS))

# The documents: every relative link, every citation of a .md file in code
# and documents (file, section number, quoted heading, dated entry) resolves.
doc-check:
	@$(PYTHON) -I tools/gen/doccheck.py

hw-test: $(NV50TOOL) $(SHADER_GPU) $(GL_GPU)
	@tools/linux/hw-test.sh $(NV50TOOL) $(SHADER_GPU) $(GL_GPU)

# hal32/ddi headers against the reference DDI headers in ref/ (MinGW i686)
ddi-check:
	@BUILD=$(BUILD) tools/gen/ddi_layout_check.sh

# drv16/ddi16 headers against vmdisp9x's DDK headers in ref/ (Open Watcom wcc)
drv16-check:
	@BUILD=$(BUILD) $(PYTHON) -I tools/gen/drv16_layout_check.py

# gl/dxtc.c's S3TC encoder against libtxc_dxtn, Mesa's, compiled from ref/mesa;
# both judged by the card's decode (gl/tests/dxtref.c) over made images and
# the PAM files in DXTC_CORPUS (tools/gen/dxtc_corpus.py; docs/history/plans/s3tc-plan.md WP1).
# Mesa's util/glheader.h is replaced by an empty file: glapi.h has its types.
DXTC_CHECK := $(BUILD)/dxtc-check/dxtc_check
dxtc-check:
	@test -f ref/mesa/src/util/format/texcompress_s3tc_tmp.h || { echo "dxtc-check: no ref/mesa (tools/gen/fetch-refs.sh)"; exit 1; }
	@mkdir -p $(BUILD)/dxtc-check/util && : > $(BUILD)/dxtc-check/util/glheader.h
	@$(CC) $(CFLAGS) -Wno-unused-function -Wno-sign-compare $(INC) -Igl -Ihal32/d3d -Igl/tests -I$(BUILD)/dxtc-check -Iref/mesa/src \
	    tools/gen/dxtc_check.c gl/dxtc.c gl/tests/dxtref.c -lm -o $(DXTC_CHECK)
	@$(DXTC_CHECK) $(if $(DXTC_CORPUS),$(wildcard $(DXTC_CORPUS)/*.pam))

# Register/method headers from the committed rnndb snapshot (CLAUDE.md rule 4).
GEN_HEADERS := nv50_defs.h nv50_regs.h nv50_2d.h nv50_3d.h nv50_m2mf.h

gen: gen-ctxprog gen-gl
	$(PYTHON) -I core/hw/gen/gen_regs.py core/hw/gen/rnndb core/hw

# The GL 1.1 entry table from gl/gen/gl11.in and gl/gen/gl_impl.in (tools/gen/gldispatch.py)
gen-gl:
	$(PYTHON) -I tools/gen/gldispatch.py gen gl/gen gl/gen

# The reference context programs and golden digests from nouveau's
# ctxnv50.c, the tests' data (docs/hw/ctxprog.md)
gen-ctxprog:
	BUILD=$(BUILD) HOSTCC="$(CC)" tools/gen/extract-ctxprog.sh

# Part of `make test`: generator unit tests, then regenerate into build/
# and fail if the committed headers in core/hw differ.
gen-stale:
	@echo "== core/hw/gen/test_gen_regs.py"; $(PYTHON) -I core/hw/gen/test_gen_regs.py
	@rm -rf $(BUILD)/gen && mkdir -p $(BUILD)/gen
	@$(PYTHON) -I core/hw/gen/gen_regs.py core/hw/gen/rnndb $(BUILD)/gen > /dev/null
	@set -e; for h in $(GEN_HEADERS); do \
	    diff -u core/hw/$$h $(BUILD)/gen/$$h || { echo "core/hw/$$h is stale: run make gen"; exit 1; }; \
	done; echo "== generated headers match core/hw/gen/rnndb"
	@rm -rf $(BUILD)/gen-gl && mkdir -p $(BUILD)/gen-gl
	@$(PYTHON) -I tools/gen/gldispatch.py gen gl/gen $(BUILD)/gen-gl > /dev/null
	@set -e; for f in gl_entries.h gl_entries.c gl_list.h gl_list.c; do \
	    diff -u gl/gen/$$f $(BUILD)/gen-gl/$$f || { echo "gl/gen/$$f is stale: run make gen-gl"; exit 1; }; \
	done; echo "== gl/gen matches gl/gen/gl11.in, gl/gen/gl_impl.in and gl/gen/gl_list.in"

# Rewrite the golden MMIO traces from the current core (core/design.md 10).
# Review the diff: every changed line is a changed register sequence. The
# second set is NV92 with 7 TPCs, named like its reference context program
# (core/tests/ctxprog/gr_ctxprog_nv92_tpc7.c): the GeForce 8800 GT's BOOT0 and its
# 0x1540 (TPC 7 fused off), the fake card's VRAM and BARs otherwise.
TRACE_NV92_TPC7 := NV50_TRACE_DIR=$(BUILD)/traces-nv92-tpc7 NV50_TRACE_BOOT0=092880a2 NV50_TRACE_UNITS=f30f007f
gen-traces: $(BUILD)/core/tests/test_trace
	@rm -rf $(BUILD)/traces && mkdir -p $(BUILD)/traces
	NV50_TRACE_DIR=$(BUILD)/traces $(BUILD)/core/tests/test_trace
	$(PYTHON) -I tools/gen/mmt2trace.py update core/tests/traces $(BUILD)/traces
	@rm -rf $(BUILD)/traces-nv92-tpc7
	$(TRACE_NV92_TPC7) $(BUILD)/core/tests/test_trace
	$(PYTHON) -I tools/gen/mmt2trace.py update core/tests/traces/nv92-tpc7 $(BUILD)/traces-nv92-tpc7

# The nvbios listing of test_bios's synthetic ROM (core/tests/bios/,
# tools/gen/nvbios_fixture.py). Needs nvbios (ref/envytools built, or NVBIOS).
NVBIOS ?= ref/envytools/build/nvbios/nvbios
gen-bios: $(BUILD)/core/tests/test_bios
	@test -x $(NVBIOS) || { echo "gen-bios: $(NVBIOS) not built (tools/gen/fetch-refs.sh)"; exit 1; }
	@mkdir -p $(BUILD)/bios
	NV50_TEST_WRITE_ROM=$(BUILD)/bios/synthetic.rom $(BUILD)/core/tests/test_bios
	$(NVBIOS) -p scripts $(BUILD)/bios/synthetic.rom 2>/dev/null | \
	    $(PYTHON) -I tools/gen/nvbios_fixture.py --rom "the synthetic ROM of core/tests/test_bios.c (make gen-bios)" \
	    > core/tests/bios/synthetic-scripts.txt

# Cross-check the generated headers against Mesa, nouveau and envytools'
# own rnn library, and the core's context program generator against
# nouveau's. Needs ref/ (see tools/gen/fetch-refs.sh).
gen-check:
	$(PYTHON) -I tools/gen/check_headers.py
	$(PYTHON) -I tools/gen/gldispatch.py check-ref
	@$(MAKE) --no-print-directory ctxprog-check

# The core's context program generator (core/grctx_nv50.c) against
# nouveau's ctxnv50.c as ref/linux has it, over a sweep of chipsets, unit
# masks and RAM types in one process (tools/gen/ctxprog/crosscheck.c,
# docs/hw/ctxprog.md "Cross-checks"). A few minutes, QUICK=1 samples.
# nouveau's two files are copied first: their own folder has the nv50.h
# the shim stands in for.
CTXPROG_UP := ref/linux/drivers/gpu/drm/nouveau/nvkm/engine/gr
CTXPROG_XC := $(BUILD)/ctxprog-check
ctxprog-check:
	@test -f $(CTXPROG_UP)/ctxnv50.c || { echo "ctxprog-check: no ref/linux (tools/gen/fetch-refs.sh)"; exit 1; }
	@mkdir -p $(CTXPROG_XC)/src
	@cp $(CTXPROG_UP)/ctxnv50.c $(CTXPROG_UP)/ctxnv40.h $(CTXPROG_XC)/src/
	@echo "ctxprog-check: nouveau's ctxnv50.c from ref/linux, sha256 $$(sha256sum $(CTXPROG_XC)/src/ctxnv50.c | cut -c1-16)..."
	$(CC) -std=gnu11 -O2 -w -iquote tools/gen/ctxprog/shim -I tools/gen/ctxprog/shim \
	    -Dnv50_grctx_init=nouveau_grctx_init -Dnv50_grctx_fill=nouveau_grctx_fill \
	    -c $(CTXPROG_XC)/src/ctxnv50.c -o $(CTXPROG_XC)/nouveau_ctxnv50.o
	$(CC) -std=gnu11 -O2 -g -Wall -Wextra -DNV50_HOST_LINUX=1 $(INC) -Itools/gen/ctxprog \
	    tools/gen/ctxprog/crosscheck.c core/grctx_nv50.c core/grctx.c $(CTXPROG_XC)/nouveau_ctxnv50.o -o $(CTXPROG_XC)/crosscheck
	$(CTXPROG_XC)/crosscheck $(if $(QUICK),--quick)

win98:
	$(MAKE) -C vxd
	$(MAKE) -C drv16
	$(MAKE) -C hal32
	$(MAKE) -C tab32
	$(MAKE) -C gl32
	$(MAKE) -C tools/win98
	tools/vm/package.sh

deploy: win98
	tools/vm/deploy.sh

baremetal: win98
	install/baremetal.sh

clean:
	rm -rf $(BUILD) install/out
	-$(MAKE) -C vxd clean
	-$(MAKE) -C drv16 clean
	-$(MAKE) -C hal32 clean
	-$(MAKE) -C tab32 clean
	-$(MAKE) -C gl32 clean

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
