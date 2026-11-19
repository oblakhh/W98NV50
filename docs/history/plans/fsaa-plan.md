<!-- FSAA / multisampling plan (drivertab-plan.md T10), drafted 2026-11-10
by a Fable planning agent from the code at eb12ad6 and the references
under ref/ (Mesa nv50, envytools rnndb and docs, nouveau), without the
card (the owner was using the VM). "V" = verified by reading the code or
the reference named, "I" = inferred, "M" = to be measured on the card.
Mesa paths: ref/mesa/src/gallium/drivers/nouveau/nv50/; envytools:
ref/envytools/docs/hw/memory/g80-surface.rst ("g80-surface"). Steps
follow docs/plans/modeset-plan.md: small, each done when its check passes, the
result in docs/hw/STATUS.md. -->

# FSAA / multisampling plan (T10, 2026-11-10)

Goal (docs/plans/drivertab-plan.md T10, owner 2026-11-08): (a) DX8 multisample
types (`D3DMULTISAMPLE_2/4_SAMPLES`, 8 if it is cheap) on render targets
and depth buffers, resolved on Present (Flip or Blt); (b) forced FSAA
from the GeForce tab for the DX6/7/8 games that never ask for it: the
flip chain's back buffers and Z rendered multisampled, resolved on Flip,
the VRAM cost shown in the tab. Rule 1 of CLAUDE.md governs the caps:
`wFlipMSTypes` / `wBltMSTypes` in the DX8 format list are set only after
the conformance scene of step F6 passes in the VM.

**Status 2026-11-10: F1 passed on the card** (`build/shader-gpu msaa`, 0 checks
failed, no constant changed); in the VM forced 2x/4x/8x pass `d3d8test
fsaa` and `d3dtest fsaa`, `fsaa app` leaves ddtest/d3dtest/d3d8test as
before, F5 settled (bit n - 1), 3DMark2001 runs at 4x but scores 9259
(about 23000 at 1x): no colour/Z compression yet, the next step
(docs/plans/fsaa-compression-plan.md); F4 (the tab) done
(docs/hw/STATUS.md 2026-11-10). Before F1 ran: the
card block (the VM off, the card on vfio-pci, docs/environment.md): `make &&
build/shader-gpu msaa` (also in `make hw-test`); read the `msaa:` lines:
every `FAIL` names what the model got wrong (an element's sample
position and the best candidates, the resolve phase/origin with the
smallest error, the upload rule), and the fix is one constant or table
in `core/msaa.{h,c}` (`NV50_MS_RESOLVE_PHASE16`, `NV50_MS_UPLOAD_RULE`,
`ms_pos[]`), then `make test`. The VM block, in order: `make deploy`,
`nvset fsaa 4`, `d3d8test fsaa`, `d3dtest fsaa` (both put the setting
back), then with `nvset fsaa 4` still set a DX7 SDK sample (Bend,
Boids) and 3DMark2001's Lobby on the capture card (`tools/vm/capshot.py`)
against the same at `nvset fsaa app`; then at `fsaa app` the usual
`ddtest`, `d3dtest`, `d3d8test` counts (must be unchanged). Section 6
has the per-step status lines.

**Recommended order: (b) first, (a) second.** Section 3 says why. One
machinery serves both: the per-surface sample count comes from the tab
for (b) and from the surface's caps for (a), everything below that
(allocation, framebuffer state, resolve, Lock, Blt) is the same code.

## 1. What the hardware does (from the references)

### 1.1 A multisampled surface is a bigger block-linear surface (V)

On G80-class chips a multisampled render target or depth buffer is an
ordinary block-linear surface of `(w << ms_x) x (h << ms_y)` elements,
one element per sample; the 3D engine's `MULTISAMPLE_MODE` says how
samples map to pixels (g80-surface 385-584: "for the most part,
multisampling mode does not affect surface layout - in fact, a
multisampled render target is bound as a non-multisampled texture for
the resolving process"). Mesa `nv50_miptree.c:201-228`
(`nv50_miptree_init_ms_mode`) and `:287-288`:

| samples | `MULTISAMPLE_MODE` (`core/hw/nv50_3d.h:1350-1357`) | block per pixel | ms_x, ms_y |
| --- | --- | --- | --- |
| 1 | `NV50_3D_MULTISAMPLE_MODE_1X1` (0, Mesa MS1) | 1 x 1 | 0, 0 |
| 2 | `_2X1` (1, MS2) | 2 x 1 | 1, 0 |
| 4 | `_2X2` (2, MS4) | 2 x 2 | 1, 1 |
| 8 | `_4X2` (3, MS8) | 4 x 2 | 2, 1 |

CSAA modes (`_2X2_VC_4/12`, `_4X2_VC_8`: 4 or 8 full samples plus
coverage samples in a separate C chunk, g80-surface 0x8-0xa) need a
matching `ZETA_FORMAT` with a C8 chunk (data error
`ZETA_FORMAT_CSAA_MISMATCH`, g80_defs.xml:379) and `CSAA_ENABLE`. Mesa
never uses them; **not in this plan** (section 6, open question 5).

Sample positions are fixed in hardware; no method sets them on G92 (the
rnndb has none; Mesa's `NV50_CB_AUX_SAMPLE_OFFSET` upload is NVA3+ and
only feeds `gl_SamplePosition`). The pattern, as 1/16 pixel from the
top-left corner, then the sample's element inside the block
(g80-surface, Mesa `nv50_context.c:462-496` and the
`msaa_sample_xy_offsets` table of `nv50_tex.c:452-504`):

    MS1  s0 (8,8)[0,0]
    MS2  s0 (4,4)[0,0]  s1 (c,c)[1,0]
    MS4  s0 (6,2)[0,0]  s1 (e,6)[1,0]  s2 (2,a)[0,1]  s3 (a,e)[1,1]
    MS8  s0 (1,7)[0,0]  s1 (5,3)[1,0]  s2 (3,d)[0,1]  s3 (7,b)[1,1]
         s4 (9,5)[2,0]  s5 (f,1)[3,0]  s6 (b,f)[2,1]  s7 (d,9)[3,1]

The conformance scene (F6) computes expected edge coverages from this
table and will tell if the card's pattern is another (it logs the
measured per-pixel counts either way).

### 1.2 Storage types (PTE kinds) and formats (V)

Mesa `nv50_miptree.c:67-159` (`nv50_mt_choose_storage_type`), with
`ms = log2(samples)`; the generated names are in
`core/hw/nv50_defs.h:677-725` (`NV_G80_STORAGE_TYPE_*`):

