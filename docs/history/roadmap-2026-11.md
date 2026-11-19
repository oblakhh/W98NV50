# Roadmap and status

Where the project stands, what is next, and the rules that gate the
order. The gate log with the evidence of each passed phase is
`docs/hw/STATUS.md`; what is still open is `docs/open-points.md`.

## Scope

Direct3D ends at the full DirectX 8.1 feature level: fixed function,
hardware T&L, vertex shaders 1.1, pixel shaders 1.1 to 1.4 (owner's
decision, 2026-11-07). Shader models 2.0 and 3.0 with the rest of the
DirectX 9 driver interface (the former phase 7) are out of scope: real
DirectX 9 gaming is a Windows XP affair, and no game needs DX9 that does
not also run on XP. The driver still serves the DirectX 9.0c runtime,
which runs DX9 applications on the DX8-level device.

After Direct3D, in this order: native modesetting with flat-panel scaling
and clone mode, the driver tab in Display Properties, stabilisation and
compatibility, then OpenGL (an ICD on the same core, a native GL 1.1
subset for Quake 2, Quake III Arena and Return to Castle Wolfenstein;
wanted since 2026-11-07, the native subset instead of Mesa decided
2026-11-15).

## Phases and gates

Each phase is gated by a test it must pass; the gate is passed only when
the exit criterion is met and the evidence is recorded in
`docs/hw/STATUS.md`, signed off by the owner. Work on a phase does not
start before the previous gate is recorded as passed.

