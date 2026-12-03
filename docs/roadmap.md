# Roadmap

Where nv50-legacy goes after its first release, 0.9.0, in four items.
Each says its goal, what "done" means and what is not planned. This page
is for contributors and users who want to know what comes next; the
single list of known open items is `docs/open-points.md`, the design the
items build on is `docs/design.md`, and how the project got here (the
phases, the tracks and the decisions on their order) is
`docs/history.md`.

## 1. Stabilisation and compatibility

**Goal.** The driver works on more games, more PCs and more screens than
the two reference machines and the tested titles (`docs/compat.md`,
`RELEASE-NOTES.md`), and what users report gets fixed.

**Done means.** Never quite done: the work list is
`docs/open-points.md`. An item closes when its fact is in the reference
document and a test or a game run shows it; every fix keeps the
regression gates green (`docs/testing.md`).

**Not planned.** Shader models 2.0 and 3.0 and the rest of the DirectX 9
driver interface; reclocking (the card stays at its boot clocks);
multi-monitor beyond clone mode, TV-out, video decode, power management
(`docs/design.md` "Goals and scope").

## 2. Full OpenGL 1.1, with acceptable exceptions

**Goal.** The ICD implements all of OpenGL 1.1 that games and tools of
the Windows 98 era can use, not only the subset the target games call,
and the OpenGL gates pass.

**State: OpenGL 1.1 is complete**, with the exceptions below, and in
`main` (the plan, executed: `docs/history/plans/gl11-plan.md`; the
decisions: `docs/history.md` 2026-11-21 and the owner's sign-off of
2026-11-25). Every one of the 336 GL 1.1 entries is implemented:
display lists and the attribute stacks (`gl/design.md` section 7); the
pixel paths with the raster position, the texture entries with 1D
textures, stipples, logic operations, edge flags, wide and smooth
primitives, two-sided lighting and the position's w, evaluators,
selection and feedback on the CPU vertex pipeline (sections 2 and 5);
`glGet` and `glIsEnabled` for every name of GL 1.1's state tables
(section 10); every limit reported after its scene passed on the card
and in the guest. The **exceptions** (section 12): colour-index
rendering (no colour-index pixel format; the state is kept and
answered), the accumulation buffer (no pixel format has one),
`glMaterial` inside `glBegin`/`glEnd`, texture borders (accepted, the
border texels dropped), pixel rectangles not textured by the program's
units and their depth and stencil forms written by the CPU. Section 12
also lists the other deviations and known limits. The demos and the
NeHe lessons rerun on the completed ICD call no stub (`docs/compat.md`
"Demos and the NeHe lessons in the VM: first runs"). Nothing of GL 1.1
remains beyond these exceptions; what is still open is in
`docs/open-points.md`, "OpenGL".

**Beyond 1.1.** The owner's rule: a later GL version is taken up only
when the previous one is complete, and only if games or the driver gain
from it. None of the programs tried asks for more than GL 1.1 and the
extensions already reported; the only wishes seen are
`GL_EXT_fog_coord` (NeHe lesson 41) and `GL_ARB_multisample` (lesson
46).
The owner approved OpenGL 1.2.1 and then 1.3 under that rule (the plan,
executed: `docs/history/plans/gl13-plan.md`), and OpenGL 1.4 on
2026-11-25: the plan is `docs/history/plans/gl14-plan.md`.

**State of 1.2 and 1.3**: **OpenGL 1.3 is complete**, and
`GL_VERSION` said "1.3.0" (2026-11-23; "1.2.1" from 2026-11-22). GL
1.2.1: 3D textures, the packed pixel types and image fields, the separate specular colour, `glDrawRangeElements` with its
limits, the aliased ranges. GL 1.3: the multitexture, cube-map, `GL_ADD`
and combine features by version, dot3, `GL_CLAMP_TO_BORDER`, the
transposes, the compressed-texture API, the multisample state, the
cube-map proxy. `GL_EXT_texture3D`, `GL_EXT_separate_specular_color`,
`GL_ARB_texture_env_dot3` and `GL_ARB_texture_border_clamp` are reported
as well. The exceptions (`gl/design.md` section 12): X1, the imaging
subset (optional: not offered); X2, 3D texture borders as E4; X3, no
specific compressed format (S3TC stays parked); X4, no multisample
buffer (the tab's forced FSAA stays below GL); X5, `GL_CLAMP_TO_BORDER`
samples the border colour, not border texels. No program tried reads the
version number or asks for a 1.3 core entry, and each runs at 1.3.0 as
at 1.1.0 (`docs/compat.md` "The OpenGL programs at GL 1.3.0"). Two of
the owner's questions on 1.3 were decided on 2026-11-23: S3TC comes
back, and multisample pixel formats through `WGL_ARB_pixel_format`
beside the tab's forced FSAA (the plans, executed:
`docs/history/plans/s3tc-plan.md`, `docs/history/plans/msaa-plan.md`).
**S3TC is complete** (2026-11-23):
`GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc` and
`GL_S3_s3tc` reported, the four formats on 2D textures and cube maps,
raw and encoded by the driver's own encoder, decoded as the card does
(`gl/design.md` section 5); the generic RGB and RGBA formats compress;
1D, 3D and bordered images stay uncompressed. Every OpenGL program the
VM has runs with it (`docs/compat.md` "S3TC in the OpenGL programs").
**Multisample pixel formats are complete** (2026-11-23):
nine
formats with 2, 4 and 8 samples after the plain three, found through
`wglChoosePixelFormatARB` (`WGL_ARB_extensions_string`,
`WGL_EXT_extensions_string`, `WGL_ARB_pixel_format`,
`WGL_ARB_multisample`), and `GL_ARB_multisample`'s state with effect on
them (`gl/design.md` sections 6 and 9); the tab's forced FSAA stays as
it was on the plain formats. No program gets samples it did not ask
for; NeHe lesson 46 and Soldier of Fortune II draw antialiased
(`docs/compat.md` "Multisample pixel formats in the OpenGL programs").
**OpenGL 1.4 is complete** (2026-11-27), and
`GL_VERSION` says "1.4.0": automatic mipmap generation, depth textures
and the shadow compare, the blend colour, equations and separate
factors, the stencil wrap, the window position, multiple draws, point
parameters, the secondary colour and the fog coordinate, mirrored
repeat, the crossbar, the object's LOD bias (`gl/design.md` section 5),
and four texture units. Nineteen of the plan's twenty names are
reported (`GL_EXTENSIONS` 984 bytes); `GL_IBM_texture_mirrored_repeat`
stays pending because Unreal Tournament 436 and Deus Ex fault at
start-up on a string over 999 bytes (`gl/design.md` section 7). Every
OpenGL program the VM has runs at
1.4.0; Quake 2 takes the point parameters, utglr four units, and NeHe
lesson 41 runs (`docs/compat.md` "The OpenGL programs at GL 1.4.0").
Read-backs go through system memory and mipmap generation after a
sub-image remakes only its footprint (`gl/design.md` sections 3, 5 and
11), and transparency antialiasing antialiases alpha-tested cutouts
(`docs/compat.md` "Transparency antialiasing").

