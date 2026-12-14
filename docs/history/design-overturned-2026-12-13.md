
## Overturned and parked

Ideas that were part of the design or the plan at some point and are not
any more, or are parked for later. The texts of the time are in
`docs/history/` (the design of 2026-11 in `DESIGN-2026-11.md`, the
roadmap of 2026-11 in `roadmap-2026-11.md`, the executed plans in
`plans/`).

- **Phase 7, the full DirectX 9 interface** (shader models 2.0 and 3.0,
  multiple render targets, queries, instancing, the DX9 DDI): dropped
  2026-11-07 (decision log). The front end still decodes sm2 and sm3
  tokens and refuses them. Far Cry 1.3x and early Half-Life 2 builds were
  its candidate games, no longer needed. Dropped with it:
  - the DX9 SDK sample set planned for the phase (DX9 SDK of October 2004
    or earlier, Windows 98-compatible): HLSLWithoutEffects, Instancing,
    HDRLighting (fp16), ShadowMap, PixelMotionBlur, MultiRenderTargets
    (CubeMapGS is DX10 and was skipped).
  - the DX9 query response protocol through DrawPrimitives2
    (D3DDP2OP_RESPONSEQUERY 88, RESPONSECONTINUE 87, the response buffer
    written over the command buffer, its size in dwErrorOffset),
    documented from Microsoft's DDI pages on 2026-10-30 for a DX9-level
    driver and never observed, archived as `docs/history/dp2-responses.md`,
    and the 3D class's sample counter as the query source (OpenGL plan
    U17).
  - the DDI questions that matter only to a DX9-level driver
    (`docs/ddi/questions-settled.md` 2, 3 (DX9 part), 8, 9 (DX9 part),
    10, 11, 12 (DX7-level part), 14 (169, 196, 197), 17 (DX9 part)).
  - the NV50 backend's sm2/sm3 notes (the former
    `shader/backend/nv50/design.md` section 7): control flow as LIR basic
    blocks with NV50 `bra`, `joinat`/`join`, `prebrk`/`brk`, `call`/`ret`
    (envytools g80.c `tabc`), liveness across blocks in `ra.c`, the
    first-use loads moved to the entry block. Predication through `$c`
    registers. Derivatives through `quadop` (Mesa `emitQUADOP`) with
    quadon/quadpop handling for implicit-LOD texturing in divergent flow.
    The `texbias`/`texlod` forms for texldb/texldl only after Mesa's quad
    split by value (`handleTXB`/`handleTXL`). MRT, VPOS/VFACE (Mesa's
    `SV_POSITION`/`SV_FACE` handling), relative input/output addressing
    and constants relative to `aL` (address registers), vertex texture
    fetch (`texlod` in vertex programs).
- **Mesa as the OpenGL implementation.** The design said "an OpenGL ICD
  through Mesa's nv50 driver on the same core" until 2026-11-15. It was
  replaced by the native GL 1.1 subset (decision log 2026-11-15). Mesa
  remains the reference for every hardware method sequence. Considered
  and not taken with it: a replacement `opengl32.dll` as a fallback (not
  needed: OPENGL32.DLL loads ICDs) and an MCD (rejected: software T&L, no
  multitexture).
- **vmdisp9x's vesamini as a VBE reference desktop.** It runs on the GTS
  250 once its Open Watcom build's NE fixup is corrected (2026-11-01,
  `docs/toolchain.md`), but Windows never finishes shutting down with it
  on the G92, so no VM snapshot keeps it (2026-11-01). VBEMP is the VBE
  reference, and nv50.drv's own VBE path replaced it in the driver.
- **The gl-perf steps after GP1** (`GL_NV_vertex_array_range`, the HAL's
  copy and kept bindings, GP1b to GP7): not built, stopped 2026-11-17.
  The plan is archived for a later need. In detail: the clock reads
  (GP1b), the kick threshold sweep and an early first kick (GP4), the
  bindings kept (GP3), the SSE2 copy (GP2), `GL_NV_vertex_array_range`'s
  design and build (GP5, GP6), the state-path items (GP7), flips instead
  of the swap's copy (O9). Rejected outright: a cache of client-array
  copies (O7, not safe), `glFinish` returning early (O10, not GL), an index
  buffer through IB entries (O8, below 1 %). The OpenGL plan's target of
  "within 20 % of the Direct3D results" for Unreal Tournament 2003 was
  not pursued further.