| surface | 1x (today) | 2x | 4x | 8x |
| --- | --- | --- | --- | --- |
| colour 32 bpp | 0x70 | 0x70 | 0x78 (`BLOCKLINEAR_32_MS4`; Mesa's 0xf8 is the compressed form, bit 7 cleared without compression) | 0x79 (`_MS8`) |
| colour 16 bpp | 0x70 | 0x70 | 0x70 (Mesa `case 16: case 8:`: 0x70 at every count; review 2026-11-10) | 0x70 |
| Z32_FLOAT | 0x40 | 0x41 | 0x42 | 0x43 |
| Z32_S8_X24_FLOAT | 0x60 | 0x61 | 0x62 | 0x63 |

All of these are "no bank swizzle" kinds (type 0x01) in the core's
table, `core/mmu.c:39-56`: 0x41-0x43, 0x61-0x63, 0x78 and 0x79 pass
`nv50_bo_alloc`'s check (`core/bo.c:66-76`), so **no typed VRAM heap is
needed** and the core does not change. The RT and ZETA format words
carry no sample count (`NV_G80_SURFACE_FORMAT_BGRX8_UNORM` / `_BGRA8` /
`_B5G6R5`, `NV_G80_ZETA_FORMAT_Z32_FLOAT` / `_Z32_S8_X24_FLOAT` stay);
MS is selected by `MULTISAMPLE_MODE` plus the kind. 16 bpp colour at 8x
is allowed (the 128-bit-element limit does not apply). A pitch render
target with MS raises `RT_PITCH_WITH_MSAA` (0x17); ours are block-linear
already (README D1).

Z16 and Z24S8 keep being Z32_FLOAT(_S8) here, as today (bank-swizzled
kinds, hal32/README.md D1); their MS kinds follow the same `+ms` rule
if that ever changes.

### 1.3 Framebuffer state for MS rendering (V, Mesa `nv50_state_validate.c:19-147`)

- `RT_HORIZ(i)` / `RT_VERT(i)` and `ZETA_HORIZ` / `ZETA_VERT` take the
  **element** size `w << ms_x`, `h << ms_y` (Mesa
  `nv50_surface_from_miptree`, `nv50_miptree.c:488-489` shifts the
  surface's width and height; validate_fb pushes `sf->width`).
- `SCREEN_SCISSOR`, the viewport and the scissor stay in **pixels**
  (`fb->width`, `nv50_state_validate.c:32-34`).
- `MULTISAMPLE_MODE` = the mode of the targets (Mesa takes it from the
  colour buffer or the zeta buffer; here both always agree).
  `RT_BLOCK_DIMENSIONS` / `ZETA_BLOCK_DIMENSIONS` as today (tile mode 0).
- `MULTISAMPLE_ENABLE` (0x1534): multisample rasterization; 1 while
  drawing to an MS target (Mesa writes the rasterizer CSO's
  `multisample`). Off, an MS target still gets one value per pixel
  replicated (I: GL semantics of GL_MULTISAMPLE); DX8's
  `D3DRS_MULTISAMPLEANTIALIAS` (161, default TRUE) maps onto it.
- `MULTISAMPLE_CTRL` (0x153c): `ALPHA_TO_COVERAGE` bit 0, `ALPHA_TO_ONE`
  bit 4. DX8 has no API for either; stays 0 (open question 6).
- Sample mask: `MSAA_MASK(0..3)` (0x0fbc, in the rnndb after all;
  Mesa's nv50_validate_sample_mask writes the 16-bit mask to all four).
  `D3DRS_MULTISAMPLEMASK` (162) is honoured since 2026-11-13: bit n
  writes sample n, measured at 2x/4x/8x (docs/hw/STATUS.md).
- Clears: Mesa sets `MULTISAMPLE_MODE` to the surface's mode around
  `CLEAR_BUFFERS` (`nv50_surface.c:335, 431`); our `g3d_clear` runs with
  the bound framebuffer, whose mode is already set (I; F1 checks the
  clear reaches every sample: a cleared MS target resolves to the clear
  colour exactly).
- `g3d_init` already leaves `CSAA_ENABLE 0`, `MULTISAMPLE_ENABLE 0`,
  `MULTISAMPLE_MODE 1X1`, `MULTISAMPLE_CTRL 0` (`pushbuf/g3d.c:39-42`).

### 1.4 Resolve: the 2D engine's bilinear downscale (V in Mesa; M on the card)

Mesa's resolve does not fetch samples in a shader. Both of its paths
treat the MS surface as the big single-sample surface and let a
bilinear filter average the block:

- `nv50_blit_3d` (`nv50_surface.c:1352-1500`): a full-screen triangle
  whose fragment program does one `TEX` at `(px + 0.5) << ms` with a
  LINEAR sampler on a plain `TWO_D_NO_MIPMAP` view of the surface
  (`nv50_tex.c:162-167`); that point is the centre of the 2 x 1 or 2 x 2
  block, so the bilinear tap averages the block. For 8x (4 x 2) the TIC
  gets `tic[3] = 0x20000000`, `tic[6] = 0x88000000` ("sampling points",
  `NV50_TEXVIEW_FILTER_MSAA8`), an undocumented wider footprint.
- `nv50_blit_eng2d` (`nv50_surface.c:1502-1680`): the 2D engine with
  `BLIT_CONTROL` FILTER BILINEAR, ORIGIN CORNER when
  `src.nr_samples > dst.nr_samples`, `du_dx = (src_w << 32) / dst_w`
  shifted left by `src.ms_x - dst.ms_x` (so 2 per destination pixel),
  and the source origin `srcx = ((x << ms_x) << 32) + (1 << (ms_x + 31))`
  (centred in the block). Mesa routes every MS-to-1x blit to the 3D
  path today (8x cannot be done in one bilinear tap, and a comment
  says eng2d "can't make this work anymore" for differing sample
  counts), but the eng2d code for 2x/4x is still there.

**Recommendation: the 2D engine for 2x and 4x** (one `BLIT` per
resolve, no compiler work, the same engine and channel the shadow copy
uses today, `pb_nv50_2d_blit_scaled` of `pushbuf/pb_nv50.h:38-52` plus a
`BLIT_CONTROL` word), **and 8x as two 2D passes** (4 x 2 -> 2 x 1 with
du = dv = 2 into a temporary of `2w x h`, then 2 x 1 -> 1 x 1 with
du = 2, dv = 1; each pass is an exact box average, so the result is the
mean of the 8 samples up to two roundings) rather than Mesa's TIC trick.
What has to be measured first (F1): where the 2D engine's bilinear
filter samples (the point-sampled rule was measured in STATUS.md
2026-11-02: `floor(SRC + i * DU + 1/2)`; the bilinear phase and its
fraction precision are not known), that it averages a 2 x 2 block
exactly at the half position, that it takes block-linear sources of
the MS kinds, and that B5G6R5 filters right. Fallback if the 2D
filter does not average exactly (open question 1): the 3D engine's
blit as Mesa does it, with `g3d_*` and a two-instruction fragment
program through our own backend (`shader/`), the linear sampler from
`texture.c`'s TSC builder; no TXF needed either way.

Depth is never resolved: no DX8 surface the application can read is an
MS Z buffer (`Lock` of Z is refused today, `surface.c:390`), and Mesa's
`multisample_z_resolve` is false.

### 1.5 VRAM cost (computed; see `nv50_fsaa_cost` in F0)

The MS shadow replaces today's 1x shadow of a render target (the 3D
engine draws into the shadow and the resolve lands in the linear
surface, `hal32/d3d/shadow.c`), so the cost over today is
`(N - 1) x` the 1x shadow per chain member drawn into (both members of
a double-buffered chain, since shadows follow the memory) plus the MS Z
companion (section 2.2) at 4 bytes per sample (8 with stencil), plus
for 8x a `2w x h` temporary. MB, 32 bpp colour, double-buffered, Z32
(with S8 in brackets); 16 bpp halves the colour part:

| mode | 1x today (2 shadows + Z) | 2x | 4x | 8x |
| --- | --- | --- | --- | --- |
| 1024x768 | 9 (12) | 18 (24) | 36 (48) | 72 + 6 (96 + 6) |
| 1280x1024 | 15 (20) | 30 (40) | 60 (80) | 120 + 10 (160 + 10) |
| 1600x1200 | 22 (29) | 44 (59) | 88 (117) | 176 + 15 (234 + 15) |

The physical heap is the whole 1 GB less the VBIOS's 256 KB, the VBE
window (16 MB) or the native framebuffer, the instmem carve-out and the
1 MB tail (`core/bo.c:16-37`): everything above fits. What DirectDraw
sees is `vid_total()` = the 256 MB cap less the window, 240 MB
(`surface.c:19-25`, `drv16/dd.c:110`). Shadows are not counted in
`vid_used` today; F2 counts MS shadows and companions there (so
`GetAvailableVidMem` stays honest for games that check it) and refuses a
level that does not fit by falling back one level, logged. 8x at
1600x1200 with stencil (249 MB) therefore falls back to 4x on the
DirectDraw budget alone; the tab says so (section 4).

### 1.6 Performance expectations (I; measured in F7)

The G92's ROPs process 4 samples per clock per pixel pipe for colour and
Z, so 4x costs about the same ROP time as 1x for opaque geometry while
memory traffic grows with the sample count: 1024x768 at 4x, 60 fps, is
about 0.75 GB/s of colour and 0.75 GB/s of Z writes against 70 GB/s, and
the resolve reads 12 MB and writes 3 MB per frame (under 0.3 ms). The
games of the list are CPU-bound on this card (STATUS.md 2026-11-10:
3DMark2001 varies with host load more than with the driver), so expect
2x and 4x at 1024x768 within noise of 1x on 3DMark2001's overall score,
a measurable drop in the fill-rate tests (they are bandwidth-bound), and
8x at 1600x1200 clearly slower. The 2D engine's resolve is in the
DirectDraw channel ahead of the start write; under latest wins it adds
to the frame's GPU work that `flip_lead` waits for, nothing else in
`flip.c` changes.

## 2. Where it hooks into the driver

### 2.1 What exists (V)

- `SURFREC` (`hal32/hal.h:45-73`): a render target's block-linear shadow
  (`sh_handle`, `sh_gpu`, `sh_fmt`, `sh_gpu_newer`, `sh_lin_newer`), a Z
  buffer's `zeta` / `zfmt`, flip chain members `window` / `win_off`.
- `shadow_attach` (`d3d/shadow.c:31-58`) allocates the shadow at
  `pitch x rows`, kind 0x70, tile mode 0, on first `d3dhw_bind`;
  `shadow_upload` copies linear -> shadow when the linear side is newer
  (a Blt onto it, a writable Lock), `shadow_resolve` copies shadow ->
  linear when the GPU side is newer and kicks (called from Flip
  `flip.c:506`, Lock `surface.c:397`, Blt `blt.c:436, 547-548`, TEXBLT
  and a texture that was rendered into `texture.c:526, 629-630`).
- `d3dhw_bind` (`d3d/hw.c:189-210`) emits `g3d_targets` and `g3d_zeta`
  with `rt->width x rt->height`; `g3d_targets` / `g3d_zeta`
  (`pushbuf/g3d.c:161-208`) push RT/ZETA size, SCREEN_SCISSOR, viewport
  0 and scissor 0 from the same `w, h`.
- Z buffers: `surf_alloc` (`surface.c:128-191`) allocates them
  block-linear, kind 0x40 / 0x60, `wWidth x wHeight`, at CreateSurface
  time, before anyone knows which render target they will serve.
- Flip chains: `chain_alloc` (`surface.c:218-253`), linear frames in the
  VBE window; `Flip32_body` resolves the target before the start is
  written (`flip.c:506`); DirectDraw-only programs have no shadow and
  never reach `shadow_*` (every `shadow_*` returns at once without
  `sh_handle`).
- Settings: `struct nv50_settings` (`api.h:612-634`) has `reserved[2]`
  "for later settings (FSAA T10)"; `aniso` took `reserved[0]` of API 9
  without a version bump ("same layout"). The model is
  `core/settings.{h,c}` with `test_settings.c`; the HAL reads it through
  `hal_settings()` (at most every 250 ms, `hal.h:38-42`); nvset
  (`tools/win98/nvset/nvset.c`) and the tab (`tab32/nv50cpl.c:220-230,
  281, 346, 371`) have the aniso combo as the pattern to copy; the VxD
  stores and writes the registry through the `nv50_settings_reg_*`
  table (`vxd/registry.c:32-90`), nothing per field.
- DDI: `DDPIXELFORMAT.MultiSampleCaps` (`wFlipMSTypes`, `wBltMSTypes`,
  `hal32/ddi/ddrawi9x.h:1376`, layout-checked at offset 20); a surface's
  type in `lpSurfMore->ddsCapsEx.dwCaps3 & DDSCAPS3_MULTISAMPLE_MASK`
  (0x1f, the `D3DMULTISAMPLE_TYPE` number; quality in bits 5-7), which
  `context.c` already copies into its handle entries (`:460-467`);
  `D3DRS_MULTISAMPLEANTIALIAS` 161 and `D3DRS_MULTISAMPLEMASK` 162
  (vmhal9x `d3dhal_ddk.h:1819`); `GETMULTISAMPLEQUALITYLEVELS` is an open
  question of docs/ddi (never seen on 9x so far).

### 2.2 The changes, by place

**SURFREC gains** `ms` (samples: 0/1 none, 2, 4, 8), `ms_x`, `ms_y`,
`ms_forced` (from the setting, not the application), and for Z buffers
a companion `zms_handle` / `zms_gpu` / `zms_samples`. Helpers in a new
portable `core/msaa.{h,c}` (rule 2; tested on Linux): `nv50_ms_shift`,
`nv50_ms_mode`, `nv50_ms_kind(base_kind, samples)`,
`nv50_ms_surface_bytes(w, h, bpp, samples)`, `nv50_fsaa_cost(...)`, and
`nv50_ms_resolve_blit(...)` computing the 2D blit's 32.32 parameters
for a pass (so the formula is unit-tested against Mesa's and can be
re-derived from F1's measurement in one place).

**Allocation (`shadow_attach`).** Decides the surface's `ms`: the
application's type if the surface carries one (`dwCaps3`, part (a)),
else the setting's level if forcing applies to this surface (part (b):
a flip chain member, `r->window`; see open question 2 for offscreen
targets), else 1. Allocates `(w << ms_x) x (h << ms_y)` with the MS
kind; counts it in `vid_used`; falls back one level when it does not
fit (`vid_total()`), logged with the cost. The level is fixed for the
life of the shadow (a setting changed while a game runs takes effect at
its next chain; `flip_new_chain` reads the settings with
`hal_settings(TRUE)` already).

**Z buffers (`d3dhw_bind`).** When the bound render target is MS and the
Z buffer is 1x, the Z buffer gets a **companion** allocated lazily at
the target's sample count and the RT's size (kind `0x40 + ms` /
`0x60 + ms`), bound in place of the original; a 1x target binds the
original. Contents do not carry across the two (a game that renders to
a texture with the same Z and then back to the back buffer without a
clear sees undefined depth there: logged once; the games of the list
clear every frame). The companion is freed with the surface
(`DestroySurface` -> `shadow_free`-like path) and counted in
`vid_used`. The alternative, allocating every Z buffer at the forced
level at CreateSurface time, is simpler but wrong for the Z buffers of
offscreen targets and for part (a); not recommended.

**Framebuffer (`d3dhw_bind`, `g3d_targets`, `g3d_zeta`).** `g3d_targets`
and `g3d_zeta` gain the element size (`w << ms_x`, `h << ms_y`) for
RT/ZETA_HORIZ/VERT while SCREEN_SCISSOR, viewport 0 and scissor 0 keep
the pixel size; `d3dhw_bind` emits `MULTISAMPLE_MODE` with the
framebuffer and `MULTISAMPLE_ENABLE` = (ms > 1 and
`rs[D3DRS_MULTISAMPLEANTIALIAS]`, default on) from `emit_rs` in
`draw.c` (where `ALPHA_TEST_ENABLE` is, `:868`). `d3d_set_rs` learns 161
(a state that re-emits) and 162 (logged). The viewport / pixel-centre
mapping of README D2/D4 is in pixels and unchanged.

**Clear (`d3dhw_clear`).** Unchanged: `g3d_clear` goes through
`CLEAR_BUFFERS` under the bound framebuffer (every sample, F1 checks).

**Resolve (`shadow_resolve`).** `ms > 1`: the 2D bilinear scaled blit
of section 1.4 (one pass for 2x/4x, two for 8x through a `2w x h`
temporary kept per shadow) from the MS shadow into the linear surface,
`copy_format` as today; `ms == 1`: `blt_copy` as today. Every caller
(Flip, Lock, Blt, TEXBLT, render-to-texture) gets the resolve for free.

**Upload (`shadow_upload`).** `ms > 1`: a point-sampled 2D scaled blit
linear -> MS shadow with du = 1 / (1 << ms_x), dv = 1 / (1 << ms_y)
(each pixel replicated into its block; `pb_nv50_2d_blit_scaled`,
whose point-sampling rule is measured). This is what keeps DX6/7 games
that Blt a HUD onto the back buffer or Lock it for text (and GDI's
GetDC, which DirectDraw turns into a Lock) working under forced FSAA:
Lock/Blt resolve first (as today), mark the linear side newer, and the
next draw re-uploads the whole surface. Cost: one resolve plus one
upload per such Blt (3 x 4 = 12 MB of traffic at 1024x768 4x, about
0.3 ms), acceptable; a game that locks the back buffer every frame pays
it every frame (F7 measures Dink / Deus Ex style use). Not recommended:
refusing forced FSAA for a surface that gets locked (the first Lock
usually comes after the first draw) or reading samples back on the CPU.

**Lock of a multisampled surface, DX8 (part a).** The runtime refuses
`LockRect` on MS surfaces before the HAL sees it; `GetFrontBuffer` goes
through the primary. A Lock that still arrives resolves as above.

**Blt / Present windowed / CopyRects / StretchRect.** A Blt from an MS
surface resolves the source (`blt.c:547`, already there) then copies;
DX8's windowed `Present` is such a Blt to the primary. DX8 refuses
`CopyRects` from MS surfaces in the runtime; DX9's `StretchRect` on the
DX8-level device goes through the 9.0c runtime's own conversion (Blt),
same path.

**Flip (`flip.c`).** No change: `shadow_resolve(targ)` at `:506` already
precedes `flip_lead` and the start write. `run_ahead` keys on
`sh_handle`, still set.

**Textures rendered into (`texture.c:629`).** Resolve then upload, as
today; an MS render-target texture (part (a), a game that asks for one)
samples its resolved picture, which is what D3D defines.

**DirectDraw-only programs.** Untouched: no `shadow_attach` without
`d3dhw_bind`, every `shadow_*` is a no-op without `sh_handle`, Flip and
Blt paths unchanged for them (ddtest's 171 checks stay the regression
test).

**Caps and formats (part a, `init.c`).** `fmt8[]` entries gain
`MultiSampleCaps`: for X8R8G8B8, A8R8G8B8 and R5G6B5 targets and D16 /
D24X8 / D24S8 the types the tests passed. The encoding of the bit
masks (bit n for `D3DMULTISAMPLE_n_SAMPLES`, or bit n - 1) is **not
settled** by the headers we have (open question 4): F5 sets the two
candidate bits for a type the test does not expect to pass and reads
back what `CheckDeviceMultiSampleType` answers before the real bits
go in. Caps8's `D3DPRASTERCAPS_STRETCHBLTMULTISAMPLE` is not needed.
`GETMULTISAMPLEQUALITYLEVELS` is answered "1 level" if it ever arrives.

**Context (`context.c`).** CreateSurfaceEx already copies `ddsCapsEx`;
`shadow_attach` reads `dwCaps3` through `surf_of`'s record, so the
record needs the type stored at CreateSurface (`surf_alloc`,
`chain_alloc`: `lpSurfMore->ddsCapsEx.dwCaps3 & 0x1f` into `r->ms_app`).

## 3. Order: forced FSAA first

(b) before (a), because:

- The visible result the owner asked for is in (b): 3DMark2000/2001,
  Deus Ex, Dink and the DX7 SDK samples never ask for multisampling;
  (a) alone shows nothing in them.
- (b) needs no DDI work and no caps: the setting, the shadow at MS size,
  the framebuffer size and mode, the resolve, the upload. Rule 1 is not
  touched until (a) advertises a type.
- (a) is (b) plus the source of the sample count, the format-list bits
  and the two render states; its conformance test (F6) is the same scene
  run twice (forced and explicit), so writing the test for (b) first
  gives (a) its gate.
- Risk: the first card step (F1) is shared and is the only one with
  hardware unknowns; everything in (b) after it is HAL bookkeeping that
  the existing d3dtest/d3d8test/ddtest runs cover.

## 4. The setting, nvset, the tab, api.h

- **api.h**: `u32 fsaa` takes `reserved[0]` of the current layout
  (`reserved[2]` becomes `reserved[1]`), 0 = `NV50_FSAA_APP` (the
  application's choice: DX8 types as asked, nothing forced), 2, 4, 8 =
  forced samples on full-screen flip chains; `NV50_FSAA_MAX 8`. Same
  layout, same size (64 bytes): **no API version bump**, as T9 did for
  `aniso` (api.h:630). `abi_layout.py` still shows the struct identical
  under the six compilers (`make test`).
- **core/settings.{h,c}**: default 0; clamp to the power of two at or
  below inside 2..8 (1 -> 0, 3 -> 2, 99 -> 8), bit
  `NV50_SETTING_FSAA (1u << 10)`, registry value `"fsaa"` as entry 9
  (`NV50_SETTINGS_NREG 10`); `test_settings.c` extends the clamp, store,
  name and field tables. The VxD's SET log line (`vxd/ioctl.c:292-294`)
  names it; nothing else in the VxD.
- **nvset**: `nvset fsaa app|2|4|8`, shown by `nvset show`.
- **tab32**: in the D3D group under the anisotropy combo: "Antialiasing
  (FSAA): Application's choice / 2x / 4x / 8x" (`IDC_FSAA` 139, the rc's
  next row) and a static line under it, "At 1024x768x32: 36 MB of video
  memory per game (of 240 MB)", from `nv50_fsaa_cost(w, h, bpp, level,
  stencil = yes, buffers = 2)` on the current mode
  (`EnumDisplaySettings` or the tab's mode query), updated when the
  combo changes; "does not fit, 4x will be used" when
  `nv50_fsaa_cost > vid_total` (the tab knows the 240 MB figure from the
  same formula as `vid_total`, or asks the VxD's `GET_INFO` vram size
  capped at 256 MB less 16 MB).
- Takes effect: at the next full-screen flip chain (a game started
  after Apply, or one that re-creates its device), said in the tab's
  text; the HAL reads it in `flip_new_chain` / `shadow_attach`.

## 5. Tests

**Linux, no card (while the VM is busy).**
- `core/tests/test_settings.c`: fsaa defaults, clamp, store, registry
  name/field, cost formula against the table of section 1.5.
- `core/tests/test_msaa.c` (new): `nv50_ms_shift/mode/kind/bytes`
  against Mesa's table (1.1, 1.2); `nv50_ms_resolve_blit` parameters
  against Mesa's `nv50_blit_eng2d` formulas (1.4) and the two-pass 8x
  decomposition; the replication upload's du/dv.
- `hal32/tests` (MinGW, if the harness there runs a shadow.c unit; else
  the HAL logic stays covered by the VM runs).
- `make watcom-check` for `core/msaa.c` (rule 2).

**Linux, card on vfio-pci (one block, F1; the owner frees the card).**
`build/shader-gpu msaa` in `shader/tests/gpu/` (gpu3d.c has block-linear
targets, Z32 zeta, BAR1 read-back, the 2D engine on the same channel):
1. a 2x/4x/8x BGRA8 target (kinds 0x70/0x78/0x79), cleared then a
   triangle with a diagonal edge drawn with `MULTISAMPLE_MODE` and
   `MULTISAMPLE_ENABLE`: the raw elements read back (detiled) show, per
   edge pixel, the samples covered according to the 1.1 pattern (the
   test prints the pattern it infers if not); interior pixels all
   samples; the clear every sample. Repeat with Z32 (0x41..0x43) and
   depth test on: the Z elements of covered samples hold the triangle's
   depth. `MULTISAMPLE_ENABLE 0` on the same target: whole-pixel
   coverage replicated (documents the D3DRS_MULTISAMPLEANTIALIAS=FALSE
   behaviour).
2. the 2D bilinear resolve (1.4) of that target into a linear surface,
   compared on the CPU with the exact box average of the elements:
   measures the filter's phase (try the Mesa origin and +-1/2 element),
   the maximum error (expect <= 1 LSB), 16 bpp (B5G6R5), and 8x in two
   passes. Also a `pb_nv50_2d_blit_scaled` replication upload read back
   exactly.
3. `nv50tool`: nothing new unless gpu3d lacks the 2D path on its
   channel (it has `NV50_SUBCH_2D`).
Result lines to STATUS.md (rule: every finding dated and how verified).

**VM (the owner's Win98 VM, the card bound to it).**
- `d3d8test fsaa`: windowed DX8 device, `D3DPRESENT_PARAMETERS.
  MultiSampleType` 2/4(/8) (part a) and, for part (b), a full-screen
  device at 1x with `SETTINGS_SET fsaa 4` (as `aniso` does): draws the
  conformance scene (a right triangle whose hypotenuse crosses pixel
  centres at a known slope, flat colours, plus one axis-aligned
  rectangle on pixel edges that must stay exact), `Present`, reads the
  picture back with `GetFrontBuffer` (the primary through Lock) and
  checks: interior and rectangle exact; each edge pixel equals
  `mix(bg, fg, k / N)` with k the covered samples of the 1.1 pattern,
  within 2/255 (two roundings for 8x); the same scene at 1x has binary
  edges; `D3DRS_MULTISAMPLEANTIALIAS FALSE` gives binary edges on the
  MS target; `CheckDeviceMultiSampleType` answers as the caps say.
  Also: Lock-after-draw on a forced chain's back buffer (a DX7 game's
  HUD): `d3dtest fsaa` locks the target after drawing, writes a pixel,
  draws again, and checks both the resolved edge and the written pixel
  survive (upload path).
- `ddtest` (171 checks) unchanged: DirectDraw-only programs untouched.
- `d3dtest` 125, `d3d8test` with every scene at `fsaa app` unchanged.
- Capture card: `tools/vm/capshot.py` of 3DMark2001's Lobby and the DX7
  SDK Bend / Boids at 1x and 4x, the edges compared by eye and kept
  under `tests/evidence/`; the tab's Apply then a game start.
- Performance (F7): 3DMark2001 and 3DMark2000 scores and the profile's
  fps / `flip_lead` lines at app, 2x, 4x, 8x at 1024x768 (four runs each
  as STATUS.md 2026-11-10 did for host load); Dink or another
  back-buffer-locking game for the upload cost (`resolves` and `gpu
  copies` bytes in the profile).

**The gate for the caps (rule 1).** The `wFlipMSTypes` / `wBltMSTypes`
bits for a type and format go in only after `d3d8test fsaa` passes for
that type in the VM, in a commit of their own (as T9's caps commit),
reverted if a later run fails.

## 6. Steps

Column "where": **Linux** (no card: anyone, any time), **card** (the
card on vfio-pci, the VM off: scheduled with the owner), **VM** (the
owner's VM runs the test build).

**F0 — Model and setting (Linux).** `core/msaa.{h,c}` with the helpers
of 2.2 and `nv50_fsaa_cost`; `fsaa` in `struct nv50_settings` (api.h,
no bump), `core/settings.{h,c}` clamp / store / registry name;
`test_settings.c`, new `test_msaa.c`; `nvset fsaa`; the VxD log line.
*Files:* `core/include/nv50core/api.h`, `core/settings.{h,c}`,
`core/msaa.{h,c}`, `core/tests/test_settings.c`, `core/tests/test_msaa.c`,
`core/Makefile` or the top Makefile's test list, `tools/win98/nvset/nvset.c`,
`vxd/ioctl.c`. *Done when:* `make test` and `make watcom-check` pass,
`abi_layout.py` unchanged in count and identical, `nvset show` builds.
*Where:* Linux. *Status 2026-11-10: done* (`p6: fsaa: F0`): `core/msaa.{h,c}`
with `nv50_ms_level/shift_x/shift_y/mode/kind/pitch/rows/surface_bytes/
temp_bytes`, `nv50_ms_sample_pos/sample_at/tri_cover` (the 1.1 table and
the coverage the scenes expect), `nv50_ms_resolve_blit` (Mesa's eng2d
formulas; the 8x two-pass decomposition; `phase16` for F1's sweep,
`NV50_MS_RESOLVE_PHASE16` 0 = Mesa's origin until measured),
`nv50_ms_upload_blit` (two candidate rules, `NV50_MS_UPLOAD_RULE` = the
measured CENTER rule with SRC = -(1/2 - 1/(2N))), `nv50_fsaa_cost/fit`
(the 1.5 table, one 8x intermediate per buffer); `fsaa` in api.h
(reserved[0], no bump; 32 structs still identical under the six
compilers), bit 10, registry value 9 "fsaa"; `test_settings.c`,
`test_msaa.c`; `nvset fsaa app|2|4|8`; the VxD's SET line. Deviation: the
cost counts bytes in u32 (the CRT-less tab and tests link msaa.c).
Review 2026-11-10 (four findings, fixed in `p6: fsaa: review fixes`):
16-bpp colour keeps kind 0x70 at every count (`nv50_ms_kind` takes the
element's bits; the table of 1.2 corrected); the HAL's Clear of a
multisampled target emits MULTISAMPLE_ENABLE 1 first (D3D clears before
any draw) and F1 checks the clear under both values; the conformance
scenes' exact rectangle has its vertices at v - 1/2 (D3D's integer
pixel centres) so every sample is in or out; the tab's cost line is two
lines.

**F1 — MS rendering and the 2D resolve on the card (card).** The
`shader-gpu msaa` block of section 5: MS targets and Z at 2x/4x/8x,
sample pattern, clear, `MULTISAMPLE_ENABLE` off, the bilinear resolve's
phase and error, 16 bpp, 8x in two passes, the replication upload.
Written and compiled on Linux beforehand (it builds without the card);
the run needs the card. *Files:* `shader/tests/gpu/msaa_gpu.c` (new),
`gpu3d.{c,h}` (MULTISAMPLE methods, element-size targets, the 2D scaled
bilinear blit helper in `pushbuf/pb_nv50.{c,h}`: `pb_nv50_2d_blit_control`
or a filter argument), `tools/linux/hw-test.sh` (add the block),
`docs/hw/STATUS.md`. *Done when:* every check passes or the deviation is
measured and `nv50_ms_resolve_blit` (F0) adjusted to it; the kind and
mode table of 1.1/1.2 confirmed on the card; STATUS.md entry. *Where:*
card (about an hour of card time once the code is ready; the owner
frees the card for it). **The only step with hardware unknowns; F2-F4
can be written before it runs but not trusted before.**
*Status 2026-11-10: passed on the card* (0 checks failed; the sample
table, Mesa's resolve origin at phase 0 and the centre upload rule are
the card's; STATUS.md 2026-11-10). Written as (`p6: fsaa: F1`):
`build/shader-gpu msaa [2|4|8]` (`shader/tests/gpu/msaa_gpu.c`; in
`tools/linux/hw-test.sh` after `nv50`). Per level: the clear reaches
every element (colour and Z); twelve edge cuts (slopes 1, 3, 5/2, 7/3,
axis-aligned, sub-pixel offsets) narrow each element's sample position
on the 1/16 grid and the best candidates are printed against the
table (a FAIL line names the element and the candidates if the table
is wrong); the conformance triangle's counts, per-sample in/out and Z
elements; MULTISAMPLE_ENABLE 0; the resolve of a Gouraud triangle for
ten variants (corner origin at phases 0, +-1/16, +-1/4, +-1/2; centre
origin at 0, +-1/2) against the exact box mean, the best named and
compared with `NV50_MS_RESOLVE_PHASE16`; B5G6R5 at 4x; 8x in two
passes through a 2w x h intermediate; the replication upload under
both rules of `nv50_ms_upload_blit`. gpu3d gained `gpu3d_targets_ms`
and `gpu3d_multisample`; pushbuf `pb_nv50_2d_blit_ctl` (the control
word, signed source origin), `g3d_targets` / `g3d_zeta` take the block
shifts, `g3d_ms_mode` / `g3d_ms_enable`.

**F2 — MS shadows and Z companions in the HAL (Linux to write, VM to
check).** `SURFREC` fields; `shadow_attach` at the forced level for
flip chain members (`ms_app` from `dwCaps3` honoured too, so part (a)
surfaces already allocate right); the Z companion in `d3dhw_bind`;
`g3d_targets` / `g3d_zeta` element sizes; `MULTISAMPLE_MODE` /
`MULTISAMPLE_ENABLE` emission; `vid_used` accounting and the fallback;
`shadow_resolve` with the bilinear pass(es), `shadow_upload` with
replication; `DestroySurface` frees companions and temporaries;
`D3DRS_MULTISAMPLEANTIALIAS` / `MULTISAMPLEMASK` in `d3d_set_rs`. Logs:
`shadow for WxHxbpp at 4x (kind 78, N KB)`, `Z companion ...`,
`fsaa 8x does not fit (N MB of M): 4x`. *Files:* `hal32/hal.h`,
`hal32/d3d/shadow.c`, `hal32/d3d/hw.c`, `hal32/d3d/draw.c`,
`hal32/surface.c`, `pushbuf/g3d.{c,h}`, `pushbuf/pb_nv50.{c,h}`.
*Done when:* `make win98` builds; in the VM with `nvset fsaa 4` the DX7
SDK samples, d3dtest and d3d8test run as before (0 failures) and the
capture card shows smoothed edges in Bend / 3DMark2001; with `fsaa app`
every count unchanged; ddtest unchanged. *Where:* written on Linux
(after or alongside F1; the method values come from F1), checked in
the VM.
*Status 2026-11-10: passed in the VM* (F3 scenes, forced 2x/4x/8x;
3DMark2001 at 4x). As written (`p6:
fsaa: F2`): `SURFREC` has `ms/ms_x/ms_y/ms_app/ms_forced`, `sh_bytes`,
the 8x intermediate `sh_tmp_*` and the Z companion `zms_*`;
`shadow_attach` picks the level (ms_app, else the setting for
`r->window` members, else 1), checks the budget (shadow + intermediate
+ a Z32_S8 companion against `vid_total`), falls back one level per
refusal, logged, counts MS shadows in `vid_used`; `shadow_resolve` /
`shadow_upload` use `blt_ms` (blt.c: `pb_nv50_2d_blit_ctl` with the
nv50_ms_blit of core/msaa.h) above 1x; `shadow_zeta` allocates a Z
buffer's companion at the target's level (the Z buffer's own size),
logs the undefined-depth note once per buffer, draws without depth
when it does not fit (logged); `d3dhw_bind` binds the companion, emits
element sizes and `MULTISAMPLE_MODE`; `emit_rs` emits
`MULTISAMPLE_ENABLE` = (ms > 1 and D3DRS_MULTISAMPLEANTIALIAS, default
TRUE); MULTISAMPLEMASK is logged once per change and ignored; `surf_alloc`
reads dwCaps3 into `ms_app` and allocates a Z buffer asked multisampled
at that level (part (a)); `shadow_free` frees intermediate and
companion. With `fsaa app` and no dwCaps3 type every path is the old
one (1x shadows uncounted, `blt_copy`, MULTISAMPLE_ENABLE 0 as
g3d_init left it).

**F3 — The conformance scenes (Linux to write, VM to run).** `d3d8test
fsaa` (explicit types and the forced full-screen variant through
`SETTINGS_SET`) and `d3dtest fsaa` (forced; Lock-after-draw) as in
section 5, with the 1.1 pattern in a table and the measured counts
printed. *Files:* `tools/win98/d3d8test/d3d8test.c`,
`tools/win98/d3dtest/d3dtest.c`. *Done when:* the forced variants pass
in the VM (part (b) done; STATUS.md); the explicit variants report
"not supported" from `CheckDeviceMultiSampleType` (no caps yet) and
skip. *Where:* Linux, then VM.
*Status 2026-11-10: run, 0 failures in both programs* (forced levels;
the explicit scenes SKIP until F6). As written (`p6: fsaa: F3`):
`d3d8test fsaa`: CheckDeviceMultiSampleType printed per format and
type (F5's readout); forced on a full-screen 640x480 device with a
lockable back buffer and D16 at app/2x/4x/8x (the device created after
SETTINGS_SET fsaa, the picture read back with GetFrontBuffer): the
conformance scene's edge pixels against `nv50_ms_tri_cover` (the
vertices at v + 1/2 in the hardware grid, D3D's integer pixel
centres), MULTISAMPLEANTIALIAS FALSE binary, a LockRect of the back
buffer between two draws (the HUD case); explicit windowed devices
with MultiSampleType 2/4/8 where offered, else SKIP. `d3dtest fsaa`:
the same forced sequence on a DX7 flip chain (T&L HAL on the back
buffer, Z16), Lock-after-draw included. Both link core/msaa.c
(tools/win98/Makefile). Tolerance 2/255 (+1 at 8x, +8 on a 16-bit
desktop); on-edge pixels (the fill rule) not judged.

**F4 — Tab and docs for (b) (Linux to write, VM to check).** The combo,
the cost line and the "next game" note in `tab32/`; `nvset` already
done; README/plan status. *Files:* `tab32/nv50cpl.{c,h,rc}`,
`hal32/README.md`, `docs/plans/drivertab-plan.md` (T10 status),
`docs/history/open-points-2026-11-13.md`. *Done when:* Apply in the tab followed by a game start
shows the change on the capture card; the cost line matches
`nv50_fsaa_cost`. *Where:* Linux, VM.
*Status 2026-11-10: done in the VM*: 4x chosen in the tab showed "At
1024x768x32: 48 MB of video memory per game (of 240 MB)" (3DMark's
real allocation: two 12 MB shadows and a 24 MB Z32_S8 companion), Apply
wrote SETTINGS_SET fsaa 4 and the next `d3d8test fsaa` found it. As
written (`p6: fsaa: F4`):
"Antialiasing (FSAA): Application's choice / 2x / 4x / 8x" (`IDC_FSAA`
139, label 125, note 126; the D3D group grew by 28 dialog units, the
fan and about groups moved down, the page is 292 high; the note takes two lines) and the note
from `nv50_fsaa_cost(fb_width, fb_height, fb_bpp, level, stencil,
2)` against min(vram, 256 MB) - fb_gpu_size ("At 1024x768x32: 36 MB
of video memory per game (of 240 MB). Applies to the next full-screen
game." / "... does not fit the 240 MB; 4x will be used."), updated on
every selection; `nv50cpl.dll` links core/msaa.c. README / plan text
in F8.

**F5 — The DX8 format-list encoding probe (Linux to write, VM to
run).** `fmt8[]` gets a `ms_flip` / `ms_blt` pair; a build with the two
candidate encodings on one type each (say bit 2 and bit 3 on R5G6B5
only) and `d3d8test fsaa` printing what `CheckDeviceMultiSampleType`
returns for 2..8 on each format, with `D3DRS_MULTISAMPLEANTIALIAS` and
the explicit scenes still skipped. *Files:* `hal32/d3d/init.c`,
`d3d8test.c`. *Done when:* the encoding is known and in
`docs/ddi/d3d-handshake.md` (whether the 9x DX8 runtime also sends
`GETMULTISAMPLEQUALITYLEVELS`). *Where:* Linux, VM (ten minutes).
*Status 2026-11-10: done*: bit n - 1 (R5G6B5 with bits 2|3 answered
"2:no 3:yes 4:yes", full screen and windowed; `MS_BIT` in init.c; the
probe switch removed after the measurement; d3d-handshake.md). As
written (`p6: fsaa: F5`), deviation: the probe bits are behind the registry DWORD `FsaaProbe`
(HKLM\Software\nvlegacy\nv50, read at every GETFORMATCOUNT like
PsDebug), not behind the fsaa setting: forcing a level must not change
what the format list advertises. With it set, R5G6B5 gets
`wFlipMSTypes = wBltMSTypes = 0x000C` (bits 2 and 3); `d3d8test fsaa`
prints "CheckDeviceMultiSampleType R5G6B5 ...: 2:yes 3:yes 4:no" (bit
n) or "2:no 3:yes 4:yes" (bit n - 1). `fmt8[]` carries `ms_flip` /
`ms_blt` (all 0). GETMULTISAMPLEQUALITYLEVELS is answered "1 level"
and logged if it ever arrives. With `FsaaProbe` absent nothing changes.

**F6 — Part (a): the caps (VM).** The real bits for X8R8G8B8 / A8R8G8B8
/ R5G6B5 and the Z formats at 2x and 4x (8x once F1's two-pass resolve
passed F3 at 8x), each type in a commit of its own after `d3d8test
fsaa` passes it with explicit types (the resolve, edges, the
`MULTISAMPLEANTIALIAS` switch, `GetFrontBuffer`, windowed Present =
Blt resolve, full-screen Present = Flip resolve, a render-target
texture with MS sampled after). *Files:* `hal32/d3d/init.c`,
`docs/hw/STATUS.md`, `docs/history/open-points-2026-11-13.md` ("Not advertised: FSAA" closes).
*Done when:* rule 1 satisfied per type; a DX8 SDK sample that offers
multisampling (the DX8.1 SDK's samples take it from the device
enumeration dialog) runs at 4x. *Where:* VM.

**F7 — Performance and stabilisation (VM).** The measurements of section
5; the profile's `resolves` and `gpu copies` with and without FSAA;
Dink / Deus Ex / 3DMark2000 at 4x through a full run; `flip_lead` waits
unchanged in nature; decide whether 8x stays offered in the tab (cost
line) or is hidden. *Files:* `docs/hw/STATUS.md`, `tests/games.md`,
`docs/plans/drivertab-plan.md`. *Done when:* the numbers are in STATUS.md and
no game of the list regresses at `fsaa app`. *Where:* VM.

**F8 — Close-out (Linux).** `hal32/README.md` design decisions for T10
(the MS shadow, the Z companion, the resolve and upload rules, what
forcing applies to), `DESIGN.md` note ("Multisampling" paragraph
superseded: no DX9 StretchRect path needed on the DX8-level device),
`docs/hw/` the kinds and the measured filter, OPENPOINTS. *Where:*
Linux.

Parallel work while the VM is busy: F0, F1's code, F2's code, F3's
code, F4's code, F5's code can all be written and built on Linux; F1's
run needs the card; F2-F7's checks need the VM. Suggested sequence for
one implementer: F0 -> F1 code -> (card block: F1 run) -> F2 -> F3 ->
(VM block: F2+F3 checks) -> F4 -> F5 -> F6 -> F7 -> F8.

## 7. Risks and open questions

1. **The 2D engine's bilinear filter may not average a block exactly**
   (phase, fraction precision: the point-sampled path truncates 32.32
   below 2^-32, STATUS.md 2026-11-02). M in F1. *Recommendation:* if the
   error is <= 1 LSB with the measured phase, keep the 2D path; if it
   is biased or 16 bpp filters wrong, switch `shadow_resolve` to a
   3D-engine blit as Mesa does (a full-screen triangle, a `TEX` on a
   `TWO_D_NO_MIPMAP` TIC of the big surface with a LINEAR TSC: the
   pieces exist in `g3d_*` and `texture.c`), and for 8x Mesa's
   `tic[6] = 0x88000000` or the two-pass box through the 3D path. The
   2D engine runs on the same channel either way; nothing above
   `shadow_resolve` changes.
2. **Which surfaces does forcing apply to?** Flip chain members only
   (this plan), or also an application's offscreen `DDSCAPS_3DDEVICE`
   target of the display's size (windowed DX7 games, DX8 windowed
   devices whose back buffer is an offscreen plain surface)? The latter
   smooths windowed games too but can touch render-to-texture targets a
   game expects exact (3DMark2001's cube maps are 1x by this rule:
   textures are never chain members). *Recommendation:* chain members
   in F2; extend to `DDSCAPS_3DDEVICE` offscreen targets that are not
   textures and are at least the display's size in F7 if the owner
   wants windowed games covered, behind the same setting.
3. **A Z companion's contents across 1x / MS binds** (2.2): undefined
   depth for a game that interleaves render-to-texture and the back
   buffer with one Z buffer and no clear. *Recommendation:* accept and
   log once per surface; if a game of the list shows it (depth
   artefacts only under forcing), allocate every Z buffer at the forced
   level when forcing is on and bind MS Z even for 1x offscreen
   targets by forcing those targets too (option 2 above).
4. **The `wFlipMSTypes` / `wBltMSTypes` bit encoding** (bit n or bit
   n - 1 for n samples) is not in our headers or references
   (ddrawi9x.h:1376 says only "the D3DMULTISAMPLE_TYPE masks").
   *Recommendation:* F5 measures it in ten minutes of VM time before F6
   commits any cap; the finding goes to docs/ddi.
5. **CSAA** (`_VC_` modes, Z24_C8 / Z32_S8_C8 zeta, `CSAA_ENABLE`):
   NVIDIA's 8xQ/16x. Needs the C-chunk zeta formats, Mesa never used
   them, nothing to diff against. *Recommendation:* out of scope; a
   line in OPENPOINTS §6.
6. **Alpha-to-coverage** (`MULTISAMPLE_CTRL` bit 0) for alpha-tested
   foliage/fences under forced FSAA (NVIDIA's "transparency
   multisampling"): a tab checkbox later. *Recommendation:* not in T10;
   note it as a one-line follow-up (one method, one setting bit) once
   (b) runs.
7. **8x**: two 2D passes and a temporary, 2x the memory of 4x, 8x at
   1600x1200 with stencil over DirectDraw's budget. *Recommendation:*
   keep 8x in the model and the tab (the cost line and the logged
   fallback make it honest), gate it on F1's two-pass result, and let
   F7 decide if it is worth offering by default.
8. **`vid_used` accounting of shadows** changes what games see as free
   video memory (today's 1x shadows are invisible to them).
   *Recommendation:* count MS shadows and companions (the forced ones
   are the user's choice; the explicit ones are the application's), keep
   1x shadows uncounted as today so `fsaa app` changes nothing.
9. **A setting change while a game runs**: takes effect at the next
   chain, not live (a live change would need freeing and re-attaching
   every shadow with the picture carried over). *Recommendation:* as
   planned; the tab says so.
10. **`D3DRS_MULTISAMPLEMASK`**: *closed 2026-11-13.* The method exists
    (`MSAA_MASK`); honoured on the application's multisampled targets,
    0xffff on a forced level and for clears (STATUS.md).

## 8. Reviewers' checklist for the owner's session

- Confirm order (b) then (a), and the forcing scope of question 2.
- Confirm no API bump (reserved[0] -> fsaa, same layout) and the
  registry name `fsaa`.
- Schedule the F1 card block (the only hardware-unknown step).
- Decide whether 8x is offered in the tab from the start (question 7).
