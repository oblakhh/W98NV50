#!/bin/sh
# SPDX-License-Identifier: MIT
# capd-install.sh [--remove] - run tools/vm/capd.py as a systemd user service
# (w98nv50-capd.service) from login, so the capture card's stream is always
# open (the dongle answers DDC only then) and capview.sh / capshot.py are
# its clients. No root: the unit goes to ~/.config/systemd/user.
#   journalctl --user -u w98nv50-capd     what it did (clients, re-plugs)
#   systemctl --user stop w98nv50-capd    free the device for another reader
REPO=$(cd "$(dirname "$0")/../.." && pwd)
UNIT=$HOME/.config/systemd/user/w98nv50-capd.service
if [ "${1:-}" = --remove ]; then
    systemctl --user disable --now w98nv50-capd.service
    rm -f "$UNIT"
    systemctl --user daemon-reload
    exit 0
fi
mkdir -p "$(dirname "$UNIT")"
cat > "$UNIT" <<UNIT
[Unit]
Description=W98NV50: keep the capture card's stream open and share it (tools/vm/capd.py)

[Service]
ExecStart=/usr/bin/python3 $REPO/tools/vm/capd.py
Restart=always
RestartSec=2

[Install]
WantedBy=default.target
UNIT
systemctl --user daemon-reload
systemctl --user enable --now w98nv50-capd.service
systemctl --user --no-pager status w98nv50-capd.service | head -5
