# Project history

How nv50-legacy got to its first release, 0.9.0: a timeline, the
project-level decisions with their dates and reasons, and the ideas that
were overturned or parked. It is written for anyone who wants to know
why the project looks the way it does; the current design is
`docs/design.md`, the passed gates with their evidence `docs/gates.md`,
the dated hardware evidence `docs/hw/history.md`, and the frozen
documents of the time (the old design, roadmap, gate log, executed
plans) are under `docs/history/`. Design decisions inside one component
are in that folder's own `history.md` (for example `hal32/history.md`).

Contents:

- [Timeline](#timeline)
- [Steps within the phases](#steps-within-the-phases)
- [Before the hardware: the handover of 2026-10-30](#before-the-hardware-the-handover-of-2026-10-30)
- [Decision log](#decision-log)
- [Overturned and parked](#overturned-and-parked)

## Timeline

| Date | What happened |
| --- | --- |
| 2026-10-12 | The design document written, first as a Claude Docs document ("NV50 Win98 Native Driver: Design", with an "Environment setup" tab). |
| 2026-10-23 | The repository scaffolded from the design document. |
| 2026-10-30 | Pre-hardware work finished in a build container without the card: generated register headers, the NV92 context program, the GPU core against the simgpu device model, the shader compiler against an ISA simulator, the DDI headers checked against Wine, ReactOS, vmhal9x and windows-rs, the toolchain facts. Nothing had run on a GTS 250. The handover to the hardware written (below). |
| 2026-11-01 | The reference host (Ubuntu 26.04 LTS) set up; the card identified; nouveau dumps and the mmiotrace taken; phases 0 and 1 passed (`nv50tool` over VFIO: init, channels, fills, copies, 1 h stress). Windows 98 SE installed headless with QuickInstall, passed through with VBEMP; the option-ROM failure traced to the host iGPU's VGA I/O decode. nv50core.vxd and nv50.drv first ran: VBE through DPMI, our blits on the monitor. |
| 2026-11-02 | Phase 2 (accelerated desktop, all 15 VBE modes pixel-identical, 60 min soak) and phase 3 (DirectDraw HAL: DX7 SDK samples, Dink Smallwood, ddtest 171 checks) passed. Shader programs first ran on the card. |
| 2026-11-03 | Phase 4 passed (`make hw-test`: every fixture, fixed-function and random program matches the interpreter; the G92's texture rules measured). Direct3D steps D0-D6: the HAL device, clears, draws, textures, T&L, 3DMark2000 completes. |
| 2026-11-04 to 11-06 | Review fixes (three independent review agents); 3DMark2000's monk spikes and the handle-table overflow fixed; fan control (the VBIOS's linear mode); the capture device as the display; the reference host's BIOS set to "Init Display First: PEG". |
| 2026-11-07 | Phase 5 signed off by the owner (3DMark2000 watched, Unreal Tournament played); the DX8 path (D7): vertex declarations, state blocks, 3DMark2001 SE completes; phase 6 passed the same night (6585 3DMarks, d3d8test 195 checks). The scope decision (Direct3D ends at DX8.1, phase 7 dropped, OpenGL wanted) and the order of the tracks. |
| 2026-11-08 | Native modesetting M0-M8 on the card and in the VM (init-script interpreter, EVO, TMDS, DAC and clone, scaling, hardware cursor); the display policy approved; the driver tab T0-T5 (settings, vsync modes, frame limit, the GeForce page); the Advanced Pixel Shader water blocks traced to texture-register placement. |
| 2026-11-09 | CPU-time work in the HAL (hash lookups, SSE2 index work, constants as differences, the FLIP_LEAD pacing that removed the vsync-off stutter); fan modes, anisotropic filtering, hardware point sprites; the APS horizon lines shown to be 3DMark's own. |
| 2026-11-10 | FSAA 2x/4x/8x with colour and Z compression (3DMark2001 at 4x from 9259 to a usable score); DX8 multisample types advertised; gamma ramps through the head's LUT; legacy DX5/DX6 states, 16-bpp dither, L6V5U5 bump maps; buffer objects reclaimed at process death; VRAM budgets; the log ring and the bare-metal kit; Motorhead runs. |
| 2026-11-12 | Motorhead's missing light effects: the game reads its Z buffer back; the 16-bit Z lock gets a linear R16 twin. |
| 2026-11-13 | The Z-lock conversion moved onto the card (Motorhead 1600x1200: 127 to 142 fps); ZBIAS as a polygon offset, D3DRS_MULTISAMPLEMASK, table fog with w-fog; nvinput.vxd (the input-injection VxD of the test tools) verified in the VM; Sega Bass Fishing's flat shading fixed. The merged branches on origin deleted. The documentation restructured by topic; the repository became the source of truth for the design. |
| 2026-11-14 | Stabilisation items 11 and 12: the HAL lock across processes and the structured-exception frame around every HAL entry point. The windowed DOS box after full screen measured right (12 round trips). Card A moved into the test PC. An external USB keyboard and mouse passed to the VM by default. |
| 2026-11-15 | The display's loud waits, time budget, storm guard and recovery ladder; the interrupt-storm boot fixed on both ends (quiesce at Windows' exit): the silent hang of the first native mode set after Linux sessions (2026-11-07, 2026-11-09) was a pending card interrupt with PMC_INTR_EN left on across the POST, now unarmed at open and quiesced at shutdown; BAR3's VBE alias and the 32 MiB scanout window; the VBE linear framebuffer working on the test PC. The OpenGL plan written and phase 8 started; the native GL 1.1 subset chosen over Mesa; G0-G5 done; gate 8.0 passed. |
| 2026-11-16 | OpenGL G6-G11, G18, G21 and G22: the swap, vertex arrays, two units, clip planes, fog, anisotropy, forced FSAA, combine, lighting, coordinate generation, cube maps; Quake III, Wolfenstein, Unreal Tournament and the UT2003 demo through the ICD; gate 8.3 passed. The gl-perf plan's GP0 and GP1. The GeForce 8800 GT research plan. |
| 2026-11-17 | The owner's findings fixed (flat shading under perspective, the Quake III engine's fog pass under a lock); gates 8.1, 8.2, 8.4 and 8.7 passed; the gl-perf plan stopped after GP1. |
| 2026-11-18 | The PDISPLAY reset measured (M1, M2): rung 3 stays off. Gate 8.5's soak and gate 8.9 on the test PC; both passed; phase 8 done for the first release. The UT2003 demo's Direct3D exit fixed. Deus Ex's load hang traced to the guest's IDE disk in PIO mode. Screens plugged in while Windows runs found by a rescan. One version source (0.9.0), the user documents and the kit; the remote-control tools moved to their own repository. |
| 2026-11-19 | The mini-VDD: the release before the VBIOS, the second screen in a DOS box, the display start written as one through the CRTC mirror, the longer retrace bit through CR11, the VBE framebuffer write-combined through PAT; first runs on the test PC. The shadow framebuffer plan written. The README for end users; the documentation restructured (roles per folder, one open list, this file). Release 0.9.0's kit and documents complete. |
| 2026-11-20 | The plan for the rest of OpenGL 1.1 (`docs/history/plans/gl11-plan.md`); a taskforce of agents on branch `gl11`: the foundation (every entry a function in its family's file, the hooks, the scene files), the CPU vertex pipeline, colour index and the accumulation buffer as exceptions, the `glGet` audit. |
| 2026-11-21 | OpenGL 1.1 complete on branch `gl11`: display lists, evaluators, the pixel paths and the raster position, the attribute stacks, the texture entries, stipples, logic operations, edge flags, wide and smooth primitives, two-sided lighting and the position's w in the generators, selection and feedback, the WGL side; every scene on the card (gl-gpu 10145 checks) and in the guest (gltest 3628 at 32 bpp, 3626 at 16, 10162 under forced FSAA), 0 failures; every limit reported; the demos and the NeHe lessons call no stub. Not merged into `main`; the owner reviews the branch. |
| 2026-11-22 | OpenGL 1.2.1 on branch `gl13` (from `gl11`), by the plan `docs/history/plans/gl13-plan.md`: the version as a cap, the packed pixel types, 3D textures on the card (M1-M3), the separate specular colour (M4), the rest of 1.2; `GL_VERSION` "1.2.1" after the whole `gl-gpu` run (11843 checks), `gltest` at 32 and 16 bpp and under forced FSAA, `gates.sh` and every OpenGL program the VM has; OpenGL 1.3's packages started. |
| 2026-11-23 | OpenGL 1.3.0 on branch `gl13`: the 1.3 entries without new hardware use (transposes, the multisample state, the compressed-texture API with no format, the cube-map proxy), dot3 and `GL_CLAMP_TO_BORDER` on the card (M5, M6), the rest of 1.3; `GL_VERSION` "1.3.0" after the whole `gl-gpu` run (13260 checks), `gltest` at 32 and 16 bpp and under forced FSAA, `gates.sh` and every OpenGL program the VM has, Deus Ex's OpenGL renderer among them; `GL_ARB_texture_env_dot3` and `GL_ARB_texture_border_clamp` reported. |
| 2026-11-23 | S3TC for OpenGL on branch `gl-s3tc` (from `gl13`), by the plan `docs/history/plans/s3tc-plan.md`: the codec (the card's decode measured exactly: T1-T5, T7), the storages and the raw path, images encoded into S3TC levels; `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc` and `GL_S3_s3tc` reported after the whole `gl-gpu` run (16388 checks), `gltest` at 32 and 16 bpp and under forced FSAA and every OpenGL program the VM has. |
| 2026-11-23 | Multisample pixel formats for OpenGL on branch `gl-msaa` (from `gl-s3tc`), by the plan `docs/history/plans/msaa-plan.md`: the formats as caps rows, `gl/pf.c` and the five WGL functions, multisampled drawables with `GL_ARB_multisample`'s state on the card (A1-A7); the five rows and nine formats reported after the whole `gl-gpu` run (29110 checks), `gltest` at 32 and 16 bpp with every format, `gates.sh` and every OpenGL program the VM has. |
| 2026-11-27 | OpenGL 1.4.0 on branch `gl14` (from `main`), by the plan `docs/history/plans/gl14-plan.md`: blending, stencil wrap, the window position and multiple draws (H1, H2), mirrored repeat, crossbar and the object's LOD bias (H3), the shadow compare in the shader compiler (H4, H5), point parameters (H6), the secondary colour and the fog coordinate (H7), mipmap generation (H8), depth textures and shadows, the 1.4 audit, four texture units; `GL_VERSION` "1.4.0" after the whole `gl-gpu` run (38191 checks), `gltest` at 32 and 16 bpp, with every multisample level and under forced FSAA, `gates.sh` and every OpenGL program the VM has; nineteen of twenty names reported. |
| 2026-11-28 to 11-30 | Polish: texture upload and read-back timings through the GL API (`texspeed`, `readspeed`), read-backs through a buffer in system memory, mipmap generation over a sub-image's footprint, the Unreal engine's bound on `GL_EXTENSIONS` measured (999 bytes), the remote-control tools renamed rcagent, the test PC's new board (`docs/reference-setup.md` 4), fixes to `capshot.py`, `ddtest`, `nvset`, `nv50tool` and the VM scripts. |
| 2026-12-01 to 12-02 | Transparency antialiasing by the plan `docs/history/plans/transparency-aa-plan.md` (TA0-TA7): the switch in the settings' `flags`, alpha to coverage's masks measured on the card, the decision in the HAL and the ICD, a checkbox on the GeForce page, capture pairs for the owner (TA5, TA5b), the sharpened alpha in the pixel programs with the derivatives as `quadop`. The owner chose the alpha sharpened by its derivatives (decision log 2026-12-02), and the cost and the regression runs followed (TA6). |

## Steps within the phases

The step ids below appear in commit messages, in the archived plans under
`docs/history/plans/` and in some code comments; the gates they led to
are in `docs/gates.md`.

- **Phase 2, the display driver** (former `drv16/README.md` plan table):
  D0 2026-11-01 (the VxD's 16-bit PM API, device id 0x4E35, `pm16test`);
  D1 2026-11-01 (an unaccelerated nv50.drv at 8, 16 and 32 bpp, 640x480 to
  1600x1200, a DOS box, shutdown); D2 2026-11-01 (the GDI channel, a
  16-bit fill on the screen); D3 2026-11-02 (accelerated BitBlt, the
  `gdibench` figures); D4 2026-11-02 (`gdibench` matrix over 15 modes,
  `soak 60`, the owner's sign-off).
- **Phase 4, the shader compiler on the card** (former
  `shader/tests/gpu/README.md` plan, S0-S5): S0 2026-11-02 (`shader-gpu
  smoke`: a backend-compiled pair, 0 wrong pixels at BGRA8 and RGBA32F);
  S1 and S2 2026-11-02 (75 pixel fixtures without textures or depth and
  38 vertex fixtures match the interpreter, all 113 bit for bit the
  simulator); S3 2026-11-03 (153 of 160, then all 160 with a Z32_FLOAT
  zeta and block-linear targets); S4 2026-11-03 (`ff` 8110 checks, `nv50`
  3027 runs, the assume probes, the filter weights); S5 the phase 4 gate.
- **Native modesetting**: M0-M8 on 2026-11-08 (`docs/history/plans/`).
- **Phase 8, OpenGL**: G0, G1, G2, G3 and G5 on 2026-11-15; G6-G11, G18,
  G21 and G22 on 2026-11-16; the gl-perf plan's GP0 and GP1 on
  2026-11-16; gates 8.0 on 2026-11-15, 8.3 on 2026-11-16, 8.1, 8.2, 8.4
  and 8.7 on 2026-11-17, 8.5 and 8.9 on 2026-11-18 (the test PC).
- **The mini-VDD**: its steps 1-10 on 2026-11-19
  (`docs/history/plans/minivdd-plan.md`).
- **The guest test programs' check counts over time** (formerly in
  `docs/compat.md`): `ddtest` 26 checks (H1), 143 (H2), 167 (H3), 171 (H4,
  H5), later 257 and 273 lines; `d3dtest` 16 (D1), 29 (D2), 44 (D3), 82,
  125 checks, later 145, 224, 258, 267, 269 and 273 lines; `d3d8test`
  52, 89, 112, 121, 195 checks, later 309 and 326 lines.
- **Deus Ex's "hang at LOADING"**: on 2026-11-07 and 2026-11-09, in the
  owner's sessions with the host keyboard and mouse, the game hung at
  LOADING with the guest idle in HLT and "Not responding" in Close
  Program; on 2026-11-10 it did not reproduce headless (4 of 4 loads); on
  2026-11-17 it was explained: the guest's IDE disk ran in PIO mode, and
  the 8 MB save copy went at about 1 MB a minute; DMA has been on since
  2026-11-18 (`docs/compat.md` keeps the final facts).

## Before the hardware: the handover of 2026-10-30

The pre-hardware work ended with a handover document for the first
session on the card (archived until 2026-11-19, formerly
`docs/history/handover.md`; its text is in the git history). What it
recorded, in short:

- **State (its §1).** Everything that could be built and checked without
  the card was on `main`: the register headers from envytools rnndb
  (`make gen-check`), the NV92 context program from nouveau's
  `ctxnv50.c`, the GPU core with per-step nouveau citations and golden
  traces, `nv50tool` over VFIO tested against `tools/simgpu`, the shader
  compiler against an ISA simulator with envytools' bit-exact float
  models, the Win9x DDI headers checked against Wine, ReactOS, vmhal9x,
  vmdisp9x and windows-rs, and the Win98 toolchain facts. Last full
  verification in the container: `make test` passed; `make
  shader-hw-check` 240 programs, 7181 instructions, 11 listings, 0
  failures; `make ddi-check` 3292 items, 3 expected without reference, 0
  unexplained. Not written yet: `vxd/`, `drv16/`, `hal32/` code,
  `nv50tool stress`, a GPU runner for the shader tests.
- **Rules on the card (§3).** One command at a time; the host display on
  the iGPU; the G92 has no function-level reset; watch the host's kernel
  log for AER and DMAR faults; `nv50tool init` refuses unless the chipset
  is 0x92 and 0x1540 matches the context program; every `poke` backed by
  a nouveau line or an envytools document; rules 5 and 6.
- **Phase 0 and 1 procedure (§4, §5).** Identify the card, dump it under
  nouveau, trace nouveau's bind with mmiotrace, then `nv50tool info`,
  `vram-test`, `init`, `chan-test`, `fill-test`, `copy-test` one at a
  time, each compared with nouveau's dump of the same state (§5.1; the
  procedure today is `docs/hw/bringup.md` "Comparison with nouveau's
  trace on the card"). The questions the
  card had to answer (§5.3) are answered in `docs/hw/bringup.md`,
  `docs/hw/ctxprog.md` and `docs/hw/registers.md`.
- **Missing before the phase-1 gate (§5.4).** Pushbuffer wrap fenced
  first; `nv50tool stress` with several channels, BO churn and
  deliberately broken pushbuffers; **system-memory paths** (a pushbuffer
  and a copy source in pinned host memory, aperture 2, over VFIO); the
  meaning of "on screen" for phase 1. All were done or decided on
  2026-11-01 (`docs/hw/bringup.md`, the decision log below).
- **The Windows 98 side (§6) and the shader runner (§7)**: the transfer
  disk, the passthrough boot with VBEMP, COM1 disabled, the real Win98 SE
  export lists, the hello DLL, vmdisp9x built unchanged (direction 19),
  the GPU runner for the compiler; all done in phases 2 to 4.
- **Working conventions (§8)**: every hardware claim carries its source
  or "from source, unverified on hardware"; `make gen-traces` and a
  line-by-line trace review for a change to the core's register
  sequence; `make test` before every commit; an independent review for
  anything that writes to the card; small phase-prefixed commits. They
  live on in `CONTRIBUTING.md`.
- **Decisions it asked for (§9)**: all taken; they are in the decision
  log below (2026-11-01 and 2026-11-13).

## Decision log

Project-level decisions, oldest first: the date, the decision, the
reason. Cite an entry by its date and title, for example
`docs/history.md` "Decision log" 2026-11-01 "Headers written fresh"; each
entry also has an HTML anchor of the same form.

| Date | Decision | Reason |
| --- | --- | --- |
| 2026-10-12 | <a id="2026-10-12-native-driver"></a>**A native driver on public sources.** A Windows 98 display driver of its own for the GTS 250, written from nouveau, Mesa's nv50 driver and envytools, with the Windows side from vmdisp9x and vmhal9x; no translation layer. | No such driver exists; the references are MIT-licensed and complete enough for the G92. |
| 2026-10-12 | <a id="2026-10-12-one-core"></a>**One ring-0 core, clients write their own pushbuffers.** The VxD owns the GPU; nv50.drv, the HAL (and later the ICD and the tab) are clients through a small versioned ioctl API; no ioctl per frame. | Another driver can reuse the core; a frame costs no ring transition. |
| 2026-10-12 | <a id="2026-10-12-linux-first"></a>**Linux user space first, a passthrough VM second.** The core builds as `nv50tool` over VFIO; Windows 98 runs in a VM that owns the card. | A hang costs a process or a VM restart, not a reboot; Windows only receives code that ran on the card. |
| 2026-10-12 | <a id="2026-10-12-caps-follow-tests"></a>**Caps follow passing tests** (rule 1). | Nothing half-finished is advertised to games. |
| 2026-10-30 | <a id="2026-10-30-ddi-headers-fresh"></a>**DDI headers written fresh** (`hal32/ddi/`): from interface facts, checked mechanically against Wine, ReactOS, vmhal9x and windows-rs, nothing copied from the DDK. | vmhal9x's and vmdisp9x's DDK headers carry Microsoft DDK text, which their MIT grant cannot cover (`hal32/ddi/SOURCES.md` "License finding"). |
| 2026-10-30 | <a id="2026-10-30-no-vbios-in-git"></a>**No VBIOS image in git** (handover §4.6 and §9.3): the ROM stays in the VM directory; tests that need it take `NV50_TEST_ROM` (`docs/hw/card.md` "Image"). No listing derived from it is committed either: the tests' always-on listing is a synthetic ROM's (2026-11-18). | The VBIOS is NVIDIA's firmware. |
| 2026-10-30 | <a id="2026-10-30-disable-idle-d3"></a>**`vfio-pci.disable_idle_d3=1` on the host** (handover §4.4): vfio-pci never powers the idle card down to D3hot. | A precaution for the card's POST state, not a measured need: no D3hot transition has been observed or tested (`docs/hw/card.md` "POST and reset behaviour"). |
| 2026-11-01 | <a id="2026-11-01-headers-written-fresh"></a>**Headers written fresh** for `drv16/` and `vxd/` too (handover §9.2): the 16-bit DDK structures and the VMM interface are ours, written from interface facts with recorded provenance (`drv16/ddi16/SOURCES.md`, `vxd/SOURCES.md`, `drv16/FORKED.md`); vmdisp9x's `ddk/` headers are not carried. | As for `hal32/ddi`: some of vmdisp9x's headers are Microsoft DDK text. Checked done 2026-11-13. |
| 2026-11-01 | <a id="2026-11-01-ubuntu"></a>**Ubuntu 26.04 LTS for the reference host**, not Fedora as the first environment setup said. | The host as installed; `docs/environment.md` describes it. |
| 2026-11-01 | <a id="2026-11-01-nouveau-not-autoloaded"></a>**nouveau is not auto-loaded on the host** (`tools/vm/host-setup.sh` step 1: a modprobe.d blacklist, left out of the initramfs; `modprobe nouveau` still works for dumps): the card boots cold on vfio-pci. | Chosen while the option ROM's failure in the VM was still blamed on a card left warm by nouveau; the cause turned out to be the iGPU's VGA I/O decode (timeline 2026-11-01). |
| 2026-11-01 | <a id="2026-11-01-read-back-on-screen"></a>**Read-back counts as "on screen" for phase 1** (handover §9.4): blits verified pixel-exact by read-back pass the gate; seeing them on the monitor is the first phase-2 milestone. | Under VFIO nothing scans out (nouveau's mode goes with nouveau, PDISPLAY was not ported yet). |
| 2026-11-01 | <a id="2026-11-01-256mb"></a>**Windows sees at most 256 MB of video memory**; the GPU uses all of its VRAM through its own page tables. | Win98 has known trouble with large video memory (address-space exhaustion, software that misreads large sizes). |
| 2026-11-07 | <a id="2026-11-07-scope-dx81"></a>**Scope decision: Direct3D ends at DX8.1** (vs 1.1, ps 1.1-1.4); phase 7 (sm2/sm3 with the rest of the DX9 DDI) dropped; OpenGL wanted. Order after phase 6: native modesetting with scaling and clone, the driver tab, stabilisation, OpenGL. | Most Windows 98 games stop at DX8.1; real DX9 gaming is a Windows XP affair, and no game needs DX9 that does not also run on XP; the 9.0c runtime runs DX9 applications on the DX8-level device. |
| 2026-11-07 | <a id="2026-11-07-capture-display"></a>**The capture device is the card's only display** in the reference setup. | `capshot` sees the BIOS, the menus and safe mode, so pictures are taken from the host. |
| 2026-11-08 | <a id="2026-11-08-display-policy"></a>**The display policy approved** (`docs/display-policy.md`): ports not outputs, digital screens at their native timing with GPU scaling (aspect by default), analog screens at the desktop mode's timing, a secondary screen on its own timing, a 640x480 fallback. | The reasoning per point is in `docs/display-policy.md`. Its four steps (EDID limits and the fallback, the port model, clone on two heads, the tab's Display group) were done the same day. |
| 2026-11-08 | <a id="2026-11-08-tab-defaults"></a>**The driver tab's defaults**: settings in `HKLM\Software\nvlegacy\nv50`; fan modes Auto / Fixed N % (a floor) / VBIOS, never below the VBIOS's minimum duty; vsync "application" by default with force modes and a frame limit as a ceiling; gamma after the first tab steps; the classic applet only as a fallback; one page with four groups. The VxD is the registry's only writer of these settings. Anisotropy and FSAA added to the tab on request the same day. | The recommendations of the tab plan (section 5), adopted. |
| 2026-11-09 | <a id="2026-11-09-boot-clocks"></a>**The card stays at its VBIOS boot clocks**: core 399.6 / shader 810 / memory 399.6 MHz, not the 3D level NVIDIA's driver selects (760/1836/1150 MHz on card A); the driver drives only the fan. | Compatibility and stability first; GDDR3 memory reclocking was never reverse engineered for the G92. Reopened only by a maintainer's decision. |
| 2026-11-09 | <a id="2026-11-09-fan-do-not-control"></a>**The third fan mode is "do not control"** (the owner's change of the tab plan's "VBIOS" mode): the PWM goes back exactly as init found it (the VBIOS's power-on duty) and the tick no longer touches the fan in that mode. | The owner's choice when the fan modes were tried (tab plan T4); automatic already follows the VBIOS's curve. |
| 2026-11-09 | <a id="2026-11-09-refresh-nobody-picked"></a>**The refresh nobody picked** (the secondary screen, "Optimal") is the preferred timing's rate or the highest rate at or below it (`docs/display-policy.md`). | Added to the policy by the owner. Before it, the secondary analog LCD got 75 Hz at 1024x768; by the rule it gets 60. |
| 2026-11-10 | <a id="2026-11-10-z32-untyped-heap"></a>**Z buffers always Z32_FLOAT** (Z32_S8_X24 with stencil), also for D16 and D24; **no typed VRAM heap**: the heap holds only type-0x01 kinds, and `nv50_bo_alloc` refuses the bank-swizzled (type-0x02) ones, 0x18-0x1b zeta and 0x28-0x2b Z24S8. Decided with forced FSAA. | More depth precision than D16/D24 ask and less flicker in old games; the 4x/8x Z compression on that format made the typed heap unnecessary for FSAA; the Z16/Z24S8 kinds would have needed it. |
| 2026-11-10 | <a id="2026-11-10-legacy-dx5"></a>**Legacy support down to DirectX 5**, without costing the newer paths. | Older Windows 98 games use the DX5 and DX6 interfaces. |
| 2026-11-10 | <a id="2026-11-10-nvinput-separate"></a>**nvinput.vxd stays separate from the driver**: the input-injection VxD of the test tools is its own binary, never part of nv50core.vxd. | The graphics driver contains no networking or remote-control code. |
| 2026-11-13 | <a id="2026-11-13-repo-source-of-truth"></a>**The repository is the source of truth for the design** (handover §9.1). The live design document is a snapshot, refreshed at milestones or retired; nothing in the repository depends on it. Its conventions paragraph was corrected (Open Watcom 2 accepts designated initialisers; the limits are VLAs, compound literals, `_Static_assert`, non-constant local aggregate initialisers). | A public repository needs one authoritative design next to the code; dated amendments in a living document cannot be reviewed against the code; the repository holds the evidence. |
| 2026-11-13 | <a id="2026-11-13-branches-deleted"></a>**The merged branches deleted** on origin (`all-integ`, `p0-ddi-headers`, `p1-core-port`, `p1-simgpu`, `p4-shader-*`; handover §9.5). | Everything was on `main` or `p0-hw-bringup`. |
| 2026-11-13 | <a id="2026-11-13-cylindrical-wrap"></a>**Cylindrical texture wrapping** (D3DRS_WRAP0-7) waits for a game that needs it. | No game on record uses it; the G92 has no equivalent, and Wine does not emulate it either. |
| 2026-11-14 | <a id="2026-11-14-stabilisation-order"></a>**Stabilisation order**: the HAL lock (item 11), SEH crash protection (item 12), the windowed DOS box, then all the smaller open points before OpenGL; bare-metal testing on the test PC with card A. | The driver had to survive crashes and DOS boxes before a fifth binary was added. |
| 2026-11-14 | <a id="2026-11-14-hal-lock-seh"></a>**The HAL lock across processes and a structured-exception frame around every HAL entry point** (`hal32/design.md` sections 3 and 4); the frame on by default (`SehOff` 0). | Nothing serialised a process's death or the entries outside the runtime's locks, and faults inside callbacks had hung Windows; the lock costs 15 ns an entry, the frame 0.2 % in 3DMark2001 SE (`hal32/history.md` "Decisions"). |
| 2026-11-14 | <a id="2026-11-14-igp-first"></a>**The reference host's "Init Display First" back to IGP** (PEG from 2026-11-06). | The card then stays cold until the VM's option ROM POSTs it, and the iGPU is the boot VGA (`docs/reference-setup.md`). |
| 2026-11-15 | <a id="2026-11-15-native-gl"></a>**OpenGL as a native GL 1.1 subset ICD, not Mesa** (OpenGL plan D1). Target games: Quake 2, Quake III Arena, Return to Castle Wolfenstein (gates 8.0-8.5), extended (D2) by the Quake III-engine games (8.6), Unreal and Unreal Tournament (8.7), Serious Sam (8.8) and Unreal Tournament 2003 (8.9); `GL_CLAMP` as clamp-to-edge (D3); no S3TC in the first group's gates (D4); the read-only probe G0 before stabilisation closes (D5). Phase 8 starts after the smaller stabilisation points the owner approved that day; the PDISPLAY-reset measurement (M1, M2) is kept for a session with the owner at the screen. | The targets are fixed-function GL 1.1 with a few extensions; Mesa's nv50 driver needs Gallium, the GLSL compiler, a C++ code generator and a new winsys (a second code base larger than the driver, not testable with `make test`), would reuse nothing proven above the core, and reports GL 3.3, which rule 1 cannot cover. The ICD shell stays behind a narrow interface, so a Mesa port could still replace `gl/`. |
| 2026-11-15 | <a id="2026-11-15-give-up-leave"></a>**A failed native mode set never deactivates the core channel on the way to the VBIOS**: give-up B re-initialises without a mode and releases LEAVE (`core/disp/design.md` section 16). | The VBIOS cannot set a mode from a deactivated channel (4F02h answers 014F). |
| 2026-11-15 | <a id="2026-11-15-vertex4-cpu"></a>**`glVertex4` with w other than 1 is divided on the CPU**; a program-key bit for it waits until a program needs it. | The generators take the input w as 1 (Direct3D's rule), and none of the target games calls it. |
| 2026-11-16 | <a id="2026-11-16-checkpoint-dropped"></a>**Gate 8.4 without the multiplayer `checkpoint` timedemo.** | Its patch is not on the owner's disc; the single player is enough. |
| 2026-11-16 | <a id="2026-11-16-8800gt-research"></a>**A GeForce 8800 GT beside card B researched, not scheduled** (`docs/plans/8800gt.md`). | The owner asked whether the card fits the reference host's second slot; the answer (yes, with changes to card selection and the context program) is kept as a plan. |
| 2026-11-17 | <a id="2026-11-17-ut-flicker-accepted"></a>**Unreal Tournament's black light-source flicker accepted** at gate 8.7. | The measurements put it in the game's own lightmap uploads; it is a Direct3D title anyway. |
| 2026-11-17 | <a id="2026-11-17-gl-perf-stopped"></a>**The OpenGL performance plan stopped after GP1.** | *"Performance is sufficient"* (the owner): Quake III `demo four` at 285-290 fps, the UT2003 demo's OpenGL fly-by at 197 fps against Direct3D's 249. |
| 2026-11-18 | <a id="2026-11-18-phase8-done"></a>**Phase 8 done for the first release**; gates 8.6 and 8.8 wait for their games. | Gates 8.0-8.5, 8.7 and 8.9 passed; the remaining games are not supplied. |
| 2026-11-18 | <a id="2026-11-18-rung3-off"></a>**Rung 3 of the display recovery ladder (the PDISPLAY reset) stays off.** | M1: the reset frees a core channel busy for good (0x610200 `8f0d0008` to `48000008`); M2: a native set after it fails (RESERVED_METHOD) until a POST brings the engine back. |
| 2026-11-18 | <a id="2026-11-18-quake2-320"></a>**Quake 2's 3.20 point release executable** (no CD check) with the retail 3.14 renderer counts for gate 8.5. | The test PC runs the game without its CD; the owner's OK the same day. |
| 2026-11-18 | <a id="2026-11-18-version"></a>**One version source**, `core/include/nv50core/version.h` (0.9.0), checked against the INF and the user documents in `make test`; the downgrade prompt over development builds (`NV50.DRV` 4.0.2.0 to 0.9.0.0) is accepted. | One number for every binary, the kit and the documents. |
| 2026-11-18 | <a id="2026-11-18-dx90c-recommended"></a>**DirectX 9.0c is recommended, not required.** | The VM and the fresh-install test ran 9.0c, the test PC 9.0a; nothing older was tried. |
| 2026-11-18 | <a id="2026-11-18-nvagent-split"></a>**The remote-control tools leave the kit and the repository**: the agent, its input-injection VxD and their check moved to their own repository, nvagent, and the kit no longer carries them; `tools/remote/nvremote.py` is a shim. | The graphics driver contains no networking or remote-control code, and the kit should not either. |
| 2026-11-19 | <a id="2026-11-19-minivdd"></a>**A mini-VDD in nv50core.vxd** (the plan of that day, replacing the unbuilt one of 2026-11-08): the release before the VBIOS, `DosSecond`, `DosFlip`, `DosRetrace` and `LfbWC` built and on by default (`MiniVDD` 1). | Two defects on the test PC: the second screen did not show the DOS program, and about one unsynchronised flip in 4000 showed a frame from a mixed display start. The trap costs under 0.5 % of the CPU at 60 flips a second and only DOS programs in VBE modes pay it. |
| 2026-11-19 | <a id="2026-11-19-cr11-retrace"></a>**The longer retrace bit through CR11, not a trap of port 3DAh.** | The trap cost Duke Nukem 3D 82000 traps a second on the test PC; CR11 makes the card hold the bit 15 lines with nothing trapped. |
| 2026-11-19 | <a id="2026-11-19-lfbwc-pat"></a>**Write-combining for the VBE framebuffer through PAT where MTRR.VXD refuses.** | MTRR.VXD refuses in the VM and on the test PC (status c0000001, a firmware range over f0000000-ffffffff); PAT on the VxD's mapping holds under an uncached MTRR. |
| 2026-11-19 | <a id="2026-11-19-roadmap"></a>**The roadmap after 0.9.0**: stabilisation and compatibility; full OpenGL 1.1 with acceptable exceptions; the GeForce 8800 GT; the shadow framebuffer for DOS games (`docs/roadmap.md`). | 0.9.0 is complete; these are the next steps. |
| 2026-11-19 | <a id="2026-11-19-docs-restructure"></a>**The documentation restructured**: README, design.md and history.md per folder; facts live once; one open list (`docs/open-points.md`); executed plans folded into the design documents and archived under `docs/history/plans/`; the gate log in `docs/gates.md`; the hardware log in `docs/hw/history.md`; the reference machines in `docs/reference-setup.md` under neutral names. | An approachable, predictable structure, without losing hard-won facts. |
| 2026-11-20 | <a id="2026-11-20-gl11-plan"></a>**The rest of OpenGL 1.1 by a plan** (`docs/history/plans/gl11-plan.md`): evaluators, selection and feedback, line and polygon stipples and logic operations are implemented, no longer acceptable exceptions; the exceptions are colour-index rendering, the accumulation buffer, `glMaterial` inside `glBegin`/`glEnd`, texture borders and possibly `GL_POLYGON_SMOOTH`. Decided without the owner, for review. | The 3D class has the stipple, logic-operation and edge-flag units (Mesa's nv50 driver uses them); NeHe lesson 32 needs selection; evaluators are a CPU loop through existing entries. A colour-index or accumulation buffer would need pixel formats of their own, which change what `ChoosePixelFormat` and the games' scoring pick. |
| 2026-11-21 | <a id="2026-11-21-gl11-complete"></a>**OpenGL 1.1 complete, with exceptions** (`gl/design.md` section 12): colour-index rendering (E1: no colour-index pixel format, the state kept and answered), the accumulation buffer (E2: no pixel format has one; `glAccum` `GL_INVALID_OPERATION`), `glMaterial` inside `glBegin`/`glEnd` (E3: the value at `glEnd`), texture borders (E4: accepted, the border texels dropped), pixel rectangles not textured by the program's units (D1) and their depth and stencil forms written by the CPU without a colour fragment (D2); `GL_POLYGON_SMOOTH` drawn (E5 not needed). Taken without the owner, for review: these exceptions; the limits (list nesting 64, stack depths 16, pixel maps 256, evaluator order 30, name stack 64, lines to 10 and points to 64); `GL_VERSION` stays "1.1.0"; `glClear` clears nothing in selection and feedback (Mesa's behaviour); `glGetTexImage` applies no pixel transfer (GL 1.1 6.1.4, where the plan's table said otherwise). | Every program on the approved list runs without a stub; an accumulation or colour-index buffer would need pixel formats of their own, which change what `ChoosePixelFormat` and the games' scoring pick. |
| 2026-11-22 | <a id="2026-11-22-gl121"></a>**OpenGL 1.2.1, with exceptions X1 and X2** (`gl/design.md` section 12; branch `gl13`): the imaging subset not offered (X1: optional in 1.2; `GL_EXT_blend_*` rows if a game asks), 3D texture borders as E4 (X2). Taken without the owner, for review: X1; `GL_MAX_3D_TEXTURE_SIZE` 512, `GL_MAX_ELEMENTS_VERTICES` 32768 and `_INDICES` 65536; `GL_EXT_texture3D` and `GL_EXT_separate_specular_color` added to `GL_EXTENSIONS`; the string "1.2.1"; `glCopyTexSubImage3D` by the read-back path only; 3D textures filtered isotropically. | The owner's climbing rule (`docs/roadmap.md` item 2) with 1.1 complete; no tested program needs the imaging subset or compares the version. |
| 2026-11-23 | <a id="2026-11-23-gl130"></a>**OpenGL 1.3.0, exceptions X1-X5** (`gl/design.md` section 12; branch `gl13`): X1 the imaging subset not offered, X2 3D texture borders as E4, X3 no specific compressed format (the API to GL 1.3's letter with an empty format table), X4 no multisample buffer (the state kept without effect, the tab's forced FSAA invisible to GL), X5 `GL_CLAMP_TO_BORDER` samples the border colour, not border texels. Taken without the owner, for review: X3 (S3TC still parked), X4 (no multisample pixel formats, no `WGL_ARB_*` extensions), `GL_ARB_texture_env_dot3` and `GL_ARB_texture_border_clamp` added to `GL_EXTENSIONS` (482 bytes) and `GL_EXT_packed_pixels`, `GL_ARB_transpose_matrix`, `GL_ARB_texture_env_add`, `GL_SGIS_texture_edge_clamp`, `GL_EXT_texture_env_dot3`, `GL_ARB_texture_compression`, `GL_ARB_multisample` not added; the string "1.3.0"; a cube map's `GL_REPEAT` and `GL_CLAMP` kept at the face's edge. | The climbing rule with 1.2.1 complete; no tested program asks for a compressed format, a multisample format or a 1.3 core entry. |
| 2026-11-23 | <a id="2026-11-23-s3tc-msaa"></a>**S3TC and multisample pixel formats for OpenGL**, decided by the owner, on two stacked branches: `gl-s3tc` (from `gl13`) and `gl-msaa` (from `gl-s3tc`), each from its plan (`docs/history/plans/s3tc-plan.md`, `docs/history/plans/msaa-plan.md`). The accumulation buffer stays out. | The owner's answer to the two questions the 1.3.0 entry left open; the owner reviews all branches together on the test PC. |
| 2026-11-23 | <a id="2026-11-23-s3tc-built"></a>**S3TC built** (branch `gl-s3tc`; `gl/design.md` sections 5, 7, 12). Taken without the owner, for review: D1, the driver encodes images given uncompressed into S3TC levels (its own integer encoder, red, green and blue weighted 3:4:2, a partial block filled with the level's texels repeated); D2, `GL_COMPRESSED_RGB` and `GL_COMPRESSED_RGBA` compress as RGB DXT1 and DXT5; D3, `GL_S3_s3tc` offered; D4, the extension string's bound 1024 bytes (552 used); D5, the compression hint not followed; D6, `glGetTexImage` and the models decode as the card does; D7, 1D, 3D and bordered S3TC images stored uncompressed; D8, no DXT2/4, sRGB, 3D or other compressed formats; the extension's block rule taken literally, its (0, 0) exception included; the encoder's quality target 1.1 times libtxc_dxtn's error; the component sizes 4. | The owner's decision of the same day; what the drivers of the time did and Mesa does, measured on the card. |
| 2026-11-23 | <a id="2026-11-23-msaa-built"></a>**Multisample pixel formats built** (branch `gl-msaa`; `gl/design.md` sections 6, 7, 9, 12). Taken without the owner, for review: P-D1, the formats with samples after the plain ones with their twins' descriptors (`GlMsFormats` = 0 offers the plain three); P-D2, 2x, 4x and 8x; P-D3, a format's samples win over the tab's forced FSAA; P-D4, the WGL functions in gl32 over gl/'s rows, working with no context; P-D5, `WGL_NUMBER_PIXEL_FORMATS_ARB` the ICD's count; P-D6, `wglChoosePixelFormatARB`'s order Mesa's; P-D7, only `WGL_EXT_swap_control` of the WGL names in `GL_EXTENSIONS`; P-D8, the coverage mask the lowest floor(v N) samples; P-D9, attributes claiming no more than the descriptor; P-D10, a level that does not fit falls back; P-D11, resolves, reads and pixel writes as forced FSAA's; P-D12, no accumulation buffer. The deviations: square points under multisampling, a fractional zoom's pixels taking their centre's group, pixel rectangles' depth and stencil in every sample, the clear's mask not measured. | The owner's decision of 2026-11-23; Mesa's ICD and the drivers of the time order and choose formats so; measured on the card. |
| 2026-11-25 | <a id="2026-11-25-tex4"></a>**Four texture units for OpenGL** (`GL_MAX_TEXTURE_UNITS` 4, branch `gl14`, its plan's WP9). | The owner's answer to the plan's open question D13: the engines of 2003-2004 use four units where offered (UT2003's renderer up to eight), the hardware and the generators already do eight for Direct3D; four keeps the immediate-mode layout small. |
| 2026-11-25 | <a id="2026-11-25-gl-signoff"></a>**The OpenGL branches signed off by the owner and in `main`**: `gl11` (GL 1.1), `gl13` (1.2.1, 1.3.0), `gl-s3tc` (S3TC), `gl-msaa` (multisample pixel formats) with the decisions their entries list as taken without the owner (2026-11-21 to 2026-11-25), `main` fast-forwarded to `gl-msaa`. | The owner played the Serious Sam demos and Soldier of Fortune II on the reference VM: "The existing branches appear all to work. So hereby signed off." |
| 2026-11-25 | <a id="2026-11-25-late-copy"></a>**The vsync copy goes just after a blank its poll stepped over**: within the first sixteenth of the frame's lines past the blank the swap copies at once, which can tear that top sixteenth of the picture for one refresh, instead of showing the old frame a whole refresh more (`gl/design.md` section 6). Taken without the owner, for review; a wait for the blank on the GPU (a vertical-blank interrupt releasing a semaphore) stays open. | The owner's "frame rate dips" in the Serious Sam TSE demo with vsync were mostly such misses (up to 0.44 % of the frames, one every four seconds); with the late copy 0.02 to 0.04 % (`docs/compat.md` "The Serious Sam demos: the revolver's flash and the dips"). |
| 2026-11-25 | <a id="2026-11-25-gl14"></a>**OpenGL 1.4**, decided by the owner, on branch `gl14` (from `gl-msaa`), from its plan `docs/history/plans/gl14-plan.md`: every feature of 1.4 built, `GL_VERSION` "1.4.0" after the plan's exit criteria, and twenty extension names of 1.4's features reported, each by rule 1. OpenGL 1.5 and the ARB program extensions stay out. | OpenGL 1.3, S3TC and the multisample pixel formats are complete; the games of 2001-2004 ask for 1.4's features by their extension names (point parameters, secondary colour, fog coordinate, the crossbar: `docs/compat.md`), and the owner wanted the step. |
| 2026-11-27 | <a id="2026-11-27-gl140"></a>**OpenGL 1.4.0** (branch `gl14`; `gl/design.md` sections 5, 7, 12). Taken without the owner, for review, as built: D1, the imaging subset narrowed to 1.4's blend colour and equations, `GL_ARB_imaging` not reported; D2, no point fade; D3, point attenuation by the generators' Direct3D formula, the CPU's size where the attenuation is (1, 0, 0); D4, the secondary colour as Direct3D's specular colour; D5, the fog coordinate used as it is (`FFVS_FOGEYE_COORD`); D6, a 72-byte wide vertex layout (104 bytes with four units' coordinates); D7, depth textures as 32-bit floats; D8, the compare function `GL_LEQUAL`/`GL_GEQUAL` only; D9, `glGetTexImage` of depth by `GL_ARB_depth_texture`'s 6.1.4 (changed after the review: 1.4's own letter refuses `GL_DEPTH_COMPONENT`); D10, the sampler's compare (four compares weighted under `GL_LINEAR`); D11, the reference clamped by the program; D12, mipmap generation by the 2D engine's 2:1 reduction where it is exact, the CPU's box filter otherwise; D13, replaced by the owner's four units (`GlTexUnits` bounds them); D14, a crossbar source that is off reads (0, 0, 0, 1); D15, every feature by its row or the version. Nineteen names added to `GL_EXTENSIONS` (984 bytes, 43 names); `GL_IBM_texture_mirrored_repeat` held back, since Unreal Tournament 436 and Deus Ex fault with the 1015-byte string; a secondary colour array of size 4 accepted. | The owner's decision of 2026-11-25 (1.4, four units); what the specification allows and Mesa does, measured on the card (H1-H8). |
| 2026-11-29 | <a id="2026-11-29-rcagent"></a>**The remote-control tools follow their repository's rename to RCAGENT**: nvagent, nvinput.vxd and nvremote.py became rcagent, rcinput.vxd and rcremote.py (version 1.1.0, a new wire magic, so old and new client and agent do not talk); `tools/remote/rcremote.py` is the shim, `nvremote.py` stays as its old name for old scripts; the reference VM and the test PC run rcagent. The open point on nvagent's `wait` hanging while a full-screen game runs (2026-11-23) closed without a trace: the owner takes the hang to come from elsewhere, and rcagent does not track it. | The agent's repository went public under the new name; older records keep the old names. |
| 2026-11-30 | <a id="2026-11-30-readback-sysmem"></a>**Read-backs through a buffer in system memory**: the OpenGL ICD keeps a 2 MiB pinned, contiguous, snooped buffer in system memory per process, and M2MF copies into it every band the CPU reads back (`gl/design.md` section 3). Without contiguous pages the CPU reads the VRAM staging buffer through BAR1, as the fallback. Taken without the owner, for review. | A CPU read of VRAM through BAR1 is one uncached bus read (`docs/hw/card.md` "MMIO quirks"): every read-back cost a hundred times or more what it costs through system memory (`gl/design.md` section 11), and Paul's Projects' shadow-map demo drew 9 frames a second on its 8-bit path (`docs/compat.md` "The OpenGL programs at GL 1.4.0"). |
| 2026-11-30 | <a id="2026-11-30-genmip-footprint"></a>**Mipmap generation after a sub-image remakes only its footprint**: on the CPU's path (luminance-alpha, 3D, S3TC) a face keeps a record of its last whole chain from a base level of 16384 texels or more, with its levels of 1024 texels or fewer in process memory (at most 8 KiB a face). A sub-image into the base level then remakes in each level only the texels that change, the same bytes as the whole chain. Any other write into the face drops the record, and the whole chain runs when the footprint is more than half of the base level (`gl/design.md` section 5, "Mipmap generation"). Taken without the owner, for review. | The whole chain from a read-back of the base level cost milliseconds for a 16 x 16 sub-image into a 1024 x 1024 texture, tens of milliseconds in S3TC, which a program that updates a texture every frame pays every frame. Keeping the small levels spares the read-back the texels they need. |
| 2026-12-01 | <a id="2026-12-01-taa"></a>**Transparency antialiasing, off by default** (the plan `docs/history/plans/transparency-aa-plan.md` section 9, the owner's answers): alpha to coverage for alpha-tested draws into a target with samples, Direct3D and OpenGL, switched by a checkbox of its own on the GeForce page ("Transparency antialiasing") and `nvset taa on\|off`. The switch is bit 0 of the settings' `flags`, with no API version bump, and the owner judges the variants by capture pairs. | The owner's request: cutout foliage and fences stay a staircase under multisampling, as on NVIDIA's GeForce 7 driver before its "transparency multisampling". An add-on that changes how every alpha-tested draw looks is opted into. |
| 2026-12-02 | <a id="2026-12-02-taa-sharpened"></a>**Transparency antialiasing is alpha to coverage of the alpha sharpened by its derivatives, at 4x and 8x, and nothing else** (`hal32/design.md` section 15, `gl/design.md` section 6): the alpha test is replaced, not kept, and never at 2x. The pixel program remaps the alpha around the test's reference with its width from the alpha's derivatives. `TaaVariant` stays a registry-only switch for comparison (2, the plain alpha) and debugging (3, a constant width), absent or any other value the default. Keep and the blending bit are removed. | The owner from TA5's and TA5b's capture pairs: replace over keep, 2x too coarse (three levels dithered over 2 x 2 pixels), the dither inside partly transparent texels unwanted, then "Sharpened by slope looks best to me in all cases", and the checkbox chooses between off and that. The switch stays only while it costs no maintenance (the lead). |
| 2026-12-03 | <a id="2026-12-03-gates-on-demos"></a>**Gates 8.6 and 8.8 pass on the games' demos** (`docs/gates.md`): the demos' runs in the reference VM and on the test PC stand for the gates' games, and the criteria they did not cover (ten minutes of play, timedemos, Serious Sam's benchmark reports, each extension off) are not run. | The owner: the demos worked well, a robust standards-compliant driver is the baseline, and game-related problems are fixed when someone reports them. There are too many games to test them all. |
| 2026-12-03 | <a id="2026-12-03-no-accum"></a>**The accumulation buffer stays exception E2** (`gl/design.md` section 12): no pixel format has one. | The owner. A buffer needs new pixel formats, which would change what `ChoosePixelFormat` and the games' own scoring pick (`docs/history/plans/gl11-plan.md` 2, E2). |

## Overturned and parked

Ideas that were part of the design or the plan at some point and are not
any more, or are parked for later. The texts of the time are in
`docs/history/` (the design of 2026-11, `DESIGN-2026-11.md`; the roadmap
of 2026-11, `roadmap-2026-11.md`; the executed plans, `plans/`).

- **Phase 7, the full DirectX 9 interface** (shader models 2.0 and 3.0,
  multiple render targets, queries, instancing, the DX9 DDI): dropped
  2026-11-07 (decision log). The front end still decodes sm2 and sm3
  tokens and refuses them. Far Cry 1.3x and early Half-Life 2 builds were
  its candidate games; no longer needed. Dropped with it:
  - the DX9 SDK sample set planned for the phase (DX9 SDK of October 2004
    or earlier, Windows 98-compatible): HLSLWithoutEffects, Instancing,
    HDRLighting (fp16), ShadowMap, PixelMotionBlur, MultiRenderTargets
    (CubeMapGS is DX10 and was skipped);
  - the DX9 query response protocol through DrawPrimitives2
    (D3DDP2OP_RESPONSEQUERY 88, RESPONSECONTINUE 87, the response buffer
    written over the command buffer, its size in dwErrorOffset),
    documented from Microsoft's DDI pages on 2026-10-30 for a DX9-level
    driver and never observed; archived as `docs/history/dp2-responses.md`;
    and the 3D class's sample counter as the query source (OpenGL plan
    U17);
  - the DDI questions that matter only to a DX9-level driver
    (`docs/ddi/questions-settled.md` 2, 3 (DX9 part), 8, 9 (DX9 part),
    10, 11, 12 (DX7-level part), 14 (169, 196, 197), 17 (DX9 part));
  - the NV50 backend's sm2/sm3 notes (the former
    `shader/backend/nv50/design.md` section 7): control flow as LIR basic
    blocks with NV50 `bra`, `joinat`/`join`, `prebrk`/`brk`, `call`/`ret`
    (envytools g80.c `tabc`), liveness across blocks in `ra.c`, the
    first-use loads moved to the entry block; predication through `$c`
    registers; derivatives through `quadop` (Mesa `emitQUADOP`) with
    quadon/quadpop handling for implicit-LOD texturing in divergent flow;
    `texbias`/`texlod` for texldb/texldl only after Mesa's quad split by
    value (`handleTXB`/`handleTXL`); MRT, VPOS/VFACE (Mesa's
    `SV_POSITION`/`SV_FACE` handling), relative input/output addressing
    and constants relative to `aL` (address registers), vertex texture
    fetch (`texlod` in vertex programs).
- **Mesa as the OpenGL implementation.** The design said "an OpenGL ICD
  through Mesa's nv50 driver on the same core" until 2026-11-15; replaced
  by the native GL 1.1 subset (decision log 2026-11-15). Mesa remains the
  reference for every hardware method sequence. Considered and not taken
  with it: a replacement `opengl32.dll` as a fallback (not needed:
  OPENGL32.DLL loads ICDs) and an MCD (rejected: software T&L, no
  multitexture).
- **vmdisp9x's vesamini as a VBE reference desktop.** It runs on the GTS
  250 once its Open Watcom build's NE fixup is corrected (2026-11-01,
  `docs/toolchain.md`), but Windows never finishes shutting down with it
  on the G92, so no VM snapshot keeps it (2026-11-01). VBEMP is the VBE
  reference, and nv50.drv's own VBE path replaced it in the driver.
- **The gl-perf steps after GP1** (`GL_NV_vertex_array_range`, the HAL's
  copy and kept bindings, GP1b to GP7): not built, stopped 2026-11-17;
  the plan is archived for a later need. In detail: the clock reads
  (GP1b), the kick threshold sweep and an early first kick (GP4), the
  bindings kept (GP3), the SSE2 copy (GP2), `GL_NV_vertex_array_range`'s
  design and build (GP5, GP6), the state-path items (GP7); flips instead
  of the swap's copy (O9). Rejected outright: a cache of client-array
  copies (O7, not safe), `glFinish` returning early (O10, not GL), an index
  buffer through IB entries (O8, below 1 %). The OpenGL plan's target of
  "within 20 % of the Direct3D results" for Unreal Tournament 2003 was
  not pursued further.
- **S3TC for OpenGL** (OpenGL plan D6): parked from 2026-11-15 (the UT2003
  demo ran without it with a warning, and Wolfenstein's configuration
  had compressed textures off); taken up again and built on 2026-11-23
  (decision log "S3TC and multisample pixel formats for OpenGL", "S3TC
  built").
- **Rung 3 of the display recovery ladder, the PDISPLAY reset**: off since
  M1/M2 on 2026-11-18 (decision log). `nv50tool disp-reset` keeps it as
  a tool; whether the VBIOS's display scripts alone bring the engine back
  after it is not measured.
- **The trap of port 3DAh** for a longer retrace bit (`DosRetrace`
  answering bit 3 for 16 lines): built, then replaced by CR11 on
  2026-11-19 (decision log): Duke Nukem 3D read the port 82000 times a
  second and its sound fell 200 ms behind.
- **The display start committed by six port writes** guarded at line 480
  (the first `DosFlip`, 2026-11-19): a whole wrong picture still showed
  now and then on the test PC; replaced the same day by two dword stores
  into the CRTC mirror (0x61940c, 0x619434) (`docs/hw/display.md` "The
  display start written as one").
- **The first held-byte rule of `DosFlip`** (one 2 ms time-out by the
  clock, then every write passed through for the session): it switched
  the protection off 4.6 s into Duke Nukem 3D on the test PC; replaced
  the same day by the rule on the VM's own execution time (30 ms of it,
  three times in a row; `vxd/design.md` "The mini-VDD").
- **Serving INT 10h 4F07h in the driver** (to avoid the BIOS's two-frame
  wait): considered on 2026-11-19 and not built: Duke Nukem 3D does not
  call it, a hook does not reach the protected-mode interface's copy, and
  a ring-0 wait would hold up the game's timers. Parked.
- **MTRR.VXD for the VBE framebuffer**: refused on every machine tried;
  PAT does the job (decision log 2026-11-19).
- **The mini-VDD plan of 2026-11-08** in the modeset plan ("DOS boxes on
  bare metal: the mini-VDD plan"): never built; replaced by the mini-VDD
  plan of 2026-11-19. Its routes (programming the VBIOS's VGA head state
  ourselves; a nested V86 INT 10h mode 3 from PRE_HIRES_TO_VGA) were not
  needed: the release in PRE_HIRES_TO_VGA suffices.
- **The shadow framebuffer for DOS games**: parked in the stabilisation
  list and the mini-VDD plan as "a DOS game's uneven pacing", designed on
  2026-11-19 (`docs/plans/shadowfb-plan.md`), now roadmap item 4.
- **A typed VRAM heap** for Z16/Z24S8 and bank-swizzled kinds: dropped
  2026-11-10 with the Z32_FLOAT rule.
- **Release policy FULL as the first DOS-box release** (2026-11-08):
  deactivating our core channel before the VBIOS took over left the VBIOS
  unable to set a mode (4F02h answered 014F, the DOS box crashed, the
  shutdown went dark). Replaced the same day by LEAVE (quiet the engine,
  keep the channel and the memory); FULL stays for experiments
  (`docs/hw/display.md` "The VBIOS takes a running core channel").
- **"Channel off, scanout on"** (deactivating the core channel and
  keeping the picture, as the VBIOS's own state looks): not reachable;
  deactivation blanks the heads (measured 2026-11-08, `docs/hw/display.md`
  "The core channel").
- **One-head output choices**: API 7's AUTO/TMDS/DAC/CLONE outputs,
  `SYSTEM.INI` `Outputs=` (DAC, SOR, or both on one head) and
  `ScalingMode`, and the tab's "Automatic / Digital / Analog / Both":
  replaced by the display policy (ports, a primary, a second screen on
  head 1; API 9) on 2026-11-08.
- **An HDMI EDID emulator** between the cable and the capture device (a
  purchase) and **probing NVIDIA's INT 10h OEM display selection 4F14**:
  considered on 2026-11-08 before the capture stream finding, dropped;
  not needed once the capture stream is open before the card's POST.
- **The view-only rescale** (a scaling change without a full mode set,
  tab plan 2.5): dropped 2026-11-08; a scaling change sets the mode again
  in full (`NV50_MODE_SETF_VIEW_ONLY` stays reserved).
- **The instance-memory carve-out of 32 MiB at VRAM 0x3df00000 with BAR3
  mapped linearly onto it** (until 2026-11-15): BAR3 + 16 MiB, every VBE
  mode's PhysBasePtr, was instance memory, so DOS LFB modes gave no
  signal. Since 2026-11-15 the carve-out is 16 MiB at 0x3ef00000 and
  BAR3's upper half aliases VRAM 0 (`docs/hw/display.md` "Framebuffer
  address").
- **A 16 MiB native scanout window** (2026-11-08 to 2026-11-15): 32 MiB
  since, so three 1920x1200x32 flip buffers fit (`docs/hw/display.md`
  "Framebuffer placement").
- **Display-side flips** (an EVO base channel with a semaphore, or the
  start written from the vertical-blank interrupt): not built; the
  FLIP_LEAD pacing made them unnecessary (2026-11-09/10).
- **The driver tab's gamma slider** (tab plan T7): not built; gamma ramps
  come from the applications.
- **`fps_div`**, the frame limit at fractions of the refresh (1/1 to
  1/4): retired 2026-11-10 for `fps_max` (`hal32/history.md`).
- **A software fallback for mixed cursor shapes**: not needed; the
  engine's XOR composition is GDI's model exactly (modeset plan, M8).
- **Golden images from Windows XP** with NVIDIA's driver on the same card:
  planned in the design, never needed; pictures are judged against the
  software device, the runtime's emulation and captures.
- **The multiplayer `checkpoint` timedemo** in gate 8.4 and **`gltest
  mtex4`** in gate 8.9: dropped (the patch is not on the owner's disc;
  two texture units are reported, so the group does not exist).
- **Texture units 3 and 4 and `GL_EXT_secondary_color`** for OpenGL: not
  built; two units suffice for the games run (roadmap item 2 lists them
  as "not planned unless a game needs them").
- **The shader backend's reason for `add.sat`**: the choice came from a
  PTX-based assumption that G92's saturate flushes NaN. It does not; the
  form stays because it costs the same and is right on GT200.
- **The live design document on claude.ai** ("NV50 Win98 Native Driver:
  Design" with its "Environment setup" tab): the starting point of the
  design; since 2026-11-13 a snapshot of the repository's design, its
  environment tab superseded by `docs/environment.md`. Whether it is
  refreshed or retired is the owner's call; nothing depends on it.
- **The owner's machines as "the host" in the design**: the design named
  the development rig and the bare-metal PC by their parts; since
  2026-11-19 they are "the reference host" and "the test PC", described
  in `docs/reference-setup.md`, and the design names no machine.
- **The remote-control tools in the kit**: removed 2026-11-18 (decision
  log).
