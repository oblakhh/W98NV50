#!/bin/sh
# SPDX-License-Identifier: MIT
# install-display.sh DIR - install a display driver from an INF in DIR on
# the guest (e.g. 'd:\nv50') through Display Properties > Settings >
# Advanced > Adapter > Change > Have Disk, then confirm the restart. Drives
# the keyboard of a guest sitting idle on its desktop (snapshot p2-base:
# VBEMP); proven with drv16/nv50.inf, which matches the card's PCI id, so
# Windows asks no "closer match" question (vmdisp9x's generic INF needed a
# 'y' after the model list). Check afterwards with tools/vm/capshot.py.
# The key sequence was proven before the driver tab existed (tab32 adds a
# driver's tabs under Advanced, which may move the Adapter tab): recheck it
# on a snapshot before relying on it.
set -eu
DIR=${1:?usage: install-display.sh 'd:\\dir'}
V="$(dirname "$0")/vmctl.py"
w() { timeout "$1" tail -f /dev/null || true; }
$V keys ctrl-esc; w 2; $V keys r; w 3
$V type 'control desk.cpl\n'; w 8
$V keys ctrl-tab ctrl-tab ctrl-tab ctrl-tab ctrl-tab; w 2   # Settings
$V keys tab tab; w 1; $V keys ret; w 6                       # Advanced...
$V keys ctrl-tab; w 2; $V keys ret; w 5                      # Adapter > Change
$V keys ret; w 3; $V keys down; w 1; $V keys ret; w 6        # wizard: Next, "display a list", Next
$V keys alt-h; w 4                                           # Have Disk
$V type "$(printf '%s' "$DIR" | sed 's/\\/\\\\/g')"'\n'; w 6   # vmctl type reads \n etc.: double the backslashes
$V keys ret; w 6                                             # model list: OK
$V keys ret; w 12                                            # Next: copies files
$V keys ret; w 5                                             # Finish
$V keys tab tab; w 1; $V keys ret; w 3                       # adapter page: Close
$V keys tab; w 1; $V keys ret; w 5                           # Display Properties: Close
$V keys y                                                    # restart now
