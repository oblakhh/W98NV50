# Game list

The games and benchmarks nv50-legacy is tested with: which DirectX or
OpenGL interface each uses, what it needs of the driver, and its state,
one line each, followed by how to handle each title in a test run. What
each game does, every measurement and its defects are in
[docs/compat.md](../docs/compat.md); this table is the summary. Open
items (the titles still to choose, the OpenGL games to supply) are in
[docs/open-points.md](../docs/open-points.md), section "Applications".

In the reference VM the games live on the games disk (E:), CD images go
in through the QEMU monitor (data tracks only); on the test PC they are
copied to `C:\GAMES` ([docs/testing.md](../docs/testing.md) 4.2).

| Game | Interface (ContextCreate interface) | Needs | State |
| --- | --- | --- | --- |
| 3DMark2000 v1.1 | DX7 | fixed function, hardware T&L | **Runs**, all 20 tests right; 20318 with vsync off (2026-11-09). Its CPU test reports that it cannot run; the Image Quality tests are not run |
| 3DMark2001 SE | DX8.1 (4) | vs 1.1, ps 1.1-1.4 | **Runs every test**: 22961-22979 with vsync off on a quiet host (2026-11-10), 23381 (2026-11-18); on the test PC 19981-20414 (2026-11-15 to 2026-11-18); 4x FSAA 12249 with colour and Z compression. Its Advanced Pixel Shader horizon lines are the benchmark's own |
| 3DMark03, 3DMark05, 3DMark06, Far Cry 1.3x | DX9 | shader model 2 or 3 | Out of scope (Direct3D ends at DX8.1); 3DMark05/06 need Windows 2000 or later |
| Dink Smallwood 1.08 (freeware, dinknetwork.com) | DirectDraw | 2D, 8 bpp | **Runs**: 640x480x8 flip chain, 59.7 flips a second (2026-11-02); right in clone mode and with the hardware cursor (2026-11-08) |
| Unreal Tournament (GOTY) | DX6/7 (Direct3D renderer) | fixed function | **Runs** (2026-11-07) |
| Deus Ex (v1.112fm) | DX7 (3), Direct3D renderer | fixed function | **Loads and plays** saved games; sets its brightness ramp at start. Slow loads in the VM are its disk in PIO mode (DMA cures it) |
| Max Payne (v1.05) | DX8 (4) | fixed function | **Runs** with D3D hardware T&L, also with forced 4x FSAA (2026-11-10) |
| Unreal Tournament 2003 demo (v2206) | DX8.1 (4) | fixed function (hardware T&L with vs 1.1 offered), ps 1.1 | **Runs**; fly-by Antalus 249-250 fps (2026-11-16), 238.7 on the test PC (2026-11-18). Its occasional frame drops in play are not measured |
| Max Payne 2 (v1.01, German) | DX8-level device (its files name d3d8.dll and d3d9.dll; which it calls is not recorded) | vs 1.1, ps 1.1 when offered | **Runs with its shaders** (2026-11-07) |
| Motorhead (Gremlin, 1998, patch p3.1) | DX5 (1) | fixed function; reads its Z buffer back every frame | **Runs**, every light effect: 142 fps at 1600x1200 and 275 at 1024x768 with vsync off, 60 steady with vsync on (2026-11-13) |
| Sega Bass Fishing (Activision Value, 1999) | DX6 per the trace (3); the runtime gives the T&L HAL untransformed vertices | fixed function, hardware T&L, flat shading | **Runs** at 640x480x16: logos, attract scenes, menu, lure selection, fishing; the water right (2026-11-17) |
| Quake 2 (retail CD, 3.14; the 3.20 executable on the test PC) | OpenGL (`gl_driver` opengl32) | GL 1.1, `WGL_EXT_swap_control` (optional) | **Runs**: gates 8.1 and 8.2 passed (2026-11-17); `demo1` 382 fps on the test PC |
| Quake III Arena (retail CD 1.11; the CD's 1.32 point release) | OpenGL (`r_glDriver` opengl32) | GL 1.1, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (all optional) | **Runs**: gate 8.3 passed (2026-11-16); `demo four` (1.32) 234 fps in the VM, 299 on the test PC |
| Return to Castle Wolfenstein 1.0 (retail CD, unpatched) | OpenGL (`r_glDriver` opengl32) | as Quake III; `GL_NV_fog_distance` with its cvar on | **Runs**: single player and a multiplayer map; gate 8.4 passed (2026-11-17). No demo in the copy (`checkpoint` needs the multiplayer patch) |
| Unreal Tournament 436 with its OpenGL renderer (2002) | OpenGL (`OpenGLDrv`, chosen in the `.ini`) | GL 1.1; uses `GL_SGIS_texture_lod` and the edge clamp without asking | **Runs**: gate 8.7 passed with the game's own lightmap flicker (2026-11-17) |
| Unreal Tournament 2003 demo with its OpenGL renderer | OpenGL (`OpenGLDrv`) | `GL_EXT_bgra` and `glDrawRangeElements` required | **Runs** its benchmarks and a ten-minute match; gate 8.9 passed (2026-11-18) |
| Deus Ex with its OpenGL renderer | OpenGL | as Unreal Tournament's, plus `GL_EXT_fog_coord` (optional) | Read on the host, not run |
| Duke Nukem 3D Atomic | DOS, VBE 2.0, 800x600 | a full-screen DOS box | **Runs** on the test PC, no wrong pictures; 82 % of its frames at the full rate (2026-11-19) |

Not possible without KernelEx (excluded): 3DMark05, 3DMark06.

## Handling in a test run

- **Benchmarks** compare only on a quiet host, run back to back
  ([docs/testing.md](../docs/testing.md) 4.3); `tools/vm/run3dm.sh` runs
  3DMark2001 SE with the driver's vsync off and no frame limit.
- **DirectInput games** (Motorhead, Sega Bass Fishing) ignore
  `keybd_event`; drive them with QEMU's `sendkey` or nvinput.vxd's keys.
  QEMU's PS/2 mouse needs `mouse_set 2` once per VM start.
- **Motorhead**: quit through its menus (Esc, Quit to menu, Esc, Yes); a
  killed game leaves GDI at its mode and the next start hangs. Options
  live in `E:\Motorhead\Game\MotorHead.CFG`. Data track only.
- **Sega Bass Fishing**: `E:\Sega Bass Fishing`, no CD needed. Enter in a
  3D attract scene skips ahead, Enter on the title reached that way opens
  the menu; EXIT ends the game cleanly.
- **Quake III Arena and Wolfenstein archive every setting at exit**: put
  the configuration file (`q3config.cfg`, `wolfconfig.cfg`) back before
  each run. Console commands in a Wolfenstein game need their slash; its
  briefing's arrow is clicked in the bottom right corner. Wolfenstein
  writes autosaves, `current.svg` and `hunkusage.dat` on E: (the
  multiplayer `wolfconfig_mp.cfg` and `rtcwkey`): put them back after.
- **Quake 2 3.14 and Quake III 1.11 want their CD in the drive**; the
  3.20 executable and Quake III 1.32 do not.
- **Unreal Tournament and the UT2003 demo**: choose the renderer in a
  copy of the `.ini` given with `-ini=`/`-userini=`, so the installed
  files stay untouched. The UT2003 demo's benchmark batch files return at
  once under COMMAND.COM: wait for `Benchmark\Results\avgfps-*.log`.
- **Duke Nukem 3D** needs a PIF with a fixed DPMI memory size (16384 KB
  or more instead of "Auto"; `docs/compat.md`).
