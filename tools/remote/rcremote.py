#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""rcremote.py - runs the rcagent repository's host client (a shim).

The remote-control tools (the Win98 agent rcagent.exe, its input VxD
rcinput.vxd and the host client rcremote.py) live in their own repository,
rcagent. This file lets this repository's scripts call
`python3 tools/remote/rcremote.py ...` (tools/vm/*.sh,
tools/remote/winupdate.sh, poststate.py): it runs
$RCAGENT_DIR/host/rcremote.py with the same arguments, in place of this
process, so output and exit codes are the client's (rcagent's
docs/usage.md). tools/remote/nvremote.py is the old name, kept for old
scripts.

RCAGENT_DIR: the rcagent checkout; default `../rcagent` next to this
repository; a relative path is taken from this repository's root.
NVAGENT_DIR is read when RCAGENT_DIR is not set (deprecated). If the
client is not there, this prints how to get it and exits with 127.
"""
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
d = os.environ.get("RCAGENT_DIR")
if not d and os.environ.get("NVAGENT_DIR"):
    d = os.environ["NVAGENT_DIR"]
    sys.stderr.write("rcremote.py: NVAGENT_DIR is deprecated, set RCAGENT_DIR\n")
d = Path(d or "../rcagent")
if not d.is_absolute():
    d = REPO / d
client = d / "host" / "rcremote.py"
if not client.is_file():
    sys.stderr.write(
        f"rcremote.py: the rcagent client is not at {client}\n"
        "  The remote-control tools are in their own repository, rcagent.\n"
        "  Put a checkout next to this repository (../rcagent) or set RCAGENT_DIR to it\n"
        "  (docs/tools.md \"Remote control\").\n")
    sys.exit(127)
os.execv(sys.executable, [sys.executable, str(client)] + sys.argv[1:])