**Extensions.** Not offered for any game, and accepted as such: paletted
textures, `GL_ATI_pn_triangles`, `GL_3DFX_*`, `GL_WIN_swap_hint`,
`GL_SGI_cull_vertex`, FXT1 and `GL_EXT_clip_volume_hint` (a hint; it may
be added empty if a binary insists). Not planned unless a game needs them:
`GL_ATI_texture_env_combine3`, vendor vertex-buffer extensions and `GL_NV_vertex_array_range`. Not
offered with S3TC: DXT2 and DXT4, sRGB, 3D and other compressed
formats (FXT1, LATC, RGTC). Not reported with GL 1.4:
`GL_ARB_shadow_ambient`, `GL_EXT_shadow_funcs`, `GL_MESA_window_pos`,
`GL_ARB_imaging`, the point-sprite extensions,
`GL_EXT_texture_mirror_clamp`.

**Gates.** 8.6 (the Quake III-engine games: Jedi Knight II, Elite Force,
Soldier of Fortune II, Alice, Allied Assault) and 8.8 (Serious Sam: The
First Encounter and The Second Encounter) passed on the games' demos
(2026-12-03, `docs/gates.md`), by the owner's decision: a robust,
standards-compliant driver is the baseline, and game-related problems
are fixed when someone reports them (`docs/history.md` "Decision log"
2026-12-03). Gate 8.7 passed with Unreal Tournament alone (Unreal is not
supplied).

**State of item 2: done.** Every GL 1.1 entry point is implemented or is
one of the listed exceptions, the accumulation buffer among them by the
owner's decision (2026-12-03). GL 1.4.0, S3TC and the multisample
formats go beyond it, and every OpenGL gate is passed. Nothing of the item
waits on the owner. What is open about the ICD is in
`docs/open-points.md`, "OpenGL".

**Done means.** Every GL 1.1 entry point is implemented or is one of the
listed exceptions; each new feature has its `gl-gpu` scene and `gltest`
case (rule 1); gates 8.6 and 8.8 recorded in `docs/gates.md`.

**Not planned.** OpenGL 1.2 to 1.5 as a version except under the rule
above; OpenGL 2.0 and later, GLSL, vertex and fragment program
extensions, Mesa as the implementation.

## 3. GeForce 8800 GT, more cards later

**Goal.** The driver runs on a second G92 board, the GeForce 8800 GT
(a G92 with 7 of 8 TPCs), and the chip-specific code is ready for more
G8x/G9x cards. The research and the plan are `docs/plans/8800gt.md`.

**Done means.** The scripts and root helpers select a card explicitly
instead of a fixed `0000:01:00.0` or IOMMU group; a second context
program generated for the 8800 GT's 0x1540 unit mask, committed with its
input and chosen by mask (rule 4), its upload diffed against nouveau's
(rule 5); its VBIOS, fan control and BAR3 layout checked; the INF lists
`DEV_0611`; `make hw-test`, the stress test and the conformance suites
pass on it (rule 1: same caps, rerun on this card) before it is called
supported.

**Not planned.** Cards outside the NV50 family; multi-monitor across two
cards in one Windows 98.

## 4. Shadow framebuffer for DOS games

**Goal.** A DOS game in a VBE mode with a linear framebuffer draws into
ordinary memory instead of the card: the pages of the VBE window it uses
are shadowed while it is on the display, and the driver copies what is
dirty to the card at each page flip and each vertical blank, in rows
through a write-combining view. Column-wise drawing (Duke Nukem 3D's
walls and sprites) then runs at memory speed instead of 96 ns a byte.
The requirement: **no existing game notices.** The design is
`docs/plans/shadowfb-plan.md`.

**Done means.** The plan's steps S0-S7: the measurements first (S0 may
stop the plan), the bookkeeping with its tests, the VxD side, the flip
copy and the tick, the test PC's runs; any surprise ends in the direct
mapping of today with a loud log line. It stays off by default
(`ShadowLfb` 0) until the tests on the test PC have passed, and becomes
the default only after them.

**Not planned.** Shadowing for Windows programs or for the VGA banked
window (A0000h); changes to how DOS programs that do not use a linear
framebuffer run.
