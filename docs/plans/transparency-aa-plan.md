# Plan: transparency antialiasing

The plan for transparency antialiasing in nv50-legacy: while a draw has
the alpha test on and its render target has samples (the driver tab's
forced FSAA, a Direct3D multisample type, or an OpenGL pixel format with
samples), the driver turns on the 3D engine's alpha to coverage, so that
cutout textures (foliage, fences, Serious Sam's palm trees, animated
flames) get antialiased edges. It is what NVIDIA's GeForce 7 driver
called "transparency multisampling", an add-on the owner asked for on
2026-12-01, switched in the GeForce tab and with `nvset`. It is written
for the owner, who settled its open questions on 2026-12-01 and, after
TA5's capture pairs, on 2026-12-02 (section 9), and for the agent who
builds it, one step at a time on a work branch `taa`. TA0 to TA4 are
built (2026-12-01): the probe's answers are in `docs/hw/3d.md` "In
OpenGL", the tests' counts in `docs/testing.md`. TA5's pairs were shown
to the owner: he prefers replace, drops 2x, and asked for the sharpened
alpha of TA5b. TA5b is built and tested (2026-12-02). After its capture
pairs (`tmp/taa/ta5b/`) the owner chose the sharpened alpha with its
width from the derivatives as what the tab's switch turns on, and
nothing else (2026-12-02, section 9): keep is removed, `TaaVariant`
stays as a registry-only diagnostic switch. TA6 and TA7 are done
(2026-12-02): the cost and the regression runs are in `docs/compat.md`
"Transparency antialiasing" and `docs/hw/3d.md` "In OpenGL", the
surviving facts in `hal32/design.md` 15 and `gl/design.md` 6, and the
plan is archived.
Transparency supersampling (shading per sample) is not possible on the
G92 and not planned (section 8).

Written 2026-12-01 from the code at d72dcb1 (branch `polish`), the
references under `ref/` and `docs/hw/`, without the card or the VM.
Markers: **V** verified by reading the code or the reference named,
**M** measured on the card (the evidence named), **I** inferred, **TQn**
a question the probe step TA1 answers.

Read first: `CLAUDE.md` (rules 1, 2, 3, 5 and the documentation rules),
`docs/hw/3d.md` "Multisampling" (its three subsections), `hal32/design.md`
sections 15 and 24 ("Dither"), `gl/design.md` sections 5 and 6 ("Forced
FSAA"), `docs/history/plans/fsaa-plan.md` sections 4 and 5,
`docs/history/plans/msaa-plan.md` section 8 (A1, A2), `core/settings.h`,
`core/msaa.h`, `tools/linux/gl-gpu/msprobe.c`, `tab32/README.md`.

## Contents

1. What it is, and where it stands
2. The hardware
3. Decisions
4. Design by place
5. Risks
6. Tests
7. Steps
8. Not planned
9. The owner's decisions (2026-12-01, 2026-12-02)

## 1. What it is, and where it stands

Multisampling stores several samples a pixel but runs the pixel program
once a pixel, at its centre. The alpha test then keeps or discards the
whole pixel, so every sample of an edge pixel of a cutout texture passes
or fails together, and the edge stays a staircase whatever the sample
count. Alpha to coverage turns the fragment's alpha into a sample mask
instead: alpha 0.5 covers about half the samples, and the resolve
blends the edge.

**The inventory:**

| Part | Today | Missing |
| --- | --- | --- |
| The card | `MULTISAMPLE_CTRL` (0x153c): bit 0 alpha to coverage, bit 4 alpha to one (V: rnndb `g80_3d.xml:800`, `core/hw/nv50_3d.h:1223`, Mesa `nv50_state.c:195-201`). Measured (M: `gl-gpu msprobe`, card B, 2026-11-23, `docs/hw/3d.md` "In OpenGL"): alpha to coverage covers nested sample sets (at 4x in the order 3, 0, 1, 2), dithered over 2 x 2 pixels, monotone in alpha, none at 0, all at 1, the mean within one sample of alpha x N, ANDed with `MSAA_MASK`. Alpha to one writes alpha 255 and keeps the colour, the coverage still comes from the fragment's alpha, blending and the alpha test see 1 | the full mask table (the orders at 2x and 8x are not recorded), the alpha test beside alpha to coverage, depth and stencil writes under it, alpha out of range, alpha to coverage with `MULTISAMPLE_ENABLE` 0 and at 1x, its cost (TQ1-TQ11) |
| `pushbuf/g3d` | `g3d_ms_ctrl(p, a2c, a2one)`, `MULTISAMPLE_CTRL` 0 in `g3d_init` (V) | nothing |
| `gl/` | `GL_SAMPLE_ALPHA_TO_COVERAGE` and `_ALPHA_TO_ONE` with an effect on a pixel format's samples (`hwstate.c` `ms()`, only while `ms_ops`, never under forced FSAA). `GL_ARB_multisample` is reported (`caps.c:412`, rule 1 satisfied by the `msaa` group and `gltest msaa:N`). The alpha test is the hardware's (`zsa()`: `ALPHA_TEST_ENABLE`, `_REF`, `_FUNC`) (V) | the transparency decision for forced FSAA and formats with samples, a `gl_os` hook for the setting |
| `hal32/` | `emit_rs` (`d3d/draw.c:883`): `ALPHA_TEST_ENABLE`, `_REF`, `_FUNC` from the render states, `MULTISAMPLE_ENABLE` from the bound target's samples and `D3DRS_MULTISAMPLEANTIALIAS`, `MSAA_MASK`. `MULTISAMPLE_CTRL` is never written (`g3d_init`'s 0). DX5 to DX8 contexts all go through `d3d_set_rs` and `emit_rs`. DX8 has no API for alpha to coverage (V) | the decision in `emit_rs`, `MULTISAMPLE_CTRL`, a reset in `zpass.c` |
| Settings | `struct nv50_settings`, 64 bytes, API 9. `gamma[3]` and `flags` are reserved, stored as 0, not in the registry (V: `api.h:797-864`, `core/settings.c:20-66`) | a switch |
| Tab, `nvset` | the FSAA combo with its cost note (`IDC_FSAA`), `nvset fsaa app\|2\|4\|8` (V) | a checkbox, `nvset taa on\|off` |
| Tests | `msprobe a2c` and `a2one`, `gl-gpu` scene `msaa/alpha-coverage`, `d3d8test fsaa`, `d3dtest fsaa`, `gltest fsaa:forced` (V) | transparency scenes and configurations |

