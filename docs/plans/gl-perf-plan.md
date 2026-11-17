# OpenGL performance: closing the gap to Direct3D

**Stopped after GP1 by the owner, 2026-11-17** (*"performance is
sufficient for me"*). GP1b and the later steps are not built; the plan
stays as written for a later need.

Plan, 2026-11-16 (phase 8, beside `docs/plans/opengl-plan.md`; its
section 9 set "within 20 % of the Direct3D results" for Unreal
Tournament 2003 and promised a look with the profile where the gap is
larger). Written on the host from the code, the documents and the logs
and profiles of the runs of 2026-11-16 (`tmp/g21/ut2003/`, `tmp/g18/`,
gitignored); nothing was built, run in the VM or run on a card for it.
A number is **measured** when a run on record produced it (the run is
named); a number derived here from measured ones is **inferred**; every
expected gain is **unverified** until its step's runs are in
`docs/compat.md`. Section 8 collects the unverified items with the step
that settles each.

GP0 and GP1 ran on 2026-11-16 (the VM, card B): sections 0, 2, 5, 6
and 8 are updated from their runs; sections 1, 3 and 4 stand as written
before them (section 2 says where they were wrong).

## 0. Summary

- **The gap.** Unreal Tournament 2003 demo 2206, 1024x768x32, the VM,
  card B: fly-by 196.5 to 198.9 fps with the OpenGL renderer against
  249.3 to 250.4 with Direct3D (79 %), botmatch 115.3 to 115.5 against
  130.7 to 136.5 (86 %). Per frame: 5.06 ms against 4.00 ms in the
  fly-by (1.06 ms apart), 8.66 against 7.49 ms in the botmatch (1.17 ms
  apart). Unreal Tournament 436 has no gap left (225 to 228 against 219
  to 230); Quake III, Wolfenstein and Quake 2 have no Direct3D
  counterpart.
- **The yardstick copies too.** The Direct3D HAL does not draw this
  game from vertex buffers in VRAM: the DX8 runtime keeps vertex and
  index buffers in its own system memory and the HAL copies every
  draw's vertex range into its vertex ring and sends indices inline
  (`docs/architecture.md` "Vertex streams and the vertex ring",
  `docs/ddi/runtime.md`, `hal32/d3d/draw.c copy_streams`). The
  statement in `docs/compat.md` ("Direct3D draws this game from vertex
  buffers in VRAM") is not what the code does. What the HAL does
  differently from `gl/` is cheaper copies, not no copies (section 1.5).
- **Where the ICD's time is** (the profile after ee120a1, 320 samples):
  15.6 % in glFinish's fence wait, 14.7 % in `memcpy` (a 4-byte loop),
  10.3 % in `gl/arrays.c draw`, **of which 6.3 % is one instruction: the
  read of the copy's last byte back through the write-combined mapping
  after each copy** (found here by disassembling the profile's hot
  addresses; section 1.3). The HAL has no such read and copies 64 bytes
  an iteration with SSE2.
- **What GP0 found** (2026-11-16, section 2): at 1024x768 both
  renderers are limited by the GPU (both gain a fifth or more at
  640x480, where OpenGL's glFinish wait drops from 0.92 to 0.04 ms a
  frame); Direct3D copies half the bytes (1.1 against 2.24 MiB a frame:
  73 % of its draws reuse a copy inside a DrawPrimitives2 call), at the
  same rate per byte (the BAR1 write rate under VFIO); the read-back is
  9.4 % of the fly-by and up to 41.7 % of Quake 2; ring 0 follows the
  kicks through one `GetTickCount` a batch; a kick's fence costs about
  1 %.
- **GP1 is done** (2026-11-16): no read-back after a copy. Quake 2
  +30 %, the UT2003 botmatch +10.6 %, Unreal Tournament 436 +3.7 %,
  Quake III +2.2 %, the fly-by +1.6 %; in every program the saved time
  reappears as glFinish's wait, so the four that ran are now the GPU's at
  1024x768 in the VM.
- **The plan from here**: GP1b (the clock reads, cheap), then the steps
  that change the GPU's frame: GP4 (the kick threshold and an early
  first kick: the GPU idles at each frame's start) and GP3 (bindings
  kept: 37 % more command words than the HAL's), then GP2 only if the
  profile still asks for it (its premise, a slower copy loop, did not
  hold). `GL_NV_vertex_array_range` (GP5 design, GP6 build) is the only
  way to the HAL's byte count and stays the owner's decision (section
  9, D1).
- **Not planned**: returning from glFinish before the GPU is done (not
  GL), caching copies of client arrays by hash or pointer (not safe,
  and no cheaper than the copy), a GPU index buffer (the 3D class has
  none; the gain is below 1 %).

## 1. What costs what today

### 1.1 Frame rates on record (measured)

`docs/compat.md`, runs of 2026-11-16, the VM, card B, 1024x768x32, the
driver's vsync setting off, back to back on one boot. The host
(i5-3470, 4 cores) had a load average of 1.5 to 3.8 with the owner's
capture viewer running: **not a quiet host** by `docs/testing.md` 4.3.

| Program | OpenGL before ee120a1 | OpenGL since | Direct3D |
| --- | --- | --- | --- |
| UT2003 fly-by Antalus | 133.8, 134.2, 135.8 | 196.5, 197.1, 198.9 | 249.3, 249.5, 250.4 |
| UT2003 botmatch Antalus, 12 bots | 79.2, 80.4, 81.0 | 115.3, 115.5 | 130.7, 133.2, 133.4, 136.5 |
| Unreal Tournament 436 CityIntro | 188.7, 191.4 (two units) | 225 to 228 | 218.5, 229.8 |
| Quake III 1.32 demo four | | 285 to 291 | none |
| Quake 2 demo1, full screen | | 214.4, 214.9 (G8's build) | none |
| Wolfenstein, escape1's first view | | 142 to 160 off screenshots (G10's build) | none |

Quake 2 and Wolfenstein were not run again after ee120a1.

### 1.2 What a frame holds (measured: the context's last log lines)

From `tmp/g21/ut2003/g13.dbg`, `g15.dbg`, `g17.dbg` (fly-by, identical
counts in all three) and `g16.dbg` (botmatch), each 2310 frames;
Unreal Tournament 436 from `tmp/g18/ut/g21-mt.dbg` (39884 frames).
Divided here by the frame count (K in the log is 1024).

| Per frame | UT2003 fly-by | UT2003 botmatch | UT 436 |
| --- | --- | --- | --- |
| array draws | 256.6 | 322.3 | 275.1 |
| glBegin draws | 0 | 0 | 49.2 |
| vertices in the draws' ranges | 66.5 K | 100.2 K | 2.5 K (9 a draw) |
| indices | 98.8 K | 152.7 K | 1.2 K |
| ring segments taken (4 MiB each) | 0.60 = 2.4 MiB | 0.89 = 3.6 MiB | 0.08 = 0.3 MiB |
| "KiB copied at most" | 8.1 MiB | 12.6 MiB | 0.35 MiB |
| kicks (of them after a draw) | 17.8 (15.8) | 26.8 (24.8) | 7.2 (5.2) |
| program changes | 29.4 | 76.1 | 15.3 |
| constants sent, vertex / pixel | 219.4 / 219.4 | 271.3 / 271.7 | 5.4 / 15.3 |
| glFinish calls, of them waiting | 1, 1 | 1, 1 | 1, 1 |
| waits by the ring or the swap's lead | 0 | 0 | 0 |

- **The "copied at most" figure overcounts** (found here):
  `arrays.c copy_bytes` adds `n * step + 256` for every array, while
  `raw_copy` copies arrays interleaved in one block once. The ring's
  own use (segments taken) is the 2.4 and 3.6 MiB `docs/compat.md`
  quotes; it includes the padding of each copy to 256 bytes. The bytes
  really copied are not counted anywhere (GP0).
- **Commands** (inferred): 15.8 kicks at 4096 words are at least 65 K
  words (253 KiB) of pushbuffer a fly-by frame, 252 words a draw. The
  98.8 K indices are about 49 K of them (two 16-bit indices a word).
  The rest, at least 60 words a draw, is state: `arrays.c bind` sends
  the 16 `VERTEX_ARRAY_ATTRIB` words, two words for every attribute
  without an array and seven for every array at every draw (about 60
  to 70 words with three or four arrays), then the programs, constants
  and textures where they change.

### 1.3 Where the CPU is (measured: `eipsample.py`)

Two profiles of the fly-by exist: `g10.eip` (480 samples, before
ee120a1) and `g17.eip` (320 samples, after; the run gave 196.5 fps,
5.09 ms a frame, 1 % of the samples is 51 us a frame). Both were taken
on the loaded host of 1.1. Symbolised again for this plan
(`tmp/glperf/sym.py` with `tmp/g21/gl32sym/nm.txt`, the unstripped link
of the build of g17). With 320 samples a share of 15 % has a standard
error of 2.0 points, a share of 2 % of 0.8.

| Where (g17, after ee120a1) | Samples | Share | Per frame (inferred) |
| --- | --- | --- | --- |
| nv50gl.dll, all | 169 | 52.8 % | 2.69 ms |
| `os_wait` (glFinish's fence poll) | 50 | 15.6 % | 0.79 ms |
| `memcpy` (`hal32/crt.c`, a 4-byte loop) | 47 | 14.7 % | 0.75 ms |
| `draw` (`gl/arrays.c`, with what GCC inlined) | 33 | 10.3 % | 0.52 ms |
| of `draw`: the instruction after `movzbl (%eax),%eax`, the read-back of a copy's last byte (0x6a006ae2: 15, 0x6a0078af: 5) | 20 | 6.3 % | 0.32 ms |
| `pb_submit_pending` (4 of 5 after the kick's read through BAR1) | 5 | 1.6 % | 0.08 ms, 4.5 us a kick |
| `g3d_cb_update`, `upload` (constants) | 8 | 2.5 % | 0.13 ms |
| `programs`, `get_prog`, `ff_state_init`, `lights_sorted` | 7 | 2.2 % | 0.11 ms |
| every other ICD function (one or two samples each) | 19 | 5.9 % | 0.30 ms |
| the game's modules (0x101..., 0x103..., 0x104..., 0x105..., 0x109...) | 52 | 16.3 % | |
| ring 0 (CS's low bits 0; 0xc00... and 0xc18...) | 45 | 14.1 % | |
| 0x7c0... (not identified) | 23 | 7.2 % | |
| 0x03c... (not identified) | 19 | 5.9 % | |
| 0x000... (not identified) | 14 | 4.4 % | |

- **The read-back** (new). `arrays.c` reads the last byte of every
  copy back from the ring (`(void)*(volatile u8 *)(dst + ... - 1)`, in
  `convert`, `raw_copy`, `locked_copy`; `draw.c gl_draw_vertices` does
  the same for immediate vertices, `tex.c` and `get_prog` for theirs).
  The ring is VRAM mapped write-combined through BAR1; `pushbuf/pb.c`
  records about 1.3 us for an uncached read under VFIO. 0.32 ms a frame
  over 257 draws is 1.25 us a draw: one such read a draw (inferred).
  The kick already makes the writes land: `pb_flush_writes` runs a
  locked instruction (`PB_WMB`) and a read through BAR1 before
  `IB_PUT` is written. The HAL's `vtx_copy` has no read-back
  (`hal32/d3d/vtx.h`: "drained by the kick's uncached IB_PUT write like
  any other") and is proven on the card since 2026-11-09.
- **`memcpy`**: 34 of its 47 samples stand after the load from the
  client's array, 10 after the store. At 2.4 MiB a frame (an upper
  bound, 1.2) the loop moves at most about 3.2 GB/s (inferred). The
  HAL copies with SSE2, 64 bytes an iteration (`vtx_copy`), and
  3DMark2001's high polygon test went from 73 to 134 MTriangles/s with
  the HAL's CPU changes of 2026-11-09, of which that copy was one
  (`docs/compat.md`; the copy's own share was not recorded).
- **The wait**: glFinish is called once a frame and waits every time.
  The poll is a read of the channel's control page a turn; a faster
  poll would not end the wait earlier. What the GPU still has to do
  when glFinish is called is not known: the last batch (below 4096
  words, on average half of it, about 8 of 257 draws) is too little
  for 0.79 ms if the GPU kept up until then (inferred), so either it
  does not keep up (the frame is GPU-bound at about 5 ms, which
  Direct3D's 4.0 ms a frame on the same scene speaks against) or
  something per frame is slow on the GPU's side (the swap's copy
  belongs to the next frame's wait: it is kicked after glFinish). GP0
  measures it.
- **Ring 0 rose** from 8 of 480 samples (1.7 %) before ee120a1 to 45
  of 320 (14.1 %) after. The change added 15.8 kicks a frame (3100 a
  second); a kick is a write to the control page from ring 3 and
  should not enter ring 0. Not explained; the host's load differed
  too. GP0 looks.
- **No profile of the Direct3D run exists.** How the HAL's 4.0 ms
  divide (its copies, its kicks, the runtime) is not known; the HAL's
  own profile (`Profile` 1) was not on in the runs of 1.1.

### 1.4 What `gl/` does per array draw (from the code)

`gl/arrays.c draw`, for each `glDrawRangeElements` of the game:

1. The texture coordinates' q, `gl_validate`: textures, the programs
   when `GL_D_PROG` is set (key build, a linear search of 128 cache
   entries by hash), state, constants (`g3d_cb_update` sends the words
   that differ from a shadow).
2. Per input of the vertex program: a raw copy at the client's stride
   (floats and RGBA bytes the card fetches as they are; interleaved
   arrays once), or a conversion on the CPU. Each copy takes ring
   space rounded up to 256 bytes and ends with the read-back of 1.3.
   Locked arrays (`GL_EXT_compiled_vertex_array`) are copied once a
   lock.
3. `bind`: all 16 attribute formats, a fetch disable for each unused
   attribute, address, stride and limit per array. Always sent.
4. `VERTEX_ARRAY_FLUSH`, `VERTEX_BEGIN_GL`, the indices inline less
   the range's start (SSE2, `hal32/d3d/idx.h`), `VERTEX_END_GL`.
5. `gl_draw_done`: a kick (a `REF_CNT` fence, the IB entry, the read
   through BAR1, `IB_PUT`) once the batch holds 4096 words.

glFinish kicks and polls the last fence; the swap queues a 2D copy of
the back buffer to the desktop and kicks; the swap's lead (two frames)
never waits because glFinish has drained everything.

### 1.5 What the Direct3D HAL does for the same game (from the code)

`hal32/d3d/draw.c`, `hal32/d3d/vtx.h`, `docs/architecture.md`:

- Vertices: copied, like `gl/`. `d3d_draw8` copies each stream's
  vertex range into the HAL's ring (16 MiB, four segments, the same
  design `gl/` took over). There is no vertex buffer in VRAM: caps
  0x00810800 buffers live in the runtime's system memory and the HAL
  is told of no Lock (`docs/ddi/runtime.md`, open question 19).
- The copy is `vtx_copy` (SSE2, four 16-byte stores an iteration, no
  read-back), each stream aligned to 16 bytes, one ring allocation a
  draw.
- A copy made earlier **in the same DrawPrimitives2 call** is used
  again (`vtx_cache`, 16 entries), because the application cannot
  write the source while the runtime is inside the call. GL has no
  such bracket except the locked arrays.
- `binding_kept`: a draw whose streams, layout and program are the
  ones bound sends no binding. `VERTEX_ARRAY_FLUSH` only after a copy.
- Indices inline, as in `gl/`. One kick a DrawPrimitives2 call
  (`d3d_draw_flush`), which the runtime fills with several draws.
- No wait at the frame's end: the flip is queued and the CPU may be
  two frames ahead (`hal32/flip.c FLIP_LEAD`). The OpenGL renderer of
  this game asks for the wait itself (glFinish).
- A flip in full screen where `gl/` copies the back buffer.

Mesa's nv50 driver (`ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_vbo.c`)
does the same for user arrays: `nv50_update_user_vbufs` uploads each
user buffer's range for every draw into scratch memory
(`nouveau_scratch_data`), sets `vbo_dirty` and flushes the vertex
fetch; draws that pick few vertices from a large array are pushed
inline instead (`vbo_push_hint`, `nv50_push.c`). It caches nothing
across draws. For an index buffer in a resource it points an IB entry
at the buffer (`nouveau_pushbuf_data`): the 3D class has no index
buffer binding, indices always pass through the FIFO.

## 2. The gap, itemised (measured by GP0, 2026-11-16)

Written again from GP0's runs (`docs/compat.md`, "OpenGL against
Direct3D: where the time goes"): the VM, card B, the UT2003 demo's
fly-by, one boot, the counters' build (`p8: gl: the counters ...`) and
the installed HAL; profiles by `eipsample.py` at 100 samples a second
(1600 for OpenGL, 1800 for Direct3D), the HAL's `Profile` 1 for a
Direct3D run, the guest's modules by `modlist.exe`. The host ran the
owner's capture viewer (ffplay, about 45 % of a core): load 1.0 to 2.2,
not a quiet host; renderers and builds alternated run by run.

**The frame is the GPU's at 1024x768, the CPU's at 640x480.**

| | 1024x768 | 640x480 |
| --- | --- | --- |
| OpenGL, fps (three runs) | 196.7, 197.7, 197.7 | 250.7, 256.2, 251.7 |
| Direct3D, fps | 249.8, 248.6, 249.7 | 302.0, 296.5, 307.0 |
| OpenGL against Direct3D | 79 % (5.07 against 4.01 ms) | 84 % (3.95 against 3.31 ms) |
| OpenGL: glFinish's wait a frame | 0.92 ms | 0.04 ms |
| OpenGL: kicked and not done when glFinish is called | 6.1 batches, 26.2 of the frame's 77.8 thousand words | 0.1 batches, 0.5 thousand words |
| Direct3D: the HAL's waits for the GPU (pushbuffer room, the flip) | 0.48 to 0.66 ms a frame | |

Both renderers are limited by the GPU at 1024x768 (the boot clocks,
`docs/environment.md` 5.18): each gains a fifth or more at 640x480, and
at 1024x768 OpenGL's GPU is a third of a frame behind when glFinish is
called while at 640x480 it has kept up. With glFinish once a frame the
GPU also idles at every frame's start, from glFinish's return until the
next frame's first kick (the game's work before its first draw and the
first 4096 words); the HAL keeps the GPU two frames ahead
(`FLIP_LEAD`). At 640x480 the gap is CPU time: 0.64 ms a frame.

**What each side spends a frame** (the profile's shares of a 5.14 ms
OpenGL frame and a 4.06 ms Direct3D frame, the sampled runs' rates; the
HAL's own lines for its counts):

| Item | OpenGL | Direct3D |
| --- | --- | --- |
| vertex bytes copied through BAR1 | 2.24 MiB (2293 KiB raw; the ring handed out 2415 KiB with the 256-byte alignment) | 1.02 to 1.34 MB (the HAL's `Profile`; 1.12 MB over the whole context) |
| why the bytes differ | every draw copies its range | 73 % of the draws (141 to 192 of 203 to 259) take a copy an earlier draw of the same DrawPrimitives2 call made |
| the copy loop | `memcpy` 17.8 % = 0.91 ms (2.6 GB/s) | the SSE2 loop in `prepare` 9.9 % = 0.40 ms (about 2.9 GB/s) |
| the read-back after each copy | 9.4 % = 0.48 ms (one instruction, about 1.9 us a draw) | none |
| constants | 6.5 % = 0.33 ms | 7.2 % = 0.29 ms |
| command words (thousands) | 77.8 (303 a draw; indices 49.4, state 28.4) | 56.7 (227 KB over the context; indices 40.9, state 15.8) |
| kicks | 17.8 (15.8 after a draw) | 6.7 to 7.0 |
| bindings | all 16 attribute formats and every array's address at every draw, `VERTEX_ARRAY_FLUSH` at every draw | 135 to 185 of 203 to 259 draws keep the binding |
| waiting for the GPU | glFinish 16.9 % = 0.87 ms | pushbuffer room 7.3 %, fences 5.3 % = 0.51 ms |
| ring 0 | 6.8 % = 0.35 ms (follows the kicks: below) | 5.2 % = 0.21 ms |
| the game (engine, core, renderer, C runtime) | 30.0 % = 1.54 ms | 42.0 % = 1.70 ms |
| OPENGL32.DLL's dispatch | 0.4 % | |

- **The copies run at the same rate on both sides**: about 2.6 and 2.9
  GB/s, what BAR1's write-combined path gives under VFIO
  (`docs/environment.md` 5.18: 2.9 GB/s). An SSE2 loop for `gl/` (GP2)
  would win little; the difference is the bytes, and those differ
  because the DrawPrimitives2 call is a bracket inside which the
  runtime's buffers cannot change. GL has no such bracket for client
  arrays (O7 stays rejected); only a vertex array range (GP5, GP6) or
  the game's compiled vertex arrays would close it, and UT2003 names
  none of the latter.
- **The read-back is the largest CPU item that can go**: 9.4 % here,
  13.8 % of Unreal Tournament 436's intro, 10.8 % of Quake III's demo
  four, 41.7 % of Quake 2's demo1 (one a glEnd, 1321 a frame). GP1.
- **Ring 0 follows the kicks because of a clock read**: its samples are
  VMM's PIT reads (port 0x43, 0x40) and interrupt returns, no interrupt
  comes from the card (0 on the host over 5 s of the fly-by), and the
  share falls from 6.8 % to 1.9 % when the ICD asks the driver's
  anisotropy setting every 64 batches instead of once a batch (an
  experiment build; `gl32/vxd.c` `glv_settings` calls `GetTickCount`
  each time, which in this VM reads the PIT: about 14 us a call,
  inferred), and to 1.7 % with 2.6 kicks a frame (`GL_KICK_WORDS`
  65536). At 1024x768 the experiment's frame rate does not move (197.6,
  196.9 against 198.1, 199.1): the time comes back as glFinish's wait.
  Quake III, Quake 2 and Unreal Tournament 436 spend 17 %, 25 % and 6 %
  in another PIT routine of VMM that UT2003's runs never enter, the
  games' own clocks by all appearance (not traced).
- **A kick's fence costs about 1 %**: a build whose kicks inside a frame
  carry no `REF_CNT` (an experiment) ran 200.9 and 201.2 against 198.1
  and 199.1. Fewer kicks lose: 65536 words a batch ran 147.7 and 149.5
  (the GPU gets the frame late and glFinish waits 2.77 ms).
- **The rest of the 1.06 ms at 1024x768** is the GPU's: the GPU idle at
  each frame's start, and more work for it: 37 % more command words
  (state 28.4 thousand words a frame against 15.8), `VERTEX_ARRAY_FLUSH`
  at every draw. Not separated; GP4 and GP3 measure it.

**Recoverable, by step** (gains unverified until the step's runs):

| Item | OpenGL now | Step | Expected |
| --- | --- | --- | --- |
| the read-back | 0.48 ms of CPU (UT2003), 1.46 ms (Quake 2) | GP1 | the CPU-bound runs (640x480, Quake 2, Unreal Tournament 436) faster; the GPU-bound fly-by little |
| `GetTickCount` once a batch, three or four times a swap | 0.25 ms of CPU, inferred | GP1b (new) | CPU-bound runs; nothing at 1024x768 |
| the GPU idle at each frame's start, the kick threshold | not measured directly | GP4 | the GPU-bound fly-by |
| state words and fetch flushes | 12.6 thousand words a frame more than the HAL's | GP3 | the GPU-bound fly-by, a part |
| the copy's bytes | 2.24 MiB against 1.1 MB | GP5, GP6 (vertex array range, D1) | CPU-bound runs; the GPU's fetch unchanged |
| the copy loop | 0.91 ms at the BAR1 write rate | GP2 | little |

**The order changes** (2026-11-16): GP1, then GP1b (new: the clock reads,
cheap), then GP4 before GP3, both for the GPU-bound frame, and GP2
last of the four. Reasons: the fly-by at 1024x768 is the GPU's, so the
steps that change what the GPU does or when it starts (GP4, GP3) are
the ones that can move it; the copy loop already runs at the BAR1 write
rate, so GP2's case (an SSE2 loop) is weak; GP1b is a few lines. GP4a
compares with Direct3D after GP3 as planned.

## 3. Options

Gains are for the UT2003 fly-by unless said, in per cent of the frame
time (5.09 ms); all **unverified**.

| # | Option | Expected gain | Risk | GL correctness |
| --- | --- | --- | --- | --- |
| O1 | No read-back after a ring copy; the kick's barrier and read stay | 6 % (the 20 samples); more for programs with many small draws (section 4) | low: the HAL's way since 2026-11-09. A copy must still be in the ring before the kick that draws from it, which the kick's `PB_WMB` gives | none touched |
| O2 | The HAL's `vtx_copy` for raw copies and immediate vertices (the header moved where both include it, as `idx.h` is shared) | 4 to 7 % (a third to a half of `memcpy`) | low. `gl/` builds with GCC and MinGW only (not rule 2's Watcom set); the ring pointer is 256-byte aligned already | none touched |
| O3 | Bindings kept: a shadow of the 16 attribute formats and of the fetch enables; only what differs is sent. With O6, addresses kept too | 1 to 3 % of CPU; 10 to 25 % fewer command words (fewer kicks, less for the GPU's FIFO) | low to medium: the shadow must be dropped wherever the channel's state is not `gl/`'s own (context switch, `gl_fb_bind`, lost channel, the immediate path's `vb_imm`) | none touched |
| O4 | The kick threshold: 1024, 2048, 4096, 8192 words compared; ring bytes counted into it | 0 to 5 % (a shorter tail in glFinish) against 4.5 us a kick | low; a value per measurement, not per program | none: when work is handed over is the driver's |
| O5 | Reuse of locked arrays beyond the rule (Quake III: colours and texture coordinates change after the lock and are copied per stage) | none for UT2003 (it names no compiled vertex arrays). Quake III: unknown until its profile (GP0) | medium | the extension allows reuse only of arrays enabled at the lock, inside the locked range, until the unlock; arrays set after the lock are not locked. Nothing beyond today's rule is legal |
| O6 | `GL_NV_vertex_array_range` with `wglAllocateMemoryNV`/`wglFreeMemoryNV`, `glVertexArrayRangeNV`, `glFlushVertexArrayRangeNV`: the game writes its vertices into VRAM the card fetches from; no copy, no ring space, stable addresses | up to 15 to 20 % of the CPU's frame (copy, read-back, ring bookkeeping) if all of the game's streams go there; then the GPU decides | high: new memory semantics, a mapping of 20 to 32 MiB of BAR1 into the process, lifetime against fences, the vertex fetch's cache, rule 1's scenes; section 3.1 | the extension moves the synchronisation to the application: data in the range must not be rewritten while the GL may read it, the application waits with glFlushVertexArrayRangeNV or glFinish. Arrays outside the range, or in a format the card cannot fetch, must still draw right (copied as today) |
| O7 | A cache of copies of unchanged client arrays (by pointer and generation, or by a hash of the data) | the copy's share on hits | not acceptable | client arrays may change between any two draws without a call; a pointer tells nothing, and a hash that is safe reads every byte, which costs what the copy costs. Mesa does not do it either. **Rejected** |
| O8 | Indices out of the pushbuffer (an IB entry pointing at index data, Mesa's `nouveau_pushbuf_data`) | below 1 %: 99 K indices are 0.2 MiB a frame against 2.4 MiB of vertices, and they still pass through the FIFO word by word | medium | client indices would have to be copied somewhere anyway. **Not planned** |
| O9 | A flip instead of the swap's copy in full screen | unknown (GPU time only; one 3 MiB copy a frame) | high: `opengl-plan.md` 4.6 chose the copy for windows, clipping and the desktop's surface | none. **Not planned here**; GP0's wait times say whether it would matter |
| O10 | glFinish returning before the GPU is done | the whole wait, 15 % | none technically | **not GL**: glFinish returns when all prior commands are complete. `docs/open-points.md` leaves it; so does this plan |
| O11 | State, program and constant paths: the program cache as a hash table and at the HAL's 160 entries, constants not rebuilt when only an unused matrix changed, `gl_caps_has_ext` out of the draw path | 1 to 3 %; fewer stalls where the cache resets (botmatch: once in 2310 frames, twice in 73938) | low | none |
| O12 | Small draws pushed inline instead of copied (Mesa's `vbo_push_hint`: indices that pick few vertices from a wide range) | unknown; for programs with wide ranges and few indices | medium: a second vertex path | none |

### 3.1 `GL_NV_vertex_array_range`, what it would take

Not designed here; GP5 is the design. What is known:

- The game names `GL_NV_vertex_array_range` with its four functions
  (and `GL_NV_vertex_array_range2`, ATI's and Apple's buffers; no
  `GL_NV_fence`, no ARB buffer objects), treats it as optional
  ("Couldn't allocate AGP memory - turning off support for
  GL_NV_vertex_array_range") and asks for `VARSize` megabytes (32 in
  the owner's ini, 20 in the benchmark's detail files).
  (`docs/compat.md`, read from the binary's strings; how it uses the
  memory, as a stream it refills or as a store of static meshes, is
  not known.)
- Memory: `wglAllocateMemoryNV` would return the CPU mapping of a VRAM
  buffer (`gl_os.bo_alloc` with `GL_BO_CPU`, as the vertex ring is).
  The mapping is write-combined: a program that reads its vertices
  back from it reads at about 1.3 us a read under VFIO. Whether the
  VxD can map another 32 MiB of BAR1 for a process is not checked.
- Drawing: an enabled array inside the range in a format the card
  fetches (`arrays.c raw_fmt`) is bound at its own address; every
  other array is copied as today. `VERTEX_ARRAY_FLUSH` stays before
  every draw (the fetch keeps data across draws, `docs/hw/3d.md`).
- Synchronisation is the application's, by the extension. The driver's
  part: `glFlushVertexArrayRangeNV` and `wglFreeMemoryNV` wait for the
  fence of the last draw that read the range; a process that dies is
  cleaned up by `BO_OWN`.
- Rule 1: the extension string and the functions only with a passing
  `gl-gpu` scene and `gltest` case (a draw from the range, a draw with
  one array outside it, rewriting after the flush, freeing while
  queued).
- `opengl-plan.md` 5.2 offers a vertex-buffer extension "only if a
  game refuses without". Offering it for speed is a change of that
  rule: the owner's decision (D1).
- It goes past the yardstick: the HAL has no such path. If GP1 to GP4
  bring the fly-by to Direct3D's rate, GP6 is for a lead, not for the
  gap.

## 4. Which game each option helps (inferred from how each draws)

| Option | UT2003 | Quake III | UT 436 | Wolfenstein | Quake 2 |
| --- | --- | --- | --- | --- | --- |
| How it draws | 257 to 322 large array draws a frame, client arrays, glFinish a frame | locked arrays, several draws a surface; glFinish a frame | 275 array draws of 9 vertices and 49 glBegin draws a frame; glFinish a frame | Quake III's engine | glBegin/glEnd only (version 3.14 enables no arrays) |
| O1 no read-back | yes (6 %) | yes: one read a copy, and unlocked colour and texture arrays are copied per stage | yes: 324 draws a frame are about 0.4 ms of 4.4 (9 %, unverified) | yes | yes: one read per glEnd; its draw count a frame is not on record |
| O2 SSE2 copy | yes | yes | little (9 vertices a draw) | yes | little (small draws) |
| O3 bindings kept | yes | yes | yes (many small draws: most of a draw's words are the binding) | yes | no (the immediate path binds once, `vb_imm`) |
| O4 kick threshold | yes | yes | yes | yes | perhaps (no glFinish seen in its log; not checked) |
| O6 vertex array range | yes, the only one that names it | no | no (the 436 renderer's strings: `docs/compat.md`) | no | no |
| O11 state paths | yes (29 to 76 program changes a frame) | yes | yes | yes | yes |

Gate figures of `opengl-plan.md` (120 fps for the first group, 60 for
the added games, UT2003 within 20 % of Direct3D) are met or nearly met
today (the fly-by is at 79 %); this plan is about the gap, and no step
may lower another program's rate (GP1 to GP4 each run all five).

## 5. Measurement method

- **Runs**: `docs/testing.md` 4.3 and the memory of 2026-11-10: a
  quiet host (no capture viewer window, `capview --no-window`, no
  build running; `/proc/loadavg` below 0.5 written beside each
  result), the builds to compare back to back on one boot, three runs
  each, the old build again at the end. Host load moved game scores by
  5 to 12 %; a step's gain below 3 % is not claimed from frame rates
  but from the profile and the counters.
- **Programs and their figures**: UT2003 fly-by and botmatch
  (`tmp/g21/ut2003/run.sh`, the benchmark's own average; no
  screenshots during a timed run, they cost frames), with the OpenGL
  and the Direct3D renderer on the same build; Unreal Tournament 436
  `timedemo 1` CityIntro, second loop; Quake III 1.32 `timedemo 1`,
  `demo four`; Quake 2 `timedemo 1`, `map demo1.dm2`; Wolfenstein has
  no demo: `cg_drawFPS` at escape1's first view, a check for
  regressions only.
- **The profile**: `tools/vm/eipsample.py` over the middle of a run,
  at least 1000 samples, with `--out` kept and the unstripped link of
  the same build for the names. The fly-by is 77 s of game time at the
  benchmark's fixed step, 2310 frames, about 12 s with OpenGL and 9 s
  with Direct3D (not 77 s: GP0's first profile sampled the idle desktop
  after the game had ended); so the sampling starts at a debugcon line
  (the ICD's 512th swap, the HAL's first "flips: 600") at 100 samples a
  second (the monitor keeps up; the sampled runs lose about 2 %), and
  runs are added up. Quake III's and Quake 2's demos are 4.5 and 2.5 s:
  several runs each. `tools/win98/modlist` gives the guest's modules. A share is quoted with its sample count. Hot addresses are
  disassembled (`i686-w64-mingw32-objdump -d` of the unstripped DLL)
  before a function's share is given a cause: section 1.3's read-back
  was invisible at function level.
- **The counters**: the context's last log lines (draws, vertices,
  indices, kicks, segments, waits), extended by GP0. They are the
  check that a change did what it claims (bytes copied, words sent,
  kicks, microseconds waited) when the frame rate moves less than the
  host's noise.
- **The card and the i3**: every step's `gl-gpu` scenes run on the
  card on Linux (`make hw-test`, the lead's, with the card free); the
  i3 gets the final build once (gate 8.9's runs), not every step.
- **Where results go**: `docs/compat.md` (the game's section, a row a
  build), counters and method changes into `docs/testing.md`, a
  finding about the card (the read-back, the fetch) into
  `docs/hw/3d.md`.

## 6. Steps

Each step is one or a few commits (`p8: gl: ...`), each with its
check. The rows stand in the order GP0 set (section 2, 2026-11-16): GP1,
GP1b, GP4, GP3, GP2, then the decision GP4a. Every step from GP1 on: `make test`, `gl-gpu` on the card,
`gltest` in the VM with 0 failures, then the runs of section 5 for all
five programs, old build against new. A step whose gain is not seen
is recorded as such and stays only if it costs nothing.

| # | Step | Check |
| --- | --- | --- |
| GP0 | Measure before changing. (a) Counters: bytes really copied (raw, converted, locked, immediate), command words sent, microseconds in each wait site (`gl_os.time_us` around `os.wait`), the pending words at glFinish, in the context's last lines; fix "copied at most". (b) A profile of 1000 samples or more of the fly-by with OpenGL and one with Direct3D on the same quiet boot, and the HAL's `Profile` 1 lines for the Direct3D run (bytes copied, copies reused, bindings kept, kicks a frame). (c) Profiles of Quake III `demo four`, Unreal Tournament 436 and Quake 2 demo1. (d) The fly-by at 640x480 with both renderers: if the frame rate rises, the GPU limits the frame at 1024x768. (e) Ring 0's 14 %: the same profile with addresses grouped by 4 KiB; whether it follows the kick count (a build with `GL_KICK_WORDS` 65536 as the comparison) | `make test` (the counters in `gl/tests`); the tables in `docs/compat.md`; section 2 of this plan rewritten from them, the order of GP1 to GP6 confirmed or changed |
| GP1 | The read-back after a copy goes (`arrays.c convert`, `raw_copy`, `locked_copy`; `draw.c gl_draw_vertices`), with the reason at `pb_flush_writes` named in the comment. `tex.c` and `get_prog` keep theirs (not per draw) unless GP0 shows them | A host test that the fake channel sees the copy complete at the kick (it does today); `gl-gpu` all scenes and its `arrays` and `cva` groups 20 times in a loop on the card (a missing vertex would show as a wrong pixel); `gltest`; a ten-minute botmatch and Quake III's demo loop without a wrong frame in the screenshots. Expected: the 6.3 % gone from the profile, the fly-by at about 208 fps (unverified) |
| GP1b | (New, from GP0 (e).) The clock reads of `gl32/`: `glv_settings` asks `GetTickCount` at every batch's first textured draw, the swap three or four times; in the VM each is a PIT read in VMM (about 14 us). The setting's age by a cheaper clock (rdtsc, calibrated against `QueryPerformanceCounter` once, as `hal32/prof.c` does) or every N batches; the swap's reads where they are not needed | Ring 0's share in the fly-by's profile (6.8 % with GP0's build, 1.9 % with the experiment); the anisotropy scenes (`gltest aniso:forced`) as the setting must still arrive within 250 ms; the runs of section 5. Expected: CPU-bound runs a few per cent (unverified) |
| GP4 | The kick threshold from GP0's wait times: 1024, 2048, 4096, 8192 words, and ring bytes as a second trigger, compared on the five programs; since GP0 also an early first kick of a frame (the GPU is idle after glFinish and the swap: the first draws go at once), and the fence: a kick inside a frame without `REF_CNT` ran 1.3 % faster (an experiment), so only the kicks whose fence something waits for need one | The table in `docs/compat.md`; the value with its reason in `gl_int.h`; `docs/open-points.md`'s item closed |
| GP3 | Bindings kept: the shadow of the attribute formats and fetch enables, dropped at every place the channel's state changes hands | A host test per drop point (context switch, drawable change, an immediate draw between two array draws, a program with other inputs); `gl-gpu arrays mtex`; command words a draw in the counters. Expected: 10 to 25 % fewer words, 1 to 3 % of the frame (unverified) |
| GP2 | `vtx_copy` for the raw copies, the locked copies and the immediate vertices; the header where `gl/` and the HAL both include it (`pushbuf/`), `hal32/tests/test_vtx.c` following | `make test`, `make win98`; the HAL's gates (`d3dtest`, `d3d8test`) for the moved header; `memcpy`'s share in the profile and the copied bytes a second. Expected since GP0: little (the 4-byte loop already moves 2.6 GB/s, the HAL's SSE2 loop about 2.9 GB/s: the BAR1 write rate under VFIO bounds both); tried on the i3 too, where the bound may lie elsewhere; dropped if the profile does not move (unverified) |
| GP4a | Decision point. The fly-by and the botmatch against Direct3D on the final build of GP1 to GP4, three runs each on a quiet host. Within 5 %: GP5 and GP6 wait for the owner (D1). Otherwise GP0's profiles of both renderers are compared again and this plan is extended before more is built | The rows in `docs/compat.md`; a note to the owner |
| GP5 | Design of `GL_NV_vertex_array_range` (section 3.1) as an addition to `opengl-plan.md`: the allocation hook in `gl_os.h`, how much BAR1 a process may map (the VxD's limits, read and then tried with a tool), the draw path, the fences, the scenes; what the game does with the memory, from a census run with the extension offered behind `GL_OPT_EXT_TEST` | The design reviewed; U-items settled or listed; only after D1 |
| GP6 | `GL_NV_vertex_array_range` built; its caps row in its own commit after the card and the guest pass (rule 1) | `gl-gpu var`, `gltest var`; UT2003's log line that it uses the extension; the runs of section 5; a played match (memory the game rewrites while the GPU reads would show as flickering geometry) |
| GP7 | O11's items that GP0's profiles show above 1 % each | per item, a counter or the profile |

**Status** (2026-11-16):

- **GP0 done**: the counters (6468cfb, 9af3bc4; `gl/tests/test_gl_stat.c`),
  `tools/win98/modlist` (591738a), the tables in `docs/compat.md` ("OpenGL
  against Direct3D: where the time goes"), section 2 rewritten, the
  order changed (GP1b added, GP4 and GP3 before GP2). Profiles: 1600
  (OpenGL) and 1800 (Direct3D) samples of the fly-by, 1200 of Quake III,
  1200 of Unreal Tournament 436, 1120 of Quake 2. Not done: Wolfenstein
  (no demo); a quiet host (the owner's capture viewer ran).
- **GP1 done** (3805ac5): `test_gl_arrays` `copied_at_kick`; on card B
  `gl-gpu` twice (2954 checks) and `arrays cva basic light` 20 times, 0
  failures (Linux maps BAR1 uncached, so this checks the draw path
  without the read); in the VM `gltest` 1168 and 1169 (16 bpp) checks
  and `arrays cva basic light` ten times, 0 failures; a ten-minute
  botmatch and Quake III's demo loop (twelve runs) without a wrong
  frame in the screenshots, the games' runs of `docs/compat.md`. Frame rates in section 0. P2
  stays open for the i3.

## 7. Risks

- **The GPU is the limit and CPU gains vanish into glFinish.** Then
  GP1 to GP3 show in the counters and in other programs but not in the
  fly-by; GP0 (d) says so before anything is built. What remains then
  is the GPU's side: command volume (GP3), the swap's copy (O9).
- **A copy not in the ring when the GPU fetches it** (GP1). The
  read-back was put in for a reason the comments give ("the copy lands
  before the kick's write"); the kick has its own barrier and the HAL
  runs without. The card decides, not the VM alone: under VFIO the
  guest writes the same BAR1, but timing differs on the i3.
- **A stale binding** (GP3): a wrong picture only in one program's
  rare state. Every drop point gets a host test; the shadow is dropped
  rather than trusted wherever in doubt.
- **The host's noise** hides gains of a few per cent: section 5's
  counters and sample counts, not single frame rates.
- **The vertex array range** (GP6): a game written for NVIDIA's AGP
  memory may rely on behaviour the extension does not promise;
  reading the memory back is slow here; 32 MiB of BAR1 per process may
  not map. GP5 settles what can be settled before code.
- **Other work on `gl/`**: gate 8.9 and the i3 runs are open; these
  steps touch `arrays.c`, `draw.c` and `context.c`, which the gate's
  runs use. GP1 to GP4 land before the i3 kit is built, or after the
  gate, not between its runs.

## 8. Unverified, and what settles each

| # | Item | Settled by |
| --- | --- | --- |
| P1 | Every "expected gain" in sections 0, 2, 3, 4 and 6 | the step's own runs |
| P2 | The read-back is redundant on the card (the kick's barrier is enough for vertex data, as for the HAL) | GP1's loops on the card and the i3 |
| P3 | One read-back a draw at about 1.3 us (0.32 ms over 257 draws); 4.5 us a kick (from 5 samples) | **Settled by GP0**: 150 of 1600 samples at the read-back's instruction, 0.48 ms a frame, about 1.9 us a draw; `pb_submit_pending` 6 samples (0.4 %), about 1 us a kick |
| P4 | 2.4 MiB a frame is close to the bytes copied (it is ring space, with padding) | **Settled by GP0 (a)**: 2293 KiB copied, 2415 KiB of ring handed out a frame |
| P5 | At least 60 state words a draw, 49 K index words a frame | **Settled by GP0 (a)**: 77.8 thousand words a frame, 49.4 thousand of them indices, 111 state words a draw |
| P6 | Whether the fly-by is CPU- or GPU-bound with either renderer; what glFinish's 0.79 ms waits for | **Settled by GP0 (a), (d)**: both GPU-bound at 1024x768, CPU-bound at 640x480; glFinish waits for 6.1 kicked batches (26.2 thousand words) and the last 2 K (section 2) |
| P7 | Why ring 0's share rose to 14 % with the kicks | **Settled by GP0 (e)**: `GetTickCount` once a batch (the anisotropy setting's age), a PIT read in this VM; 6.8 % now, 1.9 % with the question every 64 batches (section 2). The 14 % of g17 came from a busier host |
| P8 | What the modules at 0x7c0..., 0x03c... and 0x000... are (17.5 % together; `OPENGL32.DLL`'s dispatch is a guess for the first) | **Settled by GP0 (b)** (`modlist.exe`): MSVCR70.DLL (the game's C runtime), OPENGLDRV.DLL (the game's renderer), D3D8.DLL (loaded under OpenGL too) and 16-bit code; `OPENGL32.DLL` 0.4 % |
| P9 | How the Direct3D run's 4.0 ms divide; how many draws a DrawPrimitives2 call holds and how often a copy is reused there | **Settled by GP0 (b)**: 3.0 to 3.4 calls a frame, 68 to 76 draws a call, 73 % of the draws reuse a copy (section 2) |
| P10 | Quake III, Wolfenstein and Quake 2: where their time goes; Quake 2's draws a frame; whether Quake 2 calls glFinish | **Settled by GP0 (c)** for Quake III and Quake 2 (`docs/compat.md`): Quake III GPU-bound (29 % in glFinish, three quarters of the frame's words not done when it is called), Quake 2 CPU-bound (1321 glBegin draws a frame, 42 % in their read-backs, glFinish once a frame, 10 % waiting). Wolfenstein not profiled (no demo) |
| P11 | Unreal Tournament 436: 9 % in read-backs | **Settled by GP0 (c)**: 14.6 % |
| P12 | How UT2003 uses vertex array range memory; whether 20 to 32 MiB of BAR1 map into a process; whether it reads the memory back | GP5 |
| P13 | The equal counts of vertex and pixel constant uploads in UT2003 (219.4 a frame each): coincidence or coupling | GP7 |

## 9. For the owner

- **D1: `GL_NV_vertex_array_range` for speed.** `opengl-plan.md` 5.2
  and G21 offer a vertex-buffer extension only if a game refuses to
  run without one; Unreal Tournament 2003 runs without. Building it
  for performance changes that rule and is the largest and riskiest
  step here. Recommendation: decide after GP4a, with the numbers; if
  the fly-by is then within a few per cent of Direct3D, leave it out
  of phase 8.
- **D2: when.** Gate 8.9 still needs the owner's look and the i3. GP0
  to GP4 can run before the i3 kit is built (the kit then carries
  them) or after the gate. Recommendation: GP0 and GP1 now (GP1 is a
  deletion the HAL already lives by), the rest before the kit if the
  VM is free.
- **For the record, no decision asked**: glFinish stays GL's (no early
  return); `docs/compat.md`'s sentence about Direct3D's vertex buffers
  in VRAM is corrected with GP0's rows.

## 10. Sources read for this plan

- Code: `gl/arrays.c`, `draw.c`, `hwstate.c`, `context.c`, `fb.c`,
  `tex.c` (the kick and wait sites), `gl_int.h`, `gl_drv.h`,
  `gl_os.h`; `gl32/vxd.c`, `gl32/icd.c` (the swap's lead);
  `pushbuf/pb.c`, `pb.h`; `hal32/d3d/draw.c`, `vtx.h`, `hw.c`;
  `hal32/crt.c` (`memcpy`); `tools/vm/eipsample.py`.
- Documents: `docs/compat.md` (the UT2003, Unreal Tournament, Quake
  III, Quake 2 and Wolfenstein sections), `docs/architecture.md`
  (sections 11 and "Vertex streams and the vertex ring"),
  `docs/ddi/runtime.md`, `docs/open-points.md`,
  `docs/plans/opengl-plan.md` (4.5, 5.2, 9), `docs/testing.md` 4.3.
- Logs and profiles (gitignored): `tmp/g21/ut2003/g10.eip`, `g17.eip`,
  `g13`/`g15`/`g16`/`g17.dbg`, the `.bench` and `.load` files,
  `run.sh`; `tmp/g21/gl32sym/` (the unstripped DLL and its `nm`);
  `tmp/g18/ut/g21-mt.dbg`. The symbolising script of this plan:
  `tmp/glperf/sym.py`.
- Reference: Mesa's nv50 driver, `ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_vbo.c`
  (`nv50_update_user_vbufs`, `vbo_push_hint`, the index paths).
