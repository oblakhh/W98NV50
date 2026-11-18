#!/bin/sh
# SPDX-License-Identifier: MIT
# capd-install.sh [--remove] - run tools/vm/capd.py as a systemd user service
# (nvlegacy-capd.service) from login, so the capture card's stream is always
# open (the dongle answers DDC only then) and capview.sh / capshot.py are
# its clients. No root: the unit goes to ~/.config/systemd/user.
#   journalctl --user -u nvlegacy-capd     what it did (clients, re-plugs)
#   systemctl --user stop nvlegacy-capd    free the device for another reader
REPO=$(cd "$(dirname "$0")/../.." && pwd)
UNIT=$HOME/.config/systemd/user/nvlegacy-capd.service
if [ "${1:-}" = --remove ]; then
    systemctl --user disable --now nvlegacy-capd.service
    rm -f "$UNIT"
    systemctl --user daemon-reload
    exit 0
fi
mkdir -p "$(dirname "$UNIT")"
cat > "$UNIT" <<UNIT
[Unit]
Description=nvlegacy: keep the capture card's stream open and share it (tools/vm/capd.py)

[Service]
ExecStart=/usr/bin/python3 $REPO/tools/vm/capd.py
Restart=always
RestartSec=2

[Install]
WantedBy=default.target
UNIT
systemctl --user daemon-reload
systemctl --user enable --now nvlegacy-capd.service
systemctl --user --no-pager status nvlegacy-capd.service | head -5
