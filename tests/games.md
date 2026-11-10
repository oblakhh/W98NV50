# Target game list

Status per title, newest result first. Columns: DX interface the game uses,
shader level needed, phase it becomes testable, status.

| Game | Interface | Needs | Phase | Status |
| --- | --- | --- | --- | --- |
| 3DMark2000 | DX7 | fixed function | 5 | runs (2026-11-03): v1.1 default benchmark, 1024x768x16, hardware T&L, all 20 tests complete and look right (photographed); 4306 3DMarks, every test at the 60 Hz vertical blank. That run still had the monks' vertex spikes in Adventure (fixed 2026-11-03, owner-confirmed) and an overflowing surface handle table (fixed 2026-11-06); reruns with both fixes: 4318, 4319, 4320 (2026-11-06, result screen read with fbdump.py; the scenes themselves were not re-photographed) (docs/hw/STATUS.md) |
| 3DMark2001 SE | DX8.1 | vs1.1 ps1.1–1.4 | 6 | runs every test (2026-11-07, phase 6): default benchmark with all 17 tests completes, 6585 3DMarks; Nature, Vertex Shader, Pixel Shader and Advanced Pixel Shader on the card at the vertical blank. Frames read with fbdump look right except open questions on Nature's lake (no fog behind pixel shaders yet); not yet watched by the owner after phase 6 (docs/hw/STATUS.md). Advanced Pixel Shader water: flashing warp-sized blocks of another draw's c0 in the owner's frame dumps (2026-11-08), traced to the HAL re-binding the constant buffer before every upload, fixed (STATUS.md 2026-11-08), to confirm in the VM |
| 3DMark03 | DX9 | sm2 (+sm1 tests) | 7 | not yet (runs natively on 98 SE) |
| Far Cry 1.3x | DX9 | sm2/sm3 | 7 | to verify 98 SE support |
| Dink Smallwood 1.08 (freeware, dinknetwork.com) | ddraw | 2D, 8 bpp | 3 | runs (2026-11-02): 640x480x8 flip chain, title, game start, walking, in-game menu, quit to the desktop; 59.7 flips a second (docs/hw/STATUS.md) |
| Unreal Tournament (GOTY) | DX6/7 (Direct3D renderer) | fixed function | 5 | runs (2026-11-07, played by the owner, sound on QEMU's SB16) |
| Deus Ex | DX6/7 (Direct3D renderer) | fixed function | 5 | hangs loading a saved game (2026-11-07): the game blocks at "LOADING", Windows stays up (docs/hw/STATUS.md); not diagnosed |
| Max Payne (v1.05) | DX8 | fixed function | 5 (D7) | starts on the DX8 path (2026-11-07): launcher offers "D3D Hardware T&L", 640x480x32 flip chain, main menu over its animated 3D background, New Game and the in-engine intro cutscene look right (fbdump frames, ~/win98/evidence/2026-11-07-3dm2001/); owner: "looked good" |
| Unreal Tournament 2003 demo (v2206) | DX8.1 | fixed function (software vertex processing) | 5 (D7) | runs (2026-11-07, played by the owner after the cube-map fix b63f6ae): "looks great", frame rate good most of the time with some drops (not measured); to recheck since the phase 6 caps (vs 1.1 offered: it may switch to hardware vertex shaders) |
| Max Payne 2 (v1.01, German) | DX9 runtime, DX8-level device | vs1.1, ps1.1 when offered | 6 | runs with shaders (2026-11-07, phase 6): the game creates and uses its vertex and pixel shaders (logged, all compile); menus, comic intro, in-engine cutscene with its blur, hospital gameplay right in fbdump frames. Before (D7, ab6d00b): fixed function, same scenes right |
| Motorhead (Gremlin, 1998) | DX5/6 (to check) | fixed function | 5 | crashes the VM on load (2026-11-10, the owner's try; data track only, the CD's 10 music tracks cannot reach QEMU's IDE CD drive: ~/win98/motorhead.iso from Motorhead.bin, patch MHP30.EXE beside it not applied). Known to be finicky with graphics cards; to revisit in stabilisation, not diagnosed |
| (on the games disk, not tried: Return to Castle Wolfenstein (OpenGL, phase 8), Sega Bass Fishing, DOS games) | | | | |
| (DX8 titles, to choose) | | | 6 | |

Not possible without KernelEx (excluded): 3DMark05, 3DMark06.
