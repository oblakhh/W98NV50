# Tools

Every tool, script, generator and guest program in the repository, what it
is for, whether it is in use, and what to do with it. The inventory comes
first (one table per directory), then how each family is used. The
inventory makes recommendations only; nothing has been moved or deleted.

Status: **current** (in use, matches the code and the setup),
**outdated** (works or worked, but something in it no longer matches),
**unused** or **superseded** (its job is done or another tool does it).
Recommendation: **keep**, **merge into X**, **remove**.

How to build them: [build.md](build.md). How to run the tests:
[testing.md](testing.md). The host and the VM they act on:
[environment.md](environment.md). Dates in parentheses are evidence.

## Inventory

### tools/vm/ (host side, the VM and the card)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `vm.conf` | paths, devices and defaults every VM script sources (environment.md 5.1) | current | keep | the one place to adapt the setup to another machine |
| `run-win98.sh` | starts the VM: card passed through, `std` VGA, or the installer (QuickInstall's `-kernel` path included); `VM_*` variables | current | keep | the VM's definition |
| `switch-gpu.sh` | moves the card between nouveau and vfio-pci through the bind helper | current | keep | the daily switch |
| `nvlegacy-gpu-bind` | root-owned helper: `driver_override`, unbind, `drivers_probe` for the fixed 0000:01:00.0; refuses while QEMU runs | current | keep | `driverctl unset-override` does nothing on kernel 7.0 (2026-11-07) |
| `host-setup.sh` | root-side setup: nouveau blacklisted and out of the initramfs, driverctl's hook copied to `/etc`, `/dev/vfio` group, sudoers, the bind helper | outdated in details | keep; fix the details | it falls back to a hard-coded user name when `SUDO_USER` is unset (replace by a refusal before the repository goes public); its warning "run tools/vm/switch-gpu.sh vfio once" points at a script that no longer saves the boot override (that is `driverctl set-override`, environment.md 4.1); the mutter udev rule is a manual step it could install |
| `igpu-vga.sh` | the iGPU's PCI I/O decode off/on/status around VM runs | current | keep | without it the card's option ROM never finishes (2026-11-01) |
| `make-transfer.sh` | creates `$DISK` (8 GB qcow2) and `$TRANSFER` (2 GiB, MBR + FAT32 at 1 MiB) | current | keep | run once per setup |
| `make-games.sh` | builds the games disk from `$GAMES_SRC`, CD images left out | current | keep | E: in the guest |
| `package.sh` | gathers the driver and the guest tools into `install/out/` | current | keep | the last step of `make win98` |
| `deploy.sh` | copies `install/out/` to the share directory and, with the VM off, onto the transfer disk (`D:\NV50`, `D:\BENCH`, `D:\DEVCOPY.BAT`) | current | keep | `make deploy`; the share copy has no reader until the guest's SMB side exists |
| `install-display.sh` | installs a display driver from an INF on the guest by driving Display Properties blind (Have Disk, restart) | outdated | keep | the only scripted first install from a snapshot; its key sequence was proven on the VBEMP snapshot `p2-base` with `nv50.inf` before the driver tab and the native path existed, and its last line still says "take a webcam shot" (the capture card does that); recheck before relying on it |
| `vmctl.py` | the VM's HMP monitor: `shot`, `keys`, `type`, `hmp`, `wait-quit`, `click` | current | keep | how the agents drive the guest |
| `vm-input.sh` | attaches or detaches the host's keyboard and mouse to a running VM (evdev) and sets `mouse_set 2` | current | keep | the owner's input without a VM restart |
| `vmget.sh` | copies files off C: from a raw copy of the qcow2 | current | keep | BOOTLOG.TXT, SYSTEM.DAT, NVLOG.TXT |
| `w9xreg.py` | prints keys of a Windows 9x registry file (CREG) | current | keep | reading the guest's registry on the host |
| `fbdump.py` | reads a surface out of the guest's memory through QEMU's `memsave`, exactly, as PNG | current | keep | the pixel-exact view of VRAM |
| `capview.sh` | one reader of the capture card: a live window and `latest.jpg` for tools; must run before the VM starts | current | keep | the card's EDID exists only while its stream is open (2026-11-08) |
| `capshot.py` | one frame from the capture card (or capview's file), colour planes put back, no-signal frames skipped | current | keep | screen checks |
| `camshot.sh` | one frame from the webcam aimed at the monitor | superseded for the digital output (capture card, 2026-11-06) | keep | still the only view of the analog monitor, and the webcam records timing videos |
| `vbe-modes.sh` and `vbe-iso/boot/grub/grub.cfg` | the card's VBE mode list through GRUB's `videoinfo` in a throwaway passthrough VM; `VBE_STD=1` self-test on QEMU's VGA | unused since phase 0 (it produced `ref/dumps/2026-11-01-vbe-modes.txt`) | keep | repeatable for another card or VBIOS, and the only way to get the list without a guest |
| `smb.conf` | a note on the Samba settings Windows 98's SMB1 needs | unused (the guest side of the share was never set up) | merge into environment.md 5.17 (done there) and remove | it holds no configuration anything reads, and its approach (settings in the host's `[global]`) is contradicted by the later finding that QEMU's `smb=` cannot enable SMB1 (open-points.md §7) |

### tools/capture/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `grab.sh` | one frame from the capture card with ffmpeg's defaults | superseded by `tools/vm/capshot.py` | remove | no plane swap, no skip of the card's no-signal frames, no sharing with capview; DESIGN.md's repository tree still names it, update that line with it |
| `compare.py` | image diff of a golden image against a capture (mean difference, fraction of pixels over 8/255, threshold) | unused: no golden images exist | keep until the golden-image plan is decided, remove with the plan otherwise | `tests/sdk/README.md` names it as the judge of the planned XP comparisons (testing.md 5) |

### tools/linux/ (the card from Linux)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `nv50tool.c` | the bring-up and card-test tool over VFIO (testing.md 2.3) | current; header comment outdated | keep; complete the header comment | the header lacks `therm`, `sysmem-test`, `stress` and `disp-set --flip-test`/`native-set --then-primary`, which the code and its usage line have |
| `bringup.c`, `bringup.h` | the bring-up checks (init, channels, fill, copy, sysmem), shared by `nv50tool` and the simgpu integration tests | current | keep | one implementation for the card and the model |
| `stress.c` | `nv50tool stress`, the phase-1 stress test | current | keep | also run round-limited in `make test` |
| `hw-test.sh` | the `make hw-test` sequence | current | keep | |
| `mmiotrace-nouveau.sh` | mmiotrace of nouveau binding the card and running kmscube, read from the non-consuming `trace` file (trace_pipe loses data on this kernel, 2026-11-01); procedure in environment.md 4.6 | unused since phase 1 (the reference trace is in `ref/dumps/`), and outdated | keep; fix the bind step | needed again for any new nouveau reference sequence; it binds nouveau with `driverctl unset-override`, which does nothing on the host since 2026-11-07 (use `nvlegacy-gpu-bind nouveau`, which needs no override change); it falls back to a hard-coded user name when `SUDO_USER` is unset; its usage line names a private trace directory |
| `nouveau-dump.sh` | MMIO dump under nouveau through `nvapeek`, converted to `nv50tool dump` format | current (2026-11-08, 2026-11-10) | keep | rule 5's reference dumps; the extra PNVIO and PTHERM ranges of the fan dump (2026-11-10) were added by hand, a ranges option would make that repeatable |

### tools/gen/ (generators and checks)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `fetch-refs.sh` | `ref/` clones at the pinned commits; `--status`, `--latest` | current | keep | build.md "Reference sources and pins" |
| `watcom_check.py` | `make watcom-check`, eight steps | current | keep | enforces rule 2 and the toolchain facts |
| `watcom_probes/` (27 files) | one Open Watcom fact each, with its `expect:` line | current | keep | step 1 of watcom-check; a Watcom update that changes a fact fails there |
| `abi_layout.py` | api.h's layout read out of the objects of four compilers | current | keep | watcom-check step 5, rule 3 |
| `check_portable.py` | the Watcom subset by regex, no Watcom needed | current | keep | `make test` |
| `check_imports.py` | PE import audit against the Win98 SE export lists; makes the lists | current | keep | every MinGW binary's build |
| `check_ne.py` | NE audit (dangling segment fixups, expected version) | current | keep | `nv50.drv`, the Win16 tools |
| `w9xfix.py` | post-link fixes: `vxd`, `check-vxd`, `expver`, `shared`, `check-shared` | current | keep | replaces fixlink |
| `check_headers.py` | `make gen-check`, seven checks of the generated headers | current | keep | needs `ref/` |
| `rnnwalk.c` | an independent oracle over envytools' librnn | current | keep | gen-check step 4 |
| `extract-ctxprog.sh`, `ctxprog/` (`harness.c`, `shim/`, `nouveau/` verbatim with `SOURCE`) | the NV92 context program from nouveau's generator | current | keep | `make gen-ctxprog`; `--check` in `make test` |
| `mmt2trace.py` | MMIO traces: convert nouveau's, normalise ours, compare, check, update, srccheck | current | keep | `make test`, `make gen-traces` |
| `nvapeek2dump.py` | `nvapeek` output to `nv50tool dump` format | current | keep | `nouveau-dump.sh` |
| `nvbios_fixture.py` | the VBIOS init-script listing as a test fixture | current (one run per ROM) | keep | regenerates `core/tests/bios/gts250-scripts.txt`, which itself is to be replaced by a synthetic ROM before the repository goes public |
| `d3dasm.c`, `d3dasm.h` | a D3D shader assembler for tests (host) | current | keep | shader tests, `shader-gpu`, d3d8test's build-time shaders |
| `ddi_layout_check.sh` | `make ddi-check`, and `--layout-only` in `make test` | current | keep | |
| `drv16_layout_check.py` | `make drv16-check` | current | keep | |
| `rs2c.py` | windows-rs bindings to a C header for ddi-check | current | keep | Microsoft's own declarations as a reference |
| `tests/test_gen_tools.py` | the checkers' self-tests | current | keep | `make test` |

### tools/remote/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `nvremote.py` | the host side of nvagent: run, kill, files, keys, mouse, screenshots, power | current | keep | the VM (through `VM_AGENT_PORT`) and the bare-metal PC |
| `test_nvremote.py` | protocol encoding against a fake agent; command numbers cross-checked with `nvagent.c` | current | keep | `make test` |
| `README.md` | protocol version 2, installation, security, limits, nvinput.vxd and its VM test plan | current | keep | the reference for the agent; its VM test plan passed on 2026-11-13 |

### tools/simgpu/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `simgpu.c`, `vm.c`, `fifo.c`, `gr.c`, `sg_internal.h`, `simgpu.h` | a G92 device model written from envytools' documentation, never from the core's code | current | keep | the core's integration tests run against it (`core/tests/sim/`) |
| `tests/` (`sgt.h`, `test_simgpu_*.c`) | the model's own tests | current | keep | `make test` |
| `README.md` | the model's rules, sources and limits | outdated in one line | keep; fix the line | its file table cites the API specification at an absolute path outside the repository; `simgpu.h` is the API |

### tools/win98/ (guest side)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `Makefile` | builds every guest tool (MinGW, Watcom for Win16 and nvinput) | current | keep | |
| `README.md` | index of the guest tools | outdated | merge into this file (or rewrite) | it lists `fbdump.c` and `dp2rec/`, which do not exist; a ddtest paragraph sits misplaced after tabprobe; d3dtest, dispprobe, vbetest, pm16test, e9test, iniset, nvblit, xmmtest and the hello loader are missing; its last line names `objdump -p` and "CLAUDE.md direction 17" where `check_imports.py` and DESIGN.md direction 17 apply; it gives nvset as API 9 where the Makefile comment says 8 (api.h's version is 9) |
| `common/tlog.h`, `common/tlog16.h` | where the 32-bit and Win16 tools write their lines (port 0xE9 or the VxD's ring, as the VxD answers) | current | keep | |
| `ddtest/` | DirectDraw HAL checks | current | keep | phase 3 gate tool, regression suite |
| `d3dtest/` | DX7 Direct3D checks | current | keep | phase 5 gate tool, regression suite |
| `d3d8test/` (with `shaders.asm`) | DX8 path and shader checks | current | keep | phase 6 gate tool, regression suite |
| `gammatest/` | gamma ramps through GDI, DirectDraw, D3D8 | current | keep | |
| `gdibench/` | GDI timing and pixel checks, matrix, soak | current | keep | phase 2 gate tool |
| `xmmtest/` | SSE state across task switches | current | keep | in the bare-metal kit: the same question on a real CPU |
| `inputtest/` | what DirectInput receives | current | keep | nvinput.vxd's check |
| `nvagent/` (with `nvagent.reg`, `nvagent-remove.reg`) | the remote agent | current | keep | |
| `nvinput/` (`nvinput.c`, `nvinput.h`, `Makefile`, `SOURCES.md`) | nvagent's input VxD | current | keep | |
| `nvlog/` | the VxD's log ring into a file | current | keep | the log on a PC |
| `nvset/` | the driver's settings from the command line | current | keep | |
| `iniset/` | one key of an INI file (SYSTEM.INI `[display]` for a test boot) | current | keep | |
| `dispprobe/` | where the VBE display start lives, vertical blank (phase 3 H3) | outdated (its question is answered, 2026-11-02; VBE path only) | keep | it is in the bare-metal kit, where the same probe answers it for a real PC's VBIOS |
| `nvinfo/` | loads the VxD from its own directory, GET_INFO, REG_PEEK | outdated | keep | written for the dynamic-load phase; with the driver installed it loads a second copy of the VxD (left out of the bare-metal kit for that reason); still the first probe on a guest without the driver, and `/hold` serves pm16test |
| `nvblit/` | the phase-2 milestone: fills and a blit through the VxD from ring 3 | superseded (nv50.drv's acceleration and gdibench) | remove | it assumes the desktop is scanned out at VRAM 0, which the native path's desktop at VRAM 1 MiB (2026-11-08) is not |
| `pm16test/` | a Win16 caller reaching the VxD's PM API entry (D0) | superseded | remove | nv50.drv goes through that entry at every boot |
| `vbetest/` | `drv16/vbe.c`'s VBE list from a Win16 app | unused (one run, 2026-11-01; not in `all`) | keep | a small diagnostic for the VBE fallback path (`NativeDisplay=0`) that nv50.drv still has |
| `e9test/` | port 0xE9 from ring-3 Win16 code | unused (answered 2026-11-01; not in `all`) | remove | the finding is in toolchain.md, and nv50.drv and every test tool use the port daily |
| `tabprobe/` (`.c`, `.h`, `.def`, `.rc`, `.reg`) | driver tab step T1: which registration loads a display tab | superseded by `tab32/` (answered 2026-11-08) | remove | the answer (the adapter's class key) is built into `nv50.inf`; it is still built by `all` and shipped in BENCH |
| `hellodll/` | the toolchain probe DLL with the HAL's link recipe | current | keep | `make mingw-check` builds and audits it |
| `hello/loader.c` | runs the probe DLL variants on Windows 98 (`make -C tools/win98 hello-test`) | unused (answered 2026-11-01, toolchain.md open questions 1 and 5) | keep | the one way to confirm on the guest that a changed MinGW still makes DLLs Windows 98 loads |
| `exports/win98se/*.txt` | the Win98 SE export lists (KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT, DDRAW; 5825 names) | current | keep | the import audit's authority |
| `exports/denylist-provisional.txt` | 39 imports believed absent from Win98 SE, from header guards, written before the real lists existed | superseded by the real lists | remove, with `--deny` in `mingw-check` | the real lists catch every import Win98 lacks; and one entry is wrong: it denies KERNEL32 `GetErrorMode`, which the real KERNEL32 list exports |

### install/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `README.md` | what each file here is | current | keep | |
| `BAREMETAL.md` | installing on a real PC, for the owner; shipped as `README.TXT` | current; one sentence wrong | keep; fix the sentence | section 10 says "the VM host is AMD"; the host is an Intel i5-3470 (environment.md 1) |
| `baremetal.sh` | `make baremetal`: the kit and its zip | current | keep | |
| `install.bat` | copies the four driver files into `WINDOWS\SYSTEM` from the DOS prompt | current | keep | updates on a PC |
| `devcopy.bat` | the dev loop's `D:\DEVCOPY.BAT` | current | keep | |
| `nv50mode.reg`, `nv50mode.bat` | colour depth 32 at 640x480 in `Config\0001\Display\Settings` (back to nv50.drv) | current | keep | the way out of the vga.drv trap |
| `vgamode.reg`, `vgamode.bat` | colour depth 4 (vga.drv) | current | keep | the way back to VGA; the `.bat` imports with the DOS REGEDIT (untried on the PC) |
| `logcom1.reg`, `logauto.reg` | `LogTo` 7 (the log on COM1 too) / 0 (automatic) | current | keep | |

### Makefile targets that check or generate

| Target | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `test` | everything without hardware (testing.md 1) | current | keep | |
| `hw-test` | the card tests (testing.md 2.2) | current | keep | |
| `watcom-check` | toolchain.md's Watcom facts | current | keep | part of `test` |
| `mingw-check` | the DLL recipe and import audit | current | keep; drop the provisional denylist | part of `test` |
| `gen`, `gen-ctxprog` | regenerate the register headers and the context program | current | keep | |
| `gen-stale` | the committed headers equal a fresh generation | current | keep | part of `test` |
| `gen-traces` | rewrite the golden MMIO traces | current | keep | |
| `gen-check`, `shader-hw-check`, `ddi-check`, `drv16-check` | cross-checks against `ref/` | current | keep | build.md |
| `win98`, `deploy`, `baremetal`, `clean` | builds and packaging | current | keep | |

`.gitignore` still lists VM files under `tools/vm/` (`*.qcow2`, `*.img`,
`*.rom`, `serial.log`, `mon.sock`) from the time the VM lived there; they
live in `$VM_DIR` and the patterns can go.

### Generators and checks outside tools/

| Name | Purpose | Status |
| --- | --- | --- |
| `core/hw/gen/gen_regs.py`, `test_gen_regs.py`, `rnndb/` (snapshot) | the register and method headers from envytools rnndb | current |
| `shader/tests/nv50_hw_check.py` | `make shader-hw-check`'s envydis/envyas round trip | current |
| `hal32/ddi/tests/ddi_layout.py`, `layout.c` | `make ddi-check` | current |
| `shader/tests/gpu/` (`build/shader-gpu`) | the compiler's programs on the card | current |
| `core/tests/sim/` | the core over simgpu | current |

## Proposals in one list

Remove: `tools/capture/grab.sh`, `tools/vm/smb.conf` (its content is in
environment.md 5.17), `tools/win98/nvblit`, `tools/win98/pm16test`,
`tools/win98/e9test`, `tools/win98/tabprobe`,
`tools/win98/exports/denylist-provisional.txt` (with `--deny` in
`mingw-check`), the `tools/vm/` VM patterns in `.gitignore`.

Merge: `tools/win98/README.md` into this file (or rewrite it).

Fix in place: `host-setup.sh` (hard-coded fallback user, the stale
`switch-gpu.sh` hint, optionally the mutter rule), `install-display.sh`
(recheck the key sequence, the webcam line), `nv50tool.c`'s header
comment, `mmiotrace-nouveau.sh` (the bind step through the helper, the
fallback user, the usage example), `tools/simgpu/README.md`'s
API path, BAREMETAL.md's "the VM host is AMD", DESIGN.md's repository tree
(`grab.sh`).

Decide: `tools/capture/compare.py` with the golden-image plan.

## How each family is used

### Host-side VM scripts

A VM session goes: card on vfio-pci (`switch-gpu.sh vfio`), `capview.sh`
started so the card sees the capture card's EDID, `run-win98.sh` (it
switches the iGPU's VGA decode off and back on, refuses a second VM),
then the guest is driven through `vmctl.py` (keys, text, clicks, any HMP
command) or, with the owner at the machine, the host's own keyboard and
mouse (`VM_INPUT=evdev` or `vm-input.sh attach`, both Shift keys to
switch). Files go in through the transfer disk (`make deploy` with the VM
off, the dev loop's `DEVCOPY.BAT` at the next boot) or a CD image
(`vmctl.py hmp "change ide1-cd1 x.iso"`, no reboot), and come out through
`vmget.sh` (C:), the transfer disk (D:), or nvagent's `get`. The screen
comes from `capshot.py` (digital output), `fbdump.py` (VRAM, exact) or
`camshot.sh` (the analog monitor); the logs from `$SERIAL` and
`$DEBUGCON`. Setup-time scripts: `host-setup.sh`, `make-transfer.sh`,
`make-games.sh`, `vbe-modes.sh`. The details and every quirk are in
environment.md.

### Linux card tools

`nv50tool` brought the card up one command at a time (`info`,
`vram-test`, `init`, `chan-test`, `fill-test`, `copy-test`, then `stress`
for an hour) and is still the way to try anything on the card before the
VxD does it: the display engine (`disp-probe`, `disp-init`, `disp-set`,
`native-set` run the VxD's own sequence), the VBIOS interpreter
(`bios-trace`, `post`), clocks and the fan. `build/shader-gpu` runs the
compiler's programs on the 3D engine against the CPU interpreter. `make
hw-test` runs the regression subset of both. `nouveau-dump.sh` and
`mmiotrace-nouveau.sh` take the nouveau references every hardware change
is diffed against (rule 5); `nvapeek2dump.py` and `mmt2trace.py` put them
into the formats our tools write. testing.md section 2 has the commands
and their preconditions.

### Generators and checks

Three kinds. Generators produce committed files from committed inputs
(`gen_regs.py` from the rnndb snapshot, `extract-ctxprog.sh` from
nouveau's verbatim generator, `test_trace` + `mmt2trace.py update` for the
golden traces, `nvbios_fixture.py`, `check_imports.py exports`); `make test`
proves each committed output current. Toolchain checks keep the Windows
side honest without running Windows: `check_portable.py` and
`watcom_check.py` (rule 2), `abi_layout.py` (rule 3), `check_imports.py`
(every MinGW binary, against the real export lists), `check_ne.py` and
`w9xfix.py` (every 16-bit module and VxD). Cross-checks against independent
references need `ref/`: `check_headers.py` with `rnnwalk.c`,
`nv50_hw_check.py`, the DDI and drv16 layout checks with `rs2c.py`.
build.md has the targets and what each proves.

### Guest-side test programs

All 32-bit tools are CRT-free MinGW programs (their own entry point,
`-nodefaultlibs` or kernel32/user32 only, imports audited at build time);
the Win16 ones are Open Watcom programs audited with `check_ne.py`. Their
lines go where the driver's go (`tlog.h`): port 0xE9 in the VM, the VxD's
ring on a PC, each line prefixed with the tool's name. A check is `ok` or
`FAIL`, the last line counts the failures, 0 is the pass. The gate tools
(gdibench, ddtest, d3dtest, d3d8test, gammatest) grow with every feature:
a feature is advertised once its scene passes (rule 1). The probes
(dispprobe, tabprobe, pm16test, vbetest, e9test, the hello loader, xmmtest,
inputtest) each answered one question about Windows 98 or the hardware;
their answers live in the topic documents. testing.md section 3 has the
arguments, the latest results and how to run them headless.

### Remote control: nvagent, nvremote, nvinput.vxd

The host drives a Windows 98 machine over TCP the way `vmctl.py` drives
the VM: `nvagent.exe` on the guest, `tools/remote/nvremote.py` on the
host. Written for the bare-metal PC; in the VM it runs through
`VM_AGENT_PORT` (environment.md 5.17) and passed its checks there
(2026-11-10, 2026-11-13). The full protocol, installation, security and
limits are in `tools/remote/README.md`; in short:

- **Protocol version 2** (nvagent 1.1, 2026-11-13): TCP port 9898, one
  client at a time, requests `NVA1` + command + token + payload, replies
  `NVR1` + status + payload, little-endian; commands for processes (PING,
  RUN, KILL, WAIT, PS), files (PUT, GET, LS, RM, MKDIR, MOVE), input (KEY,
  TYPE, INPUT, MOUSE), the screen (SCREEN, SHOT, WINLIST, FOCUS) and the
  agent (POWER, QUIT, UPDATE). Version 2 only adds bits and replies a
  version-1 peer ignores; a version-1 nvremote works with a version-2
  agent, and a version-2 nvremote sets the new bits only when asked.
- **The token** in `C:\NVAGENT.KEY` (8 to 64 characters) travels in clear
  text with every request; `/allow <host IP>` limits who may connect; the
  agent is a remote-administration backdoor for a test machine on a home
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
  DirectX programs need the capture card; injected `keybd_event` and
  `mouse_event` input does not reach DirectInput.

**The nethid board** (outside this repository) is the hardware answer to
that last gap and the planned input path for the bare-metal PC: a
microcontroller board that is a real USB boot keyboard and mouse, driven over
WiFi (TCP 4242, host CLI `nethid`). `run-win98.sh` passes it to the guest
(`VM_NETHID`, default 1; `host-setup.sh` step 5 adds its udev rule);
verified in the VM 2026-11-14 (typing, combinations, DirectInput, exact
`moveto`, the startup menu in boot protocol). environment.md 5.13.

**nvinput.vxd** is the software fallback: a small dynamic VxD that puts scan
codes into VKD (`VKD_Force_Keys`) and mouse packets into VMOUSE
(`VMD_Post_Pointer_Message`, `VMD_Post_Absolute_Pointer_Message`), where
the hardware's own input enters, so DirectInput games, DOS boxes and the
Ctrl+Alt+Del handler see it. It is separate from the driver **by design**
(the owner's decision, 2026-11-10): the graphics driver contains no
networking or remote-control code. nvinput.vxd is built with the same
toolchain as nv50core.vxd but shipped only with the test tools
(`install/out/bench/`, the kit's `BENCH\`), never installed with the
driver; nv50core.vxd and `api.h` know nothing of it, and its interface is
`tools/win98/nvinput/nvinput.h` (DeviceIoControl codes `0x4E49000x`:
INFO, KEYS, MOUSE, LOG). nvagent loads it on the first request that asks
for the VxD path (`--vxd`, or `/vxdinput` for every request) from its own
directory or `C:\NVAGENT\`, and closes it after 10 minutes unused, on
`nvremote input unload` and at exit, but never by itself once a mouse
packet went through (VMOUSE may keep the pointer it was handed): a VxD
that has posted mouse packets stays loaded until a reboot, and an updated
nvinput.vxd needs one (2026-11-13). Each service call is checked against
the device's own DDB first and logged before (port 0xE9, so a crash in the
VM leaves the last line on the host) and after (a ring nvagent copies into
its log). The register conventions came from the DDK documentation; the
VM settled them, with one correction: VMOUSE's button bits are 0x20 left,
0x10 right, 0x08 middle, 0x04 button 4 (the DDK pages had right and
middle swapped) (`tools/win98/nvinput/SOURCES.md`, 2026-11-13).
