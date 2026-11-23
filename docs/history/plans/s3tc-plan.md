# Plan: S3TC texture compression for OpenGL

The plan for S3TC in nv50-legacy's OpenGL ICD: the four formats of
`GL_EXT_texture_compression_s3tc` through GL 1.3's compressed-texture
API, the names `GL_ARB_texture_compression` and `GL_S3_s3tc` beside it,
and the CPU encoder and decoder the specification's image paths need. It
is written for agents that work **one at a time** on branch `gl-s3tc`
(made from `gl13` at commit abe2649); the lead merges each package after
its tests and a review. The owner decided on 2026-11-23 to take up S3TC
and then multisample pixel formats; the second is
`docs/plans/msaa-plan.md` on branch `gl-msaa`, made from `gl-s3tc` once
this plan is executed. Nothing is merged into `main` or pushed; the
owner reviews later.

Read first: `CLAUDE.md` (rules 1, 2, 4, 5 and the documentation rules),
`docs/history/plans/gl13-plan.md` (the procedure this plan repeats; its
X3 and WP6 laid out what this plan fills in), `gl/README.md`,
`gl/design.md` (sections 5 "Textures", 7, 9, 10, 12), `gl/texcomp.c`,
`gl/tex.c` (the chain, `gl_tex_put_rows`), `gl/teximage.c`,
`pushbuf/g3d_tex.h`, `docs/hw/3d.md` ("Layout and storage types",
"Formats", "Border colour", "Filtering weights"),
`hal32/d3d/texture.c` (the Direct3D HAL's DXT path), `docs/compat.md`
(the programs named in section 1), `docs/testing.md` 2.6, 2.7, 3.2. The
texts judged against are the extension specifications
`ARB_texture_compression`, `EXT_texture_compression_s3tc` and
`S3_s3tc` (the Khronos registry's text files; the lead puts them into
`tmp/gl-s3tc/spec/` once) and GL 1.3's sections 3.8.1, 3.8.2, 3.8.3,
6.1.3, 6.1.4 (`tmp/gl13/spec/glspec13.txt`); the second opinion is Mesa:
`ref/mesa/src/mesa/main/texcompress.c`, `glformats.c` and `teximage.c`'s
compressed checks, `state_tracker/st_format.c` (which format a generic
or S3 name becomes), `src/util/format/texcompress_s3tc_tmp.h`
(libtxc_dxtn's encoder and decoder, MIT) and the nv50 driver's
`nv50_formats.c`.

## Contents

1. Where it stands: the inventory
2. What is built, classification, decisions
3. Foundation (WP0)
4. Design by package
5. Tests
6. Packages, files, order
7. Integration, review, test
8. Measurements on the card
9. Exit criteria
10. Risks and open questions

## 1. Where it stands: the inventory

GL 1.3's compressed-texture API is complete to the letter with an empty
format table (exception X3, `gl/design.md` 12): every entry checks its
target, level, sizes and border, then answers `GL_INVALID_ENUM` for its
format; `GL_NUM_COMPRESSED_TEXTURE_FORMATS` is 0; the six generic
formats store their base formats uncompressed. S3TC was parked in the
first OpenGL plan (D6, `docs/history.md` "Overturned and parked").

| Part | Today | Missing |
| --- | --- | --- |
| Sampling on the card | `G3D_TF_DXT1`, `_DXT3`, `_DXT5` (TIC `DXT1`, `DXT23`, `DXT45`, sources R G B A; `pushbuf/g3d_tex.c`), sampled by the Direct3D HAL, also as cube maps; DXT1's colours are NVIDIA's interpolation (exact formula), DXT3's alpha exact, DXT5's within 2 of the textbook formula (d3dtest, 2026-11-03; `docs/hw/3d.md` "Formats") | an RGB form of DXT1, whose alpha reads one: Mesa's `DXT1_RGB` row (`nv50_formats.c`: the same TIC format, W from `ONE_FLOAT`) as `G3D_TF_DXT1_RGB`; DXT5's alpha exactly (T2); the colour block of DXT3/5 with c0 <= c1 (T3) |
| Layout and copies | `g3d_tex_level` lays out block formats (`bw` 4, a level of 1 or 2 texels is one block); the HAL's 2D engine copies a block as 2 (DXT1) or 4 (DXT3/5) BGRA8 pixels into Mesa's layout, a 32x32 DXT1 chain to 2x2 exact; rows not 64-byte aligned are realigned by the CPU first (`docs/hw/3d.md` "Layout and storage types") | 1x1 levels, sub-rectangles at block offsets and the copy out of a block level, measured (T4, T5) |
| gl/'s storage | six storages of one texel each (`enum gl_th`: RGBA8, RGBX8, L8, A8, I8, LA8); `gl_tex_put_rows` stages texel rows in the vertex ring and copies them raw by the 2D engine | four block storages; a block upload and a block read-back |
| `gl/texcomp.c` | the seven entries and their checks, the generic formats, `gl_tc_formats[]` with no row but laid out for S3TC (GL format, base, `G3D_TF_*`, block, bytes, dimensionalities), `tc_unreached` where a row's work goes | the rows, the image-size check, the raw upload, the read-back, the level queries |
| Decoder, encoder | none in gl/; d3dtest holds a DXT1 model of the card's decode | a decoder (`glGetTexImage` of a compressed level) and an encoder (`glTexImage2D`, `glCopyTexImage2D` and the sub-image calls into an S3TC level, the generic formats, `GL_S3_s3tc`) |
| Names | GL 1.3's compression enums (`gl/glapi.h`); the seven core entries under `GL_VERSION_1_3` in `gl/gen/glext.in` | the four `GL_EXT_texture_compression_s3tc` and four `GL_S3_s3tc` enums; the seven `ARB` entry names |
| `caps.c` | no row; `GL_EXTENSIONS` 482 bytes in a 512-byte buffer (`gl/design.md` 7) | three rows; the bound |
| Lists | the six compressed image commands compiled as `imageSize` bytes, replayed through the entries; `glGetCompressedTexImage` executed at once | nothing: a replayed compressed image defines a level once its format has a row |
| Tests | `core13/compressed` (X3's letter); gl-ref: Mesa 26.0.8's llvmpipe offers `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc` and `GL_S3_s3tc` (eglinfo on the reference host, 2026-11-23); its decoder takes the truncated thirds of the 8-bit expansions and decodes DXT3/5 colour blocks in four-colour mode always (`texcompress_s3tc_tmp.h`) | the `s3tc` group, the codec's host test, a probe |

**The programs** (`docs/compat.md`):

| Program | Asks for | What it does with it |
| --- | --- | --- |
| Unreal Tournament 2003 demo, OpenGL renderer | `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`; `glCompressedTexImage2DARB`, `glCompressedTexSubImage2DARB` | uploads its packages' precompressed DXT textures; without S3TC it warns "OpenGL renderer relies on DXTC/S3TC support for good performance" and uploads them uncompressed |
| Unreal Tournament 436 and Deus Ex 1.112fm, OpenGLDrv | `_GL_ARB_texture_compression`, `_GL_EXT_texture_compression_s3tc`; the `ARB` and the unsuffixed compressed names; `UseS3TC` | precompressed textures where a package has them (Unreal Tournament's second CD); the standard packages are paletted |
| Return to Castle Wolfenstein 1.0 | `GL_EXT_texture_compression_s3tc` only | `r_ext_compressed_textures` (the installed config 0, the 1.41 source's default 1); the driver compresses (to be confirmed in WP0's reading) |
| Quake III Arena 1.11 and 1.32, Elite Force | `GL_S3_s3tc` | with `r_ext_compressed_textures` the internal format `GL_RGB4_S3TC` for images without alpha: the driver compresses (to be confirmed in WP0's reading) |
| Medal of Honor: Allied Assault demo | `GL_ARB_texture_compression` ("not found"); names `glCompressedTexImage2DARB` | read in WP0 |
| Serious Sam TFE and TSE demos | names `GL_ARB_texture_compression`, does not ask | read in WP0 |

## 2. What is built, classification, decisions

**The formats** (rows of `gl_tc_formats[]`):

| GL value | Base | Storage | Block | In `GL_COMPRESSED_TEXTURE_FORMATS` | Also reached by |
| --- | --- | --- | --- | --- | --- |
| `GL_COMPRESSED_RGB_S3TC_DXT1_EXT` 0x83F0 | RGB | `G3D_TF_DXT1_RGB` (new) | 4x4, 8 bytes | yes | the generic `GL_COMPRESSED_RGB`; `GL_RGB_S3TC`, `GL_RGB4_S3TC` |
| `GL_COMPRESSED_RGBA_S3TC_DXT1_EXT` 0x83F1 | RGBA | `G3D_TF_DXT1` | 4x4, 8 bytes | no: one bit of alpha is not "suitable for general-purpose usage" (Mesa's reading, `texcompress.c`) | - |
| `GL_COMPRESSED_RGBA_S3TC_DXT3_EXT` 0x83F2 | RGBA | `G3D_TF_DXT3` | 4x4, 16 bytes | yes | `GL_RGBA_S3TC`, `GL_RGBA4_S3TC` |
| `GL_COMPRESSED_RGBA_S3TC_DXT5_EXT` 0x83F3 | RGBA | `G3D_TF_DXT5` | 4x4, 16 bytes | yes | the generic `GL_COMPRESSED_RGBA` |

Each format is taken by `glTexImage2D`, `glCopyTexImage2D` and
`glCompressedTexImage2D` on `GL_TEXTURE_2D`, the six cube-map faces and
the 2D and cube-map proxies, and by the three sub-image calls on such a
level. `GL_NUM_COMPRESSED_TEXTURE_FORMATS` becomes 3.

**The rows** (`caps.c`), each landing on its own by rule 1:
`GL_ARB_texture_compression` (the seven `ARB` entry names; its enums
are GL 1.3's values, in force by version), `GL_EXT_texture_compression_s3tc`
(the four formats) and `GL_S3_s3tc` (its four names). `GL_EXTENSIONS`
grows to 509, 541 and 552 bytes.

**Decisions, taken here for the owner's review:**

| # | Decision | Why |
| --- | --- | --- |
| D1 | **An encoder in gl/** (`gl/dxtc.c`, own code after libtxc_dxtn's and the range fit's methods, tuned to the card's decoder). `glTexImage2D`, `glCopyTexImage2D` and `glTexSubImage2D`/`glCopyTexSubImage2D` into an S3TC format compress the image | storing the image uncompressed while answering the S3TC format is not GL: `GL_TEXTURE_COMPRESSED` and `glGetCompressedTexImage` would disagree with what is sampled. 3.8.1 does let the GL store it as its base format, uncompressed, and answer the base format ("can not support images compressed in the chosen internal format for any reason"): that is the fallback (T6). The encoder is the default because a program that names an S3TC format expects a compressed texture (its memory, `GL_TEXTURE_COMPRESSED`, `glGetCompressedTexImage` to keep the driver's blocks), the drivers of the time compressed, and `GL_S3_s3tc` has no other use; Mesa ships an encoder for the same reasons |
| D2 | **The generic formats compress** while the EXT row is in force: `GL_COMPRESSED_RGB` becomes `GL_COMPRESSED_RGB_S3TC_DXT1_EXT`, `GL_COMPRESSED_RGBA` becomes `GL_COMPRESSED_RGBA_S3TC_DXT5_EXT` (Mesa's `st_format.c`); `GL_COMPRESSED_ALPHA`, `_LUMINANCE`, `_LUMINANCE_ALPHA`, `_INTENSITY` keep their base formats uncompressed | 3.8.1 lets the GL choose a specific format of the same base format, or none; a program that asks for compression gets it, as on the drivers of the time. No S3TC format has the base formats of the other four. Before the row, X3's behaviour stays |
| D3 | **`GL_S3_s3tc` is offered**: `GL_RGB_S3TC` and `GL_RGB4_S3TC` store RGB DXT1, `GL_RGBA_S3TC` and `GL_RGBA4_S3TC` DXT3 (Mesa's mapping); taken by the image commands as internal formats and, as in Mesa, by `glCompressedTexImage2D`/`SubImage2D`; not listed in `GL_COMPRESSED_TEXTURE_FORMATS`; `GL_TEXTURE_INTERNAL_FORMAT` answers the value given | the Quake III engine's earlier games (Quake III 1.11 and 1.32, Elite Force) look for this name only; it is a table alias over the EXT rows |
| D4 | **The extension string's bound becomes 1024 bytes** (1023 characters and the terminator): `ext_string[1024]`, `test_gl_table` and `basic/errors` check below 1024 | the three names make it 552 bytes, 571 with `GL_ARB_multisample`. The Quake III-engine sources copy the string into 1024-byte buffers (`MAX_STRING_CHARS`, "Unverified for the retail binaries": section 5 checks it on each of them); Quake 2 and GLQuake keep the pointer, the Unreal engines a string object. New names are appended, so a game that cuts the string loses only them |
| D5 | `GL_TEXTURE_COMPRESSION_HINT` is kept and not followed: one encoder | the hint's own meaning; gl/ follows no hint |
| D6 | **`glGetTexImage` of an S3TC level decodes by the card's rule** (`docs/hw/3d.md` "Formats"), not by the appendix's arithmetic | what the program reads back is what the card samples |
| D7 | 1D, 3D and bordered images with an S3TC internal format through `glTexImage*`/`glCopyTexImage*` are stored as their base format, uncompressed (`GL_TEXTURE_COMPRESSED` false, the internal format the base format); `glCompressedTexImage1D`/`3D` with an S3TC format are `GL_INVALID_ENUM` (their sub-image calls as the extension's Errors section says), `glCompressedTexImage2D` with a border `GL_INVALID_OPERATION` | 3.8.1 ("can not support images compressed in the chosen internal format for any reason (e.g., ... 3D textures or borders)"); the extension's Errors section |
| D8 | **Not offered**: DXT2 and DXT4 (the extension's issue: premultiplied alpha), sRGB S3TC (GL 2.1's `GL_EXT_texture_sRGB`), 3D S3TC (`GL_NV_texture_compression_vtc`), FXT1, LATC/RGTC/3Dc, `GL_SGIS_generate_mipmap` | no target program asks; FXT1 is already listed as not offered (`docs/roadmap.md` item 2) |

**Deviations and known limits** (into `gl/design.md` 12 when built):

| # | What | Behaviour |
| --- | --- | --- |
| C1 | The decode is the card's | DXT1's interpolated colours are NVIDIA's (white/black thirds give green 0xaf/0x50, the appendix's arithmetic 0xaa/0x55), DXT5's alpha by T2's finding; `glGetTexImage` returns the same (D6). The appendix's arithmetic is the reference of the gl-ref model. As the 16-bit formats' bit replication, a known limit of the hardware |
| C2 | The encoder is lossy | within the bounds section 5's tests state; the specifications allow it ("the GL's compression may be lossy"). Not a deviation, documented |
| C3 | Only if T1 fails: `GL_COMPRESSED_RGB_S3TC_DXT1_EXT`'s three-colour black | section 8's fallback |

X3 ends when the EXT row is reported: `gl/design.md` 12's X3 entry is
replaced by these facts; X3 itself stays in the archived GL 1.3 plan.

## 3. Foundation (WP0, the first agent)

One commit series on `gl-s3tc` that changes no behaviour at what is
reported (`make test`, `make gl-ref-check`, `make win98`, `make
gen-stale` unchanged; one `gl-gpu` and one `gltest` run).

1. **Reading** (`tmp/gl-s3tc/wp0/READING.md`, for WPD and section 5):
   `tools/linux/glstrings.py` over the installed renderers for
   `S3_s3tc`, `texture_compression`, `COMPRESSED`, the compressed entry
   names and their cvars; where a source is on the host (the Quake III
   1.32 and Wolfenstein 1.41 sources the earlier readings used), the
   internal formats `tr_image.c` passes with which extension and the
   cvars' defaults; Medal of Honor, Jedi Knight II, Soldier of Fortune
   II, Alice and the Serious Engine by their strings. It decides which
   program section 5 watches first.
2. **Enums** (`gl/glapi.h`): the four EXT and four S3 names (`make
   gen-check` against Mesa's `glext.h`).
3. **Entries** (`gl/gen/glext.in`, `tools/gen/gldispatch.py`): the seven
   `ARB` names (`CompressedTexImage3DARB` ... `GetCompressedTexImageARB`)
   under `GL_ARB_texture_compression`, derived from the core functions by
   a `derive_ext` rule (an `ARB` name of a core compressed entry), so they
   compile into lists as the core ones; `make gen-check` checks the
   signatures.
4. **Storages** (`gl/gl_int.h`, `gl/tex.c`): `GL_TH_DXT1_RGB`,
   `GL_TH_DXT1`, `GL_TH_DXT3`, `GL_TH_DXT5` after `GL_TH_LA8` in `enum
   gl_th`, `gl_tex_fmt` answering them, `gl_th_block(th)` (1 or 4) and the
   bytes of a block. `pushbuf/g3d_tex.[ch]`: `G3D_TF_DXT1_RGB` (16;
   `G3D_TF_COUNT` 17) from Mesa's `DXT1_RGB` row (TIC `DXT1`, sources
   R G B `ONE_FLOAT`), its row in `pushbuf/tests/test_g3d_tex.c`; the
   HAL's use of the table is unchanged (`make win98`, the HAL's tests).
5. **Gates** (`gl/gl_int.h`): `gl_has_s3tc()` (the EXT row),
   `gl_has_s3names()` (the S3 row), `gl_has_tc_arb()` (the ARB row: only
   the `ARB` entries depend on it).
6. **Rows and bound** (`gl/caps.c`): `pending[]` gets
   `{ "GL_ARB_texture_compression", "s3tc/arb-names" }`,
   `{ "GL_EXT_texture_compression_s3tc", "s3tc/formats" }`,
   `{ "GL_S3_s3tc", "s3tc/s3-names" }`; `ext_string[1024]`;
   `test_gl_table` and `basic/errors` take the 1024 bound (D4). The
   `GL_NUM_COMPRESSED_TEXTURE_FORMATS` answer stays 0 until WP2.
7. **Scenes and harnesses**: `gls_scenes_s3tc` (empty) in
   `gl/tests/scenes_s3tc.c`, in `gls_run`'s order after `tex13` (a scene whose row is not in
   force prints "not offered" and judges nothing, as a later version's
   does); `struct gls_gl` gets the seven `ARB` entries (NULL when the GL has
   none); `gls.dxt_card` says which decode the models take (1 in gl-gpu
   and gltest: the card's; 0 in gl-ref: the appendix's arithmetic with a
   tolerance of 1, Mesa's truncation).
8. **A reference decoder for the tests** (`gl/tests/dxtref.[ch]`),
   written from `docs/hw/3d.md` "Formats" and the extension's appendix,
   independently of `gl/dxtc.c`: both decodes, for `test_gl_dxtc`, the
   fake and the scenes' models.

## 4. Design by package

Common rules as in the GL 1.3 plan: portable C99 as gl/ is (GCC 32/64-bit
and MinGW; no C runtime beyond `memcpy`/`memset`/`memcmp`, `gl_alloc`,
`util.c`'s maths, `gl_log`); `pushbuf/` keeps compiling for the HAL
(`make win98`, the HAL's tests). Every 2D-engine sequence follows the
HAL's measured DXT path or Mesa's nv50 driver (rule 5); what the card
shows goes into `docs/hw/3d.md` with the date (through the docs agent).

### WP1 The codec: `gl/dxtc.[ch]`, `gl/tests/test_gl_dxtc.c`, `tools/gen/dxtc_check.c` (Opus, effort higher; review Opus, effort higher)

- **Interface.** `gl_dxt_decode(th, block, rgba)`: one block into 16
  RGBA bytes, row-major; `gl_dxt_encode(th, rgba, block)`: 16 RGBA
  texels into one block; `gl_dxt_encode_row(th, rows, stride, w, h,
  blocks)` and `gl_dxt_decode_row`: up to four rows of `w` texels into a
  row of blocks and back, a partial block (a level of 1 or 2 texels, or
  the last column or row of blocks) filled by repeating the level's own
  edge texels.
- **The decoder is the card's** (D6): DXT1 by `docs/hw/3d.md`
  "Formats" (red and blue from the 5-bit values, `(2a + b) * 22 / 8` with
  four colours and `(a + b) * 33 / 8` with three; green from the 8-bit
  expansions by the `d` formula; C integer division), three-colour mode
  when c0 <= c1 with index 3 black, alpha 0 for RGBA DXT1 and 1 for RGB
  DXT1 (T1); DXT3's alpha `a * 17`; DXT5's alpha by T2 (until then the
  formula of `docs/hw/3d.md`); DXT3/5's colour block by T3.
- **The encoder**, per block:
  1. one colour in all 16 texels: the endpoint pair and index with the
     least error under the card's decoder, from per-channel tables of
     the best (c0, c1, index) for each 8-bit value (5-bit and 6-bit
     channels; computed once a process, a few hundred thousand trials);
  2. otherwise the principal axis of the colours (covariance, a few
     power iterations in floats), the extremes along it rounded to 565,
     each texel's index the nearest of the four colours the card decodes
     from them, then up to two least-squares refits of the endpoints from
     the indices, each kept only when the block's error falls; c0 > c1
     (swapped with the indices remapped);
  3. DXT1: in RGBA DXT1 a texel with alpha below 128 forces three-colour
     mode with index 3 (transparent, colour 0); in RGB DXT1 three-colour
     mode with index 3 for black is taken when its error is lower;
  4. DXT3: each alpha as the 4-bit value nearest after the decoder's
     `* 17`;
  5. DXT5: endpoints the block's least and greatest alpha in eight-value
     mode, and six-value mode (with 0 and 255) when the block holds 0 or
     255 and its error is lower; indices by the nearest decoded alpha;
  6. DXT3/5 colour blocks always with c0 > c1, or c0 == c1 with every
     index 0, so T3's answer never matters for blocks gl/ writes.
- **Host test** (`test_gl_dxtc`, against `gl/tests/dxtref.c`): the
  decoder on every case of `docs/hw/3d.md` and the appendix (four- and
  three-colour blocks, DXT3 alpha, DXT5 in both modes) and 10^5 random
  blocks; the encoder: every solid colour whose channels are exact 5/6/5
  values exact; every solid colour of one varying channel no worse than
  an exhaustive search over endpoint pairs (a test-side brute force);
  blocks of two exact 565 colours exact; RGBA DXT1's alpha threshold
  exact; DXT3's alpha to the 4-bit step; DXT5's alpha error at most
  (max - min) / 14 + 1; gradients and random blocks within a stated mean
  squared error; partial blocks (1x1, 2x2, 4x2, 2x4) take only the
  level's texels; encoding a decoded block again keeps it. Encoder speed
  printed as info (T6).
- **`make dxtc-check`** (needs `ref/`, like `ddi-check`; a build never
  needs it, rule 4): `tools/gen/dxtc_check.c` compiles Mesa's
  `texcompress_s3tc_tmp.h` beside `gl/dxtc.c` and encodes a corpus
  (gradients, noise, the scenes' textures, text) with both; ours must not
  exceed 1.1 times libtxc_dxtn's mean squared error in any format, both
  judged by the card's decoder.

### WP2 Storage and the raw path: `gl/texcomp.c`, `gl/tex.c`, `gl/tex_int.h`, `gl/teximage.c`, `gl/tests/fake.[ch]`, `scenes_s3tc.c` (the raw scenes), `test_gl_teximage.c`, `test_gl_tex.c`, the probe `gl-gpu gdxt` (Opus, effort higher; review Opus, effort higher)

- **The table** (`texcomp.c`): a row is {GL value, base, storage, block
  4x4, bytes, dimensionalities 2D, general-purpose flag, the row that
  must be in force (EXT or S3)}; `tc_find` answers only the rows in force
  (`gl_has_s3tc`, `gl_has_s3names`); `GL_NUM_COMPRESSED_TEXTURE_FORMATS`
  and `GL_COMPRESSED_TEXTURE_FORMATS` count the general-purpose rows in
  force (3); `tc_unreached` goes.
- **Chains**: level 0 in an S3TC storage allocates the chain in
  `g3d_tex`'s layout with the DXT format's blocks (`bw` 4), kind 0x70 as
  the HAL (Mesa's `nv50_mt_choose_storage_type` puts DXT there); a level
  of 1 or 2 texels takes one block; completeness keeps its rule (one
  storage on every level).
- **Block upload** (`gl_tex_put_blocks(t, face, level, bx, by, nbx, nby,
  row, ctx)`, beside `gl_tex_put_rows`): rows of blocks into the vertex
  ring at a 64-byte pitch (gl/ writes the ring itself, so the HAL's CPU
  realignment is not needed), the 2D engine's raw copy of RAW32 pixels
  (2 a DXT1 block, 4 a DXT3/5 block) into the level described as (bx *
  bytes / 4) x by pixels of its tile mode; `GRAPH_SERIALIZE` before and
  the texture flush after, as `put_rows`.
- **Block read-back**: the level's blocks copied raw by the 2D engine
  into the staging buffer in bands, as `glGetTexImage`'s raw path with
  the block pixels' format (T5; M2MF as the fallback).
- **`glCompressedTexImage2D`** (3.8.3 and the extension): targets
  `GL_TEXTURE_2D`, the six faces, `GL_PROXY_TEXTURE_2D`,
  `GL_PROXY_TEXTURE_CUBE_MAP`; level and sizes as `glTexImage2D` (powers
  of two up to `GL_TEX_MAX`, faces square); border 0 (else
  `GL_INVALID_OPERATION`); `imageSize` = ceil(w / 4) x ceil(h / 4) x
  bytes (else `GL_INVALID_VALUE`); the pixel store does not apply; the
  level defined with the format given and its blocks uploaded (`data`
  NULL: contents undefined); a proxy records or zeroes the level.
- **`glCompressedTexSubImage2D`**: the level defined with that format
  (else `GL_INVALID_OPERATION`); `xoffset` and `yoffset` multiples of 4,
  `width` a multiple of 4 or `xoffset + width` the level's width, `height`
  likewise (the extension's rule, `GL_INVALID_OPERATION`); `imageSize`
  the rectangle's blocks; the blocks replaced at (xoffset / 4, yoffset /
  4).
- **1D and 3D** compressed calls with an S3TC format: as the extension's
  Errors section says (D7); `tc_check`'s dimensionality rule follows it.
- **`glGetCompressedTexImage`**: a compressed level's blocks, tightly
  packed (6.1.4: no pack state); an uncompressed level
  `GL_INVALID_OPERATION` as today.
- **Level parameters** (6.1.3): `GL_TEXTURE_COMPRESSED` true,
  `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` the level's bytes
  (`GL_INVALID_OPERATION` on proxies and uncompressed levels as today),
  `GL_TEXTURE_INTERNAL_FORMAT` as given, the component sizes as Mesa's
  format table gives them for the DXT formats (read and written down by
  this package), width and height in texels.
- **`glGetTexImage` of an S3TC level**: the blocks read back, decoded by
  `dxtc.c` (D6), made RGBA by the base format (RGB: alpha 1, table 6.1)
  and packed under the pack state.
- **`glTexImage2D` with an S3TC internal format and no pixels**: the
  level allocated and defined (WP3 adds images with data).
- **Sampling**: the TIC from the storage's format; the TSC as for any 2D
  texture or cube map, the border colour by the base format
  (`border_hw`: RGB (R, G, B, 1), RGBA; T7); anisotropy, LOD bias and
  `GlClampSpec` unchanged.
- **Lists**: unchanged; a compiled `glCompressedTexImage2D` now defines a
  level when it runs; a proxy target is executed at once (5.4).
- **The fake** (`gl/tests/fake.c`): the RAW32 copy into and out of a
  block level's tiles; `fake_draw` samples the DXT storages through
  `dxtref.c` (the card's decode) at the nearest texel or with
  `docs/hw/3d.md`'s bilinear weights. `test_gl_tex` compares the block
  layout of `g3d_tex.c` with the fake's.
- **The probe** (`gl-gpu gdxt`, kept as a test and run first without
  arguments after `g3d3d`): for each of the four storages, chains 1x1 to
  256x256 and 64x4, 4x64, every level filled with random blocks and with
  T1-T3's special blocks through `gl_tex_put_blocks`, read back raw by
  the 2D engine and by M2MF and compared byte for byte, sampled at each
  texel's centre through a nearest sampler by a program pair
  (`IR_TEX_2D`), each texel compared exactly with `dxtc.c`'s decoder.
  Measurements T1-T5.

### WP3 Images into S3TC formats: `gl/texcomp.c`, `gl/tex.c`, `gl/teximage.c`, `scenes_s3tc.c` (the encoding scenes), `test_gl_teximage.c` (Opus; review Opus, effort higher)

- **`glTexImage2D`** (2D, faces, proxies) with an S3TC internal format
  (an EXT value; an S3 value while `GL_S3_s3tc` is in force; a generic
  RGB or RGBA while the EXT row is, D2): the image unpacked through the
  pixel core (the whole unpack state and the transfer operations, as for
  any internal format) into RGBA bytes four rows at a time, encoded a row
  of blocks at a time, uploaded by `gl_tex_put_blocks`.
- **`glTexSubImage2D`** into an S3TC level: the block rule
  (`GL_INVALID_OPERATION`, the extension's amendment of 3.8.2), the
  rectangle encoded and its blocks replaced; whole blocks only, so no
  read-modify-write.
- **`glCopyTexImage2D`** with an S3TC internal format and
  **`glCopyTexSubImage2D`** into an S3TC level (block rule): the read-back
  path (after the forced-FSAA resolve; never the blit path), the rows
  encoded and uploaded.
- **D7's replacements**: `glTexImage1D`, `glTexImage3D`,
  `glCopyTexImage1D` and a border of 1 with an S3TC internal format store
  the base format uncompressed (`gl_tc_internal` takes the
  dimensionality and the border), `GL_TEXTURE_INTERNAL_FORMAT` the base
  format, `GL_TEXTURE_COMPRESSED` false.
- **Generic formats** (D2): `gl_tc_internal` names the specific format
  each generic RGB or RGBA format becomes (a field of the generic table,
  not the format table's order), `GL_TEXTURE_INTERNAL_FORMAT` answers it,
  `GL_TEXTURE_COMPRESSED` true, `glGetCompressedTexImage` works on it.
- **`GL_S3_s3tc`** (D3): the four names as aliases of the RGB DXT1 and
  DXT3 rows; `GL_TEXTURE_INTERNAL_FORMAT` as given.
- **Statistics**: the texels encoded and the time spent, in the
  context's statistics (the counters its last log lines give,
  `test_gl_stat`); with `GlLog` the first large texture's encoding time
  a context.

### WPD Documents (one agent, at the end)

As in the GL 1.3 plan: `gl/README.md` (S3TC in "What it implements",
the three rows, `dxtc.c` and `texcomp.c` in the file table, the scene
counts), `gl/design.md` (5: the block storages, uploads, read-back,
encoder and decoder; 7: the `ARB` names, the 1024-byte bound; 9: the
rows; 10: the `s3tc` group and `gdxt`; 12: X3 replaced, C1),
`pushbuf/README.md` (`G3D_TF_DXT1_RGB`), `docs/hw/3d.md` (T1-T7),
`docs/testing.md` (2.6 `gdxt` and `s3tc`, 2.7, 3.2), `docs/compat.md`
(WP0's reading, section 5's runs, the extension string printed whole),
`docs/history.md` (timeline; the decision log: the owner's decision of
2026-11-23 and D1-D8 taken without the owner; the "Overturned and
parked" entry "S3TC for OpenGL" brought up to date), `docs/open-points.md`
(the owner's item: the S3TC question closed), `docs/roadmap.md` item 2.
No package edits documents; each hands its facts over in its merge
request text, which the lead keeps in `tmp/gl-s3tc/<wp>/HANDOVER.md`.
When the plan is executed it moves unchanged to `docs/history/plans/`.

## 5. Tests

Each scene draws through the GL API, reads back and judges against a
model (`gl/design.md` 10); it passes gl-ref (Mesa offers the three
names) before the card, or prints a reasoned `known`. The rows wait in
`pending[]` until their scenes pass on the card and in the guest.

| Package | Scenes (`gl/tests/scenes_s3tc.c`, group `s3tc`) | Host test | Rows |
| --- | --- | --- | --- |
| WP1 | none | `test_gl_dxtc` (section 4); `make dxtc-check` with `ref/` | none |
| WP2 | `formats` (each format from hand-made blocks: four- and three-colour, solid, alpha steps; point-sampled 1:1, judged by the decode model), `rgb-rgba` (index 3 of a three-colour block: opaque black in RGB DXT1, transparent in RGBA DXT1, judged by blending), `levels` (chains 64x64 to 1x1, each level its colour, the level chosen by size), `nonsquare` (64x16, 4x64), `subimage` (`glCompressedTexSubImage2D` at block offsets, the 2x2 level's whole-width case, the errors), `getcompressed` (the bytes given come back; `GL_TEXTURE_COMPRESSED_IMAGE_SIZE`; a round trip into a second texture samples the same), `getteximage` (the decoded level under the pack state), `texlevel`, `cube` (a DXT image on each face, a direction to each; completeness), `proxy`, `errors` (1D and 3D, border, `imageSize`, misaligned sub-images, a mismatched format), `filter` (linear and mipmapped across block edges with the card's weights), `border` (`GL_CLAMP_TO_BORDER` and `GlClampSpec` on DXT textures), `list` (compressed images in a list), `mixed` (a DXT level 0 and an RGBA level 1: incomplete), `big` (a 4096x4096 DXT1 texture, corners and middle sampled), `arb-names` (the seven `ARB` entries do what the core ones do) | `test_gl_teximage` (the commands over the fake, every error), `test_gl_tex` (the block layout against the fake's), `test_gl_list` (the savers' round trips), `test_gl_get` (`GL_NUM_COMPRESSED_TEXTURE_FORMATS` 3 and the list) | `GL_ARB_texture_compression` |
| WP3 | `encode` (`glTexImage2D` into each format from RGBA, RGB, L, LA, BGRA client images and unsigned-byte and packed types: solid and two-colour blocks exact, gradients within the bound of WP1's test, RGBA DXT1's alpha threshold, DXT3/DXT5 alpha steps), `encode-sub` (`glTexSubImage2D` into a DXT level, the block rule's errors), `copytex` (`glCopyTexImage2D` and `glCopyTexSubImage2D` into DXT formats, at 32 and 16 bpp, under forced FSAA in gl-gpu's fsaa run), `generic` (`GL_COMPRESSED_RGB`/`RGBA` now compressed, the four others not; `GL_COMPRESSED_TEXTURE_FORMATS`), `s3-names` (the four S3 names by `glTexImage2D` and `glCompressedTexImage2D`, the internal format answered), `replaced` (1D, 3D and bordered images uncompressed, D7) | `test_gl_teximage` (the encode paths over the fake), `test_gl_stat` (the counters) | `GL_EXT_texture_compression_s3tc`, `GL_S3_s3tc` |

**gl-ref**: the models take the appendix's arithmetic with a tolerance
of 1 (Mesa's truncation, `gls.dxt_card` 0); encoded images are judged by
bounds, not bytes (Mesa's encoder is libtxc_dxtn), so both
implementations pass the same checks.

**gltest** runs the `s3tc` group in the guest; `getproc` adds the
`ARB` compressed names, given while `GL_ARB_texture_compression` is
named in `GL_EXTENSIONS`; an info case prints the encoder's speed (T6).

**Applications** (the VM only; a pass is the expected picture through
`capshot.py`, a log without `not implemented`, `FAULT` or a new GL error
line, the same "...using"/"not found" lines as before except for the
new names). On the build that carries the rows, after the rows' card
and guest runs:

| Program | Run | Looks at |
| --- | --- | --- |
| UT2003 demo, OpenGL | the fly-by Antalus, runs back to back with a build without the rows (`docs/compat.md`: host load moves scores) | the warning gone; "Device supports" names both; `glCompressedTexImage2DARB` asked (`GlLog` = 1); the frame rate (recorded either way); the picture against the Direct3D renderer's |
| Unreal Tournament 436 and Deus Ex 1.112fm, OpenGLDrv | `UseS3TC=True` in a copy of the ini; `DM-Turbine` and Liberty Island; S3TC packages if installed | "Device supports", the compressed entries asked, no "Missing function", the picture |
| Wolfenstein 1.0 | `+set r_ext_compressed_textures 1` (the installed config untouched), `spmap escape1`; then 0 | "...using GL_EXT_texture_compression_s3tc", "compressed textures: enabled", the picture, the load time (T6) |
| Quake III 1.32 and 1.11 | `+set r_ext_compressed_textures 1`, `demo four` timedemo; then 0 | "...using GL_S3_s3tc", the frame rate, the picture, the load time |
| Medal of Honor demo | `+map m3l3` | the texture-compression line (found), what it passes (`GlLog` = 1), the picture |
| Elite Force, Jedi Knight II, Soldier of Fortune II, Alice, the Serious Sam demos | as in the GL 1.3 runs | the compression lines; a game whose default now compresses: the picture and the load time |
| Every program of the GL 1.3 regression set, NeHe lessons 1-48 | as `docs/history/plans/gl13-plan.md` section 5 | no regression; each Quake III-engine game prints `GL_EXTENSIONS` whole (`gfxinfo` or its log): D4's check |

## 6. Packages, files, order

Run **sequentially**, in this order; each is one agent in its own
worktree and branch off `gl-s3tc`, merged by the lead after section 7's
steps. Sizes are new and changed lines with tests: S below 500, M 500
to 1200, L above. Opus implements every package; "higher" is the
agent's reasoning effort one step above the default.

| # | WP | Owns | Size | Implements | Reviews |
| --- | --- | --- | --- | --- | --- |
| 1 | WP0 foundation and reading | section 3; afterwards the lead owns `gl_int.h`, `glapi.h`, `gl/gen/*`, `gldispatch.py`, `caps.c`, Makefiles, `scenes.c`, `scenes_int.h`, `scenes.h` | S (mechanical) | Opus | lead |
| 2 | WP1 the codec | `gl/dxtc.[ch]`, `gl/tests/test_gl_dxtc.c`, `tools/gen/dxtc_check.c` | M | Opus, higher | Opus, higher |
| 3 | WP2 storage, raw path, probe | `gl/texcomp.c`, `gl/tex.c`, `gl/tex_int.h`, `gl/teximage.c`, `gl/tests/fake.[ch]`, `scenes_s3tc.c`, `test_gl_teximage.c`, `test_gl_tex.c`, the probe in `tools/linux/gl-gpu` | L | Opus, higher | Opus, higher |
| 4 | WP3 images into S3TC | `gl/texcomp.c`, `gl/tex.c`, `gl/teximage.c`, `scenes_s3tc.c`, `test_gl_teximage.c` | M | Opus | Opus, higher |
| 5 | VS | the rows and the application runs (section 7, 9) | - | lead | - |
| 6 | WPD | every `*.md`; the plan moves to `docs/history/plans/` | M | Opus | lead |

Higher effort goes where a wrong reading costs a card session or hides
behind passing tests: the encoder's choices against the card's decoder
(WP1) and the block layout and copies (WP2); the reviews of WP1-WP3 read
the code against the extension texts. If WP2's agent is stuck on the
card (a texel the fake does not predict), the lead stops and gives that
defect to a fresh agent with the probe's output, rather than letting the
same agent iterate on card sessions.

A package that needs a change in a file it does not own asks the lead,
who commits it on `gl-s3tc` first, or lets the package make the hunk and
names it in the handover.

## 7. Integration, review, test

1. Worktree and branch: `git worktree add ../nvlegacy-wt/<wp> -b
   gl-s3tc-<wp> gl-s3tc`; small commits `gl-s3tc: <wp>: ...`. Tools and
   output under the main checkout's gitignored `tmp/gl-s3tc/<wp>/`, never
   `/tmp`.
2. Before asking for the merge, in the worktree: `make test`, `make
   gen-stale`, `make gen-check`, `make gl-ref-check`, `make win98`,
   `make dxtc-check` from WP1 on, and its groups on the card: `flock
   tmp/card.lock build/gl-gpu <groups>` (the VM
   off; nothing but capd reads the capture device).
3. Review by an agent that did not write the package, against the
   specification texts with section numbers in its findings; the
   findings go back to the package's agent (resumed), not to a third.
4. The lead merges (`git merge --no-ff gl-s3tc-<wp>`), then in the main
   checkout: `make test`, `make win98`, the whole `gl-gpu` under the lock
   (every group and configuration, 0 failures), then the VM
   (`tools/vm/cycle.sh`, `tools/vm/glrun.sh gltest`) with the package's
   groups, then `gltest` whole. A merge that is red is reverted.
5. **Rows** (VS): a build that carries a row, prepared apart; on it the
   whole `gl-gpu`, the whole `gltest` at 32 and 16 bpp, `make hw-test`,
   `tools/vm/gates.sh`, then section 5's applications. Only then the
   commit of `caps.c` alone that moves the row into `exts[]`, one row a
   commit (rule 1).
6. At the end: WPD, a summary for the owner in `tmp/gl-s3tc/REPORT.md`
   (what was built, the decisions taken without the owner, the
   measurements, the application results). Nothing is pushed; `gl-s3tc`
   waits for the owner like `gl11` and `gl13`, and `gl-msaa` is made
   from it.

## 8. Measurements on the card

Each is the probe `gdxt` or a scene, recorded in `docs/hw/3d.md`:

| # | Question | If the answer is no |
| --- | --- | --- |
| T1 | `G3D_TF_DXT1_RGB` (TIC `DXT1` with W from `ONE_FLOAT`): index 3 of a three-colour block samples (0, 0, 0, 1), and RGBA DXT1's (0, 0, 0, 0) | the swizzle does not reach the decoded alpha: RGB DXT1 is stored as DXT1, the encoder never writes three-colour blocks for it, and `glCompressedTexImage2D`'s RGB DXT1 data has its three-colour blocks with index 3 re-encoded in four-colour mode on the CPU before the upload (deviation C3, logged once a context) |
| T2 | DXT5's interpolated alpha exactly, in both modes (index 6 and 7 of six-value mode 0 and 255), and DXT3's 4-bit expansion | the decoder keeps the formula of `docs/hw/3d.md` and the models a tolerance of 2 on DXT5 alpha (`glGetTexImage` may then differ from what is sampled by that much: C1) |
| T3 | a DXT3/DXT5 colour block with c0 <= c1: four-colour (Direct3D's rule, Mesa's decoder) or three-colour | the decoder follows the card either way; only data given by `glCompressedTexImage2D` meets the case (the encoder never writes it) |
| T4 | levels of 2x2 and 1x1 texels and the last column or row of blocks sample the block's top-left texels; non-square chains (64x4 to 1x1) | a defect to fix, not a tolerance: the layout follows Mesa's for block formats |
| T5 | the 2D engine's RAW32 copies into and out of DXT levels at every tile mode, sub-rectangles at block offsets, byte-identical through M2MF | uploads and read-backs through M2MF (Mesa's `nv50_m2mf_transfer_rect`), as for the depth buffer |
| T6 | the encoder's speed in the VM (blocks a second) and a game's load time with compression on and off (Wolfenstein, Quake III) | if a load more than doubles: the refits drop to one, measured again; if it still does, 3.8.1's uncompressed replacement (D1's fallback) for images given uncompressed, and the owner decides between the two |
| T7 | the TSC's border colour on DXT textures (alpha 1 on RGB DXT1 under `GL_CLAMP_TO_BORDER`), linear filtering across block edges and at the mip levels' ends, anisotropy on DXT textures | `border_hw` follows what the card does, as for the one-byte storages (`docs/hw/3d.md` "Border colour") |

## 9. Exit criteria

**`GL_ARB_texture_compression` may be reported when:** WP0-WP2 are
merged; `make test` and `make gl-ref-check` pass with the WP2 scenes;
the whole `gl-gpu` run passes in every configuration (the three buffer
configurations, forced FSAA 2x/4x/8x, `GlClampSpec`, forced
anisotropy), 0 failures, `gdxt` among it, T1-T5 recorded; `gltest`
whole passes at 32 and 16 bpp on a build that carries the row,
`getproc` among it; `make hw-test` and `tools/vm/gates.sh` pass there.

**`GL_EXT_texture_compression_s3tc` may be reported when**, in addition:
WP3 is merged and no path of `texcomp.c` is unreached;
`make dxtc-check` meets WP1's bound; the WP3 scenes pass on the card, in
gl-ref and in the guest; T6 and T7 recorded; section 5's application
runs show no regression and the expected lines in UT2003 (no warning)
and Wolfenstein (compression enabled when asked); every Quake
III-engine game prints the longer string whole (D4).

**`GL_S3_s3tc` may be reported when**, in addition, `s3tc/s3-names`
passes on the card and in the guest and Quake III 1.32 runs `demo four`
with `r_ext_compressed_textures 1` without a regression.

Each row lands by rule 1 on its own; a row whose criteria do not hold
stays pending and the owner decides.

## 10. Risks and open questions

- **Picture quality**: a program that compresses where it did not
  before (the generic formats, Quake III-engine games whose config says
  so) looks as on the S3TC drivers of the time, blockier than today. The
  runs of section 5 record it; D2 is the owner's to keep or drop.
- **Load time**: the encoder runs on every texture of a program that
  asks for compression without precompressed data (T6). The encoder has
  no table generated at build time and no SIMD; its cost is measured
  before the EXT row lands.
- **The extension string** grows past 512 bytes (D4). A retail binary
  with a smaller copy than its source's would show it in the runs; the
  new names stand last, and if a game breaks the fallback is a switch
  `GlExtShort` that ends the string before the first name it cannot take
  (the owner's choice to add).
- **The decoder model**: DXT1 is measured exactly in Direct3D; DXT5's
  alpha is not (T2). Until T2, `glGetTexImage` of a DXT5 level can be up
  to 2 off what is sampled.
- **Memory**: a DXT chain is an eighth (DXT1) or a quarter (DXT3/5)
  of today's RGBA8 storage; nothing grows.
- **Sequential work** means WP3 can find a gap in WP2; the fix goes on
  `gl-s3tc` by the lead or the resumed agent, with WP2's tests rerun.
- **Decided without the owner, for review**: D1-D8, the three rows'
  names, the 1024-byte bound, the encoder's quality target (1.1 times
  libtxc_dxtn's error), the component sizes answered for DXT levels.
- **Open for the owner**: whether images given uncompressed are
  compressed by the encoder (D1) or stored as their base formats (3.8.1's
  replacement, also GL); whether the generic formats should compress
  (D2; the alternative is X3's uncompressed storage beside S3TC, also
  GL); whether `GL_S3_s3tc` should be offered (D3), since it changes
  what Quake III does when its config asks for compression; whether
  `gl-s3tc` is merged with `gl11` and `gl13` or after its own review.
