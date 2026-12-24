# Plan: 8-bit paletted textures

Roadmap item 4. A game keeps a texture as 8-bit indices and a palette
of 256 colours. The G92 samples no indexed format, so the driver keeps
the indices and gives the card a converted copy. It makes the copy again
when the indices or the palette change, and only for textures that a
draw samples. The plan covers Direct3D's `P8` format with DirectDraw's
and Direct3D 8's palettes, and OpenGL's `GL_EXT_paletted_texture` with
`GL_EXT_shared_texture_palette`. Nothing is advertised before its tests
pass (CLAUDE.md rule 1).

## 1. Why

Games of 1997 to 2000 ship their art as 8-bit indices. With no paletted
format they take their 16-bit path, some with a visible loss (banding,
wrong pictures in Final Fantasy VIII and Driver by their players'
reports). Palette animation (water, fire, lights)
works only with a palette the card applies, or it costs the game a
re-upload of every texture it animates.

## 2. What is known

### 2.1 How a palette reaches a Win9x HAL

The DDK documents are not in the repository. What follows comes from
the HAL's DDI headers, from Wine's and ReactOS's headers and Wine's
tests (which record Windows' behaviour) under `ref/`, and from
vmhal9x's HAL under `ref/`. What none of them settles is a question for
the probe (step S1, section 5).

- **The surfaces.** A paletted texture is a DirectDraw surface with
  `DDPF_RGB | DDPF_PALETTEINDEXED8` and 8 bits a texel (Wine's ddraw
  tests create them so, `ref/wine/dlls/ddraw/tests/ddraw7.c:9848`). A
  palette attaches to a texture with `IDirectDrawSurface::SetPalette`. A
  `DDPCAPS_ALPHA` palette attaches to a texture only, not to an
  offscreen plain surface or the primary (`test_palette_alpha`,
  `ddraw7.c:10441`). A mip sublevel refuses a
  palette with `DDERR_NOTONMIPMAPSUBLEVEL` and has none of its own: every
  level uses the top's (`test_palette_complex`, `ddraw7.c:9808`).
- **The palette objects.** `DDRAWI_DDRAWPALETTE_GBL` holds the 256
  entries (`lpColorTable`), the flags (`DDRAWIPAL_ALPHA` for a palette
  made with `DDPCAPS_ALPHA`), `dwContentsStamp` and, from DX7 on,
  `dwHandle`, the palette's DP2 handle (`hal32/ddi/ddrawi9x.h:1311-1347`,
  sources `hal32/ddi/SOURCES.md`). A surface's local points to its
  palette through `lpDDPalette` (`ddrawi9x.h:1249`). `GetEntries`
  returns `peFlags` as given with and without `DDPCAPS_ALPHA`
  (`test_palette_alpha`). The plan reads them as alpha only for a
  palette with `DDRAWIPAL_ALPHA`.
- **The HAL's palette callbacks** (`DDHAL_SURFCB32_SETPALETTE`,
  `DDHAL_PALCB32_SETENTRIES`, `DESTROYPALETTE`,
  `DDHAL_CB32_CREATEPALETTE`) were never called for the primary's
  palette, with or without `DDCAPS_PALETTE` (`docs/ddi/runtime.md` 2).
  Whether the runtime calls them for a texture's palette is not known.
- **The DP2 tokens.** `D3DDP2OP_SETPALETTE` (30) associates a palette
  handle with a surface handle and carries the palette's `DDRAWIPAL_*`
  flags. `D3DDP2OP_UPDATEPALETTE` (31) writes `wNumEntries` entries from
  `wStartIndex` of a palette handle, the entries following the
  structure (`hal32/ddi/d3dhal9x.h:631-642`). Wine's and ReactOS's
  `d3dhal.h` list both under "pre-DirectX 7 interfaces"
  (`ref/wine/include/d3dhal.h:387-389`). vmhal9x's comments, in the
  words of the DDK's documentation (they name its NT structures,
  `D3DNTHAL_DP2SETPALETTE`), say the two are "for pre-DX7 interface apps running DX7
  driver" and that exactly one `UPDATEPALETTE` structure follows the
  command "regardless of the value of wStateCount"
  (`ref/vmhal9x/mesa3d_draw6.c:1072-1113`). vmhal9x keeps the entries
  but converts no texture with them (`mesa3d_draw6.c:1086`,
  `surfindex.c:948`). Which interfaces send them, when, with which
  handles and in which byte order is not known.
- **Direct3D 8.** `D3DFMT_P8` is a texture format the driver lists or
  not. An application sets numbered palettes with `SetPaletteEntries`
  and picks one for all paletted textures with
  `SetCurrentTexturePalette`. Without `D3DPTEXTURECAPS_ALPHAPALETTE`,
  `SetPaletteEntries` refuses an entry whose alpha is not 0xff with
  `D3DERR_INVALIDCALL` (`ref/wine/dlls/d3d8/tests/device.c:6706`
  `test_set_palette`). Wine's `p8_texture_test`
  (`ref/wine/dlls/d3d8/tests/visual.c:2993`) draws two 1x1 P8 textures
  under palettes 0 and 1 and expects each draw to show its palette's
  colour, also after a palette switch between draws, and the alpha
  palette's alpha 0x80 with the cap. How the DX8 runtime hands these to
  the driver (tokens, handles, state blocks) is not known.
