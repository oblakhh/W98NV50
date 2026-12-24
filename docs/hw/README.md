# docs/hw: what is known about the graphics cards

Here you find what the supported graphics cards do as measured: the
facts the driver's code is built on, each with its evidence as
"(method, date)". "(log DATE)" points at the dated entry in
`history.md`, the append-only hardware log these files were distilled
from. The names of the machines in the evidence (the host, the VM, the
test PC, the capture device) are defined in `docs/hardware.md` section
1, card A and card B in `gts250.md` "The two boards".

Read `basics.md` first: what every supported card shares. Then the
file of your card, then the topic file of the part you work on. A
measurement in a topic file names the board it was taken on, and holds
for the others unless the card's file says otherwise.

Every new hardware finding gets a line in the document it belongs to,
with the method and the date. What is measured but not explained stays
in that document under "Not understood". Open work is in
`docs/open-points.md`.

| File | What |
| --- | --- |
| `basics.md` | What all supported cards share: identity registers, PCI layout, the VBIOS (image, tables, init scripts, VRAM it owns, state it leaves), POST and reset, the clocks policy, thermal and fan, MMIO quirks, write-combining, what differs per card, a checklist for adding a card, the nouveau reference dumps |
| `gts250.md` | The GeForce GTS 250 (G92b): identity values, the two boards card A and card B, their VBIOS tables, clocks and PWM fan |
| `9800gt.md` | The GeForce 9800 GT (G92, 7 TPCs): the 8800 GT's chip at the GTS 250's memory clock, three outputs, a fan run by trip points, the run that confirmed it |
| `8800gt.md` | The GeForce 8800 GT (G92, 7 TPCs): what differs and what it took in the driver, the halved core clock, its ADT7473 fan controller |
| `bringup.md` | GPU core bring-up: what init leaves on the card, what is ported from nouveau and where the core diverges, channels, PFIFO, PGRAPH contexts, TLBs, fences, interrupts, hang dumps, system memory and M2MF, instance memory and the VRAM heap, the stress run, the comparison with nouveau's trace |
| `2d.md` | The NV50_2D engine and GDI/DirectDraw acceleration: drawing rules, colour keys, stretch sampling, costs, CPU access to VRAM, gdibench results |
| `3d.md` | The 3D engine and the shader hardware: ISA, textures, vertex fetch, rasterisation, depth and stencil, ROP rounding, fog, multisampling, compression, bandwidth |
| `display.md` | The display: connectors and sinks, the VBE path, native modesetting on EVO, release and DOS boxes, recovery, flip pacing |
| `ctxprog.md` | The PGRAPH context program and default context: the core's port of nouveau's generator, the confirmed masks and what the core refuses, the harness that runs nouveau's own, the upload sequence, what was verified on the card |
| `ctxprog-nv92-tpc8.txt`, `ctxprog-nv92-tpc7.txt` | The envydis listings of the context programs of the two confirmed unit masks (generated, do not edit) |
| `registers.md` | Where the register and method definitions come from: rnndb snapshot, generator, naming, cross-checks |
| `history.md` | The dated hardware log, append-only. Code comments cite it as "docs/history/hardware-2026-12-13.md DATE" |

The display policy (which screen gets which mode) is
`docs/display-policy.md`, the display code's contracts
`core/disp/design.md`, the core's `core/design.md`.
