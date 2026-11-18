#!/bin/sh
# SPDX-License-Identifier: MIT
# run3dm.sh NAME - the full 3DMark2001 SE default benchmark in the VM.
#
# Starts 3DMark2001 SE from its desktop shortcut (Start > Run), clicks "Run
# 3DMark", waits up to 30 minutes for the result window, and leaves in $OUT:
#   NAME-score.png  the result window (the score)
#   NAME-det.png    the details page (every test's result)
#   NAME-sum.png    the score and the details cut out and stacked
# then closes 3DMark. Read the score from NAME-sum.png.
#
# Before a run: desktop 1024x768. The script sets vsync off and no frame
# limit itself (NVSET.EXE through nvagent, not through COMMAND.COM: a DOS box
# can hit the VM's video BIOS fault) and prints the VxD's settings line;
# check FSAA and anisotropy there (application). A test killed in the middle
# of a settings sweep leaves its case's settings in the registry (2026-11-15:
# vsync application with a 30 fps limit gave 3299 instead of about 23300). Keep
# the host quiet (docs/testing.md 4.3: host load moves scores 5-12 %), no
# capview window open (the capd service keeps the stream open headless;
# without capd: capview.sh --no-window). Clicks are in
# desktop pixels (PS/2 mouse, vmctl.py click). The capture geometry is where
# the 1024x768 desktop sits in the capture card's 1920x1080 frame:
# CAP_X0/CAP_Y0/CAP_K, default 240, 0, 1.40625 (scaled to 1440x1080);
# centred unscaled: 448, 156, 1.
# SHOT=fb reads the desktop out of VRAM instead (fbdump.py through the
# VxD's BAR1 window, from the boot's serial log: `bar1: ... -> linear` and
# the last `screen: gen N: Windows', WxHx32 pitch P at VRAM X`, else the last
# `MODE_SET -> 0: WxHx32 pitch P at VRAM X` of an older build), for when the
# capture card is not on the VM's card; the geometry is then 0, 0, 1.
. "$(dirname "$0")/vm.conf"
[ $# -eq 1 ] || { echo "usage: $0 NAME" >&2; exit 2; }
cd "$REPO" || exit 1
X0=${CAP_X0:-240}; Y0=${CAP_Y0:-0}; K=${CAP_K:-1.40625}
if [ "${SHOT:-cap}" = fb ]; then
    X0=0; Y0=0; K=1
    LIN=$(grep -a -o 'bar1: phys [0-9a-f]* size [0-9]* MB -> linear [0-9a-f]*' "$SERIAL" | tail -1 | awk '{print $NF}')
    SCR=$(grep -a -o "screen: gen [0-9]*: Windows', [0-9x]*32 pitch [0-9]* at VRAM [0-9a-f]*" "$SERIAL" | tail -1)
    # builds before phase 8's SCREEN_SET (G4) log only the mode set's line
    [ -n "$SCR" ] || SCR=$(grep -a -o "MODE_SET -> 0: [0-9x]*32 pitch [0-9]* at VRAM [0-9a-f]*" "$SERIAL" | tail -1 |
                           sed -E "s/MODE_SET -> 0: /screen: Windows', /")
    W=$(echo "$SCR" | sed -E 's/.*Windows., ([0-9]+)x([0-9]+)x32.*/\1/'); H=$(echo "$SCR" | sed -E 's/.*Windows., ([0-9]+)x([0-9]+)x32.*/\2/')
    P=$(echo "$SCR" | sed -E 's/.* pitch ([0-9]+) .*/\1/'); VA=$(echo "$SCR" | sed -E 's/.* at VRAM ([0-9a-f]+)$/\1/')
    [ -n "$LIN" ] && [ -n "$W" ] && [ -n "$VA" ] || { echo "run3dm.sh: SHOT=fb: no bar1/screen line in $SERIAL" >&2; exit 1; }
    FB=$(printf '%x' $((0x$LIN + 0x$VA)))
    SHOTCMD="python3 tools/vm/fbdump.py $FB $W $H $P 32"
    # the score dialog where 3DMark puts it on a 1024x768 desktop: its title
    # bar's navy at (170, 215), its grey face at (175, 240) and (575, 488)
    DONE="p=im.getpixel((170,215)); q=im.getpixel((175,240)); r=im.getpixel((575,488)); ok=p[0]<10 and p[1]<10 and 110<p[2]<150 and q==(192,192,192) and r==(192,192,192)"
else
    SHOTCMD="python3 tools/vm/capshot.py"
    DONE="p=im.getpixel((int($X0+22*$K),int($Y0+14*$K))); ok=abs(p[1]-162)<12 and p[0]<20"
fi
shot() { $SHOTCMD "$1"; }
V="python3 tools/vm/vmctl.py"; N=$1; S=$OUT
mkdir -p "$S"
R="python3 tools/remote/nvremote.py --host 127.0.0.1 --port ${NVAGENT_PORT:-9898}"
$R run --wait --timeout 30 'D:\BENCH\NVSET.EXE vsync off' >/dev/null && $R run --wait --timeout 30 'D:\BENCH\NVSET.EXE fps none' >/dev/null \
    || { echo "run3dm.sh: NVSET through nvagent failed" >&2; exit 1; }
sleep 1; grep -a 'settings: SET gen' "$SERIAL" | tail -1
$V hmp "mouse_set 2" >/dev/null
$V keys ctrl-esc; sleep 2; $V keys r; sleep 3; $V type '"C:\\WINDOWS\\DESKTOP\\3DMark2001 SE.lnk"'; $V keys ret; sleep 40
$V click 576 506; sleep 300
# the result window: its title bar's green at (22, 14)
timeout 1800 sh -c "until $SHOTCMD $S/$N-score.png >/dev/null 2>&1 && python3 -c \"
from PIL import Image; im=Image.open('$S/$N-score.png').convert('RGB'); $DONE; import sys; sys.exit(0 if ok else 1)\"; do sleep 20; done" \
  || { echo "run3dm.sh: no result window within 30 minutes"; exit 1; }
sleep 3; shot $S/$N-score.png >/dev/null 2>&1
$V click 612 369; sleep 4; $V click 500 400; sleep 1; for i in 1 2 3; do $V keys pgdn; sleep 1; done
shot $S/$N-det.png >/dev/null 2>&1
python3 -c "
from PIL import Image
X0,Y0,K=$X0,$Y0,$K
def box(x0,y0,x1,y1): return tuple(int(v) for v in (X0+x0*K,Y0+y0*K,X0+x1*K,Y0+y1*K))
a=Image.open('$S/$N-score.png').crop(box(180,380,500,440)); b=Image.open('$S/$N-det.png').crop(box(275,215,725,520))
s=Image.new('RGB',(max(a.width,b.width),a.height+b.height+5),(255,255,255)); s.paste(a,(0,0)); s.paste(b,(0,a.height+5)); s.save('$S/$N-sum.png')"
$V click 707 545; sleep 2; $V click 612 496; sleep 2; $V keys alt-f4; sleep 4
echo "run3dm.sh: $S/$N-sum.png"
