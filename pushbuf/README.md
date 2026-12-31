# pushbuf/ — the pushbuffer encoder

Here you find the code every client uses to feed the GPU: it writes method headers and
data into a channel's ring, closes segments into IB entries, kicks the
channel and emits fences, plus the method sequences the clients share
(object setup, the 2D operations of the desktop, M2MF copies, the 3D
engine's state and the texture layouts). nv50.drv compiles it as 16-bit
code, nv50hal.dll and nv50gl.dll as 32-bit, nv50tool and the tests on
Linux, so the same methods reach the card whoever sends them. It is
freestanding: no OS layer and no C library. How channels and IB-mode
submission work on the card is in `docs/architecture.md` section 3 and
`docs/hw/bringup.md`. The method names come from the generated
`core/hw/nv50_{2d,3d,m2mf}.h` (`core/hw/README.md`).

## Contents

| File | What |
| --- | --- |
| `pb.h`, `pb.c` | `struct pb` over a channel's ring and IB (from api.h CHAN_CREATE's answer): `pb_begin`/`pb_begin_ni`/`pb_method1`/`pb_push` (the NV04-style header: type in bits 31-29, count 28-18, subchannel 15-13, method >> 2 in 12-2), `pb_space`, `pb_kick` (the segment into an IB entry, IB_PUT in the control page), `pb_fence`/`pb_fence_passed` (a query release of the next sequence number to the fence page), `pb_ref` (the channel's reference counter, cheaper), `pb_drop_unkicked`. Caller hooks for waiting and submitting |
| `pb_nv50.h`, `pb_nv50.c` | the per-channel object setup (`pb_nv50_hwctx`: the 2D, M2MF and 3D objects on their subchannels), 2D surfaces (pitch-linear, block-linear, a slice of a block-linear 3D level), fills, blits (also scaled and with a colour key), ROP3 and patterns, M2MF rectangle and row copies |
| `nv50_classes.h` | object classes, RAMHT handles and the composite method values the shared code emits. Subchannels are api.h's `NV50_SUBCH_*` |
| `g3d.h`, `g3d.c` | NV84_3D (class 0x8297) sequences shared by the Direct3D HAL, the OpenGL driver and the shader runner: init and constant buffers (`g3d_cb_update` sends only what changed), render targets and Z with their multisample modes, clears, shader programs, `g3d_ms_ctrl` (`MULTISAMPLE_CTRL`'s alpha to coverage and alpha to one), texture binding |
| `g3d_tex.h`, `g3d_tex.c` | textures: the block-linear layout of a 2D, cube or 3D mip chain (a 3D level's slices: `g3d_tex_level3d`, `g3d_tex_zslice`), the texture formats (`G3D_TF_*`, the block formats DXT1, DXT1_RGB, DXT3, DXT5 among them, `G3D_TF_DXT1_RGB` OpenGL's RGB DXT1 with alpha one, Mesa's row, `G3D_TF_Z32F` OpenGL 1.4's depth textures, 32-bit floats in kind 0x70 through Mesa's L32_FLOAT TIC, not the ZF32 TIC that `G3D_TIC0_Z32F` gives a Z buffer), TIC entries (texture headers) and TSC entries (samplers, `g3d_sampler.compare`, GL's function number, is the depth compare), from descriptions that name no API |
| `g3d_pal.h`, `g3d_pal.c` | 8-bit paletted textures: a palette as 256 words in the byte order of the copy the card samples (`G3D_TF_BGRA8` for Direct3D, `G3D_TF_RGBA8` for OpenGL), an index beyond a table's width reading its low bits, DirectDraw's `PALETTEENTRY`s with or without alpha, and rows of indices looked up in it (`docs/history/plans/paletted.md` 3.1) |
| `pcache.h` | the bookkeeping of a program cache for Direct3D and OpenGL: free places, the program used longest ago, the room in the code segments, a hash index |
| `tests/` | unit tests (below) |

## Rules

- **Plain C89-compatible headers** so the 16-bit driver can include them.
  The ring arithmetic is 32-bit only. In nv50.drv's small model every
  region is reached through a far pointer (`PB_FAR`), so each region has
  to fit one 64 KiB selector. The GDI pushbuffer is 64 KiB
  (`docs/toolchain.md` "The 16-bit headers").
- **One 32-bit access per GPU word** (`PB_RD32`/`PB_WR32`): the control
  area takes only 32-bit accesses, and a fence read split into two
  16-bit halves can tear. In 16-bit code they are `pb_rd32_16` and
  `pb_wr32_16`, inline assembly that does the work in ECX, saved and
  restored, so code running at interrupt time does not change the upper
  halves of the registers of the 386 code it interrupted
  (`drv16/design.md` "The GDI channel").
- The sequences were proven on the card where they first lived
  (nv50tool's fill test and the 1 h stress run for `pb_nv50.c`, the shader
  runner for `g3d.c`, the HAL's texture tests for `g3d_tex.c`, `gl-gpu
  g3d3d` for the 3D chains, `gl-gpu gdepth` for the depth textures and
  the compare). A change
  here changes what every client sends.
- Rule 2 of CLAUDE.md holds here as in `core/`: `check_portable.py` covers
  this folder, and `make watcom-check` compiles `pb.h` in nv50.drv's
  16-bit C89 mode.

## Tests

`make test` builds and runs `tests/test_*.c` on Linux:

| Test | What |
| --- | --- |
| `test_pb.c` | method header encoding and the IB entry layout against a fake channel |
| `test_pb_nv50.c` | the 2D emitters' word counts and method order, the block-linear surfaces' words (one layer, a 3D level's slice). The M2MF band copy's offsets |
| `test_g3d_cb.c`, `test_g3d_cb_update.c` | the constant-buffer sequences: buffers defined and bound once, an upload is CB_ADDR plus one non-incrementing CB_DATA. The difference upload against a model of the four buffers over random sequences |
| `test_g3d_pal.c` | the converter: both byte orders, tables of every width with every index, DirectDraw ranges with and without alpha, rows of 1 to 4096 indices at every alignment and nothing written past them |
| `test_pcache.c` | the program cache's bookkeeping against a model: 60000 random lookups of more programs than fit, no overlapping code, the oldest dropped first, all room back at the end |
| `test_g3d_tex.c` | the texture layouts (2D and cube chains, 3D chains with their slice offsets), TIC and TSC entries (the depth compare's eight functions among them) against Mesa's nv50 driver restated in its own structure, and GL's filter and wrap parameters |
