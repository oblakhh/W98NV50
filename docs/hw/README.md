# docs/hw: what is known about the card

Reference documents on the GTS 250 (G92b, NV92) as measured, in the
present tense, each fact with its evidence (tool, file, date). The dated
working log they were distilled from is archived at
`docs/history/hw-log.md`; "(log DATE)" in these files points there. Every
new hardware finding gets a line in the topic document it belongs to,
with the date and how it was verified (CLAUDE.md). Open hardware
questions are in `docs/open-points.md` §6.

| File | What |
| --- | --- |
| `card.md` | The card as a whole: PCI identity and BARs, the VBIOS (tables, init scripts, VRAM it owns, state it leaves), POST and reset behaviour, clocks, thermal and fan, MMIO quirks, BAR1 write-combining, the nouveau reference dumps |
| `bringup.md` | GPU core bring-up: init order, what is ported from nouveau and where we diverge, channels, PFIFO, PGRAPH contexts, TLBs, fences, interrupts, hang dumps, system memory and M2MF, the 1 h stress run, golden traces and the comparison with nouveau's trace |
| `2d.md` | The NV50_2D engine and GDI/DirectDraw acceleration: rectangle and ROP rules, colour keys, stretch sampling, costs per operation, CPU access to VRAM, gdibench results |
| `3d.md` | The 3D engine and the shader hardware: ISA behaviour, texture results and register groups, texture layout, filtering weights, cube maps, formats, rasterisation, depth, ROP rounding, multisampling, compression, bandwidth |
| `display.md` | The display: connectors and sinks, the VBE path (mode list, CRTC start, take point, palette), native modesetting on EVO (handover, core channel, supervisor, heads and ORs, scaling, two heads, LUT, hardware cursor, release and DOS boxes, recovery), flip pacing |
| `ctxprog.md` | The NV92 PGRAPH context program and initial context: how nouveau's generator is run offline, what was verified |
| `ctxprog-nv92.txt` | The envydis listing of the generated context program (generated, do not edit) |
| `registers.md` | Where the register and method definitions come from (rnndb snapshot, generator, cross-checks against Mesa, nouveau and envytools) |
| `STATUS.md` | The phase gate log: which gate passed when, with its evidence |