| Phase | Work | Exit criterion | Passed |
| --- | --- | --- | --- |
| 0 | Setup and reconnaissance: passthrough rig, serial log, nouveau dumps | VBE mode list and MMIO dumps under nouveau in `ref/dumps/`; `nv50tool info` reads BOOT0 over VFIO | 2026-11-01 |
| 1 | GPU core in Linux user space via VFIO: page tables, channels, PGRAPH init, fences | 2D blits verified pixel-exact by read-back (the owner's reading of "on screen"); 1 h stress clean | 2026-11-01 |
| 2 | Win98 desktop on the core: VxD + nv50.drv with GPU fills and blits | Stable accelerated desktop, all modes (15 VBE modes pixel-identical to the DIB engine, 60 min soak) | 2026-11-02 |
| 3 | DirectDraw HAL: blits, colour keys, flips, 8-bit palettes | SDK samples and a DirectDraw game run (DX7 DirectDraw samples, Dink Smallwood; ddtest 171 checks) | 2026-11-02 |
| 4 | Shader compiler, sm1 level, on Linux (parallel with 2 and 3) | All tests match the CPU interpreter, on the card (`make hw-test`: 160 fixtures, 8110 fixed-function checks, 3027 random programs) | 2026-11-03 |
| 5 | Direct3D: the DP2 DDI, fixed function | DX7 SDK samples (27 + 5 tutorials) and 3DMark2000 complete (4306 at the gate, 4318-4320 after the fixes) | 2026-11-07 |
| 6 | Shader model 1: the DX8.1 era | 3DMark2001 SE (17 tests, 6585) and most of the game list; d3d8test 195 checks | 2026-11-07 |
| 7 | Full DirectX 9: sm 2.0 and 3.0, MRT, queries, instancing | dropped 2026-11-07 | - |
| 8 | OpenGL ICD (native GL 1.1 subset: Quake 2, Quake III, RTCW and the owner's added games) on the same core | started 2026-11-15 (G0, G1 done) | - |

Native modesetting was a third track on Linux that started after phase 1
and landed in the VM on 2026-11-08.

## Tracks after phase 6

### Native modesetting (done, in use)

Plan: `docs/plans/modeset-plan.md` (steps M0-M8). All steps passed on the
card and in the VM by 2026-11-08: the VBIOS init-script interpreter
(M0), the golden TMDS dump (M1), the DCB/EDID probe (M2), the EVO core
channel and supervisor (M3), the first native mode on TMDS (M4), the DAC
and clone mode (M5), scaling (M6), the VxD and nv50.drv path (M7), the
hardware cursor (M8). Gamma ramps through the head's LUT followed on
2026-11-10. The display policy (ports, screens, clone, per-port scaling)
is `docs/display-policy.md`, approved 2026-11-08. The VBE path stays as
the fallback (`NativeDisplay` in SYSTEM.INI).

### Driver tab (done, in use)

Plan: `docs/plans/drivertab-plan.md` (T0-T10). The "GeForce" page in
Display Properties > Settings > Advanced (`tab32/nv50cpl.dll`) controls
scaling and outputs, vsync (application / on / off), the frame limit at
fractions of the refresh rate, the fan mode, and FSAA; settings live in
`HKLM\Software\nvlegacy\nv50`. T0-T5 ran in the VM on 2026-11-08, the fan
modes (T4) and anisotropic filtering (T9) on 2026-11-09, FSAA (T10,
`docs/plans/fsaa-plan.md` F0-F6 and `docs/plans/fsaa-compression-plan.md`
C0-C5) on 2026-11-10 with colour and Z compression. T6 (output/clone
control) is covered by the display policy; T7 (gamma) is done.

### Stabilisation and compatibility (current)

The agreed order (`docs/open-points.md` §2): a lock around the HAL entry
points across processes (item 11, done 2026-11-14:
`docs/plans/hal-lock-plan.md`), SEH/crash protection (item 12, done
2026-11-14: `docs/plans/seh-plan.md`; every entry point runs inside a
structured-exception frame, and a fault in a callback is logged and
answered with an error instead of hanging Windows), then a windowed DOS
box (mini-VDD), then the smaller open points of
`docs/open-points.md` sections 2-7 (owner, 2026-11-14: all of them before
OpenGL). Done on the way so far: process
ownership and reclaim of buffer objects (2026-11-10), the PM API's
selector checks, VRAM budgets, legacy DX5/DX6 states, colour keying, 16-bpp
dither, ZBIAS as a polygon offset and MULTISAMPLEMASK (2026-11-13), table
fog with w-fog, the Z-buffer lock path on the GPU (Motorhead), the
nvinput.vxd input-injection VxD for the test tools.

Bare-metal testing on the i3 540 PC (its own Win98 SSD, card A since
2026-11-14) has not run yet; the kit is `make baremetal` (`install/BAREMETAL.md`).

### OpenGL (phase 8, started 2026-11-15)

An OpenGL ICD (`nv50gl.dll`) loaded by Windows 98's OPENGL32.DLL, on the
same core API: a native fixed-function GL 1.1 subset derived from the
three target games' sources, not Mesa (owner, 2026-11-15). The plan,
gates 8.0-8.5 and steps G0-G12 are docs/plans/opengl-plan.md; the
owner allowed the read-only probe G0 before stabilisation closes. The
plan's defaults D2-D4 (exit at the three games, GL_CLAMP as
clamp-to-edge, no S3TC) are with the owner. G1 (2026-11-15): the GL
implementation `gl/` draws on the card from Linux (`build/gl-gpu`: the
basic, xform, raster and read scenes, 327 checks, 0 failures, in `make
hw-test`); winding, the provoking vertex and the fill rule after the y
flip are measured (plan U9, docs/hw/3d.md). G2 (2026-11-15): Windows
98's OPENGL32.DLL loads `nv50gl.dll` (nv50.drv answers `OPENGL_GETINFO`,
the INF writes `OpenGLDrivers`) and `gltest` runs the same scenes
through it in the VM: `basic xform raster read pf` 352 checks, 0
failures at 32 bpp, 362 at 16 bpp with a first swap; how the loader and
the exports behave on Windows 98 is docs/ddi/runtime.md 15a (plan U2-U5,
U8). G5 (2026-11-15): textures (objects by name, the formats the games
use and luminance/alpha/intensity, filters, wraps, mipmaps, completeness,
the GL 1.1 environment modes, `wglShareLists`): `gl-gpu` 395 checks and
`gltest` 434, 0 failures; `GL_MAX_TEXTURE_SIZE` 4096. G6 and G7
(2026-11-16): the swap copies inside the window's visible region
(covered, moved, resized, minimised windows), under the swap rule the
Direct3D flips follow (the tab's vsync and frame limit,
`WGL_EXT_swap_control`), drops frames while the display is not Windows'
or has another depth, and shows `GL_FRONT` drawing at glFlush/glFinish;
`gl-gpu` 410 checks, `gltest` 589 (590 at 16 bpp), 0 failures; `gldemo`
at every mode; Quake 2 plays `demo1` in a window and full screen, with
`gl_swapinterval` 0 and 1, through Alt+Tab and a full-screen DOS box
(docs/hw/STATUS.md). Gates 8.1 and 8.2 passed on the owner's look
(2026-11-17). G8 is done (2026-11-16): vertex arrays with the locked-array
reuse, two texture units, user clip planes, `GL_EXT_bgra`; its five
extensions and two limits reported after their scenes passed on card B
and in the VM (`gl-gpu` 536 checks, `gltest` 715, 716 at 16 bpp, 0
failures). G9 is done (2026-11-16): `glReadPixels` of depth and stencil,
`glCallList(s)` of lists that are not defined, Quake III's unit numbers
as `glMultiTexCoordARB` targets; Quake III 1.11 and 1.32 (the CD's point
release) complete gate 8.3's timedemos at 1024x768x32 in the VM (236 and
234 fps with the defaults) and q3dm0's mirror and portal look right in
the screenshots (`docs/compat.md`); `gl-gpu` 598 checks, `gltest`
777, 0 failures. Gate 8.3 passed on the owner's look (2026-11-16). G10 is done
(2026-11-16): GL fog on the eye distance per pixel, `glHint`,
`GL_NV_fog_distance`, `GL_EXT_texture_filter_anisotropic` with its limit
16 and the tab's forced anisotropy, reported after their scenes passed
on card B and in the VM; a drawable's new buffers are cleared once
(Wolfenstein's letterbox bars). Return to Castle Wolfenstein 1.0 plays
its intro and the first level in the VM and its multiplayer loads a map
(`docs/compat.md`); `gl-gpu` 711 checks, `gltest` 881 (882 at 16 bpp), 0 failures.
Gate 8.4 passed on the owner's look (2026-11-17; the `checkpoint` demo
dropped by the owner). G18 is done (2026-11-16, ahead
of G11-G16): the combine texture environment
(`GL_EXT_texture_env_combine`, `GL_ARB_texture_env_combine`,
`GL_NV_texture_env_combine4`), `GL_EXT_texture_lod_bias`,
`GL_SGIS_texture_lod` and `GL_EXT_texture_edge_clamp`, reported after
their scenes passed on card B and in the VM; Unreal Tournament 436 with
its OpenGL renderer plays its intro fly-by and a botmatch in the VM
(`docs/compat.md`); `gl-gpu` 855 checks, `gltest` 1025 (1026 at 16 bpp),
0 failures. Gate 8.7 passed on the owner's look (2026-11-17; Unreal not
supplied). G21 and G22's runs in
the VM are done (2026-11-16, ahead of G11-G16): GL lighting, coordinate
generation, the texture matrix with projected coordinates and cube maps,
merged with G18's side of the shared generator keys, reported after
their scenes passed on card B and in the VM (`GL_MAX_LIGHTS`,
`GL_ARB_texture_cube_map` with its size limit, `GL_EXT_rescale_normal`);
the Unreal Tournament 2003 demo's OpenGL renderer runs its fly-by and
botmatch benchmarks in the VM at 197 and 115 fps against Direct3D's 249
and 133 (`docs/compat.md`); a batch goes to the GPU while the frame is
made, which raised Quake III's `demo four` to 285-290 fps and Unreal
Tournament's fly-by to 225-227; `gl-gpu` 981 checks, `gltest` 1151 (1152
at 16 bpp), 0 failures. Gate 8.9 passed on the i3 (2026-11-18).
G11 (optional, no gate) is done (2026-11-16): the driver tab's forced
FSAA reaches OpenGL at 2x, 4x and 8x with Direct3D's sample positions
and resolve; every scene group passes at each level on card B and in the
VM (`gl-gpu` 2954 checks, `gltest fsaa:forced` 2959, 0 failures);
Quake III and the Unreal Tournament 2003 demo play with smooth edges
at 4x at 152 and 91 fps (`docs/compat.md`).
**Phase 8 is done for the first release** (the owner, 2026-11-18; the
speed enough, the perf plan stops after GP1). Gates 8.5 and 8.9 passed
on 2026-11-18 (the i3's soak, the owner's sign-off); the fresh install
from the kit passed the same day (docs/testing.md). Before the release:
the owner's items of `docs/public-release.md`; the user documents and
the version source for 0.9.0 are in (2026-11-18: `RELEASE-NOTES.md`,
`README.md`, the kit's `README.TXT` and `GUIDE.TXT`,
`core/include/nv50core/version.h`).
8.6 and 8.8 wait for their games.

