# Plan: volume textures in Direct3D

Here you find the plan for volume (3D) textures in the Direct3D HAL, for
DirectX 8 and 9 programs, and for the version number games see. It
belongs to [roadmap.md](../../roadmap.md), compatibility.

## Why

Halo draws the energy shields of its enemies with two volume textures of
noise. The HAL offers none, both stages stay empty and read black, and
the shader turns "both the same" into full white: a hit enemy is a solid
white figure. The DirectX 8.1 SDK sample VolumeTexture does not run on
the HAL for the same reason. The cards of the DirectX 8.1 level have
volume textures.

## What is there

- `pushbuf/g3d_tex.c`: the block-linear layout with depth
  (`g3d_tex_level3d`) and the table entry (`G3D_TEX_3D`). OpenGL's
  `GL_EXT_texture3D` uses both, tested on the card.
- `pb_nv50_2d_surface_tiled3d`: a copy into one slice.
- The shader compiler: `IR_TEX_3D`, in the ps 1.x front end by the
  stage's target, and in the interpreter.
- `D3DDP2OP_VOLUMEBLT` is parsed and dropped.

## What is not known

The DDK headers name the parts, but nothing here has seen the runtime
use them on Windows 98. Step 1 answers these before code rests on them:

1. How CreateSurface asks for a volume: `DDSCAPS2_VOLUME`, the depth in
   `dwCaps4`, one surface for each level.
2. Whether the runtime takes the slice pitch from `lSlicePitch`.
3. How a locked box arrives (`DDLOCK_HASVOLUMETEXTUREBOXRECT`), and where
   the front and back slices are.
4. Whether a managed volume comes as VOLUMEBLT.
5. Whether DirectX 9 asks for anything DirectX 8 does not.

## Scope

- In: A8R8G8B8, X8R8G8B8, R5G6B5, A1R5G5B5, A4R4G4B4, and DXT1 to
  DXT5 if step 1 shows how the runtime counts their blocks. Mip levels, powers of two only, WRAP,
  MIRROR and CLAMP in three directions, up to 512 texels a side. Pixel
  shaders 1.1 to 1.4 and the fixed function pipeline.
- Out: volumes as render targets, L8, A8 and A8L8, P8, bump formats, sizes that are no
  powers of two, anisotropic filtering of volumes.
- DirectX 5 to 7 programs see no change.

## Steps

1. **Look.** A test build that offers volumes behind a switch, off by
   default, and logs what the runtime sends. `d3d8test volume` makes, locks and
   fills them. The answers go to `docs/ddi/runtime.md`.
2. **Memory.** CreateSurface gives a volume level its slices, Lock
   returns the box's address. Free, eviction and the memory count follow.
3. **Drawing.** A volume record in `hal32/d3d/texture.c`, the upload slice
   by slice, the table entry, ADDRESSW, `d3dtex_target` says 3D.
4. **VOLUMEBLT**, box by box and level by level.
5. **Caps**, last and only for what the tests pass: `VOLUMEMAP`,
   `MIPVOLUMEMAP`, `VOLUMEMAP_POW2`, filters, addressing,
   `MaxVolumeExtent`, and the formats. The switch of step 1 goes.
6. **The version games see.** `nv50hal.dll`'s numeric FILEVERSION, which
   GetAdapterIdentifier and GetDeviceIdentifier read, gets 100 added to its major number, 100.15.0.0. Games compare it with the
   numbers of NVIDIA's drivers (4.x to 6.x), and 0.15.0.0 is older than
   all of them. The version people see stays 0.15.0: the version
   strings, the tabs, the INF and the log. `make test` checks both.

## Tests

- `d3d8test volume`: each format, each slice with a colour of its own
  sampled at the slice centres, between two slices with LINEAR, each mip
  level, the three address modes in W, a locked box in the middle, a
  managed volume changed after its first draw, more volumes than fit in
  the budget, a shader with two volumes, one stage changing between 2D,
  cube and volume.
- `hal32/tests`: the box arithmetic of Lock and VOLUMEBLT.
- All Direct3D and DirectDraw tests on the card, with no `[E]` line in
  the log. The SDK sample VolumeTexture.

## Done when

1. The tests above pass on the GTS 250 in the VM with 0 failures.
2. Halo on the test PC shows the shields with moving lines and the enemy
   visible beneath, with no `[E]` line in the log.
3. Halo starts with its original `config.txt`.
4. UT2004, 3DMark2001 and one DirectX 7 game run as before.
5. The documents say so: `GAMES.md`, `hal32/design.md`, the release notes.

## Risks

- **A game takes another path** once it sees volume textures or a new
  driver version. Point 4 looks for that.
- **Memory**: a 256x256x256 texture of 32 bits takes 64 MB, twice while
  its copy is on the card. The 2D budget and eviction apply.
- **Halo's textures may be of a format left out here.** Step 1 logs what
  it asks for.
