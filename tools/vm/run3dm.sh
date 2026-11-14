#!/bin/sh
# run3dm.sh NAME - the full 3DMark2001 SE default benchmark in the VM.
#
# Starts 3DMark2001 SE from its desktop shortcut (Start > Run), clicks "Run
# 3DMark", waits up to 30 minutes for the result window, and leaves in $OUT:
#   NAME-score.png  the result window (the score)
#   NAME-det.png    the details page (every test's result)
#   NAME-sum.png    the score and the details cut out and stacked
# then closes 3DMark. Read the score from NAME-sum.png.
#
# Before a run: desktop 1024x768, check the driver settings with
# D:\BENCH\NVSET.EXE (vsync off, frame limit none, FSAA application), keep
# the host quiet (docs/testing.md 4.3: host load moves scores 5-12 %), the
# capture reader running headless (capview.sh --no-window). Clicks are in
# desktop pixels (PS/2 mouse, vmctl.py click). The capture geometry is where
# the 1024x768 desktop sits in the capture card's 1920x1080 frame:
# CAP_X0/CAP_Y0/CAP_K, default 240, 0, 1.40625 (scaled to 1440x1080);
# centred unscaled: 448, 156, 1.
. "$(dirname "$0")/vm.conf"
[ $# -eq 1 ] || { echo "usage: $0 NAME" >&2; exit 2; }
cd "$REPO" || exit 1
X0=${CAP_X0:-240}; Y0=${CAP_Y0:-0}; K=${CAP_K:-1.40625}
V="python3 tools/vm/vmctl.py"; N=$1; S=$OUT
mkdir -p "$S"
$V hmp "mouse_set 2" >/dev/null
$V keys ctrl-esc; sleep 2; $V keys r; sleep 3; $V type '"C:\\WINDOWS\\DESKTOP\\3DMark2001 SE.lnk"'; $V keys ret; sleep 40
$V click 576 506; sleep 300
# the result window: its title bar's green at (22, 14)
timeout 1800 sh -c "until python3 tools/vm/capshot.py $S/$N-score.png >/dev/null 2>&1 && python3 -c \"
from PIL import Image; im=Image.open('$S/$N-score.png').convert('RGB'); p=im.getpixel((int($X0+22*$K),int($Y0+14*$K))); import sys; sys.exit(0 if abs(p[1]-162)<12 and p[0]<20 else 1)\"; do sleep 20; done" \
  || { echo "run3dm.sh: no result window within 30 minutes"; exit 1; }
sleep 3; python3 tools/vm/capshot.py $S/$N-score.png >/dev/null 2>&1
$V click 612 369; sleep 4; $V click 500 400; sleep 1; for i in 1 2 3; do $V keys pgdn; sleep 1; done
python3 tools/vm/capshot.py $S/$N-det.png >/dev/null 2>&1
python3 -c "
from PIL import Image
X0,Y0,K=$X0,$Y0,$K
def box(x0,y0,x1,y1): return tuple(int(v) for v in (X0+x0*K,Y0+y0*K,X0+x1*K,Y0+y1*K))
a=Image.open('$S/$N-score.png').crop(box(180,380,500,440)); b=Image.open('$S/$N-det.png').crop(box(275,215,725,520))
s=Image.new('RGB',(max(a.width,b.width),a.height+b.height+5),(255,255,255)); s.paste(a,(0,0)); s.paste(b,(0,a.height+5)); s.save('$S/$N-sum.png')"
$V click 707 545; sleep 2; $V click 612 496; sleep 2; $V keys alt-f4; sleep 4
echo "run3dm.sh: $S/$N-sum.png"