- **Colour keys** of an 8-bit surface are indices (`DDCOLORKEY` in the
  surface's pixel format). The runtime keeps the key in its own local,
  which the HAL reads at draw time (`docs/ddi/runtime.md` 7).

### 2.2 What the HAL has today

- `format_bpp` gives 8 bits for `DDPF_PALETTEINDEXED8`
  (`hal32/surface.c:166`), so DirectDraw's 8-bit surfaces exist, in
  VRAM like every surface (`surf_alloc`, `surface.c:388-582`). The 2D
  engine blits and fills 8-bit surfaces (`hal32/blt.c:264-304`).
- `format_of` refuses a paletted texture (`hal32/d3d/texture.c:152`),
  and the colour key path refuses keys on one (`texture.c:658`). The
  texture is then not drawn and logged once (`hal32/design.md` 18).
- The format lists carry no P8: the DX7 list `texfmt[13]`
  (`hal32/d3d/init.c:25`, `141-158`), the DX8 list `fmt8[]`
  (`init.c:314-339`). `D3DPTEXTURECAPS_ALPHAPALETTE` is not set
  (`init.c:69-70`, `233-234`). `hal32/design.md` 25 lists paletted
  textures as not reported.
- The palette callbacks are not registered: the HAL fills only
  `pcb.dwSize` (`hal32/nv50hal.c:329`, the reason at `nv50hal.c:372-376`).
- `token_end` sizes `SETPALETTE` and `UPDATEPALETTE`
  (`hal32/d3d/dp2.c:155-158`), and `execute` lets both fall to its
  default, which does nothing (`dp2.c:1038`). `token_end` walks
  `wPrimitiveCount` `UPDATEPALETTE` structures, while vmhal9x's note
  says one follows whatever the count. `sb_records` does not record
  either token in a state block (`dp2.c:1119-1129`).
- **The conversion path exists.** L6V5U5 surfaces are sampled through
  an X8L8V8U8 copy that the CPU makes at every upload: `upload_conv`
  reads the surface's rows, converts them into the vertex ring in bands
  of up to 1 MB and has the 2D engine copy each band into the
  block-linear copy (`texture.c:814-845`, `hal32/d3d/texmap.h:57-86`,
  `TM_CONV_L6V5U5`, the converter in `hal32/d3d/texconv.h`). A level is
  uploaded again before the next draw that samples it once
  `SURFREC.cpu_written` is set by a writable Lock, a Blt or a TEXBLT
  (`texture.c:880-929`). The copies run on the DirectDraw channel in
  order with the draws (`hal32/design.md` 18).
- **But the surface sits in VRAM**, and the CPU reads VRAM through BAR1
  at about 3 MB/s (`docs/hw/basics.md` "BAR1 write-combining"). Reading
  a 256 x 256 P8 level (64 KB) so would take about 20 ms. A surface the
  CPU reads must live in system memory, as the 16-bit Z buffer's twin
  does: a `NV50_BO_DOMAIN_SYSMEM` BO whose CPU mapping is the surface's
  `fpVidMem` (`surface.c:503-538`, `hal32/design.md` 14).

### 2.3 OpenGL: the two extensions

The extension specifications are not under `ref/`. The enums and
prototypes are in `ref/mesa/include/GL/glext.h:7980-8000`
(`GL_COLOR_INDEX1_EXT` .. `GL_COLOR_INDEX16_EXT` 0x80E2-0x80E7,
`GL_TEXTURE_INDEX_SIZE_EXT` 0x80ED, `glColorTableEXT`,
`glGetColorTableEXT`, `glGetColorTableParameterivEXT`,
`glGetColorTableParameterfvEXT`) and `glext.h:8322`
(`GL_SHARED_TEXTURE_PALETTE_EXT` 0x81FB, an enable and a table target,
no entry of its own). `glColorSubTableEXT` and `glCopyColorSubTableEXT`
belong to `GL_EXT_color_subtable` (`glext.h:6579-6587`), not to the
paletted extension. ReactOS carries Mesa 2.5's implementation
(`ref/reactos/dll/opengl/mesa/colortab.c`, `texture.c:311-350`): a
table per texture object of 1 to 256 entries, a power of two, in one of
the base formats, and a sampled index looked up in the table of the
texture's own format. That is an old implementation, not the
specification. The points the plan takes from it are marked "to verify"
in section 8 (G1-G12) and are settled from the specification in step S0.

Quake II and GLQuake use them as `docs/software.md` records: Quake 2
asks for `GL_EXT_paletted_texture` with `GL_EXT_shared_texture_palette`
(`docs/software.md` "Quake 2", "What it asks for"), GLQuake for
`glColorTableEXT` ("GLQuake, Half-Life: Uplink and Unreal"). From the
extensions' semantics, and to verify with a logged run of each: both
set one shared table of 256 `GL_RGB` entries with
`glColorTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, ...)`, enable
`GL_SHARED_TEXTURE_PALETTE_EXT`, and upload each opaque texture level
with internal format `GL_COLOR_INDEX8_EXT`, format `GL_COLOR_INDEX` and
type `GL_UNSIGNED_BYTE`, their mip levels made by themselves. The
sources of both are GPL and not under `ref/`.

### 2.4 What the ICD has today

- Texels live only in the object's chain in VRAM, stored by the base
  internal format (`gl/design.md` 5, "Textures", `gl/gl_int.h:447-534`).
  There is no system-memory copy of an image.
- `GL_COLOR_INDEX` data are taken by every image entry and become
  colours through the I_TO_R/G/B/A maps (`gl/tex.c:295-308`,
  `gl/pixel.c:486`). The `COLOR_INDEXn_EXT` internal formats are not
  known to `gl_tex_base_of`.
- Rows reach a level through `gl_tex_put_rows`: a row function fills
  bands in the vertex ring and the 2D engine copies them in
  (`gl/tex.c:911-946`). A texture's TIC entry and its base format for
  the environment are settled per draw in `gl_tex_validate`
  (`gl/tex.c:2506-2550`, `unit_base`).
- Extension entries are handed out by `DrvGetProcAddress` only while
  their row in `gl/caps.c` is reported. They are declared in
  `gl/gen/glext.in` with their extension (`glext.in:1-12`) and checked
  against Mesa's `glext.h` by `make gen-check`. A row waits in
  `pending[]` under `GL_OPT_EXT_TEST` until its scene passes on the card
  and in the guest (`gl/design.md` 9). `gl/design.md` 9 lists paletted
  textures as not offered.

### 2.5 Costs measured elsewhere

- Uploads through the vertex ring in 1 MiB bands: 1.9 to 2.2 GB/s of
  the client's bytes for `GL_RGBA8`, 1024 x 1024 in 1.96 ms (`gltest
  texspeed`, the reference VM, card B, 2026-11-28, `gl/design.md` 11).
  The HAL's `upload_conv` takes the same road (the ring, the 2D engine)
  with no number on record.
- CPU writes into write-combined VRAM about 2.9 GB/s, reads about
  3 MB/s (`docs/hw/basics.md` "BAR1 write-combining").

## 3. The design

### 3.1 One converter for both drivers

`pushbuf/g3d_pal.c` (portable C, compiled by `make watcom-check` with the
rest of `pushbuf/`, tested by `pushbuf/tests/test_g3d_pal.c`):

- `g3d_pal_row(dst, idx, n, table)`: n indices into n 32-bit texels,
  each the table's entry, the table 256 words in the copy's byte order
  (B, G, R, A in memory for `G3D_TF_BGRA8`).
- `g3d_pal_row8(dst, idx, n, table8)`: the same into one byte a texel,
  for OpenGL's L8, A8 and I8 storages, and `g3d_pal_row16` for LA8.
- The table is built once per palette change, never per texel: from
  DirectDraw `PALETTEENTRY`s with alpha from `peFlags` only when the
  palette has alpha (else 0xff), and from GL tables in each base format.
  An index at or above a GL table's width takes the masked index
  (G3 to verify).

The copy's format is **A8R8G8B8** (`G3D_TF_BGRA8`). Palette entries
have 8 bits a channel, and a 16-bit copy would give the very loss the
fallback gives today. The copy holds four bytes a texel against one in
the indices. A palette without alpha writes 0xff, which samples as the
opaque texture Direct3D defines. So no X8 variant is needed.

### 3.2 Direct3D

**Formats and caps** (each in a commit of its own after its tests pass,
`hal32/design.md` 25):

- DX5 to DX7: `DDPF_RGB | DDPF_PALETTEINDEXED8`, 8 bits, appended at the
  end of `texfmt[]`, so a game that takes the first format that fits
  keeps what it takes today.
- DX8: `D3DFMT_P8` with `D3DFORMAT_OP_TEXTURE` only, at the end of
  `fmt8[]`.
- `D3DPTEXTURECAPS_ALPHAPALETTE` in DX7 and DX8: the copy is A8R8G8B8
  in any case, so an alpha palette costs nothing more. Without the cap
  DX8 refuses alpha entries before the driver sees them.
- Not offered: `D3DFMT_A8P8`, P8 cube maps (no `OP_CUBETEXTURE`, and a
  DX7 P8 cube is not drawn and logged as a format the driver does not
  sample), P8 volume textures, `DDPF_PALETTEINDEXED1/2/4`.

**Surfaces.** `surf_alloc` puts a texture surface with
`DDPF_PALETTEINDEXED8` into a `NV50_BO_DOMAIN_SYSMEM` BO with
`CPU_MAP`, its mapping the surface's `fpVidMem`, as the Z twin does
(`surface.c:503-538`). The indices then live in cached system memory:
Lock hands them out directly, the CPU reads them at memory speed, and
the 2D engine still reaches them by their GPU address for a Blt. It
writes system memory at only 60 MB/s (`docs/hw/2d.md`), so a 2D Blt
into a P8 texture is slow, a case no game is known to rely on. The
BO is counted in DirectDraw's budget like the twin. Where the core has
no system memory (`NV50_COREF_SYSMEM` clear) the surface stays in VRAM
and its conversion reads it through BAR1, logged once. Whether such BOs
need `NV50_BO_FLAG_CONTIG` is a question for S1 (R7).

**Palettes.** A table in the HAL's shared data, keyed like the surface
handles (`hal32/design.md` 11, `d3d/hidx.h`): `(DirectDraw local,
palette handle)` to an entry with the 256 converted words, the alpha
flag and a generation counter that every change increments. The
entries come from whichever of these the probe shows to arrive, in this
order:

1. `UPDATEPALETTE` writes entries and increments the generation.
   `SETPALETTE` binds a palette handle to a surface handle (the texture's
   record keeps the palette's slot) and gives its flags.
2. If S1 shows the palette callbacks are called for textures,
   `SetPalette` (surface) and `SetEntries` do the same through
   `DDRAWI_DDRAWPALETTE_GBL`, and `DestroyPalette` frees the entry.
3. Otherwise, for DX5 to DX7 only, the draw reads the palette from the
   runtime's live local, as the colour key is read
   (`d3d_surface_orig`, `texture.c:646`): `lpDDPalette` to its global,
   and `lpColorTable` compared once per DrawPrimitives2 call per palette
   in use with the entry's copy (1 KB, or `dwContentsStamp` if S1 shows
   the runtime changes it). A difference counts as a change. The
   reads go through the HAL's guard (`hal32/design.md` 4) and a pointer
   that fails `IsBadReadPtr` leaves the texture's last palette in force,
   logged once.

DX8 locals do not outlive CreateSurfaceEx (`docs/ddi/runtime.md` 9), so
DX8 works through tokens or not at all, which S1 settles.

**The copy and its generation.** A P8 texture is a `texmap_fmts` row
with `TM_CONV_P8` and hw `G3D_TF_BGRA8`. The `TEX` record gains the
palette slot and the generation its copy was made with. In
`d3dtex_bind`, before the uploads (`texture.c:894-905`): if the texture
is P8 and its palette's slot or generation differs from the record's,
every level is marked `cpu_written`. `upload_conv` then converts each
level from the surface's rows with `g3d_pal_row`. So:

- A palette change costs nothing until a draw samples a texture of it.
  A palette shared by hundreds of textures and changed every frame
  converts only the textures drawn after the change, each once.
- A Lock, Blt or TEXBLT into one level converts that level only, as
  today. A sub-rectangle converts the whole level (the level is the
  unit of `cpu_written`). Converting only the dirty rows is a later
  optimisation if a game needs it.
- Mip levels convert with the top's palette.
- The copy, its TIC entry and its eviction stay the caches they are
  (`hal32/design.md` 18). A dropped copy is made again from the
  indices with the palette then in force.
- The conversion runs inside the entry that draws, under the HAL lock
  and its guard like every upload (`hal32/design.md` 3 and 4). Its
  rows go into the vertex ring in bands of at most 1 MB, so a burst of
  conversions waits for ring segments, never for the whole channel.

**Colour key.** The key of a P8 texture is an index. `d3dtex_ckey`
takes the converted entry of that index as the key colour, all four
channels, and the pixel program discards texels in its range as for
RGB textures (`texconv_ckey`). A second index with exactly the same
colour is then discarded too. The conversion counts such duplicates of
the key and logs the first. Should a game need it, the alternative is a
copy whose keyed texels carry alpha 0 (R3).

**Managed textures, TEXBLT and Blt.** The video copy of a managed P8
texture is a surface of ours like any other: DX7 fills it with a Blt,
which the HAL does as a same-format CPU copy, DX8 with a TEXBLT
(`docs/ddi/runtime.md` 9). Both set `cpu_written`. Which handle the
palette is bound to (the system-memory original or the video copy) is
a question for S1.

**What advertising changes.** A game that takes 16-bit textures today
because it finds no P8 takes the new path: P8 surfaces, palettes,
perhaps palette animation. Its textures then need four bytes a texel
in the GPU's budget against two. Three things keep that safe: P8 at
the end of both lists, a first line `texture: P8 ...` per process in
the HAL's log so a run shows which games took it, and the registry
switch `PalTextures` (DWORD in `HKLM\Software\W98NV50\nv50`, read at
DriverInit by the HAL and at load by the ICD). 0 hides P8, the alpha
palette cap and both GL extensions, 1 offers them. It defaults to 0
until the caps commits of S6 and S10, then to 1, and `SETTINGS.md`
documents it.

### 3.3 OpenGL

- **State.** Each texture object gets a table: width, internal format,
  base format and the entries as given, plus a generation. The context
  gets the shared table and the `GL_SHARED_TEXTURE_PALETTE_EXT` enable.
  Which attribute groups hold them is G10.
- **Images.** `gl_tex_base_of` learns `GL_COLOR_INDEX1..16_EXT` as a
  colour index base. Such an image keeps its indices in a system-memory
  buffer per level (one byte a texel whatever the internal format,
  G2), written by `glTexImage` and `glTexSubImage` from `GL_COLOR_INDEX`
  data. `GL_TEXTURE_INDEX_SIZE_EXT` answers 8 (G8). The chain in VRAM
  holds the converted texels in the storage of the effective table's
  base (`GL_TH_RGBA8`, `RGBX8`, `L8`, `A8`, `I8`, `LA8`), filled by a row
  function over `g3d_pal_row*` through `gl_tex_put_rows`.
- **Which table.** The shared table while the enable is on, the
  object's own otherwise (G10). Its base is the texture's base for the
  environment (G6), so `gl_tex_validate` reads it into `unit_base`.
- **When it converts.** `gl_tex_validate`, before the TIC entry is
  taken: if the effective table or its generation differs from the one
  the chain was converted with, every defined level converts again. If
  the effective table's base needs another storage, the chain is made
  again in that storage first. A sub-image converts its rectangle at
  once with the table then in force. A table that changes while no draw
  samples the texture costs nothing.
- **Entries.** `glColorTableEXT`, `glGetColorTableEXT`,
  `glGetColorTableParameterivEXT` and `glGetColorTableParameterfvEXT` in
  `gl/gen/glext.in` under `GL_EXT_paletted_texture` and in
  `gl_impl.in`, the table regenerated by `make gen-gl` and checked by
  `make gen-check`. Display lists per G9. Games find them through
  `wglGetProcAddress`, which `OPENGL32.DLL` forwards to
  `DrvGetProcAddress`.
- **Caps.** Two rows in `pending[]`: `GL_EXT_paletted_texture` with
  scene group `paltex`, `GL_EXT_shared_texture_palette` with `shpal`.
  Their enums are errors while the rows are not in force
  (`gl_caps_has_ext`). The extension string stays under the 1024 bytes
  `gl/caps.c` keeps it under.
- **Left out**, each logged once: `GL_GENERATE_MIPMAP` on a paletted
  texture (G12), `glCopyTexImage` into a colour index format (G11),
  colour tables on 3D and cube map targets unless G1 shows the reported
  extensions require them.

### 3.4 What it costs

Per texel the conversion reads one index and one table word and writes
four bytes into the ring. At the ring's measured 2 GB/s (2.5) one
million texels cost about 2 ms of writes and well under 1 ms of
lookups: about 2 to 3 ms a million texels, 0.15 to 0.2 ms for a 256 x
256 texture. A first upload costs about what a 32-bit texture of the
same size costs today. The worst realistic case is a palette shared by
every texture of a scene and changed every frame: a 1999 game draws
perhaps 1 to 4 million texels of distinct textures a frame, which would
cost 3 to 12 ms. A game that animates only its water or fire textures
pays for those alone. The exit criteria bound the rate. If a game
needs more, the conversion moves to the GPU (R4).

## 4. Tests

Each test exists before the cap it backs. The guest programs run on a
build with `PalTextures` set to 1.

### 4.1 On the host (`make test`)

- `pushbuf/tests/test_g3d_pal.c`: all 256 indices through tables with
  and without alpha, rows of every width from 1 to 4096, the 8- and
  16-bit forms for each GL base format, the masked index (G3). Also
  `make watcom-check`.
- `hal32/tests/test_pal.c`: the palette table on its own, header only
  like `hidx.h`. Entries by local and handle, `UPDATEPALETTE` ranges
  clamped to 256, the generation counting each change, a texture's
  record seeing a change once, two DirectDraw locals with the same
  palette handle kept apart, a freed entry not found.
- `hal32/tests/test_texmap.c`: the P8 row of `texmap_fmts`.
- `gl/tests/test_gl_pal.c` over the fake channel: the entries' errors
  and state, every getter, the rows that reach the chain decoded and
  compared, a table change converting only the textures a following
  draw samples, the shared enable switching the table, the attribute
  groups, the display-list behaviour, the enums refused without the
  rows.

### 4.2 `d3dtest pal` (DX7, DX6 and DX5 interfaces)

Each scene draws a 64 x 64 P8 texture 1:1 with NEAREST and texel
centres on pixel centres, reads back and compares every pixel with the
palette's entry for its index, exact at 32 bpp and within one 5- or
6-bit step at 16 bpp. Through `IDirect3DDevice7`, `IDirect3DDevice3`
and `IDirect3DDevice2` (`TEXTUREHANDLE`) each:

| Scene | Draws | Judges |
| --- | --- | --- |
| `pal: texture` | indices 0-255 in a known pattern | every pixel the entry of its index |
| `pal: change` | the texture, `SetEntries`, the texture again, in one batch | the first quad old colours, the second new |
| `pal: setpalette` | another palette attached between two draws | each quad its palette |
| `pal: shared` | 32 textures on one palette, all drawn, the palette changed, all drawn | every texture shows the new colours |
| `pal: lock` | a sub-rectangle of indices changed through a Lock | only that rectangle changes |
| `pal: blt` | indices put in by a system-to-video Blt and a 2D Blt between P8 surfaces | the new indices' colours |
| `pal: mip` | a 64 x 64 chain, each level one index, POINT mip filter at each level's size, then a palette change | each level's colour, then the new ones |
| `pal: filter` | two texels of black and white entries, LINEAR, magnified | the colour ramp of the entries, not of the indices |
| `pal: ckey` | `COLORKEYENABLE` with key index k | texels of k discarded, the rest drawn. A duplicate of k's colour: a NOTE line |
| `pal: alpha` | a `DDPCAPS_ALPHA` palette with alphas 0, 0x80, 0xff, blended over a known colour | the blend within 1. The same entries without `DDPCAPS_ALPHA`: opaque |
| `pal: managed` | a `TEXTUREMANAGE` P8 texture, then a palette change | right before and after |
| `pal: caps` | the format list and the caps | P8 last, `ALPHAPALETTE` set |

`d3dtest palanim` (timing, only when named): 64 textures of 256 x 256
on one palette, 16 of them drawn each frame, the palette changed every
frame against not changed, 300 frames each, back to back. Info lines:
the milliseconds a frame each way and the conversions per frame from
the HAL's profile (`hal32/design.md` 29, a new count `PK_PALCONV`).

### 4.3 `d3d8test p8`

- caps: `CheckDeviceFormat` takes P8 as a texture and refuses it as a
  cube, volume and render target. `A8P8` is refused. `ALPHAPALETTE` set.
- Wine's `p8_texture_test` as a scene: two 1x1 P8 textures, palettes 0
  and 1, `SetCurrentTexturePalette` between draws. Its alpha part with
  alpha 0x80.
- `test_set_palette`'s check: alpha entries taken with the cap.
- a managed P8 texture of 64 x 64 with a `LockRect` of a sub-rectangle,
  `UpdateTexture` from a `SYSTEMMEM` P8 texture (a TEXBLT of 8-bit
  rows), a mip chain, the pattern of 4.2 judged the same way.
- a state block that records `SetCurrentTexturePalette`, applied after
  another palette was set, if S1 shows the token arrives in a recording.

### 4.4 `ddtest`

A `DDPCAPS_ALPHA` palette attached to a video-memory P8 texture and
read back with `GetPalette`/`GetEntries`, `SetEntries` on it, and the
texture's Lock pointer and pitch.

### 4.5 `gl-gpu` and `gltest` (scene groups `paltex` and `shpal`)

Each scene draws through GL alone and judges the read-back against its
own model, on the card (`gl-gpu`, rows pending) and in the guest
(`gltest`, a build carrying the rows):

| Scene | Draws | Judges |
| --- | --- | --- |
| `paltex/basic` | a 2D `GL_COLOR_INDEX8_EXT` texture under a 256-entry `GL_RGBA` table, `GL_REPLACE`, NEAREST 1:1 | every pixel its entry |
| `paltex/bases` | tables of each base format under `GL_REPLACE`, `GL_MODULATE`, `GL_DECAL`, `GL_BLEND` | the environment of the table's base (G6) |
| `paltex/change` | `glColorTableEXT` between two draws | each draw its table |
| `paltex/subimage` | `glTexSubImage2D` of indices on part | that part changes |
| `paltex/mip` | levels of one index each, `LINEAR_MIPMAP_NEAREST` | each level's colour |
| `paltex/filter` | two texels, LINEAR | the colour ramp |
| `paltex/widths` | tables of 1 to 256 entries, indices beyond the width | masked (G3) |
| `paltex/formats` | the six internal formats `COLOR_INDEX1..16_EXT` | the same picture, `GL_TEXTURE_INDEX_SIZE_EXT` |
| `paltex/1d` | a 1D texture | as `basic` |
| `paltex/get` | `glGetColorTableEXT` in each format and type, both parameter getters for every name, the proxy table | GL's answers (G8) |
| `paltex/errors` | wrong targets, widths, formats | GL's errors (G1, G2, G4) |
| `paltex/lists` | `glColorTableEXT` in a display list | G9 |
| `shpal/basic` | the shared table on and off between draws over textures with own tables | each draw the table in force |
| `shpal/many` | 64 textures on the shared table, the table changed between frames | every texture the new colours |
| `shpal/state` | `glIsEnabled`, `glGet`, push and pop | G10 |
| `shpal/quake` | the upload and table sequence of 2.3 | the picture |

`gltest getproc` gets the four entries only while their row is
reported. `gltest palspeed` (only when named) times the conversion as
`palanim` does. No `tests/sdk` sample is known to use P8 textures: the
log line of 3.2 shows it if one does.

## 5. Steps

Each step ends with a build that passes `make test` (and `make
watcom-check` where it touches `pushbuf/`), and with the check named.
Code changes update their documents in the same commit.

- **S0. The GL specifications.** Read `GL_EXT_paletted_texture`,
  `GL_EXT_shared_texture_palette` and `GL_EXT_color_subtable` and
  settle G1-G12 of section 8 in this plan. Check: every "to verify"
  answered with the specification's section.
- **S1. The probe** in the VM, on a build with `PalTextures` = 1 that
  lists P8 and `ALPHAPALETTE`, registers the palette callbacks and logs
  every palette callback, every `SETPALETTE` and `UPDATEPALETTE` (with
  `wStateCount`, the handles, the first entries' bytes) and every P8
  surface's local and palette pointers, and draws nothing new. The probe
  scenes `d3dtest palprobe` and `d3d8test palprobe` make the calls of
  section 4 and log what arrives. Answers Q1-Q9 (section 8) into this
  plan's section 2. Check: every Q answered from the log. The probe
  build is not kept.
- **S2. The converter** `pushbuf/g3d_pal.c` and its test. Check:
  `make test`, `make watcom-check`.
- **S3. The HAL's palette table** and the DP2 tokens, the callbacks or
  the live-local reading as S1 decided, `UPDATEPALETTE`'s sizing fixed
  if S1 shows `token_end` wrong, `test_pal.c`. Check: `make test`, and
  in the VM the probe scenes log a generation for every change.
- **S4. P8 textures in the HAL**: system-memory surfaces, `TM_CONV_P8`,
  the generation check in `d3dtex_bind`, the colour key, the
  `PK_PALCONV` count. Check: `d3dtest pal` passes on all three
  interfaces in the VM at 32 and 16 bpp, and `palanim` meets section 6.
- **S5. DX8**: the `fmt8` row (behind the switch), the tokens of S1.
  Check: `d3d8test p8` passes in the VM.
- **S6. The Direct3D caps**: the DX7 list and `ALPHAPALETTE`, then the
  DX8 row, each a commit of its own, `PalTextures` defaulting to 1,
  `hal32/design.md` 8, 16, 18, 24, 25 and `SETTINGS.md` updated. Check:
  ddtest, d3dtest, d3d8test (whole runs) in the VM, and the Thief demo
  (section 9) runs as before or better.
- **S7. The ICD's tables and images**: state, entries, the index buffers,
  the conversion at validate, `test_gl_pal.c`, the `paltex` scenes and
  the row in `pending[]`. Check: `make test`, `make gl-ref-check` where
  the host's Mesa offers the extension (else the models alone), the
  `paltex` group on the card with the VM off.
- **S8. The shared palette**: the enable, the shared table, the `shpal`
  scenes and row. Check as S7.
- **S9. The guest**: `gltest paltex shpal getproc` on a build carrying
  both rows, at 32 and 16 bpp. Check: they pass.
- **S10. The GL caps**: each row into `exts[]` in a commit of `caps.c`
  alone, `gl/README.md`'s table, `gl/design.md` 9 and 12,
  `docs/software.md` ("Quake 2", "GLQuake, Half-Life: Uplink and
  Unreal") updated. Check: the whole `gltest` at 32 and 16 bpp, the
  whole `gl-gpu` run.
- **S11. The games** of section 9 on the test PC, `GAMES.md` and
  `docs/software.md` updated. Then `make hw-test` on a card nothing has
  used since the host booted.

S2 needs nothing else, and S7 and S8 need only S0 and S2, so the GL
side may go before or beside the Direct3D side.

## 6. Exit criteria

The roadmap's "Done means", made measurable:

- **Caps by tests.** P8 is in both Direct3D lists, `ALPHAPALETTE` is
  set, and both GL extensions are in `GL_EXTENSIONS`, each only in a
  commit after its tests of section 4 passed in the VM (and for GL on
  the card), and all of it hidden by `PalTextures` = 0.
- **The scenes.** `d3dtest pal` on the DX7, DX6 and DX5 interfaces and
  `d3d8test p8` pass in the VM at 32 and 16 bpp, `paltex` and `shpal`
  pass in `gl-gpu` and `gltest` at 32 and 16 bpp.
- **Palette animation.** In `d3dtest palanim` and `gltest palspeed` a
  frame that changes the palette and draws 16 textures of 256 x 256
  (one million texels) takes at most 4 ms longer than the same frame
  without the change, in each of two back-to-back runs. The 48 textures
  not drawn convert 0 times (`PK_PALCONV`, and the GL counterpart in the
  ICD's log).
- **No regression.** `make test`, `make hw-test`, the whole `gl-gpu`,
  ddtest, d3dtest, d3d8test and gltest pass as before. Quake 2's
  `timedemo 1` with `gl_ext_palettedtexture 1` lies within 3 % of its
  run with 0, back to back. Every game in `GAMES.md` whose log shows a
  `texture: P8` line runs as it did before or better.
- **A game of each kind** shows the paletted path on the test PC: Quake
  2 (OpenGL, the shared palette) and one Direct3D game of section 9
  whose picture differs from its 16-bit fallback, compared by captures
  with `PalTextures` 0 and 1.

## 7. Not part of it

- Paletted render targets and paletted primaries beyond what nv50.drv
  does today.
- `DDPF_PALETTEINDEXED1`, `2` and `4` surfaces: no game in the
  roadmap's list is known to use them. GL's `COLOR_INDEX1..4_EXT` are
  part of it, as internal formats GL lets the driver store at 8 bits.
- `D3DFMT_A8P8`, P8 cube and volume textures.
- `GL_EXT_color_subtable` (`glColorSubTableEXT`,
  `glCopyColorSubTableEXT`): neither Quake engine asks for it. A row of
  its own later if a game's request list shows it.
- `GL_EXT_color_table` and `GL_ARB_imaging`'s colour tables in the pixel
  path.
- `COLORKEYBLEND`, and the GPU conversion pass (R4).
- Converting only the dirty rows of a locked level.

## 8. Risks and open questions

**For the probe (S1)**, each answered from the HAL's log:

- Q1. Which of `SETPALETTE`/`UPDATEPALETTE`, the palette callbacks and
  a set `lpDDPalette` in the live local reach the HAL for a DX7, a DX6
  and a DX5 application, and when (at `SetPalette`, `SetEntries`,
  `SetTexture`, the next draw)?
- Q2. The handles: is `dwPaletteHandle` the global's `dwHandle`, is
  `dwSurfaceHandle` the CreateSurfaceEx handle of the top level, is one
  palette handle reused across DirectDraw objects?
- Q3. `UPDATEPALETTE`: the `wStateCount` sent with one structure, and
  the byte order of an entry (a `PALETTEENTRY` read as a DWORD is
  0xFFBBGGRR, not ARGB).
- Q4. DX8: what `SetPaletteEntries` and `SetCurrentTexturePalette` send,
  whether a texture switch resends `SETPALETTE`, whether state blocks
  record the current palette.
- Q5. Managed textures (DX7 `TEXTUREMANAGE`, DX8 `MANAGED`): which
  handle the palette is bound to, and whether the runtime announces it
  again for the video copy.
- Q6. Whether DirectDraw creates a video-memory P8 texture only when the
  format is listed, and whether `CreatePalette(DDPCAPS_ALPHA)` needs a
  palette cap from the HAL.
- Q7. Whether `dwContentsStamp` changes with `SetEntries`.
- Q8. Whether system-memory BOs without `CONTIG` serve as 2D-engine
  sources and Lock memory, and how many a game's textures take (R7).
- Q9. The HAL's conversion rate in the VM, for 3.4's estimate.

**To verify against the GL specifications (S0):**

- G1. The targets `glColorTableEXT` takes: 1D, 2D, their proxies, 3D
  and cube maps with the extensions this driver reports, the shared
  target.
- G2. The widths allowed (a power of two, the largest), the proxy's
  answers, and the internal formats 12 and 16 stored at 8 bits.
- G3. What an index at or above the table's width samples.
- G4. `glTexImage` with a colour index internal format and data that
  are not `GL_COLOR_INDEX`, and the errors.
- G5. Whether `GL_INDEX_SHIFT`, `GL_INDEX_OFFSET` and the I_TO_I map
  apply to indices stored in such a texture.
- G6. The texture's base format to the environment (the table's), and
  what a texture samples whose table is undefined.
- G7. `glGetTexImage` of a paletted texture, `GL_COLOR_INDEX` included.
- G8. The formats and types of `glGetColorTableEXT`, the parameter
  names, `GL_TEXTURE_INDEX_SIZE_EXT`.
- G9. Whether `glColorTableEXT` compiles into a display list.
- G10. The shared table's initial state, its enable's attribute groups,
  and whether it overrides a texture's own table only for colour index
  textures.
- G11. `glCopyTexImage` into a colour index internal format.
- G12. `GL_GENERATE_MIPMAP` on a paletted texture.

**Risks:**

- R1. **The runtime tells the HAL nothing about a DirectDraw palette.**
  Then the live-local reading of 3.2 carries DX5 to DX7, at a 1 KB
  compare per palette in use per DrawPrimitives2 call. Answered by Q1.
- R2. **DX8 sends no palette tokens.** Then P8 stays out of the DX8 list
  (DX8 locals cannot be read later), and the exit criteria hold for DX5
  to DX7 and OpenGL. Answered by Q4.
- R3. **A colour key's colour also stands at another index.** Logged by
  the conversion. If a game shows it, keyed texels get alpha 0 in a
  copy made for draws with `COLORKEYENABLE` on, a second copy for the
  texture.
- R4. **Conversion too slow for a game.** Measured by `palanim` and the
  games. The answer would be a GPU pass: the indices as an R8 texture
  and the palette as a 256 x 1 texture, drawn into the copy. That is a
  plan of its own.
- R5. **A game that worked takes the new path and breaks.** The log line
  shows who takes P8, the games are compared with `PalTextures` 0 and
  1, and the switch lets a user go back.
- R6. **The GPU budget.** Four bytes a texel in the copies, where a
  16-bit fallback took two, means earlier evictions. `palanim` runs
  once more under `GpuBudgetMB` 48 (`hal32/design.md` 5) to show that
  copies dropped are made again with the palette then in force.
- R7. **Pinned system memory.** Every P8 level is pinned system memory,
  and a game with 20 MB of 8-bit textures pins 20 MB. Answered by Q8.
  If it runs short, P8 surfaces fall back to VRAM with the slow reads,
  logged.
- R8. **`token_end` misreads `UPDATEPALETTE`** if the runtime sends a
  count above 1 with one structure (2.2). Answered by Q3, fixed in S3.

## 9. Programs to prove it with

From the roadmap's list, the ones to test first first. What each takes
is from players' reports and the extensions' semantics until S1 and
S11 log it.

| Program | API path | Why |
| --- | --- | --- |
| Quake 2 (3.14, 3.20) | OpenGL, shared palette, `GL_COLOR_INDEX8_EXT` | on the VM already, a timedemo, the `gl_ext_palettedtexture` switch |
| Thief demo | DX6 (`IDirect3DDevice3`), DirectDraw palettes | on the VM already and working in `GAMES.md`: the regression check of the new path |
| GLQuake 0.97 | OpenGL, shared palette, its own mip levels | on the VM already, asks for `glColorTableEXT` today |
| Final Fantasy VIII | Direct3D (DX6 era), palette animation | wrong pictures without P8, the animation load |
| Driver | Direct3D (DX6 era) | wrong pictures without P8 |
| Kingpin, Daikatana | OpenGL, Quake 2's engine | the same path as Quake 2 |
| System Shock 2 | DX6, Thief's engine | the same path as Thief |
| Forsaken, Incoming | Direct3D (DX5 era) | the DX5 interface and colour keys |
| Homeworld | OpenGL or Direct3D | its path to be logged |

Final Fantasy VIII and Driver need the owner to provide them.

## 10. Results

### S0: the GL specifications

From `GL_EXT_paletted_texture` revision 1.4, `GL_EXT_shared_texture_palette`
revision 1.4 and `GL_EXT_color_subtable` revision 1.2 (the Khronos
registry). "P" is the paletted specification, "S" the shared one, "C"
the subtable one. Where the specification and this plan differ, the
specification wins and the plan's text above stays as written.

- **G1, the targets.** `glColorTableEXT` takes `GL_TEXTURE_1D`,
  `GL_TEXTURE_2D`, their proxies, `GL_TEXTURE_3D_EXT` and
  `GL_TEXTURE_CUBE_MAP_ARB` with their proxies (P, "Palette
  Specification Commands" and the dependencies on `EXT_texture3D` and
  `ARB_texture_cube_map`), and `GL_SHARED_TEXTURE_PALETTE_EXT` (S, 3.8).
  The driver reports both 3D textures and cube maps, so their tables and
  their paletted images are part of it, unlike section 3.3's "left out".
  `glColorSubTableEXT` and `glGetColorTableEXT` take the targets that
  are not proxies (P, "New Tokens"). A cube map has one table for its six
  faces.
- **G2, widths and resolutions.** A width is a power of two of at least
  one, else `GL_INVALID_VALUE` (P). The largest the driver keeps is 256:
  a proxy beyond it gets width and sizes 0 (P: "If an implementation
  cannot handle the palette data given..."), a real table beyond it
  `GL_INVALID_VALUE` (the `GL_TABLE_TOO_LARGE` of colour tables is not
  part of these extensions). A table is stored at 8 bits a component of
  its base format, whatever its internal format (P: "not required to
  support more than one precision"). Indices are stored at 8 bits for
  all six `GL_COLOR_INDEXn_EXT` formats: the implementation picks the
  resolution (P, "Paletted Texture Formats"), and with at most 256
  entries a table never reads more than 8 bits of an index.
- **G3, an index beyond the width.** Its high bits are ignored: the
  table is read at `index & (width - 1)` (P, "Palette Specification
  Commands"). The converter's table repeats the entries over all 256
  indices, so the conversion itself never masks.
- **G4, data and formats.** A colour index internal format takes
  `GL_COLOR_INDEX` data only, of type `GL_BYTE`, `GL_UNSIGNED_BYTE`,
  `GL_SHORT`, `GL_UNSIGNED_SHORT`, `GL_INT` or `GL_UNSIGNED_INT` (P,
  "Paletted Texture Formats"). The specification names no error: the
  driver gives `GL_INVALID_OPERATION` for other data with an index
  format, as for the depth pairing of GL 1.4, and `GL_INVALID_ENUM` for
  another type. `glTexSubImage` of an index level takes `GL_COLOR_INDEX`
  only (P), `GL_INVALID_OPERATION` otherwise. `GL_COLOR_INDEX` as the
  internal format is a proxy's question (P): the proxy answers
  `GL_COLOR_INDEX8_EXT` and an index size of 8. On a real target it is
  `GL_INVALID_VALUE`, as for any internal format GL does not know.
- **G5, the transfer.** The indices are unpacked "exactly as for a
  DrawPixels command with format of COLOR_INDEX for a context in color
  index mode" (P): `GL_INDEX_SHIFT`, `GL_INDEX_OFFSET` and, under
  `GL_MAP_COLOR`, the `I_TO_I` map apply. The `I_TO_R/G/B/A` maps do not:
  P modifies 3.6.4's "Color Index Lookup" so that an index image is not
  made RGBA. The result keeps its low 8 bits ("Any excess precision...
  is silently truncated").
- **G6, the environment.** P defines no base format for an index
  texture. The texture's components are the palette's: the driver takes
  the base format of the table in force (the texture's or the shared
  one) as the texture's base format for table 3.22 and for the border
  colour. Every texture has a table: initially one RGBA entry of (1, 1,
  1, 1) (P, "Texture State and Proxy State"; S makes the shared one the
  same). P's state table of revision 1.1 lists width 0 and sizes 0
  instead. The driver follows the text: width 1, the entry white, sizes
  8, so an index texture without a table samples white.
- **G7, `glGetTexImage`.** Of an index level, `GL_COLOR_INDEX` returns the
  indices, any colour format the indices through the table in force (the
  texture's, or the shared one while it is enabled, S 6.1.4), assigned
  to R, G, B and A by table 6.1. `GL_COLOR_INDEX` of any other level is
  `GL_INVALID_ENUM` (P, chapter 6). No transfer, as for every
  `glGetTexImage`.
- **G8, the queries.** `glGetColorTableEXT` packs the entries as a row of
  `width` pixels in any colour format and type `glDrawPixels` takes but
  `GL_BITMAP`, under the pack state, with no transfer (as GL 1.2's
  `glGetColorTable`, 6.1.7). The parameter names are
  `GL_COLOR_TABLE_FORMAT_EXT` (the internal format as asked),
  `GL_COLOR_TABLE_WIDTH_EXT` and the six `GL_COLOR_TABLE_x_SIZE_EXT` (8
  for a component of the table's base format, else 0), on every target
  `glColorTableEXT` takes. Other names are `GL_INVALID_ENUM`.
  `GL_TEXTURE_INDEX_SIZE_EXT` (`glGetTexLevelParameter`) is 8 for an index
  level and 0 for any other or an undefined one (P, table 6.11).
- **G9, display lists.** `glColorTableEXT` and `glColorSubTableEXT` are
  compiled, their data copied at compile time under the unpack state as
  for images. `glColorTableEXT` of a proxy target is executed at once (P,
  5.4). The three queries are executed at once (GL 1.1 5.4).
- **G10, the shared table.** One for the context, for all units (S,
  "Issues"), initially as a texture's (one white RGBA entry). Its enable
  `GL_SHARED_TEXTURE_PALETTE_EXT` is off at first and belongs to
  `GL_TEXTURE_BIT` and `GL_ENABLE_BIT` ("texture/enable", S, "New
  State"), read by `glIsEnabled` and `glGet`. The tables themselves are
  in no attribute group (P and S, "New State": "-"). The shared table
  replaces "all lookups that would normally be done on the texture's
  palette" (S, "Overview"): it matters only for index textures, which are
  the only ones that look up.
- **G11, copies.** `glCopyTexImage` into an index format is
  `GL_INVALID_VALUE` (P: "paletted internalformat values are illegal", as
  1, 2, 3 and 4 are), `glCopyTexSubImage` into an index level
  `GL_INVALID_OPERATION` (P).
- **G12, `GL_GENERATE_MIPMAP`.** P predates it and says nothing. The
  driver generates no levels below an index image and logs that once a
  context: an average of indices is no index.

Two points of the plan do not stand:

- **`glColorSubTableEXT` belongs to `GL_EXT_paletted_texture`.** P lists
  it among its new functions and defines it for texture tables (count
  clamped to the table, "New Procedures and Functions", "Palette
  Specification Commands"). Mesa's `glext.h` files it under
  `GL_EXT_color_subtable` alone. The driver hands it out with the
  paletted row. A start beyond the width is `GL_INVALID_VALUE` (C,
  "Errors"). Section 7's `GL_EXT_color_subtable` (and
  `glCopyColorSubTableEXT`) stays out.
- **The extension string has no room for both names.** `GL_EXTENSIONS` is
  984 bytes and must stay at 999 or less for Unreal Tournament 436 and
  Deus Ex (`gl/design.md` 7). The two names take 54 bytes with their
  spaces, so the string would be 1038 bytes, over 1023 too. See the
  decision in S10 below.

### S1: the probe

`d3dtest palprobe` and `d3d8test palprobe` on a build that listed P8,
set `ALPHAPALETTE`, registered the four palette callbacks and logged
every palette callback, token and P8 surface (the VM, the 8800 GT,
2026-12-21). The DX5 and DX8 token contents come from the logs of S4
and S5, since the probe's line budget ran out before them. The runtime
facts stand in `docs/ddi/runtime.md` 6, "Palettes".

- **Q1.** The DP2 tokens, on every interface: `SETPALETTE` and an
  `UPDATEPALETTE` of all 256 entries before the first draw that samples
  the texture, an `UPDATEPALETTE` in the same buffer before the next
  draw after a `SetEntries`, `SETPALETTE` and `UPDATEPALETTE` after
  `SetPalette` of another palette. No palette callback is called. The
  live local's `lpDDPalette` is set too.
- **Q2.** DX5-7: the global's `dwHandle`, from 1 for each DirectDraw
  object, a released palette's number reused, no token at its end. The
  surface handle is the top level's CreateSurfaceEx handle, one
  `SETPALETTE` for a mip chain. DX8: the palette's number + 1.
- **Q3.** `wStateCount` 1, one structure and `wNumEntries` DWORDs. An
  entry is a `PALETTEENTRY` as a DWORD: R in the low byte, `peFlags` in
  the top byte, given as the application set it. Only
  `DDRAWIPAL_ALPHA` in `SETPALETTE`'s flags marks an alpha palette.
- **Q4.** DX8 sends the same two tokens: `SetTexture` and
  `SetCurrentTexturePalette` a `SETPALETTE` for the bound texture with
  the current palette, `SetPaletteEntries` an `UPDATEPALETTE`. Its
  palettes carry `DDRAWIPAL_ALPHA`. A state block that records only
  `SetCurrentTexturePalette` sends no token while it records, and
  `ApplyStateBlock` sends the `SETPALETTE`. So R2 does not happen.
- **Q5.** DX7's managed texture: `SETPALETTE` for the system-memory
  original, then for the video copy with its `UPDATEPALETTE`, and a
  TEXBLT fills the copy. DX5 has no managed textures.
- **Q6.** DirectDraw creates video-memory P8 textures without P8 in the
  list, and `CreatePalette(DDPCAPS_ALPHA)` needs no palette cap. DX8
  refuses `D3DFMT_P8` without its row.
- **Q7.** `dwContentsStamp` grows with every `SetEntries`. The token path
  does not need it.
- **Q8.** The VxD gives contiguous pinned memory for every system-memory
  BO (`vxd/design.md` 13), so `CONTIG` changes nothing. The P8 surfaces
  serve as 2D sources (the P8-to-P8 Blt of `pal: blt`) and as Lock
  memory (`pal: lock`).
- **Q9.** `palanim` converts and copies one million texels a frame in
  1.6 to 1.7 ms (below).

`UPDATEPALETTE`'s sizing (R8): the runtimes send a count of 1, so the
old walk sized every buffer seen right. It now follows the DDK's rule,
one structure whatever the count (`d3d/paltab.h`
`paltab_update_end`, `test_pal`).

### S3 to S6: the Direct3D side

`d3d/pal.c` and `d3d/paltab.h` (`hal32/design.md` 18, "Paletted
textures"), the P8 row in `texmap.h`, the conversion in
`d3d/texture.c`. Three points of section 3.2 do not stand:

- **Only the tokens.** S1 showed no callbacks and the same tokens on
  every interface, DX8 included, so neither the callbacks nor the
  live-local reading are built.
- **The P8 surfaces are not counted in DirectDraw's budget.** The Z twin
  that 3.2 names as the model is not counted either (`hal32/design.md`
  5), and the indices take a quarter of the copy's VRAM.
- **The palette table holds 4096 palettes** (4 MB of shared data), not
  one per surface handle. A full table leaves a new palette's textures
  white, logged.
- **DX8 programs are not offered P8** (only with `PalTextures` 2, for the
  tests). Grand Theft Auto III takes it for every texture when it is
  there, with over 512 palettes, and gains nothing.

Checks, the 8800 GT, the VM, 2026-12-21: `test_pal` (33 checks) and
`test_texmap` with the P8 row in `make test`. `d3dtest pal` 207 lines
and `d3d8test p8` 53 lines, 0 failures, before the caps commits. The
palette animation, `d3dtest palanim` (the same build):

| Run | Unchanged | Palette changed every frame | More |
| --- | --- | --- | --- |
| 1 | 0.188 ms a frame | 1.805 ms | 1.617 ms |
| 2 | 0.217 ms | 1.909 ms | 1.691 ms |

On the final build, `PalTextures` at its default: 0.218 against 1.940
ms (1.721 ms more) and 0.230 against 1.884 ms (1.654 ms more). Each
changed run converted 4800 levels (16 textures in each of 300 frames),
each unchanged run 16 or none. The 48 textures not drawn converted 0
times (`ctx N: P8: 4800 levels converted`). Section 3.4's estimate
holds: about 1.7 ms a million texels, the 2D engine's copies included.

The final build, the 8800 GT, 2026-12-21, the guest's driver files the
worktree's by checksum:

- `make test` ("all tests passed"), `make watcom-check`, `make win98`,
  `make hw-test` with the VM off ("hw tests passed", `gl-gpu` 43301
  checks).
- `PalTextures` absent (the default 1): `gates.sh` (ddtest 280 lines,
  d3dtest 355, legacy 162, d3d8test 406, fsaa 174, gammatest 340 with
  its 229 checks), `d3dtest fog` 27, `zundef` 5, `d3d8test textures` 46,
  `trails` 12, `video` 14, `stale` 21, `d3dtest pal` 207, `d3d8test p8`
  53, `palanim` 11, `gltest` 7790 checks and at `bpp=16` 7788, each 0
  failures, no FAULT and no `[E]` line. `GL_EXTENSIONS` is 982 bytes
  with both paletted names and without `GL_NV_blend_square`,
  `GL_SGIX_depth_texture` and `GL_SGIX_shadow`.
- `PalTextures` 0 after a restart: the gates as above (gammatest 341
  lines, the same 229 checks) and `gltest` 7541 checks, 0 failures.
- The registry as found afterwards.

The games (section 9), in the VM with `PalTextures` 1 and 0
(`docs/software.md`):

- **Final Fantasy VIII demo** takes P8 for its title menu, with alpha
  palettes and a colour key, and its configuration's test says Pass for
  "8-bit Paletted Textures" (Fail with 0). Its menu with 0 uses
  A4R4G4B4 and R5G6B5 textures and differs by up to 24 levels a channel
  at the banner's and text's edges.
- **Driver demo** takes P8 for its city textures (A1R5G5B5 with 0). A
  black band in some frames comes with 0 too. It is not P8's: the game
  colour-fills its back buffer every frame under `DDFLIP_NOVSYNC`, and
  the fill landed in memory still on screen. Fills onto a back buffer
  now go into its shadow (`d3dtest backfill`), and the attract chase
  shows no band. The intro's Lock every frame still does
  (`docs/open-points.md` "DirectDraw and Direct3D").
- **Thief demo** (the regression check) runs its menu and the training
  mission as before and takes no P8.

The other games of section 9, in the VM with `PalTextures` 1 and, where
a game takes the path, 0 (`docs/software.md`, 2026-12-21):

- **Incoming** takes P8 for its 128x64 textures (DX5 interface,
  palettes of flags 0x381, a colour key at index 0), R5G6B5 with 0. Its
  menu looks alike both ways.
- **Kingpin** takes `GL_EXT_shared_texture_palette` with its
  `gl_ext_palettedtexture 1` (51 to 56 index chains converted), and its
  first level shows its own 8-bit palette's colours.
- **Thief II, System Shock 2 and Forsaken** send no palette token.
  **Homeworld** with its OpenGL renderer and **GLQuake 0.97** make no
  index texture with the ICD (no conversion count).
- **Final Fantasy VIII**'s field and battle scenes are not reached: the
  VM's keys select nothing in its title menu (`docs/open-points.md`
  "Applications").

`gltest palspeed` (section 6's bound for OpenGL), two runs back to back
on the build with the shadow fill:

| Run | Unchanged | Shared table changed | Each texture's table changed |
| --- | --- | --- | --- |
| 1 | 0.279 ms a frame | 2.299 ms (2.020 more) | 2.222 ms (1.943 more) |
| 2 | 0.129 ms | 2.234 ms (2.105 more) | 2.199 ms (2.070 more) |

Each changed way converted 4816 chains (16 textures in each of 301
frames), the unchanged one 16, so the 48 textures not drawn converted 0
times. 22 checks, 0 failures.

### S2: the converter

`pushbuf/g3d_pal.c` (`pushbuf/README.md`): `g3d_pal_word`, `g3d_pal_table`
(entries as R, G, B, A bytes, repeated over the 256 indices by the
index's low bits, G3), `g3d_pal_table_dd` (`PALETTEENTRY`s into
`G3D_TF_BGRA8` words, alpha from `peFlags` only with alpha) and
`g3d_pal_row`. `test_g3d_pal` passes in `make test` (50849 checks), and
`make watcom-check` compiles the file with `wcc386`. One point of 3.1
does not stand: the 8- and 16-bit row forms are not built. OpenGL's copy
is RGBA bytes for every table's base format (section 3.3's result
below), so no client takes them.

### S7, S8: the ICD's tables, images and the shared palette

`gl/pal.c` (`gl/design.md` 5 "Paletted textures"), both rows in
`pending[]` behind `PalTextures` (`GL_OPT_PAL`, both `gl-gpu` and
`test_gl_scenes` set it with `GL_OPT_EXT_TEST`). Checks: `make test`
with `test_gl_pal` (60 checks) and the state scenes judged on the host
(`paltex/get`, `errors`, `lists`, `shpal/state`), `gl-gpu paltex shpal`
on the 8800 GT with the VM off: 0 failures of 249 checks. The host's
Mesa offers neither extension, so `gl-ref` runs the models of no
paletted scene.

Three points of section 3.3 do not stand:

- **One storage for every table.** The chain is `GL_TH_RGBA8` whatever
  the table's base format, each entry made a texel by table 3.15, and
  the environment takes the table's base (G6). A new table of another
  base then needs no new chain and no new TIC entry, and the samples
  are the same as the per-base storages'.
- **One conversion per change, at the draw.** A chain records the stamp
  of the table it was converted with. `gl_tex_validate` converts every
  level of a texture a unit samples whose stamp differs, so a table
  changed while nothing samples the texture costs nothing. A sub-image
  of a current chain converts its rectangle at once.
- **The table's entries go through the colour maps.** P unpacks a table
  as a 1D image's pixels, so `GL_MAP_COLOR` applies to it as to the
  indices' I_TO_I map (`paltex/formats` sets its table before the map).

### S9: the guest

`gltest getproc` checks the five entries against the name in
`GL_EXTENSIONS` and the string's 999 bytes. The rows reach the guest
only from `exts[]` (gl32 sets no `GL_OPT_EXT_TEST`), so S9 ran on the
build of S10, the rows in `exts[]` before their commits. In the VM on
the 8800 GT with `PalTextures` = 1: `gltest paltex shpal getproc` 278
checks, at `bpp=16` 279, each 0 failures, and the ICD's log line counts
the conversions at draws (49 chains in that run).

### S10: the GL caps

Both rows are in `exts[]`, each in its own commit, in force and named
only with `PalTextures` = 1, which stays 0 by default until S6 (3.2).
The string's decision: while a paletted row is named,
`GL_NV_blend_square`, `GL_SGIX_depth_texture` and `GL_SGIX_shadow`
leave `GL_EXTENSIONS` (`GL_EXT_SW_GIVE` in `caps.c`, their features in
force), so the string is 982 bytes with both names (`gl/design.md` 7).
The SGIX pair is the one `caps.c` named as the next to give way. Paul's
Projects' shadow-map demo asks for it and takes its 8-bit path while
the switch is on. The owner may choose other names before the default
turns to 1.

The names chosen since: `GL_NV_blend_square`, `GL_ARB_window_pos` and
`GL_SGIS_texture_lod` give way instead (57 bytes, the string 981), the
SGIX pair stays named. No game or engine of 1996 to 2004 whose code
could be read asks for one of the three, and each is a core feature
(`gl/design.md` 7).

Checks, the 8800 GT, 2026-12-21:

- `make test` ("all tests passed", `test_gl_pal` 61 checks), `make
  watcom-check`, `make win98`.
- `make hw-test` with the VM off: "hw tests passed", `gl-gpu` 43301
  checks, 0 failures.
- The VM, the guest's five driver files the worktree's by checksum:
  `gates.sh` (ddtest 280 lines, d3dtest 355, legacy 162, d3d8test 406,
  fsaa 174, gammatest 341, each 0 failures, no FAULT line), `gltest`
  with `PalTextures` absent 7541 checks, with `PalTextures` = 1 7790 and
  at `bpp=16` 7788, each 0 failures, no `[E]` line. The registry as
  found afterwards.
- Quake 2 3.14 (its CD image in the drive) with `PalTextures` = 1 says
  "...using GL_EXT_shared_texture_palette". `timedemo 1` (demo1),
  `gl_ext_palettedtexture` 0 and 1 in turn, three runs each: 471.3,
  452.7, 458.4 fps against 435.8, 447.7, 470.3. The mean with 1 is 2.1 %
  below 0's, within section 6's 3 %. One pair differs by 7.5 %, so the
  criterion wants more runs on a quiet host. The first runs, 10.2 % and
  13.0 % lower with 1, came from two caps lookups at every draw of an
  index texture (`gl_pal_of`), since removed.

Not done here: S11. `gltest palspeed` is in "S3 to S6" above.
