# hal32/ — nv50hal.dll (MinGW i686, phases 3–7)

DirectDraw and Direct3D HAL, DX9 DDI level, as laid out in DESIGN.md.

- `ddi/` — the Win9x DirectDraw/Direct3D DDI declarations (`dx9ddi.h`),
  written for this project and checked against Wine, ReactOS, vmhal9x,
  vmdisp9x and Microsoft's windows-rs bindings by `make ddi-check`;
  provenance in `ddi/SOURCES.md`, coverage in `docs/ddi/headers.md`
- `ddraw/` — phase 3
- `d3d/` — phases 5–7; `caps9.c` is governed by CLAUDE.md rule 1
- links `shader/` and `pushbuf/`

Link flags (direction 17): `-march=i686 -mno-sse -mfpmath=387 -static-libgcc
-nostdlib`-ish discipline, Win98-era imports only, audited with `objdump -p`.

## Phase 5 plan (Direct3D, fixed function)

Gate (DESIGN.md): the DX7 SDK Direct3D Immediate Mode samples and
3DMark2000 run on the card. Steps in order; each is done when its check
passes on the card and the result is in `docs/hw/STATUS.md`.

| Step | What | Done when |
| --- | --- | --- |
| D0 | Discovery: a Direct3D HAL device appears at DX7 level. DDHALINFO's D3D fields, GetDriverInfo (D3DCallbacks2/3, extended caps, Z formats, Miscellaneous2 callbacks, GetDriverInfo2 minimal), ContextCreate/Destroy, a DrawPrimitives2 that logs every token and draws nothing | a DX7 sample creates a HAL device; the logged call sequence answers the open questions of `docs/ddi/open-questions.md` that it can (moved to topic files) |
| D1 | 3D on the card from the HAL: the method sequences of `shader/tests/gpu/gpu3d.c` moved into `pushbuf/` and shared; a channel per context; render targets block-linear (a linear colour target with Z is refused by the G92, STATUS.md 2026-11-03) as shadows of DirectDraw's surfaces, copied to the linear surface on Flip, Blt and Lock; Z buffers (D16, D24S8); Clear2 and DP2 CLEAR | a test program clears colour and Z and reads both back through Lock |
| D2 | Pre-transformed draws: DP2 primitives (lists, strips, fans, indexed), vertex data into a ring, vertex fetch, viewport and D3D pixel centres, pass-through vertex program, fixed-function pixel program for diffuse/specular; depth, cull, blend, alpha test, shade and fill render states | a test program draws known scenes on the HAL device and on the reference rasterizer and compares them |
| D3 | Textures: CreateSurface for textures (block-linear with a staging copy for Lock), CreateSurfaceEx handles, TEXBLT, TIC/TSC from the texture stage states, 16/32-bit RGB and DXT1-5, the fixed-function pixel pipeline | the test program's texture cases against the reference rasterizer |
| D4 | Transform and lighting: untransformed vertices, SETTRANSFORM, lights, material, fog, clip planes through the fixed-function vertex programs | the test program's T&L cases against the reference rasterizer |
| D5 | The DX7 SDK Direct3D samples (`tests/sdk/README.md`) | each runs right, photographed |
| D6 | 3DMark2000; then the phase 5 gate | STATUS.md gate, owner sign-off |
| D7 | The DX8/DX9 runtime path with the same fixed function: GetDriverInfo2 caps (D3DCAPS8/9 without shaders), the DX8 format list, the DX8/DX9 DP2 tokens | DX8.1/DX9 SDK fixed-function samples |

Design decisions taken for D0 (2026-11-03):

- Direct3D lives in `d3d/` of the same shared DLL. DDHALINFO carries flat
  32-bit pointers to the global driver data and the DX3 callback table
  in the DLL's shared data; GetDriverInfo answers D3DCallbacks2/3,
  D3DExtendedCaps, ZPixelFormats, D3DParseUnknownCommandCallback and
  Miscellaneous2Callbacks (CreateSurfaceEx, GetDriverState,
  DestroyDDLocal). The sequence was studied in ref/vmhal9x (MIT), which
  keeps its D3D state in a second, per-process DLL; nothing is copied.
- Contexts and surface handles are global tables (the DLL's data is
  shared); handles are keyed by DirectDraw local object and handle, as
  CreateSurfaceEx gives them. The runtime's parser for unknown tokens is
  kept per process, since it lives in each process's runtime DLL.
- No hardware T&L until D4: the runtime transforms and lights in
  software and sends pre-transformed vertices. No GetDriverInfo2 until
  D7, so only DX7 caps are asked for.
- Textures, Z buffers and offscreen 3D targets are pitch-linear buffer
  objects in D0, and 3D flip chains use the VBE-window chain of H3. D1
  moves render targets and Z to block-linear storage (a linear colour
  target with Z is refused by the G92).
- DrawPrimitives2 walks every DX7 token by its DDK size and hands unknown
  ones to the runtime's parser; D0 only logs (debugcon, a budget of 400
  lines, first sightings of each token, render state and stage state).

Design decisions taken for D1 (2026-11-03):

- The 3D object runs on the DirectDraw channel (every channel has it
  bound, core/gr.c), not on a channel per context as DESIGN.md's ioctl
  table says. Rendering, the shadow copies and DirectDraw's Blt and Flip
  then stay in one order without fences between channels, and Win98
  games run one context at a time. Contexts share the channel's 3D
  state; what a context needs is emitted when it draws (the framebuffer
  so far). **For the owner:** DESIGN.md's CHAN_CREATE row (one channel
  per D3D context) should be reconciled with this.
- Render targets: the 3D engine draws into a block-linear shadow of the
  DirectDraw surface (kind 0x70); the linear surface stays what
  DirectDraw, GDI and the display see. Whichever side was written last
  is the newer one, and the 2D engine copies on the DirectDraw channel:
  linear to shadow before drawing, shadow to linear before a Blt from or
  onto the surface, a Flip to it or a Lock of it. A Blt onto it or a
  writable Lock makes the linear side newer. Shadows follow the memory
  (SURFREC), so flip chains, whose memory moves between surfaces on
  Flip, keep theirs. GDI writes the linear side too where a chain's
  buffer is GDI's screen (offset 0): nv50.drv counts its BitBlt and
  ExtTextOut calls onto the screen while a chain exists (nv50dd.h
  gdiScreenDraws, block version 5), and a shadow of that buffer whose
  count moved since it last agreed with the memory drops its draws and
  takes the memory before the next draw (d3d/shadow.c gdi_check;
  2026-11-18, the UT2003 demo's exit left its last draws on the desktop).
  *T10 (2026-11-10, docs/plans/fsaa-plan.md; written, not yet run):* a shadow
  may hold 2, 4 or 8 samples a pixel (core/msaa.h: a block-linear
  surface of (w << ms_x) x (h << ms_y) elements of a multisampled kind,
  MULTISAMPLE_MODE with the targets, RT/ZETA sizes in elements, the
  scissors and viewport in pixels) when the application asked for a
  DX8 multisample type on the surface (dwCaps3) or, for a flip chain's
  members, when the `fsaa` setting forces one. The copy to the linear
  surface is then the 2D engine's bilinear resolve (Mesa's
  nv50_blit_eng2d parameters; 8x in two box passes through a 2w x h
  intermediate), the copy from it a point-sampled replication of each
  pixel into its block; everything above (who copies when) is
  unchanged, so Lock and Blt of a forced back buffer work as before. A
  Z buffer bound with a target of another sample count gets a companion
  at that count (shadow_zeta; the two never share contents, logged once
  per buffer). Shadows (every level), intermediates and companions are
  counted in vid_gpu_used, the GPU-only budget (surface.c); a level that
  does not fit falls back one level, logged.
  MULTISAMPLE_ENABLE follows D3DRS_MULTISAMPLEANTIALIAS (default TRUE);
  MULTISAMPLEMASK goes into MSAA_MASK (bit n: sample n) on the
  application's own multisampled targets, 0xffff on a forced level's
  (D3D: no effect on a single-sample buffer) and for clears
  (STATUS.md 2026-11-13).
- ZBIAS (DX5-DX8, D3DPRASTERCAPS_ZBIAS) is a polygon offset toward the
  viewer: factor -n, units -n steps of the Z format the application
  asked for (2^-16 on a 16-bit buffer, 2^-24 on a 32-bit one; the
  buffers are all Z32_FLOAT, whose unit is 2^-24 over [0.5, 1)), Wine's
  legacy depth bias (draw.c emit_rs; measured, STATUS.md 2026-11-13).