- **S3TC for OpenGL** (OpenGL plan D6): parked from 2026-11-15 (the UT2003
  demo ran without it with a warning, and Wolfenstein's configuration
  had compressed textures off). Taken up again and built on 2026-11-23
  (decision log "S3TC and multisample pixel formats for OpenGL", "S3TC
  built").
- **Rung 3 of the display recovery ladder, the PDISPLAY reset**: off since
  M1/M2 on 2026-11-18 (decision log). `nv50tool disp-reset` keeps it as
  a tool. Whether the VBIOS's display scripts alone bring the engine back
  after it is not measured.
- **The trap of port 3DAh** for a longer retrace bit (`DosRetrace`
  answering bit 3 for 16 lines): built, then replaced by CR11 on
  2026-11-19 (decision log): Duke Nukem 3D read the port 82000 times a
  second and its sound fell 200 ms behind.
- **The display start committed by six port writes** guarded at line 480
  (the first `DosFlip`, 2026-11-19): a whole wrong picture still showed
  now and then on the test PC. Replaced the same day by two dword stores
  into the CRTC mirror (0x61940c, 0x619434) (`docs/hw/display.md` "The
  display start written as one").
- **The first held-byte rule of `DosFlip`** (one 2 ms time-out by the
  clock, then every write passed through for the session): it switched
  the protection off 4.6 s into Duke Nukem 3D on the test PC. Replaced
  the same day by the rule on the VM's own execution time (30 ms of it,
  three times in a row: `vxd/design.md` "The mini-VDD").
- **Serving INT 10h 4F07h in the driver** (to avoid the BIOS's two-frame
  wait): considered on 2026-11-19 and not built: Duke Nukem 3D does not
  call it, a hook does not reach the protected-mode interface's copy, and
  a ring-0 wait would hold up the game's timers. Parked.
- **MTRR.VXD for the VBE framebuffer**: refused on every machine tried.
  PAT does the job (decision log 2026-11-19).
- **The mini-VDD plan of 2026-11-08** in the modeset plan ("DOS boxes on
  bare metal: the mini-VDD plan"): never built, replaced by the mini-VDD
  plan of 2026-11-19. Its routes (programming the VBIOS's VGA head state
  ourselves, a nested V86 INT 10h mode 3 from PRE_HIRES_TO_VGA) were not
  needed: the release in PRE_HIRES_TO_VGA suffices.
- **The shadow framebuffer for DOS games**: parked in the stabilisation
  list and the mini-VDD plan as "a DOS game's uneven pacing", designed on
  2026-11-19 (`docs/plans/shadowfb-plan.md`), now roadmap item 3.
- **A typed VRAM heap** for Z16/Z24S8 and bank-swizzled kinds: dropped
  2026-11-10 with the Z32_FLOAT rule.
- **Release policy FULL as the first DOS-box release** (2026-11-08):
  deactivating our core channel before the VBIOS took over left the VBIOS
  unable to set a mode (4F02h answered 014F, the DOS box crashed, the
  shutdown went dark). Replaced the same day by LEAVE (quiet the engine,
  keep the channel and the memory). FULL stays for experiments
  (`docs/hw/display.md` "The VBIOS takes a running core channel").
- **"Channel off, scanout on"** (deactivating the core channel and
  keeping the picture, as the VBIOS's own state looks): not reachable.
  Deactivation blanks the heads (measured 2026-11-08, `docs/hw/display.md`
  "The core channel").
- **One-head output choices**: API 7's AUTO/TMDS/DAC/CLONE outputs,
  `SYSTEM.INI` `Outputs=` (DAC, SOR, or both on one head) and
  `ScalingMode`, and the tab's "Automatic / Digital / Analog / Both":
  replaced by the display policy (ports, a primary, a second screen on
  head 1, in API 9) on 2026-11-08.
- **An HDMI EDID emulator** between the cable and the capture device (a
  purchase) and **probing NVIDIA's INT 10h OEM display selection 4F14**:
  considered on 2026-11-08 before the capture stream finding, dropped.
  Not needed once the capture stream is open before the card's POST.
- **The view-only rescale** (a scaling change without a full mode set,
  tab plan 2.5): dropped 2026-11-08. A scaling change sets the mode again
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
  start written from the vertical-blank interrupt): not built. The
  FLIP_LEAD pacing made them unnecessary (2026-11-09/10).
- **The driver tab's gamma slider** (tab plan T7): not built. Gamma ramps
  come from the applications.
- **`fps_div`**, the frame limit at fractions of the refresh (1/1 to
  1/4): retired 2026-11-10 for `fps_max` (`hal32/history.md`).
- **A software fallback for mixed cursor shapes**: not needed. The
  engine's XOR composition is GDI's model exactly (modeset plan, M8).
- **Golden images from Windows XP** with NVIDIA's driver on the same card:
  planned in the design, never needed. Pictures are judged against the
  software device, the runtime's emulation and captures.
- **The multiplayer `checkpoint` timedemo** in gate 8.4 and **`gltest
  mtex4`** in gate 8.9: dropped (the patch is not on the owner's disc.
  Two texture units are reported, so the group does not exist.)
- **Texture units 3 and 4 and `GL_EXT_secondary_color`** for OpenGL: not
  built. Two units suffice for the games run (the roadmap's OpenGL item
  of 2026-11 listed them as "not planned unless a game needs them").
- **The shader backend's reason for `add.sat`**: the choice came from a
  PTX-based assumption that G92's saturate flushes NaN. It does not. The
  form stays because it costs the same and is right on GT200.
- **The live design document on claude.ai** ("NV50 Win98 Native Driver:
  Design" with its "Environment setup" tab): the starting point of the
  design. Since 2026-11-13 a snapshot of the repository's design, its
  environment tab superseded by `docs/environment.md`. Whether it is
  refreshed or retired is the owner's call. Nothing depends on it.
- **The owner's machines as "the host" in the design**: the design named
  the development rig and the bare-metal PC by their parts. Since
  2026-11-19 they are "the reference host" and "the test PC", described
  in `docs/hardware.md`, and the design names no machine.
- **The remote-control tools in the kit**: removed 2026-11-18 (decision
  log).
