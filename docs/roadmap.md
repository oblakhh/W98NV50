# Roadmap

Here you see where W98NV50 goes next, in four items. Each one tells you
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

**Goal.** The driver runs on more cards of the Tesla generation, in
this order.

- **The other G92 cards.** The GeForce GTS 250, 8800 GT and 9800 GT
  (`10DE:0614`) are confirmed. For the others the code is in place: the core builds
  the context program for the card it finds, reads the board's facts
  from its BIOS, and the kit's second INF offers the driver for them
  (`INSTALL.md` section 10). What is missing is a run on each of them.
- **The GeForce GTX 200 series**, the cards with the GT200 chip, the
  second generation of the family: the GeForce GTX 260, 275, 280 and
  285. The chip has its own 3D class and display class, a context
  program that depends on the memory type, 10 shader clusters of 3
  processors, its own clock paths, the GPIO and I2C of the G94, and up
  to 2 GiB of memory. The context program generator covers it already.
- **The other chips**, when a card or its owner's report is there: G84
  and G86 (GeForce 8600 and 8400), which differ least from the G92,
  then G94, G96 and G98 (GeForce 9600 and 9500), then G80 (GeForce
  8800 GTX and GTS).

What each chip changes against the G92 is in `docs/plans/tesla.md`
section 4. What a card needs is in `docs/hw/basics.md` "Adding a card:
what to read off it", and `docs/hw/8800gt.md` shows what the second
card took. How we add cards we do not have, from a package and a try
their owners send, is `docs/plans/tesla.md`.

**Done means**, for each card: it is confirmed as
`CONTRIBUTING.md` "Add a graphics card" says, and its PCI ID moves into
the main INF. Its unit mask is among the confirmed masks with the
context program the core generates for it and that program's reference
in the tests. On a card of ours its upload is compared with nouveau's
(rule 5), and `make hw-test`, the stress test and the conformance
suites pass on it (rule 1: the same caps, run again on this card).

**Not planned.** Cards outside the NV50 family. The GT21x chips
(GeForce GT 210, 220, 240) until someone asks for them: they need new
clock, memory and display code. Two-GPU cards until one of their GPUs
works. Mobile and integrated chips. Multi-monitor across two cards in
one Windows 98.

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

## 4. Test what we ship

**Goal.** Every kit that goes to the VM or the test PC is built in the
build image, with the compilers CI and the releases use, and a release
publishes the very bytes that were tested. Today the image's kit and
the host's are the same in their code, but nothing keeps them so. The
plan is `docs/plans/container-build.md`.

**Done means.** The plan's steps S1 to S4: one command builds in the
image and the deploy scripts send its files, two builds of one commit
give the same checksum, and a release is tagged only when CI's kit has
the checksum of the kit that passed on the cards.

**Not planned.** The Linux-side test tools in the image: they need the
card, and they do not ship.
