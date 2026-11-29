#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""nvremote.py - the old name of tools/remote/rcremote.py, for old scripts.

The remote-control agent was called nvagent and its client nvremote.py
before the project was renamed rcagent. This file runs
tools/remote/rcremote.py with the same arguments, in place of this
process, after copying the old settings NVAGENT_HOST, NVAGENT_PORT,
NVAGENT_KEY_FILE, NVAGENT_KEY and NVAGENT_INPUT to their RCAGENT_* names
where those are not set. New scripts call rcremote.py.
"""
import os
import sys
from pathlib import Path

for name in ("HOST", "PORT", "KEY_FILE", "KEY", "INPUT"):
    old = os.environ.get("NVAGENT_" + name)
    if old is not None and "RCAGENT_" + name not in os.environ:
        os.environ["RCAGENT_" + name] = old
shim = Path(__file__).resolve().parent / "rcremote.py"
os.execv(sys.executable, [sys.executable, str(shim)] + sys.argv[1:])
