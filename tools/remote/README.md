# tools/remote: driving a Windows 98 PC over the LAN

Here you find the glue between this repository's scripts and RCAGENT, the
remote-control tool for Windows 98 machines in its own repository
([github.com/oblakhh/RCAGENT](https://github.com/oblakhh/RCAGENT)). The
agent, its input VxD and the host client, with their documentation, are
there. They are not part of the driver and not in its kit. How this
project sets RCAGENT up and uses it is in
[docs/environment.md](../../docs/environment.md) 5.17, how the scripts
fit together in [docs/tools.md](../../docs/tools.md) "Remote control".

| File | What |
| --- | --- |
| `rcremote.py` | a shim: runs `$RCAGENT_DIR/host/rcremote.py` with the same arguments (default `RCAGENT_DIR`: `../rcagent` next to this repository. A relative path is taken from this repository's root, and the deprecated `NVAGENT_DIR` is read when `RCAGENT_DIR` is not set), so every script that calls `python3 tools/remote/rcremote.py ...` works. Without the client it says where it looked and exits with 127 |
| `nvremote.py` | the shim's old name, for old scripts: copies `NVAGENT_HOST`, `NVAGENT_PORT`, `NVAGENT_KEY_FILE`, `NVAGENT_KEY` and `NVAGENT_INPUT` to their `RCAGENT_*` names where those are not set and runs `rcremote.py` |
| `test_shim.py` | the shims' test: arguments and exit code pass through, a relative `RCAGENT_DIR`, the `NVAGENT_DIR` fallback, the message when the client is missing, the old name's settings (`make test`) |
| `winupdate.sh HOST KEYFILE` | puts the current build's `nv50.drv`, `nv50core.vxd`, `nv50hal.dll`, `nv50cpl.dll` and the OpenGL ICD `nv50gl.dll` on a PC that runs the agent and restarts it into them: each file that differs goes to `C:\NVUPD\` and into `C:\WINDOWS\WININIT.INI`'s `[rename]` section (Windows replaces the files in use at the next boot, and staged lines already in the file are kept), also into `C:\W98NV50\`. Then a restart through the agent, the wait for it (up to 5 minutes) and a check of the files. `BUILD=DIR` takes another build directory. Refuses while an NVLOG runs (a hidden console program holds up the shutdown, docs/environment.md 5.9). |

**Setting up**: docs/environment.md 5.17. The client's own options,
settings and exit codes: RCAGENT's docs/usage.md "The host client".
