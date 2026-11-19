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
and the two OpenGL gates still open pass.

**Missing today** (every one a logged stub in `gl/gen/gl_entries.c`):

- display lists (`glNewList`, `glEndList`, `glGenLists`, `glListBase`;
  `glCallList(s)` of undefined lists and `glDeleteLists` exist);
- the attribute stacks (`glPushAttrib`, `glPopAttrib`,
  `glPushClientAttrib`, `glPopClientAttrib`);
- pixel rectangles: `glDrawPixels`, `glBitmap`, `glRasterPos*`,
  `glCopyPixels`, `glPixelZoom`, `glPixelTransfer*`, `glPixelMap*`;
- `glCopyTexImage1D/2D`, `glCopyTexSubImage1D/2D`;
- 1D textures (`glTexImage1D`, `glTexSubImage1D`);
- texture queries: `glGetTexImage`, `glGetTexLevelParameter*`,
  `glAreTexturesResident`, `glPrioritizeTextures`;
- edge flags (`glEdgeFlag*`).

**Acceptable exceptions** (left as they are unless a program needs them):
colour-index mode (`glIndex*`, `glClearIndex`, `glIndexMask`; no
colour-index pixel format is offered), evaluators (`glMap*`,
`glMapGrid*`, `glEvalCoord*`, `glEvalPoint*`, `glEvalMesh*`,
`glGetMap*`), feedback and selection (`glFeedbackBuffer`,
`glSelectBuffer`, `glRenderMode`, the name stack, `glPassThrough`), and
possibly line and polygon stipple (`glLineStipple`, `glPolygonStipple`),
logic operations (`glLogicOp`) and the accumulation buffer (`glAccum`,
`glClearAccum`; no pixel format has one).

**Gates.** 8.6 (the Quake III-engine games: Jedi Knight II, Elite Force,
Soldier of Fortune II, Alice, Allied Assault) and 8.8 (Serious Sam: The
First Encounter and The Second Encounter) belong here; they wait for the
games (`docs/design.md` "Phases and gates").

**Done means.** Every GL 1.1 entry point is implemented or is one of the
listed exceptions; each new feature has its `gl-gpu` scene and `gltest`
case (rule 1); gates 8.6 and 8.8 recorded in `docs/gates.md` once the
games are there.

**Not planned.** OpenGL 1.2 and later as a version, GLSL, vertex and
fragment program extensions, S3TC (until a game needs it), Mesa as the
implementation.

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
