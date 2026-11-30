#!/bin/sh
# SPDX-License-Identifier: MIT
# capview.sh - share the capture card: a live window for a person and the
# latest frame for tools, from one reader of the device.
#
#   capview.sh [--dev /dev/videoN] [--no-window] [--swap]
#
# Since 2026-11-15 that reader is normally tools/vm/capd.py, a user service
# from login (tools/vm/capd-install.sh): it keeps the stream open all the
# time and fans the frames out. capview.sh is then only a window on its
# stream, to start and close at will; --no-window has nothing to do. When
# capd does not run, capview.sh reads the device itself as described below.
#
# Start it BEFORE the VM: the MS2130 answers DDC (its EDID) only while its
# stream is open, and the VBIOS picks the digital output from the EDID at
# POST and at each mode set. Then the card treats it as an HDMI display
# and the colours arrive right (2026-11-08). Without the EDID the VBIOS
# drives the DAC only, or, when it did light TMDS, sends RGB the dongle
# takes for YCbCr: --swap puts those planes back in the window.
#
# The MS2130 dongle (tools/vm/capshot.py) can be opened by one process at a
# time. This one ffmpeg reads it and copies the MJPEG frames, undecoded, to
#   - $CAP_DIR/latest.jpg (default $XDG_RUNTIME_DIR/nvlegacy-cap, a tmpfs),
#     rewritten atomically with every frame; capshot.py reads it instead of
#     the device while it is fresh (under 2 s old);
#   - ffplay, which shows them (with --swap: the colour planes put back,
#     Y = G, Cb = B, Cr = R, the same as capshot.py's decoding of a swapped
#     frame, bit for bit, 2026-11-07).
# Stop it with q in the window or Ctrl-C.
#
# Unplugging the dongle ends the reader (ffmpeg: "No such device"); the
# window then closes (ffplay -autoexit) and, with a window, the script waits
# for $DEV to come back and starts both again, so the card answers DDC again
# without anyone restarting capview. Before 2026-11-15 the window stayed
# open on its last frame with no reader behind it: the stream was closed,
# the dongle stopped answering DDC and the test PC booted with port 1 empty.
DEV=/dev/video0
WINDOW=1
VF=null
while [ $# -gt 0 ]; do
    case "$1" in
    --dev) DEV=$2; shift 2 ;;
    --no-window) WINDOW=0; shift ;;
    --swap) VF="format=yuvj444p,mergeplanes=0x000102:gbrp"; shift ;;
    *) echo "usage: $0 [--dev /dev/videoN] [--no-window] [--swap]" >&2; exit 2 ;;
    esac
done
# one reader at a time: say who holds the device instead of ffmpeg's bare
# "Device or resource busy" (a headless capview of an agent, 2026-11-15)
DIR=${CAP_DIR:-${XDG_RUNTIME_DIR:-/tmp}/nvlegacy-cap}
SOCK=$DIR/stream.sock
# shellcheck disable=SC2086
if [ -S "$SOCK" ] && python3 -c 'import socket,sys; socket.socket(socket.AF_UNIX).connect(sys.argv[1])' "$SOCK" 2>/dev/null; then
    # capd.py holds the stream: be one of its clients. Closing this window
    # leaves the stream open; latest.jpg stays current without a window.
    if [ "$WINDOW" = 0 ]; then
        echo "capview.sh: capd holds the stream ($SOCK) and keeps $DIR/latest.jpg current; nothing to do" >&2
        exit 0
    fi
    ffmpeg -hide_banner -loglevel error -f mjpeg -framerate 30 -use_wallclock_as_timestamps 1 -fflags nobuffer \
        -probesize 32 -analyzeduration 0 -i "unix:$SOCK" -map 0:v -c:v copy -f nut - |
        ffplay -hide_banner -loglevel error -autoexit -fflags nobuffer -flags low_delay -framedrop -sync ext \
            -probesize 32 -analyzeduration 0 -window_title "GTS 250 (capture card)" -vf "$VF" -f nut -
    exit 0
fi
echo "capview.sh: capd is not running ($SOCK): reading $DEV directly (tools/vm/capd-install.sh starts it at login)" >&2
HOLD=$(fuser "$DEV" 2>/dev/null | tr -s ' ')
if [ -n "$HOLD" ]; then
    echo "capview.sh: $DEV is in use by:" >&2
    for p in $HOLD; do echo "  $p: $(tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | cut -c1-120)" >&2; done
    echo "capview.sh: stop that reader first (a headless capview: kill it; tools then read your window's latest.jpg)" >&2
    exit 1
fi
mkdir -p "$DIR"
IN="-hide_banner -loglevel error -f v4l2 -input_format mjpeg -video_size 1920x1080 -framerate 30 -i $DEV"
FILE="-map 0:v -c:v copy -f image2 -update 1 -atomic_writing 1 -y $DIR/latest.jpg"
if [ "$WINDOW" = 0 ]; then
    exec ffmpeg $IN $FILE
fi
# shellcheck disable=SC2086
# The frames go to ffplay in NUT, still undecoded, so they keep their
# capture timestamps: a raw MJPEG stream has none, ffplay then played it at
# its default 25 fps against the dongle's 30, the pipe filled, ffmpeg
# blocked and the capture queue backed up: about 0.9 s from a mouse move in
# the VM to the window and to latest.jpg, while the guest drew the pointer
# within 36 ms (2026-11-08). -sync ext and -framedrop let ffplay drop a
# late frame instead of falling behind.
ERR=$DIR/reader.err
while :; do
    : > "$ERR"
    ffmpeg $IN $FILE -map 0:v -c:v copy -f nut - 2>"$ERR" |
        ffplay -hide_banner -loglevel error -autoexit -fflags nobuffer -flags low_delay -framedrop -sync ext \
            -probesize 32 -analyzeduration 0 -window_title "GTS 250 (capture card)" -vf "$VF" -f nut -
    cat "$ERR" >&2
    # the window closed. By the person (q, the close box: the reader then
    # fails on the pipe) or because the reader lost the device: only then go on.
    grep -q -i -E "no such device|no such file or directory" "$ERR" || exit 0
    echo "capview.sh: $(date +%T): the capture card went away; waiting for $DEV" >&2
    until [ -c "$DEV" ] && [ -z "$(fuser "$DEV" 2>/dev/null)" ]; do sleep 1; done
    sleep 2
    echo "capview.sh: $(date +%T): $DEV is back; reading it again" >&2
done