`docs/open-points.md` lists "alpha-to-coverage (`MULTISAMPLE_CTRL` bit
0) as a tab option" among the FSAA follow-ups (section "DirectDraw and
Direct3D"): this plan closes it. Its pointer list under "GPU core" still
calls alpha to coverage "untried", which the 2026-11-23 measurement
contradicts. TA7 corrects both.

**What the target programs do** (V, read in the Serious Engine 1.10
source, Croteam's release, as the msaa plan's WP0 did, and
`docs/compat.md`):

- **Serious Sam: The First Encounter demo** runs on OpenGL in the
  reference VM ("640x480xDesktop ICD fullscreen", format 1). Its cutouts
  are alpha-tested with `glAlphaFunc(GL_GEQUAL, 0.5)` (`Gfx_OpenGL.cpp:509`,
  the Direct3D renderer `D3DCMP_GREATEREQUAL` 128,
  `Gfx_Direct3D.cpp:531-532`), blending off and depth writes on: keyed
  brush polygons (`DrawPort_RenderScene.cpp:1464`), transparent models
  (`RenderModel_View.cpp`, `STT_TRANSPARENT`), transparent particles
  (`DrawPort_Particles.cpp:148-152`). The layers drawn after a keyed
  first layer use depth `EQUAL` with the alpha test off
  (`DrawPort_RenderScene.cpp:1533-1536, 1587-1589`). The engine
  multisamples only through 3dfx's T-buffer, so it gets samples only from
  the tab's forced FSAA (`docs/compat.md` "Multisample pixel formats in
  the OpenGL programs").
- **3DMark2001 SE, the Advanced Pixel Shader test**: vegetation sprites,
  DXT5 with full mip chains, `ALPHAFUNC GREATEREQUAL 0x80`
  (`docs/compat.md` "Advanced Pixel Shader: 1-pixel lines at the
  horizon"). The trees of the Nature test are not read yet (TD10's log
  tells).
- **The DX7 SDK's Billboard**: alpha-tested trees (`docs/compat.md`
  "DirectX 7.0a SDK: Direct3D samples and tutorials").

**What NVIDIA's driver did** (not verified): reviews of the GeForce 7800
GTX (Beyond3D's image quality page,
<https://beyond3d.com/content/reviews/38/6>, as quoted by a web search,
2026-12-01) say transparency
multisampling acts on draws with the alpha test on and alpha blending
off, at the sample count of the FSAA setting. Whether the driver kept or
dropped the alpha test, and what it did with the reference value, is in
no document found. The plan does not depend on it: TA1 and TA5 decide
by measurement and by eye.

## 2. The hardware

### 2.1 What is measured

The facts of section 1's first row (M). In addition, from the same
probe and `docs/hw/3d.md`:

- `MULTISAMPLE_ENABLE` and `MSAA_MASK` changed between two draws of one
  batch take effect at the second, without `GRAPH_SERIALIZE` (A4). The
  same is expected of `MULTISAMPLE_CTRL` (I, TQ3 checks it in passing).
