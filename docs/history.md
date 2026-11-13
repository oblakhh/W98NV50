# Project history

A short timeline. The knowledge base (`docs/hw/`, `docs/ddi/`,
`docs/compat.md`) does not depend on it; the dated evidence log that
code comments cite as "STATUS.md <date>" is archived in
`docs/history/hw-log.md`.

| Date | What happened |
| --- | --- |
| 2026-10-12 | Design document written (the live copy on claude.ai; `docs/DESIGN.md`). |
| 2026-10-30 | Pre-hardware work finished in a build container without the card: generated register headers, the NV92 context program, the GPU core against the simgpu device model, the shader compiler against an ISA simulator, the DDI headers checked against Wine, ReactOS, vmhal9x and windows-rs, the toolchain facts. Nothing had run on a GTS 250. |
| 2026-11-01 | The host (Ubuntu 26.04 LTS, Z77 rig) set up; the card identified; nouveau dumps and the mmiotrace taken; phases 0 and 1 passed (`nv50tool` over VFIO: init, channels, fills, copies, 1 h stress). Windows 98 SE installed headless with QuickInstall, passed through with VBEMP; the option-ROM failure traced to the host iGPU's VGA I/O decode. nv50core.vxd and nv50.drv first ran: VBE through DPMI, our blits on the monitor. Owner decisions: Ubuntu over Fedora, headers written fresh (no DDK text), 256 MB Windows-facing VRAM cap, read-back counts as "on screen" for phase 1. |
| 2026-11-02 | Phase 2 (accelerated desktop, all 15 VBE modes pixel-identical, 60 min soak) and phase 3 (DirectDraw HAL: DX7 SDK samples, Dink Smallwood, ddtest 171 checks) passed. Shader programs first ran on the card. |
| 2026-11-03 | Phase 4 passed (`make hw-test`: every fixture, fixed-function and random program matches the interpreter; the G92's texture rules measured). Direct3D D0-D6: the HAL device, clears, draws, textures, T&L, 3DMark2000 completes. |
| 2026-11-04 to 11-06 | Review fixes (three independent review agents); 3DMark2000's monk spikes and the handle-table overflow fixed; fan control (the VBIOS's linear mode); the capture card as the display; host BIOS set to "Init Display First: PEG". |
| 2026-11-07 | Phase 5 signed off by the owner (3DMark2000 watched, Unreal Tournament played); the DX8 path (D7): vertex declarations, state blocks, 3DMark2001 SE completes; phase 6 passed the same night (6585 3DMarks, d3d8test 195 checks). Scope decision: Direct3D ends at DX8.1, phase 7 dropped, OpenGL wanted; order: modesetting, driver tab, stabilisation, OpenGL. The capture card became the card's only display. |
| 2026-11-08 | Native modesetting M0-M8 on the card and in the VM (init-script interpreter, EVO, TMDS, DAC and clone, scaling, hardware cursor); the display policy approved; the driver tab T0-T5 (settings, vsync modes, frame limit, the GeForce page); the Advanced Pixel Shader water blocks traced to texture-register placement. |
| 2026-11-09 | CPU-time work in the HAL (hash lookups, SSE2 index work, constants as differences, the FLIP_LEAD pacing that removed the vsync-off stutter); fan modes, anisotropic filtering, hardware point sprites; the APS horizon lines shown to be 3DMark's own. Owner decision: the card stays at its boot clocks. |
| 2026-11-10 | FSAA 2x/4x/8x with colour and Z compression (3DMark2001 at 4x from 9259 to a usable score); DX8 multisample types advertised; gamma ramps through the head's LUT; legacy DX5/DX6 states, 16-bpp dither, L6V5U5 bump maps; buffer objects reclaimed at process death; VRAM budgets; the log ring and the bare-metal kit; Motorhead runs. Owner decisions: no typed VRAM heap, Z buffers always Z32_FLOAT, legacy support down to DX5. |
| 2026-11-12 | Motorhead's missing light effects: the game reads its Z buffer back; the 16-bit Z lock gets a linear R16 twin. |
| 2026-11-13 | The Z-lock conversion moved onto the card (Motorhead 1600x1200: 127 to 142 fps); ZBIAS as a polygon offset, D3DRS_MULTISAMPLEMASK, table fog with w-fog; nvinput.vxd verified in the VM; Sega Bass Fishing's flat shading fixed. The merged branches on origin (`all-integ`, `p0-ddi-headers`, `p1-core-port`, `p1-simgpu`, `p4-shader-*`) deleted; origin holds `main` and `p0-hw-bringup`. The documentation restructured by topic; the repository became the source of truth for the design. |
| 2026-11-14 | The owner's nethid board (a microcontroller board as a USB boot keyboard and mouse over WiFi) passed to the VM by default and verified: typing, DirectInput, exact mouse positioning, the startup menu; the planned input path for bare metal. |
