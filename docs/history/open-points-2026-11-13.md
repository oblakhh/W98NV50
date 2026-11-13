# Open points as of 2026-11-13 (archive)

Frozen copy of the open-points list as it stood when the documentation
was restructured, kept because code comments cite its sections
("OPENPOINTS.md section 2"). It is not maintained: the live list is
`docs/open-points.md`; findings recorded here as closed are in the
knowledge base (`docs/hw/`, `docs/ddi/`, `docs/compat.md`). The merged
branches on origin named in §1 were deleted on 2026-11-13.

Everything known to be open after phases 0 to 5, in one place (state of
2026-11-07, branch `p0-hw-bringup`). Each item names where its evidence
lives. When an item is closed, record the finding where the item says
(usually `docs/hw/STATUS.md`) and delete it here; new open points go
into the section of the phase they belong to.

Phases 0-5 are signed off (phase 5 on 2026-11-07). Before phase 6, in
the order set by the owner 2026-11-07 (DESIGN.md "Scope decision"): D7
(section 2), phase 6 up to the full DX8.1 feature level (vs 1.1, ps
1.1-1.4; sm 2/3 dropped), then native modesetting with scaling and clone
mode (VGA and the capture card in parallel), the driver tab (vsync, fan
mode, an fps limiter at fractions of the refresh rate, scaling),
stabilisation and compatibility, then OpenGL (section 6).

## 1. Decisions and actions for the owner

- **DESIGN.md is a living doc that has drifted** (docs/history/handover.md §9.1).
  *2026-11-13:* 18 suggestions laid in the live doc for the owner to
  accept or reject: the 2026-11-07 scope (DX8.1, phase 7 dropped,
  OpenGL wanted), the 256 MB VRAM rule and the repository name that
  only the export had, multisampling done, the C subset's real limits,
  and a "superseded, see docs/environment.md" note on the Fedora environment tab.
  The phased-plan diagram (a widget) still shows phase 7; it cannot be
  suggested and needs a direct edit. Re-export docs/DESIGN.md once
  they are decided.
- ~~**DDK-derived headers in `drv16/` and `vxd/`**~~ (docs/history/handover.md §9.2):
  done. Decided 2026-11-01 (our own), and so built: `drv16/ddi16/` and
  `vxd/vmm9x.h` were written fresh with SOURCES.md provenance; drv16
  keeps only vmdisp9x's MIT `.c` files with their notices
  (drv16/FORKED.md); nothing includes its `ddk/` headers (checked
  2026-11-13).
- ~~**The VBIOS image in git**~~ (docs/history/handover.md §9.3, §4.6): nothing to
  remove. No ROM image is in the history (every blob checked
  2026-11-13; ref/README.md still says ref/dumps would hold one, but
  none was ever added), and the repository is private. The one
  ROM-derived file is `core/tests/bios/gts250-scripts.txt`, a 20 KB
  listing of the init scripts (envytools' nvbios); before the
  repository goes public, swap it for the synthetic ROM test_bios
  already has.
- **Merged branches on origin** (`all-integ`, `p0-ddi-headers`,
  `p1-core-port`, `p1-simgpu`, `p4-shader-*`) can be deleted (docs/history/handover.md
  §9.5). Nothing of this branch is pushed.
- **Upstream bug reports to file** (`issues/`, gitignored):
  envytools rnndb CR0C/CR0D/CR35 and the G80 head raster position (ready);
  driverctl's files installed at / on Ubuntu (ready); Open Watcom 2
  `__segname("_TEXT")` dangling fixup in vmdisp9x's 16-bit drivers (ready);
  vesamini never finishing Windows shutdown on the G92 (draft: reproduce
  with an upstream Open Watcom 1.9 build first); QuickInstall's El Torito
  loader dividing by zero under SeaBIOS (ready).
- **The game list** (DESIGN.md open questions, `tests/games.md`): the
  owner's games are on the VM's games disk (E:, docs/environment.md §4); Unreal
  Tournament runs, Deus Ex hangs (section 2); the rest of the DX6/7 and
  the DX8 titles are still "to choose"; for phase 7, whether Far Cry 1.3x
  and early Half-Life 2 builds run on 98 SE without KernelEx
  (`docs/open-points.md`; 3DMark03 is confirmed, 3DMark05/06 are out).

## 2. Phase 5: Direct3D, fixed function (`hal32/d3d/`)

### Not implemented

- **D7: the DX8/DX9 runtime path**: done for DX8 applications
  (2026-11-07; hal32/README.md D7): DX8 caps and formats, vertex
  declarations over 16 streams, state blocks, projected textures;
  d3d8test 121/0; 3DMark2001 SE (5364), Max Payne 1 and 2, the UT2003
  demo and the 36 DX8.1 SDK samples run (tests/sdk/README.md,
  tests/games.md). Still open: UT2003's occasional frame drops (not
  measured), DX9 applications (the phase 6 plan's P6 check: does a
  DX8-level driver get their 1.x shaders, is GETD3DCAPS9 needed), the
  DX9 SDK samples. The original item: with the same fixed function
  (GetDriverInfo2 caps, the DX8 format list, DX8/DX9 DP2 tokens;
  `hal32/README.md` D7). Its DDI questions are open in
  `docs/ddi/open-questions.md`: items 1-5 and 7 (versions, GETDDIVERSION,
  caps queries per runtime, GUID order, the init entry's return value,
  SetInfo on mode changes), 8-9 and 11 (DX9 token details, vertex
  declarations, sampler encoding), 14-19 and 21 (DDI-only render states,
  lpdwRStates, buffer swapping, Clear paths, CreateSurfaceEx coverage,
  vertex/index buffers, lock flags), 22-23 (DX8 format list, Z formats),
  and `dp2-responses.md`'s RESPONSECONTINUE. Also open: does the 9.0c
  runtime accept a DX8-level `D3DCAPS8` driver, or must `D3DCAPS9` be
  there from the start (`docs/open-points.md`).
- **Colour keying in Direct3D** (D3DRENDERSTATE_COLORKEYENABLE, keyed
  textures; 2026-11-10, branch `op910`): the pixel programs discard
  stage 0's texels within the texture's source key (key `ckey`, the
  range from the surface local at every keyed draw, so SetColorKey after
  creation counts; hal32/README.md "Colour keying", FF.md section 6 item
  13 for stage 0 only and the filtered compare). The cap
  (D3DPTEXTURECAPS_TRANSPARENCY in the DX5-7 caps; DX8 has no such bit)
  is the branch's last commit. Open until the VM runs `d3dtest ckey` (the
  CK lines and the L3/L2 colour key lines) with 0 failures; if they fail,
  the caps commit is dropped. Also open: whether
  the runtime's video-memory copy of a managed texture carries the key
  (the `CK colour key, managed texture` line); COLORKEYBLENDENABLE (DX7,
  key texels blended as transparent black) is logged and not done, no
  COLORKEYBLEND cap; keys on bump or DXT textures are ignored (logged).
