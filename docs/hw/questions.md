# Open hardware questions

Carried over from the design doc. Move an item to STATUS.md once it is
answered on the real card.

- [ ] Which VBE modes does the GTS 250 BIOS list (320x240, 512x384, 8 bpp)? → phase 0, from the passthrough VM where SeaBIOS runs the card's option ROM: docs/HANDOVER.md §4.5 (there is no `nv50tool vbe-modes`)
- [ ] Do VGA DAC writes (0x3C8/0x3C9) change the LUT in VBE direct-colour modes?
- [ ] Boot clocks and fan duty left by the VBIOS; temperature under 3D load without driver fan control (`nvbios` perf table, `nva` PDAEMON/therm registers)
- [ ] NV50_2D colour key: do `COLOR_KEY_ENABLE/FORMAT/COLOR_KEY` match DirectDraw source keying? Destination keying?
- [ ] Can the NV50 display overlay layer scale YUV for DirectDraw overlays?
- [ ] Exact `rsvd_head` / `rsvd_tail` the VBIOS reserves on this card (read `0x100e10` / `0x100e20` style regs as nouveau's `ram/nv50.c` does)
- [ ] Does the DX9.0c runtime on Win98 SE accept a DX8-level `D3DCAPS8` driver during phases 5–6, or must `D3DCAPS9` be present from the first D3D build?
- [ ] Which DX9 titles run on Win98 SE without KernelEx? Confirmed: 3DMark03. Excluded: 3DMark05. To check: Far Cry 1.3x, early Half-Life 2.
