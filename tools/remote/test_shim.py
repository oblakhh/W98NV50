#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_shim.py - tools/remote/rcremote.py hands over to $RCAGENT_DIR's client (`make test`).

Checks, with fake rcagent checkouts under $BUILD/test-shim (no network, no
rcagent repository needed): the arguments and the exit code pass through,
a relative RCAGENT_DIR is taken from the repository's root, the deprecated
NVAGENT_DIR is read when RCAGENT_DIR is not set, a missing client gives
exit code 127 and a message that names the path, and the old name
tools/remote/nvremote.py runs the same client with its NVAGENT_* settings
copied to RCAGENT_* (an RCAGENT_* setting wins).
"""
import os
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
REPO = Path(__file__).resolve().parents[2]
SHIM = REPO / "tools/remote/rcremote.py"
OLD = REPO / "tools/remote/nvremote.py"
work = REPO / os.environ.get("BUILD", "build") / "test-shim"
fake = work / "rcagent" / "host"
fake.mkdir(parents=True, exist_ok=True)
(fake / "rcremote.py").write_text(
    "import os, sys\n"
    "print('fake', ' '.join(sys.argv[1:]), os.environ.get('RCAGENT_PORT', '-'), os.environ.get('RCAGENT_KEY_FILE', '-'))\n"
    "sys.exit(7)\n")
failed = 0


def run(env_set, shim=SHIM):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RCAGENT_", "NVAGENT_"))}
    env.update({k: str(v) for k, v in env_set.items()})
    return subprocess.run([sys.executable, "-I", str(shim), "--host", "127.0.0.1", "ping"],
                          capture_output=True, text=True, env=env, cwd="/")


def expect(cond, what):
    global failed
    if not cond:
        failed += 1
        print(f"FAIL {what}")


r = run({"RCAGENT_DIR": work / "rcagent"})
expect(r.returncode == 7 and r.stdout.strip() == "fake --host 127.0.0.1 ping - -",
       f"absolute RCAGENT_DIR: rc {r.returncode}, out {r.stdout!r}")
r = run({"RCAGENT_DIR": work.relative_to(REPO) / "rcagent"})
expect(r.returncode == 7 and r.stdout.startswith("fake"), f"relative RCAGENT_DIR: rc {r.returncode}, out {r.stdout!r}")
r = run({"NVAGENT_DIR": work / "rcagent"})
expect(r.returncode == 7 and r.stdout.startswith("fake") and "deprecated" in r.stderr,
       f"NVAGENT_DIR fallback: rc {r.returncode}, out {r.stdout!r}, err {r.stderr!r}")
r = run({"RCAGENT_DIR": work / "rcagent", "NVAGENT_DIR": work / "missing"})
expect(r.returncode == 7 and r.stderr == "", f"RCAGENT_DIR over NVAGENT_DIR: rc {r.returncode}, err {r.stderr!r}")
r = run({"RCAGENT_DIR": work / "missing"})
expect(r.returncode == 127 and str(work / "missing" / "host" / "rcremote.py") in r.stderr,
       f"missing client: rc {r.returncode}, err {r.stderr!r}")
r = run({"RCAGENT_DIR": work / "rcagent", "NVAGENT_PORT": "9911", "NVAGENT_KEY_FILE": "/k"}, OLD)
expect(r.returncode == 7 and r.stdout.strip() == "fake --host 127.0.0.1 ping 9911 /k",
       f"nvremote.py with NVAGENT_*: rc {r.returncode}, out {r.stdout!r}")
r = run({"RCAGENT_DIR": work / "rcagent", "NVAGENT_PORT": "9911", "RCAGENT_PORT": "9922"}, OLD)
expect(r.returncode == 7 and r.stdout.strip() == "fake --host 127.0.0.1 ping 9922 -",
       f"nvremote.py, RCAGENT_PORT wins: rc {r.returncode}, out {r.stdout!r}")
if failed:
    print(f"test_shim: {failed} failure(s)")
    sys.exit(1)
print("test_shim: ok")
