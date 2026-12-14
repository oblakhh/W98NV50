#!/bin/sh
# SPDX-License-Identifier: MIT
# extract-ctxprog.sh - the reference context programs and the golden
# digests the core's generator is tested against (core/tests/ctxprog/),
# from nouveau's own generator.
#
# nouveau builds the NV50-family PGRAPH context program (ctxprog) and the
# initial context image (ctxvals) at runtime in nvkm/engine/gr/ctxnv50.c,
# and so does the core with its port of it (core/grctx_nv50.c).
# tools/gen/ctxprog/ holds a verbatim copy of nouveau's file (nouveau/SOURCE
# records where it came from), shim headers and a host harness that runs it
# for each parameter set and digest input below and emits portable C. See
# docs/hw/ctxprog.md.
#
#   extract-ctxprog.sh            regenerate core/tests/ctxprog/: gr_ctxprog.h,
#                                 each set's gr_ctxprog_nvXX_NAME.c and .h and
#                                 digests.txt, and the listings
#                                 docs/hw/ctxprog-nvXX-NAME.txt if envydis is
#                                 found
#   extract-ctxprog.sh --check    regenerate into $BUILD/ctxprog and compare
#                                 byte for byte with the committed files, plus
#                                 sanity checks (run by `make test`)
#   extract-ctxprog.sh --disasm   regenerate only the listings (needs envydis)
#   extract-ctxprog.sh --digests  regenerate only the golden digests
#                                 core/tests/ctxprog/digests.txt
#   extract-ctxprog.sh --harness  only build $BUILD/ctxprog/harness and print
#                                 its path (tools/cardinfo/check runs it for
#                                 a mask no program was generated for)
#
# Environment: HOSTCC (the Makefile passes its $(CC); default gcc), BUILD,
# ENVYDIS (default ref/envytools/build/envydis/envydis).
# Needs only a host C compiler and sha256sum; never ref/ except for the
# listing and the optional upstream-drift note.
set -eu

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
H=$ROOT/tools/gen/ctxprog
OUT=${BUILD:-$ROOT/build}
case $OUT in /*) ;; *) OUT=$ROOT/$OUT ;; esac
OUT=$OUT/ctxprog
HOSTCC=${HOSTCC:-gcc}
ENVYDIS=${ENVYDIS:-$ROOT/ref/envytools/build/envydis/envydis}

# The parameter sets, one reference program each: nouveau's program and
# default context for a mask confirmed on a card (docs/hw/ctxprog.md
# "Confirmed masks"), which core/tests/test_ctxprog.c holds the core's
# generator to byte for byte. Change them here only; they are written into
# the generated headers. A program is named by its chipset and by what sets
# its 0x1540 unit mask apart on that chipset: on NV92 (G92 and its shrink
# G92b) the TPC count, since the boards differ only there.
#
# To add one: a name in PROGRAMS, its case in program_set, then
# `make gen-ctxprog` and its check_reference call in
# core/tests/test_ctxprog.c.
PROGRAMS="tpc8 tpc7"
RAM=gddr3             # device->fb->ram->type; not read for chipset < 0xa0

# The golden digests' inputs: chipset, 0x1540, RAM type. Their output,
# core/tests/ctxprog/digests.txt, is nouveau's generator run by the
# harness, and core/tests/test_ctxprog.c checks the core's generator
# (core/grctx_nv50.c) against every line. Each chipset ctxnv50.c knows
# with its full unit mask (envytools docs/hw/gpu.rst: TPCs, partitions,
# MPs per TPC) and one TPC, one partition and one MP less where it has
# more than one; on 0x92 also the G92 boards' masks of docs/plans/tesla.md
# 1.2 and a live value with the bits 31:28 the generator ignores. From
# 0xa0 on each also with GDDR5, the one RAM type that changes the output.
DIGESTS="
0x50 0x033f00ff gddr3   0x50 0x033f007f gddr3   0x50 0x031f00ff gddr3   0x50 0x013f00ff gddr3
0x84 0x03030003 gddr3   0x84 0x03030001 gddr3   0x84 0x03010003 gddr3   0x84 0x01030003 gddr3
0x86 0x03030001 gddr3   0x86 0x03010001 gddr3   0x86 0x01030001 gddr3
0x92 0x030f00ff gddr3   0x92 0x030f007f gddr3   0x92 0x030700ff gddr3   0x92 0x010f00ff gddr3
0x92 0x030f00bf gddr3   0x92 0x030f003f gddr3   0x92 0x0307003f gddr3   0x92 0xf30f00ff gddr3
0x94 0x030f000f gddr3   0x94 0x030f0007 gddr3   0x94 0x0307000f gddr3   0x94 0x010f000f gddr3
0x96 0x03030003 gddr3   0x96 0x03030001 gddr3   0x96 0x03010003 gddr3   0x96 0x01030003 gddr3
0x98 0x01010001 gddr3   0x98 0x03010001 gddr3
0xa0 0x07ff03ff gddr3   0xa0 0x07ff01ff gddr3   0xa0 0x077f03ff gddr3   0xa0 0x03ff03ff gddr3
0xa0 0x07ff03ff gddr5   0xa0 0x07ff01ff gddr5   0xa0 0x077f03ff gddr5   0xa0 0x03ff03ff gddr5
0xa3 0x0703000f gddr3   0xa3 0x07030007 gddr3   0xa3 0x0701000f gddr3   0xa3 0x0303000f gddr3
0xa3 0x0703000f gddr5   0xa3 0x07030007 gddr5   0xa3 0x0701000f gddr5   0xa3 0x0303000f gddr5
0xa5 0x07030003 gddr3   0xa5 0x07030001 gddr3   0xa5 0x07010003 gddr3   0xa5 0x03030003 gddr3
0xa5 0x07030003 gddr5   0xa5 0x07030001 gddr5   0xa5 0x07010003 gddr5   0xa5 0x03030003 gddr5
0xa8 0x03010001 gddr3   0xa8 0x01010001 gddr3   0xa8 0x03010001 gddr5   0xa8 0x01010001 gddr5
0xaa 0x01010001 gddr3   0xaa 0x01010001 gddr5
0xac 0x03010001 gddr3   0xac 0x01010001 gddr3   0xac 0x03010001 gddr5   0xac 0x01010001 gddr5
0xaf 0x07030003 gddr3   0xaf 0x07030001 gddr3   0xaf 0x07010003 gddr3   0xaf 0x03030003 gddr3
0xaf 0x07030003 gddr5   0xaf 0x07030001 gddr5   0xaf 0x07010003 gddr5   0xaf 0x03030003 gddr5
"
REF=$ROOT/core/tests/ctxprog
DIGEST_FILE=$REF/digests.txt

# program_set NAME: the set's variables.
#   CHIPSET, UNITS  the generator's inputs (UNITS: 0x1540 in the generator's bits)
#   ORIGIN          where the 0x1540 value was read
#   VERIFIED        the hardware check the program passed
#   PFX, PARAMS, LIST  derived: the C prefix (and file suffix), the harness
#                   arguments, the listing
program_set() {
	case $1 in
	tpc8)	# G92 / G92b with all 8 TPCs
		CHIPSET=0x92 UNITS=0x030f00ff
		ORIGIN="the GeForce GTS 250 (10de:0615) on 2026-11-01 as f30f00ff"
		VERIFIED="the GeForce GTS 250, nouveau's upload in a mmiotrace, 2026-11-01 (docs/hw/ctxprog.md)" ;;
	tpc7)	# G92 / G92b with TPC 7 fused off
		CHIPSET=0x92 UNITS=0x030f007f
		ORIGIN="the GeForce 8800 GT (10de:0611) on 2026-12-12 as f30f007f"
		VERIFIED="the GeForce 8800 GT, make hw-test, 2026-12-12" ;;
	*)	fail "no parameter set '$1'" ;;
	esac
	NAME=$1
	PFX=nv${CHIPSET#0x}_$NAME
	PARAMS="--chipset $CHIPSET --units $UNITS --ram $RAM --name $NAME"
	LIST=$ROOT/docs/hw/ctxprog-nv${CHIPSET#0x}-$NAME.txt
}

mode=${1:-gen}

fail() { echo "extract-ctxprog: $*" >&2; exit 1; }
note() { echo "extract-ctxprog: note: $*" >&2; }

# 1. the verbatim nouveau copy is what SOURCE says it is; SOURCE is also the
#    only record of the upstream repository and commit
SRC=$H/nouveau/SOURCE
(cd "$H/nouveau" && grep -E '^[0-9a-f]{64}  ' SOURCE | awk '{print $1 "  " $2}' | sha256sum -c --quiet -) ||
	fail "tools/gen/ctxprog/nouveau/ does not match the hashes in SOURCE"
COMMIT=$(awk '$1 == "commit" { print $2; exit }' "$SRC")
REPO=$(awk '$1 == "repository" { print $2; exit }' "$SRC" | sed 's|^https://github.com/||')
echo "$COMMIT" | grep -qE '^[0-9a-f]{40}$' || fail "no 40-digit commit line in $SRC"
[ -n "$REPO" ] || fail "no repository line in $SRC"

# 2. non-fatal: tell the user if upstream in ref/ has moved on
UP=$ROOT/ref/linux/drivers/gpu/drm/nouveau/nvkm/engine/gr
if [ -d "$UP" ]; then
	for f in ctxnv50.c ctxnv40.h; do
		cmp -s "$UP/$f" "$H/nouveau/$f" ||
			note "ref/ copy of $f differs from tools/gen/ctxprog/nouveau/$f (upstream drift: refresh the copy and SOURCE, then make gen-ctxprog)"
	done
fi

# 3. build the harness
mkdir -p "$OUT"
$HOSTCC -std=gnu11 -O1 -w -iquote "$H/shim" -I "$H/shim" -c "$H/nouveau/ctxnv50.c" -o "$OUT/ctxnv50.o"
$HOSTCC -std=gnu11 -O1 -Wall -Wextra "-DNOUVEAU_REPO=\"$REPO\"" "-DNOUVEAU_COMMIT=\"$COMMIT\"" \
	-I "$ROOT/core" -c "$H/harness.c" -o "$OUT/harness.o"
$HOSTCC "$OUT/ctxnv50.o" "$OUT/harness.o" -o "$OUT/harness"
HARNESS=$OUT/harness

# words FILE: the current set's program words, one per line, as the
# listing check compares them
words() {
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --words > "$1"
}

# emit DIR: the current set's two C files
emit() {
	# shellcheck disable=SC2086
	"$HARNESS" $PARAMS --origin "$ORIGIN" --verified "$VERIFIED" --emit "$1"
}

# listing_matches WORDS: the current set's committed listing lists these words
listing_matches() {
	[ -f "$LIST" ] || return 1
	grep -E '^[0-9a-f]{8}: [0-9a-f]{8} ' "$LIST" | awk '{print "0x" $2}' > "$OUT/wlist"
	cmp -s "$1" "$OUT/wlist"
}

# disasm: the current set's listing
disasm() {
	words "$OUT/w-$PFX"
	# -m ctx: PGRAPH context-switching microcode; -V g80: the G80:G200
	# variant (envydis/ctx.c ctx_prep), which covers G92; -w: 32-bit words;
	# -n: no colour.
	"$ENVYDIS" -n -m ctx -V g80 -w < "$OUT/w-$PFX" > "$OUT/dis"
	# every word must decode to a known opcode. envydis marks an operand it
	# has no name for with "???": allowed only for the "flag N" fallback of
	# the flag table (flags nouveau calls UNKxx / XFER_SWITCH).
	if grep '???' "$OUT/dis" | grep -v -E ' (set|clear|jmp|waitfor) (not )?flag 0x[0-9a-f]+ \?\?\? (0x[0-9a-f]+ )?\[unknown operand\]$' | grep -q .; then
		grep '???' "$OUT/dis" >&2
		fail "envydis could not decode some words"
	fi
	n=$(grep -c -E '^[0-9a-f]{8}: ' "$OUT/dis")
	[ "$n" -eq "$(wc -l < "$OUT/w-$PFX")" ] || fail "envydis listed $n words, program has $(wc -l < "$OUT/w-$PFX")"
	ENVYREV=$(git -C "$(dirname "$ENVYDIS")" rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
	{
		echo "NV${CHIPSET#0x} ($UNITS, $NAME) PGRAPH context program, disassembled with envydis"
		echo
		echo "GENERATED by tools/gen/extract-ctxprog.sh - DO NOT EDIT. Verified on hardware: $VERIFIED."
		echo "program:  core/tests/ctxprog/gr_ctxprog_$PFX.c ${PFX}_ctxprog[] ($(wc -l < "$OUT/w-$PFX") words), harness $PARAMS"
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
	} > "$LIST"
	echo "extract-ctxprog: wrote ${LIST#"$ROOT"/} ($n words, all opcodes decoded)"
}

# digests FILE: the golden digests of every DIGESTS input into FILE
digests() {
	{
		echo "# Golden digests of nouveau's PGRAPH context program generator (ctxnv50.c),"
		echo "# GENERATED by tools/gen/extract-ctxprog.sh --digests - DO NOT EDIT."
		echo "# nouveau: $REPO @ $COMMIT, run by tools/gen/ctxprog/harness.c."
		echo "# core/tests/test_ctxprog.c checks core/grctx_nv50.c against each line."
		echo "# chipset, 0x1540, RAM type: the inputs. words: the program's length."
		echo "# size: the context in bytes. nonzero: the image's non-zero words."
		echo "# prog, image: SHA-256 of the program and of the whole default image,"
		echo "# each as 32-bit little-endian words."
		echo "# chipset units      ram   words size    nonzero prog image"
		# shellcheck disable=SC2086
		set -- $DIGESTS
		while [ $# -ge 3 ]; do
			a="--chipset $1 --units $2 --ram $3"
			# shellcheck disable=SC2086
			w=$("$HARNESS" $a --words | wc -l)
			# shellcheck disable=SC2086
			s=$("$HARNESS" $a --summary | awk '$1 == "context" && $2 == "size" { print $3; exit }')
			# shellcheck disable=SC2086
			nz=$("$HARNESS" $a --vals | wc -l)
			# shellcheck disable=SC2086
			hp=$("$HARNESS" $a --progbin | sha256sum | cut -d' ' -f1)
			# shellcheck disable=SC2086
			hi=$("$HARNESS" $a --imagebin | sha256sum | cut -d' ' -f1)
			printf '%s %s %-5s %5u 0x%05x %7u %s %s\n' "$1" "$2" "$3" "$w" "$s" "$nz" "$hp" "$hi"
			shift 3
		done
	} > "$1"
}

DISASM_HOWTO="build envytools (see docs/environment.md; ref/envytools/build/envydis/envydis) or point ENVYDIS at an envydis binary, then run: ENVYDIS=/path/to/envydis tools/gen/extract-ctxprog.sh --disasm"

case $mode in
gen)
	"$HARNESS" --emit-common "$REF"
	echo "extract-ctxprog: wrote core/tests/ctxprog/gr_ctxprog.h"
	digests "$DIGEST_FILE"
	echo "extract-ctxprog: wrote ${DIGEST_FILE#"$ROOT"/} ($(grep -vc '^#' "$DIGEST_FILE") inputs)"
	for set in $PROGRAMS; do
		program_set "$set"
		emit "$REF"
		# shellcheck disable=SC2086
		"$HARNESS" $PARAMS --summary
		echo "extract-ctxprog: wrote core/tests/ctxprog/gr_ctxprog_$PFX.c and .h"
		if [ -x "$ENVYDIS" ]; then
			disasm
		else
			words "$OUT/w-$PFX"
			if listing_matches "$OUT/w-$PFX"; then
				note "envydis not found at $ENVYDIS; ${LIST#"$ROOT"/} not regenerated, but it still lists the current program"
			else
				echo "extract-ctxprog: WARNING: the program changed and envydis was not found at $ENVYDIS," >&2
				echo "extract-ctxprog: WARNING: so ${LIST#"$ROOT"/} is now STALE and make test will fail." >&2
				echo "extract-ctxprog: WARNING: To fix: $DISASM_HOWTO" >&2
			fi
		fi
	done
	;;
--check)
	rm -rf "$OUT/check" "$OUT/check2"
	mkdir -p "$OUT/check" "$OUT/check2"
	"$HARNESS" --emit-common "$OUT/check"
	cmp "$OUT/check/gr_ctxprog.h" "$REF/gr_ctxprog.h" ||
		fail "core/tests/ctxprog/gr_ctxprog.h differs from a fresh regeneration; run make gen-ctxprog"
	# other NV50-family configurations, for "the parameters matter" below
	"$HARNESS" --chipset 0x84 --units 0x03030003 --words > "$OUT/w-nv84"
	"$HARNESS" --chipset 0x94 --units 0x030f000f --words > "$OUT/w-nv94"
	"$HARNESS" --chipset 0x92 --units 0x030700ff --words > "$OUT/w-nv92-3-partitions"
	for set in $PROGRAMS; do
		program_set "$set"
		emit "$OUT/check"
		for f in "gr_ctxprog_$PFX.c" "gr_ctxprog_$PFX.h"; do
			cmp "$OUT/check/$f" "$REF/$f" ||
				fail "core/tests/ctxprog/$f differs from a fresh regeneration; run make gen-ctxprog"
		done
		# a second run must be identical (no uninitialised state in the harness)
		emit "$OUT/check2"
		cmp -s "$OUT/check/gr_ctxprog_$PFX.c" "$OUT/check2/gr_ctxprog_$PFX.c" || fail "harness output is not deterministic"
		# the parameters matter: other configurations and the other sets
		# give other programs
		words "$OUT/w-$PFX"
		for o in "$OUT"/w-nv*; do
			[ "$o" = "$OUT/w-$PFX" ] && continue
			cmp -s "$OUT/w-$PFX" "$o" && fail "the program for ${o##*/w-} equals the $PFX program; harness ignores its inputs"
		done
		# the committed disassembly listing is for the committed program (strict)
		listing_matches "$OUT/w-$PFX" ||
			fail "${LIST#"$ROOT"/} does not list the current program. To fix: $DISASM_HOWTO"
	done
	# no committed program without a set
	for f in "$REF"/gr_ctxprog_*.c; do
		[ -f "$OUT/check/${f##*/}" ] || fail "core/tests/ctxprog/${f##*/} has no parameter set in PROGRAMS"
	done
	digests "$OUT/check/digests.txt"
	cmp "$OUT/check/digests.txt" "$DIGEST_FILE" ||
		fail "${DIGEST_FILE#"$ROOT"/} differs from a fresh regeneration; run make gen-ctxprog"
	echo "ctxprog: regenerated output matches core/tests/ctxprog/gr_ctxprog.h and gr_ctxprog_nv*.[ch] ($PROGRAMS); listings match; $(grep -vc '^#' "$DIGEST_FILE") golden digests match"
	;;
--harness)
	echo "$HARNESS"
	;;
--digests)
	digests "$DIGEST_FILE"
	echo "extract-ctxprog: wrote ${DIGEST_FILE#"$ROOT"/} ($(grep -vc '^#' "$DIGEST_FILE") inputs)"
	;;
--disasm)
	[ -x "$ENVYDIS" ] || fail "envydis not found at $ENVYDIS. $DISASM_HOWTO"
	for set in $PROGRAMS; do
		program_set "$set"
		disasm
	done
	;;
*)
	fail "unknown mode '$mode' (use no argument, --check, --digests, --disasm or --harness)"
	;;
esac
