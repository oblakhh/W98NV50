# docs/hw: what is known about the card

Reference documents on the GTS 250 (G92b, NV92) as measured, in the
present tense. They are for anyone writing or reviewing code that talks to
the card, and for anyone porting the driver to another Tesla board. Each
fact carries its evidence as "(method, date)"; "(log DATE)" points at the
dated entry in `history.md`, the append-only hardware log these files
were distilled from. The setups named in the evidence (card A, card B,
the reference host and VM, the test PC, the capture device) are defined
in `card.md` "Board variants" and `docs/reference-setup.md`.

Every new hardware finding gets a line in the topic document it belongs
to, with the method and the date (CLAUDE.md). What is measured but not
explained stays in that document under "Not understood"; open work is in
`docs/open-points.md`.

| File | What |
| --- | --- |
| `card.md` | The card as a whole: PCI identity and BARs, the two boards (card A and card B), the VBIOS (tables, init scripts, VRAM it owns, state it leaves), POST and reset behaviour, clocks, thermal and fan, MMIO quirks, write-combining, the nouveau reference dumps |
| `bringup.md` | GPU core bring-up: init order, what is ported from nouveau and where the core diverges, channels, PFIFO, PGRAPH contexts, TLBs, fences, interrupts, hang dumps, system memory and M2MF, instance memory and the VRAM heap, the 1 h stress run, golden traces and the comparison with nouveau's trace |
| `2d.md` | The NV50_2D engine and GDI/DirectDraw acceleration: rectangle and ROP rules, colour keys, stretch sampling, costs per operation, CPU access to VRAM, gdibench results |
| `3d.md` | The 3D engine and the shader hardware: ISA behaviour, textures (layout, filtering weights, cube maps, formats), vertex fetch, rasterisation and OpenGL's conventions, depth and stencil, ROP rounding, fog, multisampling, compression, bandwidth |
| `display.md` | The display: connectors and sinks, the VBE path (mode list, framebuffer address, display start, palette), native modesetting on EVO (handover, core channel, supervisor, heads and ORs, scaling, two heads, LUT, hardware cursor), release and DOS boxes, recovery, flip pacing |
| `ctxprog.md` | The NV92 PGRAPH context program and initial context: how nouveau's generator is run offline, its inputs and output, the upload sequence, what was verified on the card |
| `ctxprog-nv92.txt` | The envydis listing of the generated context program (generated, do not edit) |
| `registers.md` | Where the register and method definitions come from (rnndb snapshot, generator, naming, cross-checks against Mesa, nouveau and envytools) |
| `history.md` | The dated hardware log, append-only: what was seen on which day, in order. Code comments cite it as "STATUS.md DATE" |
| `STATUS.md` | A pointer kept for code citations: the gate log is `docs/gates.md`, the dated entries are in `history.md` |

The display policy (which screen gets which mode, the fallbacks) is
`docs/display-policy.md`; the code side of the display is
`core/disp/design.md`.