- A clear by `CLEAR_BUFFERS` reaches every sample whatever alpha to
  coverage says (`gl-gpu` scene `msaa/clear`: "the colour clear in every
  sample under the coverage mask and alpha to coverage").
- The 3D class has no dither switch (rnndb, Mesa). The pixel programs
  dither 16-bpp colour themselves, RGB only, the alpha untouched
  (`shader/frontend/dither.c`).
- No method that selects the alpha-to-coverage pattern is known.
  `COVERAGE_LUT` (0x1670, four 8-bit fields) is in the rnndb with no
  description, and neither Mesa nor this driver writes it (TQ11).
  No method of the class turns the 2 x 2 dither off either (TA5b's
  reading of rnndb and NVIDIA's later class headers, 2026-12-02:
  `docs/hw/3d.md` "In OpenGL"): the dither switch arrives with Fermi,
  and 0x1670 is Fermi's line-smoothing edge table.

### 2.2 Keep or replace the alpha test (I)

A cutout texture's alpha is 0 or 1 at its texels. Filtering makes a ramp
across one texel at the cutout's border, and the alpha test at reference
r draws a hard edge along the contour alpha = r. With alpha to coverage
there are two ways:

- **Replace**: `ALPHA_TEST_ENABLE` 0, alpha to coverage on. Coverage is
  about alpha x N over the whole ramp, and the resolved edge crosses half
  intensity at alpha 0.5. Every coverage level of the sample count is
  used.
- **Keep**: `ALPHA_TEST_ENABLE` as the application set it, alpha to
  coverage on. Fragments below r are discarded, the rest cover about
  alpha x N samples. The coverage jumps from 0 to about r x N at the
  contour, then ramps to N.

For r = 0.5 (the Serious Engine, 3DMark2001's 0x80) both put the visible
edge where the alpha test put it. Replace smooths the whole transition (a
pixel at alpha 0.3 is 30 % leaf), keep only its upper half (50 % to 100 %).
For r below 0.5 both put the visible edge at alpha 0.5, inside the
application's edge: the cutout gets thinner by up to half the ramp. For r
above 0.5 replace moves the edge outward and keep leaves it at r.

Under magnification the ramp is a texel wide on the screen, so a close-up
leaf edge under alpha to coverage becomes a band of dithered coverage a
texel wide (the 2 x 2 dither of section 1 makes its levels). Replace
makes that band twice as wide as keep. This is the main thing the eye
has to judge (TA5).

A remapped alpha, alpha' = sat(0.5 + g (alpha - r)), puts the edge at
r and narrows the band (later engines take g from the alpha's
screen-space derivatives). TA5 showed the band's dither inside partly
transparent texels (Serious Sam's fronds a see-through stipple,
3DMark2001's reeds fainter), and the owner asked for it on 2026-12-02:
TA5b builds it as TaaVariant 3, a pixel program epilogue in `shader/`
built like the dither's, with a constant g and with g from the
derivatives.

### 2.3 Questions for the probe (TA1)

| # | Question | Why it matters |
| --- | --- | --- |
| TQ1 | The mask table: at 2x, 4x and 8x, for each alpha a/255 (a = 0..255), the samples covered at each pixel. The dither's period (2 x 2 per `docs/hw/3d.md`, checked over 8 x 8 pixels) and its anchor (the same masks at the same window position modulo the period wherever a rectangle lies, in the card's window coordinates, so that gl/'s bottom-up rows and the HAL's top-down rows can both be modelled: `d3d8test taa`'s texel case confirms the HAL's). The orders at 2x and 8x | an exact model `nv50_ms_a2c_mask` for the scenes, or the reason they judge block means |
| TQ2 | The alpha's precision: a sweep in 1/4096 steps across the mask changes at 4x. Does alpha to coverage quantise to 8 bits, to fewer, or compare the float? | how exact a model with filtered (not k/255) alphas can be |
| TQ3 | The alpha test beside alpha to coverage: under `GEQUAL 0.5`, alpha 0.3 covers nothing and alpha 0.6 its alpha-to-coverage mask (the test sees the fragment's alpha, the coverage applies to the survivors). The other seven functions once. A change of `MULTISAMPLE_CTRL` between two draws of one batch | the "keep" variant rests on it |
| TQ4 | Depth and stencil under alpha to coverage: only covered samples get depth and stencil writes (Z32_S8_X24 at the level), and a second draw of the same rectangle with depth `EQUAL`, alpha to coverage off and another colour changes exactly those samples | the Serious Engine's layers (section 1) |
| TQ5 | Alpha outside [0, 1] from a pixel program (-0.5 and 1.5, through `shader-gpu`'s raw 3D setup where gl/ clamps): none and all | a fixed-function `MODULATE2X` or a ps 1.x result may reach the ROP above 1 (I) |
| TQ6 | Alpha to coverage with `MULTISAMPLE_ENABLE` 0 on a multisampled target, and on a 1x target (`MULTISAMPLE_MODE_1X1`): does it drop samples or whole pixels (a screen door) | never used (TD5, TD6), but a state left on by mistake would show it, and `docs/hw/3d.md` records it |
| TQ7 | A texture's alpha (A8R8G8B8, point-sampled, one texel a pixel) gives the masks of the same alpha as a flat colour | the alpha at the pixel's centre is what alpha to coverage sees |
| TQ8 | A B5G6R5 target: the same masks | the 16-bpp configurations |
| TQ9 | With alpha to coverage on and blending off, the alpha written is the fragment's | a later `DESTALPHA` blend |
| TQ10 | Cost: 16 full-screen quads of an alpha-noise texture at 1024x768, 4x and 8x (compressed colour), with the alpha test alone, keep and replace, timed to the fence (200 runs each) | partial coverage stores tiles uncompressed, and replace draws the fragments the test discarded |
| TQ11 | (optional) `COVERAGE_LUT`: whether writing it changes the masks (a pattern without dither?). Each write followed by a PGRAPH status read, the part skipped if it traps | a better pattern would be a free improvement |

## 3. Decisions

Taken here, with the owner's answers of 2026-12-01 folded in (section 9).

| # | Decision | Why |
| --- | --- | --- |
| TD1 | **When transparency antialiasing applies** to a draw: the setting is on, the target is rasterized by samples (4 or 8 samples, not 2: the owner, 2026-12-02, TR4; and `MULTISAMPLE_ENABLE` 1: Direct3D's `D3DRS_MULTISAMPLEANTIALIAS` true, OpenGL's forced FSAA always or `GL_MULTISAMPLE` on a format's samples), the alpha test is on with the function `GREATER` or `GEQUAL` and the reference inside the band of TD3, blending is off (or `ONE`, `ZERO` with `ADD`), the application's own alpha to coverage and alpha to one are off (OpenGL), and the draw is the application's primitive, not a driver pass (gl/'s meta quads, the HAL's `zpass.c`) | NVIDIA's rule as reported (alpha test on, blending off) and the case cutouts use: the Serious Engine's keyed layers, 3DMark2001's sprites. With blending, a fragment would be made transparent twice. Particles (blended, often alpha-tested at reference 0) stay as they are |
| TD2 | **Keep or replace** (2.2): both are built behind the switch of TD11. **The owner picks the default from TA5's capture pairs** (2026-12-01), his choice recorded. **Replace is preferred over keep** (the owner, 2026-12-02). Replace of the sharpened alpha (TaaVariant 3, TA5b) is tried against it, and the owner picks between the two from TA5b's pairs. **The default is replace of the alpha sharpened with its width from the derivatives** (the owner, 2026-12-02: "Sharpened by slope looks best to me in all cases"), **and the tab's switch chooses between off and it, nothing else** (the owner's confirmation, 2026-12-02). Keep is removed with its code path and its tests (2026-12-02) | replace uses every coverage level, keep never draws where the application's test did not and its band is half as wide. The owner's eye decides |
| TD3 | **The reference band**: 1/4 to 3/4 inclusive (Direct3D `ALPHAREF` 64 to 191, OpenGL 0.25 to 0.75), adjusted in TA5 from the census of TD10. Outside it the alpha test stays alone | a reference near 0 means "discard empty texels", often with the alpha used for something else (gloss, a light factor): alpha to coverage would make such opaque surfaces see-through. Near 1 it would move the edge far |
| TD4 | No transparency antialiasing for `LESS`, `LEQUAL`, `EQUAL`, `NOTEQUAL`, `NEVER`, `ALWAYS` | more alpha covers more samples, the inverse of an inverted cutout. Such cutouts are rare |
| TD5 | With `MULTISAMPLE_ENABLE` 0 (`D3DRS_MULTISAMPLEANTIALIAS` FALSE, `GL_MULTISAMPLE` off on a format's samples) none | the application turned multisampling off |
| TD6 | **Never at 1x**: `MULTISAMPLE_CTRL` is 0 whenever the target has one sample (a forced level that fell back to 1x included). **Nor at 2x** (the owner, 2026-12-02) | neither API defines alpha to coverage without samples. TQ6 records what the card would do. At 2x the three levels a pixel, dithered over 2 x 2 pixels, are too coarse (TA5's pairs) |
| TD7 | **Live**: the HAL reads the setting with `hal_settings(FALSE)` in `prepare()` (at most every 250 ms from the VxD), gl/ once a batch as it asks for the anisotropy (`gl_os.taa`). A change reaches a running game within 250 ms | the decision is per draw and allocates nothing, unlike an FSAA level |
| TD8 | **Off by default**, switched by a checkbox of its own and `nvset taa on\|off` (the owner, 2026-12-01) | it changes how every alpha-tested draw looks. An add-on is opted into, as NVIDIA's was |
| TD9 | **The setting is bit 0 of `flags`** in `struct nv50_settings` (`NV50_FLAG_TAA`): `flags` becomes a bit set whose unknown bits the clamp clears, stored in the registry as the value `"flags"` (entry 11, `NV50_SETTINGS_NREG` 12), `NV50_SETTING_FLAGS (1u << 12)`. **No API version bump** | the same layout with 0 as the default is the rule `api.h` gives its reserved fields, and the precedent of `aniso`, `fsaa` and `fps_max`. An older core clamps the field to 0, so a newer tab reads the switch back as off. A bit set keeps 31 bits for later switches, and `gamma[]` stays reserved for the gamma track (T7) |
| TD10 | **The log**: each context logs its first decision and each new combination of function, reference, blending and sample count, at most 16 lines a context: "taa: alpha test GEQUAL 0.502, blend off, 4x: alpha to coverage, the test replaced" or "taa: alpha test GREATER 0.000, blend off, 4x: not taken (reference outside 0.25..0.75)" | the census of what games do (TD3), and a user's log says why it did or did not act |
| TD11 | **A switch for the A/B**: the registry DWORD `TaaVariant` under `HKLM\Software\nvlegacy\nv50`, read by nv50hal.dll at every ContextCreate (as `PsDebug`) and by nv50gl.dll at load (as `GlTexUnits`): 0 the default of TD2, 1 keep, 2 replace, 3 replace of the sharpened alpha (TA5b) with its width in bits 8-15 (0 the default, 1..254 a constant k, 255 from the derivatives), bit 4 also with blending whose factors do not read the source alpha (TR3). **It stays until the owner has chosen between replace and the sharpened alpha** (2026-12-02); then removed at close-out unless a game needs a variant other than the default, then documented as a compatibility switch. **After the owner's choice it stays as a registry-only diagnostic switch, with no control in the tab, as long as it costs no maintenance** (the lead, 2026-12-02, with the owner's confirmation): absent, 0 and every value not named are the default (the sharpened alpha by the derivatives), 2 the plain alpha (replace, for comparison), 3 the sharpened alpha with its width in bits 8-15 (debugging). 1 (keep) and bit 4 are removed. It is documented with the other registry switches (`hal32/README.md` "Registry switches", `gl/design.md` section 8) | the fsaa plan's `FsaaProbe` did the same for one measurement |
| TD12 | **One decision function** `nv50_taa()` in `core/msaa.{h,c}` (rule 2, host-tested), called by the HAL and gl/ with their state in GL's comparison numbers (the HAL's `gl_cmp` already makes them) and the reference as a 16-bit fraction (`ALPHAREF` x 257, GL's clamped float x 65535 rounded) | one rule for both APIs, tested on Linux. `core/msaa.c` is already linked by the HAL, gl/, the tab and the tests |
| TD13 | **The tab**: a checkbox of its own labelled "Transparency antialiasing" (the owner, 2026-12-01) under the FSAA combo, always enabled | it acts on the application's own samples too, not only on forced FSAA |
| TD14 | Colour-keyed cutouts (DX5-7 `COLORKEYENABLE`) are not covered | they are discarded in the pixel program, not alpha-tested (section 8) |

## 4. Design by place

### 4.1 core: the decision and the model

    /* core/msaa.h (indicative) */
    #define NV50_TAA_A2C    1u      /* MULTISAMPLE_CTRL ALPHA_TO_COVERAGE */
    #define NV50_TAA_TEST   2u      /* ALPHA_TEST_ENABLE stays on */
    #define NV50_TAA_REF_LO 0x4000u /* TD3: 1/4 of 0xffff */
    #define NV50_TAA_REF_HI 0xc000u /* 3/4 */
    struct nv50_taa_in {
        u32 on, variant;            /* the setting's bit, TaaVariant (TD11) */
        u32 samples, ms_enable;     /* the target's, MULTISAMPLE_ENABLE */
        u32 alpha_test, func, ref16;/* the application's test, GL numbers */
        u32 blend_plain;            /* off, or ONE/ZERO/ADD */
        u32 blend_reads_src_alpha;  /* for TaaVariant bit 4 */
        u32 app_ms_ops;             /* GL: the application's A2C or A2ONE */
        u32 driver_pass;            /* meta quads, zpass */
    };
    /* what to emit: NV50_TAA_TEST alone (the test as set), NV50_TAA_A2C
     * with or without NV50_TAA_TEST, or 0 (no test) */
    u32 nv50_taa(const struct nv50_taa_in *in);
    /* TQ1's table, if it is one: the samples alpha a/255 covers at window
     * pixel (x, y) */
    u32 nv50_ms_a2c_mask(u32 samples, u32 alpha8, u32 x, u32 y);

Callers fill the structure field by field (rule 2: no non-constant
initialisers for local structs). `nv50_ms_a2c_mask` is written in TA1
only if TQ1 finds a table that depends on nothing but the sample count,
the alpha and the position modulo the period.

### 4.2 The Direct3D HAL

- **`emit_rs`** (`d3d/draw.c`): fills `nv50_taa_in` from `rs[]`
  (`ALPHATESTENABLE`, `ALPHAFUNC` through `gl_cmp`, `ALPHAREF`,
  `ALPHABLENDENABLE`, `SRCBLEND`, `DESTBLEND`, `BLENDOP` with the DX6
  `BOTHSRCALPHA` forms resolved as today), `d3dhw_bound_ms()`, the
  `MULTISAMPLE_ENABLE` value it already computes, the setting and the
  variant. It emits `ALPHA_TEST_ENABLE` from the result and
  `g3d_ms_ctrl(p, result & NV50_TAA_A2C, 0)` beside it, so every write of
  the one is a write of the other (TR7). "Reads the source alpha": a
  factor `SRCALPHA`, `INVSRCALPHA` or `SRCALPHASAT` on either side.
- **`prepare()`**: when the setting's bit differs from what the context
  last emitted, `D3DDIRTY_RS` (TD7). Every render state already marks
  `D3DDIRTY_RS` (`d3d_set_rs`), and a target bind marks everything
  (`d3dhw_fb_changed`, `draw.c:1320`), so the sample count is fresh.
- **`zpass.c`**: `g3d_ms_ctrl(p, 0, 0)` with its other resets (the pass
  draws an R16 target at 1X1 with the program's own alpha, TQ6). The next
  draw emits its render states again as today (`d3dhw_state_lost`).
- **Clears** (`d3dhw_clear`) use `CLEAR_BUFFERS`, which alpha to coverage
  does not reach (2.1): nothing.
- **`TaaVariant`** read with `PsDebug` at ContextCreate, the log lines of
  TD10 per context.
- **Caps**: none change. DX8 has no alpha to coverage (rule 1 untouched).

### 4.3 OpenGL

- **`hwstate.c`**: `gl_hw_taa(c)` fills `nv50_taa_in` from `c->st`
  (`GLC_ALPHA_TEST`, `alpha_func`, `alpha_ref`, `GLC_BLEND` with the
  factors and equation), the drawable (`ms`, `ms_raster`), the
  application's multisample operations (`ms_ops` with
  `GLC_SAMPLE_ALPHA_TO_COVERAGE` or `_ALPHA_TO_ONE`), `c->taa` (from
  `gl_os.taa`), the meta flag and the variant. `zsa()` emits
  `ALPHA_TEST_ENABLE` from it, `ms()` emits `MULTISAMPLE_CTRL` as the
  application's alpha to coverage and to one, or the decision's alpha to
  coverage.
- **Dirty state**: while `c->taa` is on, any of `GL_D_ZSA`, `GL_D_BLEND`,
  `GL_D_FB` and `GL_D_MS` in `c->dirty` adds `GL_D_ZSA | GL_D_MS` in
  `gl_hw_emit`. A change of `gl_os.taa` between batches marks both.
- **Meta**: `gl_meta_begin` marks the context so that `gl_hw_taa` answers
  "the test as set", `gl_meta_end` marks `GL_D_ZSA | GL_D_MS`. Clear
  quads, `glBitmap`, `glDrawPixels` and `glCopyPixels` keep writing every
  sample of a pixel (`gl/drawpix.c`).
- **`gl_os`**: `u32 (*taa)(void *ctx)`, asked once a batch as `aniso` is
  (`gl/gl_os.h`), answered by gl32 from `glv_settings(0)->flags &
  NV50_FLAG_TAA`. The variant comes with gl32's other switches at load
  (`gl_os.options` or a field of its own). May be NULL: never.
- **What GL reports** does not change: `glIsEnabled(GL_ALPHA_TEST)` and
  `glGet` of the function and reference answer the application's state,
  the extension string and the caps stay as they are.
- `gl/design.md` 6 ("Forced FSAA") gets a paragraph "Transparency
  antialiasing", `gl/README.md` the line in its state.

### 4.4 Settings, VxD, registry

- `core/include/nv50core/api.h`: `flags` documented as the bit set,
  `NV50_FLAG_TAA` (bit 0), `NV50_FLAGS_KNOWN`. The comment above the
  structure: `gamma[]` is what stays reserved.
- `core/settings.{h,c}`: default 0, the clamp clears unknown bits and
  reports `NV50_SETTING_FLAGS`, `NV50_SETTING_RESERVED` now means
  `gamma[]` only, the registry table gains `"flags"` as entry 11,
  `nv50_settings_reg_field` returns `&s->flags`.
- The VxD: its SET log line names `taa` (`vxd/ioctl.c`). The registry
  code is table-driven (`vxd/registry.c`): nothing per field.
- `hal32/vxd.c` and `gl32/vxd.c`: their "settings gen" log lines name
  `taa`.
- `tools/gen/abi_layout.py`: the structure identical under the six
  compilers.

### 4.5 nvset

`nvset taa on|off` sets or clears the bit over the VxD's current copy,
`nvset show` prints `taa on` or `taa off`, a reset clears it
(`tools/win98/nvset/nvset.c`).

### 4.6 The tab

- A checkbox `IDC_TAA` (123, free) "&Transparency antialiasing" (the
  owner's label, TD13) under the FSAA combo at y 178. The FSAA note
  moves to y 190, the "Direct3D and DirectDraw (full screen)" group grows
  by 12 dialog units, the Fan and About groups move down by 12, the page
  becomes 312 high. The accelerator T is free.
- Apply sends the bit only when the checkbox changed, over the VxD's
  current copy read at Apply, keeping the other bits (the page's rule:
  `tab32/README.md`, the Apply bullet).
- The page must still show whole in Display Properties > Settings >
  Advanced (checked on the capture in TA4). If it does not, the FSAA note
  shrinks to one line instead.

## 5. Risks

| # | Risk | Answer |
| --- | --- | --- |
| TR1 | A surface whose alpha is not opacity (gloss, a light factor), alpha-tested at a middle reference, turns partly see-through | the band (TD3), off by default, the census log (TD10), the A/B in TA5 |
| TR2 | An object faded by its vertex alpha under the alpha test without blending: it vanished at once under the test and now dissolves in a dither (replace) or thins out (keep) | a different look, not a defect. Seen in TA5 if a game of the list does it |
| TR3 | **Multi-pass cutouts** whose later passes blend with depth `LEQUAL` (not `EQUAL`) and keep the alpha test: they reach samples the first pass left uncovered, a faint fringe of the later pass on the background at the edge | the Serious Engine uses `EQUAL` (TQ4 proves the samples match). If a game shows the fringe, `TaaVariant` bit 4 gives the later passes alpha to coverage too, and since the masks depend only on alpha and position (TQ1) every pass covers the same samples. No game of TA5 showed it, and bit 4 went with keep (2026-12-02, TD11) |
| TR4 | **2x**: three coverage levels a pixel, the 2 x 2 dither visible as a static pattern along foliage | it acted at 2x too (the owner, 2026-12-01); dropped after TA5's 2x captures: 4x and 8x only (the owner, 2026-12-02, TD6) |
| TR5 | **Magnified cutouts**: a dithered band a texel wide (2.2), and partly transparent texels inside a cutout dithered all over (TA5) | the sharpened alpha of TA5b |
| TR6 | Text or a HUD drawn alpha-tested into the multisampled back buffer: glyphs point-sampled one texel a pixel have alpha 0 or 1 and look the same, scaled filtered glyphs get soft dithered edges | a game HUD in TA5 |
| TR7 | **A state leak**: `MULTISAMPLE_CTRL` left on for a later draw without the test (a surface at alpha 0.5 suddenly half covered) | `ALPHA_TEST_ENABLE` and `MULTISAMPLE_CTRL` are always written together from one decision (4.2, 4.3), the internal passes reset it, and the `taa/leak` scene checks it |
| TR8 | **Cost**: partial coverage stores a tile uncompressed at 4x and 8x (`docs/hw/3d.md` "Compression"), and replace draws the fragments the test discarded (alpha between 0 and the reference) | TQ10 measures the worst case, TA6 a benchmark. Expected within noise in 3DMark2001's overall score (I) |
| TR9 | **16-bit targets**: the program's 4 x 4 colour dither (RGB only) over the 2 x 2 coverage dither | the B5G6R5 configurations and `bpp=16` runs |
| TR10 | The application's sample mask (`D3DRS_MULTISAMPLEMASK`, `glSampleCoverage`) | ANDed with the coverage (M, 2026-11-23), in GL 1.3 4.1.3's order. Nothing to do |

## 6. Tests

**Linux, no card** (`make test`):

- `core/tests/test_msaa.c`: `nv50_taa` over a table of every case of TD1
  to TD6 (the setting, 1/2/4/8 samples, the enable, the test, the eight
  functions, references 0, 63, 64, 128, 191, 192, 255 in 1/255 and the
  GL floats 0.25 and 0.75, blending off, `ONE`/`ZERO`, `SRCALPHA`, the
  application's multisample operations, a driver pass, the three
  variants). `nv50_ms_a2c_mask`, if TA1 writes it: TQ1's table and its
  properties (none at 0, all at 255, nested, monotone, the 2 x 2 mean
  within one sample of alpha x N).
- `core/tests/test_settings.c`: `flags` default 0, unknown bits cleared
  with `NV50_SETTING_FLAGS`, the store, the registry name and field of
  entry 11.
- `gl/tests/test_gl_taa.c` (new, beside `test_gl_fsaa.c`): the methods
  over the fake channel (`ALPHA_TEST_ENABLE`, `MULTISAMPLE_CTRL`) for the
  setting off, forced 4x with `GL_GEQUAL 0.5` and blending off (alpha to
  coverage, the test by variant), blending on, `GL_LESS`, reference 0,
  `GL_MULTISAMPLE` off on a format's samples, the application's own alpha
  to coverage, `glBitmap` / `glDrawPixels` / a masked clear inside meta
  (none), a later draw without the test (`MULTISAMPLE_CTRL` 0),
  `gl_os.taa` changing between batches, `glIsEnabled` and `glGet`
  unchanged.
- `make watcom-check` (rule 2), `abi_layout.py` unchanged.

**Card** (one card block, the VM off):

- `build/gl-gpu msprobe [N] taa` (a new part of `msprobe.c`): TQ1-TQ10,
  TQ11 if wanted. A check where a model exists (TQ3 to TQ9, and TQ1 once
  `nv50_ms_a2c_mask` is written), info lines for the rest. Added to
  `make hw-test` with the other msprobe parts.
- `gl-gpu` group `taa` (`gl/tests/scenes_taa.c`, so that `gltest` runs
  the same code):
  - `ladder`: rectangles of flat alpha k/16 under `GL_GEQUAL 0.5`,
    blending off: each pixel the mix of its mask's count (exact with
    `nv50_ms_a2c_mask`, else each 2 x 2 block's mean within one sample of
    alpha x N).
  - `texel`: an A8 texture point-sampled one texel a pixel with every
    alpha 0..255: exact per pixel as `ladder`.
  - `cutout`: a 2 x 2 alpha texture (0 and 1) magnified 16 times with
    bilinear filtering: coverage monotone across the ramp, the half point
    at alpha 0.5 within a pixel, nothing where alpha is 0.
  - `layers`: the Serious Engine's way: a keyed pass with depth writes,
    then depth `EQUAL`, the test off, another colour: the same samples
    change.
  - `off`: blending on, `GL_LESS`, references 0 and 1, `GL_MULTISAMPLE`
    off on a format's samples, the application's alpha to coverage on:
    each the plain alpha test's binary edge exactly.
  - `leak`: after a transparency draw, a draw without the test at alpha
    0.5 covers every sample.
  - `meta`: `glBitmap` and `glDrawPixels` with the alpha test on cover
    every sample of their pixels.
  - `keep` and `replace`: the two variants on `ladder` and `cutout`.
- New `gl-gpu` configurations with `gl_os.taa` answering 1: "64x48 bgra8
  d24s8 fsaa forced Nx taa" for N = 2, 4, 8, "67x53 b5g6r5 d16 fsaa forced
  4x taa" and "64x48 bgra8 d24s8 msaa 4x taa". They run the `taa` group
  and the groups whose scenes use the alpha test (today `basic`, `attrib`,
  `pixel`, `depth`: the scenes with `GL_ALPHA_TEST`), whose models take
  `gls.taa` or, where a model cannot say, skip the alpha-tested pixels
  with an info line. Every existing configuration has `taa` 0 and keeps
  its count. The `taa` group also runs at 1x and with `taa` 0, where every
  case is the plain alpha test.

**VM:**

- `gltest taa:forced`: the tab's switch on with `fsaa` 2, 4 and 8 in
  turn (`SETTINGS_SET`, as `fsaa:forced`), the `taa` group and the
  alpha-test groups on the three windows judged per sample, then on the
  `msaa:4` windows with `fsaa app`, the settings put back. At 32 and 16
  bpp.
- `d3d8test taa`: forced 2x, 4x and 8x on a full-screen 640x480 device
  (the `fsaa forced` way) with the switch on: the ladder (diffuse alpha,
  flat shading), a point-sampled alpha texture one texel a pixel (exact),
  a bilinear cutout (monotone, the half point), the layers scene (`ZFUNC
  EQUAL`), the off cases (the switch off, `ALPHABLENDENABLE` with
  `SRCALPHA`, `ALPHAFUNC LESS`, `ALPHAREF` 0, `MULTISAMPLEANTIALIAS`
  FALSE, 1x: the alpha test's binary edge), `MULTISAMPLEMASK` ANDed on an
  explicit 4x type, a live change (`SETTINGS_SET` between two frames, the
  frame after 300 ms changed), the settings put back. On X8R8G8B8 and
  R5G6B5. Not part of `draw` (it changes the settings).
- `d3dtest fsaa`: one transparency case on the DX7 flip chain (forced
  4x, the ladder), Lock-after-draw unchanged.
- With the switch off: `d3dtest`, `d3d8test`, `gltest` whole, `ddtest`
  and `tools/vm/gates.sh` keep their counts.
- `nvset taa on`, `off`, `show`. The tab's Apply then a game start.

**Visual** (VM, TA5): the Serious Sam TFE demo at forced 4x (then 2x and
8x) with the switch off, keep and replace, one view (a palm tree near
the start of the demo's level, the camera unmoved after loading, or a
quick save loaded each time): exact frames with `tools/vm/fbdump.py`, the
screen with `tools/vm/capshot.py`. The same for 3DMark2001 SE's
Advanced Pixel Shader test and Nature (vegetation), the DX7 SDK's
Billboard (trees) and the UT2003 demo's Antalus fly-by (foliage, a second
OpenGL engine), and one game's HUD (TR6). Cropped pairs under
`tests/evidence/taa/`. The census of TD10 from the same runs.

**Performance** (TA6): 3DMark2001 SE at 1024x768, forced 4x, switch off
and on, two runs each back to back on a quiet host (`docs/testing.md`
4.3): the overall score and the frame rates of Nature and the Advanced
Pixel Shader test.

## 7. Steps

Where: **Linux** (no card, any time), **card** (the card on vfio-pci, the
VM off, scheduled), **VM** (the reference VM runs the build). One agent
at a time, commits named `taa: ...`.

**TA0 — The decision, the setting, the tools (Linux).** `nv50_taa` in
`core/msaa.{h,c}` with its tests, `flags` and `NV50_FLAG_TAA` (api.h, no
bump), the clamp, the registry entry, `nvset taa`, the log lines of the
VxD, the HAL and gl32. *Files:* `core/include/nv50core/api.h`,
`core/settings.{h,c}`, `core/msaa.{h,c}`, `core/tests/test_settings.c`,
`core/tests/test_msaa.c`, `tools/win98/nvset/nvset.c`, `vxd/ioctl.c`,
`hal32/vxd.c`, `gl32/vxd.c`. *Done when:* `make test`, `make
watcom-check` and `make win98` pass, `abi_layout.py` shows the structure
unchanged, nothing draws differently (no caller yet).

**TA1 — The probe (card).** `msprobe taa` (2.3, section 6), the answers
recorded in `docs/hw/3d.md` "Multisampling" ("In OpenGL"), the "Not
understood" list corrected. The probe sets the bit through GL's own
`GL_SAMPLE_ALPHA_TO_COVERAGE` on a format's samples, so it needs nothing
of TA2 or TA3. If TQ1 gives a table, `nv50_ms_a2c_mask` in
`core/msaa.c` and the probe's check against it. Written and compiled on
Linux beforehand. *Files:* `tools/linux/gl-gpu/msprobe.{c,h}`,
`tools/linux/hw-test.sh`, `core/msaa.{h,c}`, `core/tests/test_msaa.c`,
`docs/hw/3d.md`. *Done when:* every TQ is answered with its evidence,
the model check passes at 2x, 4x and 8x, `make hw-test` passes.
*Where:* card, about an hour. **The only step with hardware unknowns.**
If TQ3 or TQ4 fails, the plan comes back to the owner before TA2 (keep
or the layers would not work as section 2.2 assumes).

**TA2 — The HAL (Linux to write, VM to check).** `emit_rs`, `prepare()`,
`zpass.c`, `TaaVariant`, the log of TD10, and the `d3d8test taa` and
`d3dtest fsaa` cases written with it. *Files:* `hal32/d3d/draw.c`,
`hal32/d3d/zpass.c`, `hal32/d3d/context.c`, `hal32/hal.h`,
`tools/win98/d3d8test/d3d8test.c`, `tools/win98/d3dtest/d3dtest.c`.
*Done when:* both programs pass their transparency cases at 32 and 16 bpp
in the VM, and with the switch off every count is as before.

**TA3 — OpenGL (Linux to write, card and VM to check).** `hwstate.c`,
the dirty rule, meta, `gl_os.taa`, gl32's answer and switch, the `taa`
group and configurations, `test_gl_taa.c`, `gltest taa:forced`.
*Files:* `gl/hwstate.c`, `gl/meta.c`, `gl/gl_int.h`, `gl/gl_os.h`,
`gl/tests/scenes_taa.c`, `gl/tests/test_gl_taa.c`, the scenes of the
alpha-test groups, `tools/linux/gl-gpu/gl_gpu.c`, `gl32/vxd.c`,
`gl32/icd.c`, `tools/win98/gltest/`. *Done when:* `make test` passes,
the whole `gl-gpu` run passes in every configuration including the new
ones, `gltest` whole and `taa:forced` pass at 32 and 16 bpp, the
existing counts unchanged.

**TA4 — The tab (Linux to write, VM to check).** The checkbox, Apply,
the layout. *Files:* `tab32/nv50cpl.{c,h,rc}`, `tab32/README.md`.
*Done when:* the page shows whole on the capture, Apply followed by a
game start changes the picture, the switch survives a reboot (the
registry).

**TA5 — The A/B and the defaults (VM, the owner picks).** The visual
runs of section 6 for off, keep and replace at 2x, 4x and 8x, the census
of TD10. The pairs are shown to the owner (the Serious Sam TFE demo's
palm trees, 3DMark2001, UT2003) and he picks keep or replace (TD2). With
them: the band (TD3), 2x kept or dropped (TR4), and whether `TaaVariant`
stays. *Files:* `tests/evidence/taa/`, `docs/compat.md` (what each game
does), `core/msaa.c` if the band changes, `docs/history.md` (the
choice). *Done when:* the owner's choice of variant is recorded, with
the 2x decision.

**TA5b — Sharpened coverage (Linux to write, card and VM to check, the
owner compares).** The owner's third decision of 2026-12-02 (section 9).
First the question whether the class can turn alpha to coverage's dither
off (rnndb, NVIDIA's later class headers, Mesa, TQ11): the answer goes to
`docs/hw/3d.md` "In OpenGL". Then TaaVariant 3, replace of the sharpened
alpha alpha' = sat((alpha - c) k + 128/255), c a quarter of an 8-bit step
below the smallest alpha the test passes (`core/msaa.h`
`nv50_taa_sharp_*`): the decision returns `NV50_TAA_SHARPEN` with alpha
to coverage, the HAL and gl/ ask it before they pick the programs, and
the fixed-function pixel programs (both APIs) and the epilogue behind a
ps 1.x shader take it from their keys (`shader/frontend/a2c.c`). Two
widths: constant k (4 and 8) and k = 1 / max(fwidth(alpha), 1/1024)
from the derivatives, for which the backend translates `DSX` and `DSY`
into `quadop`. Applied only to draws the decision takes. With it, 2x
leaves the decision (TD6). *Files:* `core/msaa.{h,c}`,
`core/tests/test_msaa.c`, `shader/frontend/{a2c,ffps,ffkeys,d3dsm}.c`,
`shader/frontend/keys.h`, `shader/include/shader.h`,
`shader/backend/nv50/{lower,emit,lir}.c`, `isa.h`, `nv50.h`, `sim/sim.c`,
`shader/tests/test_ff.c`, `test_fixtures.c`, `fixtures/10_epilogue.txt`,
`hal32/d3d/{draw,context}.c`, `gl/{hwstate,draw,ffmap}.c`, `gl/gl_int.h`,
`gl/tests/{scenes_taa,scenes,test_gl_taa}.c`,
`tools/linux/gl-gpu/gl_gpu.c`, `tools/win98/d3d8test/d3d8test.c`,
`tools/win98/d3dtest/d3dtest.c`, `docs/hw/3d.md`. *Done when:* `make
test`, `make watcom-check` and `make win98` pass; `make hw-test`'s
shader-gpu `fixtures`, `ff` and `nv50` and gl-gpu's taa configurations
(the sharpened ones with the widths 4, 8 and the derivatives' included,
judged per sample against `nv50_ms_a2c_mask` of the model's alpha) pass;
`gltest taa:forced` and `d3d8test taa` pass in the VM with TaaVariant 3
at each width; the capture pairs of TA5's views at 4x and 8x, replace
against the sharpened alpha at each width, with each run's frame rate,
are in `tmp/taa/ta5b/` for the owner, who picks the default (TD2) and
the width.

**TA6 — Performance and regression (VM).** TQ10's numbers beside
3DMark2001's (section 6), the regression counts of section 6 with the
switch off and on, the games of the list at forced 4x with the switch on
(`tests/games.md`). *Files:* `docs/hw/3d.md` (the cost),
`docs/compat.md`. *Done when:* the numbers are recorded and no game of
the list regresses with the switch off.

**TA7 — Close-out (Linux).** `hal32/design.md` 15 (render states: the
decision), `gl/design.md` 6, `vxd/design.md` (settings), `tab32/README.md`,
`docs/testing.md` (the new arguments, configurations and counts),
`docs/tools.md` or `tools/README.md` (`nvset taa`), `RELEASE-NOTES.md`
and the root `README.md` (the feature), `docs/open-points.md` (the
follow-up deleted, the stale "untried alpha-to-coverage" pointer fixed),
`docs/history.md` (the decisions), `hal32/history.md`, `TaaVariant`
removed or documented, this plan to `docs/history/plans/`. *Done when:*
the facts live in their reference documents and `docs/README.md` no
longer lists the plan.

Sequence: TA0 -> TA1's code -> (card block: TA1) -> TA2 -> TA3 -> (VM
block: TA2 and TA3) -> TA4 -> TA5 -> TA5b -> TA6 -> TA7.

**Exit criteria.** With the default variant: `make test` and `make
hw-test` pass (the new configurations and `msprobe taa` included),
`d3d8test taa`, `d3dtest fsaa` and `gltest taa:forced` pass with 0
failures at 32 and 16 bpp, every count with the switch off is unchanged,
the captures show smoother cutouts in the Serious Sam TFE demo and
3DMark2001's Advanced Pixel Shader test without an artefact the owner
rejects, the owner's choice of variant is recorded, and the cost is
recorded.

## 8. Not planned

- **Transparency supersampling.** The G92 runs the pixel program once a
  pixel and has no per-sample shading. Drawing each alpha-tested draw N
  times with a one-sample mask and a sub-pixel offset would emulate it at
  N times the vertex and pixel work for those draws. Not planned.
- **Colour-keyed cutouts** (DX5-7): the pixel program discards them
  (`hal32/design.md` "Colour keying"), no alpha reaches the coverage.
- **Blended surfaces** (particles, glass): stay blended (TD1).
- **Alpha to coverage without samples** (a screen door at 1x).
- **Alpha to coverage for DX8 applications**: DX8 has no state for it.
- **Per-game profiles**: one switch for every program.

## 9. The owner's decisions (2026-12-01, 2026-12-02)

The four questions this plan asked, answered by the owner on 2026-12-01
and folded into section 3:

1. **Off by default**, switched by a checkbox of its own in the GeForce
   tab and by `nvset taa on|off` (TD8).
2. **2x takes part too**. Whether it stays at 2x is decided after TA1's
   numbers and the 2x captures (TR4).
3. **The owner judges the capture pairs himself**: TA5 shows him keep
   and replace on the Serious Sam TFE demo's palm trees, 3DMark2001 and
   UT2003, and he picks the default variant. TA5 ends with his choice
   recorded (TD2).
4. **The checkbox's label is "Transparency antialiasing"** (TD13, 4.6).

After TA5's capture pairs (`tmp/taa/ta5/`), on 2026-12-02:

5. **Replace is preferred over keep**: alpha to coverage instead of the
   alpha test (TD2).
6. **2x is ruled out**: the 2 x 2 dither of the coverage makes it too
   coarse. Transparency antialiasing acts at 4x and 8x only (TD1, TD6,
   TR4).
7. **The dither inside partly transparent texels is unwanted** (Serious
   Sam's fronds become a see-through stipple, 3DMark2001's reeds
   fainter). The owner agreed to try the sharpened alpha, alpha' =
   sat((alpha - ref) k + 0.5) before the coverage, so that a texel's
   inside stays solid and only a narrow band at the edge covers part of
   the samples (TA5b). `TaaVariant` stays until he has chosen (TD11).

After TA5b's capture pairs (`tmp/taa/ta5b/`: replace against the
sharpened alpha at the widths 4, 8 and the derivatives', 4x and 8x), on
2026-12-02:

8. **The sharpened alpha with its width from the derivatives is the
   default**: "Sharpened by slope looks best to me in all cases." With
   the switch on, an alpha-tested draw the decision takes gets alpha to
   coverage instead of the test, of the alpha the pixel program sharpens
   with k = 1 / max(fwidth(alpha), 1/1024), at 4x and 8x (TD2).
9. **The tab's checkbox chooses between off and the sharpened alpha by
   slope, nothing else** (the owner's confirmation). `TaaVariant` may
   stay only if it costs no maintenance, so keep (1) is removed with its
   code path and its test cases (the host tests, the gl-gpu
   configuration, the models of `d3d8test`, `d3dtest` and `gltest`), and
   with it bit 4 (TR3). The switch keeps 2 (the plain alpha, for
   comparison) and 3 with its width bits (debugging). Absent or any
   other value is the default. It has no control in the tab and is
   documented where the registry switches are (the lead's decision on
   the switch, 2026-12-02, TD11).
