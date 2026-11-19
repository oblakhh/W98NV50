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
| `nvlegacy-igpu-vgamem` | root-owned helper: the iGPU's VGA memory decode (Miscellaneous Output bit 1) `off`/`on`/`status` for the fixed 0000:00:02.0, through `/dev/port`; only that bit changes | current | keep | the direct way for `igpu-vga.sh vgamem-off`; without it the write goes through the stopped VM's monitor (2026-11-14) |
| `host-setup.sh` | root-side setup: nouveau blacklisted and out of the initramfs, driverctl's hook copied to `/etc`, `/dev/vfio` group, sudoers, the bind and iGPU helpers, the udev rule of the external USB keyboard and mouse (`VM_NETHID`), mutter's ignore rule | current | keep | refuses to run without `SUDO_USER` (no built-in user name) |
| `igpu-vga.sh` | the iGPU's PCI I/O decode off/on/status around VM runs; `vgamem-off`/`vgamem-on`: its VGA memory decode (Miscellaneous Output bit 1), written by `nvlegacy-igpu-vgamem` when installed, else through the stopped VM's monitor | current | keep | without `off` the card's option ROM never finishes (2026-11-01); without `vgamem-off` and "Init Display First: IGP" the guest's 0xA0000 accesses end in the iGPU: text modes are dots (2026-11-14) |
| `romguard.py` | keeps the guest's video ROM shadow (0xC0000-0xCFFFF) as the POST left it: polls it through the monitor, writes it back through the gdb stub after the VDD's blank fill; started by `run-win98.sh` | current | keep until QEMU honours the read-only PAM range under KVM | 12 restores in 12 DOS-box round trips, the shutdown after them powers off (2026-11-14) |
| `make-transfer.sh` | creates `$DISK` (8 GB qcow2) and `$TRANSFER` (2 GiB, MBR + FAT32 at 1 MiB) | current | keep | run once per setup |
| `make-games.sh` | builds the games disk from `$GAMES_SRC`, CD images left out | current | keep | E: in the guest |
| `package.sh` | gathers the driver and the guest tools into `install/out/` | current | keep | the last step of `make win98` |
| `deploy.sh` | copies `install/out/` (or `DEPLOY_OUT`, e.g. another build's worktree for an A/B) to the share directory and, with the VM off, onto the transfer disk (`D:\NV50`, `D:\BENCH`, `D:\DEVCOPY.BAT`) | current | keep | `make deploy`; the share copy has no reader until the guest's SMB side exists |
| `install-display.sh` | installs a display driver from an INF on the guest by driving Display Properties blind (Have Disk, restart) | outdated | keep; recheck before use | the only scripted first install from a snapshot; its key sequence was proven on the VBEMP snapshot `p2-base` before the driver tab existed (the script's header says so) |
| `cycle.sh` | restarts the VM with the current build: graceful shutdown, `deploy.sh`, boot with the nvagent port forwarded, steers the startup menu, waits for the display driver | current | keep | the dev loop after `make win98` |
| `poststate.py OUTDIR [--stay] [--wait S]` | what of the card's state survives a VM start, and whether Windows boots from it: starts the VM held before its first instruction (`run-win98.sh`'s `VM_HOLD`), dumps PMC, PBUS, PFIFO, PFB's fault registers and PDISPLAY through the monitor there (BAR0 assigned for the moment through the guest's configuration ports), again when SeaBIOS has locked the ROM shadow (after the POST) and on the desktop, samples the card's line of `/proc/interrupts` every second, waits for the driver and the agent, prints the VxD's error, storm-guard and attempt lines, shuts Windows down; dumps in `nv50tool dump`'s format | current | keep | found the pending-interrupt freeze (2026-11-15, docs/hw/display.md "What survives the VM's POST"); the check after any Linux session whose state is in doubt |
| `runtest.sh` | runs `D:\BENCH\NAME.EXE ARGS` through Start > Run, waits for its `NAME: done` line, saves its log to `$OUT`, prints lines, failures and HAL FAULT lines; exit code for scripts | current | keep | every guest test run |
| `glrun.sh` | `glrun.sh NAME ARGS`: copies the built nv50gl.dll into the guest's SYSTEM directory and `NAME.exe` to `C:\GLT` through nvagent, runs it and prints runtest.sh's line; no restart (`GLRUN_NOWAIT=1`: starts it and returns) | current | keep | the dev loop of the ICD: the DLL can be replaced while no process has it loaded |
| `eipsample.py [--seconds S] [--hz N] [--module NAME=BASE[:SIZE][,NMFILE]]... [--out FILE]` | a sampling profile of the guest through the QEMU monitor: EIP and CS from `info registers` 25 to 40 times a second (each sample a short connection, so `romguard.py` keeps polling), the shares by ring, by module and, with an `nm -n` listing of the module's unstripped image, by function; for nv50gl.dll an unstripped copy linked with the Makefile's recipe without `-s` has the same addresses | current | keep | found Unreal Tournament 2003's per-frame glFinish wait in the ICD (2026-11-16, docs/compat.md); the host's `perf` is not allowed to sample the guest (`kernel.perf_event_paranoid` 4) |
| `gates.sh` | the six VM gates through `runtest.sh` (`--hal`: item 11's haltest runs too), summary in `$OUT/gates.txt` | current | keep | the check after every driver change (testing.md) |
| `run3dm.sh` | 3DMark2001 SE's default benchmark from the desktop shortcut, score and details captured to `$OUT` | current | keep | the performance check (testing.md 4.3) |
| `dosbox-rt.sh` | opens an MS-DOS Prompt, N Alt+Enter round trips, `exit`; checks a picture after every switch (`DOSBOX_PICTURE=0`: not, for a card without a screen), every mode set's result, `[E]` lines and the mini-VDD's release | current | keep | no other test covers the DOS box (it broke unnoticed, 2026-11-14) |
| `nvreg.sh` | `nvreg.sh NAME VALUE\|del ...`: sets or deletes DWORDs under the guest's `HKLM\Software\nvlegacy\nv50` through nvagent (a .reg file merged by `regedit /s`): the switches that are not settings (`MiniVDD`, `DosSecond`, `DosFlip`, `DosRetrace`, `DosFlipTest`, `LfbWC`, `RescanTest`, `DispTest`, `DispFallback`, `LogTo`) | current, 2026-11-19 | keep | the mini-VDD's tests (docs/testing.md) |
| `gl-dosbox.sh` | `gldemo always` in a window, an MS-DOS Prompt opened and switched N times between full screen and window, closed; checks nv50gl.dll's log: the display seen going each time, frames dropped, the copies back, gldemo's picture right at the end, no failed mode set, no FAULT or [E] line; summary `$OUT/gl-dosbox.txt` | current | keep | gate 8.2's DOS box item; needs romguard.py running (nothing in it holds the monitor socket) |
| `vmctl.py` | the VM's HMP monitor: `shot`, `keys`, `type`, `hmp`, `wait-quit`, `click` | current | keep | how the agents drive the guest |
| `vm-input.sh` | attaches or detaches the host's keyboard and mouse to a running VM (evdev) and sets `mouse_set 2` | current | keep | the owner's input without a VM restart |
| `vmget.sh` | copies files off C: from a raw copy of the qcow2 | current | keep | BOOTLOG.TXT, SYSTEM.DAT, NVLOG.TXT |
| `w9xreg.py` | prints keys of a Windows 9x registry file (CREG) | current | keep | reading the guest's registry on the host |
| `fbdump.py` | reads a surface out of the guest's memory through QEMU's `memsave`, exactly, as PNG; `--phys` reads guest physical memory (`pmemsave`), e.g. a VBE desktop in the card's BAR1 before nvagent runs | current | keep | the pixel-exact view of VRAM |
| `capd.py`, `capd-install.sh` | the one reader of the capture card, a systemd user service from login (`nvlegacy-capd`): keeps the stream open all the time, writes `latest.jpg`, fans the frames out to any number of clients on `stream.sock`, reads again after a re-plug | current | keep | the card's EDID exists only while its stream is open (2026-11-08); a closed stream left the i3 without port 1 (2026-11-15) |
| `capview.sh` | a live window on the capture card: a client of capd (start and close it at will); without capd it reads the device itself | current | keep | for the owner's eyes |
| `capshot.py` | one frame from the capture card (or capview's file), colour planes put back, no-signal frames skipped | current | keep | screen checks |
| `camshot.sh` | one frame from the webcam aimed at the monitor | superseded for the digital output (capture card, 2026-11-06) | keep | still the only view of the analog monitor, and the webcam records timing videos |
| `vbe-modes.sh` and `vbe-iso/boot/grub/grub.cfg` | the card's VBE mode list through GRUB's `videoinfo` in a throwaway passthrough VM; `VBE_STD=1` self-test on QEMU's VGA | unused since phase 0 (it produced `ref/dumps/2026-11-01-vbe-modes.txt`) | keep | repeatable for another card or VBIOS, and the only way to get the list without a guest |

### tools/capture/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `capwatch.py` | a client of capd's `stream.sock`: every frame's box (`--box X,Y,W,H`, e.g. a status bar) against a reference frame, the frames that differ counted and the first few saved with the frame before; nothing else kept | current, written 2026-11-18 | keep | one-frame glitches a single `capshot` never catches: the display start caught between its registers in a DOS box (`docs/hw/display.md` "Release and DOS boxes"); sees every second frame of a 60 Hz picture |
| `compare.py` | image diff of a golden image against a capture (mean difference, fraction of pixels over 8/255, threshold) | unused: no golden images exist | keep until the golden-image plan is decided, remove with the plan otherwise | `tests/sdk/README.md` names it as the judge of the planned XP comparisons (testing.md 5) |

### tools/linux/ (the card from Linux)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `nv50tool.c` | the bring-up and card-test tool over VFIO (testing.md 2.3) | current | keep | header comment lists every command (completed 2026-11-14) |
| `bringup.c`, `bringup.h` | the bring-up checks (init, channels, fill, copy, sysmem), shared by `nv50tool` and the simgpu integration tests | current | keep | one implementation for the card and the model |
| `stress.c` | `nv50tool stress`, the phase-1 stress test | current | keep | also run round-limited in `make test` |
| `hw-test.sh` | the `make hw-test` sequence | current | keep | |
| `glstrings.py` | phase 8 G15: what OpenGL a Windows program asks for, from its PE files on the host: OpenGL imports, `gl*`/`wgl*`/`glu*` names and extension names found as ASCII or UTF-16LE strings (with the filter that drops non-GL tokens, listed as "not counted"), OpenGL modules named, pixel-format and driver hints, requirement messages, vendor strings, other 3D APIs; per file or aggregated per game directory (`--aggregate`), zip, .pk3 and self-extractor members in memory (`--archives`), Markdown or JSON; strictly read-only, standard library only | current (2026-11-15) | keep | `make test` runs `tools/linux/tests/test_glstrings.py`; the results are compat.md's "OpenGL in the owner's games" |
| `gl-gpu/gl_gpu.c` | `build/gl-gpu`: the OpenGL driver `gl/` linked with the in-process core, its `gl_os` over `nv50_bo_alloc`, `bringup.c`'s channel and `nv50_fence_wait`; runs `gl/tests/scenes.c` on the card and the copy out, and `tex/wrap` once more under `GL_OPT_CLAMP_SPEC`, since G10 `aniso` once more with its `gl_os.aniso` forcing 16; since G8 the GL opened with `GL_OPT_EXT_TEST` (caps.c's pending rows work) and the extension entries bound from `gl_drv_get_proc` (testing.md 2.6) | current (2026-11-15, phase 8 G1, G5, G8) | keep | in `make hw-test`; a subdirectory, since nv50tool links `tools/linux/*.c` |
| `gl-ref/gl_ref.c` | `build/gl-ref`: the same scenes on the host's Mesa (llvmpipe, offscreen through EGL's surfaceless platform, libEGL opened at run time, `LIBGL_ALWAYS_SOFTWARE`): a check of the scenes' models against an independent GL; the checks about gl/'s own limits and the card print "known", and where the host's Mesa is older than ref/mesa's (G10's `fog/across`) (testing.md 2.7) | current (2026-11-16, phase 8 G8, G10) | keep | `make gl-ref-check`; not in `make test` (it follows the host's Mesa); never touches the card |
| `mmiotrace-nouveau.sh` | mmiotrace of nouveau binding the card and running kmscube, read from the non-consuming `trace` file (trace_pipe loses data on this kernel, 2026-11-01); procedure in environment.md 4.6 | unused since phase 1 (the reference trace is in `ref/dumps/`) | keep | needed again for any new nouveau reference sequence; binds through `nvlegacy-gpu-bind nouveau` (fixed 2026-11-14), refuses to run without `SUDO_USER` |
| `nouveau-dump.sh` | MMIO dump under nouveau through `nvapeek`, converted to `nv50tool dump` format | current (2026-11-08, 2026-11-10) | keep | rule 5's reference dumps; the extra PNVIO and PTHERM ranges of the fan dump (2026-11-10) were added by hand, a ranges option would make that repeatable |