- **Lines**: drawn with the hardware's (GL) rules; D3D's last pixel
  (LASTPIXEL) and row choice differ in 11 pixels of d3dtest's line scene,
  reported as a known gap (STATUS.md D2, `hal32/README.md`).
- **Vertex blending**: `wMaxVertexBlendMatrices` is 0.
- **GPU clocks: the card stays at its boot clocks** (owner, 2026-11-09):
  core 400 / shader 810 / memory 400 MHz as the VBIOS sets them, not the
  3D level (760/1836/1150) NVIDIA's driver switches to; compatibility and
  stability first, the card is fast enough for Win98 games. Reclocking
  (core/shader PLLs from the VBIOS perf table; GDDR3 memory is the hard
  part, never reverse engineered for G92) is out of scope unless the
  owner reopens it. `nv50tool clocks` / CLOCKS_GET report the clocks.
- **Deus Ex hang (owner, 2026-11-09, again)**: the `SwitchToBgnd` and the
  release to the VBIOS at the end of the trace are the owner's
  Ctrl+Alt+Del *after* the hang (the screen capture in
  the capture of 2026-11-09 (not in the repository) is Windows' "System is busy
  waiting for the Close Program dialog" text screen), not something the
  game did; the trace's last HAL lines are the menu's flips, the loading
  itself never reached the HAL (no level texture was created). Not
  reproduced 2026-11-10 (4 loads of both saves, headless input, SB16 on,
  docs/hw/STATUS.md). Still open: what blocks the game's thread with the
  Win16 lock held in the owner's sessions (host keyboard and mouse through
  evdev, the owner at the analog monitor); next try with the owner
  present, the same save, with `UseSound=False` in DeusEx.ini and then
  with the host input detached (tools/vm/vm-input.sh).
- **Silent hang on the first native mode set after Linux nv50tool
  sessions** (2026-11-09): the guest stopped after nv50.drv's DriverInit
  with no VxD log line (rule 7 violated); one `nv50tool disp-init` on
  Linux cleared it. Stabilisation: every display-engine wait in the VxD
  path needs a timeout that logs the PDISPLAY state, and the engine
  should recover (fini + re-init) instead of hanging.
- **Stutter with vsync off in GPU-heavy D3D scenes** (owner, 2026-11-09:
  3DMark2001's fill-rate tests stutter visibly, scores unchanged). The
  HAL's flip log shows a bimodal rate of new display starts with vsync off:
  either ~one per refresh (60/s) or only 4-8/s per 600-flip window, in
  windows at ~90-110 flips/s (e.g. "600 in 5252 ms ... 18 starts
  written"). Not the D3D run-ahead: with it switched off the low windows
  stay; the pre-optimisation log of 2026-11-09 has one such
  window too (99.8 flips/s, 11.3 starts/s). DirectDraw flips are fine
  (ddtest vsync off: ~70 starts/s at 75 Hz). Mechanism (static analysis
  of hal32/flip.c, 2026-11-09 evening, not yet measured): under latest
  wins a Flip whose target is queued (the last start not taken yet) or is
  the start on screen ("same") returns without any GPU wait, and with two
  buffers that is every Flip between two take points; in a GPU-bound
  scene the CPU therefore submits as many frames inside one refresh as
  the pushbuffer holds (256 KB; the fill-rate tests push a few KB a
  frame: tens to hundreds of frames, each queued target superseded before
  its GPU work is done), and the first Flip after the take waits in
  flip_write's chan_wait for the GPU to get through the burst (hundreds
  of ms). Every frame of a burst carries nearly the same application
  clock, so the animation freezes and jumps at the rate of the bursts:
  the 4-8 starts a second. Without the run-ahead the wait only moves
  into the same Flip, hence "the low windows stay". *Fixed 2026-11-09
  evening* (4efb91b, flip.c `flip_lead`, FLIP_LEAD 2; core/settings.c
  `nv50_flip_lead`, unit-tested): every Direct3D Flip under latest wins
  first waits for the GPU work of the Flip two before it, so the CPU is
  at most two frames ahead, the GPU always has a frame queued, and the
  queued start's work is done by the time the display takes the one
  before it. Measured 2026-11-10 (STATUS.md, the 3DMark2001 bisection,
  run 4): fill rate multi-texturing 60 starts a second (16-20 before),
  the score unchanged. The 10-11 starts a second still logged for
  3DMark's title and loading windows are not a stutter (flip trace,
  STATUS.md 2026-11-10): those 600-flip windows contain a 4 s loading
  pause without any Flip; while the program flips (~770 a second there)
  a start is written every 14-17 ms, one per refresh. Beyond it, the display-side fixes
  stay open: a GPU-side flip (nouveau's
  nv50_display_flip_next: an EVO base/sync channel per head acquiring a
  semaphore the render channel releases after the resolve, so the start
  changes the moment the frame is done with no CPU in the loop; needs the
  base channels, their DMA objects and the semaphore memory in the VxD,
  hardware work on the card), or the VxD writing the queued start from
  the vblank interrupt once its fence has passed (one start a refresh
  without a HAL call, but a frame of latency and an interrupt path the VxD
  does not have yet). Until measured: vsync on (the default
  "application") does not stutter.
- **Default refresh of an analog screen** (owner, 2026-11-08): the
  secondary (no refresh control in Windows) got the highest rate inside
  the EDID range (75 Hz on the EV2436W, an LCD). Written 2026-11-09
  (docs/display-policy.md status 5, `disp: policy:` commit): the
  preferred timing's rate, or the highest rate at or below it, for the
  secondary and "Optimal"; unit-tested, not yet run in the VM (expect
  `sec_refresh 60` / the EIZO at 60 Hz as the secondary).
- **DX8 presentation intervals**: Win98 SE's DX8.1 runtime reports
  PresentationIntervals ONE only although D3DCAPS8 and DDCAPS2 offer
  IMMEDIATE and TWO..FOUR (STATUS.md 2026-11-08 "T0/T3"); find what the
  runtime keys on (a D3DCAPS8 field, the DX7 caps, a GUID_ query) before
  a DX8 game's own interval choice works; the tab's forced vsync/limit
  work regardless.
- **Anisotropic filtering** (T9, written 2026-11-09, not yet run in the
  VM): MaxAnisotropy 16, D3DPRASTERCAPS_ANISOTROPY and MIN/MAGFANISOTROPIC
  are advertised in the last `p6: aniso:` commit, backed by `d3d8test
  aniso` and `d3dtest aniso`; if those fail in the VM, revert that commit
  (rule 1). Cube textures do not advertise anisotropic filters.
- **Not advertised**: range fog, edge antialiasing, FSAA (T10)
  (3DMark2000's caps list showed them "No" with anisotropy);
  D3DRENDERSTATE_ANTIALIAS is ignored (EnvCube asks for SORTINDEPENDENT on
  its cube faces). *2026-11-10:* FSAA's code is written (docs/plans/fsaa-plan.md
  F0-F5, commits `p6: fsaa:`), not run: the forced level (`nvset fsaa`,
  the tab) and the DX8 types' machinery are in the HAL behind the setting;
  the format list still advertises no type (rule 1: F6 after `d3d8test
  fsaa` passes in the VM). `D3DRS_MULTISAMPLEMASK` is honoured since
  2026-11-13 (`MSAA_MASK`, bit n = sample n, measured; STATUS.md).
  The 8x resolve keeps one 2w x h intermediate per shadow (two per
  double-buffered chain), not one shared; 12 MB at 1024x768x32.
