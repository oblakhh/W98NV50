# tools/remote: driving a Windows 98 PC over the LAN

The remote-control tools live in their own repository, **rcagent**: the
agent `rcagent.exe` that runs on the Windows 98 PC (or in the VM), its
input VxD `rcinput.vxd` and the host client `rcremote.py`, with their
documentation (installing the agent, the key file, every verb, the
protocol, the input VxD and its limits) in that repository's
`docs/usage.md`, `docs/protocol.md` and `docs/design.md`. They are not
part of the driver and not in its kit. What this directory keeps is the
glue for this repository's scripts; how remote control fits into the
work is in [docs/tools.md](../../docs/tools.md) "Remote control".

| File | What |
| --- | --- |
| `rcremote.py` | a shim: runs `$RCAGENT_DIR/host/rcremote.py` with the same arguments (default `RCAGENT_DIR`: `../rcagent` next to this repository; a relative path is taken from this repository's root; the deprecated `NVAGENT_DIR` is read when `RCAGENT_DIR` is not set), so every script that calls `python3 tools/remote/rcremote.py ...` works. Without the client it says where it looked and exits with 127 |
| `nvremote.py` | the shim's old name, for old scripts: copies `NVAGENT_HOST`, `NVAGENT_PORT`, `NVAGENT_KEY_FILE`, `NVAGENT_KEY` and `NVAGENT_INPUT` to their `RCAGENT_*` names where those are not set and runs `rcremote.py` |
| `test_shim.py` | the shims' test: arguments and exit code pass through, a relative `RCAGENT_DIR`, the `NVAGENT_DIR` fallback, the message when the client is missing, the old name's settings (`make test`) |
| `winupdate.sh HOST KEYFILE` | puts the current build's `nv50.drv`, `nv50core.vxd`, `nv50hal.dll`, `nv50cpl.dll` and the OpenGL ICD `nv50gl.dll` on a PC that runs the agent and restarts it into them: each file that differs goes to `C:\NVUPD\` and into `C:\WINDOWS\WININIT.INI`'s `[rename]` section (Windows replaces the files in use at the next boot; staged lines already in the file are kept), also into `C:\NVLEGACY\`; then a restart through the agent, the wait for it (up to 5 minutes) and a check of the files. `BUILD=DIR` takes another build directory. Refuses while an NVLOG runs (a hidden console program holds up the shutdown, docs/environment.md 5.9). |

**Setting up.** Clone or copy the rcagent repository next to this one
(or anywhere, with `RCAGENT_DIR`) and run `make` there (MinGW and Open
Watcom, as here) for `build/rcagent/rcagent.exe` (with `rcagent.reg` and
`rcagent-remove.reg`) and `build/rcinput/rcinput.vxd`; `make win98` here
then puts them into `install/out/bench` and so onto the VM's `D:\BENCH`
(`tools/vm/package.sh`). The client needs only Python. Its settings come
from `--host`, `--port`, `--key` or the environment (`RCAGENT_HOST`,
`RCAGENT_PORT`, `RCAGENT_KEY_FILE`, default
`~/.config/rcagent/rcagent.key`, or `RCAGENT_KEY`, `RCAGENT_INPUT`).
