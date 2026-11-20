# Tools

How the project's tools are used together: a session with the VM, the
card from Linux, the generators and checks, the guest test programs, the
DOS probes and remote control. It is for a developer who has a setup
([environment.md](environment.md)) and wants to know which tool does
what job. The inventory, file by file with what each needs, is in
[tools/README.md](../tools/README.md) and the folders' READMEs; building
is in [build.md](build.md), the test procedures and expected results in
[testing.md](testing.md).

Contents: Host-side VM scripts; Linux card tools; Generators and checks;
Guest-side test programs; DOS programs; The screen; Remote control:
nvagent, nvremote, nvinput.vxd.

## Host-side VM scripts

A VM session goes: card on vfio-pci (`tools/vm/switch-gpu.sh vfio`), the
capture stream open (capd, the user service, holds it from login;
without it `capview.sh`) so the card sees the capture device's EDID,
`run-win98.sh` (it switches the iGPU's VGA decode off and back on,
starts `romguard.py`, refuses a second VM), then the guest is driven
through `vmctl.py` (keys, text, clicks, any HMP command), through
nvagent (`VM_AGENT_PORT`), or by a person at the host with the host's
own keyboard and mouse (`VM_INPUT=evdev` or `vm-input.sh attach`, both
Shift keys to switch).