### tools/gen/ (generators and checks)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `fetch-refs.sh` | `ref/` clones at the pinned commits; `--status`, `--latest` | current | keep | build.md "Reference sources and pins" |
| `watcom_check.py` | `make watcom-check`, eight steps | current | keep | enforces rule 2 and the toolchain facts |
| `watcom_probes/` (27 files) | one Open Watcom fact each, with its `expect:` line | current | keep | step 1 of watcom-check; a Watcom update that changes a fact fails there |
| `abi_layout.py` | api.h's layout read out of the objects of four compilers | current | keep | watcom-check step 5, rule 3 |
| `check_portable.py` | the Watcom subset by regex, no Watcom needed | current | keep | `make test` |
| `check_version.py` | the release version: `core/include/nv50core/version.h` against itself, the INF's `DriverVer` and the top of the four user documents (build.md "The version") | current (2026-11-18) | keep | `make test` |
| `check_imports.py` | PE import audit against the Win98 SE export lists; makes the lists | current | keep | every MinGW binary's build |
| `check_ne.py` | NE audit (dangling segment fixups, expected version) | current | keep | `nv50.drv`, the Win16 tools |
| `w9xfix.py` | post-link fixes: `vxd`, `check-vxd`, `expver`, `shared`, `check-shared` | current | keep | replaces fixlink |
| `check_headers.py` | `make gen-check`, seven checks of the generated headers | current | keep | needs `ref/` |
| `rnnwalk.c` | an independent oracle over envytools' librnn | current | keep | gen-check step 4 |
| `extract-ctxprog.sh`, `ctxprog/` (`harness.c`, `shim/`, `nouveau/` verbatim with `SOURCE`) | the NV92 context program from nouveau's generator | current | keep | `make gen-ctxprog`; `--check` in `make test` |
| `mmt2trace.py` | MMIO traces: convert nouveau's, normalise ours, compare, check, update, srccheck | current | keep | `make test`, `make gen-traces` |
| `nvapeek2dump.py` | `nvapeek` output to `nv50tool dump` format | current | keep | `nouveau-dump.sh` |
| `nvbios_fixture.py` | the VBIOS init-script listing as a test fixture | current | keep | `make gen-bios`: the committed listing of `test_bios`'s synthetic ROM (`core/tests/bios/synthetic-scripts.txt`); `test_bios` runs it at test time on a card ROM's nvbios output (no card listing is committed) |
| `d3dasm.c`, `d3dasm.h` | a D3D shader assembler for tests (host) | current | keep | shader tests, `shader-gpu`, d3d8test's build-time shaders |
| `ddi_layout_check.sh` | `make ddi-check`, and `--layout-only` in `make test` | current | keep | |
| `drv16_layout_check.py` | `make drv16-check` | current | keep | |
| `rs2c.py` | windows-rs bindings to a C header for ddi-check | current | keep | Microsoft's own declarations as a reference |
| `gldispatch.py` | the OpenGL 1.1 entry table of the ICD: `extract` (gldrv.h to `gl/gen/gl11.in`), `gen` (`gl/gen/gl_entries.[ch]`: implemented, derived and stub entries; since G18 every entry leaves its number in `gl_entry_cur` for the log line of a GL error), `check-ref` (the input against Mesa's gldrv.h and ReactOS's glfuncs.h, `gl/glapi.h`'s enums against Mesa's GL/gl.h) | current (2026-11-15, phase 8 G1) | keep | `make gen-gl`; `gen-stale` in `make test`; `check-ref` in `make gen-check` |
| `tests/test_gen_tools.py` | the checkers' self-tests | current | keep | `make test` |

