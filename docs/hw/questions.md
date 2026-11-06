# Open hardware questions

Carried over from the design doc. Move an item to STATUS.md once it is
answered on the real card.

- [x] Which VBE modes does the GTS 250 BIOS list (320x240, 512x384, 8 bpp)? → answered 2026-11-01 (STATUS.md): 320x240 yes at 8/16/32 bpp (0x134-0x136), 512x384 no, 8 bpp yes (paletted 320x200 up to 1600x1200); no 15 bpp or 24 bpp modes
- [ ] Do VGA DAC writes (0x3C8/0x3C9) change the LUT in VBE direct-colour modes?
- [x] Fan duty left by the VBIOS; temperature under 3D load → answered 2026-11-06 (STATUS.md): 73 % on GPIO 4's PWM, 41-48 C under 3DMark2000 at 73 % and at 27 %; the driver now runs the VBIOS's linear fan mode (core/therm.c)
- [ ] Boot clocks left by the VBIOS (`nvbios` perf table, `nva` PDAEMON registers)
- [ ] NV50_2D colour key: do `COLOR_KEY_ENABLE/FORMAT/COLOR_KEY` match DirectDraw source keying? Destination keying?
- [ ] Can the NV50 display overlay layer scale YUV for DirectDraw overlays?
- [x] Exact `rsvd_head` / `rsvd_tail` the VBIOS reserves → nouveau does not read them from the card; ram/ramnv50.c:546-547 hardcodes 256 KiB / 1 MiB, the same as ours (STATUS.md 2026-11-01)
- [ ] Does the DX9.0c runtime on Win98 SE accept a DX8-level `D3DCAPS8` driver during phases 5–6, or must `D3DCAPS9` be present from the first D3D build?
- [ ] Which DX9 titles run on Win98 SE without KernelEx? Confirmed: 3DMark03. Excluded: 3DMark05. To check: Far Cry 1.3x, early Half-Life 2.
- [ ] Which addresses in nv50tool's dump ranges raise a PBUS MMIO read fault (0x1100 bit 3)? Under nouveau only a rate-limited sample is visible, all in PFB 0x100000-0x100fff (STATUS.md, 2026-11-01). Over VFIO nobody acks the interrupt, so read 0x9084 after each register to get the full set; then decide whether `nv50tool dump` skips the holes or reads them and acks (0x1100 bit 3 is what nouveau writes, bus/nv50.c:68)
- [ ] **Where does the VBE framebuffer live, and what happens to it when we take over BAR3?** The VBIOS reports PhysBasePtr 0xFB000000 for every mode, which in the VM is BAR3 + 16 MB (QEMU `info mtree`: 0xFA000000-0xFBFFFFFF is "BAR 3 mmaps[0]"), not BAR1 (2026-11-01, STATUS.md). Writes there reach the scanout at VRAM 0 (vesamini drew through it), so in the VBIOS's state BAR3 + 16 MB aliases VRAM 0. `nv50_core_init` turns BAR3 into a VM over instance memory (bar.c), so after it 0xFB000000 should hit instmem + 16 MB: anything still using VBE's address (VBEMP, a DOS program in a VBE mode in a DOS box, the VBIOS itself) would write into our instance memory. VBEMP's repaints after nvblit's init still looked right, which does not fit; maybe VBEMP finds the LFB some other way. Check: after init, read through BAR3 + 16 MB and BAR1 + 0 and compare; decide whether BAR3's VM keeps that 16 MB alias (identity-map VRAM 0 at BAR3 offset 16 MB, as BAR1's identity window does) or the instmem mapping moves. nv50.drv itself uses BAR1. Partial evidence 2026-11-01: a VBE mode set (0x118, keep memory) after init leaves 0x1700/0x1708/0x170c unchanged (STATUS.md), so the VBIOS does not reprogram the BAR VMs on a mode set; whether it writes through 0xFB000000 is still unknown.