Files go in through the transfer disk (`make deploy` with the VM off,
the dev loop's `DEVCOPY.BAT` at the next boot), a CD image (`vmctl.py
hmp "change ide1-cd1 x.iso"`, no reboot) or nvagent's `put`, and come
out through `vmget.sh` (C:, VM off for fresh files), the transfer disk
(D:) or nvagent's `get`. The logs are `$SERIAL` (the VxD) and
`$DEBUGCON` (everything else), the VxD's ring through `nvlog`
(environment.md 5.9).

**The dev loop** is `make win98`, `tools/vm/cycle.sh` (graceful
shutdown, deploy, boot with the agent's port, startup menu, wait for the
display driver), then `tools/vm/gates.sh` (the six gate runs of ddtest, d3dtest, d3d8test and gammatest through
`runtest.sh`, `--hal` for the multi-process tests) and, where they
apply, `run3dm.sh` (3DMark2001 SE), `dosbox-rt.sh` (DOS box round
trips) and `gl-dosbox.sh` (an OpenGL window across DOS box switches).
Their logs and captures go to `$OUT` (`tmp/vm` in the repository,
gitignored). For the OpenGL ICD alone, `glrun.sh` swaps nv50gl.dll in
through nvagent and runs a GL program without a restart. Two builds are
compared by building each in its own git worktree and deploying it with
`DEPLOY_OUT=<worktree>/install/out` in turn (testing.md 4.3).

**Looking into a running or hung guest**: the QEMU monitor
(environment.md 5.15), `fbdump.py` (a surface from VRAM, exactly),
`eipsample.py` (a sampling profile of the guest's EIP by module and,
with an unstripped link, by function), `poststate.py` (what of the
card's state survives a VM start, and whether Windows boots from it),
`nvreg.sh` (the driver's test switches in the guest's registry).

**Setup-time scripts**: `host-setup.sh`, `make-transfer.sh`,
`make-games.sh`, `vbe-modes.sh` (the card's VBE mode list through GRUB
in a throwaway VM: repeatable for another card or VBIOS, and the only
way to get the list without a guest), `install-display.sh` (a scripted
first install of a display driver from a snapshot; recheck its key
sequence before use).

## Linux card tools

`nv50tool` brings the card up one command at a time (`info`,
`vram-test`, `init`, `chan-test`, `fill-test`, `copy-test`, then
`stress` for an hour) and is the way to try anything on the card before
the VxD does it: the display engine (`disp-probe`, `disp-init`,
`disp-set`, `native-set` runs the VxD's own sequence; `disp-reset`; the
display recovery's test hooks), the VBIOS interpreter (`bios-trace`,
`post`), clocks and the fan. `build/shader-gpu` runs the compiler's
programs on the 3D engine against the CPU interpreter, and
`build/gl-gpu` the OpenGL driver's scenes against their models
(`build/gl-ref` the same scenes on the host's Mesa, no card). `make
hw-test` runs the regression subset of all three. testing.md section 2
has the commands and their preconditions.

`nouveau-dump.sh` and `mmiotrace-nouveau.sh` take the nouveau references
every hardware change is diffed against (rule 5); `nvapeek2dump.py` and
`mmt2trace.py` put them into the formats our tools write (environment.md
4.6).

## Generators and checks

Three kinds. **Generators** produce committed files from committed inputs
(`gen_regs.py` from the rnndb snapshot, `extract-ctxprog.sh` from
nouveau's verbatim generator, `test_trace` + `mmt2trace.py update` for the
golden traces, `gldispatch.py gen` for the GL entry table,
`nvbios_fixture.py`, `check_imports.py exports`); `make test` proves each
committed output current. **Toolchain checks** keep the Windows side
honest without running Windows: `check_portable.py` and `watcom_check.py`
(rule 2), `abi_layout.py` (rule 3), `check_imports.py` (every MinGW
binary, against the real export lists), `check_ne.py` and `w9xfix.py`
(every 16-bit module and VxD), `check_version.py` (the release version
and name in every copy). **Cross-checks** against independent references
need `ref/`: `check_headers.py` with `rnnwalk.c`, `nv50_hw_check.py`, the
DDI and drv16 layout checks with `rs2c.py`, `gldispatch.py check-ref`.
build.md has the targets and what each proves.

Applications are read on the host before they run: `glstrings.py`
(`tools/linux/`) lists the OpenGL a game's executables and renderer DLLs
name and import (testing.md 4.2); it only reads the files and never runs
anything from them.

## Guest-side test programs

All 32-bit tools are CRT-free MinGW programs (their own entry point,
`-nodefaultlibs` or kernel32/user32 only, imports audited at build time);
the Win16 ones are Open Watcom programs audited with `check_ne.py`. Their
lines go where the driver's go (`tlog.h`): port 0xE9 in the VM, the VxD's
ring on a PC, each line prefixed with the tool's name. A check is `ok` or
`FAIL`, the last line counts the failures, 0 is the pass. The test
programs the gates rest on (gdibench, ddtest, d3dtest, d3d8test, gammatest, gltest) grow
with every feature: a feature is advertised once its scene passes (rule
1). The probes (dispprobe, glprobe, vbetest, the hello loader, xmmtest,
inputtest, sehtest) each answer one question about Windows 98 or the
hardware; their answers live in the topic documents. testing.md section
3 has the arguments, the latest results and how to run them headless;
`tools/win98/README.md` the build and the per-program notes.

## DOS programs

`tools/dos/` holds DOS programs that run before Windows or in a
full-screen DOS box: `PCIDUMP`/`PCISET` (the PCI bus as the BIOS left
it: the tool that explains a PC whose PCI cards hang Windows),
`VGATEST` (mode 13h and a banked VBE mode), `LFBTEST` (a VBE mode with
the linear framebuffer: the check of BAR3's VBE alias) and `VBEPACE`
(what a DOS game's timer and page flips meet, measured inside the
program; with `tools/capture/capwatch.py` on the capture stream it
counts frames shown from a wrong start). They are in the bare-metal
kit's `BENCH\` and write `C:\<NAME>.LOG`; in the VM their step lines
reach `$DEBUGCON` through port 0xE9. The mini-VDD's switches they
exercise are in testing.md 2.3.

## The screen

Four views, each with its use (environment.md 5.14): the capture device
(`capd.py` holds the stream, `capshot.py` grabs a frame, `capview.sh` a
window, `tools/capture/capwatch.py` watches for one-frame glitches): the
digital output as a person sees it, scaled and compressed; `fbdump.py`:
exact pixels from VRAM, the evidence for pixel tests; nvagent's `shot`:
what GDI sees, for the VM when the capture device is elsewhere;
`camshot.sh`: a webcam's photo of an analog monitor, and timing videos.

## Remote control: nvagent, nvremote, nvinput.vxd

The host drives a Windows 98 machine over TCP the way `vmctl.py` drives
the VM: `nvagent.exe` on the guest, `nvremote.py` on the host. It works
on a bare-metal PC and in the VM (through `VM_AGENT_PORT`, environment.md
5.17).

**Its own repository: nvagent.** The agent, its input VxD and the host
client are not part of the driver and live in their own repository, not in
the kit. Where it is found:
`$NVAGENT_DIR`, default `../nvagent` next to this repository (a relative
path counts from this repository's root). `make` there builds
`build/nvagent/nvagent.exe` and `build/nvinput/nvinput.vxd` with the same
toolchains; `make test` runs its protocol test. Here,
`tools/remote/nvremote.py` is a shim that runs
`$NVAGENT_DIR/host/nvremote.py` (so `python3 tools/remote/nvremote.py
...` works in every script), and `tools/vm/package.sh` takes
`nvagent.exe`, its `.reg` files and `nvinput.vxd` from
`$NVAGENT_DIR/build/` into `out/bench` and so onto the VM's `D:\BENCH`
(without a build the guest keeps the copies it has). The full protocol,
installation, security and limits are in that repository's
`host/README.md`; in short:

- **Protocol version 2** (nvagent 1.1): TCP port 9898, one client at a
  time, requests `NVA1` + command + token + payload, replies `NVR1` +
  status + payload, little-endian; commands for processes (PING, RUN,
  KILL, WAIT, PS), files (PUT, GET, LS, RM, MKDIR, MOVE), input (KEY,
  TYPE, INPUT, MOUSE), the screen (SCREEN, SHOT, WINLIST, FOCUS) and the
  agent (POWER, QUIT, UPDATE). Version 2 only adds bits and replies a
  version-1 peer ignores; a version-1 nvremote works with a version-2
  agent, and a version-2 nvremote sets the new bits only when asked.
- **The token** in `C:\NVAGENT.KEY` (8 to 64 characters) travels in clear
  text with every request; `/allow <host IP>` limits who may connect; the
  agent is a remote-administration backdoor for a test machine on a private
  LAN, never reachable from the Internet. `nvagent /install` registers it
  under RunServices (it starts before logon and survives logoff);
  `/uninstall`, `/stop`; the log is `C:\NVAGENT.LOG`.
- **nvremote** takes vmctl.py's syntax for `keys`, `type` and `click`, so
  a test script switches between the VM and the PC by swapping the
  command. Exit codes: 0 ok, 1 the agent reported a failure, 2 usage, 3
  not reachable, 4 wrong token; `run --wait` returns the program's code
  and 124 on timeout.
- **Limits**: only while Windows runs (no BIOS, boot menu or DOS mode); a
  hang takes the agent with it; `shot` sees what GDI sees, so full-screen
  DirectX programs need the capture device; injected `keybd_event` and
  `mouse_event` input does not reach DirectInput; a console program it
  starts hidden can hold up Windows' shutdown (environment.md 5.9).
- **Driver updates on a PC**: `tools/remote/winupdate.sh HOST KEYFILE`
  stages the changed driver files through WININIT.INI and restarts the
  PC into them (`tools/remote/README.md`).

**An external USB keyboard and mouse** that the host drives (a device
outside this repository, USB id 1209:0001) is the hardware answer to the
DirectInput gap and to the screens before Windows. `run-win98.sh` passes
it to the guest (`VM_NETHID`, default 1; `host-setup.sh` step 5 adds its
udev rule); in the VM it types, combines keys, reaches DirectInput,
positions exactly and works in the startup menu in boot protocol
(2026-11-14, environment.md 5.13).

**nvinput.vxd** is the software fallback: a small dynamic VxD that puts
scan codes into VKD (`VKD_Force_Keys`) and mouse packets into VMOUSE
(`VMD_Post_Pointer_Message`, `VMD_Post_Absolute_Pointer_Message`), where
the hardware's own input enters, so DirectInput games, DOS boxes and the
Ctrl+Alt+Del handler see it. It is separate from the driver by design:
the graphics driver contains no networking or remote-control code.
nvinput.vxd is built with the same toolchain as nv50core.vxd, in the
nvagent repository, never installed with the driver; nv50core.vxd and
`api.h` know nothing of it, and its interface is nvagent's
`nvinput/nvinput.h` (DeviceIoControl codes `0x4E49000x`: INFO, KEYS,
MOUSE, LOG). nvagent loads it on the first request that asks for the VxD
path (`--vxd`, or `/vxdinput` for every request) from its own directory
or `C:\NVAGENT\`, and closes it after 10 minutes unused, on `nvremote
input unload` and at exit, but never by itself once a mouse packet went
through (VMOUSE may keep the pointer it was handed): a VxD that has
posted mouse packets stays loaded until a reboot, and an updated
nvinput.vxd needs one. Each service call is checked against the device's
own DDB first and logged before (port 0xE9, so a crash in the VM leaves
the last line on the host) and after (a ring nvagent copies into its
log). The register conventions come from the DDK documentation and were
settled in the VM, with one correction: VMOUSE's button bits are 0x20
left, 0x10 right, 0x08 middle, 0x04 button 4 (the DDK pages have right
and middle swapped) (nvagent's `nvinput/SOURCES.md`, 2026-11-13).