- **L6V5U5 bump maps** (2026-11-10, branch `op910`): the G92 reads the
  5-bit du/dv unsigned (STATUS.md D3), so the HAL samples an X8L8V8U8
  copy converted by the CPU at every upload (`hal32/d3d/texconv.h`,
  D3D's normalisation as Windows drivers give it per Wine's
  test_signed_formats; `hal32/tests/test_texconv`) and offers the format
  in both lists. Open until the VM runs `d3dtest bump` (the L6V5U5
  scenes: one value, 16 values through a ramp by Lock, managed, Load and
  a second Lock) and d3d8test's L6V5U5 texbem and format line with 0
  failures; if they fail, the offer commit is dropped. Cost: the upload
  reads the surface back through its uncached mapping (a 256x256 map is
  128 KB). BumpEarth then has its second format (see "program bugs").
- **Z buffers are always Z32_FLOAT** (with an 8-bit stencil when asked),
  also for D16/D24: kept by the owner's decision 2026-11-10 (more depth
  precision than asked, less flicker in old games; the typed VRAM heap for
  the Z16/Z24S8 kinds is dropped, section 5). Not an open point.
- **Flips always wait for the vertical blank**: no DDFLIP_NOVSYNC /
  DDCAPS2_FLIPNOVSYNC, so 3DMark2000's numbers are all at 60 Hz (4306
  3DMarks says it runs, not how fast). *2026-11-08: implemented in
  docs/plans/drivertab-plan.md T3 (vsync application/on/off, frame limit 1/1..1/4,
  DDCAPS2_FLIPNOVSYNC/FLIPINTERVAL, DX8 IMMEDIATE and TWO..FOUR); open until
  `ddtest vsync` and `d3d8test present` pass in the VM and the 3DMark2000
  number with `nvset vsync off` is recorded.* A performance pass has not been
  done at all (render-target shadows are copied to the linear surface on
  every Flip, Lock and Blt; DXT rows under 64 bytes and system-to-video
  blits go through the CPU).

