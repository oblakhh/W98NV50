# Handover: from the build container to the hardware (archive)

Frozen copy of the handover document, kept because provenance files and
code comments cite its sections ("HANDOVER.md §9.2"). It is not
maintained: the environment is `docs/environment.md`, the state of the
project `docs/roadmap.md`, the open items `docs/open-points.md`. The
decisions it asked for (§9) were all taken: headers written fresh
(§9.2), no VBIOS image in git (§9.3), read-back counts for phase 1
(§9.4), the merged branches deleted on 2026-11-13 (§9.5), and the design
document's home decided on 2026-11-13 (§9.1, `docs/DESIGN.md`).

Written 2026-10-30 at the end of the pre-hardware work. Audience: Claude
Code (and you) on the Ubuntu 26.04 LTS (GNOME) host of the Z77 rig with the GTS 250 in
it. Read `CLAUDE.md` first, then this file, then `docs/hw/bringup.md`.
DESIGN.md and docs/environment.md stay the spec and the runbook; this file says what
exists, what has never touched the card, and what to do in which order.

**Nothing in this repository has run on a GTS 250.** Every hardware
statement in the code and docs is "from source, unverified on hardware"
until a line in `docs/hw/STATUS.md` says otherwise.

## 0. Current state (2026-11-07, update this first)

Phases 0 to 6 passed (`docs/hw/STATUS.md`; phase 5 signed off by the
owner 2026-11-07 after watching 3DMark2000 and playing Unreal
Tournament; phase 6 the same night on his go-ahead after 3DMark2001's
Nature frames: all 17 tests on the card, 6585 3DMarks, d3d8test 195/0).
Next, in the order the owner set on 2026-11-07 (DESIGN.md "Scope
decision"): native modesetting with scaling and clone mode (plan:
docs/plans/modeset-plan.md), the driver tab, stabilisation, OpenGL. The
capture card is now the card's only display (owner, 2026-11-07):
capshot.py sees BIOS, menus and safe mode; under nv50.drv the VBIOS
lights only the DAC, so no picture there until native modesetting. The VM now has
a games disk (E:), QEMU's Sound Blaster 16 and the host's keyboard and
mouse (both Shift keys switch; docs/environment.md §4). All of it is on the `p0-hw-bringup` branch (not
merged, not pushed).

- **Phase 5** (`hal32/README.md` D0-D7, `hal32/d3d/`): the DX7 DP2 DDI in
  nv50hal.dll on DirectDraw's channel. D2 rasterisation and blending, D3
  textures (all 12 formats incl. DXT1-5, V8U8, X8L8V8U8, cube maps,
  managed textures, TEXBLT), D4 hardware T&L and user clip planes, each
  checked by `tools/win98/d3dtest` against the RGB device, the HAL device
  with software T&L or CPU-exact expectations (125 checks, 0 failures,
  since 2026-11-06 including every advertised Z/alpha function, blend
  factor and stencil op, DXT2/DXT4 and Z24X8). D5: all 27
  DX7 SDK Direct3D samples and the five tutorials run
  (`tests/sdk/README.md`); BumpEarth's device rebuild and the Enumerate
  tutorial's T&L choice fail by the programs' own bugs. D6: 3DMark2000's
  default benchmark completes (4306 3DMarks at the 60 Hz vertical blank)
  after the HAL took every system-to-video SRCCOPY itself. Fixed on the way
  (STATUS.md 2026-11-03): msvcrt imports in the shared-arena HAL hung
  Windows when a second Direct3D process started; flip chains move
  surface handles with the memory (render to texture in full screen).
  `tools/vm/fbdump.py` reads a surface's exact pixels out of the guest.
  Not done: colour keys in D3D, LASTPIXEL for lines, vertex blending,
  the Linux hw-test of clip distances (VM off), D7 (DX8/9 DDI).
  - Since the gate runs (2026-11-04 to 11-06, STATUS.md): 3DMark's monks'
    vertex spikes (VERTEX_ARRAY_FLUSH after writing the vertex ring) and a
    surface handle table that overflowed during the benchmark (entries
    freed with their top surface and on DestroySurface) are fixed, so the
    gate run's 4306 is superseded by 4318-4320 (three runs). Three review agents
    read the HAL, the VxD and the rules; their fixes are in, the rest is
    in docs/history/open-points-2026-11-13.md. Fan control (core/therm.c, the VBIOS's linear fan
    mode) runs in the VxD: 27 % and 48 C under 3DMark2000.
  - Environment: the host BIOS is set to "Init Display First: PEG"; a USB
    capture card on DVI gives a picture (`tools/vm/capshot.py`, colours
    swapped back), but the VBIOS's output choice for it varies from boot
    to boot; `tools/vm/fbdump.py 0x80038000 W H PITCH BPP` reads the
    screen exactly from VRAM. Windows fell back to the INF's vga.drv after
    a failed start once (Display Properties brings nv50.drv back).