- Z buffers are block-linear Z32_FLOAT (kind 0x40), or Z32_FLOAT with an
  8-bit stencil (kind 0x60), whatever depth the application asked for.
  Mesa's kinds for Z16 and Z24S8 are bank-swizzled, which the core does
  not hand out (it has no typed VRAM heap). A float depth buffer is at
  least as precise as 24-bit fixed point over [0, 1]; depth bias units
  differ and wait for a game that needs them. A 16-bit Z buffer has a
  linear R16 twin (its fpVidMem; in system memory when the core maps
  one, else VRAM in DirectDraw's budget) that Lock returns, and an R32
  staging buffer in system memory: when the buffer was drawn into since
  the last lock, M2MF copies the depth raw into the staging buffer and
  the CPU converts it (round(z * 65535)) into the twin; after a writable
  Lock or a Blt (DDBLT_DEPTHFILL goes to DirectDraw's emulation, which
  writes the twin; onto part of the buffer the twin is brought up to
  date first) the CPU converts the twin back and M2MF writes the depth
  before the next draw (d3d/shadow.c zeta_resolve / zeta_upload).
  2026-11-13: both directions go in bands of 512 KB of staging rows,
  each M2MF copy with its own fence, so the CPU converts one band (SSE2,
  d3d/zconv.h) while the next is copied; the resolve leaves the 16-bit
  values it gave the twin in the first half of each staging row, and the
  upload copies back only the bands the CPU changed (compared row by
  row). Motorhead locks writable every frame, reads a few depths (it
  holds the lock 9-90 us) and writes none: at 1600x1200 the lock went
  from 10.4 to 4.8 ms (the frame's draws 2.2 ms, then the copy, which
  M2MF's 2.7 GB/s into system memory bounds) and the write-back from
  1.8 ms of conversion plus a 7.5 MB copy to a 0.7 ms comparison; the
  race 68 -> 127 fps (1024x768: 162 -> 256). Detiling with the 2D engine
  into VRAM first (7 GB/s) did not speed M2MF up. Measured 2026-11-12: the
  2D engine refuses a converting blit from R32_FLOAT (DATA_ERROR), it
  writes system memory at 60 MB/s (M2MF is Mesa's transfer engine), and
  CPU writes into a VRAM twin through BAR1 are uncached (the race below
  10 fps). Motorhead reads the depth at its lights every frame for its
  lens flares and drew none while the lock was refused.
  2026-11-13 (afternoon): the conversion runs on the card (d3d/zpass.c):
  inside that Lock (never elsewhere: no pass, no allocation, no method
  for an application that does not lock its Z buffer) the depth is bound
  as texture 0 (TIC/TSC entry 2047, Mesa's ZF32 sampler view,
  unnormalised coordinates, point sampling) and one quad over the buffer
  runs the internal program SH_INT_ZCONV16_FP (shader/frontend/
  internal.c, placed at D3D_CODE_INTERNAL of the code segments, below
  which the program cache stays), which writes round(z * 65535) by
  zconv.h's rule into an R16_UNORM target, block-linear in VRAM, made at
  the first such Lock and freed with the Z buffer (GPU budget); no Z is
  bound for the pass, and the 3D state is emitted again at the next draw
  (d3dhw_state_lost). M2MF copies it into the twin in the same bands,
  half the bytes; the CPU copies each band into the staging rows as the
  write-back's snapshot while the next is copied. Bit for bit the CPU's
  values on 1.92 million depths on the card (every step, every rounding
  edge and its neighbouring floats, NaN, infinities, denormals; `shader-gpu
  zconv`). Motorhead at 1600x1200: the lock 4.83 -> 4.07 ms, 127 -> 142
  fps (1024x768 251 -> 275), measured back to back. PGRAPH runs the pass
  (0.64 ms) and the copies (1.34 ms at 2.9 GB/s) one after the other;
  the 3D engine writes system memory at 0.2 GB/s, so the pass cannot
  replace the copy. The CPU conversion stays as the fallback (no 3D
  context, the target does not fit the budget), logged. The write-back
  direction is the CPU's as before. 24/32-bit and
  stencil Z buffers and multisampled ones are still refused
  (DDERR_CANTLOCKSURFACE, logged); a multisampled companion is neither
  resolved nor uploaded.
- The 3D context's buffers (code, local memory, stack, TIC/TSC tables,
  constants) are allocated on first use and freed when the last process
  detaches the DLL; g3d_init is emitted after each allocation. It also
  defines and binds the four constant buffers (g3d.h `G3D_CB_*`), once:
  between draws the HAL pushes only CB_ADDR / CB_DATA, as Mesa does for
  uniforms. Re-defining and re-binding before every upload let the next
  draw's constants reach the draw still running (3DMark2001's Advanced
  Pixel Shader water, docs/hw/STATUS.md 2026-11-08).

Design decisions taken for D2 (2026-11-03):

- The shader compiler (shader/ir, frontend, backend/nv50) is linked into
  nv50hal.dll with a small C library of its own (crt.c): memory from
  the calling process's heap through kernel32, memmove, a heapsort, a
  vsnprintf for diagnostics. Not msvcrt.dll: the DLL's import table is
  in its shared data and patched once, while msvcrt loads per process.
  No allocation outlives the call that made it: the program cache keeps
  code in the code buffer and copies of the program info and defs.
  The link uses -nodefaultlibs and crt.c has memset/memcpy/memcmp too:
  until 2026-11-03 the gcc driver's -lmsvcrt supplied the memset and
  memcmp that GCC emits on its own, and a second Direct3D process hung
  Windows in its first ContextCreate (docs/hw/STATUS.md). The build
  fails if the DLL imports from anything but KERNEL32, USER32 and (for
  the PsDebug registry value, 2026-11-08) ADVAPI32, the three in the
  shared arena (check_imports --only-dlls).
- Nothing in a callback may take the Win16 lock: callbacks run under
  DirectDraw's and Direct3D's locks, and a thread holding the Win16
  lock may be waiting for those. KERNEL32 functions that thunk to
  16-bit KERNEL do (atoms, for one; disassemble before using a new
  one: a `mov cl, n` / `jmp` into the thunk dispatcher gives it away).
  The per-process VxD handle is validated with a marker page and
  VirtualQuery, not a local atom (vxd.c).
- Pixel centres: XYZRHW vertices go through the fixed-function vertex
  program's screen-to-clip mapping, with the half pixel folded into the
  offset (ffconst.h). The viewport transform maps the result back to
  D3D's screen coordinates plus half a pixel, so D3D's integer pixel
  centres land on the hardware's. PIXEL_CENTER_INTEGER only changes the
  fragment position input, not where pixels are sampled.
- With SCREEN_Y_CONTROL 0, window y is D3D's y, and FRONT_FACE CW
  selects D3D's front faces: D3DCULL_CCW culls back faces, D3DCULL_CW
  front faces.
- Each DrawPrimitives2 call's vertices (system memory) are copied once
  into a 4 MB VRAM ring of four segments, each guarded by the fence of
  its last use. IMM tokens copy their inline vertices separately.
  Indexed tokens send their WORD indices inline (VB_ELEMENT_U16, U32 for
  an odd last one), with VB_ELEMENT_BASE for the start vertex of
  INDEXEDTRIANGLELIST2/INDEXEDLINELIST2.
- Lines are drawn with the hardware's (GL) rules. D3D draws the last
  pixel (LASTPIXEL) and picks rows differently in places; d3dtest
  reports the difference as a known gap.

Design decisions taken for D3 (2026-11-03):

- Textures stay DirectDraw surfaces, pitch-linear, one per mip level,
  so Lock and Blt need nothing new. The 3D engine samples a block-linear
  copy of the whole chain (d3d/texture.c), laid out as Mesa lays out a
  2D miptree: per level the tile mode from its height, the pitch aligned
  to 64 bytes, the rows to the tile height. The copy is made when a draw
  first samples the texture; a level is copied again (2D engine, raw
  bytes) before the next draw that samples it once it was written:
  `SURFREC.cpu_written` is set by a writable Lock and by a Blt onto it, and
  a texture that was rendered into is resolved from its render target
  shadow first. The copies run on the DirectDraw channel ahead of the
  draw; a Lock waits for them (the level's `last_seq`).
- A texture's TIC entry is its slot (0..1023) and is written once when
  the copy is made. Sampler states become TSC entries through a cache of
  512; when it is full the HAL waits for the channel and starts again.
  The CPU writes an entry only while no queued work can read it, and
  TIC_FLUSH, TSC_FLUSH and the texture cache invalidation precede the
  draw that first uses a new entry or new texels.
- A lower mip level or a cube face set as a texture on its own: no
  runtime hands one to the HAL (DX7's SetTexture succeeds and binds
  texture handle 0, seen on the card 2026-11-10; D3D8 takes only whole
  textures), so the stage samples nothing; logged once per context and
  handle (`texture handle 0: no texture ...`, or `a lower level or cube
  face of another texture` should a handle of one ever come). A texture
  whose lower level became the top of a texture of its own first keeps
  only the levels above (logged: `level N ... is already the top of a
  texture of its own`).
- Freeing a texture waits for the DirectDraw channel (no per-texture
  fence yet): textures are freed rarely.
- Texture formats as listed to the runtime: A8R8G8B8, X8R8G8B8, R5G6B5,
  A1R5G5B5, A4R4G4B4, with Mesa's TIC words for the matching gallium
  formats. Colour-keyed textures (D3DPTEXTURECAPS_TRANSPARENCY) are done
  in the pixel program since 2026-11-10 ("Colour keying" below).
- Stencil follows the render states when the Z buffer has stencil
  (Z32F_S8); one-sided only (DX7 has no two-sided stencil).
- DXT1-5: listed as FourCC codes in DDHALINFO and as texture formats.
  The surfaces hold rows of 4x4 blocks packed one after the other (as
  applications copy them), and lPitch is the whole size (DirectDraw
  reports it as dwLinearSize, Windows' behaviour per Wine's tests). The
  block-linear copy is made from blocks as if they were BGRA8 pixels
  (8 or 16 bytes = 2 or 4 pixels) in Mesa's layout from the rows of
  blocks. Rows that are not 64-byte aligned (levels under 32 texels for
  DXT1, 16 for DXT3/5), which the 2D engine does not take, are realigned
  by the CPU into the vertex ring first. DirectDraw's Blt is not offered
  for compressed surfaces.
- Bump maps: V8U8 and X8L8V8U8 (du, dv signed, luminance unsigned in .z
  through the TIC's per-component types and swizzle); the bump-env
  matrices and luminance scale/offset go to the pixel program's aux
  c-space (constant buffer 2). L6V5U5: the G92 reads its 5-bit du/dv
  unsigned (B6G5R5, STATUS.md 2026-11-03), so its block-linear copy is
  X8L8V8U8, converted by the CPU at every upload (`d3d/texconv.h`: D3D's
  normalisation as Windows drivers do it per Wine's test_signed_formats,
  15 -> 1.0, -16 -> -1.0, negative v -> v * 8, positive v -> v * 8 +
  v / 2, luminance round(L * 255 / 63)); the surface keeps its 16-bit
  texels, so Lock, Blt, TEXBLT and managed textures need nothing else.
  The rows are read from the surface's mapping (uncached video memory)
  into a buffer, converted into the vertex ring in bands of up to 1 MB,
  and copied by the 2D engine into their rows of the copy
  (`blt_copy_rows`). Offered in the DX7 texture formats and the DX8
  format list, backed by `d3dtest bump` (its L6V5U5 scenes) and
  d3d8test's texbem with an L6V5U5 map.
- Cube maps: Mesa's layout (faces in D3D's order, each a mip chain, face
  stride = the chain aligned to level 0's tile); DirectDraw creates them
  in video memory only after GetDriverInfo(GUID_DDMoreSurfaceCaps)
  reports DDSCAPS2_CUBEMAP (docs/ddi/d3d-handshake.md).
- Managed textures (DDSCAPS2_TEXTUREMANAGE): the runtime copies the
  system-memory original into its video-memory copy with a DirectDraw
  Blt. DirectDraw's emulation cannot blit bump formats (the draw then
  fails with E_NOTIMPL), so the HAL offers system-to-video blits
  (DDCAPS_CANBLTSYSMEM, SRCCOPY) and does plain same-format copies onto
  its textures with the CPU, every format including DXT; every other
  system-memory blit is handed back to the emulation as before.
- TEXBLT (IDirect3DDevice7::Load) copies with the CPU, level by level
  (the rectangle halved per level), since its source is usually a
  system-memory texture; a destination handle of 0 (preload a managed
  texture) does nothing, as the runtime manages textures here.
- Shared with the OpenGL driver since phase 8's step G3 (2026-11-15,
  docs/plans/opengl-plan.md 4.2): the layout arithmetic (level offsets,
  tile modes, pitches, the face stride, the copy's size), the formats'
  hardware side (TIC word 0, block size, the 2D engine's raw-copy format)
  and the TIC and TSC words are `pushbuf/g3d_tex.c`, built from
  API-neutral descriptions (a format, a 2D/cube/rect geometry; filters,
  wrap per axis, anisotropy, LOD bias and range, border colour, the cube
  clamp as the flag `G3D_SAMPLER_CUBE`). The Direct3D side is
  `d3d/texmap.h` (header only): the DirectDraw formats with the
  `g3d_tex` format of their copy, and `texmap_sampler`, the stage's
  states as a `g3d_sampler` (D3D's filter and address numbers, invalid
  ones as before, MAXMIPLEVEL as the lower LOD end, the ARGB border
  colour, PsDebug's POINT and CLAMP, the forced anisotropy). `texture.c`
  keeps the surfaces, slots, TSC cache, bindings and uploads; `zpass.c`
  builds its depth entries with the same functions. The move changed no
  word: `hal32/tests/test_texmap.c` runs the code as it was
  (`tests/tex_old.h`, texture.c at 6545b0e) beside the new path over
  17 formats, 650250 layouts, 2601000 TIC and 2100676 TSC cases and
  zpass's 8836, compares them word by word and checks the digests
  recorded from the old code before the move (d57540e). One log line
  changed: V16U16 textures are logged at creation with the other signed
  formats (the old test, TIC word 0 masked with 0x7f, never matched it).

Design decisions taken for D4 (2026-11-03):

- The HAL reports D3DDEVCAPS_HWTRANSFORMANDLIGHT, 8 active lights
  (directional, point, spot), texture coordinate generation, material
  sources, vertex fog and the local viewer, so the runtime offers the
  T&L HAL device. Not yet: vertex blending (wMaxVertexBlendMatrices 0).
- User clip planes (6): SETCLIPPLANE planes in world space, moved to
  view space with the inverse of VIEW; the vertex programs write one
  IR_SEM_CLIPDIST output per enabled plane, which the linkage maps right
  after the position (SEMANTIC_CLIP, CLIP_DISTANCE_ENABLE), as Mesa does.
  With a vertex shader bound the planes are in clip space as D3D has it:
  uploaded unchanged, the shader's epilogue writes dp4(oPos, plane)
  (shader/frontend/d3dsm.c), the enable mask is part of the program key;
  d3d8test's four "vs_1_1: ... clip planes" scenes (oPos.w 2, WORLD and VIEW
  not identity, planes changed between draws) pass in the VM, 2026-11-15.
- SETTRANSFORM (DX7 numbers 1-6 and 16-23, and DX8's 256+n), CREATELIGHT,
  SETLIGHT and SETMATERIAL fill the context's shadow (d3d/tnl.c); before
  a draw of untransformed vertices the vertex program's constants are
  computed from it as ffconst.h prescribes: matrices as columns,
  WORLD(n) * VIEW with the normal matrix from the 4x4 inverse, lights in
  view space in the order ff_build_keys gives, the table-fog depth
  select from the projection. Lights live in 128 slots keyed by the
  application's index (`D3D_MAX_LIGHTS`, d3d.h); higher indices are
  ignored.
- D3D's half-pixel offset is in the viewport translation for all vertices
  (XYZRHW's screen-to-clip constants no longer carry it). Depth: clip z
  [0, 1] maps to the viewport's MinZ..MaxZ (ZRANGE) for untransformed
  vertices; XYZRHW z is the depth itself. The viewport is emitted again
  when a draw switches between the two.
- The vertex ring grew to 16 MB (4 MB per call), as the runtime hands
  over whole vertex buffers with T&L.

Design decisions taken for D7 (2026-11-07):

- A DX8-level driver (DDI 8, as ref/vmhal9x): `DDHALINFO_GETDRIVERINFO2`
  and GetDriverInfo2 answering DXVERSION, GETD3DCAPS8 and the DX8 format
  list; everything else DDERR_CURRENTLYNOTAVAIL. The 9.0c runtime runs
  DX9 applications on it through its own conversion. D3DCAPS8 is the DX7
  caps in the DX8 layout plus BLENDOP and COLORWRITEENABLE (d3d8test),
  `MaxStreams` 16 (declarations over streams, below), no shader
  versions (phase 6), `MaxPointSize` 1 (the
  runtime emulated sizes and sprites; 64 and `D3DFVFCAPS_PSIZE` since
  2026-11-09, points below), 32-bit indices.
- One vertex layout type (`D3DVLAYOUT`, d3d.h) for FVF codes and DX8
  declarations: per fixed-function input its stream, offset, components
  and the hardware's attribute format. CREATEVERTEXSHADER without code
  parses the declaration into a table keyed by (context, handle), 512
  entries in the shared data; SETVERTEXSHADER copies the layout into the
  context (an FVF code is parsed there). The parser knows every DX8 data
  type (FLOAT1-4, D3DCOLOR, UBYTE4, SHORT2/4) and SKIP, but for
  fixed-function processing the DX8 runtime only accepts the FVF's types
  and refuses SKIP (d3d8test's probe, 2026-11-07), so the rest waits for
  vertex shaders. Blend weights, tweening and the tessellator are
  refused (not advertised).
- DX8 draws (DRAWPRIMITIVE and relatives) copy, per stream the layout
  reads, the vertex range they use into one vertex-ring allocation (each
  stream 16-byte aligned), and bind one hardware vertex array per
  attribute at its stream's copy plus the element's offset, with that
  stream's stride. All streams start at the same vertex index; the
  tokens that give stream 0's start in bytes (DRAWPRIMITIVE2,
  CLIPPEDTRIANGLEFAN, DRAWINDEXEDPRIMITIVE2) give the others theirs as
  that offset over stream 0's stride. Indices are pushed inline (`VB_ELEMENT_U16/U32`, rebased to the copied range).
  Vertex and index buffers stay in system memory (no execute-buffer
  callbacks); video-memory buffers and the GPU's own index fetch are an
  optimisation for later.
- The DX8 runtime's CreateSurfaceEx locals do not outlive the call (its
  system-memory buffers, and its video-memory textures, whose global is
  not the one CreateSurface tagged). The handle table keeps a copy of
  every non-flip surface's local, global and more structures, with the
  attach list rebuilt from the copies and our record in the copy's
  `dwReserved1`. DestroySurface finds an entry with a copy by our record
  of the memory and its address, which the entry keeps itself
  (`d3d/hown.h`, `hal32/tests/test_hown.c`), never by the local
  CreateSurfaceEx brought: that local's address comes back as another
  surface's local, in another process too (docs/ddi/runtime.md section
  9). Until 2026-11-14 the local was matched as well, and a DX7 process
  releasing textures took a D3D8 process's handles with them: the vertex
  buffer's (every draw refused from then on) or a managed texture's
  (its TEXBLT not done: the texture released before it, or no texture;
  `haltest stress 15 d3d8,tex7` 0.4 % of the draws, 0 since). Only an
  entry without a copy (a flip chain member, whose local the table hands
  out and which therefore lives) is found by its local. A copy is used
  only by the process whose heap holds it: a lookup from another process
  finds nothing, and an entry that goes takes its copy off that
  process's contexts only (two processes' heaps give out the same
  addresses). A TEXBLT whose handles do not resolve is logged (`TEXBLT
  from handle N (no such handle) ...: not copied`, the first 8).
- DX8 contexts (ContextCreate interface 4) send D3DTEXF_* filter values;
  they are mapped to the DX7 numbers the sampler code reads (the DX8
  defaults arrive as MIPFILTER 0, which DX7 does not have).

- State blocks (DP2 STATESET) are the driver's job on the DX8 runtime,
  for non-pure devices too (OptimizedMesh: 116446 in one context).
  Between BEGIN and END the recordable state tokens are copied raw into
  the block and not executed (as vmhal9x); EXECUTE replays them through
  the normal token path; CAPTURE rewrites each recorded value from the
  context's current state (stage states from a copy kept as the runtime
  sent them, before the DX8 filter mapping). A MULTIPLYTRANSFORM is
  never recorded, it executes: D3D8 applies MultiplyTransform at once
  even while recording (Wine's test_multiply_transform, the card
  2026-11-10). Blocks live in a 1 MB arena
  in the shared data (`d3d/sb.h`), compacted when full; each context
  records into its own block, a block that grows away from the arena top
  moves there (item 11, 2026-11-14; until then one recording at a time
  across every process). The D3D8 runtime hands a block over whole at
  EndStateBlock (docs/ddi/runtime.md section 5).
  CREATE (pure devices only) is logged, not done.
- `D3DPTEXTURECAPS_PROJECTED` is advertised: without it the runtime
  strips D3DTTFF_PROJECTED and the count before the driver sees them.
- A stream stride shorter than the layout is accepted (DX8 does not
  check it): the elements read into the next vertex, past the buffer's
  end as 0. A user-memory stream (SETSTREAMSOURCEUM) has no size the
  runtime tells (DX8 calls carry dwVertexLength 10 whatever they draw):
  each draw reads exactly its vertices, stride bytes each, so nothing
  past the application's last vertex (`DP2 ctx N: ...: stream S from
  user memory: ...` logs the first eight).

Progress: **D7 started 2026-11-07**: d3d8test 52 checks, 0 failures;
3DMark2001 SE completes (5345 3DMarks, the shader tests skipped as "not
supported by hardware"); d3dtest still 125, 0. Same day: lights keyed
by the application's index, mipmapped cube maps in every format,
vertex declarations over up to 16 streams; state blocks, projected
texture coordinates, short strides (d3d8test 121 checks, 0 failures);
the DX8.1 SDK samples (tests/sdk/README.md). Open: D3DCAPS9
(`GETD3DCAPS9`) if a DX9 application needs it.

Design decisions taken for points (phase 6, 2026-11-09; Mesa nv50's
rasterizer state, `nv50_sprite_coords_validate`, `fp_linkage_validate`):

- The size is the vertex program's point size output where there is one
  (`SEMANTIC_PTSZ` from the linkage): the fixed-function vertex program
  writes it for every point list (D3DRS_POINTSIZE or the vertex's PSIZE,
  POINTSCALE_A/B/C for untransformed vertices, clamped to POINTSIZE_MIN
  and the smaller of POINTSIZE_MAX and 64; `ffvs.c gen_point`); an
  application's vs 1.1 has its oPts clamped the same way by a front-end
  epilogue (`sh_parse_opts.vs_psize_clamp`, the bounds in the aux
  c-space at `IR_AUX_PSIZE`; Wine clamps gl_PointSize alike). A vertex
  shader without oPts draws at `POINT_SIZE`, D3DRS_POINTSIZE clamped by
  the HAL. 64 is Mesa's `max_point_size` for nv50 (`D3D_MAX_POINT_SIZE`).
- A point that can be other than one pixel (a size other than 1, PSIZE,
  scaling, oPts) and every sprite is drawn with `POINT_SPRITE_ENABLE`:
  GL's sprite rasterization, the square [x - s/2, x + s/2) under the
  fill rule, which is D3D's; GL's plain points round their size. Plain
  one-pixel points, and every other primitive, keep g3d_init's state.
- D3DRS_POINTSPRITEENABLE: `POINT_COORD_REPLACE_MAP` replaces every
  component of each texture coordinate the pixel program reads by the
  point coordinate (s, t, 0, 1) (`sh_nv50_linkage.point_coord_map`);
  `POINT_SPRITE_CTRL` origin UPPER_LEFT puts (0, 0) at the point's first
  window row, D3D's top (SCREEN_Y_CONTROL 0: window y is D3D's y).
- PsDebug bit 10 (0x400) switches `POINT_RASTER_RULES` from OGL (Mesa's)
  to D3D for every point draw, should the squares come out a pixel off
  on the card (rnndb: "affects at least X coord mode").
- d3d8test `points:` scenes back `MaxPointSize` 64 and
  `D3DFVFCAPS_PSIZE` (CLAUDE.md rule 1).

Design decisions taken for legacy Direct3D (2026-11-10; the owner wants
DX5/DX6 games supported without costing performance, docs/history/open-points-2026-11-13.md
section 3 "Pre-DX7 behaviour"):

- **D3DRS_DITHERENABLE** (every interface): the 3D class has no dither
  switch (rnndb, Mesa nv50), so the pixel program dithers, last, after
  the fog stage: a 4x4 ordered (Bayer) dither from the fragment
  position, `shader/frontend/dither.c`. `prepare()` puts the render
  target's class into `ff.rt_dither` by the format the 3D engine renders
  (`sh_fmt`: B5G6R5 -> 565, BGR5_A1/X1 -> 555); the fixed-function key's
  `dither` and, behind an application's ps 1.x, the epilogue option
  `sh_parse_opts.ps_dither` follow `ff_dither_mode` (DITHERENABLE on and
  a 16-bpp target). 32-bpp targets ignore the state, as NVIDIA's drivers
  of the time did (their dither worked below 8 bits a channel only; not
  verified here), and their programs are byte for byte the ones of
  before (3000 random keys compared, commit `p6: legacy: 16-bpp ordered
  dither in the pixel programs`). The program computes the ideal
  ordered-dither step q itself and writes the middle of q's 8-bit
  bucket, which the G92's ROP (an 8-bit value, then its top bits, not
  exact at the half-way points; measured 2026-11-10, docs/hw/STATUS.md)
  maps back to q with 1.5 or more eighths of margin. Cost when on: 51
  NV50 instructions more for the default stage-0 program (16 -> 67),
  only in those programs. The dither runs before blending (hardware dithers after
  it); DITHERENABLE stays a raster-only state (a new key is a new
  program, which marks the constants itself). Logged once:
  `3D: DITHERENABLE into a 16-bpp target: the pixel programs dither`.
- **Pre-DX7 contexts** (ContextCreate interface 1/2, IDirect3DDevice2/3;
  `d3d/legacy.c`, tables in `d3d/legacy.h`, tested by
  `hal32/tests/test_legacy.c`): the runtime passes such an application's
  DX5/DX6 render states through, so `d3d_set_rs` maps the texture ones
  to stage 0 the way Wine's ddraw (`d3d_device3_SetRenderState`) does,
  checked against ref/wine on 2026-11-10 (vmhal9x's `MesaApplyDX5TexBlend`
  departs from it where it looks wrong, legacy.h):
  TEXTUREHANDLE binds stage 0; TEXTUREMAPBLEND DECAL/COPY = SELECTARG1
  texture for colour and alpha, MODULATE = texture x current with the
  texture's alpha if it has an alpha channel else the vertex's,
  MODULATEALPHA = both multiplied, DECALALPHA = BLENDTEXTUREALPHA with
  the vertex alpha, ADD = texture + current with the vertex alpha;
  DECALMASK/MODULATEMASK ("not supported", DX6 SDK) as DECAL/MODULATE
  and not advertised; TEXTUREMAG/MIN to MAG/MIN/MIPFILTER (MIPNEAREST
  point + nearest level, MIPLINEAR bilinear + nearest level,
  LINEARMIPNEAREST point + between levels, LINEARMIPLINEAR trilinear);
  TEXTUREADDRESS(U/V), BORDERCOLOR, MIPMAPLODBIAS and ANISOTROPY to the
  stage-0 states of the same name. The last write wins (a runtime that
  translates as well, as it did MODULATE for Motorhead, is followed).
  MODULATE's alpha is chosen again at every stage-0 texture change, and
  an ALPHAOP the runtime writes is replaced by that choice, while stage
  0 still looks like MODULATE (`legacy_fits_modulate`); an application
  setting stage 0 otherwise is left alone. TEXTUREPERSPECTIVE,
  MONOENABLE, ZVISIBLE, SUBPIXEL(X), FLUSHBATCH,
  TRANSLUCENTSORTINDEPENDENT and the stipple pattern words are ignored
  (the hardware does what they ask, or they need a state that is
  logged); ANTIALIAS, WRAPU/V, LINEPATTERN, ROP2, PLANEMASK,
  STIPPLEDALPHA, STIPPLEENABLE and EDGEANTIALIAS
  are not drawn (no caps bit claims them) and logged once when set to
  other than their default. COLORKEYENABLE is a DX7 state as well and
  goes the DX7 way (colour keying below), and so does ZBIAS (a polygon
  offset, above). Nothing of this runs per draw; DX7+ contexts are
  untouched. DX6-and-older lighting (attenuation) is the runtime's: these
  interfaces have no hardware T&L, so the runtime lights and sends TL
  vertices (FF.md section 8).
- **Colour keying** (D3DRENDERSTATE_COLORKEYENABLE, DX5-7; 2026-11-10,
  branch `op910`): with the state on and a source colour key on stage
  0's texture (the surface local's DDRAWISURF_HASCKEYSRCBLT and
  ddckCKSrcBlt, from DDSD_CKSRCBLT or a later SetColorKey: read at every
  keyed draw, nothing cached), the pixel key's `ckey` makes the program
  discard texels within the key's range in all four channels
  (shader/frontend/FF.md "Colour keying"): `d3dtex_ckey` decodes the key
  by the surface's masks into c[12..13] (`texconv_ckey`: value / (2^bits
  - 1) minus / plus half a step, a missing alpha always matching), and
  prepare() marks the pixel constants when that range changes. Off, or
  an unkeyed texture, gives the programs of before. Decisions (FF.md
  section 6 item 13): stage 0 only, as Wine (a key on a later stage's
  lightmap would punch holes); the filtered sample is compared, exact
  for point sampling, and with bilinear filtering only pixels whose
  texels are all key are discarded (a one-texel fringe of the key's
  colour, as in Wine); keys on non-RGB textures (bump, DXT) are logged
  and ignored. DX7's COLORKEYBLENDENABLE (key texels as transparent
  black, blended) is not done: logged once, keyed texels are discarded
  as without it; no D3DPTEXTURECAPS_COLORKEYBLEND. Logged once when
  keying first happens (`3D: COLORKEYENABLE with a keyed texture`).
  Caps (the branch's last commit, so it can be dropped alone):
  D3DPTEXTURECAPS_TRANSPARENCY in the DX5-7 primitive caps on `d3dtest
  ckey`'s CK and L3/L2 colour key lines; masked out of D3DCAPS8 (bit 0x8
  is not defined in DX8, which has no colour keying).
- **Caps** (the branch's last commit, so it can be dropped alone):
  dwTextureBlendCaps DECAL, MODULATE, DECALALPHA, MODULATEALPHA, COPY,
  ADD (not the two MASK values) on `d3dtest legacy`'s `L3`/`L2
  TEXTUREMAPBLEND` lines; D3DPRASTERCAPS_DITHER (DX7 and DX8) on
  `d3dtest dither`'s `dither:` lines (CLAUDE.md rule 1).

## PsDebug: bisecting a ps 1.4 shader in the VM

`HKLM\Software\nvlegacy\nv50`, DWORD value `PsDebug` (absent = 0), read
at every ContextCreate (so: set it, then start the application; the log
says `PsDebug <value> (was ...)` when it changes). It applies to
applications' ps 1.4 programs only; everything else draws as always.
Made for 3DMark2001 SE's Advanced Pixel Shader water (docs/hw/STATUS.md
2026-11-08), but the output modes work on any ps 1.4 shader.

| Bits | Value | Effect |
| --- | --- | --- |
| 0-3 | 0 | normal output |
| | 1 / 2 / 3 / 7 | r1 / r2 / r3 / r4 as the program leaves them (the water: reflection fetch, refraction fetch, the lrp weight r3 * r4, the r4 fetch) |
| | 4 | r1.xy at the phase marker (the water: the bumped reflection coordinates) in red / green, blue 0 |
| | 5 | r0.xy at the phase marker (the water: the bump map's du, dv) as 0.5 + 0.5 x, blue 0.5 |
| | 6 | r0 before the shader's last instruction (the water: the lrp, before `mul r0, r0, c0`) |
| | 8 | c0 (as the shader reads it, clamped to [-1, 1]) |
| 4 | 0x10 | texture register blocks placed as before 2026-11-08 (unaligned; the water: $r1 $r11 $r7 $r15 $r19) |
| 5 | 0x20 | the program waits for each texture fetch right after issuing it (no two fetches in flight) |
| 6 | 0x40 | every implicit-LOD fetch as `texlod` with LOD 0 (no derivatives, no LOD) |
| 8 | 0x100 | the samplers of the draw: point filtering, no anisotropy, mip filter none, LOD clamped to 0 |
| 9 | 0x200 | the samplers of the draw: CLAMP_TO_EDGE on u, v and w |
| 10 | 0x400 | every point draw (any program): `POINT_RASTER_RULES` D3D instead of OGL (points, above) |

Output modes (alpha 1) keep the shader's own result in the program,
multiplied by 0 and added (MUL_ZERO_WINS makes that exactly +0), so the
program still makes every fetch in the same order with its blocks in the
same registers (mode 5 excepted: r0.xy stays live, the phase-2 blocks
move). What the program computes from a fetch result read too early
(modes 3 and 6) shows as computed; a fetch result itself (modes 1, 2, 7)
is read at the end, when it has long arrived. Bits 0-6 are part of the
program cache key; the log names the value each application program was
compiled with and where a ps 1.4 program's fetches landed (`texture
blocks at $r4 $r12 ...`). `shader/tests/test_aps.c` checks the compiler
bits on the water through the interpreter and the simulator. The
experiments and what each outcome means: docs/hw/STATUS.md 2026-11-08
("APS water: a half-warp at a time").

Setting it in the guest: a file `psdebug.reg` with

    REGEDIT4

    [HKEY_LOCAL_MACHINE\Software\nvlegacy\nv50]
    "PsDebug"=dword:00000010

and `regedit /s psdebug.reg` (dword:00000000 to switch it off).

The registry is read through ADVAPI32 (RegOpenKeyExA / RegQueryValueExA /
RegCloseKey), which on Win98 SE are VxDCalls into VMM's registry
(RegOpenKeyExA pushes service 0x10011 and calls KERNEL32 ordinal 2: no
16-bit thunk, no Win16 lock) and live in the shared arena (ADVAPI32's
image base 0xBFE80000, as KERNEL32 0xBFF70000 and USER32 0xBFC00000), so
the DLL's one import table holds in every process; check_imports allows
kernel32, user32 and advapi32.

## The CPU-time changes of 2026-11-09

Until 2026-11-10 each of these changes, and the Flip lead bound of the
evening, could be switched back to the behaviour before it with bits of
the registry value `PerfOff`, to bisect a regression in one VM run.
They were removed once measured: the changes together gave 3DMark2001
+13 %, and the lead bound fixed the vsync-off stutter at no score cost
(docs/hw/STATUS.md: 2026-11-09 "HAL CPU-time changes", 2026-11-10
run 4). The old behaviour is in git, in the
commit before the one that removed the switches (`p6: hal: drop the
PerfOff switches`). What each change does, and what to look for when
it is suspected:

- **Handle lookups** (d3d/context.c, d3d/hidx.h): `(DirectDraw local,
  handle)` hashed to a chain of table entries; the match is still the
  entry's own fields, so an entry in no chain is found by nothing (the
  log says `handle N (entry M): not in the hash index` if one ever goes
  missing). `lookup steps` in the profile drops from about 1400 per
  lookup to about 1. A vertex or index buffer's local that is this
  process's copy (SURFCOPY) is not probed with IsBadReadPtr any more.
  Suspect it for: draws refused with "no vertices on a stream" / "no
  index buffer", textures or render targets not found.
- **Log output** (nv50hal.c): `REP OUTSB` per line. Suspect it for: a log
  with characters missing or doubled.
- **Indices** (d3d/idx.h, dp2.c index_range and vertices_used,
  draw.c draw_elements and draw_indexed): the same index range and the
  same VB_ELEMENT words, 16 bytes at a time; DX7 indexed tokens in
  packets of up to 2047 words instead of a header per pair. The scan is
  kept: DRAWINDEXEDPRIMITIVE's MinIndex/NumVertices are not used, since a
  range wider than the indices copies more vertices than the scan finds
  (applications pass 0..all of the buffer) and a narrower one draws
  spikes (vertices outside the copy read as (0, 0, 0, 0)). Suspect it
  for: spikes, missing triangles, wrong geometry in indexed draws.
- **Constant differences** (pushbuf/g3d.c g3d_cb_update, draw.c
  cb_data): only the words that differ from the HAL's copy of each
  constant buffer go out; `constants` bytes per frame drop. Suspect it
  for: wrong lighting, colours, transforms, fog, the APS water (the
  constants a draw sees are the ones before it plus the changed words).
- **Constant rebuilds** (draw.c d3d_set_rs / d3d_set_tss,
  tnl.c tnl_constants): a render state set to the value it has, or one
  of the raster states no constant reads (Z, stencil, blending, alpha
  test, cull, fill, shade, colour mask), and the stage states other than
  the bump-env ones no longer rebuild the constants; WORLD1..3 are not
  computed for programs that read no constant that far. `vs const` and
  `ps const` counts drop. Suspect it for the same symptoms as the
  constant differences,
  especially after a state change: fog, ambient, texture factor, point
  size, bump mapping.
- **Vertices** (d3d/vtx.h, draw.c copy_streams): a DX8 draw whose
  every stream lies inside a copy made earlier in the same
  DrawPrimitives2 call uses it (`vertex reuses`); a draw that would bind
  exactly what is bound binds nothing (`binds kept`); no
  VERTEX_ARRAY_FLUSH without a CPU write; copies with 16-byte stores.
  Suspect it for: vertices from the wrong object or frame, spikes.
- **Flip runs ahead** (flip.c, "Running ahead"): under the latest-wins rule
  (vsync off, with or without a frame limit by time; vsync on and limits
  counted in refreshes wait as before),
  a Direct3D frame whose rule lets it be shown but whose GPU work is not
  done returns from Flip at once; the first HAL entry that finds the work done writes its start,
  and the next Flip waits for it before anything else. `flip_gpu` waits
  move from the frame's own Flip to the next one and shrink; the flip
  log's `written after Flip returned (run ahead)` counts them. Suspect
  it for: tearing with vsync on, a frame shown late or not at all, a
  program that stops drawing and shows the frame before its last.
- **Lead bound** (flip.c flip_lead, `FLIP_LEAD` 2, core/settings.c
  `nv50_flip_lead`): under latest wins a Flip whose target is queued (the
  last start not taken yet) or is the start on screen returned without any
  GPU wait, so between two take points the CPU submitted as many frames as
  the pushbuffer holds (3DMark2001's fill-rate tests: tens to hundreds),
  and the first write after the take waited for the GPU to get through
  them all: the animation froze and jumped, 4-8 starts a second
  (OPENPOINTS, the vsync-off stutter). Now every Direct3D Flip under
  latest wins first waits for the GPU work of the Flip two before it: at
  most two frames ahead, the GPU always fed, every wait at most two
  frames. `flip_lead` in the profile's waits, `held to 2 frames ahead of
  the GPU` in the flip log. Suspect it for: a lower score in a GPU-bound
  test (the GPU starving between frames would show as a `flip_lead` wait
  per Flip with the pushbuffer bytes per frame small), a hang at Flip
  (`fence not reached` names PW_FLIP_LEAD's wait).

Not done, and why (2026-11-09):

- **A VRAM copy per DX8 vertex/index buffer, re-copied only where the
  application wrote.** The DX8 runtime keeps these buffers in its own
  system memory (CreateSurfaceEx caps 0x00810800 with DDSCAPS2 0x24/0x28
  vertex, 0x04000004/8 index, dynamic/static) and the HAL is never told
  of a Lock or Unlock of them (no execute-buffer callbacks; the profile
  shows 0.1 Lock calls per frame in 3DMark2001). Without that, a copy
  kept across calls cannot know what changed, and comparing the bytes
  costs as much as copying them. Getting there needs the D3DBuffer
  (DDHAL_DDEXEBUFCALLBACKS) callbacks, with the HAL owning the buffers'
  memory and seeing every lock with its DISCARD/NOOVERWRITE flags
  (docs/ddi/open-questions.md 19 and 21, DESIGN.md "Vertex and index
  buffers"): a DDI change to be traced in the VM first. Inside one call
  the copies are reused (Vertices, above).
- **The REF_CNT at the end of every kick** (blt.c submit, pb_ref). The
  puller waits for the engine to go idle before it sets the counter, so
  every kick drains the GPU (a bubble per DrawPrimitives2 call; 258
  kicks a frame in one 3DMark2001 test). Mesa and nouveau fence with a
  release instead (nv50_screen_fence_emit: QUERY_GET at the end of the
  3D pipeline, the kernel's nv84_fence: a PFIFO semaphore) and do not
  stall the puller. Here every CPU access to GPU-written memory rests on
  REF meaning "all of the channel's earlier work is done": Lock after a
  resolve (a 2D-engine copy), the vertex ring's reuse, texture copies,
  flip_write; nv50.drv and the hang report read REF too. Whether a 3D
  QUERY_GET is written only after the 2D-engine copies before it have
  landed is what docs/hw/bringup.md takes from Mesa, not something
  measured on this card. Not clearly safe without the card: left as it
  is. A test for it: nv50tool, a large 2D copy, then QUERY_GET, read the
  destination's last line the moment the query lands.
- **A bigger pushbuffer** (blt.c HAL_PB_SIZE, 256 KB): the `pb` waits
  (up to 17 a frame in 3DMark2001's Lobby) are the CPU waiting for the
  GPU to fetch; with the constants now sent as differences there is less
  to fetch. The channel is made once per boot, so a new size needs a
  reboot; not changed without a measurement.

## Profile: where the HAL's time goes

`HKLM\Software\nvlegacy\nv50`, DWORD value `Profile` (absent = 0 = off),
read at every ContextCreate like PsDebug. Non-zero switches the profile
on (a value of 500 or more is the summary interval in ms, else 2000);
the log says `profile on: rdtsc N MHz against QueryPerformanceCounter`
(rdtsc is calibrated once, 50 ms against QPC, when it goes on). Off,
every probe is a load and a branch; on, an rdtsc and a few adds, nothing
logged in the hot path (prof.h, prof.c).

    REGEDIT4

    [HKEY_LOCAL_MACHINE\Software\nvlegacy\nv50]
    "Profile"=dword:00000001

Every interval with drawing or flips, at the first HAL exit after it, a
block of five lines `prof #N ...`; at ContextDestroy the same block for
the whole context (`prof ctx N total`; 3DMark2001 makes a context per
test, so that is one test's total). Per frame (`/fr`, frames = flips
taken) or, without flips, per second:

    prof #3 2.0 s: 412 frames (205.9 fps), dp2 3.0/fr, draws 120.0/fr (refused 0.0); in the HAL 2512.3 us/fr of 4856.1 (51.7 %), waiting 830.2 us/fr; clocks core 399 shader 810 memory 399 MHz
    prof #3 us/fr: walk 60.1 scan 3.2 lookup 25.0 prep 210.4 prog 12.3 tex 80.2 rs 30.1 const 250.7 vtx 700.3 idx 90.4 emit 20.1 submit 15.2 shadow 4.1 flip 40.2 vxd 30.3 log 0.1 | wait 830.2 | entries (calls x us) dp2 3.0x560.1 clear 1.0x20.3 flip 1.0x870.4 other 2.0x5.1
    prof #3 waits/fr: flip_gpu 1.0x800.1us (passed 0.0) ring 0.1x290.0us (passed 0.9) pb 0.0x0.0us (passed 0.0)
    prof #3 counts/fr: kicks 5.0 fence reads 12.0 tex flushes 1.0 tex binds 130.0 tex binds emitted 40.0 program binds 20.0 rs 60.0 viewports 2.0 vs const 120.0 ps const 120.0 stream binds 120.0 lookups 240.0 lookup steps 9000.0 vxd 3.0 resolves 1.0
    prof #3 bytes/fr: vertices 2400000.0 indices 60000.0 constants 500000.0 pushbuffer 700000.0 index scan 30000.0 gpu copies 3145728.0; vxd calls (x us): status 2.0x8.1 base 1.0x9.2

(numbers invented to show the format). Line 1: the interval, frames and
fps, DrawPrimitives2 calls and draws, the time inside HAL entry points
against the wall time (the rest is the application, the runtime and
everything else), the time spent waiting, the clocks (CLOCKS_GET). Line
2: exclusive time per category (prof.h PC_*; they add up to the time in
the HAL), then the entry points with calls x average inclusive us.
`walk` is DrawPrimitives2's own token walk and state tokens, `scan` the
pass that finds the vertices a DX7 call uses, `lookup` surface handle
lookups, `prep` draw validation (keys, lights), `prog` program lookups
and binds, `tex` texture binds and uploads, `rs` render state and
viewport methods, `const` constant uploads, `vtx` vertex copies into the
ring and stream binds, `idx` index range scans and inline indices,
`emit` the draw methods, `submit` the kicks, `shadow` render target
copies, `cpucopy` CPU copies (Blt from system memory, TEXBLT,
BUFFERBLT). Line 3: each wait site (prof.h PW_*) as times waited x
average us, and the times the site found nothing to wait for; `Flip held
by WASSTILLDRAWING` is the time from a refused Flip to the one taken (the
runtime's spin, outside the HAL). Line 4: counts (prof.h PK_*): kicks
(each ends with a REF_CNT, which makes the FIFO wait for the engine to
go idle), fence reads (uncached control page reads, about 1.3 us each
under VFIO), texture cache flushes (each with GRAPH_SERIALIZE), the state
the draws emitted again (since 2026-11-09 `vs const`/`ps const` are the
sets built, `vertex reuses` the DX8 draws that took an earlier copy of
their call, `binds kept` the stream bindings not emitted again, `lookup
steps` the hash chain entries compared). Line 5: bytes: vertices the
CPU copied into the ring (VRAM through BAR1), indices and constants
pushed inline (constants: only the words that changed), the whole
pushbuffer, CPU copies, indices read on the CPU, 2D-engine copies; the
VxD calls by code.

## Phase 3 plan (DirectDraw HAL)

Steps in order; each is done when its check passes on the card and the
result is in `docs/hw/STATUS.md`.

| Step | What | Done when |
| --- | --- | --- |
| H0 | Hand-off. nv50.drv answers `DCICOMMAND` (`ddhandoff9x.h`): DDVERSIONINFO, DDNEWCALLBACKFNS (keeps DDRAW16's `SetInfo`), DDGET32BITDRIVERNAME (`NV50HAL.DLL`, `DriverInit`, the shared block's flat address), DDCREATEDRIVEROBJECT (current mode into the block, `SetInfo`). nv50hal.dll (MinGW recipe, docs/toolchain.md): `DriverInit` fills DDHALINFO, caps and callback tables inside the shared block, with 16:16 pointers made from the block's selector; nothing accelerated yet | a test program (`tools/win98/ddtest`) gets a DirectDraw object with our caps, locks the primary, writes pixels, reads them back with GDI |
| H1 | Surfaces in video memory: CreateSurface/DestroySurface with `BO_ALLOC` (CPU pointer through BAR1, GPU address kept), Lock/Unlock waiting for the surface's last GPU use | ddtest creates, locks, fills and reads back offscreen video-memory surfaces at 8/16/32 bpp |
| H2 | Blt on the GPU: the HAL's own channel (`CHAN_CREATE` through DeviceIoControl), copies, fills, stretches, ROPs, source and destination colour keys (`NV50_2D COLOR_KEY_*`, DESIGN open question), GetBltStatus; ordering against the GDI channel on the primary | a `ddcheck` (like `gdibench check`) compares every Blt case with DirectDraw's own software emulation, pixel for pixel |
| H3 | Flip and vertical blank: `SCANOUT_BASE` (display start inside the VBE framebuffer allocation, as VBE 4F07 does), WaitForVerticalBlank/GetScanLine (VGA input status 0x3DA in the VBE phase), GetFlipStatus | DDEx1-DDEx3 flip without stalls; ddtest measures flips per second |
| H4 | 8-bit palettes: SetEntries through the VGA DAC (as nv50.drv's palette.c) | palette samples (DDEx2/DDEx3, Donuts at 8 bpp) show right colours |
| H5 | Phase 3 exit (DESIGN.md): the DX7 SDK DirectDraw samples of `tests/sdk/README.md` and one DirectDraw game | STATUS.md gate, owner sign-off |

Progress: **H0 done 2026-11-02** (`docs/hw/STATUS.md`, sequence in
`docs/ddi/handoff.md`). **H1 done 2026-11-02** (ddtest, 26 checks).
**H2 done 2026-11-02** (ddtest, 143 checks: fills, copies, source colour
keys and stretches on the GPU against DirectDraw's emulation). **H3**
flips, vertical blank and scan line work (ddtest, 2026-11-02, 167
checks); its SDK check (DDEx1-DDEx3) waits for the DX7 SDK samples.
**H4** palettes reach the DAC, 0.45 ms per 256 entries (ddtest,
2026-11-02, 171 checks). **H5 (samples) 2026-11-02**: DDEx1-DDEx5,
Donuts, Stretch, Wormhole and FSWindow run right on the card
(photographed). DDOverlay reports no overlays and ModeTest lists the
modes. Three driver bugs were found and fixed on the way: the CR34
clobber, stale VxD handles and the flip take point (all in STATUS.md).
The DirectDraw game is next (tests/games.md).

Design decisions taken for H0 (2026-11-02):

- The shared block (`hal32/nv50dd.h`, 16 KB) is DPMI memory (int 31h
  0501h, which lands in the shared arena) that nv50.drv allocates once,
  with an LDT selector over it: a 16:16 address for DDRAW16 and the
  16-bit side, a flat one for the HAL. It is touched only outside
  interrupt time (nv50.drv mirrors the GDI channel's last fence there from
  `kick()`), so it need not be locked. DDHALINFO and its tables contain only 4-byte members
  (`hal32/ddi/ddrawi9x.h`), so the HAL can build them there with 16:16
  pointers for DDRAW16, using the headers that `make ddi-check` verifies,
  and nv50.drv needs no 16-bit DDK structures beyond a DWORD view of the
  mode-dependent fields (current mode, primary, heaps), which it refreshes
  on every DDCREATEDRIVEROBJECT (a mode change calls it again without
  calling the HAL).
- vmdisp9x's dddrv.c (16-bit) and vmhal9x's vmhal9x.c/ddraw.c (32-bit)
  are the reference for the sequence; nothing is copied (owner decision
  2026-11-01 for the 16-bit headers applies to the hand-off code too).

Design decisions taken for H1 (2026-11-02):

- Surfaces are driver-allocated as DESIGN.md says, not carved by the
  runtime from heaps in `vmiData` (vmhal9x's way, `DDHAL_PLEASEALLOC_*`):
  CreateSurface allocates a VRAM buffer object per offscreen surface
  (`BO_ALLOC`, pitch-linear, `CPU_MAP`), sets `fpVidMem` to its BAR1
  address and `lPitch` (a multiple of 64, as the 2D engine needs), and
  keeps the BO handle and GPU address in a record that
  `DDRAWI_DDRAWSURFACE_GBL.dwReserved1` points to. DestroySurface frees
  it. The primary and anything H1 does not place yet (flip chains,
  overlays, textures, Z buffers, execute buffers) stay with the runtime.
- GetAvailableVidMem: no heaps, so the runtime asks GetDriverInfo
  (`GUID_MiscellaneousCallbacks`, GetAvailDriverMemory). Total = the
  Windows-facing VRAM total (256 MB cap) less the window the primary
  lives in (`fbWindow`: 31 MB from the native base, 16 MB on the VBE
  path; 225 and 240 MB, 241 MB with the 16 MB window before
  2026-11-15); free = total less our surfaces (`vid_used`). The
  GPU-only copies (textures' copies, render-target shadows, Z companions,
  the 3D context's buffers) have their own budget since 2026-11-10
  (`vid_gpu_used` against the core's VRAM heap beyond the window and the
  Windows-facing total, surface.c vid_budget_init; about 700 MB on the
  1 GB card): what Windows sees is unchanged, a refusal is logged.
- The HAL's data is shared by all processes (sections shared), but a
  DeviceIoControl handle belongs to one process: the HAL keeps one handle
  on nv50core.vxd per process, in a table keyed by process id, opened on
  first use and closed in DLL_PROCESS_DETACH. Buffer objects are global in
  the VxD, so a surface may be freed from another process than the one
  that made it (the runtime does this when a mode change loses surfaces).
- The buffer objects only one process uses (a surface's memory, its
  shadows and Z companions, a texture's copy) are handed to it with
  BO_OWN (`vxd_bo_own`, 2026-11-10): the VxD frees them if Windows
  destroys the process without DirectDraw's cleanup (vxd/README.md). The
  shared ones (the DirectDraw channel, the 3D buffers) stay nobody's.
  The HAL's own records of such a process (its SURFRECs, `vid_used`)
  still go only with DirectDraw's cleanup (DestroySurface); a late
  BO_FREE of a reclaimed BO logs `BO_FREE N: error 87` and frees nothing.
  A process killed inside a HAL entry point can leave methods written and
  not kicked in the shared pushbuffer, naming its own buffers, and it
  leaves the HAL lock owned: the next entry from any process takes the
  lock over at once (`lock: owner pid N (tid T) died inside E after M ms:
  taken over by ...`) and `hal_recover` drops the words and emits the 2D
  and 3D state again (item 11, 2026-11-14; docs/plans/hal-lock-plan.md).
  With `LockOff` the detector of before applies (`chan_drop_dead`, `pid N
  died inside the HAL: M words ... dropped`).
- A fault inside an entry point (stabilisation item 12, 2026-11-14;
  `guard.c`, `seh.h`, docs/plans/seh-plan.md) no longer hangs Windows.
  Every callback is a `HAL_ENTRY` (hal.h): `hal_call` links a frame at
  `fs:[0]` around `hal_enter`, the body and `hal_leave`. Its handler, in
  this order: logs `FAULT in <entry> (pid, tid): <code> at eip <eip>
  (nv50hal+<offset>); <registers>; stack ...; lock depth; unkicked words;
  fault n of this process, m in all` (the first 8 faults of a process in
  full, then one line at every power of two); writes the entry's fault
  answer (`DDERR_GENERIC` in the result field and HANDLED; DrawPrimitives2
  with `dwErrorOffset` 0; ContextDestroy frees the slot and answers DD_OK;
  CreateSurface and CreateSurfaceEx free what the HAL holds of the call's
  surfaces, which the runtime never destroys after a failed creation);
  runs `hal_leave_fault` (unkicked words dropped, the 2D and 3D state
  emitted again, the lock given back, or one level for a nested entry);
  unwinds with KERNEL32's RtlUnwind; and returns the answer to the
  runtime from the trampoline: `FAULT in <entry>: answered 80004005,
  returns 1 (handled); lock given back`. A fault inside the handler's own
  stages goes on with the next stage. A Direct3D context that faults 16
  times is dead (`context n ... is dead`): its entries answer
  `D3DHAL_CONTEXT_BAD` without running until ContextDestroy; a state block
  it was recording is marked broken. The `nv50hal+offset` of a FAULT line
  is a function in `build/win98/hal32/nv50hal.map`. Switches
  (`HKLM\Software\nvlegacy\nv50`): `SehOff` = 1 (no frame: a fault hangs
  as before), `SehTest`, `SehTestPid`, `SehTestAfter`, `SehTestCount`
  (fault injection, `haltest fault`; docs/testing.md). Not covered: a
  fault in ring 0 (inside a VxD call), a stack that is gone, memory
  overwritten before the fault, a hang without a fault.
- The 3D buffers go when the last process that has the DLL loaded
  detaches: the processes are kept as pids (nv50hal.c `attached`), and a
  detach drops the ones that are gone (a killed process gets no
  DLL_PROCESS_DETACH), logged as `pid N left without a detach`.

Design decisions taken for H2 (2026-11-02):

- DirectDraw has its own channel (`NV50_CLIENT_DDRAW`, appended to api.h),
  one for all processes, created by the first DriverInit; its id, control
  page and `struct pb` live in nv50.drv's shared block, which outlives the
  DLL (it unloads whenever no program uses DirectDraw). DESIGN.md says
  both "its own channel" (the nv50hal.dll section) and "one [channel]
  shared by GDI and DirectDraw" (the CHAN_CREATE row of the ioctl table);
  this follows the former. Sharing the GDI channel would need nv50.drv's
  pushbuffer state in shared memory and a lock between 16-bit GDI code and
  32-bit HAL threads around every write. **For the owner:** the table row
  should be reconciled.
- Ordering with GDI. A HAL blit that touches the primary waits for the GDI
  channel's last fence first (as Lock does), and for its own fence before
  Blt returns. Anything GDI does afterwards therefore comes after it,
  without nv50.drv knowing about the HAL. Blits between offscreen surfaces
  stay asynchronous; each surface records the last fence that used it
  (Lock, GetBltStatus and DestroySurface wait for it). An asynchronous
  primary needs a protocol both sides follow: publishing fences and
  waiting for each other's either races (a kick between the other side's
  check and its publish) or deadlocks (each waits for the other's
  unsubmitted work) without a lock shared by nv50.drv and the HAL. Left
  for when measurements ask for it.
- Caps follow ddcheck (ddtest's bltcheck: the HAL on video memory against
  DirectDraw's emulation on system memory): DDCAPS_BLT,
  DDCAPS_BLTCOLORFILL, the SRCCOPY ROP, DDCAPS_COLORKEY with
  DDCKEYCAPS_SRCBLT, DDCAPS_BLTSTRETCH with the stretch/shrink FX caps
  (integer and arbitrary). Not on the GPU, so not advertised: other ROPs,
  destination colour keys, key ranges, mirroring, keyed blits from
  surfaces with an alpha channel; DirectDraw's emulation does them.
- Colour keys need OPERATION_SRCCOPY_AND and, at 32 bpp, the source read
  as BGRX8 with a 24-bit key; the X byte of keyed pixels becomes 0xFF
  (docs/hw/STATUS.md). ddtest compares 32-bpp keyed results without it.
- Stretching follows the emulation's sampling rule as measured
  (floor((i*s + e0)/d), e0 = s - d/2 shrinking, s/2 enlarging). It is
  exact against the emulation at 32 bpp unclipped; the emulation's
  clipped, 16-bpp and keyed stretchers differ among themselves by a
  pixel, so there ddtest accepts one source pixel of difference, and it
  checks the GPU against the rule itself (docs/hw/STATUS.md).

Design decisions taken for H3 (2026-11-02):

- The display start in the VBE modes is the VGA CRTC start address
  (CR0D/CR0C/CR35, found with tools/win98/dispprobe; docs/hw/STATUS.md),
  written by the core (SCANOUT_BASE) through the display engine's MMIO
  mirror, CR0C/CR0D as one dword and read back. No VBE call: 4F07 with
  "wait for retrace" takes 32 ms. Native modesetting (EVO) replaces this
  on the parallel track.
- Flip chains live in the VBE window, which is outside the VRAM heap and
  mapped at fb_gpu for the 2D engine: the front at offset 0 (GDI's
  screen, which is what DirectDraw's primary is), the back buffers one
  64 KB-aligned frame apart after it. One chain at a time. While one
  exists nv50.drv keeps its SaveScreenBitmap copies out of the window
  (nv50dd.h halFlipChain). The chain gets the window from the
  framebuffer's base (`fbWindow`): 31 MB on the native path (the 32 MB
  scanout window from 1 MiB, core.h `NV50_BAR1_IDENT_DEFAULT`, since
  2026-11-15), three buffers of every native mode up to 1920x1200x32
  (9024 KB each); 16 MB on the VBE path, where nv50.drv caps it because
  a flip there moves the VGA CRTC start, untested past 16 MB: two
  1600x1200x32 buffers or three at 1280x1024x32. Before 2026-11-15 the
  native path had 15 MB, and 1920x1080x32 and 1920x1200x32 got no chain
  at all. A chain that does not fit gets DDERR_OUTOFVIDEOMEMORY;
  `ddtest flipat W H BPP BACKS` checks one.
- Flip: waits for the target's GPU work, then writes the start, but not
  in the 8 lines before SCANOUT_STATUS's take_line. The display takes a
  new start when the line counter reaches the picture's height (measured
  in H5, docs/hw/STATUS.md). The flip counts as done once the counter has
  passed take_line after the write; a write that may have crossed it
  counts as landed after it. The frame time since the write decides only
  with a frame to spare, because the guest's clocks drift under load.
  Lock and Blt on the buffer that is leaving the screen wait until the
  flip is done. (Until H5 the take point was assumed at the line wrap,
  which let Donuts drop frames.)
- Vsync and the frame limit (docs/plans/drivertab-plan.md T3, 2026-11-08; the
  limit in fps since 2026-11-10, below): the
  driver's settings (`vsync` application / on / off, `fps_div` 1..4; api.h
  struct nv50_settings, read from the VxD with SETTINGS_GET at every chain
  and Direct3D context and at most every 250 ms while flipping) and the
  application's DDFLIP_NOVSYNC / DDFLIP_INTERVALn (DX8: IMMEDIATE /
  TWO..FOUR) give each Flip a rule (core/settings.c nv50_flip_rule): a
  Flip is held (WASSTILLDRAWING) until the last start has been taken
  `takes` times, the larger of the application's interval and fps_div;
  "on" ignores the flags, "off" ignores them and holds nothing but the
  limit. Off without a limit is latest wins: a start the display has not
  taken yet is replaced by the newer target, which is written by the next
  Flip or by the first HAL call after the take (hal_enter -> flip_poll),
  so one start per frame reaches the display (one UPDATE per frame on the
  native path, one two-register CRTC write on VBE). An application that
  stops calling the HAL right after its last flip leaves that frame
  unwritten until its next call. With vsync off, Lock and Blt on the
  buffer on screen do not wait (tearing in its content, as vsync off
  always meant; the start itself never tears). Caps: DDCAPS2_FLIPNOVSYNC,
  DDCAPS2_FLIPINTERVAL, DX8 PresentationIntervals IMMEDIATE | ONE..FOUR,
  checked by `ddtest vsync` and `d3d8test present`. Per chain the log
  shows the settings (`flip chain: vsync ..., frame limit N fps`), the
  first two Flip calls' flags and rule, and at the end `flips: chain done
  after N flips in T ms (R a second), W starts written; WASSTILLDRAWING S
  (L held by the frame limit) ...`. Since 2026-11-10 the limit is
  `fps_max` (none, 15..200 fps in steps of 5; `fps_div` is retired and
  ignored): where flips wait for the display and the limit is a whole
  number of refreshes (30 at 60 Hz) it is counted in takes (up to 8);
  otherwise by time (QueryPerformanceCounter, 1e6 / fps_max between two
  Flips let through; vsync off keeps latest wins for the take, so 120 at
  60 Hz caps what a game renders while the display shows the latest
  frame each refresh). The rule line shows `at least N us apart`.
- Anisotropic filtering (docs/plans/drivertab-plan.md T9, 2026-11-09): the TSC
  takes D3DTSS_MAXANISOTROPY when the min or mag filter is ANISOTROPIC
  (Mesa's nv50 encoding: 2/4/8 -> level >> 1 with the trilinear
  optimisation bits, 12 -> 6, 16 -> 7). The driver's setting `aniso`
  (2..16; the tab, `nvset aniso`) raises a LINEAR or ANISOTROPIC
  minification to at least that level, point minification stays; read
  through hal_settings in every sampler build, so it reaches a running
  game within 250 ms. Caps: MaxAnisotropy 16, RASTERCAPS_ANISOTROPY,
  MIN/MAGFANISOTROPIC (not for cubes), backed by `d3d8test aniso` and
  `d3dtest aniso`.
- One start pending at a time, whatever the chain length: a third buffer
  does not queue a second flip (no true triple buffering). Queuing two
  starts would need the EVO UPDATE queue depth measured first (T3's
  optional Linux check).
- No FlipToGDISurface callback (docs/ddi/handoff.md).

Design decisions taken for H4 (2026-11-02):

- No palette callbacks in the HAL. The 9x runtime sets the primary's
  palette through DDRAW16 and the display driver's SetPalette whatever
  the HAL offers (CreatePalette/SetPalette/SetEntries were never called,
  also with DDCAPS_PALETTE and DDSCAPS_PALETTE). The speed is made in
  nv50.drv: its SetRAMDAC loads the DAC with one nv50core.vxd call
  (PALETTE_SET, the display engine's mirror of the DAC) instead of 768
  trapped port writes, the ports staying the fallback.

## Gamma

Written 2026-11-10; `gammatest` passed in the VM the same day (0
failures, 0 skips; `docs/hw/display.md`, `docs/ddi/runtime.md`).
The HAL has no gamma callback: the Win9x DDI has none for the primary's
ramp (DdControlColor is the overlay/primary colour controls, brightness
and contrast, not the ramp). Where each API ends, as far as the
references show and with what is not confirmed marked:

- **GDI** `SetDeviceGammaRamp` / `GetDeviceGammaRamp` (gdi32, on the
  display DC): GDI calls the display driver's gamma DDI, export ordinal
  32, when GDIINFO dpCaps1 has `C1_GAMMA_RAMP` (vmdisp9x: `DDIGammaRamp
  (lpDev, fGetSet, lpRamp)`, fGetSet nonzero = set, the ramp
  WORD[3][256]; `ddk/gdidefs.h` C1_GAMMA_RAMP 0x0020). nv50.drv exports
  it (`drv16/palette.c`) and sets the flag on the native path only.
  Certain: vmdisp9x's gamma works this way on Win98. Whether Win98's GDI
  refuses ramps itself (Windows 2000 and later reject ramps far from the
  identity) is not known; `gammatest gdi` sets two strong ones.
- **DirectDraw** `IDirectDrawGammaControl` (QueryInterface on the
  primary): on Win9x the runtime implements it over GDI's device gamma
  (expected to arrive at DDIGammaRamp as above), keeping the
  application's ramp and the original in the surface's
  DDRAWI_DDRAWSURFACE_MORE (`lpGammaRamp`, `lpOriginalGammaRamp`,
  DDRAWISURF_SETGAMMA in wine's ddrawi.h): it puts the original back when
  the primary is released. `DDCAPS2_PRIMARYGAMMA` in the HAL's caps
  says the primary has gamma (vmdisp9x sets it in DDHALINFO); whether
  the 9x runtime needs it from the HAL or derives it from GDI's
  C1_GAMMA_RAMP is not known. Not confirmed on the VM: `gammatest ddraw`
  logs the cap, whether QueryInterface/SetGammaRamp work without it,
  and what is left after a release without the identity.
- **Direct3D 8** `IDirect3DDevice8::SetGammaRamp` (full screen only):
  d3d8.dll on Win9x sits on DirectDraw's internals, so the ramp is
  expected to take DirectDraw's path. `D3DCAPS2_FULLSCREENGAMMA` is the
  same bit as DDCAPS2_PRIMARYGAMMA (0x20000); D3DCAPS8.Caps2 comes from
  the HAL's D3DCAPS8 (`d3d/init.c` caps8). Not confirmed: `gammatest
  d3d8` logs the cap and whether the ramp reaches the VxD without it.
- **Direct3D 7** has no gamma API of its own (DirectDraw's control on
  the primary).

The caps come in a separate commit after `gammatest` passes in the VM
(CLAUDE.md rule 1 in spirit: a cap follows a passing test):
DDCAPS2_PRIMARYGAMMA in `nv50hal.c` and D3DCAPS2_FULLSCREENGAMMA in
`d3d/init.c`, both only while nv50core.vxd answers GAMMA_GET with
NV50_GAMMAF_NATIVE (the VBE path has no gamma).

The ramp in the hardware (`core/disp/native.c`, api.h GAMMA_*): the
head's output LUT, the table double-buffered like the 8 bpp palette;
HIRES (BASE_LUT_LO bit 30) at 16/32 bpp, nouveau's mode for every cpp
but 1; each entry `drm_color_lut_extract(v, 11) << 3` like
head507d_olut_load; entry 256 repeats 255. The identity (every entry's
high byte its index) leaves the LUT off at 16/32 bpp, bit for bit what
was there before. 8 bpp: the palette through the ramp. Resets to the
identity: every mode set (a game's own SetDisplayMode included, so a
D3D8 Reset or a resolution change drops a ramp until the game sets it
again), every release (DOS box), and the death of a process that still
owned buffers (vxd/process.c: a crashed game; a calibration loader that
owned nothing keeps its ramp). Left non-identity after a crash that
none of those catch (a process that set a ramp through GDI alone and
died): the next mode change or `gammatest` (which ends with the
identity) puts it back.
