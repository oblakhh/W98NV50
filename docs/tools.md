# Tools

Here is how the project's tools work together: a session with the VM,
the card from Linux, a card we do not have, the generators and checks, the guest test
programs, the DOS probes, the screen and remote control. With a setup
in place ([environment.md](environment.md)), you find here which tool
does which job. The inventory, file by file with what each tool needs,
is in [tools/README.md](../tools/README.md) and the folders' READMEs.
Building is in [build.md](build.md), and the test procedures and
expected results are in [testing.md](testing.md).

## Host-side VM scripts

A VM session goes: card on vfio-pci (`tools/vm/switch-gpu.sh vfio`), the
capture stream open (capd, the user service, holds it from login, or
`capview.sh` without it) so the card sees the capture device's EDID,
`run-win98.sh` (it switches the iGPU's VGA decode off and back on,
starts `romguard.py`, refuses a second VM), then the guest is driven
through `vmctl.py` (keys, text, clicks, any HMP command), through
rcagent (`VM_AGENT_PORT`), or by a person at the host with the host's
own keyboard and mouse (`VM_INPUT=evdev` or `vm-input.sh attach`, both
Shift keys to switch).

Files go in through the transfer disk (`make deploy` with the VM off,
the dev loop's `DEVCOPY.BAT` at the next boot), a CD image (`vmctl.py
hmp "change ide1-cd1 x.iso"`, no reboot) or rcagent's `put`, and come
out through `vmget.sh` (C:, VM off for fresh files), the transfer disk
(D:) or rcagent's `get`. The logs are `$SERIAL` (the VxD) and
`$DEBUGCON` (everything else), the VxD's ring through `nvlog`
(environment.md 5.9), which also prints the driver's record of the last
start from the registry, a failed one's reason included.

**The dev loop** is `make win98`, `tools/vm/cycle.sh` (graceful
shutdown, deploy, boot with the agent's port, startup menu, wait for the
display driver), then `tools/vm/gates.sh` (the six gate runs of
ddtest, d3dtest, d3d8test and gammatest through `runtest.sh`, `--hal`
for the multi-process tests) and, where they
apply, `run3dm.sh` (3DMark2001 SE), `dosbox-rt.sh` (DOS box round
trips) and `gl-dosbox.sh` (an OpenGL window across DOS box switches).
Their logs and captures go to `$OUT` (`tmp/vm` in the repository,
gitignored). For the OpenGL ICD alone, `glrun.sh` swaps nv50gl.dll in
through rcagent and runs a GL program without a restart. Two builds are
compared by building each in its own git worktree and deploying it with
`DEPLOY_OUT=<worktree>/install/out` in turn (testing.md 4.3).

**Looking into a running or hung guest**: the QEMU monitor
(environment.md 5.15), `vgatext.py` (the VGA text screen, the startup
menu and plain DOS too), `fbdump.py` (a surface from VRAM, exactly),
`vbetrace.py` (QEMU's trace of the card's trapped accesses with the
guest's log lines in it, environment.md 5.22),
`eipsample.py` (a sampling profile of the guest's EIP by module and,
with an unstripped link, by function), `poststate.py` (what of the
card's state survives a VM start, and whether Windows boots from it),
`nvreg.sh` (the driver's test switches in the guest's registry),
`regsnap.sh` (the guest's registry and INI files taken before and
after a boot and compared, the registry through `w9xreg.py --diff`:
what Windows changes after a failed start).

**Setup-time scripts**: `host-setup.sh`, `make-transfer.sh`,
`make-games.sh`, `vbe-modes.sh` (the card's VBE mode list through GRUB
in a throwaway VM: repeatable for another card or VBIOS, and the only
way to get the list without a guest), `install-display.sh` (a scripted
first install of a display driver from a snapshot. Its key sequence
predates the driver's tabs, so recheck it before you use it).

## Linux card tools

`nv50tool` brings the card up one command at a time (`info`,
`vram-test`, `init`, `chan-test`, `fill-test`, `copy-test`, then
`stress` for an hour) and is the way to try anything on the card before
the VxD does it: the display engine (`disp-probe`, `disp-init`,
`disp-set`, `native-set` with the VxD's own sequence, `disp-reset`, the
display recovery's test hooks, `hpd-state` for the connectors' hotplug
pins), the VBIOS interpreter (`bios-trace`, `post`, and `post --part`
for a chosen part of its scripts, such as the display scripts alone
after `disp-reset`), the core lock and the channel teardown
(`hold-probe`, `destroy-probe`), clocks and the fan.
`build/shader-gpu` runs the compiler's programs on the 3D engine
against the CPU interpreter, and `build/gl-gpu` the OpenGL driver's
scenes against their models (`build/gl-ref` the same scenes on the
host's Mesa, no card). `make hw-test` runs the regression subset of
all three. testing.md section 2 has the commands and their
preconditions.

`nouveau-dump.sh` and `mmiotrace-nouveau.sh` take the nouveau references
every hardware change is diffed against (rule 5). `nvapeek2dump.py` and
`mmt2trace.py` put them into the formats the driver's tools write
(environment.md 4.6).

## A card we do not have

`NV50INFO.EXE` (plain DOS, `tools/dos/nv50info`) and `nv50tool report`
(Linux, the card on vfio-pci) write the card-information package: what
the driver needs to know of a graphics card. It reads the card and
writes only to read the VBIOS chip (the ROM shadow, put back) and for a
switch that asks for it. It analyses the VBIOS image on the spot
(BIOS.TXT) and leaves the image itself out of the package. Someone
with a card we do not have runs NV50INFO in plain DOS after a POST (the
F8 menu's "Command prompt only", a boot disk or a DOS stick, not
Windows' "Restart in MS-DOS mode", testing.md 3.2.18) and sends us the
package, and `tools/cardinfo/check` says what W98NV50 needs for it: nothing, its PCI
ID, porting work, or that the card is out of scope, and when to ask for
the image. The package, its switches and the steps of `check` are in
[tools/cardinfo/README.md](../tools/cardinfo/README.md).
`nv50tool dcb`, `clocks`, `bios-trace` and `bios-info` (BIOS.TXT for an
image file) read an image file without a card (`--rom`). `--subsys
VVVV:DDDD` names the board's subsystem, so that `dcb` and `bios-info`
list a DCB nouveau repairs for that board as the driver uses it.

## Generators and checks

Three kinds. **Generators** produce committed files from committed
inputs (`gen_regs.py` from the rnndb snapshot, `extract-ctxprog.sh`'s
reference context programs and digests from nouveau's verbatim
generator, `test_trace` + `mmt2trace.py update` for
the golden traces, `gldispatch.py gen` for the GL entry table,
`nvbios_fixture.py`, `check_imports.py exports`). `make test` proves
each committed output current. **Toolchain checks** keep the Windows
side honest without running Windows: `check_portable.py` and
`watcom_check.py` (rule 2), `abi_layout.py` (rule 3), `check_imports.py`
(every MinGW binary, against the real export lists), `check_ne.py` and
`w9xfix.py` (every 16-bit module and VxD), `check_version.py` (the
release version and name in every copy). **Cross-checks** against
independent references need `ref/`: `check_headers.py` with `rnnwalk.c`,
`nv50_hw_check.py`, the DDI and drv16 layout checks with `rs2c.py`,
`gldispatch.py check-ref`. build.md has the targets and what each
proves.

Applications are read on the host before they run: `glstrings.py`
(`tools/linux/`) lists the OpenGL a game's executables and renderer DLLs
name and import (testing.md 4.2). It only reads the files and does not
run anything from them.

## Guest-side test programs

All 32-bit tools are CRT-free MinGW programs (their own entry point,
`-nodefaultlibs` or kernel32/user32 only, imports audited at build
time). The Win16 ones are Open Watcom programs audited with
`check_ne.py`. Their lines go where the driver's go (`tlog.h`): port
0xE9 in the VM, the VxD's ring on a PC, each line prefixed with the
tool's name. A check is `ok` or `FAIL`, the last line counts the
failures, 0 is the pass. The test programs the gates rest on (gdibench,
ddtest, d3dtest, d3d8test, gammatest, gltest) grow with every feature: a
feature is advertised once its scene passes (rule 1). The probes
(dispprobe, glprobe, vbetest, the hello loader, xmmtest, inputtest,
sehtest) each answer one question about Windows 98 or the hardware, and
their answers live in the topic documents. testing.md section 3 has the
arguments, the latest results and how to run them headless, and
`tools/win98/README.md` has the build and the per-program notes.

## DOS programs

`tools/dos/` holds DOS programs that run before Windows or in a
full-screen DOS box:

- `PCIDUMP`/`PCISET`: the PCI bus as the BIOS left it, the tool that
  explains a PC whose PCI cards hang Windows.
- `VGATEST`: mode 13h and a banked VBE mode.
- `LFBTEST`: a VBE mode with the linear framebuffer, the check of BAR3's
  VBE alias.
- `VBEPACE`: what a DOS game's timer and page flips meet, measured
  inside the program. With `tools/capture/capwatch.py` on the capture
  stream it counts frames shown from a wrong start. Its phases `2`, `a`,
  `b`, `k` and `r` check that a program finds its pixels again: through a
  second mapping, a switch to the desktop, the BIOS's text, the bank
  window (testing.md 2.3, `ShadowLfb`). `d`, `g` and `x` draw as games do:
  into the page on show, with a long line, whole pages in columns. `s` needs the driver's `DosTrace`.
- `NV50INFO`: the card-information package, for the owner of a card we
  do not have (the section above).

They are in the bare-metal kit's `BENCH\` and write `C:\<NAME>.LOG`,
NV50INFO is in `CARDINFO\` and writes its package. In the VM their step
lines reach `$DEBUGCON` through port 0xE9. The mini-VDD's switches they
exercise are in testing.md 2.3.

## The screen

You can see the screen four ways, each with its use (environment.md
5.14):

- **The capture device** (`capd.py` holds the stream, `capshot.py` grabs
  a frame, `capview.sh` a window, `tools/capture/capwatch.py` watches
  for one-frame glitches): the digital output as a person sees it,
  scaled and compressed.
- **`fbdump.py`**: exact pixels from VRAM, the evidence for pixel tests.
- **rcagent's `shot`**: what GDI sees, for the VM when the capture
  device is elsewhere.
- **`camshot.sh`**: a webcam's photo of an analog monitor, and timing
  videos.

## Remote control: the shim and the scripts

The host drives a Windows 98 machine over TCP the way `vmctl.py` drives
the VM, through RCAGENT, a remote-control tool with its own repository
([github.com/oblakhh/RCAGENT](https://github.com/oblakhh/RCAGENT)),
which documents the tool itself. How this project sets it up, the ports
and token files its scripts expect, and the rules for driver tests are
in environment.md 5.17. The graphics driver contains no networking or
remote-control code. nv50core.vxd and `api.h` know nothing of the
agent.

This repository keeps only the glue
([tools/remote/README.md](../tools/remote/README.md)):

- **`tools/remote/rcremote.py`**, the shim every script calls: it runs
  the client of the RCAGENT clone at `$RCAGENT_DIR` with the same
  arguments. It takes vmctl.py's syntax for `keys`, `type` and `click`,
  so a test script switches between the VM and a PC by swapping the
  command.
- **`tools/remote/winupdate.sh HOST KEYFILE`** stages the changed driver
  files on a PC through WININIT.INI and restarts the PC into them.
- **`tools/vm/package.sh`** puts the agent's build onto the VM's
  `D:\BENCH`, `cycle.sh` boots the VM with the agent's port forwarded,
  and `glrun.sh`, `nvreg.sh`, `run3dm.sh`, `dosbox-rt.sh`,
  `gl-dosbox.sh` and `poststate.py` drive the guest through it
  ([tools/vm/README.md](../tools/vm/README.md)).

What the agent cannot reach, the screens before Windows and DOS, takes
a host-driven external USB keyboard and mouse (environment.md 5.13).