- **Phase 4** (signed off 2026-11-03): the shader compiler's programs run
  on the GTS 250 from Linux (`shader/tests/gpu`, `build/shader-gpu`, a
  minimal NV84_3D driver over VFIO) and match the CPU interpreter:
  fixtures, the fixed-function suite with its linked chains, test_nv50's
  random programs (`make hw-test`). Hardware rules found on the way and
  handled in the backend / sampler: texture results are waited for only
  through the first destination register (emit.c tex_wait), unread
  components must not be written (tex_masks), filter weights in 1/256,
  cube face ties, coordinate wrap before scaling, NaN coordinates as 0.
  The HAL's Direct3D part must use the same rules: CLAMP for cube maps,
  MUL_ZERO_WINS, the code upload and TIC/TSC sequences of
  `shader/tests/gpu/gpu3d.c` (each cited to Mesa).

- **Phase 2** (signed off 2026-11-02): nv50.drv + nv50core.vxd give an
  accelerated, pixel-exact desktop in all 15 VBE modes (gdibench).
- **Phase 3** (signed off 2026-11-02), **H0-H5** (`hal32/README.md`, every step's checks in
  `tools/win98/ddtest`, 171 checks, 0 failures):
  - H0: the DCICOMMAND hand-off; nv50hal.dll (MinGW, shared arena,
    sections shared) builds DDHALINFO in a block nv50.drv shares.
  - H1: offscreen surfaces are VRAM buffer objects; nv50.drv tells
    DirectDraw about mode changes with SetInfo(reset).
  - H2: Blt on the 2D engine on DirectDraw's own channel: fills, copies,
    clip lists, source colour keys, stretching; every case compared with
    DirectDraw's emulation.
  - H3: flip chains in the VBE window, flips by moving the VGA CRTC start
    address (found with tools/win98/dispprobe), vertical blank and scan
    line from the head's line counter (ioctls SCANOUT_BASE/STATUS).
    The display takes a new start when the line counter reaches the
    picture's height (SCANOUT_STATUS take_line, API 3, measured with
    webcam video).
  - H4: 8-bit palettes; nv50.drv loads the DAC through the VxD
    (PALETTE_SET), 19x faster than the ports.
  - H5: the DX7 SDK DirectDraw samples (DDEx1-5, Donuts, Stretch,
    Wormhole, FSWindow; tests/sdk/README.md) and Dink Smallwood 1.08
    (tests/games.md) run on the card. Bugs fixed on the way: CRTC mirror
    byte writes clobbering CR34 (8-bpp noise), stale VxD handles after
    process-id reuse, and flips counted done before the display took them.
  - What the 9x runtime really does: `docs/ddi/handoff.md`; hardware
    findings: STATUS.md entries of 2026-11-02.
- **Next** (order set by the owner 2026-11-07, replacing the one of
  2026-11-06): phase 6 (docs/plans/phase6-plan.md), then native modesetting
  with flat-panel scaling (keep proportions by default) and clone mode,
  a driver tab in Display Properties, stabilisation, OpenGL. The phase 5
  gate and D7 are done. Everything open: `docs/history/open-points-2026-11-13.md`.
  Still open from earlier phases: the windowed DOS box shows stale text
  after full screen (no mini-VDD functions registered with VDD); native
  modesetting (1920x1200, hardware cursor) is the parallel track;
  overlays are not offered (DDOverlay says so).
- **Dev loop:** drivers go through the transfer disk and a guest restart
  (docs/environment.md "Dev loop"). Test tools and downloads go without a restart on
  an ISO in the guest's CD drive (`xorriso -as mkisofs -J -o x.iso dir`,
  then `vmctl.py hmp change ide1-cd0 x.iso`; the guest sees it as E:).
  The DX7 SDK samples and the game installer are in
  a downloads folder on the host (`VM_DIR`, not in the repository). Samba is
  installed now (the guest side of the share is untried). For mouse
  clicks, run `vmctl.py hmp "mouse_set 2"` first (docs/environment.md). The webcam
  may record video for timing questions (watch disk space).
- **Upstream bugs** we find go to `issues/` (gitignored) for the owner.

Sections 1-6 below describe the state at the original handover and the
phase 0/1 work; they are history now.

## 1. State at handover

Phase 0 is open: none of its gate items need anything but the card and the
VM, and none is done (`docs/hw/STATUS.md`). Everything that could be built
and checked without the card is on `main`:

| Area | Where | Checked against (no card) | Phase |
| --- | --- | --- | --- |
| Register/method headers from envytools rnndb | `core/hw/*.h`, generator `core/hw/gen/` + committed rnndb snapshot | envytools' own librnn walking the full set, Mesa and nouveau headers (`make gen-check`) | 1 |
| NV92 PGRAPH context program from nouveau's `ctxnv50.c` | `core/gr_ctxprog.[ch]`, `tools/gen/extract-ctxprog.sh`, `docs/hw/ctxprog.md` | nouveau's generator run in a host harness; envydis listing `docs/hw/ctxprog-nv92.txt` | 1 |
| GPU core: PMC, VRAM heap, instmem, VM, BARs, PFIFO IB channels, PGRAPH, interrupts, hang dump, fences | `core/*.c`, `docs/hw/bringup.md` | per-step citations of nouveau lines; golden MMIO traces; `tools/simgpu` (an independent G92 device model) running nv50tool's bring-up tests | 1 |
| Linux bring-up tool over VFIO | `tools/linux/nv50tool.c`, `bringup.c`, `core/os/linux_vfio.c` | simgpu integration tests (`core/tests/sim/`) | 0–1 |
| Shader compiler: sm1 front end, fixed-function generators, NV50 backend | `shader/` | CPU interpreter vs. an NV50 ISA simulator with envytools' bit-exact float models; envydis/envyas round trip of every emitted program | 4 |
| Win9x DDI headers through DX9 | `hal32/ddi/`, `docs/ddi/` | sizeof/offsetof/value diff against Wine, ReactOS, vmhal9x, vmdisp9x and Microsoft's windows-rs bindings | 3–7 |
| Win98 toolchain facts | `docs/toolchain.md`, `tools/gen/watcom_check.py`, `tools/win98/hellodll` | Open Watcom and MinGW compiles, api.h layout identical under wcc, wcc386, MinGW and GCC; PE import audit | 2–3 |

Last full verification on `main` (container, 2026-10-30): `make test` all
passed (Watcom and MinGW checks included); `make gen-check` passed;
`make shader-hw-check` 240 programs, 7181 instructions, 11 listings,
0 failures; `make ddi-check` 3292 items, 3 expected without reference,
0 unexplained.

Not written yet:

- `vxd/`, `drv16/`, `hal32/` code (placeholders; their makefiles stop with a
  message). `core/os/win9x_vxd.c` is an `#error` stub with the VMM
  mapping table.
- `nv50tool stress` (the phase-1 "1 h stress" criterion), anything that puts
  pixels on a visible screen, a system-memory (GART) pushbuffer test.
- A GPU runner for the shader tests (phase 4 on hardware).
- A loader EXE for `tools/win98/hellodll` and the real Win98 SE export lists.

## 2. Set up the host (once)

docs/environment.md sections 1–4 are the runbook. What follows are the steps in order,
plus what changed or was learned since docs/environment.md was written.

### 2.1 You

1. Hardware and BIOS as docs/environment.md §1. **Secure Boot off**: Ubuntu locks the
   kernel down under Secure Boot, and lockdown refuses both mmiotrace and
   the register reads of envytools' `nva` tools (they mmap
   `/sys/bus/pci/.../resource0`), which the phase-0 dumps need.
   `cat /sys/kernel/security/lockdown` should show `[none]`.
2. Ubuntu 26.04 LTS with GNOME, kernel arguments and driverctl as
   docs/environment.md §2 (`intel_iommu=on iommu=pt vfio-pci.disable_idle_d3=1`;
   `disable_idle_d3` keeps vfio-pci from putting the idle card into D3hot,
   a precaution against losing POST state (§4.4), not a verified need).
3. The udev rule from docs/environment.md §2 that tags the card `mutter-device-ignore`.
   Without it GNOME's compositor opens the GTS 250 while nouveau has it,
   and `driverctl set-override ... vfio-pci` blocks until the session lets
   go. Fallback if the rule does not take: do the nouveau steps (§4.2,
   §4.3) from a text console with GDM stopped
   (`sudo systemctl isolate multi-user.target`, back with
   `graphical.target`).
4. Decide how the agent gets root: run the `sudo` lines it prints, or allow
   specific commands (driverctl, tee into `/sys/kernel/tracing`, modprobe,
   `build/nv50tool`) in sudoers.