- **CPU time per frame (2026-11-09)**: hash lookups, SSE2 index work,
  constants as differences, vertex copies reused within a call, Flip
  running one frame ahead (hal32/README.md "The CPU-time changes of
  2026-11-09"). *Done (STATUS.md 2026-11-09 and 2026-11-10): d3d8test,
  d3dtest, ddtest 0 failures, 3DMark2001 (APS water clean, +13 % against
  the code before) and 3DMark2000 with them; they are the code now, the
  PerfOff switches that could undo them gone on 2026-11-10 (the old code
  is in git).* Not done: VRAM copies of the DX8 vertex/index buffers (needs the
  D3DBuffer callbacks, docs/ddi/open-questions.md 19/21), the REF_CNT
  wait-for-idle at every kick (needs a measurement of the 3D QUERY_GET
  fence against 2D copies on the card).

### Robustness

- **Constant uploads against the draw before them (2026-11-08)**: the HAL
  now defines and binds its four constant buffers once (g3d_init) and
  pushes only CB_ADDR / CB_DATA between draws, after 3DMark2001's
  Advanced Pixel Shader water showed warp-sized blocks of the next draw's
  c0 (docs/hw/STATUS.md). To confirm in the VM: d3d8test's scene "ps_1_4:
  128 draws, c0 set before each" clean over several runs, and APS with
  PsDebug 8 (c0 as the colour: one flat colour, no blocks). If c0 shows
  blocks, CB_DATA itself races: move to a ring of constant slots bound per
  upload (Mesa's UBO path, CODE_CB_FLUSH) or GRAPH_SERIALIZE before an
  upload. (The blocks that stayed after this change have another cause:
  the APS item under "Tests not run or only partly" below.)
- **A fault inside a HAL callback hangs Windows**: the runtime catches it
  while holding its locks (seen twice on 2026-11-03: the msvcrt import and
  a stale surface local; STATUS.md D5). MinGW C has no `__try`; consider
  validating pointers before use or a small SEH frame in assembly around
  the callback bodies.
- **Left from the 2026-11-06 reviews** (all checked against the code,
  none seen on the card yet):
  - ~~nv50hal.dll's six 3D buffers (incl. the 16 MB vertex ring) leak when
    the DLL unloads with processes still counted as attached (a process
    killed without DLL_PROCESS_DETACH); `hal32/nv50hal.c` `attached`~~.
    Done 2026-11-10 (commit `vxd: hal: reclaim the BOs of a process that
    died without cleanup`): `attached` holds pids, and each detach drops
    those whose process is gone (OpenProcess / exit code); the buffers go
    when none is left. **To verify in the VM**: after a D3D program was
    killed (Ctrl+Alt+Del, End Task) and DirectDraw unloads, COM1 / the
    log has `nv50hal: DLL detach (pid ...): pid ... left without a
    detach` and the next D3D program logs `3D: context buffers at ...:
    ready` again without `BO_ALLOC error`.
  - ~~`vid_used` counts only surface BOs, not texture copies, render-target
    shadows or the 3D buffers~~: done 2026-11-10 with two budgets (commit
    `hal: a GPU-side VRAM budget for the HAL's own copies`, replacing the
    single counter of `hal: count texture copies, ...`). What Windows sees
    is unchanged: `vid_used` against vid_total() counts what the
    application asked for (its surfaces; a compressed Z as before), and
    GetAvailDriverMemory/DDCAPS report that. The GPU-only copies (texture
    copies, shadows at every level, 8x intermediates, Z companions, the
    six 3D buffers) are counted in `vid_gpu_used` against the core's VRAM
    heap beyond the BAR1 window, the instance memory, a 32 MB margin and
    the Windows-facing total (hal32/surface.c vid_budget_init, logged as
    `VRAM budgets: ...`; about 700 MB on the 1 GB card), as DESIGN.md has
    it. The FSAA fit check and the Z companions use the GPU budget (one
    level down when it does not fit, as before); a texture copy, 1x
    shadow or 3D buffer that does not fit is refused, one line each.
    Verified in the VM 2026-11-10 (STATUS.md): 241 MB / 701 MB, a 4 MB
    texture and render target take their own size, nothing more once
    drawn, all back after Release. Closed.
  - ~~A mip level or cube face set as a texture on its own draws untextured
    without a log line (`hal32/d3d/texture.c` tex_slot)~~. Closed
    2026-11-10: no runtime hands the HAL such a surface. D3D8's
    SetTexture takes whole textures; DX7's accepts a mip level or a cube
    face and binds texture handle 0 (d3dtest on the card: `ctx N stage 0
    texture handle 0`, all three quads untextured), so untextured is what
    the application asked for. The commit `p6: hal: a mip level or cube
    face as a texture: logged (or sampled)` sampled them through TIC
    views; that code could never run and went again in `p6: hal: a mip
    level or cube face on its own: the runtime binds none` (untested GPU
    descriptors). Kept: the handle-0 line says what it may be, a handle
    of a lower level (none seen) is logged as such, and a texture whose
    lower level became a texture of its own first logs that it keeps only
    the levels above. **To verify in the VM**: `d3dtest` prints `d3dtest:
    ok   D3 a mip level and a cube face set on their own: no texture
    bound (exact): 0 pixels differ by more than 0 (worst 0)`, and the log
    once `nv50hal: ctx N stage 0 texture handle 0: no texture (handle 0:
    also what DX7 binds for a mip level or cube face set on its own)`.
  - ~~The VxD's PM API maps a caller's selector base without checking its
    limit against the request size~~ (`vxd/main.c` far_to_linear). Done
    2026-11-10 (commit `vxd: check the PM API's selector limits`): the
    request's struct must lie inside the selector (`_GetDescriptor`;
    present code/data, writable for outputs, expand-down handled), else
    ERROR_INVALID_PARAMETER and a `pm api: request ... refused` line.
    Every caller passes the api.h struct itself (drv16's 15 calls and
    pm16test's two: statics in DGROUP or locals on the stack), so none is
    refused. **To confirm in the VM**: boot, no `pm api:` line on COM1
    (a `_GetDescriptor ... unchecked` line means the service is read
    wrong; then fix vmm9x.h).
  - `nv50_core_init`, run lists and channel drains hold interrupts off for
    long stretches (up to 10-20 s on a failing channel); the fan timer
    cannot tick meanwhile.
- **State blocks (STATESET, 2026-11-07), left from the review**:
  - One recording at a time across all processes (the block being
    recorded is the arena top): a second context's BEGIN meanwhile is
    refused and its state tokens execute instead; and another process's
    EXECUTE can walk the arena while a recording compacts it. Part of the
    HAL not being serialised across processes (Two processes, below).
  - ~~MULTIPLYTRANSFORM inside a recording is replayed as a multiply on
    every apply (D3D8 records the product)~~. The premise was wrong: D3D8
    does not record MultiplyTransform at all, it changes the device's
    transform at once even while recording (Wine d3d8 tests/device.c
    test_multiply_transform, written against Windows; the card
    2026-11-10: the block of commit `p6: hal: state blocks record
    MultiplyTransform's product; ...` moved the next draw at once and
    applying it changed nothing, i.e. the DX8.1 runtime sends the token
    outside the recording). Since the follow-up commit `p6: hal: state
    blocks: MultiplyTransform executes, never recorded` the HAL executes
    a MULTIPLYTRANSFORM wherever it comes (dp2.c sb_records). Shader
    constants and the pixel shader handle are refreshed by CAPTURE since
    phase 6 (d3d8test scenes `state block D3DSBT_ALL ...` and `state
    block recorded: SetPixelShader ...`). **To verify in the VM**:
    `d3d8test` prints `d3d8test: ok   MultiplyTransform while recording
    a state block: at once, not in the block`.
  - Blocks and declarations of a process that dies without
    ContextDestroy/ContextDestroyAll stay until the table or arena is
    full (its contexts stay in the context table too; same as the buffer
    objects below).
  - ~~User-memory streams have no known size (`call_um_size` 0xFFFFFFFF):
    with a stride shorter than the layout, the copy reads up to
    vsize - stride bytes past the application's last vertex~~. Done
    2026-11-10 (same commit): the call's dwVertexLength is no size for
    DX8 calls (10 vertices of 32 bytes in every logged DX8 call since
    2026-11-07, draws or none), and the DP2 header's wPrimitiveCount
    counts the draw records (each with its own start and
    PrimitiveCount; DDK `D3DHAL_DP2DRAWPRIMITIVE`), so each draw now
    reads exactly its own vertices from user memory, nv x stride bytes
    from its start, the last vertex's layout past its stride as 0
    (dp2.c draw8). **To verify in the VM**: `d3d8test` (no arguments)
    prints these three lines (`ok` and three spaces):

        d3d8test: ok   UP guard page: PAGE_NOACCESS after the array
        d3d8test: ok   UP guard page: DrawPrimitiveUP of 204 vertices at stride 20, FVF of 28 bytes (00000000)
        d3d8test: ok   DrawPrimitiveUP: 204 vertices ending at a PAGE_NOACCESS page, stride 20 under a 28-byte FVF

    (stride 28 after an `info: UP guard page: ... refused` line if the
    runtime refuses the short stride), and the log's `DP2 ctx N:
    DRAWPRIMITIVE: stream 0 from user memory: 204 vertices from byte 0,
    stride 20, layout 28: 4080 bytes read (dwVertexLength ...)` (or
    DRAWPRIMITIVE2) shows the runtime passed the array itself (if the line is
    missing, the runtime copied it into its own buffer and the scene
    did not reach this path: raise GUARD_BANDS). With the old HAL the
    scene faults inside DrawPrimitives2 and Windows hangs.
- **Two processes inside the HAL at once** ("DestroySurface entered while
  DrawPrimitives2 is inside", 3DMark2001, 2026-11-07): nothing serialises
  the HAL's entry points across processes; the draw state (`call`), the
  state block arena and the handle table are shared. Harmless so far; a
  lock around the entry points is the fix (stabilisation phase).
- ~~**Buffer objects of a process that dies without DirectDraw's cleanup
  are not reclaimed** (the VxD records owner 0; `hal32/README.md`,
  `vxd/ioctl.c`)~~. Done 2026-11-10 (same commit): BO_OWN / BO_STATS
  (api.h, no bump); the HAL owns a surface's memory, shadows, Z
  companions and texture copies to its process; the VxD keeps the
  processes Create_Process announced (EDX, read off the log as the
  process id, vxd/SOURCES.md) and at Destroy_Process frees the owner's
  BOs once the GPU is idle and the display does not show them
  (core/owner.c, core/tests/test_owner.c). Guarded: a pid not announced
  is refused (nothing owned, nothing freed), owner 0 is never freed,
  channels are never owned. **To verify in the VM**: `ddtest reclaim`
  (also in the full run) prints

      ddtest: reclaim child (ExitProcess): 6 surfaces, 2 textures, 2216 KB of video memory; leaving without a Release
      ddtest: ok   reclaim (ExitProcess): the child took 2216 KB of video memory (00000000)
      ddtest: ok   reclaim (ExitProcess): GetAvailableVidMem N KB free before, N KB after (... ms) (00000000)
      ddtest: ok   reclaim (ExitProcess): VxD BOs ... before, ... after, 0 waiting; ...
      (the same three lines with TerminateProcess)

  (the KB figures as the card's pitches give them; 2216 at 32 bpp
  pitch 1024). No `BO_OWN ... not announced` / `BO_OWN ... error` line
  on COM1 or in the log (that would mean EDX is not the process id:
  nothing is reclaimed then). After TerminateProcess the VxD line says
  `by this child` > 0 and COM1 has `owner: process ... destroyed with
  14 buffer(s)` (6 surfaces, 8 texture levels) and `owner: ... freed`
  if DirectDraw's helper had not cleaned up first (0 if it had). If it
  had not, the HAL's records stay: `info: ... the HAL's count follows
  DirectDraw's cleanup only` instead of the GetAvailableVidMem check,
  and later `BO_FREE N: error 87` lines if it cleans up after all.
  Reviewed 2026-11-10 (independent review): methods a killed process
  wrote and never kicked are dropped by the HAL (`pid N died inside the
  HAL` in the log); the idle test must hold twice 2 ms apart, since a
  channel switched out with methods in its saved cache looks idle; exact
  would be the clients' emitted fences in the core (not passed today).
  Still open: the HAL's own records (SURFRECs, `vid_used`, contexts,
  state blocks, declarations) of a process nobody cleans up after.
- **CPU copies onto GDI's screen** (system-to-video SRCCOPY with a clip
  list) do not exclude the software cursor; untested with the cursor over
  the destination.
