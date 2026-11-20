# Game list

The games and benchmarks nv50-legacy is tested with: which DirectX or
OpenGL interface each uses and what it needs of the driver, one line
each, followed by how to handle each title in a test run. This file is
the test-run list; every title's state, measurements and defects are in
[docs/compat.md](../docs/compat.md) (its "Overview" table has the state
of each, the linked section the detail). Open items (the titles still to
choose, the OpenGL games to supply) are in
[docs/open-points.md](../docs/open-points.md), section "Applications".

In the reference VM the games live on the games disk (E:), CD images go
in through the QEMU monitor (data tracks only); on the test PC they are
copied to `C:\GAMES` ([docs/testing.md](../docs/testing.md) 4.2).

| Game | Interface | Needs | Results |
| --- | --- | --- | --- |
| 3DMark2000 v1.1 | DX7 | fixed function, hardware T&L | [compat.md](../docs/compat.md#3dmark2000-v11) |
| 3DMark2001 SE | DX8.1 | vs 1.1, ps 1.1-1.4 | [compat.md](../docs/compat.md#3dmark2001-se) |
| 3DMark03, 3DMark05, 3DMark06, Far Cry 1.3x | DX9 | shader model 2 or 3: out of scope, not run | [compat.md](../docs/compat.md#dx9-titles) |
| Dink Smallwood 1.08 | DirectDraw | 2D, 8 bpp | [compat.md](../docs/compat.md#dink-smallwood-108) |
| Unreal Tournament (GOTY) | DX6/7 (Direct3D renderer) | fixed function | [compat.md](../docs/compat.md#unreal-tournament-goty) |
| Deus Ex (v1.112fm) | DX7, Direct3D renderer | fixed function, a gamma ramp | [compat.md](../docs/compat.md#deus-ex-v1112fm) |
| Max Payne (v1.05) | DX8 | fixed function | [compat.md](../docs/compat.md#max-payne-v105) |
| Unreal Tournament 2003 demo (v2206) | DX8.1 | fixed function (hardware T&L with vs 1.1 offered), ps 1.1 | [compat.md](../docs/compat.md#unreal-tournament-2003-demo-v2206) |
| Max Payne 2 (v1.01) | DX8-level device | vs 1.1, ps 1.1 when offered | [compat.md](../docs/compat.md#max-payne-2-v101) |
| Motorhead (patch p3.1) | DX5 | fixed function; reads its Z buffer back every frame | [compat.md](../docs/compat.md#motorhead) |
| Sega Bass Fishing | DX6 | fixed function, hardware T&L, flat shading | [compat.md](../docs/compat.md#sega-bass-fishing) |
| Quake 2 (3.14; the 3.20 executable on the test PC) | OpenGL | GL 1.1, `WGL_EXT_swap_control` (optional) | [compat.md](../docs/compat.md#quake-2-the-retail-cd-and-quake-iii-arena-111) |
| Quake III Arena (1.11 and 1.32) | OpenGL | GL 1.1, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (all optional) | [compat.md](../docs/compat.md#quake-iii-arena-111-and-132-in-the-vm) |
| Return to Castle Wolfenstein 1.0 | OpenGL | as Quake III; `GL_NV_fog_distance` with its cvar on | [compat.md](../docs/compat.md#return-to-castle-wolfenstein-10-in-the-vm) |
| Unreal Tournament 436 with its OpenGL renderer | OpenGL | GL 1.1; uses `GL_SGIS_texture_lod` and the edge clamp without asking | [compat.md](../docs/compat.md#unreal-tournament-436-with-its-opengl-renderer-in-the-vm) |
| Unreal Tournament 2003 demo with its OpenGL renderer | OpenGL | `GL_EXT_bgra` and `glDrawRangeElements` required | [compat.md](../docs/compat.md#unreal-tournament-2003-demo-2206-with-its-opengl-renderer-in-the-vm) |
| Deus Ex with its OpenGL renderer (not run) | OpenGL | as Unreal Tournament's, plus `GL_EXT_fog_coord` (optional) | [compat.md](../docs/compat.md#deus-ex-1112fm-the-opengl-renderer) |
| Duke Nukem 3D Atomic | DOS, VBE 2.0, 800x600 | a full-screen DOS box | [compat.md](../docs/compat.md#duke-nukem-3d-in-a-full-screen-dos-box) |
| Doom and Doom II | DOS | a full-screen DOS box | [compat.md](../docs/compat.md#doom-and-doom-ii-in-a-full-screen-dos-box) |

## Handling in a test run

The short form for a test run; what each title does behind these rules,
and the evidence, is in its section of `docs/compat.md`.

- **Benchmarks** compare only on a quiet host, run back to back
  ([docs/testing.md](../docs/testing.md) 4.3); `tools/vm/run3dm.sh` runs
  3DMark2001 SE with the driver's vsync off and no frame limit.
- **DirectInput games** (Motorhead, Sega Bass Fishing) ignore
  `keybd_event`; drive them with QEMU's `sendkey` or nvinput.vxd's keys.
  QEMU's PS/2 mouse needs `mouse_set 2` once per VM start
  (`docs/compat.md` "How applications are run and judged").
- **Motorhead**: quit through its menus (Esc, Quit to menu, Esc, Yes),
  never by killing it. Options: `E:\Motorhead\Game\MotorHead.CFG`.
- **Sega Bass Fishing**: Enter in a 3D attract scene skips ahead, Enter
  on the title reached that way opens the menu; EXIT ends the game.
- **Quake III Arena and Wolfenstein archive every setting at exit**: put
  the configuration file (`q3config.cfg`, `wolfconfig.cfg`) and the files
  Wolfenstein writes on E: back around each run. Console commands in a
  game need their slash.
- **Quake 2 3.14 and Quake III 1.11 want their CD in the drive**; the
  3.20 executable and Quake III 1.32 do not.
- **Unreal Tournament and the UT2003 demo**: choose the renderer in a
  copy of the `.ini` given with `-ini=`/`-userini=`. The UT2003 demo's
  benchmark batch files return at once: wait for
  `Benchmark\Results\avgfps-*.log`.
- **Duke Nukem 3D** needs a PIF with a fixed DPMI memory size (16384 KB
  or more instead of "Auto").
