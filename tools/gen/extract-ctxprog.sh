#!/bin/sh
# extract-ctxprog.sh - produce core/gr_ctxprog.c/.h from nouveau's generator.
#
# nouveau builds the NV50-family PGRAPH context program (ctxprog) and the
# initial context image (ctxvals) at runtime in nvkm/engine/gr/ctxnv50.c.
# tools/gen/ctxprog/ holds a verbatim copy of that file (nouveau/SOURCE
# records the commit), shim headers and a host harness that runs it for
# the GTS 250 parameters and emits portable C. See docs/hw/ctxprog.md.
#
#   extract-ctxprog.sh            regenerate core/gr_ctxprog.c and .h
#   extract-ctxprog.sh --check    regenerate into $BUILD/ctxprog and compare
#                                 byte for byte with the committed files, plus
#                                 sanity checks (run by `make test`)
#   extract-ctxprog.sh --disasm   regenerate docs/hw/ctxprog-nv92.txt with
#                                 envydis (needs ref/envytools or $ENVYDIS)
#
# Needs only a host C compiler ($HOSTCC, default gcc) and sha256sum; never ref/
# except for --disasm and the optional upstream comparison.
set -eu

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
H=$ROOT/tools/gen/ctxprog
OUT=${BUILD:-$ROOT/build}
case $OUT in /*) ;; *) OUT=$ROOT/$OUT ;; esac
OUT=$OUT/ctxprog
HOSTCC=${HOSTCC:-gcc}

# The generation parameters. Change them here only; they are written into
# the generated header and checked by core/tests/test_ctxprog.c.
CHIPSET=0x92          # G92 / G92b (GeForce GTS 250)
UNITS=0x030f00ff      # expected full-G92 0x1540, unverified (see harness.c)
RAM=gddr3             # device->fb->ram->type; not read for chipset < 0xa0
PARAMS="--chipset $CHIPSET --units $UNITS --ram $RAM"

mode=${1:-gen}

fail() { echo "extract-ctxprog: $*" >&2; exit 1; }

# 1. the verbatim nouveau copy is what SOURCE says it is
(cd "$H/nouveau" && grep -E '^[0-9a-f]{64}  ' SOURCE | awk '{print $1 "  " $2}' | sha256sum -c --quiet -) ||
	fail "tools/gen/ctxprog/nouveau/ does not match the hashes in SOURCE"

# 2. optional: tell the user if upstream in ref/ has moved on
UP=$ROOT/ref/linux/drivers/gpu/drm/nouveau/nvkm/engine/gr
if [ -d "$UP" ] && [ "$mode" != --check ]; then
	for f in ctxnv50.c ctxnv40.h; do
		cmp -s "$UP/$f" "$H/nouveau/$f" ||
			echo "extract-ctxprog: note: ref/ copy of $f differs from tools/gen/ctxprog/nouveau/$f (refresh SOURCE?)" >&2
	done
fi

# 3. build the harness
mkdir -p "$OUT"
$HOSTCC -std=gnu11 -O1 -w -iquote "$H/shim" -I "$H/shim" -c "$H/nouveau/ctxnv50.c" -o "$OUT/ctxnv50.o"
$HOSTCC -std=gnu11 -O1 -Wall -Wextra -c "$H/harness.c" -o "$OUT/harness.o"
$HOSTCC "$OUT/ctxnv50.o" "$OUT/harness.o" -o "$OUT/harness"
HARNESS=$OUT/harness

case $mode in
gen)
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --emit "$ROOT/core"
	"$HARNESS" $PARAMS --summary
	echo "extract-ctxprog: wrote core/gr_ctxprog.c core/gr_ctxprog.h"
	;;
--check)
	mkdir -p "$OUT/check"
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --emit "$OUT/check"
	for f in gr_ctxprog.c gr_ctxprog.h; do
		cmp "$OUT/check/$f" "$ROOT/core/$f" ||
			fail "core/$f differs from a fresh regeneration; run make gen-ctxprog"
	done
	# a second run must be identical (no uninitialised state in the harness)
	mkdir -p "$OUT/check2"
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --emit "$OUT/check2"
	cmp -s "$OUT/check/gr_ctxprog.c" "$OUT/check2/gr_ctxprog.c" || fail "harness output is not deterministic"
	# the parameters matter: other NV50-family configurations give other programs
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --words > "$OUT/w92"
	"$HARNESS" --chipset 0x84 --units 0x03030003 --words > "$OUT/w84"
	"$HARNESS" --chipset 0x94 --units 0x030f000f --words > "$OUT/w94"
	"$HARNESS" --chipset 0x92 --units 0x030f007f --words > "$OUT/w92tp7"
	for o in w84 w94 w92tp7; do
		cmp -s "$OUT/w92" "$OUT/$o" && fail "program for $o equals the NV92 program; harness ignores its inputs"
	done
	# the committed disassembly listing is for the committed program
	LIST=$ROOT/docs/hw/ctxprog-nv92.txt
	[ -f "$LIST" ] || fail "docs/hw/ctxprog-nv92.txt missing; run $0 --disasm"
	grep -E '^[0-9a-f]{8}: [0-9a-f]{8} ' "$LIST" | awk '{print "0x" $2}' > "$OUT/wlist"
	cmp -s "$OUT/w92" "$OUT/wlist" ||
		fail "docs/hw/ctxprog-nv92.txt does not list the current program; run $0 --disasm"
	echo "ctxprog: regenerated output matches core/gr_ctxprog.[ch]; listing matches"
	;;
--disasm)
	ENVYDIS=${ENVYDIS:-$ROOT/ref/envytools/build/envydis/envydis}
	[ -x "$ENVYDIS" ] || fail "envydis not found at $ENVYDIS (set ENVYDIS)"
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --words > "$OUT/w92"
	# -m ctx: PGRAPH context-switching microcode; -V g80: the G80:G200
	# variant (envydis/ctx.c ctx_prep), which covers G92; -w: 32-bit words;
	# -n: no colour.
	"$ENVYDIS" -n -m ctx -V g80 -w < "$OUT/w92" > "$OUT/dis"
	# every word must decode to a known opcode. envydis marks an operand it
	# has no name for with "???": allowed only for the "flag N" fallback of
	# the flag table (flags nouveau calls UNKxx / XFER_SWITCH).
	if grep '???' "$OUT/dis" | grep -v -E ' (set|clear|jmp|waitfor) (not )?flag 0x[0-9a-f]+ \?\?\? (0x[0-9a-f]+ )?\[unknown operand\]$' | grep -q .; then
		grep '???' "$OUT/dis" >&2
		fail "envydis could not decode some words"
	fi
	n=$(grep -c -E '^[0-9a-f]{8}: ' "$OUT/dis")
	[ "$n" -eq "$(wc -l < "$OUT/w92")" ] || fail "envydis listed $n words, program has $(wc -l < "$OUT/w92")"
	ENVYREV=$(git -C "$(dirname "$ENVYDIS")" rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
	{
		echo "NV92 PGRAPH context program, disassembled with envydis"
		echo
		echo "GENERATED by tools/gen/extract-ctxprog.sh --disasm - DO NOT EDIT. UNVERIFIED ON HARDWARE."
		echo "program:  core/gr_ctxprog.c nv92_ctxprog[] ($(wc -l < "$OUT/w92") words), harness $PARAMS"
		echo "envydis:  envytools @ $ENVYREV, envydis -n -m ctx -V g80 -w"
		echo
		echo "Columns: word index (= code address), word, mnemonic. 'B' marks a branch target."
		echo "'flag 0xN ???' is a flag bit envydis has no name for; nouveau's names (ctxnv50.c):"
		echo "  flag 0x01 UNK01   flag 0x03 UNK03 (envydis: ctxfreeze)   flag 0x0b UNK0B"
		echo "  flag 0x0e XFER_SWITCH   flag 0x1c STATE (envydis: pm0)   flag 0x1d UNK1D (envydis: pm1)"
		echo "  flag 0x20 UNK20"
		echo "cmd names differ too: nouveau CP_NEWCTX = BIND_CTX_DMA, CP_NEXT_TO_SWAP = BIND_CHANNEL,"
		echo "  CP_SET_CONTEXT_POINTER = SET_REG_POINTER, CP_ENABLE = CLEAR_RESET,"
		echo "  CP_NEXT_TO_CURRENT = FINISH_CHSW, CP_DISABLE1/2 = reset 0/1 0xffff."
		echo
		cat "$OUT/dis"
	} > "$ROOT/docs/hw/ctxprog-nv92.txt"
	echo "extract-ctxprog: wrote docs/hw/ctxprog-nv92.txt ($n words, all opcodes decoded)"
	;;
*)
	fail "unknown mode '$mode' (use no argument, --check or --disasm)"
	;;
esac