- **GDI and DirectDraw channels are ordered only by waits on each other's
  fences**; a shared lock between nv50.drv and the HAL was left "for when
  measurements ask for it" (`hal32/README.md` H2).

### Tests not run or only partly

- **Sega Bass Fishing, two scenes without a reference** (2026-11-13,
  after the flat-shading fix; the captures of 2026-11-13 (not in the repository):
  attract-boat-after.png, attract-underwater-after.png): a white wedge
  under the boat on the left of the boat attract scene (the water close
  to the camera?), and in the underwater scene the water surface shows a
  seam where one triangle's texture is at another scale. Both may be the
  game's own (the game offers no software renderer; the DX7 runtime has
  no switch that gives an application the RGB device in place of the HAL,
  so no software reference was obtained). To judge against a GeForce-era
  capture or the Dreamcast original. Everything else the owner reported
  (menu, lure selection, the fishing) is right now.
- **3DMark2000's Image Quality tests** (0 of 2 in the default run) and a
  run at 32 bpp or another resolution; its per-test numbers were read off
  photos.
- **3DMark2001 Advanced Pixel Shader: closed 2026-11-09.** The flashing blocks were ours and are fixed (texture register blocks aligned to 4; STATUS.md 2026-11-08). The 1-pixel dark-blue horizon lines are 3DMark's own: its water mesh is open at the far edge and the alpha-tested vegetation behind it leaves those pixels to the clear colour in exact D3D arithmetic; the owner's Radeon X800 Pro (native ps 1.4) shows the same lines (STATUS.md 2026-11-09). The capture and analysis instrumentation used to find this was removed again.
- **(was)** **3DMark2001 Advanced Pixel Shader: flashing blocks on the water**
  (owner, 2026-11-08; the lake with the boat and the fish, ps 1.4). After
  the constant-buffer and texture-cache fixes (both kept, neither changed
  the count) the blocks are exactly half-warps (4 quads, never more; 43
  clusters over three runs) at unrelated places in the two buffers of a
  sample: a timing hazard inside the water draw. Cause, inferred: the
  backend placed texture register blocks anywhere, and the water's four
  fetches in flight each ran into the aligned group of four registers the
  next one starts in; the G92 seems to wait for a fetch only through the
  group of its first register (random program 2217 vs `assume texraw`,
  STATUS.md 2026-11-03/08). Mesa never builds such code. Fixed in the
  backend (ra.c: blocks on a multiple of 4; the simulator rejects
  others); PsDebug (hal32/README.md) brings the old placement back and
  isolates intermediates. **To confirm in the VM**: APS with PsDebug 0
  (expect no blocks) and 0x10 (expect them back), then the plan in
  STATUS.md 2026-11-08 ("APS water: a half-warp at a time"). The 1-pixel
  horizon lines are 3DMark's own (closed 2026-11-09, see above).
- **Phase 6 leftovers** (gate passed 2026-11-07; d3d8test 195/0, fog and
  clip epilogues in, confirmed by `make hw-test` 2026-11-08, STATUS.md):
  UT2003 demo on hardware vertex shaders (owner); hardware point size
  and sprites (2026-11-09, MaxPointSize 64: **to confirm in the VM**,
  d3d8test `points:` lines and 3DMark2001's Point Sprites, 12.0
  MSprites/s with the runtime's emulation); the shader token arena (2 MB, 1024
  entries) and program cache (160) under games that create hundreds of
  shaders; DX9 applications' shaders on the DX8-level device (phase6-plan
  P6); 3DMark2001 watched on a monitor once the capture card shows our
  output (native modesetting).
- **Caps without a test of their own** (rule 1 covers shader versions,
  texture formats and multisample types; these are the rest, from the
  2026-11-06 review). Decided 2026-11-10 (commit `p6: caps: drop
  DITHER and the legacy blend caps, test the texture limits`):
  - dwTextureBlendCaps (DECAL, MODULATE, ...) dropped that day and
    **offered again** on branch `legacy2` (last commit, `p6: legacy:
    caps: TEXTUREMAPBLEND values and DITHER`; the first offer, 82123fd,
    was reverted in b4b0cc7 after the first VM run): DECAL, MODULATE,
    DECALALPHA, MODULATEALPHA, COPY, ADD, now that the HAL maps
    TEXTUREMAPBLEND to stage 0 (section 3, "Pre-DX7 behaviour"). Every
    `L3`/`L2 TEXTUREMAPBLEND <value>, ... vs RGB` line and `DECAL and
    COPY alike` passed in that run; conditional on `d3dtest legacy`
    staying so, with `MODULATE across textures` now passing too (its
    geometry fixed). Drop a value whose lines fail.
  - D3DPRASTERCAPS_DITHER dropped that day and **offered again** in the
    same commit (also in the DX8 caps through RasterCaps), now that the
    dither writes for the ROP's measured rounding. Conditional on every
    `d3dtest: ... dither:` check line of `d3dtest dither` (off: the
    ROP's rule; on: the image differs, the Bayer pattern, the 4x4
    averages; X8R8G8B8 unchanged). **To run in the VM.**
  - 4096x4096 textures and MaxTextureRepeat 8192 **kept, tested**:
    `d3d8test limits` (also in the full run): a 4096x4096 A8R8G8B8
    texture sampled every 64th texel and 1:1 at its far corner, WRAP on a
    16x16 texture at texel indices 8128..8191 and -8192..-8129. **To run
    in the VM**; if a `limits:` line fails, lower the cap to what passes.
  - READSCANLINE **kept**: ddtest's flip check ("GetScanLine 0..h-1
    seen ...") is its test and passed on the digital output on the native
    path (STATUS.md 2026-11-08, M7: GetScanLine reports the desktop's
    line, hal32/flip.c). Still wrong on the VBE fallback with a digital
    output (the VBIOS scales; the counter counts the panel's lines while
    the head's timing registers show a stale VGA timing, STATUS.md
    2026-11-06), which nothing can convert.
