# tools/remote: driving a Windows 98 PC over the LAN

The remote-control tools live in their own repository, **nvagent**: the
agent `nvagent.exe` that runs on the Windows 98 PC (or in the VM), its
input VxD `nvinput.vxd` and the host client `nvremote.py`, with their
documentation (installing the agent, the key file, every verb, the
protocol, the input VxD's conventions and its VM test plan) in that
repository's `host/README.md`. They are not part of the driver and not
in its kit. What this directory keeps is the glue for this repository's
scripts; how remote control fits into the work is in
[docs/tools.md](../../docs/tools.md) "Remote control".

| File | What |
| --- | --- |
| `nvremote.py` | a shim: runs `$NVAGENT_DIR/host/nvremote.py` with the same arguments (default `NVAGENT_DIR`: `../nvagent` next to this repository; a relative path is taken from this repository's root), so every script that calls `python3 tools/remote/nvremote.py ...` works. Without the client it says where it looked and exits with 127 |
| `test_shim.py` | the shim's test: arguments and exit code pass through, a relative `NVAGENT_DIR`, the message when the client is missing (`make test`) |
| `winupdate.sh HOST KEYFILE` | puts the current build's `nv50.drv`, `nv50core.vxd`, `nv50hal.dll` and `nv50cpl.dll` on a PC that runs the agent and restarts it into them: each file that differs goes to `C:\NVUPD\` and into `C:\WINDOWS\WININIT.INI`'s `[rename]` section (Windows replaces the files in use at the next boot; staged lines already in the file are kept), also into `C:\NVLEGACY\`; then a restart through the agent, the wait for it (up to 5 minutes) and a check of the files. `BUILD=DIR` takes another build directory. Refuses while an NVLOG runs (a hidden console program holds up the shutdown, docs/environment.md 5.9). It does not carry `nv50gl.dll` |

**Setting up.** Clone or copy the nvagent repository next to this one
(or anywhere, with `NVAGENT_DIR`) and run `make` there (MinGW and Open
Watcom, as here) for `build/nvagent/nvagent.exe` and
`build/nvinput/nvinput.vxd`; `make win98` here then puts them into
`install/out/bench` and so onto the VM's `D:\BENCH`
(`tools/vm/package.sh`). The client needs only Python.
