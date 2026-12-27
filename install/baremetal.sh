#!/bin/sh
# SPDX-License-Identifier: MIT
# baremetal.sh - the kit for installing W98NV50 on a real PC
# (INSTALL.md), from what `make win98` built: `make baremetal`.
#   install/out/baremetal/W98NV50/       the folder to copy to the PC (8.3 names)
#   install/out/W98NV50-<version>.zip    the same folder as one file; the
#                                        name and the version are the
#                                        release's (core/include/nv50core/version.h)
#   install/out/NV50INFO-<version>.zip   the kit's CARDINFO folder alone, for
#                                        the owner of a card the driver does
#                                        not support yet
# Text files get CR LF line ends (Notepad, the DOS prompt). The user documents
# go in as plain text: the root README.md as README.TXT (down to its kit-end
# marker), INSTALL.md as INSTALL.TXT, GAMES.md as GAMES.TXT, SETTINGS.md as
# SETTINGS.TXT, TROUBLESHOOTING.md as TROUBLE.TXT and RELEASE-NOTES.md as
# RELNOTES.TXT. doc() names them by their kit names in the text, writes a
# Markdown link as its text and leaves pictures out. LICENSE goes in as
# LICENSE.TXT, drv16/LICENSE.vmdisp9x as
# VMDISP9X.TXT and drv16/LICENSE.boxv9x as BOXV9X.TXT (NV50.DRV holds
# vmdisp9x's and boxv9x's code, and their MIT notices go with every copy,
# drv16/FORKED.md), core/LICENSE.nouveau as NOUVEAU.TXT (the notices of the
# nouveau code NV50CORE.VXD holds). CARDINFO\ is the card-information
# program, also zipped alone (below). TRY\NV50TRY.INF is the second INF, for
# the cards the driver is not confirmed on (INSTALL.TXT section 10):
# tools/gen/tryinf.py makes it from drv16/nv50.inf and core/board.c, and it
# takes the driver's files from the kit's folder, one up. Every name in the
# kit is 8.3 in capitals, and the user documents, INFs, .REG and .BAT
# files are plain ASCII (checked). Not in the kit: nvinfo (it loads a second copy of
# the VxD from its own folder), the VM test tools (they log to port 0xE9,
# which nothing reads on a PC), nv50cpl.reg (its Class\Display\0002 is
# the VM's key; the INF registers the tab on any machine), and the
# remote-control tools (the rcagent repository; inputtest, their check).
set -e
cd "$(dirname "$0")/.."
B=build/win98
OUT=install/out/baremetal
K=$OUT/W98NV50
VER=$(sed -n 's/^#define W98NV50_VERSION_STR *"\([^"]*\)".*/\1/p' core/include/nv50core/version.h)
[ -n "$VER" ] || { echo "baremetal.sh: no W98NV50_VERSION_STR in core/include/nv50core/version.h"; exit 1; }
NAME=$(sed -n 's/^#define W98NV50_NAME_STR *"\([^"]*\)".*/\1/p' core/include/nv50core/version.h)
[ -n "$NAME" ] || { echo "baremetal.sh: no W98NV50_NAME_STR in core/include/nv50core/version.h"; exit 1; }
ZIP=install/out/$NAME-$VER.zip
CZIP=install/out/NV50INFO-$VER.zip
rm -rf "$OUT" install/out/*-"$VER".zip   # also this version's zips of earlier names
mkdir -p "$K"

bin() {     # source, name in the kit
  if [ -f "$1" ]; then cp "$1" "$K/$2"; else echo "baremetal.sh: missing $1 (run make win98)"; exit 1; fi
}
txt() {     # source, name in the kit: CR LF line ends
  sed 's/\r*$/\r/' "$1" > "$K/$2"
}
doc() {     # a user document (Markdown), name in the kit
  sed -e '/^!\[/d' -e '/^```/d' \
      -e 's/\[\([^]]*\)\](\(https\{0,1\}:[^)]*\))/\1 (\2)/g' \
      -e 's/\[[^]]*\](README\.md[^)]*)/README.TXT/g' \
      -e 's/\[[^]]*\](INSTALL\.md[^)]*)/INSTALL.TXT/g' \
      -e 's/\[[^]]*\](GAMES\.md[^)]*)/GAMES.TXT/g' \
      -e 's/\[[^]]*\](SETTINGS\.md[^)]*)/SETTINGS.TXT/g' \
      -e 's/\[[^]]*\](TROUBLESHOOTING\.md[^)]*)/TROUBLE.TXT/g' \
      -e 's/\[[^]]*\](RELEASE-NOTES\.md[^)]*)/RELNOTES.TXT/g' \
      -e 's/\[[^]]*\](LICENSE)/LICENSE.TXT/g' \
      -e 's/\[\([^]]*\)\]([^)]*)/\1/g' \
      -e 's/README\.md/README.TXT/g' -e 's/INSTALL\.md/INSTALL.TXT/g' \
      -e 's/GAMES\.md/GAMES.TXT/g' -e 's/SETTINGS\.md/SETTINGS.TXT/g' \
      -e 's/TROUBLESHOOTING\.md/TROUBLE.TXT/g' -e 's/RELEASE-NOTES\.md/RELNOTES.TXT/g' \
      "$1" | cat -s > "$OUT/doc.tmp"
  if LC_ALL=C grep -n '[^ -~]' "$OUT/doc.tmp"; then echo "baremetal.sh: $1 has characters outside ASCII (above)"; exit 1; fi
  txt "$OUT/doc.tmp" "$2"
  rm -f "$OUT/doc.tmp"
}

bin $B/drv16/nv50.drv       NV50.DRV
bin $B/vxd/nv50core.vxd     NV50CORE.VXD
bin $B/hal32/nv50hal.dll    NV50HAL.DLL
bin $B/tab32/nv50cpl.dll    NV50CPL.DLL
bin $B/gl32/nv50gl.dll      NV50GL.DLL
bin $B/nvlog/nvlog.exe      NVLOG.EXE
bin $B/nvset/nvset.exe      NVSET.EXE
# the test programs (their lines go into the log ring on a PC; NVLOG collects them)
mkdir -p "$K/BENCH"
for t in ddtest d3dtest d3d8test gltest gdibench dispprobe xmmtest glprobe regpeek; do
  T=$(echo $t | tr a-z A-Z)
  [ $t = dispprobe ] && T=DISPROBE    # 8.3 names only (dispprobe has nine letters)
  bin $B/$t/$t.exe BENCH/$T.EXE
done
# the BIOS's PCI state from DOS (tools/dos/pcidump; INSTALL.TXT section 2)
tools/dos/pcidump/build.sh >/dev/null
bin build/dos/pcidump/PCIDUMP.EXE BENCH/PCIDUMP.EXE
# a DOS program in mode 13h and VBE 0101h, for the full-screen DOS box (tools/dos/vgatest)
tools/dos/vgatest/build.sh >/dev/null
bin build/dos/vgatest/VGATEST.EXE BENCH/VGATEST.EXE
# a DOS program in a VBE linear-framebuffer mode (tools/dos/lfbtest), 32-bit:
# DOS/32A bound in, its license next to it
tools/dos/lfbtest/build.sh >/dev/null
bin build/dos/lfbtest/LFBTEST.EXE BENCH/LFBTEST.EXE
txt build/dos/lfbtest/DOS32A.TXT BENCH/DOS32A.TXT
# what a DOS game's timing and page flips meet (tools/dos/vbepace), 32-bit, DOS/32A bound in
tools/dos/vbepace/build.sh >/dev/null
bin build/dos/vbepace/VBEPACE.EXE BENCH/VBEPACE.EXE
# the card-information program for a card the driver does not support yet
# (tools/dos/nv50info), 32-bit DOS, DOS/32A bound in: CARDINFO\ with its
# README.TXT (install/cardinfo.txt), DOS32A.TXT, and the notices of the code
# it holds (LICENSE.TXT, and NOUVEAU.TXT for core/'s VBIOS, clock and fan code),
# so the folder stands alone as NV50INFO-<version>.zip
tools/dos/nv50info/build.sh >/dev/null
mkdir -p "$K/CARDINFO"
bin build/dos/nv50info/NV50INFO.EXE CARDINFO/NV50INFO.EXE
txt build/dos/nv50info/DOS32A.TXT CARDINFO/DOS32A.TXT
if LC_ALL=C grep -n '[^ -~]' install/cardinfo.txt; then echo "baremetal.sh: install/cardinfo.txt has characters outside ASCII (above)"; exit 1; fi
txt install/cardinfo.txt    CARDINFO/README.TXT
txt LICENSE                 CARDINFO/LICENSE.TXT
txt core/LICENSE.nouveau    CARDINFO/NOUVEAU.TXT
# the INFs: plain ASCII, the second one in its own folder (tools/gen/tryinf.py)
mkdir -p "$K/TRY"
python3 -I tools/gen/tryinf.py "$OUT/tryinf.tmp"
for f in drv16/nv50.inf "$OUT/tryinf.tmp"; do
  if LC_ALL=C grep -n '[^ -~]' "$f"; then echo "baremetal.sh: $f has characters outside ASCII (above)"; exit 1; fi
done
txt drv16/nv50.inf          NV50.INF
txt "$OUT/tryinf.tmp"       TRY/NV50TRY.INF
rm -f "$OUT/tryinf.tmp"
txt install/install.bat     INSTALL.BAT
txt install/vgamode.reg     VGAMODE.REG
txt install/nv50mode.reg    NV50MODE.REG
txt install/vgamode.bat     VGAMODE.BAT
txt install/nv50mode.bat    NV50MODE.BAT
txt install/logcom1.reg     LOGCOM1.REG
txt install/logauto.reg     LOGAUTO.REG
txt install/minivdd0.reg    MINIVDD0.REG
txt install/minivdd1.reg    MINIVDD1.REG
txt install/dosflip0.reg    DOSFLIP0.REG
txt install/dosretr0.reg    DOSRETR0.REG
txt install/lfbwc0.reg      LFBWC0.REG
txt install/lfbwc1.reg      LFBWC1.REG
txt install/shadow0.reg     SHADOW0.REG
txt install/shadow1.reg     SHADOW1.REG
txt install/remove.reg      REMOVE.REG
# README.TXT is the root README.md down to its kit-end marker (the rest is for people who build it)
grep -q '^<!-- kit-end' README.md || { echo "baremetal.sh: README.md has no kit-end marker"; exit 1; }
sed '/^<!-- kit-end/,$d' README.md | sed -e :a -e '/^\n*$/{$d;N;ba' -e '}' > "$OUT/readme.tmp"
doc "$OUT/readme.tmp"       README.TXT
rm -f "$OUT/readme.tmp"
doc INSTALL.md              INSTALL.TXT
doc GAMES.md                GAMES.TXT
doc SETTINGS.md             SETTINGS.TXT
doc TROUBLESHOOTING.md      TROUBLE.TXT
doc RELEASE-NOTES.md        RELNOTES.TXT
txt LICENSE                 LICENSE.TXT
txt drv16/LICENSE.vmdisp9x  VMDISP9X.TXT
txt drv16/LICENSE.boxv9x    BOXV9X.TXT
txt core/LICENSE.nouveau    NOUVEAU.TXT
# KIT_STAMPED: the only changes are those of .github/stamp.sh (build.yaml)
{
  printf '%s %s, built %s\n' "$NAME" "$VER" "$(date '+%Y-%m-%d %H:%M')"
  printf 'commit %s%s\n' "$(git rev-parse --short=8 HEAD 2>/dev/null || echo unknown)" \
    "$([ -n "${KIT_STAMPED:-}" ] || git diff --quiet HEAD -- 2>/dev/null || echo ' (with uncommitted changes)')"
} | sed 's/$/\r/' > "$K/VERSION.TXT"

# 8.3 names in capitals only (a CD-R, a FAT stick and the DOS prompt keep them)
bad=$(cd "$K" && find . -mindepth 1 | sed 's|^\./||' | tr '/' '\n' | sort -u | grep -v -E '^[A-Z0-9_-]{1,8}(\.[A-Z0-9_-]{1,3})?$' || true)
[ -z "$bad" ] || { echo "baremetal.sh: names in the kit that are not 8.3 in capitals: $bad"; exit 1; }
# the INFs, .REG and .BAT files: plain ASCII (CR LF aside). doc() checks the
# user documents; the license notices are copied as their authors wrote them
for f in $(cd "$K" && find . -type f \( -name '*.INF' -o -name '*.REG' -o -name '*.BAT' \)); do
  if LC_ALL=C tr -d '\r' < "$K/$f" | LC_ALL=C grep -n '[^ -~]' >/dev/null; then
    echo "baremetal.sh: $f has characters outside ASCII"; exit 1
  fi
done

if command -v zip >/dev/null 2>&1; then
  (cd "$OUT" && zip -q -r -X "../$(basename "$ZIP")" W98NV50)
  (cd "$K" && zip -q -r -X "../../$(basename "$CZIP")" CARDINFO)
else
  python3 -I -m zipfile -c "$ZIP" "$K"
  python3 -I -m zipfile -c "$CZIP" "$K/CARDINFO"
fi
echo "bare-metal kit: $K ($(ls "$K" | tr '\n' ' '))"
echo "                $K/TRY ($(ls "$K/TRY" | tr '\n' ' '))"
echo "                $ZIP"
echo "                $CZIP ($(ls "$K/CARDINFO" | tr '\n' ' '))"
