# Test records up to 2026-12-22

The section "Results on record" of `docs/testing.md` as it stood before
0.13.0, unchanged but for its links. It is the evidence of single runs
on the project's own machines. The save points `zf` to `zf4` of the
depth buffer's comparison are not in the repository. What a good run
gives today is in [../testing.md](../testing.md) section 8, and section
numbers in the text below are that document's.

## 8. Results on record

The latest result of every suite and test program, each stated here
once. Other documents link to this section instead of repeating a
count. A run is judged by its failures, the counts grow as checks are
added. The setups are those of [hardware.md](../hardware.md),
"VM" is the reference VM with card B. The counts that stood when a gate
passed are that gate's evidence in [history/gates-2026-12.md](gates-2026-12.md).

### 8.1 On the host and on the card

Each row is the latest run of a suite on the host or on the card, with
its setup and date where recorded.

| Suite | Command | Result | Failures | Setup | Date |
| --- | --- | --- | --- | --- | --- |
| Host tests | `make test` | ends "all tests passed". The toolchain checks' figures are in [build.md](../build.md) "Cross-checks" | 0 | reference host | 2026-12-21 |
| Card tests, whole | `make hw-test` | ends "hw tests passed". Its parts are the rows below. 5 min 40 s, right after a VM session | 0 | card B | 2026-12-22 |
| Card tests, whole, on the 8800 GT | `make hw-test` | ends "hw tests passed": fixtures 189 programs, `ff` 89880 checks (101989 before `test_ff`'s case of the depth rounded in the pixel program went), `nv50` 3051 runs and 24 linked draws, `msaa` ok, `gl-gpu` 43301 checks with `paltex` and `shpal` (41973 before them), the multisample probe 120 | 0 | the 8800 GT | 2026-12-21 |
| Shader suites, duration | `info`, `vram-test`, `shader-gpu smoke`, `fixtures`, `ff`, `nv50` | 22 s for the six | 0 | card A | 2026-11-03 |
| Shader fixtures | `shader-gpu fixtures` | 281 cases, 189 programs on the card, 13 skipped | 0 | card B | 2026-12-22 |
| Fixed function | `shader-gpu ff` | 89880 checks | 0 | card B | 2026-12-22 |
| Back end | `shader-gpu nv50` | 3051 program runs plus 24 linked draws | 0 | card B | 2026-12-22 |
| Multisampling and the viewport | `shader-gpu msaa` | 810 checks at 2x, 4x and 8x, the XYZRHW depths outside [0, 1] and at 1.0 among them | 0 | card B | 2026-12-18 |
| Stress | `nv50tool stress 3600 3 1` | the 1 h criterion, figures in 2.4 | 0 | card A | 2026-11-01 |
| Stress on the 8800 GT | `nv50tool init`, then `nv50tool stress 3600 3 1` | ends "stress: ok" at the undivided core clock: 55700 rounds, 188970 fills, 188035 blits, 188103 M2MF copies, 187965 fence bursts (3103960 fences), 47000 full verifications, 9584 ring wraps, 1741 channel re-creates, 3481 buffer re-allocations, 2321 injected faults handled, no DMAR or AER line. GPU sensor 58-60 C, fan 1720-1727 rpm | 0 | the 8800 GT | 2026-12-12 |
| OpenGL, whole | `gl-gpu` | 43301 checks with `paltex` and `shpal`, 41973 before them (card B, 2026-12-18), 41781 before `deftex` (2026-12-08). The core's `[E]` lines are only those of the probes' deliberate traps | 0 | the 8800 GT, card B | 2026-12-21, 2026-12-22 |
| OpenGL, the paletted groups | `gl-gpu paltex shpal` | 249 checks in every configuration | 0 | the 8800 GT | 2026-12-21 |
| OpenGL, duration | `gl-gpu` | 204 s with the copies kept off glibc's `rep movsb` (2.6), 244 s with it, back to back | 0 | card B | 2026-11-28 |
| OpenGL, one forced FSAA level of every group | `gl-gpu` | about 6 s and 652 checks | 0 | card B | 2026-11-16 |
| OpenGL, `spec` group | `gl-gpu spec` | 111 checks at GL 1.2, 333 with forced FSAA | 0 | card B | 2026-11-22 |
| OpenGL, `genmip` group | `gl-gpu genmip` | 339 checks | 0 | card B | 2026-11-30 |
| Multisample probe | `gl-gpu msprobe a2c a2one mask batch smooth points taa edge` | 120 checks, `edge`'s 24 among them | 0 | card B | 2026-12-22 |
| Scenes on Mesa | `make gl-ref-check` | 9246 checks, 536 known (2.7) | 0 | reference host, Mesa 26.0.8 | 2026-11-27 |
| Scenes on Mesa, `lists` group | `gl-ref lists` | 148 checks per configuration | 0 | reference host | 2026-11-21 |

Right after a VM session every card suite passes (2026-11-08,
2026-11-10), and so does a card the host's restart left cold once
`nv50tool post` has POSTed it (card B, 2026-12-06, 2.1).

### 8.2 The guest test programs

Counted in lines where the program prints one line a check, in the VM
unless the row says otherwise. The runs on the GeForce 9800 GT are in
[hw/9800gt.md](../hw/9800gt.md) "The confirming run".

| Program | Arguments | Result | Failures | Date |
| --- | --- | --- | --- | --- |
| `ddtest` | none | 281 lines. On a build without the clear of a new chain its 4 checks fail | 0 | 2026-12-19 |
| `ddtest` | `exclkill` | the desktop's base on display after the kill, the desktop's mode at the end | 0 | 2026-12-04 |
| `d3dtest` | none | 355 lines | 0 | 2026-12-21 |
| `d3dtest` | `legacy` | 162 lines, the far-plane scenes' three reported runs among them | 0 | 2026-12-21 |
| `d3dtest` | `fog` | 27 lines | 0 | 2026-12-21 |
| `d3dtest` | `zundef` | 3 checks (5 lines), 3 failures on a build without the clear | 0 | 2026-12-21 |
| `d3dtest` | `pal` | 207 lines: DX7 and DX6 at 32 and 16 bpp, DX5 at 32 and 16 bpp without the managed scene | 0 | 2026-12-21 |
| `d3dtest` | `palanim` | 1.72 and 1.65 ms more a frame with the palette changed every frame (bound 4 ms), 4800 levels converted in 300 frames, none of the 48 textures not drawn | 0 | 2026-12-21 |
| `d3dtest` | `backfill` | 34 lines: colour fills, Lock writes and draws into a flip chain's back buffer at 32 and 16 bpp | 0 | 2026-12-21 |
| `d3dtest` | `fsaa` | 37 lines | 0 | 2026-12-02 |
| `d3dtest` | `entries`, `exitlive` | 8 checks, 2 checks | 0 | 2026-11-17 |
| `d3d8test` | none | 406 lines | 0 | 2026-12-21 |
| `d3d8test` | `textures` | 8 checks: 3000 textures twice, 64 MB of copies in 48 MB twice | 0 | 2026-12-18 |
| `d3d8test` | `trails` | 8 checks, 190.8 frames a second with READONLY locks, 152.5 with writable ones | 0 | 2026-12-18 |
| `d3d8test` | `video` | 4 passes of 240 frames, 0 pixels wrong. On a build without the clear all 4 fail (19353600 pixels black without multisampling, 8.4 million with 4x) | 0 | 2026-12-19 |
| `d3d8test` | `stale` | 19 checks. On a build without the clear the 6 checks of a black screen fail, every pixel magenta | 0 | 2026-12-19 |
| `d3d8test` | `draw` | 280 checks | 0 | 2026-12-01 |
| `d3d8test` | `exit`, `present` | 4 lines, 21 lines with every interval measured | 0 | not recorded |
| `d3d8test` | `fsaa` | 174 lines (132 checks) | 0 | 2026-12-21 |
| `d3d8test` | `p8` | 53 lines | 0 | 2026-12-21 |
| `d3d8test` | `taa` | 76 checks, the same with the sharpened alpha the default, with `TaaVariant` 2 and with the scenes at the screen's corner | 0 | 2026-12-03 |
| `gammatest` | none | 229 checks in 341 lines, 0 skips (340 when no line of the driver's log runs into one of its own) | 0 | 2026-12-21 |
| `gammatest` | `crash` with `GammaDeathReset` 0 | reports what Windows does | 0 | 2026-12-04 |
| `gdibench` | `matrix` | 15 modes, 0 pixels different | 0 | 2026-11-02 |
| `gdibench` | `soak 60` | 2.9 million operations, 59 checks, 5 mode switches | 0 | 2026-11-02 |
| `gltest` | none, `bpp=16` | 7790 and 7788 checks with the paletted groups (the reference VM, the 8800 GT) | 0 | 2026-12-21 |
| `gltest` | none, with `PalTextures` = 0 | 7541 checks, 7502 before `deftex` (the test PC with the GTS 250, 2026-12-15) | 0 | 2026-12-21 |
| `gltest` | `paltex shpal getproc`, the same at `bpp=16` | 278 and 279 checks | 0 | 2026-12-21 |
| `gltest` | `palspeed` | 22 checks: 2.02 and 2.11 ms more a frame with the shared table changed every frame, 1.94 and 2.07 ms with each texture's own (bound 4 ms), 4816 chains converted in 301 frames, none of the 48 textures not drawn | 0 | 2026-12-21 |
| `gltest` | `bpp=16` | 7486 checks | 0 | 2026-12-02 |
| `gltest` | `fsaa:forced` | 21166 checks | 0 | 2026-12-08 |
| `gltest` | `msaa:4` | 7058 checks | 0 | 2026-12-08 |
| `gltest` | `msaa:2`, `msaa:8` | 7031 checks each | 0 | 2026-11-30 |
| `gltest` | `taa:forced`, `bpp=16 taa:forced` | 3593 checks, 3594 checks, the same with `TaaVariant` 2 | 0 | 2026-12-02 |
| `gltest` | `scenes` | 7040 checks | 0 | 2026-12-01 |
| `gltest` | `getproc`, `wgl`, `tex4`, `core14/version` | 23 (24 at 16 bpp), 163, 90 (91), 78 checks | 0 | 2026-11-27 |
| `gltest` | `pf` | 32 checks (33 at 16 bpp) | 0 | 2026-11-23 |
| `gltest` | `share`, `copy`, `font` | 14, 17, 29 checks | 0 | 2026-11-21 |
| `gltest` | `swap` with the tab at 4x, `aniso:forced`, `crash` | 167, 31, 4 checks, the settings put back | 0 | 2026-11-16 |
| `gltest` | `generic` with `GlOff` = 1 and with `bpp=8` | no driver format, "GDI Generic" | 0 | 2026-11-16 |
| `vbetest` | none | 30 LFB modes in 14336 KiB, VBE 3.00, the capture device's EDID read whole (DDC2), 18 modes after the VBIOS's second mode set since the boot | 0 | 2026-12-03 |
| `xmmtest` | none | ok with `-cpu pentium3,+sse2` | 0 | 2026-11-09 |
| The release programs on the 8800 GT | `gates.sh`, `d3dtest fog` and `zundef`, `d3d8test textures`, `trails`, `video` and `stale`, `gltest`, `gldemo full=1024x768x32` and `cycle=3` | the counts of the rows above. `trails` 218.0 frames a second with READONLY locks, 171.6 with writable ones. No FAULT line | 0 | 2026-12-19 |

Results in words:

- **On the GeForce 8800 GT** (the reference VM, 2026-12-12, the driver
  installed through the INF for `DEV_0611`, a native 1024x768x32
  desktop on the capture device): `gates.sh --hal` passes in 9 min 35 s
  with the counts of the table, 0 failures and no FAULT line, with the
  VBIOS's thermal divider off (`docs/hw/8800gt.md` "The halved core
  clock") as with it. With the table's counts and 0 failures:
  `gltest`, `gltest msaa:4`, `gltest fsaa:forced`, `gltest taa:forced`,
  `d3d8test taa`, `d3dtest fsaa`. `vbetest`: VBE 3.00, 18 LFB modes in 14336
  KiB at `fb000000` (BAR3 + 16 MiB), the capture device's EDID through
  4F15h. `dosbox-rt.sh`: every mode set at the first attempt and every
  release by the mini-VDD in four runs, a picture at every return to
  the desktop. Some full-screen switches stay "no signal", the capture
  device's known miss of the text raster (`docs/hw/display.md` "The
  capture device"): 1 of 12 in two runs of 5 round trips with the
  thermal divider on, 3 of 7 in runs of 2 and 3 with it off. With the
  build that names the board (`glrun.sh`, one boot, 2026-12-12), 0
  failures and no FAULT line in each: `gltest bpp=16` (7492 checks),
  `gltest msaa:2` and `msaa:8` (7058 each, the table's older rows have
  fewer checks), `gltest scenes` (7067), `getproc`, `wgl`, `tex4`, `pf`,
  `share`, `copy` and `font` with the table's counts, `d3d8test` (356
  lines, its adapter line added), `d3d8test draw`, `exit` and
  `present`, `d3dtest entries` and `exitlive`. `glprobe` reads
  `GL_RENDERER` "W98NV50 GeForce 8800 GT (NV92)", and `d3d8test`'s
  adapter line reads "NVIDIA GeForce 8800 GT (W98NV50)", driver
  NV50HAL.DLL 0.10.0.0, PCI 10de:0611, and the GeForce tab's About box
  "GeForce 8800 GT, GPU NV92, 512 MB VRAM.". `glprobe`'s two `FAIL` lines are
  the escapes 0x1100 and 0x1102, which nv50.drv does not answer.
- **On card A in the test PC** with the build that names the board
  (2026-12-12, its five driver files put over a 0.10.0 install through
  `tools/remote/winupdate.sh`, the programs started through rcagent, each
  run's lines read with `NVLOG`, section 7): the native 1024x768x32
  desktop on port 1, the self-test ok and no `[E]` line after the
  restart. The GeForce tab's About box reads "GeForce GTS 250, GPU NV92,
  1024 MB VRAM.". With the table's counts, 0 failures and no FAULT or
  `[E]` line: the programs of `gates.sh --hal`, `gltest`, `gltest
  msaa:4`, `fsaa:forced` and `taa:forced`, `d3d8test taa` and `d3dtest
  fsaa`. The same with the counts of the 8800 GT's runs above: d3d8test
  356 lines, `gltest bpp=16` 7492 checks, `msaa:2` and `msaa:8` 7058
  each. `glprobe`
  reads `GL_RENDERER` "W98NV50 GeForce GTS 250 (NV92)", byte for byte
  the 0.10.0 kit's string, and its two `FAIL` lines are the escapes
  0x1100 and 0x1102 as with 0.10.0 on the same PC. `vbetest`: VBE 3.00,
  33 LFB modes in 14336 KiB at `f5000000` (BAR3 + 16 MiB), the
  monitor's EDID through 4F15h (DDC2). The settings after the runs are
  those before them. The DOS box round trip was not run there: the PC
  has no capture device and no rcinput.vxd for keys in a full-screen
  DOS box.
- **`gltest dxtspeed`**: 27.3 MB of RGBA a second into RGB DXT1, 51.6
  RGBA DXT1, 43.5 DXT3, 41.1 DXT5. A 256 x 256 image takes 9.4, 5.0, 5.9
  and 6.4 ms against 0.13 into `GL_RGBA8` (2026-11-23). The timings of
  `texspeed` and `readspeed` are in `gl/design.md` 11.
- **`gltest` groups**: each group has as many checks as in `gl-gpu`'s
  base configurations (2026-11-27).
- **`haltest`** (2026-11-14): `stress 300` 6.06 million lock
  acquisitions, 0 waits. `stress` three times and `stress 15 d3d8,tex7`
  four times 0 failures, 556 000 d3d8 draws. `sb` 20 rounds, `abandon`
  and `abandon same` 0 failures. `kill 5` (LockHoldMs 2000,
  2026-12-04): each death inside CreateSurfaceEx taken over at once, its
  four SURFRECs swept 5 s after it, video memory the same before and
  after (230400 KB), DirectDraw working afterwards. `endtask` (2026-12-04):
  four End Tasks of a child held in an entry, a DirectDraw child served
  after each (`docs/ddi/runtime.md` section 10).
  `fault` for entries 5, 8, 9, 10, 15 (d3d8 and tex7), 18, 19 and 25
  (kinds 1, 3-7) 0 failures each, one FAULT line per fault, the lock
  given back. `fault 25 1 0 100`: the context dead after 16.
- **`sehtest`** (2026-11-14): both variants 0 failures. A fault costs
  1.5 us (jump) or 1.0 us (context), a guarded call without one 6.7 ns.
  The access-violation record's two parameters are 0 and ffffffff
  whatever the access (`docs/ddi/runtime.md` section 10).
- **`inputtest`** (2026-11-13): rcinput.vxd's keys and mouse reach
  DirectInput, keybd_event's do not.
- **`dispprobe`** (2026-11-02): answered for the VM's VBIOS. It is in
  the kit for a PC's.
- **`glprobe`** (2026-11-15): run in the VM and on the test PC, the
  answers are in `docs/ddi/runtime.md`.
- **`LFBTEST`**: in a full-screen DOS box under the driver its eight
  colour bars stand in a white frame on the screen, `C:\LFBTEST.LOG`
  has `PhysBasePtr = BAR3 + 1000000`, and the desktop is back afterwards
  (`docs/hw/display.md` "Framebuffer address"). On the 8800 GT in the
  reference VM (started through rcagent, 2026-12-12): VBE 3.0, 14336
  KB, 19 modes, mode 112h at `fb000000` = BAR3 + 16 MiB (id
  `061110de`), 4F02h answers 004F, 0 of 307200 pixels differ on the
  read-back, exit 0. The capture device had no picture 9 s after the
  start. Back in its window the DOS box then hit the VM's
  "fatal exception 0D at C000:0000FFFF" (`docs/open-points.md` "Crashes
  inside the VBIOS image, in the VM only"). `nv50tool vbe-fb` (2.3)
  is the same check from Linux.
- **`HELLO.EXE`** (2026-11-01): answered,
  `toolchain.md` "Load tests on Windows 98 SE".

### 8.3 The fresh install

The kit on a clean guest (3.4), card B, the 0.10.0 kit, 2026-12-08:
ddtest 273 lines, d3dtest 308, d3d8test 355, `gltest basic tex pf` 355
checks (the ICD from the INF's `OpenGLDrivers` entry, format 1 the
driver's), no FAULT line. ddtest's first run had one failure, its
`DDFLIP_INTERVAL2` check at 24.2 flips a second for 30, and the run
after it none ([open-points.md](../open-points.md) "ddtest's flip rates in
a copy of the reference VM").

The same on the GeForce 8800 GT (the kit built from the current tree,
2026-12-12): ddtest 273 lines, d3dtest 308, d3d8test 356 (its adapter
line names the 8800 GT), `gltest basic tex pf` 355 checks, the renderer
"W98NV50 GeForce 8800 GT (NV92)", no FAULT line. ddtest's first run had
one failure, its `DDFLIP_WAIT` check at 34.9 flips a second for 60, and
the two runs after it none.

The second INF, `TRY\NV50TRY.INF`, in the reference VM (2026-12-14),
from a kit built for the test with the 8800 GT marked not confirmed in
`core/board.c` and its line taken out of `nv50.inf`. The driver removed
as TROUBLESHOOTING.md "Removing the driver by hand" says, Have Disk at
`C:\W98NV50\TRY` offers "NVIDIA GeForce 8800 GT (W98NV50, not
confirmed)" and copies the files from `C:\W98NV50` without a question.
Device Manager and the GeForce tab name the card "(not confirmed)", the
log's `card:` line is the `[W]` one with the issues address, the start
is native and `D3DTEST` from the kit's `BENCH` gives 320 lines, 0
failures. Removed the same way, the main INF installs again and the log
says "a confirmed card".

### 8.4 The 16-bit Z buffer

The scaled 24-bit buffer for a pre-DX7 context's 16-bit request
(`hal32/design.md` 14, "The 24-bit buffer") against plain Z32_FLOAT and
against depth rounded in the pixel program on a grid of 2^-18, the
design it replaced. One build in the VM on the GeForce GTS 250, the
designs by a registry switch of that build, Uplink restarted for each
(2026-12-18).

- **The scenes.** `d3dtest legacy` (3.2.2): the 24-bit buffer passes
  every scene. The rounding in the pixel program fails the Z lock and
  depth fill scenes: a value written at v / 65535 lies off its grid, so
  a draw at it fails EQUAL or passes LESS. Plain Z32_FLOAT fails the
  two-pass, edge and far-plane scenes.
- **Uplink** in Direct3D at 1024x768x16. Lightmap pixels: a diagnostic
  build (not committed) paints every pixel a test-only DESTCOLOR x
  SRCCOLOR pass passes red. Over the 13 views of each save point, time
  frozen by `host_framerate 0.00001`, a pixel counts for a design where
  another design's lightmap pass painted it and this one left it
  unpainted (green above 20). Gate pixels: the frozen view at `zf4`,
  pixels in the rectangle (448, 256)-(608, 384) around the gate behind
  the far wall that differ by more than 24 in a channel from plain
  Z32_FLOAT's view. Two shots of that view on Z32_FLOAT differ in 14.
  `timerefresh` at `zf`: the console's line, the second and third run
  of each start (the first is about 10 % lower on both designs), three
  starts each, alternating.

  | | Z32_FLOAT | rounding in the pixel program | 24-bit, g = 4 | 24-bit, g = 1 |
  | --- | --- | --- | --- | --- |
  | failed lightmap pixels at `zf` (the wall) | 48326 | 0 | 0 | |
  | at `zf2` | 3 | 7 | 0 | |
  | at `zf3` (the fence, EQUAL) | 113 | 33 | 25 | |
  | gate pixels at `zf4` | | 48 | 48 | 557 |
  | `timerefresh` at `zf`, fps | | 422.5 to 431.4 | 517.2 to 528.7 | |
  | the same with forced 4x FSAA and transparency antialiasing | | 203.8, 204.1 | 213.5, 213.5 | |

  With g = 1 the gate's bars show through the wall, as on a real 16-bit
  buffer. With g = 4 its view is pixel for pixel the rounding's. Under
  forced 4x the 24-bit buffer's companion is kind 0x22, and `zf` shows
  no failed lightmap pixel and `zf4` no gate. Every `timerefresh` run of
  the 24-bit buffer beats every run of the rounding, by 19.9 % at the
  closest.
- **The suites on both cards** with the 24-bit buffer the default
  (2026-12-20): `make hw-test` passed on the GeForce 8800 GT. In the VM
  on the 8800 GT and on the test PC with the GeForce GTS 250 the six
  programs of `gates.sh`, `d3dtest fog` and `zundef`, `d3d8test
  textures`, `trails`, `video` and `stale` and gltest (7538 checks) had
  0 failures. With the rounding in the pixel program `d3dtest legacy`
  failed its 4 lock and depth fill scenes on both.
- **The one design** (the build without the rounding and `Z16Mode`,
  2026-12-21): `make test` and `make hw-test` on the 8800 GT passed, and
  in the VM on the 8800 GT `gates.sh` (ddtest 280 lines, d3dtest 355,
  `d3dtest legacy` 162, d3d8test 406, `d3d8test fsaa` 174, gammatest
  341), `d3dtest fog` 27 and `zundef` 5, `d3d8test textures` 46,
  `trails` 12, `video` 14 and `stale` 21 lines and gltest's 7538 checks
  had 0 failures and no FAULT or `[E]` line. On the test PC with the
  GTS 250 the same programs of this build had 0 failures with the same
  line counts (ddtest 281).
- **The GTS 250 in the dev host** with the 24-bit buffer and the
  paletted textures (2026-12-22, the card POSTed by a VM start first):
  in the VM `gates.sh` (ddtest 281 lines, d3dtest 355, `d3dtest legacy`
  162, d3d8test 406, `d3d8test fsaa` 174, gammatest 341), `d3dtest pal`,
  `palanim` and `backfill`, `d3d8test p8` and gltest at 32 and 16 bpp
  (7790 and 7788 checks) had 0 failures and no FAULT or `[E]` line.
  Then `make hw-test` passed (gl-gpu 43301 checks, 189 fixture programs
  match).
- **The test PC** with the GTS 250 (2026-12-21, played by hand):
  Half-Life: Uplink in Direct3D looks right, `timerefresh` about 500
  fps. Gunman Chronicles in Direct3D looks right and plays well.