### 2.2 Agent: packages and toolchains

    # docs/environment.md §3 apt lines (build tools, QEMU, gcc-mingw-w64-i686-win32, mtools, GRUB ISO tools), then:

    # Open Watcom 2 snapshot (the build that docs/toolchain.md measured was dated Oct 24 2026)
    sudo mkdir -p /opt/watcom
    curl -L https://github.com/open-watcom/open-watcom-v2/releases/download/Current-build/ow-snapshot.tar.xz \
      | sudo tar xJ -C /opt/watcom
    export WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH INCLUDE=/opt/watcom/h

    # reference sources at the pinned commits, then the envytools build
    tools/gen/fetch-refs.sh                 # ~2 GB, mostly linux; --status checks pins
    cmake -S ref/envytools -B ref/envytools/build -DCMAKE_BUILD_TYPE=Release
    make -C ref/envytools/build -j"$(nproc)"

`watcom_check.py` finds Watcom in `$WATCOM` or `/opt/watcom` and sets the
environment itself; the exports are for running wcc by hand.

**Pins.** `fetch-refs.sh` now checks out every reference at the commit the
checks were last run against (`--status` shows `pinned` or `MOVED`). They
matter: `make test`'s srccheck cites nouveau by file and line (ref/linux
at 5b0764a53235), `make gen-check` requires ref/envytools at the rnndb
snapshot commit (f102b82). Mesa and Wine come from their GitLab
servers; the pinned commits are also in the GitHub mirrors
(`MESA_URL=https://github.com/chaotic-cx/mesa-mirror.git`,
`WINE_URL=https://github.com/wine-mirror/wine.git`) if GitLab will not serve
a commit by hash. Moving a pin is a deliberate change: rerun all checks.

**The compilers are newer than the container's** (Ubuntu 24.04: GCC 13.2,
MinGW GCC 13.2 `-win32`, mingw-w64 11.0.1, msvcrt default). Expect:

- GCC 15 defaults to C23. Our Makefile pins `-std=c99` and the ctxprog
  harness `-std=gnu11`, so the project should not care. envytools (last
  commit 2023) may not build as C23; if it fails on `bool` or old-style
  prototypes, configure with `-DCMAKE_C_FLAGS=-std=gnu17`.
- `gcc-mingw-w64-i686-win32` is the same package family docs/toolchain.md
  measured, at a newer version. `make mingw-check` is the test: it fails
  on any import Win98 SE lacks. If the hello DLL imports `ucrtbase`,
  `api-ms-win-crt-*` or `libwinpthread`, the alternative points at the
  posix variant or the package's default CRT changed. The first is fixed
  with `update-alternatives --config i686-w64-mingw32-gcc`; the second
  means pinning the CRT in `tools/win98/Makefile` (docs/toolchain.md open
  question 6 is about exactly this). Record the versions in
  docs/toolchain.md either way.

### 2.3 Agent: verify the build before touching the card

    make && make test          # ends with "all tests passed"; no SKIP lines once Watcom and MinGW are installed
    make gen-check             # needs ref/ and the envytools build
    make shader-hw-check       # needs envydis/envyas; expect 0 failures
    make ddi-check             # needs ref/ and MinGW

All four passed in the container. A failure here is a toolchain or pin
difference, not a hardware finding; fix it before §4.

## 3. Rules on the card

CLAUDE.md's rules hold. In practice:

- **One command at a time, read the output, then decide.** Nothing that
  writes to the card runs unattended or in a loop until phase 1's stress
  test is the thing being run.
- **Host display on the iGPU, always.** The GTS 250 is either on nouveau
  (reference dumps and traces) or on vfio-pci (nv50tool, VM):
  `tools/vm/switch-gpu.sh nouveau|vfio`. `tools/vm/vm.conf` has the PCI
  address (check it against `lspci -nn | grep -i nvidia`).
- **The G92 has no function-level reset.** A wedged card may need a bus
  reset (rebinding), and failing that a host reboot. Save work first.
- **Watch the host log** in a second terminal: `journalctl -kf`. AER lines
  mean bad MMIO; `DMAR: [DMA Read/Write] ... fault addr` means the GPU
  read or wrote an IOVA we never mapped: a core bug, stop there.
- `nv50tool init` and the tests refuse, having written nothing, unless the
  chipset is 0x92 and 0x1540 matches the context program
  (`nv50_core_check`). `--force` brings up everything but PGRAPH anyway;
  use it only for a stated reason and record the reason.
- `nv50tool poke` writes any register. Use it only for a step that a
  nouveau line or an envytools document backs, and write that down.
- Rule 6: the first 256 KiB and the last 1 MiB of VRAM belong to the
  VBIOS. The heap never hands them out; nothing done by hand may touch
  them either.
- Rule 5: nouveau's dumps and trace come before our code runs (§4 before
  §5).
- Run with `NV50_DEBUG=1`. Every fence wait has a timeout that logs PFIFO
  and PGRAPH state first (`nv50_dump_hang_state`); keep that output with
  the finding.

## 4. Phase 0 on the card (in this order)