- **ddtest's H0/H1 on a 16-bit desktop** (see section 4).
- **MFCTex's preset texture-stage effects** (the combo box was not driven;
  the sample validates and draws).
- **Golden images**: `tests/sdk/README.md` plans comparisons against
  Windows XP with NVIDIA's driver; phases 3 and 5 were judged by photos
  (and d3dtest against the RGB device / software T&L). The DX7 reference
  rasterizer is not installed (the SDK ships only its symbols).

- **Deus Ex hangs loading a saved game** (STATUS.md 2026-11-07, 2026-11-09,
  owner's sessions): blocked at "LOADING", Windows stays up, no fence
  timeout. Not reproduced on 2026-11-10 (STATUS.md: 4 loads, headless);
  the game's own log stops at 4 KB (unflushed) and says nothing. The HAL
  waits spin with a 2 s timeout and log, so an idle guest with the game
  "Not responding" is a wait inside Windows, the game or its audio path,
  not a HAL wait. Remaining steps are in section 1 (the 2026-11-09 entry).
- **3DMark2000's CPU test "cannot run"** (2026-11-07): the exact message
  is not read yet. The guest CPU has SSE and 98 SE enables it, so the
  cause is open (the test's display-mode or T&L conditions, or the CPU
  model QEMU reports).

### Program bugs (not ours; recorded so nobody chases them)

- **BumpEarth** fails on any device rebuild (Alt-Enter, maximising):
  `GetMenuState(IDM_U8V8) == MF_ENABLED` is false once the item is
  checked. Works windowed (STATUS.md D5). With L6V5U5 offered (2026-11-10)
  its other accepted format is there; whether the rebuild then picks it
  and runs is to be seen in the VM.
- **Enumerate tutorial** with the T&L HAL device: puts the Z buffer in
  system memory (it tests for `IID_IDirect3DHALDevice` only), so the
  device cannot be created. Works on the HAL device.

## 3. Phase 4: shader compiler (`shader/`)

- **One colour output only** in the NV50 backend (MRT is phase 7;
  STATUS.md S2).
- **Table fog behind a programmable vertex shader** and **fixed-function
  fog after ps < 3.0 pixel shaders**: generated since 2026-11-07 (FF.md
  §8: fragment position input, `fog.c`, `sh_parse_opts.ps_fog`); the
  position input is unverified on the card until the next `make hw-test`
  (fixtures `10_epilogue.txt`, test_ff `test_fog_behind_vs`), and the
  card runner only checks it at w = 1 (`shader/tests/gpu/gpu_stage.c`).
- **D3DRS_WRAP0-7** (cylindrical texture wrapping) is not emulated
  (FF.md §8). The G92 has no such interpolation (D3D10 dropped it); it
  would need per-triangle texture coordinate fixes on the CPU or in a
  geometry program. Wine does not do it either. Left until a game
  needs it (owner, 2026-11-13).
- **Pre-DX7 behaviour** (owner 2026-11-10: legacy support down to DX5
  wanted, without costing performance). Seen 2026-11-10 with Motorhead
  (interface 1): the runtime fills the DX7 ContextCreate structure
  (DirectDraw local, surface locals) and uses CreateSurfaceEx handles for
  every interface (so the "no DirectDraw local before DX7" reading of the
  code, same day, was wrong); textures arrive as
  `D3DRENDERSTATE_TEXTUREHANDLE` with the surface handle; `TEXTUREMAPBLEND`
  2 (MODULATE) came once at start together with stage 0 `COLOROP MODULATE
  / TEXTURE / DIFFUSE`, i.e. the runtime translated it. Done in the HAL
  (2026-11-10, branch `legacy`; hal32/README.md "Design decisions taken
  for legacy Direct3D"): TEXTUREHANDLE, TEXTUREMAPBLEND (DECAL, MODULATE
  with the texture's alpha if it has one, DECALALPHA, MODULATEALPHA, COPY,
  ADD; DECALMASK/MODULATEMASK as DECAL/MODULATE), TEXTUREMAG/MIN,
  TEXTUREADDRESS(U/V), BORDERCOLOR, MIPMAPLODBIAS and ANISOTROPY become
  stage-0 states (`hal32/d3d/legacy.c`, Wine's ddraw table); the DX5/6
  states nothing draws (ANTIALIAS, WRAPU/V, LINEPATTERN, ROP2, PLANEMASK,
  STIPPLE*, EDGEANTIALIAS) are logged once (COLORKEYENABLE too until
  2026-11-10, now drawn: colour keying in section 2; ZBIAS until
  2026-11-13, now a polygon offset on every interface, STATUS.md); and
  D3DRS_DITHERENABLE dithers into 16-bpp targets in the pixel programs
  (no hardware switch: a 4x4 ordered dither after fog,
  `shader/frontend/dither.c`; 32-bpp targets ignore it, programs
  unchanged). Open:
  - whether the runtime translates every TEXTUREMAPBLEND value and the
    filter and address states itself (both paths work; the HAL logs
    `legacy:` lines that tell);
  - d3dtest's legacy and dither scenes, first VM run 2026-11-10 (merge
    eb717b1): every TEXTUREMAPBLEND value, the filter, mip, LOD-bias and
    address scenes passed through IDirect3DDevice3 and IDirect3DDevice2;
    "MODULATE across textures" failed on a texel edge of the test's own
    geometry (fixed in the test), the dither on the ROP's rounding, which
    is round to 8 bits then the top bits, not round(c n) (STATUS.md
    2026-11-10; the dither now writes for that rule). Second run (merge
    947db5d): all passed but 30 of 2560 dithered pixels, one step low
    where the value lay within 0.017 above an 8-bit half-way point (the
    ROP's rounding is not exact there, STATUS.md); the dither now writes
    the middle of the step's 8-bit bucket. **To run again**
    (branch `legacy2`); dwTextureBlendCaps and D3DPRASTERCAPS_DITHER
    are offered again in its last commit, conditional on it (section 3
    "Caps without a test of their own");
  - DX6-and-older lighting (attenuation): *closed 2026-11-13, nothing
    to do.* These interfaces have no hardware T&L; the runtime lights
    with its own DX6 rules and sends TL vertices (FF.md section 8);
  - WRAPU/V are WRAP0's DX5 form, not emulated either (above);
  - the dither runs in the pixel program, before blending (hardware
    dithers the blend's result): a blended draw dithers its source only.

## 4. Phases 2-3: GDI driver and DirectDraw (`drv16/`, `vxd/`, `hal32/`)

- **Windowed DOS box shows stale text** after a full-screen round trip:
  needs mini-VDD support the VxD does not have (STATUS.md 2026-11-02,
  docs/history/handover.md §0).
- **Overlays** are not offered (DDOverlay says "no overlays"; Mosquito not
  run). Open hardware question: can the NV50 overlay layer scale YUV
  (`docs/open-points.md`).
- **Blit operations left to DirectDraw's emulation**: ROPs other than
  SRCCOPY, destination colour keys, key ranges, mirroring, keyed blits
  from surfaces with alpha (`hal32/README.md` H2). Correct, but on the CPU.
- **Software cursor** (VBE path only since M8, 2026-11-08): drawn into
  the framebuffer, so every GPU operation brackets itself with
  DIB_BeginAccess/EndAccess (`drv16/accel.c`). On the native path the
  display engine's cursor shows every shape (`core/disp/curs.c`,
  `drv16/hwcur.c`; verified on the card through nv50tool, the VM run is
  pending: docs/plans/modeset-plan.md M8).
- **Gamma ramps: written 2026-11-10, not yet run in the VM.** GDI's
  SetDeviceGammaRamp reaches nv50.drv's DDIGammaRamp (ordinal 32,
  C1_GAMMA_RAMP on the native path), which hands the ramp to the VxD
  (GAMMA_SET, api.h); the head's LUT carries it (HIRES at 16/32 bpp,
  composed with the palette at 8 bpp), the identity turns the LUT off
  again; every mode set and release, and the death of a process that
  still owned buffers, put the identity back. DirectDraw's
  IDirectDrawGammaControl and Direct3D 8's SetGammaRamp are expected to
  take the same path on Win9x (hal32/README.md "Gamma": not confirmed;
  `gammatest` tells). DDCAPS2_PRIMARYGAMMA / D3DCAPS2_FULLSCREENGAMMA
  come in a separate commit, to keep only if `gammatest` passes. Open:
  HIRES at 16 bpp (how the head widens R5G6B5 into the 257 entries; the
  capture card shows it), a D3D8 Reset or a DirectDraw mode change in a
  running game drops the ramp until the game sets it again (the mode
  set's reset), the VBE path has no gamma.
- **Unexplained: CPU drawing right after GPU drawing is slower for a
  while** (95-103 ms against 77 ms in gdibench; the MMU/TLB hypothesis is
  unverified; STATUS.md 2026-11-02).
- **Guest clocks run slow under load** in this VM (QPC/timeGetTime 3.8 %
  slow during Donuts; flip completion keeps a frame of margin for it;
  STATUS.md 2026-11-02). A VM property, but it affects any timing
  measured inside the guest.
- ~~**`vxd/README.md`'s gap list is out of date**~~ Closed 2026-11-10
  (commit `docs: vxd: README against the code`): the README describes the
  boot load as the display's minivdd, VPICD, the PM API, the timers and
  the settings; its gaps, checked in the code: owner 0 with no
  termination hook, no `os_int10` (MODE_* are native-only), contiguous
  pinned memory only, no mini-VDD callbacks, spinning fence waits.

- ~~**ddtest H0/H1 fail on a 16-bit desktop**~~ Closed 2026-11-10: not
  ours. GDI's DIB engine widens a 16-bpp channel by the "step" rule ((v <<
  3) + 8 from v = 1 on), measured by `ddtest gdi16`; our 5:6:5 words are
  unchanged by GDI's reads and pure colours agree both ways; H0/H1 expect
  the measured readings and pass at 16 bpp (STATUS.md 2026-11-10).
