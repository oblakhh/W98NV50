# nv50-9x top-level Makefile
#
#   make            Linux side: libnv50core.a, libshader.a, nv50tool, test binaries
#   make test       unit tests, no hardware needed (includes the two below)
#   make watcom-check  Open Watcom portability and api.h ABI-layout checks
#   make mingw-check   MinGW DLL recipe and Win98 import audit
#   make hw-test    tests that need the GTS 250 bound to vfio-pci
#   make win98      drv16 + vxd (Open Watcom) and hal32 (MinGW) into install/out/
#   make deploy     copy install/out/ to the VM share (tools/vm/deploy/)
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
CORE_SRC := $(wildcard core/*.c) core/os/linux_vfio.c
CORE_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(CORE_SRC))
CORE_LIB := $(BUILD)/libnv50core.a

# ---------------------------------------------------------------- shader
SHADER_SRC := $(wildcard shader/ir/*.c shader/frontend/*.c shader/backend/nv50/*.c shader/interp/*.c)
SHADER_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(SHADER_SRC))
SHADER_LIB := $(BUILD)/libshader.a

# ---------------------------------------------------------------- pushbuf
PB_SRC := $(wildcard pushbuf/*.c)
PB_OBJ := $(patsubst %.c,$(BUILD)/%.o,$(PB_SRC))

# ---------------------------------------------------------------- tools and tests
NV50TOOL     := $(BUILD)/nv50tool
NV50TOOL_SRC := $(wildcard tools/linux/*.c)

CORE_TESTS   := $(patsubst core/tests/%.c,$(BUILD)/core/tests/%,$(wildcard core/tests/test_*.c))
SHADER_TESTS := $(patsubst shader/tests/%.c,$(BUILD)/shader/tests/%,$(wildcard shader/tests/test_*.c))
PB_TESTS     := $(patsubst pushbuf/tests/%.c,$(BUILD)/pushbuf/tests/%,$(wildcard pushbuf/tests/test_*.c))

.PHONY: all test hw-test win98 deploy clean gen gen-ctxprog gen-check gen-stale watcom-check mingw-check shader-hw-check

all: $(CORE_LIB) $(SHADER_LIB) $(NV50TOOL) $(CORE_TESTS) $(SHADER_TESTS) $(PB_TESTS)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(CORE_LIB): $(CORE_OBJ)
	$(AR) rcs $@ $^

$(SHADER_LIB): $(SHADER_OBJ)
	$(AR) rcs $@ $^

$(NV50TOOL): $(NV50TOOL_SRC) $(CORE_LIB) $(SHADER_LIB) $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $(NV50TOOL_SRC) $(PB_OBJ) $(CORE_LIB) $(SHADER_LIB) -o $@

# Tests link the libraries; test files are self-contained and print "ok" or fail non-zero.
$(BUILD)/core/tests/%: core/tests/%.c $(CORE_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(CORE_LIB) -o $@

# Shader tests also link the test assembler, the NV50 ISA simulator and
# libm (the interpreter).
SHADER_TEST_SUPPORT := tools/gen/d3dasm.c $(wildcard shader/backend/nv50/sim/*.c)
$(BUILD)/shader/tests/%: shader/tests/%.c $(SHADER_LIB) $(SHADER_TEST_SUPPORT) tools/gen/d3dasm.h $(wildcard shader/backend/nv50/sim/*.h) shader/tests/test_fixtures.c shader/tests/test_ff.c shader/tests/nv50_modes.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Itools/gen $< $(SHADER_TEST_SUPPORT) $(SHADER_LIB) -lm -o $@

$(BUILD)/pushbuf/tests/%: pushbuf/tests/%.c $(PB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(PB_OBJ) -o $@

test: all gen-stale
	@set -e; for t in $(CORE_TESTS) $(SHADER_TESTS) $(PB_TESTS); do echo "== $$t"; $$t; done
	@$(PYTHON) -I tools/gen/check_portable.py core shader pushbuf
	@BUILD=$(BUILD) HOSTCC="$(CC)" tools/gen/extract-ctxprog.sh --check
	@$(PYTHON) -I tools/gen/tests/test_gen_tools.py
	@$(MAKE) --no-print-directory watcom-check
	@$(MAKE) --no-print-directory mingw-check
	@echo "all tests passed"

# Disassembles every program the backend emits in the shader tests with
# envydis and round-trips through envyas; needs ref/envytools built.
# UPDATE=1 rewrites the key listings in shader/tests/nv50 (review the diff).
ENVYTOOLS ?= ref/envytools/build/envydis
shader-hw-check: all
	@rm -rf $(BUILD)/nv50-dump && mkdir -p $(BUILD)/nv50-dump
	-NV50_DUMP_DIR=$(BUILD)/nv50-dump $(BUILD)/shader/tests/test_nv50_fixtures > /dev/null
	-NV50_DUMP_DIR=$(BUILD)/nv50-dump $(BUILD)/shader/tests/test_nv50 > /dev/null
	$(PYTHON) -I shader/tests/nv50_hw_check.py $(ENVYTOOLS) $(BUILD)/nv50-dump shader/tests/nv50 $(if $(UPDATE),--update)

# Open Watcom facts, VxD/16-bit compiles of the portable code and the api.h
# layout diff across all four compilers (docs/toolchain.md). Skips with a
# message when neither $$WATCOM nor /opt/watcom holds Open Watcom.
watcom-check:
	@$(PYTHON) -I tools/gen/watcom_check.py

# Builds the MinGW probe DLL with the HAL's link recipe and audits its
# imports (DESIGN.md direction 17). Uses the real Win98 SE export lists once
# they are committed in tools/win98/exports/win98se/.
MINGW_CC     := i686-w64-mingw32-gcc
WIN98_EXPORTS := tools/win98/exports/win98se
mingw-check:
	@if ! command -v $(MINGW_CC) >/dev/null 2>&1; then \
	    echo "mingw-check: SKIP: $(MINGW_CC) not found"; exit 0; fi; \
	$(MAKE) --no-print-directory -C tools/win98 hellodll OUT=$(CURDIR)/$(BUILD)/win98 >/dev/null && \
	$(PYTHON) -I tools/gen/check_imports.py check $(BUILD)/win98/hellodll.dll \
	    --deny tools/win98/exports/denylist-provisional.txt \
	    $$(ls $(WIN98_EXPORTS)/*.txt >/dev/null 2>&1 && echo --exports $(WIN98_EXPORTS))

hw-test: $(NV50TOOL)
	@tools/linux/hw-test.sh $(NV50TOOL)

# Register/method headers from the committed rnndb snapshot (CLAUDE.md rule 4).
GEN_HEADERS := nv50_defs.h nv50_regs.h nv50_2d.h nv50_3d.h nv50_m2mf.h

gen: gen-ctxprog
	$(PYTHON) -I core/hw/gen/gen_regs.py core/hw/gen/rnndb core/hw

# NV92 PGRAPH context program from nouveau's ctxnv50.c (docs/hw/ctxprog.md)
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

# Cross-check the generated headers against Mesa, nouveau and envytools'
# own rnn library. Needs ref/ (see tools/gen/fetch-refs.sh).
gen-check:
	$(PYTHON) -I tools/gen/check_headers.py

win98:
	$(MAKE) -C vxd
	$(MAKE) -C drv16
	$(MAKE) -C hal32
	$(MAKE) -C tools/win98
	tools/vm/package.sh

deploy: win98
	tools/vm/deploy.sh

clean:
	rm -rf $(BUILD) install/out
	-$(MAKE) -C vxd clean
	-$(MAKE) -C drv16 clean
	-$(MAKE) -C hal32 clean

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
