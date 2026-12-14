#!/bin/sh
# SPDX-License-Identifier: MIT
# camshot.sh OUT.jpg [skip] - one frame from the webcam aimed at the GTS 250's
# monitor (stand-in for the HDMI capture dongle, docs/environment.md 5.14). Skips the
# first `skip` frames (default 60, about 2 s) so autofocus settles: a
# sharpness measure (Laplacian energy over DOS-box text, 2026-11-02) gave
# 121 after 3 frames, 178 after 15, ~210 after 30, 302-307 after 60 or 90,
# and at most 190 with any fixed focus_absolute. CAM=/dev/videoN.
set -eu
OUT=$1; SKIP=${2:-60}
# The C920 forgets its controls (seen after a USB reset): fixed exposure and
# continuous autofocus every time.
v4l2-ctl -d "${CAM:-/dev/video0}" -c auto_exposure=1 -c exposure_dynamic_framerate=0 2>/dev/null || true
v4l2-ctl -d "${CAM:-/dev/video0}" -c focus_automatic_continuous=1 2>/dev/null || true
v4l2-ctl -d "${CAM:-/dev/video0}" -c exposure_time_absolute="${CAM_EXPOSURE:-80}" 2>/dev/null || true
timeout 30 ffmpeg -hide_banner -loglevel error -f v4l2 -input_format mjpeg -video_size 1920x1080 \
    -i "${CAM:-/dev/video0}" -vf "select=gte(n\,$SKIP)" -frames:v 1 -update 1 -y "$OUT"
