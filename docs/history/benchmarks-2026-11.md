# Benchmark scores by build, 2026-11

The build-by-build scores of 3DMark2000 v1.1 and 3DMark2001 SE as
`docs/compat.md` recorded them from 2026-11-03 to 2026-12-02, with the
bisection runs of 2026-11-10 and the A/B series of the HAL lock and the
structured-exception frame (2026-11-14). It is kept for whoever needs a
past build's number or the conditions of a comparison. The current
score per setup and the latest per-test figures are in `docs/compat.md`
"3DMark2000 v1.1" and "3DMark2001 SE". Moved here unchanged on
2026-12-06 (the consolidation plan's DC6, question 11.2): the section
links in the text point to `docs/compat.md` as it stood then. This file
is part of the archive and is not edited.

## 3DMark2000 v1.1

| Date | Build, conditions | Result |
| --- | --- | --- |
| 2026-11-03 | first runs, default benchmark (1024x768x16, 16-bit textures and Z, triple buffering, hardware T&L) | Helicopter and Adventure on the card, photographed right, 44-60 flips a second; then "3DMark could not initialize your 3D Accelerator ... DirectDrawSurface4 ... DDERR_UNSUPPORTED" |
| 2026-11-03 | the blit fix | completes, all 20 tests, **4306 3DMarks, CPU 478** |
| 2026-11-06 | handle-table fix | **4318** (screen read with fbdump.py); 4305 in another run of the day; reruns **4319**, **4320** (fan control on) |
| 2026-11-07 | judged by eye on the analog monitor | every test right |
| 2026-11-09 | CPU-time changes, vsync off | **20063**, every scene rendered (the DX7 path with the indexed-token packets) |
| 2026-11-09 | DDHELP fix | **20318**, and exit without a fault |

The 2026-11-03 details list (read off photos, small digits approximate):
game tests 59-60 fps, fill rate about 189 MTexels/s single and multi
texturing, high polygon count about 9300 kTriangles/s, texture rendering
speed 8-64 MB 60.2 down to about 57.6 fps, bump mapping 60.1 fps. All of
it sits at the 60 Hz refresh (flips came with flags 0 and waited for the
vertical blank), so the 43xx scores say the benchmark runs, not how fast
the card is. The 20063/20318 runs have vsync off.

## 3DMark2001 SE

Default benchmark, 1024x768x32, D3D hardware T&L, unless noted.

| Date | Build, conditions | 3DMarks | Notes |
| --- | --- | --- | --- |
| 2026-11-07 | the first DX8 path | **5345** (5277 on a second run while frames were read out) | Game 1-3 low and high 57.7-60.1 fps (vertical blank); Nature, Pixel Shader, Advanced Pixel Shader "not supported by hardware"; fill rate 2892/3023 MTexels/s; high polygon count 62.9/62.8 MTriangles/s; EMBM 59.9, DOT3 60.0 fps; Vertex Shader (the runtime's software shader) 58.2 fps; point sprites 11.8 MSprites/s |
| 2026-11-07 | MaxStreams 16 | **5350** | no declarations, no refused draws |
| 2026-11-07 | state blocks | **5364** | it sends no state blocks |
| 2026-11-07 | shaders on the card | **6585** (5364 without the shader tests) | every game test 59.6-59.9 fps (vertical blank), Nature 59.9, fill rate 2882/3020 MTexels/s, high polygon count 60.6/59.8 MTriangles/s, EMBM 59.9, DOT3 60.1, Vertex Shader 60.0 (58.2 through the runtime's software shader), Pixel Shader 59.9, Advanced Pixel Shader (ps 1.4) 59.8 fps, point sprites 10.7 MSprites/s |
| 2026-11-09 | SSE2 HAL, vsync "application" | **6589** (x87) | every game test at the 60 Hz refresh: useless for comparisons |
| 2026-11-09 | vsync off, frame limit 1/1 | x87 **17697**, SSE2 **17914** (+1.2 %) | per test 0-1.5 %, most in the CPU-bound low-detail games (Dragothic low 262.7 -> 266.0, Lobby low 267.8 -> 271.0 fps); fill rate, polygons, shaders unchanged |
| 2026-11-09 | HAL CPU-time changes, vsync off, Profile on | **17496 -> 19784** (+13 %) | High Polygon Count 1 light 73.2 -> 134.2 MTriangles/s; Vertex Shader 206.7 -> 292.4 fps; game tests +8 to +15 % (Car Chase low 220 -> 252 fps, HAL CPU 2.54 -> 1.88 ms a frame; Lobby low 241 -> 266, 2.03 -> 1.52 ms; Nature 117 -> 129). Car Chase low per frame: lookups 319 -> 53 us, constants 439 -> 319, indices 233 -> 125, log 123 -> 87; vertex copies stay 0.4-2.5 ms |
| 2026-11-09 | hardware point sprites | **20029** | a digital monitor as the primary at 75 Hz plus the capture device as a second screen on head 1 (two heads scanning out at the boot memory clock). Point Sprites 12.0 -> **35.8 MSprites/s** (a Radeon X800 for comparison: 74.9) |
| 2026-11-10 | build 47dfebb, on the reference host by hand | **23284** | |
| 2026-11-10 | bisection run 1: 47dfebb, capture window and remote desktop running | **21755** | the same as HEAD's **21389** in the same conditions; see below |
| 2026-11-10 | run 2: 47dfebb, quiet host, Profile on | **22969** | the 23284 above within 1-2 % per test |
| 2026-11-10 | run 3: HEAD ff55b70 (fan modes, refresh rule, anisotropy caps, point sprites), quiet | **22961** | |
| 2026-11-10 | run 4: the stutter fix 1d49844 on ff55b70, quiet | **22979** | no cost anywhere |
| 2026-11-10 | forced 4x FSAA, uncompressed | **9259** | see "FSAA" |
| 2026-11-10 | 4x, colour compression | **10338** | |
| 2026-11-10 | 4x, colour and Z compression | **12249** | |
| 2026-11-14 | card B's first run (build 63cbee9, with the HAL lock), quiet host | **23323** | card B against card A's run 4 (22979) below, per test: Car Chase 322.7/155.4 vs 317.5/156.1, Dragothic 330.8/188.6 vs 323.9/184.5, Lobby 334.9/189.8 vs 333.6/185.8, Nature 138.2 vs 135.0 fps, fill rate 3040/13628 vs 2993/13507 MTexels/s, high polygon 146.0/81.5 vs 143.1/80.6 MTriangles/s, Vertex Shader 301.3 vs 295.9, Pixel Shader 670.5 vs 653.0, Advanced Pixel Shader 280.8 vs 273.9 fps, point sprites 36.5 vs 37.0 MSprites/s: within 1-3 %, as two boards at the same clocks should be ([hw/card.md](hw/card.md) "Board variants") |
| 2026-11-14 | the HAL lock, card B, quiet host, alternating LockOff 0 / 1 | lock on **23316, 23207, 23229** (mean 23251); off **23266, 23229, 23290** (mean 23262) | the difference (-0.05 %) is inside the run-to-run spread (0.5 %); 63cbee9 gave 23323. About 0.69 million lock acquisitions a run, none waited. Per test, on1 / off1: Car Chase 323.3/158.0 vs 325.0/155.4, Dragothic 330.1/187.8 vs 329.9/187.3, Lobby 335.3/187.6 vs 335.0/187.8, Nature 138.0/137.9, fill 3055/13615 vs 3040/13628, high polygon 145.6/81.5 vs 145.4/81.6, EMBM 539.9/537.9, DOT3 279.2/279.2, VS 301.5/303.0, PS 670.9/667.6, APS 280.8/279.8, sprites 37.4/36.5. In the same boot: `ddtest rate` (8/16/32 bpp, two runs each way) 28447 / 28682 flips a second (a flip about 35 us; the spread within one setting 2.5 %), `d3d8test present` with vsync off 4416 / 4415 Presents a second |
| 2026-11-14 | the structured-exception frame, card B, quiet host, alternating SehOff 0 / 1 in one boot (the frame on / off) | frame **23278, 23263, 23294** (mean 23278); no frame **23342, 23307, 23333** (mean 23327); then a pair in the other order: no frame **23261**, frame **23228** | -0.21 % with the frame for the three pairs, the criterion's 0.5 % kept; lower in all four pairs, both orders (-64, -44, -39, -33), -0.19 % over the four. The frame's own cost is 4.2 ns an entry (SehTest kind 9: an empty entry 2.04 ns called directly, 3.57 ns through hal_call without the frame, 7.72 ns with it), a few ms over a run's million entries: what makes the 0.2 % is not settled. Per test, frame / no frame (run 1 / run 2): Car Chase 323.2/157.3 vs 324.5/156.6, Dragothic 329.2/187.0 vs 329.3/188.0, Lobby 334.8/188.0 vs 336.3/189.5, Nature 138.1/138.0, fill 3050/13620 vs 3058/13625, high polygon 145.5/81.5 vs 145.3/81.5, EMBM 538.4/537.9, DOT3 279.1/279.7, VS 303.5/303.1, PS 670.3/667.4, APS 279.9/280.1, sprites 37.4/37.5. In the same boot: `ddtest rate` 27963 / 28065 flips a second (six runs each, 8/16/32 bpp; the spread within one setting 4-7 %), `d3d8test present` with vsync off 4417.9 / 4417.7 Presents a second |
| 2026-11-14 | the cross-process handle fix (6121416) with the lock on, card B | **23325** | unchanged: Car Chase 323.7/158.5, Dragothic 329.6/187.3, Lobby 334.8/188.3, Nature 138.0 fps; fill 3053/13610 MTexels/s; point sprites 37.4 MSprites/s |
| 2026-11-15 | build d514300 (the OpenGL foundations merged: the HAL's texture layout and TIC/TSC words from pushbuf/g3d_tex), card B, quiet host, SHOT=fb | **23432** | Car Chase 325.0/157.6, Dragothic 332.0/189.6, Lobby 335.8/189.6, Nature 138.4, fill 3039.9/13522.5, high polygon 143.9/81.5, EMBM 539.2, DOT3 279.7, VS 303.2, PS 670.4, APS 280.4, sprites 36.5: inside the 2026-11-14 spread. A run before it scored **3299**: the registry held vsync application with a 30 fps limit, left by an interrupted settings sweep (every chain logged `frame limit 30 fps`); `tools/vm/run3dm.sh` sets vsync off and no limit itself since |
| 2026-11-15 | **bare metal**: the test PC, card A (VBIOS 62.92.89.00.07), Windows 98 SE with DirectX 9.0a, kit 8b83d50; desktop 1024x768x32 centred on the capture device's 1920x1080 at 60 Hz, vsync off; Pro edition with the four Image Quality tests deselected (17 tests) | **20414** | the first run outside the VM; the driver log (9248 lines) has no error, no FAULT line, no timeout. Car Chase 310.6/124.1, Dragothic 288.3/153.1, Lobby 308.7/157.4, Nature 132.3 fps; fill 2960/13467 MTexels/s; high polygon 138.8/81.2 MTriangles/s; EMBM 523.5, DOT3 272.1, VS 292.2, PS 647.3, APS 273.7 fps; sprites 35.5 MSprites/s. The GPU-bound tests are within 1-5 % of the VM's (card B, same boot clocks); the lower total is the CPU-bound game tests (Car Chase high 124 vs 158 fps): the test PC's CPU is slower than the reference host's |
| 2026-11-15 | **bare metal**, the same PC and settings; the build of eaede39 (4 MiB log ring, the HAL's fault-answer fixes); Pro edition with all 21 tests (Game 7, Theoretical 6, DX8 Feature 4, Pro 4) | **20395** | the run the VM's are compared with (the Pro tests carry no score: -0.1 % against 20414); the driver log (9157 lines) has no error, no warning, no FAULT line, nothing lost. Car Chase 309.0/123.7, Dragothic 287.5/153.2, Lobby 310.7/157.0, Nature 132.3 fps; fill 2960/13544 MTexels/s; high polygon 139.1/81.3 MTriangles/s; EMBM 527.1, DOT3 272.2, VS 293.9, PS 651.6, APS 274.5 fps; sprites 36.9 MSprites/s |
| 2026-11-18 | **bare metal**, the same PC and settings (all 21 tests), the build of 35bbb3b (since eaede39: the OpenGL texture layout through pushbuf/g3d_tex, the flat-shading fix e33b71f, the GPU-copy budget and BAR3 changes, the OpenGL ICD installed beside the HAL); the test PC's Windows changed since 2026-11-15 (other device drivers and a resident DOS program not related to this driver); gate 8.5 | **19981, 19981** | two runs back to back, -2.0 % against 20395: outside the 0.5 % spread of the VM. The GPU-bound tests are the same or higher (fill 2993/13595 and 2972/13532, EMBM 531.3/533.6, DOT3 273.6/275.5, PS 652.6/650.0, APS 276.5/277.2, sprites 37.3/37.3); the CPU-bound game tests are lower (run 1 / run 2: Car Chase 306.6/118.9 and 302.0/116.3, Dragothic 282.1/147.6 and 285.2/149.1, Lobby 306.7/152.2 and 307.8/153.6, Nature 132.8/132.7 fps; high detail -2 to -6 %); high polygon 138.1/81.3 and 136.5/81.2 MTriangles/s, VS 291.2/286.9 fps. Whether the driver or the PC moved is not told apart: the PC changed since 2026-11-15 and the old build cannot be put back without a restart, and none was made during the runs; a back-to-back run of eaede39 and 35bbb3b in the VM would settle the driver's share. The driver logs (10656 and 8929 lines) have no error, warning, FAULT, timeout or GL error line |
| 2026-11-18 | the test PC's -2 % told apart in the VM: card B, quiet host, SHOT=fb, one boot a run, builds from worktrees; eaede39 (old) and 77b565a (new, the test PC's build plus docs) alternating, then the bisection points d514300 and 3cad39c, then d256cc8 (new plus the program-lookup memo) around one more new | old **23280, 23279, 23291** (mean 23283); new **23221, 23192, 23147, 23177** (mean 23184, -0.4 %); d514300 **23315, 23304**; 3cad39c **23235, 23285**; d256cc8 **23381, 23370** (mean 23376) | Car Chase / Dragothic / Lobby high, old 157.6-158.2 / 187.8-188.3 / 186.8-187.6, new 155.5-157.0 / 184.9-186.4 / 184.2-186.1 fps (-1.1, -1.4, -1.0 %, no overlap), d256cc8 157.5-158.1 / 188.7-188.8 / 187.3-187.9; low detail, Nature and every GPU-bound test unchanged (low detail +0.5 % new). The driver's share of the test PC's -2 % is therefore about 0.4 % (1-1.4 % in the high-detail tests); the rest is the PC (the BIOS at its defaults, EIST/C1E possibly on: install/BAREMETAL.md). Cause, from the HAL's profile (Profile 1, d514300 against 77b565a, per frame): `prog` +15 to +30 % and `prep` +10 to +16 % in every test, `const` +3 %, the same draws and program binds; Car Chase high prep 140.2 -> 154.8, prog 133.6 -> 160.7, const 445.2 -> 462.3 us. The fixed-function keys grew with OpenGL's fields (ffvs_key 68 -> 104 bytes, ffps_key 104 -> 140), which get_prog hashed byte by byte and looked up in its 160-entry table at every draw. d256cc8 compares the key with the program found last first: Car Chase high prog 106.4 us. The HAL lock and the fault frame are older than eaede39 and not in the difference. Scripts and screenshots not in the repository |
| 2026-12-02 | build e390dfb (transparency antialiasing's default the sharpened alpha), card B, quiet host, SHOT=fb, forced 4x and 8x with transparency antialiasing off and on alternating | 4x off **12466, 12450**, on **12431, 12449**; 8x off **8589, 8576**, on **8580, 8578** | the per-test figures in [Transparency antialiasing](#transparency-antialiasing) |

The bisection runs (vsync off, 1024x768x32, a digital monitor as the
primary at 60 Hz, second screen off, builds from separate worktrees), per test (Car Chase,
Dragothic and Lobby low/high fps; Nature fps; fill rate single/multi
MTexels/s; High Polygon 1/8 lights MTriangles/s; EMBM, DOT3, Vertex Shader,
Pixel Shader, Advanced Pixel Shader fps; sprites MSprites/s):

| Run | Car Chase | Dragothic | Lobby | Nature | Fill | HighPoly | EBM | DOT3 | VS | PS | APS | Sprites |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 (21755) | 317.5/141.9 | 311.6/171.6 | 319.3/165.7 | 134.3 | 2985/13492 | 140.3/81.1 | 528.8 | 274.9 | 152.3 | 231.6 | 275.1 | 11.2 |
| HEAD (21389) | | 306.3/169.6 | 308.7/161.1 | | | | | | | | | |
| 2 (22969) | 316.3/155.2 | 325.3/184.9 | 333.6/185.7 | 135.1 | 2969/13523 | 143.2/80.6 | 525.9 | 273.0 | 294.7 | 649.0 | 274.8 | 11.8 |
| 3 (22961) | 317.0/156.4 | 324.2/184.2 | 333.3/185.3 | 135.0 | 2987/13432 | 143.2/80.7 | 528.2 | 273.1 | 296.4 | 650.1 | 274.7 | 37.0 |
| 4 (22979) | 317.5/156.1 | 323.9/184.5 | 333.6/185.8 | 135.0 | 2993/13507 | 143.1/80.6 | 528.5 | 272.7 | 295.9 | 653.0 | 273.9 | 37.0 |

- **The "regression" 23284 -> 21389 is the host, not the driver.** Run 1
  had a capture viewer window (about 45 % of a core) and a remote desktop
  server running, all four host cores at their all-core turbo; run 2 the
  same build without the viewer window (host 58 % idle). Vertex Shader and Pixel Shader at half speed in run 1 were a
  one-off (the VS chain alternated 283 and 119 fps windows, both writing
  one start a refresh). The HAL's profile per frame in run 3 equals run
  2's in every category (Car Chase low: 2110 vs 2080 us a frame in the
  HAL of 2959/2968, const 311/313, vtx 479/478, prog 79/79): the point
  caps and anisotropy cost nothing measurable. Refresh 75 vs 60 Hz and the
  second head were not needed to explain anything.
- `perf kvm stat` would need root (`perf_event_paranoid` 4).
