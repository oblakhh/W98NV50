# Target game list

Status per title. Columns: the DirectX interface the game uses (with the
ContextCreate interface number where logged), the shader level it needs,
the phase in which it becomes testable, and its state. What each game
does, every measurement and the open points are in
[docs/compat.md](../docs/compat.md); this table is the summary.

| Game | Interface | Needs | Phase | Status |
| --- | --- | --- | --- | --- |
| 3DMark2000 v1.1 | DX7 | fixed function | 5 | **Runs.** Default benchmark (1024x768x16, hardware T&L, triple buffering), all 20 tests right: 4306 3DMarks at the 60 Hz vertical blank (2026-11-03), 4318 / 4319 / 4320 after the monks' vertex-spike and handle-table fixes (2026-11-06), 20063 and 20318 with vsync off (2026-11-09). Owner: "flawless". Open: its CPU test "cannot run", the Image Quality tests |
| 3DMark2001 SE | DX8.1 (4) | vs 1.1, ps 1.1-1.4 | 6 | **Runs every test.** 6585 at the vertical blank (2026-11-07); with vsync off 22961-22979 on a quiet host, the owner's 23284 in the owner's own configuration (2026-11-10); 4x FSAA 9259 -> 10338 -> 12249 with colour and Z compression. Advanced Pixel Shader's flashing water blocks were ours and are fixed; its horizon lines are the benchmark's own (the owner's Radeon X800 Pro shows them too) |
| 3DMark03 | DX9 | sm2 (+ sm1 tests) | 7 | Out of scope (Direct3D ends at DX8.1); runs natively on 98 SE |
| Far Cry 1.3x | DX9 | sm2/sm3 | 7 | Out of scope; 98 SE support unverified |
| Dink Smallwood 1.08 (freeware, dinknetwork.com) | DirectDraw | 2D, 8 bpp | 3 | **Runs.** 640x480x8 flip chain: title, game start, walking, in-game menu, quit to the desktop; 59.7 flips a second (2026-11-02); right in clone mode and with the hardware cursor (2026-11-08) |
| Unreal Tournament (GOTY) | DX6/7 (Direct3D renderer) | fixed function | 5 | **Runs.** Played by the owner with sound on QEMU's SB16 (2026-11-07): "ran like a champ" |
| Deus Ex (v1.112fm) | DX7 (3), Direct3D renderer | fixed function | 5 | **Loads and plays** saved games: 4 of 4 loads headless (2026-11-10). The owner's two hangs at "LOADING" (2026-11-07, 2026-11-09, host keyboard and mouse attached) are not reproduced and not explained; the HAL is not waiting there. Sets its brightness ramp at start (mid-grey 128 -> 161) |
| Max Payne (v1.05) | DX8 (4) | fixed function | 5 (D7) | **Runs.** D3D hardware T&L at 640x480x32: menus, New Game, the intro cutscene right (2026-11-07); owner: "looked good", with 4x FSAA "All good" (2026-11-10) |
| Unreal Tournament 2003 demo (v2206) | DX8.1 (4) | fixed function (software vertex processing) | 5 (D7) | **Runs** since mipmapped cube maps (2026-11-07). Owner: "looks great", some frame drops (not measured). Open: whether it switches to hardware vertex shaders when vs 1.1 is offered |
| Max Payne 2 (v1.01, German) | DX9 runtime, DX8-level device | vs 1.1, ps 1.1 when offered | 6 | **Runs with its shaders** (2026-11-07): menus, the comic intro, the in-engine cutscene with its blur, hospital gameplay right; fixed function right before that (D7) |
| Motorhead (Gremlin, 1998, patch p3.1) | DX5 (1) | fixed function | 5 | **Runs**, every light effect: reads its Z buffer back every frame for the lens flares. 142 fps at 1600x1200 and 275 at 1024x768 with vsync off, 60 steady with vsync on (2026-11-13). The 2026-11-10 "VM crash" was the HAL's ContextCreate (fixed). Data track only; quit through its menus (a killed game leaves GDI at its mode and the next start hangs) |
| Sega Bass Fishing (Activision Value, 1999; E:\Sega Bass Fishing, no CD needed) | DX6 per the trace (3); the runtime gives the T&L HAL untransformed vertices | fixed function (hardware T&L, SHADEMODE FLAT on textured strips) | 5 | **Runs** (2026-11-13) at 640x480x16: logos, the attract scenes, the menu, area select, lure selection, fishing. The "polygons all over the place" were ours (flat shading flattened texture coordinates; fixed). Open: a white wedge under the boat and a seam on the underwater water surface, with no reference to judge them |
| Quake III Arena (retail CD 1.11; the CD's 1.32 point release on the games disk since 2026-11-16) | OpenGL (`opengl32` through `r_glDriver`) | GL 1.1, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (all optional) | 8 | **Runs** (2026-11-16, G9): full screen 1024x768x32, `demo001` (1.11) 236 fps and `demo four` (1.32) 234 fps with the defaults; every variant of gate 8.3 completes (multitexture, CVA off, `r_primitives` 1 and 3, `cg_shadows 2`, `r_flares 1`); q3dm0's mirror and portal right in the screenshots. Fixed: `r_primitives 3` passes unit numbers to `glMultiTexCoord2fARB` (the game's bug). Gate 8.3 waits for the owner's look |
| Return to Castle Wolfenstein 1.0 (retail CD, unpatched; single player and multiplayer) | OpenGL (`opengl32` through `r_glDriver`) | GL 1.1, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (all optional) | 8 | **Read on the host** (2026-11-15, compat.md "OpenGL in the owner's games"); not run. No demo in the copy: `checkpoint` needs the multiplayer patch |
| Unreal Tournament, UT2003 demo, Deus Ex: their OpenGL renderers | OpenGL (`OpenGLDrv`, chosen in the `.ini`) | UT2003 demo: `GL_EXT_bgra` and `glDrawRangeElements` required | 8 | **Read on the host** (2026-11-15, compat.md); Unreal Tournament carries the later (2002) renderer, not 432's |
| (on the games disk, not tried: DOS games) | | | | Duke Nukem 3D's DOS setup runs in a DOS box |
| (DX8 titles, to choose) | | | 6 | to choose with the owner |

Not possible without KernelEx (excluded): 3DMark05, 3DMark06.