- ~~**A failed display start sends Windows to vga.drv for good**
  (2026-11-06): it came back only through Display Properties. Worth a
  note in the install docs, or a check at boot that the INF's 4-bit
  entry is not the one in use.~~ Documented 2026-11-10 as a known issue
  in `install/README.md` and `install/BAREMETAL.md` section 8 (High
  Color in Display Properties, or `install/nv50mode.reg`); no check at
  boot.
- **The log ring and the bare-metal kit have not run yet** (2026-11-10:
  `vxd/log.c`, LOG_WRITE/LOG_READ, `tools/win98/nvlog`, `make baremetal`,
  `install/BAREMETAL.md`; built, `test_logring` under GCC and Watcom).
  To do in the VM with `LogTo` 3 (ring and port 0xE9 at once), then on the
  owner's PC. Unverified there: port 0xE9 reading back 0xE9 under
  run-win98.sh's `-debugcon` (QEMU's debugcon `readback` default, from
  its source), whether the VxD loads and logs while Windows runs vga.drv,
  the real-mode REGEDIT import of `vgamode.reg`.

## 5. Phases 0-1: core and hardware questions (`core/`, `docs/hw/`)

- ~~**Typed VRAM heap** (bank-swizzled kinds)~~ Dropped by the owner
  2026-11-10: `vram.c` stays untyped and `nv50_bo_alloc` keeps refusing the
  type-0x02 kinds (zeta 0x18-0x1b, `docs/hw/bringup.md` "Known gaps"). Z
  stays Z32_FLOAT(_S8), whose 4x/8x compression (C4) made the heap
  unnecessary for FSAA; the precision above what D16/D24 ask is wanted.
- **Z compression beyond the 4x/8x companions** (docs/plans/fsaa-compression-plan.md
  C4, STATUS.md 2026-11-10: Z32/Z32_S8_X24 SINGLE at 4x/8x passed and is
  in the HAL). Open: 1x and 2x Z (kinds 0x40/0x41/0x60/0x61) measured
  1.4-2.1x faster at 1x with tags but not run for correctness, and the
  HAL's 1x Z buffer is the application's CPU-mapped surface (Lock), so it
  would need a GPU-only Z with copies on Lock (since 2026-11-12 a 16-bit
  Z buffer's Lock goes to a linear R16 twin that M2MF and the CPU fill
  and write back, hal32/README.md D1: for those the depth BO no longer
  needs the CPU mapping). (Mesa's Z24S8 kinds with
  DOUBLE would need the typed heap: dropped, above.) Z32_S8_X24 DOUBLE traps
  (ZETA_STORAGE_TYPE_MISMATCH).
- **The Z buffer lock's copy** (STATUS.md 2026-11-13): since the
  afternoon of 2026-11-13 the card converts the depth to R16 inside the
  lock (hal32/d3d/zpass.c) and M2MF copies half the bytes: Motorhead's
  lock at 1600x1200 4.83 -> 4.07 ms, 127 -> 142 fps (280 with the lock
  refused). What is left of it: the wait for the frame's draws (about 2
  ms), the pass (0.64 ms) and the copy (1.34 ms, M2MF's 2.9 GB/s into
  system memory), which PGRAPH runs one after the other; the 3D engine
  writes system memory at 0.2 GB/s, so it cannot replace M2MF. Below
  that only a VRAM twin read through BAR1 would go: it would suit
  Motorhead's few reads (it holds the lock 10-90 us) but cost seconds to
  an application reading the whole buffer. The write-back's comparison
  (0.7 ms of CPU a frame, Motorhead locks writable and writes nothing)
  could move to the card too (a pass comparing the twin with the R16
  target and writing depth only where they differ), which would read the
  twin from system memory; not tried.
- **Teardown drain stops at PFIFO**: methods still in CACHE1 and work
  PGRAPH is executing are left to the context-save kick; a client fence
  before destroy is the reliable wait (`bringup.md` "Known gaps").
- **0x32ec run-list "pending" bit**: bit 8 (nouveau) or rnndb's layout
  (bit 12) never seen set (`bringup.md`, `registers.md`).