Gate (CLAUDE.md): VBE mode list and MMIO dumps under nouveau in
`ref/dumps/`, and `nv50tool info` reads the chipset over VFIO. Name dump
files `<date>-<state>.txt` (ref/README.md).

### 4.1 Identify the card

    lspci -nn -s 01:00.0                       # [10de:0615] expected for a GTS 250
    find /sys/kernel/iommu_groups/ -type l | grep 01:00     # alone in its group (with its audio function if any)
    lspci -vv -s 01:00.0 | grep -i 'region\|expansion rom'  # BAR sizes: BAR1 and BAR3 matter (§5.3)

### 4.2 Register dumps under nouveau

Card on nouveau (`switch-gpu.sh nouveau`). nouveau POSTs the card if the
firmware did not, and sets a mode.

`nv50tool dump` only works over VFIO, so under nouveau use envytools:
`ref/envytools/build/nva/nvapeek <addr> <len>` (as root; needs lockdown
off, §2.1). Dump the same ranges `nv50tool dump` reads (PMC 0x0+0x1000,
PBUS 0x1000+0x1000, PFIFO 0x2000+0x2000, PTIMER 0x9000+0x1000, PFB
0x100000+0x1000, PGRAPH 0x400000+0x10000, PDISPLAY 0x610000+0x10000) and
convert to nv50tool's format (`# name` lines, then `%06x %08x` per
register) so the two can be diffed; that converter is small and not
written yet. Two states, as docs/environment.md §7 asks: after modeset (console up),
and after a 3D program (§4.3).

Also record: `nvapeek 0` (BOOT0), `nvapeek 1540` (unit mask, ctxprog.md
step 2), `nvapeek 10020c` (VRAM size).

### 4.3 mmiotrace of nouveau loading

The reference for every register sequence the core writes. Procedure:
docs/hw/bringup.md "On the day the card arrives", step 1. Additions:

- `grep CONFIG_MMIOTRACE= /boot/config-$(uname -r)` must say `y`. If
  Ubuntu's kernel lacks it, the trace needs another kernel; record that and
  carry on with dumps and nouveau's source.
- mmiotrace only traces mappings made after it is enabled. With the card
  on vfio-pci (nouveau not bound), enable the tracer, enlarge the buffer
  (`echo 131072 > /sys/kernel/tracing/buffer_size_kb`), start the
  `trace_pipe` reader, then `switch-gpu.sh nouveau`. mmiotrace takes all
  but one CPU offline while it runs; that is expected.
- For a channel and the 3D class: `DRI_PRIME=1 glxgears` in the GNOME
  session (renders on nouveau, shows on the iGPU; works with the
  `mutter-device-ignore` rule, since Mesa opens the render node itself), or `kmscube -D
  /dev/dri/cardN` from a text console. A few seconds is enough.
- Mark phases with `echo 'gears start' > /sys/kernel/tracing/trace_marker`.
- Keep the raw trace out of git (large); commit the converted
  `mmt2trace.py convert` output if it is reasonably small, else a
  compressed copy under `ref/dumps/`.

### 4.4 Over VFIO: `nv50tool info`

    tools/vm/switch-gpu.sh vfio
    sudo NV50_DEBUG=1 build/nv50tool info

Expected: chipset NV92, VRAM 1024 MB, BAR1 256 MB, exit status 0.
`nv50tool` needs root (or ownership of `/dev/vfio/<group>`) and enough
`RLIMIT_MEMLOCK` for its pinned pages (`ulimit -l`; raise it if
`VFIO_IOMMU_MAP_DMA` fails with ENOMEM).

**Check that the card is still POSTed.** The core never runs VBIOS init
scripts; it relies on the memory controller being trained. Two things can
undo the POST on the way to vfio-pci (reasoning, unverified):

- vfio-pci resets the device on open and release when it has a reset
  method. The G92 has no FLR, but alone behind its root port it has a
  secondary-bus reset, which most likely leaves the GPU un-POSTed.
- vfio-pci puts an idle device into D3hot (disabled by
  `vfio-pci.disable_idle_d3=1`, §2.1).

Signs: VRAM size reads 0 or nonsense in `info`, or `nv50tool vram-test`
reports mismatches. Then, as root:
`cat /sys/bus/pci/devices/0000:01:00.0/reset_method` shows the methods;
`echo > .../reset_method` (an empty string) disables reset for the device,
`echo default > .../reset_method` restores it. With resets disabled: bind
nouveau (it POSTs), switch to vfio-pci, retry `info` and `vram-test`.
QEMU issues its own bus reset when it starts the VM, and SeaBIOS re-POSTs
the card from its option ROM, so the VM path does not care. Record what
the card actually did in `docs/hw/`.

