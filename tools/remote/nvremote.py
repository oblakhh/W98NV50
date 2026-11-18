#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""nvremote.py - runs the nvagent repository's host client (a shim).

The remote-control tools (the Win98 agent nvagent.exe, its input VxD
nvinput.vxd and the host client nvremote.py) live in their own repository,
nvagent, since 2026-11-18. This file keeps the old path working for every
script that calls `python3 tools/remote/nvremote.py ...` (tools/vm/*.sh,
tools/remote/winupdate.sh, poststate.py, one-off scripts in tmp/ and other
local projects): it runs $NVAGENT_DIR/host/nvremote.py with the same
arguments, in place of this process, so output and exit codes are the
client's (nvagent's host/README.md).

NVAGENT_DIR: the nvagent checkout; default `../nvagent` next to this
repository; a relative path is taken from this repository's root. If the
client is not there, this prints how to get it and exits with 127.
"""
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
d = Path(os.environ.get("NVAGENT_DIR") or "../nvagent")
if not d.is_absolute():
    d = REPO / d
client = d / "host" / "nvremote.py"
if not client.is_file():
    sys.stderr.write(
        f"nvremote.py: the nvagent client is not at {client}\n"
        "  The remote-control tools are in their own repository, nvagent, since 2026-11-18.\n"
        "  Put a checkout next to this repository (../nvagent) or set NVAGENT_DIR to it\n"
        "  (docs/tools.md \"Remote control\").\n")
    sys.exit(127)
os.execv(sys.executable, [sys.executable, str(client)] + sys.argv[1:])
