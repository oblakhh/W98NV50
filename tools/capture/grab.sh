#!/bin/sh
# grab.sh <out.png> - one frame from the HDMI capture dongle on the GTS 250's output.
DEV=${CAPTURE_DEV:-/dev/video0}
exec ffmpeg -loglevel error -y -f v4l2 -i "$DEV" -frames:v 1 "${1:-frame.png}"