`vram-test` (heap only, no engines) is the first write to the card: 1 MiB
through BAR1 above the VBIOS/VBE area. Run it once `info` looks right.

### 4.5 VBE mode list

`docs/open-points.md` used to name an `nv50tool vbe-modes` command; there
is none, and VBE needs real-mode BIOS calls, so it comes from the VM where
SeaBIOS runs the card's option ROM (`x-vga=on`). A way that needs no
screen reading (untested): a GRUB rescue ISO whose `grub.cfg` runs

    serial --unit=0 --speed=115200
    terminal_output --append serial
    insmod vbe
    videoinfo

built with `grub2-mkrescue -o vbe.iso <dir>` (i386-pc modules), booted in
the passthrough VM (`run-win98.sh` with `-cdrom vbe.iso -boot d` added, or
a copy of its command line). `serial.log` then holds the mode list. VBEMP's
mode list inside Win98, or a DOS VBE info tool, are the fallbacks. Commit
the list under `ref/dumps/` and answer the 320x240 / 512x384 / 8 bpp
question in questions.md.

### 4.6 VBIOS image

`echo 1 > /sys/bus/pci/devices/0000:01:00.0/rom; cat .../rom > $VM_DIR/gts250.rom; echo 0 > .../rom`
(as root, card on vfio-pci or nouveau), or `nv50tool rom` over VFIO (if
the file does not start with `55 aa`, use sysfs; see the comment in
`cmd_rom`). `run-win98.sh` passes `$VM_DIR/gts250.rom` (vm.conf `ROM`) to QEMU when it
exists. Decode with `ref/envytools/build/nvbios/nvbios`. The image is
NVIDIA's firmware: ref/README.md says `ref/dumps/` holds it, but keep it
out of git while the repository is public (your call, §9).

### 4.7 Close the gate

Facts into `docs/hw/STATUS.md` "Hardware facts" with date and command
(BOOT0, 0x1540, VRAM size, BAR sizes, POST behaviour); the gate row with
links to the dumps; then the phase line in CLAUDE.md moves to phase 1. You
fill in "Passed by". Commit as `p0: hw: ...`.

## 5. Phase 1 on the card

### 5.1 Compare nouveau's sequence with ours first

docs/hw/bringup.md "On the day the card arrives", steps 1 (compare) and 3.
`mmt2trace.py compare <ours> <nouveau> --writes-only --no-mem` per step,
after cutting nouveau's trace at the markers that file names. Expected
differences are exactly the "Divergences from nouveau" table; anything else
gets a line in `docs/hw/` with the date before any code changes.

### 5.2 Our bring-up, one command at a time

    sudo NV50_DEBUG=1 build/nv50tool vram-test
    sudo NV50_DEBUG=1 build/nv50tool init        # PMC → ... → PGRAPH, prints a summary
    sudo NV50_DEBUG=1 build/nv50tool chan-test   # channel, M2MF/2D/3D bound, three fence round trips
    sudo NV50_DEBUG=1 build/nv50tool fill-test   # 184x32 rectangle in a 256x64 A8R8G8B8 BO, read back
    sudo NV50_DEBUG=1 build/nv50tool copy-test   # 200704 bytes via M2MF in two chunks, compared

Stop at the first failure. `make hw-test` runs `info` and `vram-test` only.
After each step that passes, `nv50tool dump` and diff against the nouveau
dump of the same state where one exists.

### 5.3 What the card has to answer

Each item is written down in the place named; the code only changes after
the finding is recorded.

