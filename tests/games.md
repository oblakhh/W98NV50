# Target game list

Status per title, newest result first. Columns: DX interface the game uses,
shader level needed, phase it becomes testable, status.

| Game | Interface | Needs | Phase | Status |
| --- | --- | --- | --- | --- |
| 3DMark2000 | DX7 | fixed function | 5 | runs (2026-11-03): v1.1 default benchmark, 1024x768x16, hardware T&L, all 20 tests complete and look right (photographed); 4306 3DMarks, every test at the 60 Hz vertical blank. That run still had the monks' vertex spikes in Adventure (fixed 2026-11-03, owner-confirmed) and an overflowing surface handle table (fixed 2026-11-06); reruns with both fixes: 4318, 4319, 4320 (2026-11-06, result screen read with fbdump.py; the scenes themselves were not re-photographed) (docs/hw/STATUS.md) |
| 3DMark2001 SE | DX8.1 | vs1.1 ps1.1–1.4 | 6 | not yet |
| 3DMark03 | DX9 | sm2 (+sm1 tests) | 7 | not yet (runs natively on 98 SE) |
| Far Cry 1.3x | DX9 | sm2/sm3 | 7 | to verify 98 SE support |
| Dink Smallwood 1.08 (freeware, dinknetwork.com) | ddraw | 2D, 8 bpp | 3 | runs (2026-11-02): 640x480x8 flip chain, title, game start, walking, in-game menu, quit to the desktop; 59.7 flips a second (docs/hw/STATUS.md) |
| (DX6/7 titles, to choose) | | | 5 | |
| (DX8 titles, to choose) | | | 6 | |

Not possible without KernelEx (excluded): 3DMark05, 3DMark06.