### tools/remote/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `nvremote.py` | a shim since 2026-11-18: runs the nvagent repository's host client (`$NVAGENT_DIR/host/nvremote.py`, default `../nvagent` next to this repository) with the same arguments; exit 127 with a message when it is missing | current | keep | every script that calls `tools/remote/nvremote.py` keeps working (the VM through `VM_AGENT_PORT`, the bare-metal PC) |
| `winupdate.sh HOST KEYFILE` | the current build's driver files onto a PC that runs nvagent: each file that differs goes to `C:\NVUPD\` and into `WININIT.INI`'s `[rename]` (Windows replaces the files in use at the next boot), also into `C:\NVLEGACY\`; then a restart through the agent, the wait for it and a check of the files; refuses while an NVLOG runs (a hidden console program holds up the shutdown) | current | keep | the i3, 2026-11-15 |
| `test_shim.py` | the shim: arguments and exit code pass through, a relative `NVAGENT_DIR`, the message when the client is missing | current | keep | `make test` |
| `README.md` | what stays here and where the agent went | current | keep | the agent's own reference (protocol, installation, security, nvinput.vxd and its VM test plan) is the nvagent repository's `host/README.md` |

### tools/simgpu/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `simgpu.c`, `vm.c`, `fifo.c`, `gr.c`, `sg_internal.h`, `simgpu.h` | a G92 device model written from envytools' documentation, never from the core's code | current | keep | the core's integration tests run against it (`core/tests/sim/`) |
| `tests/` (`sgt.h`, `test_simgpu_*.c`) | the model's own tests | current | keep | `make test` |
| `README.md` | the model's rules, sources and limits | current | keep | |

### tools/dos/ (the bare-metal PC before Windows)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `pcidump/` (`PCIDUMP.EXE`, `PCISET.EXE`, `build.sh`) | 16-bit DOS, Open Watcom. `PCIDUMP`: every PCI function's IDs, BARs, IRQ line and pin, the bridges' bus numbers and I/O/memory windows, 256 bytes of the LPC bridge, every bridge and every card, the LPC PIRQ routing, the `$PIR` table with its checksum and INT 1Ah B10Eh; writes nothing. `PCISET BB:DD.F REG.W VALUE`: single register writes with read-back | current | keep | found why PCI cards hung Windows 98 on the i3 (2026-11-15, install/BAREMETAL.md section 2); `PCIDUMP` is in the bare-metal kit's `BENCH\`. A lesson from that session: the address map changes with the cards in the slots, so ranges for `PCISET` are picked from a dump of the same configuration |
| `vgatest/` (`VGATEST.EXE`, `build.sh`) | 16-bit DOS, Open Watcom. `VGATEST [seconds] [13]`: colour bars in mode 13h, then in VBE 0101h (640x480x256, banked through 4F05h), then the starting mode again; each step written to port 0xE9 first (QEMU's debugcon in the VM: the last step before a crash is on the host), the INT 10h answers to the screen and `C:\VGATEST.LOG` | current | keep | DOS programs in graphics modes in the full-screen DOS box (open-points section 2); in the kit's `BENCH\`. Its first build trashed the DOS box's memory through an Open Watcom `-ox` miscompile (issues/, 2026-11-15); the drawing builds its far pointers per row since |
| `lfbtest/` (`LFBTEST.EXE`, `DOS32A.TXT`, `build.sh`, `selftest.sh`) | 32-bit DOS, Open Watcom, DOS/32A bound in (`wcl386 -bt=dos -l=dos32a`; DOS/4GW stops in a Win98 DOS box on a 4 GB PC: "DOS/16M error: [6] not enough memory", the i3 2026-11-15). `LFBTEST [seconds] [mode]`: VBE 4F00h/4F01h for a 640x480 mode with the linear framebuffer (32, else 24, else 8 bpp; or the hex `mode` given), the card's BAR1/BAR3 from the PCI BIOS (where PhysBasePtr lies: BAR3 + 16 MiB on the GTS 250), 4F02h with bit 14, DPMI 0800h on PhysBasePtr, colour bars in a white frame through that mapping (8 bars: red, green, blue, yellow, cyan, magenta, grey, black; at 8 bpp VGATEST's 15), read back, held `seconds` (default 5), mode 3 again; each step to port 0xE9 first, the answers to the screen and `C:\LFBTEST.LOG` (appended before the way back too). `DOS4GW.EXE` (Tenberry's extender from Open Watcom's `binw`, royalty-free with programs built by Open Watcom, banner kept: `build.sh` quotes the terms) must sit in the current directory, `DOS4GPATH` or `PATH`. `selftest.sh`: the program under FreeDOS in a throwaway QEMU with QEMU's own VGA (no card, no Windows VM) | current, written 2026-11-15; `selftest.sh` passes (0142h 640x480x32 and 0101h drawn and read back, a bad mode refused); not yet run on the card | keep | the check of BAR3's VBE alias (docs/open-points.md section 5, `docs/hw/display.md` "Framebuffer address"): with the alias the bars show in a full-screen DOS box under our driver, without it the screen stays black; in the kit's `BENCH\` with `DOS4GW.EXE` |
| `vbepace/` (`VBEPACE.EXE`, `build.sh`, `selftest.sh`) | 32-bit DOS, Open Watcom, DOS/32A bound in. `VBEPACE [seconds] [phases] [mode]`: what a DOS game's timing and page flips meet, measured inside the DOS program with the time-stamp counter: `h` a loop whose gaps are the stretches the program did not run, `t` the same under a 120 Hz timer (PIT and INT 8 as Build-engine games set them: the ticks' intervals, late and made-up ticks), `v` the VBE mode (800x600x8 with a linear framebuffer, or the hex `mode`) and port 3DAh's retrace period and length, then page flips through a ring of up to 7 pages with the timer running: `w` 4F07h BL=80h, `n` the program's own wait and BL=00h, `f` BL=00h unsynchronised, `p` the protected-mode interface (4F0Ah), `c` the VGA's CR0C/CR0D alone through the ports once a retrace (for the driver's trap of the display start), `m` the linear framebuffer's speed (a page filled a byte at a time in columns and rows: ns a byte); each call's length and the flips' intervals as histograms. The pages carry a white band over their last tenth, so `tools/capture/capwatch.py` counts frames shown from a wrong start. The phases run in the order given (`vhtwnfp` runs the loops full screen). Report to the screen and `C:\VBEPACE.LOG`, steps to port 0xE9; puts the PIT and INT 8 back. `selftest.sh` runs it under FreeDOS in a throwaway QEMU (the program, not the numbers) | current, written 2026-11-18 | keep | Duke Nukem 3D's pacing and its frames from a wrong start in a full-screen DOS box on the i3 (`docs/compat.md`, `docs/hw/display.md` "Release and DOS boxes"); in the kit's `BENCH\` |

### tools/win98/ (guest side)

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `Makefile` | builds every guest tool (MinGW, Watcom for Win16) | current | keep | |
| `README.md` | notes that belong next to the guest tools' code (the log target, per-tool details); the inventory is this file | current | keep | rewritten 2026-11-14: stale entries gone, pointer here |
| `common/tlog.h`, `common/tlog16.h` | where the 32-bit and Win16 tools write their lines (port 0xE9 or the VxD's ring, as the VxD answers) | current | keep | |
| `ddtest/` | DirectDraw HAL checks | current | keep | phase 3 gate tool, regression suite |
| `d3dtest/` | DX7 Direct3D checks | current | keep | phase 5 gate tool, regression suite |
| `d3d8test/` (with `shaders.asm`) | DX8 path and shader checks | current | keep | phase 6 gate tool, regression suite |
| `gammatest/` | gamma ramps through GDI, DirectDraw, D3D8 | current | keep | |
| `haltest/` | the HAL from several processes at once: stress, state blocks, killed owners, the lock's switches; faults injected into each entry point (`haltest fault`, the `SehTest` switches) | current | keep | stabilisation items 11 and 12 (docs/plans/hal-lock-plan.md section 8, docs/plans/seh-plan.md section 6) |
| `sehtest/` | the HAL's structured-exception frame (`hal32/seh.h`) in an ordinary process: faults caught and answered, registers, fs:[0] and x87 state afterwards, RtlUnwind or the CONTEXT variant | current | keep | stabilisation item 12 (docs/plans/seh-plan.md step 0) |
| `gdibench/` | GDI timing and pixel checks, matrix, soak | current | keep | phase 2 gate tool |
| `xmmtest/` | SSE state across task switches | current | keep | in the bare-metal kit: the same question on a real CPU |
| `inputtest/` | what DirectInput receives | current | keep | nvinput.vxd's check; in `out/bench`, not in the kit |
| `nvlog/` | the VxD's log ring into a file | current | keep | the log on a PC |
| `nvset/` | the driver's settings from the command line; `NVSET rescan` looks at the ports again (`DISP_RESCAN`) and sends the settings escape when the screens changed, as the tab does | current | keep | |
| `iniset/` | one key of an INI file (SYSTEM.INI `[display]` for a test boot) | current | keep | |
| `dispprobe/` | where the VBE display start lives, vertical blank (phase 3 H3) | outdated (its question is answered, 2026-11-02; VBE path only) | keep | it is in the bare-metal kit, where the same probe answers it for a real PC's VBIOS |
| `gltest/` | the guest's OpenGL conformance test: `gl/tests/scenes.c` through GDI and the system's `OPENGL32.DLL` (bound by name at run time, as the games bind it; G8's extension entries through `wglGetProcAddress`; G10's aniso models take the tab's anisotropy, `aniso:forced` sets it to 16 for the group and puts it back), the pixel-format list, the window and display cases of G6/G7 (`swap`, `swap:NAME`: first, covered, move, resize, front, interval, mode, gamma, dropped), `wglShareLists` (`share`, G5), process death, the generic fallback (docs/testing.md 3.2) | current | keep | the G2 check and every later gate's `gltest <group>`; links `gl/tests/scenes.c` and `hal32/crt.c`, SSE2 like gl-gpu's host build |
| `gldemo/` | a small visible OpenGL program doing what a game does with its window and the display (steps G6, G7): a textured cube over a floor in a window or full screen at a mode it sets (`full=WxHxBPP`), `interval=N` (`wglSwapIntervalEXT`), `gamma=G` (`SetDeviceGammaRamp`), `front`, `always` (draws while not active), `nap=N`, `secs=N`; `modes` goes through every 16- and 32-bpp mode the display lists, `cycle=N` full screen and back N times; Alt+Tab handling as a game's; keys Esc, V, G, F. It reads four corner marks of its picture back from the screen once a second (`gldemo: ok`/`FAIL` with the frame rate), shows the frame rate in the picture and a bar that crosses it once a second (tearing) | current | keep | the owner's look at the GL picture; gate 8.2's mode and cycle runs; `tools/vm/gl-dosbox.sh` |
| `glprobe/` | what Windows 98's `OPENGL32.DLL` and GDI offer an OpenGL ICD, read-only: the DLLs' versions and loader strings, `QUERYESCSUPPORT` for `OPENGL_GETINFO`, the `OpenGLdrivers` keys and INI sections, the pixel formats GDI describes, a generic context's strings, `GetRandomRgn(SYSRGN)` on a covered window, the cost of the rectangle calls and of one `GET_INFO`; lines where the driver logs and in `C:\GLPROBE.TXT` | run 2026-11-15 (VM and i3; docs/ddi/runtime.md 15a) | keep | phase 8 step G0 (docs/plans/opengl-plan.md section 8): its log settles U1, U2, U6, U7 of the plan's section 11; in the bare-metal kit's `BENCH\` for the i3's answer |
| `regpeek/` | `REGPEEK ADDR[xN] ...`: card registers through the installed nv50core.vxd's read-only REG_PEEK, each once or N times 1 ms apart, to the console and appended to `C:\REGPEEK.TXT`; for looking at the display engine while a full-screen DOS box or a game owns the screen | current | keep | 2026-11-15: the i3's full-screen DOS boxes without a signal on the capture card; in the bare-metal kit's `BENCH\` |
| `modlist/` | `MODLIST [NAME]`: the 32-bit modules (base, end, size, path) of each running process whose path holds NAME, through Toolhelp32, to debugcon (`modlist: ` lines) or the VxD's log ring and appended to `C:\MODLIST.TXT`; GUI subsystem without a window, so it can run beside a full-screen game without taking the focus; 16-bit modules (GDI.EXE, USER.EXE, their thunks) are not listed | current | keep | 2026-11-16: the modules beside the GP0 profiles (docs/plans/gl-perf-plan.md P8) |
| `wcopy/` | `WCOPY SRC DST`: a file or a directory tree copied with CopyFileA, same-size files skipped, one line per file to the console and `C:\WCOPY.TXT`; a Win32 copy inside the guest (Windows 98's XCOPY and XCOPY32 are DOS stubs that open a DOS box, which in the VM can hit its video BIOS fault) | current | keep | 2026-11-16: Quake III's 479 MB pak0.pk3 from the CD to the VM's games disk, where nvagent's PUT timed out |
| `nvinfo/` | loads the VxD from its own directory, GET_INFO, REG_PEEK | outdated | keep | written for the dynamic-load phase; with the driver installed it loads a second copy of the VxD (left out of the bare-metal kit for that reason); still the first probe on a guest without the driver |
| `vbetest/` | `drv16/vbe.c`'s VBE list from a Win16 app | unused (one run, 2026-11-01; not in `all`) | keep | a small diagnostic for the VBE fallback path (`NativeDisplay=0`) that nv50.drv still has |
| `hellodll/` | the toolchain probe DLL with the HAL's link recipe | current | keep | `make mingw-check` builds and audits it |
| `hello/loader.c` | runs the probe DLL variants on Windows 98 (`make -C tools/win98 hello-test`) | unused (answered 2026-11-01, toolchain.md open questions 1 and 5) | keep | the one way to confirm on the guest that a changed MinGW still makes DLLs Windows 98 loads |
| `exports/win98se/*.txt` | the Win98 SE export lists (KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT, DDRAW; 5825 names) | current | keep | the import audit's authority |

### install/

| Name | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `README.md` | the release's short install guide (the kit's `README.TXT`), then what each file here is | current | keep | |
| `BAREMETAL.md` | the full installation guide for a real PC; shipped as `GUIDE.TXT` | current | keep | |
| `baremetal.sh` | `make baremetal`: the release kit and `nv50-legacy-<version>.zip` | current | keep | |
| `install.bat` | copies the five driver files into `WINDOWS\SYSTEM` from the DOS prompt | current | keep | updates on a PC |
| `devcopy.bat` | the dev loop's `D:\DEVCOPY.BAT` | current | keep | |
| `nv50mode.reg`, `nv50mode.bat` | colour depth 32 at 640x480 in `Config\0001\Display\Settings` (back to nv50.drv) | current | keep | the way out of the vga.drv trap |
| `vgamode.reg`, `vgamode.bat` | colour depth 4 (vga.drv) | current | keep | the way back to VGA; the `.bat` imports with the DOS REGEDIT (untried on the PC) |
| `logcom1.reg`, `logauto.reg` | `LogTo` 7 (the log on COM1 too) / 0 (automatic) | current | keep | |
| `lfbwc0.reg`, `lfbwc1.reg` | `LfbWC` 0 / deleted: the VBE modes' linear framebuffer uncached / write-combining (docs/hw/card.md) | current, 2026-11-19 | keep | in the kit |
| `minivdd0.reg`, `minivdd1.reg`, `dosflip0.reg`, `dosretr0.reg` | the mini-VDD's switches: `MiniVDD` 0 / the four switches deleted (defaults) / `DosFlip` 0 / `DosRetrace` 0 (docs/plans/minivdd-plan.md) | current, 2026-11-19 | keep | in the kit |

### Makefile targets that check or generate

| Target | Purpose | Status | Recommendation | Reasoning |
| --- | --- | --- | --- | --- |
| `test` | everything without hardware (testing.md 1) | current | keep | |
| `hw-test` | the card tests (testing.md 2.2) | current | keep | |
| `watcom-check` | toolchain.md's Watcom facts | current | keep | part of `test` |
| `mingw-check` | the DLL recipe and import audit | current | keep | part of `test`; the provisional deny list went 2026-11-14 |
| `gen`, `gen-ctxprog`, `gen-gl`, `gen-bios` | regenerate the register headers, the context program, the GL entry table, the synthetic ROM's nvbios listing | current | keep | `gen-bios` needs `ref/envytools` built |
| `gen-stale` | the committed headers equal a fresh generation | current | keep | part of `test` |
| `gen-traces` | rewrite the golden MMIO traces | current | keep | |
| `gen-check`, `shader-hw-check`, `ddi-check`, `drv16-check` | cross-checks against `ref/` | current | keep | build.md |
| `win98`, `deploy`, `baremetal`, `clean` | builds and packaging | current | keep | |


### Generators and checks outside tools/

| Name | Purpose | Status |
| --- | --- | --- |
| `core/hw/gen/gen_regs.py`, `test_gen_regs.py`, `rnndb/` (snapshot) | the register and method headers from envytools rnndb | current |
| `shader/tests/nv50_hw_check.py` | `make shader-hw-check`'s envydis/envyas round trip | current |
| `hal32/ddi/tests/ddi_layout.py`, `layout.c` | `make ddi-check` | current |
| `shader/tests/gpu/` (`build/shader-gpu`) | the compiler's programs on the card | current |
| `gl/tests/` (`scenes.c`, `fake.c`, `test_gl_*`) | the GL conformance scenes (card and, from G2, guest) and gl/'s host tests | current (2026-11-15) |
| `core/tests/sim/` | the core over simgpu | current |

## Proposals

Done 2026-11-14: removed `tools/capture/grab.sh`, `tools/vm/smb.conf`
(its settings are in environment.md), `tools/win98/nvblit`, `pm16test`,
`e9test`, `tabprobe` and `exports/denylist-provisional.txt` (with
`--deny` in `mingw-check`; `check_imports.py` keeps the option), the stale
`tools/vm/` VM patterns in `.gitignore`; rewrote `tools/win98/README.md`;
fixed `host-setup.sh`, `mmiotrace-nouveau.sh`, `install-display.sh`'s
header, `nv50tool.c`'s header and `tools/simgpu/README.md`.

Open: `tools/capture/compare.py` (decide with the golden-image plan);
`install-display.sh`'s key sequence (recheck on a snapshot before use).

## How each family is used

### Host-side VM scripts

A VM session goes: card on vfio-pci (`switch-gpu.sh vfio`), the capture
stream open (capd, the user service, holds it from login; without it
`capview.sh`) so the card sees the capture card's EDID, `run-win98.sh` (it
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
`$DEBUGCON`. The dev loop is `make win98`, `cycle.sh`, then `gates.sh`
(and `run3dm.sh`, `dosbox-rt.sh` where they apply); their logs and
captures go to `$OUT` (`tmp/vm` in the repository, gitignored; `tmp/`
holds scratch work, anything useful long-term moves into `tools/`).
Setup-time scripts: `host-setup.sh`, `make-transfer.sh`,
`make-games.sh`, `vbe-modes.sh`. The details and every quirk are in
environment.md.

### Linux card tools

`nv50tool` brought the card up one command at a time (`info`,
`vram-test`, `init`, `chan-test`, `fill-test`, `copy-test`, then `stress`
for an hour) and is still the way to try anything on the card before the
VxD does it: the display engine (`disp-probe`, `disp-init`, `disp-set`,
`native-set` run the VxD's own sequence; `disp-reset`, the display
recovery's test hooks `--fail-set`, `--early-take`, `--stick-intr`,
`--fallback` beside `--fail-init` and `--skip-super`: testing.md 2.3), the VBIOS interpreter
(`bios-trace`, `post`), clocks and the fan. `build/shader-gpu` runs the
compiler's programs on the 3D engine against the CPU interpreter, and
`build/gl-gpu` the OpenGL driver's scenes against their models
(`build/gl-ref` the same scenes on the host's Mesa, no card). `make
hw-test` runs the regression subset of all three. `nouveau-dump.sh` and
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

Applications are read on the host before they run: `glstrings.py`
(`tools/linux/`) lists the OpenGL a game's executables and renderer DLLs
name and import (phase 8 G15, testing.md 4.2); it only reads the files and
never runs anything from them.

### Guest-side test programs

All 32-bit tools are CRT-free MinGW programs (their own entry point,
`-nodefaultlibs` or kernel32/user32 only, imports audited at build time);
the Win16 ones are Open Watcom programs audited with `check_ne.py`. Their
lines go where the driver's go (`tlog.h`): port 0xE9 in the VM, the VxD's
ring on a PC, each line prefixed with the tool's name. A check is `ok` or
`FAIL`, the last line counts the failures, 0 is the pass. The gate tools
(gdibench, ddtest, d3dtest, d3d8test, gammatest) grow with every feature:
a feature is advertised once its scene passes (rule 1). The probes
(dispprobe, vbetest, the hello loader, xmmtest, inputtest, sehtest) each answered one question about Windows 98 or the hardware;
their answers live in the topic documents. testing.md section 3 has the
arguments, the latest results and how to run them headless.

### Remote control: nvagent, nvremote, nvinput.vxd

The host drives a Windows 98 machine over TCP the way `vmctl.py` drives
the VM: `nvagent.exe` on the guest, `nvremote.py` on the host. Written
for the bare-metal PC; in the VM it runs through `VM_AGENT_PORT`
(environment.md 5.17) and passed its checks there (2026-11-10,
2026-11-13).

**Its own repository since 2026-11-18: nvagent.** The agent, its input
VxD and the host client are not part of the driver and left this
repository and its kit (history kept, `git subtree split`). Where it is
found: `$NVAGENT_DIR`, default `../nvagent` next to this repository (a
relative path counts from this repository's root). `make` there builds
`build/nvagent/nvagent.exe` and `build/nvinput/nvinput.vxd` with the same
toolchains; `make test` runs its protocol test. Here,
`tools/remote/nvremote.py` is a shim that runs `$NVAGENT_DIR/host/nvremote.py`
(so `python3 tools/remote/nvremote.py ...` works as before, in every
script and from other local projects), and `tools/vm/package.sh` takes
`nvagent.exe`, its `.reg` files and `nvinput.vxd` from
`$NVAGENT_DIR/build/` into `out/bench` and so onto the VM's `D:\BENCH`
(without a build the guest keeps the copies it has; the VM's snapshots
have the agent installed in `C:\NVAGENT`). The full protocol,
installation, security and limits are in that repository's
`host/README.md`; in short:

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
  DirectX programs need the capture card; injected `keybd_event` and
  `mouse_event` input does not reach DirectInput.

**An external USB keyboard and mouse** that the host drives (a device
outside this repository, USB id 1209:0001) is the hardware answer to
that last gap. `run-win98.sh` passes it to the guest (`VM_NETHID`,
default 1; `host-setup.sh` step 5 adds its udev rule); verified in the VM
2026-11-14 (typing, combinations, DirectInput, exact positioning, the
startup menu in boot protocol). environment.md 5.13.

**nvinput.vxd** is the software fallback: a small dynamic VxD that puts scan
codes into VKD (`VKD_Force_Keys`) and mouse packets into VMOUSE
(`VMD_Post_Pointer_Message`, `VMD_Post_Absolute_Pointer_Message`), where
the hardware's own input enters, so DirectInput games, DOS boxes and the
Ctrl+Alt+Del handler see it. It is separate from the driver **by design**
(the owner's decision, 2026-11-10): the graphics driver contains no
networking or remote-control code. nvinput.vxd is built with the same
toolchain as nv50core.vxd, in the nvagent repository (until 2026-11-18
it was in this one and in the kit's `BENCH\`), never installed with the
driver; nv50core.vxd and `api.h` know nothing of it, and its interface is
nvagent's `nvinput/nvinput.h` (DeviceIoControl codes `0x4E49000x`:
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
middle swapped) (nvagent's `nvinput/SOURCES.md`, 2026-11-13).