## Decisions that shape the order

- Caps follow passing tests (rule 1): no shader version, texture format or
  multisample type is advertised without a passing conformance test.
- The card stays at the VBIOS's boot clocks (owner, 2026-11-09): core 400 /
  shader 810 / memory 400 MHz, not the 760/1836/1150 MHz 3D level
  NVIDIA's driver uses. Compatibility and stability first; reclocking
  (GDDR3 memory in particular, never reverse engineered for the G92) is out
  of scope unless the owner reopens it.
- Z buffers are always Z32_FLOAT (with an 8-bit stencil when asked), also
  for D16 and D24 (owner, 2026-11-10): more depth precision than asked,
  less flicker in old games; the typed VRAM heap that Z16/Z24S8 kinds
  would need is dropped.
- There is no typed VRAM heap: `core/vram.c` is untyped and
  `nv50_bo_alloc` refuses the type-0x02 kinds.
- Windows sees at most 256 MB of video memory (owner, 2026-11-01); the GPU
  uses all of its VRAM through its own page tables.
- The graphics driver contains no networking or remote-control code; input
  injection for the test tools is a separate VxD (`nvinput.vxd`, with the
  remote agent in its own repository, nvagent, since 2026-11-18).
- Legacy support down to DirectX 5 is wanted, without costing performance
  (owner, 2026-11-10).
- Cylindrical texture wrapping (D3DRS_WRAP0-7) waits for a game that needs
  it (owner, 2026-11-13).