| Question | How to check | Recorded in | If it is wrong |
| --- | --- | --- | --- |
| BOOT0 chipset 0x92 for the G92b | `info` | STATUS.md | init refuses; nouveau has one `nv92_chipset`, so a different id is a real surprise |
| 0x1540 unit mask (expected `0x030f00ff` in `0x03ff03ff`) | `peek 1540`, nouveau dump | STATUS.md, ctxprog.md step 2 | regenerate: `UNITS=` in `extract-ctxprog.sh`, `make gen-ctxprog`, review; never hand-edit |
| nouveau uploads exactly `nv92_ctxprog[]` | mmiotrace: `W0 00400324` 0, then 259 × `W0 00400328`; compare with `build/ctxprog/harness --writes` (built by `make test`; its defaults are the GTS 250 parameters) | ctxprog.md | the generator inputs are wrong; find which |
| VRAM size, `rsvd_head`/`rsvd_tail` the VBIOS uses | `info`; nouveau's `ram/nv50.c` reads | questions.md → STATUS.md | `VRAM_RSVD_*` in core/bar.c |
| BAR3 size (carve-out never exceeds it) | `lspci -vv` | STATUS.md | instmem carve-out size |
| 0x32ec run-list "pending" is bit 8 (nouveau) not rnndb's layout | mmiotrace of nouveau's polls; `NV50_DEBUG` log in `chan-test` | registers.md | `nv50_runl_pending` |
| Engine-context word 3 (nouveau's limit encoding) is accepted | nouveau's BAR3 writes at channel instance +0x20 in the trace; no PGRAPH fault on context save with 3 channels | bringup.md finding 1 | switch to the documented encoding |
| GR and PFIFO TLB flushes are enough (VA reuse) | `chan-test`, then the stress test; DMAR/VM-fault lines | bringup.md divergences | flush points in mmu.c/gr.c |
| 2D RECTANGLES corners: (x1, y1) exclusive | `fill-test` pixel count exact | bringup.md open questions | `bringup.c` and every 2D client |
| M2MF notifier limit is inclusive | `copy-test` without DMAOBJ_LIMIT fault | bringup.md finding 8 | notifier ctxdma limit |
| 3D fence (QUERY_GET 0x1000f010) lands | `chan-test` fences | bringup.md "Fences" | fence path in pb.c |
| PFIFO cache array at 0x90000 on CACHE_ERROR | later: deliberately broken pushbuffer in the stress test | bringup.md | hang dump decoding |
| PNVIO/GPIO interrupts do not storm | interrupt log lines during all tests | bringup.md | `pnvio_intr` masks |

### 5.4 Missing before the phase-1 gate

DESIGN.md's gate is "2D blits on screen, 1 h stress clean". Neither exists:

- **Pushbuffer wrap must be fenced first** (bringup.md "Known gaps"):
  `pb_space` wraps without waiting. A stress test that runs long enough
  will overwrite unconsumed commands.
- **`nv50tool stress`**: fills, copies and fences on several channels at
  once, BO alloc/free churn with VA reuse, channel create/destroy, and
  deliberately broken pushbuffers whose traps must kill only their channel
  (DESIGN.md test levels, "Core"; the multi-channel context-switch risk in
  the risk table).
- **System-memory paths**: a pushbuffer and a copy source in pinned host
  memory (aperture 2) over VFIO, as docs/environment.md §6 intends; so far only VRAM
  BOs are used.
- **"On screen"**: under VFIO nothing scans out (nouveau's mode goes away
  with nouveau, PDISPLAY is not ported). Read-back plus the capture dongle
  in the VM (phase 2) may be the practical evidence; that is a gate
  wording question for you (§9).
- Known gaps that can wait for phase 2: typed VRAM heap for tiled surfaces
  (non-zero memtypes are refused), teardown drain stopping at PFIFO.

## 6. Windows 98 side (VM)

Install per docs/environment.md §4 (you): Win98 SE, patcher9x (needed on the i5),
DirectX 9.0c, VBEMP, offline snapshot `clean-install`. Then:

1. **Transfer disk.** docs/environment.md formats `transfer.img` as a whole-disk
   FAT32 without a partition table. Windows 98 may not mount an
   unpartitioned fixed disk (unverified). If drive D: does not appear,
   give the image an MBR with one FAT32 partition and address it as
   `mcopy -i transfer.img@@1M` (mtools offset syntax); `tools/vm/deploy.sh`
   then needs the same offset.
2. **Passthrough boot** with VBEMP on the GTS 250 (`switch-gpu.sh vfio`,
   `run-win98.sh`); escalation steps in docs/environment.md §4. COM1 disabled in
   Device Manager; check that `serial.log` is written.
3. **Win98 SE export lists** (docs/toolchain.md "Making the real Win98 SE
   lists"): copy KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT and DDRAW out of
   the guest, generate `tools/win98/exports/win98se/*.txt`, commit them.
   `make mingw-check` uses them from then on; resolve the provisional
   denylist's suspects and toolchain.md open question 6
   (`__MSVCRT_VERSION__`).
4. **Hello DLL** (toolchain.md open questions 1 and 5): write a small
   loader EXE, run it in the VM, record whether Win98 accepts the DLL; try a
   TLS directory without callbacks and a subsystem version above 4.0 to
   settle what the import audit should forbid.
5. **vmdisp9x builds and runs unchanged** in the VM (DESIGN direction 19);
   fixlink is built from its submodule (toolchain.md open question 4).
6. Phase 2 starts from `vxd/README.md` and `drv16/README.md`. Read first:
   docs/toolchain.md "The 16-bit headers" (`pb.h` has near pointers in the
   small model), the licence decision in §9, DESIGN.md directions 3, 6, 9
   (VBIOS state around INT 10h, INTx only, the Disable/Enable path).
7. The DDI questions only the 9x runtime can answer are in
   `docs/ddi/open-questions.md`; they need an instrumented HAL (phase 3+).

## 7. Shader compiler on hardware (phase 4)

`make test` and `shader-hw-check` prove the encodings disassemble and that
the simulator agrees with the interpreter; nothing has executed on the GPU.
Needed: a runner that sets up the 3D class the way Mesa's
`nv50_screen_init_hwctx` does, uploads a program and its constants per the
contract in `shader/backend/nv50/README.md` §1–2 (c0 user constants, c1
bump-env matrices, zero-padded tail, `ISA_FLAGS` MUL_ZERO_WINS, the
program-independent methods), draws a quad, reads the render target back
and compares with the interpreter. First things it must answer: the
simulator's ASSUMPTION points (exit on a skipped instruction, `ld c[]`
beyond the bound, cube-map major-axis pre-division in `sim/sim.c`), and
whether MUL_ZERO_WINS behaves as the ps 1.x code relies on. Caps follow
those tests (rule 1).

## 8. Working conventions that proved useful

- Every hardware claim carries its source (nouveau file:line, envytools
  document, Mesa function) or "from source, unverified on hardware".
  Findings get a dated line in `docs/hw/`; guesses go to `questions.md`,
  verified facts to `STATUS.md`.
- A change to the core's register sequence: `make gen-traces`, review the
  trace diff line by line, commit the traces with the change.
- `make test` before every commit; `gen-check`, `shader-hw-check`,
  `ddi-check` when the generator, the backend or `hal32/ddi` change.
- The pre-hardware work was written by one set of agents and reviewed by
  another that had not seen it being written; that review found real bugs
  every round (channel teardown, init order, TLB flushes, fixed-function
  maths). Keep an independent review for anything that writes to the card.
- Commits: small, phase-prefixed (`p1: fifo: ...`).

## 9. Decisions waiting for you

1. **DESIGN.md conventions** (living doc): it still says "no designated
   initialisers". Open Watcom 2 accepts them, `//` and inline; the real
   limits are VLAs, compound literals, `_Static_assert` and non-constant
   local aggregate initialisers (CLAUDE.md rule 2, docs/toolchain.md).
   The Environment setup tab still says Fedora; the repo's docs/environment.md §2–3
   now describe Ubuntu 26.04 LTS. Update the living doc and re-export.
   *2026-11-13:* suggestions laid in the live doc (OPENPOINTS §1); the
   export follows once they are decided.
2. ~~**vmdisp9x's DDK headers before forking it for phase 2.**~~ Done
   (checked 2026-11-13: drv16/ddi16 and vxd/vmm9x.h are ours). Decided
   2026-11-01: write our own, as for hal32/ddi. vmdisp9x is
   MIT, but some of its `ddk/` headers (e.g. `ddk/ddrawi.h`) carry Microsoft
   DDK text, which the MIT grant cannot cover (hal32/ddi/SOURCES.md
   "Licence finding"). `hal32/ddi` was therefore written fresh. For
   `drv16/` and `vxd/`: carry vmdisp9x's headers as they are, or write
   our own the same way.
3. ~~**The VBIOS image in git**~~ (§4.6): never committed (history
   checked 2026-11-13); only the init-script listing
   `core/tests/bios/gts250-scripts.txt` derives from it, to swap for the
   synthetic ROM before the repository goes public (OPENPOINTS §1).
4. ~~**Phase-1 gate wording** ("on screen", §5.4).~~ Decided 2026-11-01:
   read-back verification counts for phase 1; seeing our blits on the
   monitor is the first phase-2 milestone (docs/hw/STATUS.md).
5. **Merged branches** on origin (`all-integ`, `p0-ddi-headers`,
   `p1-core-port`, `p1-simgpu`, `p4-shader-*`) can be deleted; everything
   is on `main`.

## 10. Quick reference

| Thing | Where |
| --- | --- |
| nv50tool commands, `--force`, `NV50_PCI`, `NV50_DEBUG` | header comment of `tools/linux/nv50tool.c` |
| Bring-up order, what is ported, divergences, golden traces | `docs/hw/bringup.md` |
| Context program: inputs, upload, verification | `docs/hw/ctxprog.md` |
| Register naming, corrections, open questions | `docs/hw/registers.md` |
| simgpu (device model) and its limits | `tools/simgpu/README.md` |
| Shader backend contract with the HAL | `shader/backend/nv50/README.md`, `shader/frontend/FF.md`, `shader/frontend/ffconst.h` |
| DDI headers and open questions | `docs/ddi/` |
| Watcom/MinGW facts, link recipes | `docs/toolchain.md` |
| VM scripts | `tools/vm/` (`vm.conf` first) |
| Reference pins | `tools/gen/fetch-refs.sh` (`--status`) |
