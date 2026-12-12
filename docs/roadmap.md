# Roadmap

Here you see where W98NV50 goes next, in three items. Each one tells you
its goal, what "done" means and what is not planned. The one list of
every known open item is [open-points.md](open-points.md), the design
the items build on is
[design.md](design.md), and how the project got here (the phases, the
tracks and the decisions on their order) is in
[history.md](history.md).

## 1. Stabilisation and compatibility

**Goal.** The driver works on more games, more PCs and more screens than
the two reference machines and the tested titles (`docs/compat.md`,
`RELEASE-NOTES.md`), and what users report gets fixed.

**Done means.** This item has no end. Its work list is
`docs/open-points.md`. An item closes when its fact is in the reference
document and a test or a game run shows it. Every fix keeps the
regression gates green (`docs/testing.md`).

**Not planned.** Shader models 2.0 and 3.0 and the rest of the DirectX 9
driver interface. Reclocking (the card stays at its boot clocks).
Multi-monitor beyond clone mode, TV-out, video decode, power management
(`docs/design.md` "Goals and scope").

## 2. GeForce 8800 GT, more cards later

**Goal.** The driver runs on a second G92 board, the GeForce 8800 GT
(a G92 with 7 of 8 TPCs), and the chip-specific code is ready for more
G8x/G9x cards. The research and the plan are `docs/plans/8800gt.md`.

**Done means.** The scripts and root helpers select a card explicitly
instead of a fixed `0000:01:00.0` or IOMMU group. A second context
program generated for the 8800 GT's 0x1540 unit mask, committed with its
input and chosen by mask (rule 4), its upload diffed against nouveau's
(rule 5). Its VBIOS, fan control and BAR3 layout checked. The INF lists
`DEV_0611`. `make hw-test`, the stress test and the conformance suites
pass on it (rule 1: same caps, rerun on this card) before it is called
supported.

**Not planned.** Cards outside the NV50 family. Multi-monitor across two
cards in one Windows 98.

## 3. Shadow framebuffer for DOS games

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
copy and the tick, the test PC's runs. Any surprise falls back to the
direct mapping the driver uses without the shadow, with a loud log
line. It stays off by default
(`ShadowLfb` 0) until the tests on the test PC have passed, and becomes
the default only after them.

**Not planned.** Shadowing for Windows programs or for the VGA banked
window (A0000h). Changes to how DOS programs that do not use a linear
framebuffer run.
