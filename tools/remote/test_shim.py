#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_shim.py - tools/remote/nvremote.py hands over to $NVAGENT_DIR's client (`make test`).

Checks, with fake nvagent checkouts under $BUILD/test-shim (no network, no
nvagent repository needed): the arguments and the exit code pass through,
a relative NVAGENT_DIR is taken from the repository's root, and a missing
client gives exit code 127 and a message that names the path.
"""
import os
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
REPO = Path(__file__).resolve().parents[2]
SHIM = REPO / "tools/remote/nvremote.py"
work = REPO / os.environ.get("BUILD", "build") / "test-shim"
fake = work / "nvagent" / "host"
fake.mkdir(parents=True, exist_ok=True)
(fake / "nvremote.py").write_text("import sys\nprint('fake', ' '.join(sys.argv[1:]))\nsys.exit(7)\n")
failed = 0


def run(env_dir):
    env = dict(os.environ)
    env.pop("NVAGENT_DIR", None)
    if env_dir is not None:
        env["NVAGENT_DIR"] = str(env_dir)
    return subprocess.run([sys.executable, "-I", str(SHIM), "--host", "127.0.0.1", "ping"],
                          capture_output=True, text=True, env=env, cwd="/")


def expect(cond, what):
    global failed
    if not cond:
        failed += 1
        print(f"FAIL {what}")


r = run(work / "nvagent")
expect(r.returncode == 7 and r.stdout.strip() == "fake --host 127.0.0.1 ping",
       f"absolute NVAGENT_DIR: rc {r.returncode}, out {r.stdout!r}")
r = run(work.relative_to(REPO) / "nvagent")
expect(r.returncode == 7 and r.stdout.startswith("fake"), f"relative NVAGENT_DIR: rc {r.returncode}, out {r.stdout!r}")
r = run(work / "missing")
expect(r.returncode == 127 and str(work / "missing" / "host" / "nvremote.py") in r.stderr,
       f"missing client: rc {r.returncode}, err {r.stderr!r}")
if failed:
    print(f"test_shim: {failed} failure(s)")
    sys.exit(1)
print("test_shim: ok")
