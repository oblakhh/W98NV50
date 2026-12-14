# Roadmap

Here you see where W98NV50 goes next, in three items. Each one tells you
its goal, what "done" means and what is not planned. The one list of
every known open item is [open-points.md](open-points.md), the design
the items build on is [architecture.md](architecture.md), and how the
project got here is in [history.md](history.md).

## 1. Stabilisation and compatibility

**Goal.** The driver works on more games, more PCs and more screens than
the two reference machines and the tested titles (`GAMES.md`,
`RELEASE-NOTES.md`), and what users report gets fixed.

**Done means.** This item has no end. Its work list is
`docs/open-points.md`. An item closes when its fact is in the reference
document and a test or a game run shows it. Every fix keeps the
regression gates green (`docs/testing.md`).

**Not planned.** Shader models 2.0 and 3.0 and the rest of the DirectX 9
driver interface. Reclocking (the card stays at its boot clocks).
Multi-monitor beyond clone mode, TV-out, video decode, power management
(`docs/architecture.md` section 1).

## 2. More graphics cards

**Goal.** The driver runs on more cards of the Tesla generation. The
GeForce 8800 GT (a G92 with 7 of 8 shader clusters) is the second card
after the GTS 250, and the GeForce 9800 GT comes next. What a card
needs is in `docs/hw/basics.md` "Adding a card: what to read off it",
and `docs/hw/8800gt.md` shows what the second card took. The 8800 GT's
plan with its remaining steps is `docs/plans/8800gt.md`.

**Done means**, for each card: its PCI ID in the INF, a context program
generated for its unit mask and committed with its input (rule 4), its
upload compared with nouveau's (rule 5), its VBIOS, fan control and
outputs checked, and `make hw-test`, the stress test and the
conformance suites passing on it (rule 1: the same caps, run again on
this card) before it is called supported.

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
