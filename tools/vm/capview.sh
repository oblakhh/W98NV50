#!/bin/sh
# capview.sh - share the capture card: a live window for a person and the
# latest frame for tools, from one reader of the device.
#
#   capview.sh [--dev /dev/videoN] [--no-window]
#
# The MS2130 dongle (tools/vm/capshot.py) can be opened by one process at a
# time. This one ffmpeg reads it and copies the MJPEG frames, undecoded, to
#   - $CAP_DIR/latest.jpg (default $XDG_RUNTIME_DIR/nvlegacy-cap, a tmpfs),
#     rewritten atomically with every frame; capshot.py reads it instead of
#     the device while it is fresh (under 2 s old);
#   - ffplay, which shows them with the colour planes put back (the dongle
#     takes DVI's RGB for YCbCr: Y = G, Cb = B, Cr = R; the filter turns the
#     planes back into G, B, R, the same as capshot.py's decoding, bit for
#     bit, 2026-11-07).
# Stop it with q in the window or Ctrl-C.
DEV=/dev/video0
WINDOW=1
while [ $# -gt 0 ]; do
    case "$1" in
    --dev) DEV=$2; shift 2 ;;
    --no-window) WINDOW=0; shift ;;
    *) echo "usage: $0 [--dev /dev/videoN] [--no-window]" >&2; exit 2 ;;
    esac
done
DIR=${CAP_DIR:-${XDG_RUNTIME_DIR:-/tmp}/nvlegacy-cap}
mkdir -p "$DIR"
IN="-hide_banner -loglevel error -f v4l2 -input_format mjpeg -video_size 1920x1080 -framerate 30 -i $DEV"
FILE="-map 0:v -c:v copy -f image2 -update 1 -atomic_writing 1 -y $DIR/latest.jpg"
if [ "$WINDOW" = 0 ]; then
    exec ffmpeg $IN $FILE
fi
# shellcheck disable=SC2086
ffmpeg $IN $FILE -map 0:v -c:v copy -f mjpeg - |
    ffplay -hide_banner -loglevel error -fflags nobuffer -flags low_delay -framedrop \
        -window_title "GTS 250 (capture card)" -vf "format=yuvj444p,mergeplanes=0x000102:gbrp" -f mjpeg -
