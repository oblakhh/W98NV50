# tools/remote — driving a Win98 PC over the LAN

The remote-control tools are in their own repository, **nvagent**, since
2026-11-18: the agent `nvagent.exe` that runs on the Windows 98 PC (or in
the VM), its input VxD `nvinput.vxd` and the host client `nvremote.py`,
with their documentation (installing the agent, the key file, every verb,
the protocol, the input VxD's conventions and its VM test plan) in that
repository's `host/README.md`. They are not part of the driver and not in
its kit.

What stays here:

- `nvremote.py`: a shim. It runs `$NVAGENT_DIR/host/nvremote.py` with the
  same arguments (default `NVAGENT_DIR`: `../nvagent` next to this
  repository; a relative path is taken from this repository's root), so
  every script that calls `python3 tools/remote/nvremote.py ...` keeps
  working. Without the client it says where it looked and exits with
  127. `test_shim.py` checks it (`make test`).
- `winupdate.sh HOST KEYFILE`: puts the current build's nv50.drv,
  nv50core.vxd, nv50hal.dll and nv50cpl.dll on a PC that runs the agent
  and restarts it into them (WININIT.INI's `[rename]`; the script's
  header has the details).

Setting up: clone or copy the nvagent repository next to this one (or
anywhere, with `NVAGENT_DIR`), run `make` there (MinGW and Open Watcom, as
here) for `build/nvagent/nvagent.exe` and `build/nvinput/nvinput.vxd`;
`make win98` here then puts them on the VM's transfer disk
(`tools/vm/package.sh`, D:\BENCH). The client needs only Python.