- **Does the card invalidate PFIFO's TLB on a channel switch?** (nouveau
  never flushes VM engine 5; our extra flush is harmless; `bringup.md`).
- **Which VBE framebuffer size to keep identity-mapped** in BAR1 when the
  geometry is unknown (16 MiB default; `bringup.md`).
- **The full set of addresses that raise a PBUS MMIO read fault**
  (0x1100 bit 3) in nv50tool's dump ranges, and what `nv50tool dump` does
  about them (`docs/open-points.md`, STATUS.md 2026-11-01).
- **Where the VBE framebuffer lives**: every mode's PhysBasePtr is
  0xFB000000 = BAR3 + 16 MB, which aliased VRAM 0 in the VBIOS's state;
  after `nv50_core_init` turns BAR3 into a VM over instmem it should not,
  yet VBEMP's repaints looked right. To check with REG_PEEK/BAR reads;
  nv50.drv uses BAR1 (`docs/open-points.md`, STATUS.md 2026-11-01).
- **VGA DAC writes in direct-colour VBE modes**: answered for 8 bpp
  (palette through the DAC works); open for 16/32 bpp gamma
  (`docs/open-points.md`, DESIGN.md). Moot for the native path, where
  gamma goes through the head's LUT (section 4 "Gamma ramps"); the VBE
  path offers none.
- **Fan control: done 2026-11-06** (core/therm.c, STATUS.md); the modes
  (auto / fixed floor / do not control), THERM_GET/SET, `nvset fan` and
  the tab's Fan group written 2026-11-09 (drivertab-plan T4), not yet run
  in the VM. The rule-5 diff against nouveau is done (STATUS.md
  2026-11-09, ref/dumps/2026-11-10-nouveau-fan.txt: same GPIO mode and
  duty rounding; nouveau computes period 4166 where we keep the VBIOS's
  4155). Open: trip-point VBIOS tables are not driven (left as the VBIOS
  set them); nouveau's hardware thermal alarms (0x20480/0x204c0/0x204c4/
  0x20414) are not programmed (no PBUS therm interrupt handler).
- **Display connector / EDID**: the monitor (analog, through a
  DVI-I-to-VGA adapter) gets no EDID through nouveau ("DDC responded, but
  no EDID") while Windows reads it through the VBIOS (VBE/DDC): the
  analog/digital DDC handling on the DVI-I connector differs between the
  two (STATUS.md 2026-11-01); matters for native modesetting.

## 6. Parallel and later tracks

- **Native modesetting** (1920x1200 and the hardware cursor done in the
  VM 2026-11-08; gamma written 2026-11-10, section 4): the
  Linux-side track; PDISPLAY is not ported, the desktop runs on VBE modes
  (CLAUDE.md, DESIGN.md).
  - **Scaling on flat panels** (owner's request, 2026-11-06): with a
    1080p display drive 1080p and scale every lower mode up, choosable
    like NVIDIA's old drivers: the monitor scales, the GPU stretches, the
    GPU keeps proportions (the owner's preference, and the default).
    Nouveau has all of them for this display engine
    (`dispnv50/head.c` nv50_head_atomic_check_view: none, centre, full
    screen, aspect). The VBE path cannot choose: the VBIOS stretches
    (STATUS.md 2026-11-06). A CRT on the DAC gets its modes natively, as
    now, and must keep working.
  - **A driver tab in Display Properties > Advanced** (owner's request):
    a 32-bit property-sheet extension DLL (registered under the display
    class's `shellex\PropertySheetHandlers`), settings in the driver's
    registry key, read by nv50.drv/the VxD at mode set. First toggles:
    scaling mode and the outputs (M5, 2026-11-08: SYSTEM.INI `[display]`
    `Outputs=` 0 auto / 1 digital (TMDS) / 2 analog monitor (DAC) / 3
    both (clone), passed to MODE_SET's `outputs` as is; GET_INFO
    `disp_outputs` says which the DCB offers and `disp_dac_load` whether
    the load detect saw a monitor, so the tab can grey out what is not
    there); later candidates: fan curve, refresh rate, gamma.
    *2026-11-08 (night):* the outputs are replaced by the display policy
    (docs/display-policy.md, API 9: ports and screens, the primary's
    limits, the second screen on head 1, per-port scaling, Identify
    ports); on the card from Linux, not yet in the VM. Open: the MODES
    refresh-list format for Display Properties and flip pacing with the
    second screen on (both to check in the VM).
    *2026-11-08:* T2 and T5 of docs/plans/drivertab-plan.md written, not yet
    run in the VM: the settings in `HKLM\Software\nvlegacy\nv50` (the
    VxD reads and writes them), nv50.drv's `NV50_ESC_SETTINGS`, and
    `tab32/nv50cpl.dll` ("GeForce" page: scaling, outputs, vsync, frame
    limit; fan greyed until T4) registered by the INF under HKR.
  - When: together with native modesetting, which scaling needs. Order
    agreed with the owner 2026-11-06: fan control, a code review of
    phase 5 by a fresh agent, the phase 5 gate, D7, then native modesetting (with scaling and
    the tab) before phase 6, since 1920x1200, GetScanLine on digital
    outputs, the VBIOS's flaky mode list with the capture card and the
    stretched picture all come back to it.
- **Phases 6 and 7** (shader models 1-3, 3DMark2001 SE, 3DMark03, the game
  list) start after the phase 5 gate (DESIGN.md "Phased plan").

## 7. Environment

- **docs/environment.md's verification checklist** still has every box unticked,
  though most of it has been in daily use since 2026-11-01 (VFIO
  passthrough without DMAR faults, driverctl both ways through
  `switch-gpu.sh`, nva reads, offline snapshots, nouveau's MMIO dumps in
  `ref/dumps`).
  Still really open (the capture dongle is ticked since 2026-11-06,
  `tools/vm/capshot.py`): the null-modem link for the i3 bare-metal checks, and a
  check that the guest reaches the SMB share. Tick or prune the list.
- **SMB share for the guest** (2026-11-06): needs no root. QEMU's
  built-in `smb=` cannot enable SMB1, which Win98 needs and current
  Samba disables; instead run smbd ourselves with our own smb.conf
  (`server min protocol = NT1`, guest access) through
  `-netdev user,guestfwd=tcp:10.0.2.4:139-cmd:smbd ...`, as QEMU does
  internally, plus the guest's network client and PCnet driver. Gain is
  modest (driver changes need a guest reboot anyway; tools come by ISO):
  do it when phase 6/7 game installs or file exchange need it.
- **The guest's IDE disk runs in PIO mode**: installing 3DMark2000 wrote
  at about 1 MB a minute (`rep outsw` to port 0x1F0, QEMU mostly idle).
  Fine for now, slow for big installs (phase 6/7 games); worth checking
  the IDE driver's DMA mode or a different disk controller in
  `tools/vm/run-win98.sh`.
- **No offline snapshot since phase 2** (`nv50-d1` is the latest named
  one); the guest now has 3DMark2000 on C: and phase 3-5 drivers through
  DEVCOPY. Take one with the VM off.
