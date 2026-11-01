#!/bin/sh
# camshot.sh OUT.jpg [skip] - one frame from the webcam aimed at the GTS 250's
# monitor (stand-in for the HDMI capture dongle, docs/SETUP.md §1). Skips the
# first `skip` frames (default 15) so auto exposure settles. CAM=/dev/videoN.
set -eu
OUT=$1; SKIP=${2:-15}
# The C920 forgets its controls (seen after a USB reset): fixed exposure every time.
v4l2-ctl -d "${CAM:-/dev/video0}" -c auto_exposure=1 -c exposure_dynamic_framerate=0 2>/dev/null || true
v4l2-ctl -d "${CAM:-/dev/video0}" -c exposure_time_absolute="${CAM_EXPOSURE:-80}" 2>/dev/null || true
timeout 30 ffmpeg -hide_banner -loglevel error -f v4l2 -input_format mjpeg -video_size 1920x1080 \
    -i "${CAM:-/dev/video0}" -vf "select=gte(n\,$SKIP)" -frames:v 1 -update 1 -y "$OUT"
