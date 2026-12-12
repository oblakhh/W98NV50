# The OpenGL programs by GL level, 2026-11

The record of the OpenGL programs' runs in the reference VM from the
first runs with the 0.9.0 ICD (2026-11-20) through GL 1.2.1, 1.3.0 and
the GL 1.4 test programs at 1.3.0 to GL 1.4.0 (2026-11-27 and
2026-11-28), program by program and level by level, as `docs/compat.md`
held them. It is kept for whoever needs what a program did at an
earlier level or build. Each program's present state, what it asks for
and what it takes is in its section of `docs/compat.md`. Moved here
unchanged on 2026-12-06 (the consolidation plan's DC7): the section
links in the text point to `docs/compat.md` as it stood then. This file
is part of the archive and is not edited.

Contents: Demos and the NeHe lessons in the VM: first runs · The OpenGL
programs at GL 1.2.1 · The OpenGL programs at GL 1.3.0 · The GL 1.4
test programs at GL 1.3.0 · The OpenGL programs at GL 1.4.0

## Demos and the NeHe lessons in the VM: first runs

**State: every demo with an OpenGL renderer starts and reaches play
with no stub called; 46 of the 48 NeHe lessons draw, none calls a stub;
the GL errors left are the programs' own.** Card B through nv50gl.dll
in the VM, the driver's vsync setting off, sound on (SB16): first runs
with the build of 4138744 (nv50gl.dll 0.9.0, before the GL 1.1
completion, `docs/history/plans/gl11-plan.md`, 2026-11-20 and 2026-11-21), and
a retest of the demos and every NeHe lesson with the build of d1e5d8a
(the GL 1.1 completion, 2026-11-21; Soldier of Fortune II and Elite
Force's single player only in the first runs). Each run: started,
played or watched for about a minute, quit; nothing measured beyond the
GLQuake timedemo. What a program logs as a stub (`<name> not
implemented`, once per process) or as a GL error (`<entry>: GL error
...: <the arguments or the reason>; the first from this entry`) is the
ICD's debugcon output between the program's start and its end; no run
logged a `FAULT`, an `[E]` line or a fence timeout (debugcon and COM1).
The downloads, their sources and checksums, the scripts, logs and
pictures are not in the repository; how each is installed and started:
[tests/games.md](../tests/games.md).

| Program | What ran | Renderer, pixel format | Stubs called; GL errors (the build of d1e5d8a unless marked) |
| --- | --- | --- | --- |
| Serious Sam: The First Encounter demo (1.00c) | the intro fly-by, the menu, a new game on Easy (Karnak) for a minute, quit (the AfterSam advertisement window follows) | "640x480xDesktop ICD fullscreen", format 1 (32 bpp, depth 24, stencil 8); `SeriousSam.log`: "OpenGL context created:" with the driver's `GL_VENDOR` | none, no GL error; one texture logs "level 0 now 1x1: the other levels must be given again" (21 with the 0.9.0 build, which lacked `glGetTexLevelParameteriv`) |
| Serious Sam: The Second Encounter demo | the intro, the menu, a new game on Easy (Palenque) for a minute, quit | format 1 | none, no GL error, no texture level line |
| Star Wars Jedi Knight II: Jedi Outcast demo (single player) | the menu, `map demo` (the demo's only map; the opening crawl, the first room) | format 3 (16 bpp, depth 16) with the `r_colorbits 16` its `jk2config.cfg` holds (format 1 at 32); `qconsole.log`: "...using" `GL_EXT_texture_env_add`, `GL_EXT_texture_filter_anisotropic`, `GL_EXT_texture_edge_clamp`, `WGL_EXT_swap_control`, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`; "GL_EXT_point_parameters not found", no texture compression | none; the two array-lock errors (below) |
| Star Trek Voyager: Elite Force demo (single player, `stvoy.exe`; the 0.9.0 build) | the menu, `map borg1`, the opening cutscene | format 1; "...using" `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`, `WGL_EXT_swap_control`; `GL_S3_s3tc` and `WGL_3DFX_gamma_control` not found | none; the two array-lock errors |
| Elite Force Holomatch (`stvoyHM.exe`, in the same install) | `+map hm_borg2`, the arena | format 1 | none, no GL error |
| Soldier of Fortune II demo (single player; the 0.9.0 build) | the menu, Single Player, Colombia: Temple Ruins, the jungle | format 1; "GAMMA: hardware w/ 1 overbright bits"; not found: `GL_ARB_multisample`, `GL_ATI_pn_triangles`, `GL_EXT_point_parameters`, `GL_EXT_secondary_color`, `GL_NV_fence`, `GL_NV_register_combiners`, `GL_NV_vertex_array_range` | none; the two array-lock errors |
| Medal of Honor: Allied Assault demo (single player) | the menu (the OSS office), `+map m3l3`: the briefing, the level's first trench | 800x600, format 1; "...using" multitexture, CVA, `GL_EXT_texture_env_add`, `WGL_EXT_swap_control`; "...ignoring GL_EXT_texture_env_combine"; `qconsole.log`: "glDrawPixels w/ BGR: 303952 clocks", "w/ RGB: 305902 clocks", "DrawBackground: using glDrawPixels with BGR data" | none (`glDrawPixels` and `glPixelZoom` were stubs in 0.9.0); `glOrtho` GL_INVALID_VALUE (below); the two array-lock errors |
| American McGee's Alice demo | the EA and Rogue logos, the menu; with the 0.9.0 build also a new game on Easy: the intro cinematic in the engine, the first level | format 1 with the `r_colorbits 32` its `config.cfg` holds; format 3 (16 bpp, depth 16, no stencil) in the first run | none, no GL error |
| GLQuake 0.97 with the Quake shareware 1.06 data | `timedemo demo1` (969 frames, 640x480x16 full screen): typed in the console 709-722 fps, three runs, the console's slide covering part of the first frames; after `scr_conspeed 99999` 946-951 fps, three runs (host idle but for the VM) | GLQuake sets 640x480x16; format 1 (R5G6B5, depth 24, stencil 8); asks `wglGetProcAddress("glColorTableEXT")` (null: no paletted textures) | none, no GL error |
| Half-Life: Uplink (`hldemo.exe -gl`; the renderer chosen in Configuration > Video > Video modes > OpenGL) | a new game on Easy: the first corridor | format 1 (R5G6B5, depth 24, stencil 8) at 640x480x16 | none, no GL error |

The pictures (capture frames and GDI screenshots) look right by eye.
GLQuake's first run with the 0.9.0 build gave 391.1 fps for the same
timedemo (2.5 s); its way of starting it is not on record, so the two
builds are not compared here (a comparison is two builds back to back
on one boot, [testing.md](testing.md) 4.3).

**Jedi Knight II's colours and brightness.** The capture device
delivers the main menu in the right colours: its frame as capd keeps
it (`latest.jpg`) and `capshot.py --raw` have a mean colour of 38, 47,
137 over the picture, where the GDI screenshot has 22, 27, 71. The green
title and magenta background of the first runs came from `capshot.py`'s
plane swap, which took this dark-blue frame for a swapped one (115, 52,
179, the border 128, 0, 128); its test is a gamut check since
([environment.md](environment.md) 5.14). The capture is brighter than the
screenshot because of the engine's overbright ramp: the game sets a
ramp that reaches full at 128 (COM1: `gamma set: a ramp (R 0000 ffff
ffff ... at 0/128/255)`) and draws the frame at half, so the screen
shows twice what GDI reads back (in play 33, 32, 68 on the capture
against 21, 20, 33). `qconsole.log`'s "GAMMA: hardware w/ 0 overbright
bits" is printed at renderer start before the ramp is chosen;
`gfxinfo` afterwards says "1 overbright bits". With `+set
r_ignorehwgamma 1` the game says "GAMMA: software w/ 0 overbright bits"
at start and in `gfxinfo`, sets no ramp (no `gamma set` line on COM1),
brightens its frame itself, and capture and screenshot agree (menu 38,
46, 139 and 43, 53, 128; in play 21, 21, 45 and 28, 27, 46). Mean
colours over the 4:3 picture, the capture's at 1440x1080; the reference
VM, 2026-11-21. The ramp reaches the LUT as the game gives it
(`core/disp/design.md` 10).

**The array-lock errors.** Jedi Knight II, Elite Force (single player),
Soldier of Fortune II and Medal of Honor, all Quake III engine
derivatives, each log `glLockArraysEXT: GL error 501
(GL_INVALID_VALUE): first 0, count 0` and then `glUnlockArraysEXT: GL
error 502 (GL_INVALID_OPERATION): no lock held` once: a lock of no
elements, which `GL_EXT_compiled_vertex_array` refuses (Mesa gives the
same error), and the unlock that follows it without a lock. The games'
own error, not the driver's; the pictures are not affected. Elite Force
Holomatch logs it in some runs and not in others, whatever the build
([at GL 1.2.1](#the-opengl-programs-at-gl-121): two of seven runs).

**Medal of Honor's glOrtho error** is `glOrtho(0, 0, 0, 0, -1000,
1000)` once at renderer start (`l 0.000, r 0.000, b 0.000, t 0.000, n
-1000.000, f 1000.000` in the error line): left equal to right, which
GL 1.1 answers with GL_INVALID_VALUE (Mesa too), from the game's
`DrawBackground` timing before it knows the window's size. The menu,
the briefing and the loading screens draw right (capture frames, the
reference VM, 2026-11-21).

**Installing and starting them** is `tests/games.md`. What the
programs do on the way: GLQuake's setup finds the Quake folder by itself
and copies 3dfx's MiniGL `opengl32.dll` beside `glquake.exe`, which
would replace Windows' `opengl32.dll` and with it nv50gl.dll (its
checkbox takes neither clicks nor keys); GLQuake 0.97 runs the shareware
data (`id1\pak0.pak` of 1.06) without complaint. Half-Life: Uplink's
first choice of OpenGL in Video modes opens Internet Explorer on its "3D
info site". **Unreal (1998)** has no freely distributed demo of its own;
the demo bundled with Sound Blaster Live! cards ("Unreal Special
Edition") carries `GlideDrv`, `SGLDrv` and `SoftDrv` only
(`Default.ini`: `GameRenderDevice=SoftDrv.SoftwareRenderDevice`), no
OpenGL renderer, and is not run.

**The NeHe lessons** (the Visual C++ builds of lessons 1 to 48, from
the Wayback Machine's copies of `nehe.gamedev.net/data/lessons/vc/`, run
from the CD image with the lesson's folder as working directory, the
"Start FullScreen?" box answered No, a GDI screenshot after 6 s, Esc;
the build of d1e5d8a, the reference VM, 2026-11-21). None calls a stub;
each draws what the lesson describes, judged by eye from the
screenshots: the display lists (12), the bitmap, outline and textured
outline fonts through `wglUseFontBitmaps` and `wglUseFontOutlines` (13,
14, 15), the 2D font (17), the line game (21), the bump mapping with
`glPixelTransferf` (22), the token and extension list (24), the
radial blur through `glCopyTexImage2D` (36), the cel shading with a 1D
texture (37), the physics text (39), the FreeType text (43), the lens
flare (44).

| Lessons | What the ICD logs besides the start and end |
| --- | --- |
| 1-18, 20, 22-29, 31-40, 42-45, 48 | nothing |
| 19, 21 | `glHint` for point and line smoothing "kept, not followed"; 21 does not end on Esc and is closed with WM_CLOSE |
| 30 | `glRotatef: GL error 502 (GL_INVALID_OPERATION): between glBegin and glEnd`: the lesson's own error (a `glRotatef` inside a `glBegin` in its display list) |
| 46 (FSAA) | `glEnable`/`glDisable(GL_MULTISAMPLE_ARB)` GL_INVALID_ENUM, GL's answer without `GL_ARB_multisample` (the lesson asks for `WGL_ARB_multisample`, draws without it and calls `glEnable` regardless) |
| 41 (volumetric fog) | quits before its window: it requires `GL_EXT_fog_coord` (its own check, no message) |
| 47 (Cg) | does not start: `cgGL.dll` is not on the machine (Windows' "Error Starting Program") |

Which of the former stubs the programs called with the 0.9.0 build
(first runs, 2026-11-20 and 2026-11-21; a list that was never defined
drew nothing):

| Program | Former stubs called |
| --- | --- |
| Serious Sam (both demos) | `glGetTexLevelParameteriv` |
| Medal of Honor | `glDrawPixels`, `glPixelZoom` |
| NeHe 12, 28, 30, 44 | `glGenLists`, `glNewList`, `glEndList` (`glCallList`) |
| NeHe 17, 21, 24 | the same and `glListBase` (`glCallLists`) |
| NeHe 13 (`wglUseFontBitmaps`) | `glGenLists`, `glListBase`, `glPushAttrib`, `glPopAttrib`, `glRasterPos2f` |
| NeHe 14, 15 (`wglUseFontOutlines`), 39 | `glGenLists`, `glNewList`, `glEndList`, `glListBase`, `glPushAttrib`, `glPopAttrib` |
| NeHe 43 (FreeType) | as 14, and `glRasterPos2f`; its `glPushMatrix` GL_STACK_OVERFLOW and `glPopMatrix` GL_STACK_UNDERFLOW came from the `glPushAttrib` stub |
| NeHe 32 (picking) | the list entries, `glLoadName` |
| NeHe 22 (bump mapping) | `glPixelTransferf` |
| NeHe 36 (radial blur) | `glCopyTexImage2D` |
| NeHe 37 (cel shading) | `glTexImage1D`, `glBindTexture(GL_TEXTURE_1D)`, `glEnable(GL_TEXTURE_1D)` |

**Lesson 32's picking hits.** Clicks aimed at its moving targets from
the capture device's latest frame (a red blob's position and speed in
two frames 0.15 s apart, a click through nvagent where it will be;
a GDI screenshot takes 2.4 s, too slow to aim) score a hit: "Score: 1"
in the lesson's status line after 17 clicks; four runs with about 70
clicks in all log no GL error (the reference VM, 2026-11-21). The
selection path itself is judged by the scene `select/pick`.

## The OpenGL programs at GL 1.2.1

**State: no program reads the version number; every OpenGL program
the VM has run starts and reaches play with `GL_VERSION`
1.2.1 (release 0.9.0), each as it did at 1.1.0: the same entries
asked for, the same "...using" and "not found" lines, no stub, no new
GL error, no `FAULT`, `[E]` or fence timeout.** The version step of
`docs/history/plans/gl13-plan.md` (section 5): the renderers read on the host
first, then each program run in the reference VM with card B on the
build that names 1.2.1 and reports `GL_EXT_texture3D` and
`GL_EXT_separate_specular_color` (2026-11-22). Logs, scripts and
pictures are not in the repository.

**What the renderers ask of the version** (`python3 -I
tools/linux/glstrings.py --aggregate [--archives]` over `$GAMES_SRC`'s
Quake 2, Quake III Arena, Wolfenstein, Unreal Tournament, the UT2003
demo's installer and Deus Ex, and over the demos' executables and
renderers copied out of the VM: both Serious Sams' `Engine.dll`,
`jk2sp.exe`, `stvoy.exe`, `stvoyHM.exe`, `SoF2.exe`, `MOHAADemo.exe`,
`alice.exe`, `glquake.exe`, Half-Life's `hw.dll` and `hldemo.exe`,
Quake III 1.32's `quake3.exe`, and the 48 NeHe lessons; with a scan of
their ASCII and UTF-16 strings for version numbers; 2026-11-22):

- **No version comparison.** The games' renderers print the string
  (`GL_VERSION: %s`); Alice and Medal of Honor also stop on a NULL one
  ("OPENGL Version string is NULL"). No "1.2" or "1.3", no number
  parsed next to the GL strings.
- **GL 1.2 core names**: the Serious Engine (both demos) names
  `glDrawRangeElements`, `glTexImage3D`, `glTexSubImage3D` and
  `glCopyTexSubImage3D` beside their `EXT` names, in its table of
  function names (with `glBlendColorEXT`, `glBlendEquationEXT`,
  `glColorTableEXT` and the NV entries); at 1.2.1 it asks
  `wglGetProcAddress` for none of them (six names The First Encounter,
  seven The Second, every one read with `GlLog` = 1). The UT2003 demo's renderer
  asks for `glDrawRangeElements` by that name, which
  `GL_EXT_draw_range_elements` hands out at 1.1 and the version at 1.2.
- **GL 1.3 core names**: the OpenGL renderers of Unreal Tournament and
  Deus Ex name `glCompressedTexImage2D` and `glCompressedTexSubImage2D`
  as UTF-16 strings beside the `ARB` names; neither asks for them at
  1.3.0 ([below](#the-opengl-programs-at-gl-130)); nothing names
  `glActiveTexture` or the other core multitexture names.
- **The imaging subset**: no program names `glBlendColor` or
  `glBlendEquation`; only the Serious Engine names the `EXT` forms and
  does not ask for them. No `GL_EXT_blend_*` row is needed for 1.2.1.

**The runs** (each started from nvagent as in
[tests/games.md](../tests/games.md), played or watched for a minute,
quit; the ICD's debugcon lines and COM1 between start and end; the
pictures by GDI screenshot or the capture device):

| Program | What ran at 1.2.1 | Against 1.1.0 |
| --- | --- | --- |
| Serious Sam TFE demo | the intro, the menu, a new game on Easy (Karnak) | `SeriousSam.log` the same but for the version; the one "level 0 now 1x1" line |
| Serious Sam TSE demo | the intro, the menu, a new game on Easy (Palenque, under water) | the same, no texture level line |
| Jedi Knight II demo | `+map demo`: the crawl, the opening, play | the same extension lines; the two array-lock errors |
| Elite Force (single player) | `+map borg1`: the cutscene | the same; the two array-lock errors |
| Elite Force Holomatch | `+map hm_borg2`, the arena, seven runs | the two array-lock errors in two of four runs on the 1.2.1 build and in none of three on a 1.1.0 build of the same session; the 1.2.1 build gives both outcomes, so they follow the run (what the first frames draw), not the version |
| Soldier of Fortune II demo | `+map demo_col3`: the jungle | the same lines; the two array-lock errors |
| Medal of Honor demo | `+map m3l3`: the briefing, the trench, Quit | the same; `glOrtho` and the array-lock errors; `DrawBackground` took RGB this time (309346 against 308790 clocks: its own timing decides) |
| Alice demo | the menu, a new game on Easy: the intro in the engine, the first level | the same, no GL error |
| GLQuake 0.97 | `timedemo demo1`: 718.8 fps, 717.6 with the 1.1.0 build right before (the console's method, 640x480x16) | the same; `glColorTableEXT` asked, NULL |
| Half-Life: Uplink | a new game on Easy: the first corridor | the same, no GL error |
| Quake 2 3.14 | `timedemo 1`, `map demo1.dm2`, 1024x768 full screen: 381.9 and 386.9 fps | the same lines; `wglSwapIntervalEXT` only |
| Quake III Arena 1.32 | `demo four`, 1024x768x32: 324.0 fps; the demo played | the same lines |
| Wolfenstein 1.0 (single player) | the intro, the menu, `spmap escape1`, the briefing, the opening in the cell | the same lines |
| Unreal Tournament 436, OpenGLDrv | `DM-Turbine` botmatch at 1024x768x32 | the same "Device supports" list and entries |
| UT2003 demo, OpenGL | the fly-by Antalus, four runs: 204.5, 204.5, 204.6, 204.2 | the same entries, `glDrawRangeElements` by its core name; no GL error |
| NeHe lessons 1-48 | each windowed, a GDI screenshot after 6 s | the same as the GL 1.1 retest (above), lesson by lesson; 24 lists the version 1.2.1 with the driver's name and release |

The frame rates are the day's, not a comparison with the older records
above (other builds, host load average about 1). The Windows 98 OpenGL
screen savers are not installed in the reference VM (only the Channel
Screen Saver) and were not run.

## The OpenGL programs at GL 1.3.0

**State: no program reads the version number or asks for a GL 1.3
core entry; every OpenGL program the VM has run starts and reaches play
with `GL_VERSION` 1.3.0 (release 0.9.0) as it did at 1.2.1: the
same entries asked for, the same "...using" and "not found" lines, no
stub, no new GL error, no `FAULT`, `[E]` or fence timeout. Deus Ex's
OpenGL renderer runs too. Unreal Tournament's and Deus Ex's renderers
do not ask for `glCompressedTexImage2D` or `glCompressedTexSubImage2D`,
which they name. NeHe lesson 46's `glEnable(GL_MULTISAMPLE_ARB)` is
taken without an error.** The version step of `docs/history/plans/gl13-plan.md`
(section 5): the renderers read on the host first, then each program
run in the reference VM with card B on the build that names 1.3.0 and
reports `GL_ARB_texture_env_dot3` and `GL_ARB_texture_border_clamp`
(2026-11-23). Logs, scripts and pictures are not in the repository.

**What the renderers ask of GL 1.3** (a scan of the same files as at
1.2.1 for the 1.3 core names, exact, ASCII and UTF-16: `glActiveTexture`,
`glClientActiveTexture`, `glMultiTexCoord*`, `glCompressedTex*`,
`glGetCompressedTexImage`, `glSampleCoverage`, `glLoadTransposeMatrix*`,
`glMultTransposeMatrix*`, their `ARB` forms, "1.3" and the 1.3
extension names; 2026-11-23):

- **No version comparison**, no "1.3" string.
- **Core names**: only Unreal Tournament's and Deus Ex's
  `OpenGlDrv.dll` (`glCompressedTexImage2D`,
  `glCompressedTexSubImage2D`, UTF-16, beside the `ARB` names in ASCII
  and `_GL_ARB_texture_compression`). Wolfenstein's `gl\openglv3.dll`
  and `openglv5.dll` name `glMultiTexCoord4f`: they are OpenGL
  implementations of their own (their exports), not the game.
- **`ARB` names of 1.3's features**: `glActiveTextureARB`,
  `glClientActiveTextureARB` and `glMultiTexCoord*ARB` in every Quake III
  engine game, both Serious Sams, Unreal Tournament, Deus Ex and NeHe
  lesson 22 (`GL_ARB_multitexture`, reported as before);
  `glCompressedTexImage2DARB` in Medal of Honor ("...GL_ARB_texture_compression
  not found", as before); `GL_ARB_multisample` and the `WGL_ARB`
  pixel-format names in Soldier of Fortune II ("not found", as before)
  and lesson 46; `GL_ARB_texture_compression` and `WGL_ARB_pixel_format`
  in the Serious Engine, not asked for.

**The runs** (each started from nvagent as in
[tests/games.md](../tests/games.md), played or watched for a minute,
quit; the ICD's debugcon lines and COM1 between start and end, the
`wglGetProcAddress` names with `GlLog` = 1 where every name counts; the
pictures by GDI screenshot or the capture device):

| Program | What ran at 1.3.0 | Against 1.2.1 |
| --- | --- | --- |
| Serious Sam TFE demo | the intro, the menu, a new game on Easy (Karnak) | `SeriousSam.log` the same but for the version; the same six names (`GlLog` = 1); the one "level 0 now 1x1" line |
| Serious Sam TSE demo | the intro, the menu, a new game on Easy (Palenque, under water) | the same, the same seven names (`GlLog` = 1) |
| Jedi Knight II demo | `+map demo`: the crawl, the opening, play to the first checkpoint | the same extension lines; the two array-lock errors |
| Elite Force (single player) | `+map borg1`: the briefing text, the cutscene | the same; the two array-lock errors |
| Elite Force Holomatch | `+map hm_borg2`, the arena | the same; the two array-lock errors this run (they follow the run, as at 1.2.1) |
| Soldier of Fortune II demo | `+map demo_col3`: the jungle | the same lines ("GL_ARB_multisample not found"); the two array-lock errors |
| Medal of Honor demo | `+map m3l3`: the briefing, the trench | the same; `glOrtho` and the array-lock errors |
| Alice demo | the menu, a new game on Easy: the intro in the engine, the first level | the same, no GL error |
| GLQuake 0.97 | `timedemo demo1` in its console: 718.2 and 719.2 fps (640x480x16) | the same; `glColorTableEXT` asked, NULL |
| Half-Life: Uplink | a new game on Easy: the first corridor | the same, no entry asked, no GL error |
| Quake 2 3.14 | `+set timedemo 1 +map demo1.dm2`, 1024x768 full screen: 382.1 fps; the demo played | the same lines; `wglSwapIntervalEXT` only |
| Quake III Arena 1.32 | `demo four`, 1024x768x32: 321.1 fps; the demo played | the same lines |
| Wolfenstein 1.0 (single player) | the intro, `spmap escape1`, the briefing, the opening in the cell | the same lines |
| Unreal Tournament 436, OpenGLDrv | `DM-Turbine` botmatch at 1024x768x32 | the same "Device supports" list; twelve names asked (`GlLog` = 1): `glLockArraysEXT`, `glUnlockArraysEXT`, the eight `glMultiTexCoord{1,2,3,4}f[v]ARB`, `glActiveTextureARB`, `glClientActiveTextureARB`; no compressed entry by either name, no "Missing function" |
| Deus Ex 1.112fm, OpenGLDrv | the logo, the menu, the saved game "NYC - Liberty Island" loaded and played, 1024x768x32 (`INI=` a copy of `DeusEx.ini` with the OpenGL renderer) | not run before; "Device supports" `GL_EXT_bgra`, `GL_EXT_texture_env_combine`, `GL_EXT_texture_filter_anisotropic`, `GL_EXT_compiled_vertex_array`, `GL_ARB_multitexture`; the same twelve names as Unreal Tournament (`GlLog` = 1), no compressed entry, no "Missing function", no GL error |
| UT2003 demo, OpenGL | the fly-by Antalus, two runs: 204.4, 204.5 | the same "Device supports" list and entries, `glDrawRangeElements` by its core name; no GL error |
| NeHe lessons 1-48 | each windowed, a GDI screenshot after 6 s | the same as at 1.2.1, lesson by lesson, but 46: its `glEnable`/`glDisable(GL_MULTISAMPLE_ARB)` errors are gone (1.3's `GL_MULTISAMPLE`, kept without effect: plan X4); 24 lists the version 1.3.0 with the driver's name and release |

The frame rates are the day's (host load average about 1), each within
a percent of the 1.2.1 run's.

## The GL 1.4 test programs at GL 1.3.0

**State: every game of the set and utglr 3.4 start and reach play at
`GL_VERSION` 1.3.0 (release 0.9.0) with no stub called, no GL
error, no `FAULT`, `[E]` or fence timeout; each looks for its 1.4
extension name, does not find it and takes its older path. utglr 3.7
does not load on Windows 98. Of the nine tech demos, four run (without
the feature they would show), three stop on a missing 1.4 name and two
do not start for runtime DLLs the machine lacks.** These are the
programs `docs/history/plans/gl14-plan.md` section 5 runs once 1.4's rows are
in force; this is their first run,
on the build of 953439c (GL 1.3.0 with S3TC and multisample formats; the
1.4 rows not in the string), card B in the reference VM, the driver's
vsync at "application", 2026-11-25. Each was installed, started once
with `GlLog` = 1 (every `DrvGetProcAddress` logged), driven to a level or
scene for a minute and ended; the ICD's debugcon lines and COM1 between
start and end, the program's own log, a read of its binaries for the
1.4 names (`strings`, ASCII and UTF-16), the pictures from the capture
device or GDI. The downloads, logs and pictures are not in the
repository; installing and driving each: [tests/games.md](../tests/games.md).

| Program | What ran | Renderer, pixel format | The 1.4 names it looks for (where seen) | Entries asked (`GlLog` = 1); GL errors |
| --- | --- | --- | --- | --- |
| Tribes 2 (build 25034) | the first training mission's fly-in over fogged hills | OpenGL (`$pref::Video::displayDevice`), 800x600x32 full screen; format 1 (its first window R5G6B5, the second A8R8G8B8) | `GL_EXT_fog_coord`, `glFogCoordfEXT`, `glFogCoordPointerEXT` (`Tribes2.exe`); its prefs leave the fog-coordinate path on (`TexturedFog` 0, `disableEXTFogCoord` 0) | the multitexture entries (`glActiveTextureARB`, `glClientActiveTextureARB`, `glMultiTexCoord2fARB`, `2fvARB`, `3fvARB`), `glLockArraysEXT`, `glUnlockArraysEXT`, the seven `glCompressedTex*ARB`, `wglSwapIntervalEXT`; no error |
| ThinkTanks demo | the trial screen, a new player, target practice | 800x600x32 full screen, format 1 | `console.log` "OpenGL Init: Disabled Extensions": `EXT_paletted_texture`, `NV_vertex_array_range`, `EXT_packed_pixels`, **`EXT_fog_coord`**, `3DFX_texture_compression_FXT1`, "NPatch tessellation"; `glFogCoordfEXT`, `glFogCoordPointerEXT` (`ThinkTanks.exe`) | as Tribes 2 without `3fvARB`; no error |
| Marble Blast demo 1.3 | the menu, the first level, the marble rolled | 800x600x32 full screen, format 1 | the same "Disabled Extensions" list, `EXT_fog_coord` in it (its executable is UPX-packed, not read) | as ThinkTanks; no error |
| IL-2 Sturmovik demo 1.0 | the menus, View Objects: an I-16 in 3D | OpenGL (its setup's default), 1024x768x32 full screen, format 1 | `GL_EXT_secondary_color`, `glSecondaryColorPointerEXT`, `glSecondaryColor3ubvEXT` (`il2_core.dll`); `conf.ini` has `TexFlags.SecondaryColorExt=1`, `Specular=2` | `glActiveTextureARB`, `glMultiTexCoord2fARB`, `glLockArraysEXT`, `glUnlockArraysEXT`; no error |
| FlightGear 0.9.8a | San Francisco's runway at dusk with `--enable-distance-attenuation`: the runway lights as dots | GLUT window, drawable 1024x753, format 1 | `GL_EXT_point_parameters`, `GL_ARB_point_parameters`, `glPointParameterfEXT`/`ARB`, `glPointParameterfvEXT`/`ARB` (`fgfs.exe`, whose extension table names most other 1.4 names too) | none; no error |
| UT2004 demo 3334, OpenGLDrv | `DM-Rankin` with four bots, joined | 800x600x32 full screen, format 1 | `GL_ARB_texture_env_crossbar` (`OpenGLDrv.dll`'s `SUPPORTS_GL_ARB_texture_env_crossbar`); `UT2004.log` "Device supports" `GL`, `GL_EXT_bgra`, `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`, `GL_ARB_texture_cube_map`, `GL_ARB_texture_env_combine`, `GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`, `GL_ARB_multitexture`, `GL_ARB_multisample`, `GL_EXT_texture_filter_anisotropic`, `WGL_EXT_swap_control` | `glActiveTextureARB`, `glClientActiveTextureARB`, the eight `glMultiTexCoord{1,2,3,4}f[v]ARB`, `glCompressedTexImage2DARB`, `glCompressedTexSubImage2DARB`, `glDrawRangeElements`, `glSampleCoverageARB`, `wglGetSwapIntervalEXT`, `wglSwapIntervalEXT`; no error |
| Unreal Tournament 436, utglr 3.4 | `DM-Turbine` botmatch | 1024x768x32 full screen, format 1; "2 Texture Mapping Units found" | `GL_EXT_multi_draw_arrays`, `GL_EXT_secondary_color`, `glMultiDrawArraysEXT`, `glMultiDrawElementsEXT`, `glSecondaryColorPointerEXT`, `UseMultiDrawArrays` (`OpenGLDrv.dll`); the log prints `GL_EXTENSIONS` whole; "Device supports" `GL_EXT_bgra`, `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`, `GL_EXT_texture_env_combine`, `GL_ARB_texture_env_combine`, `GL_EXT_texture_filter_anisotropic`, `GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`, `GL_EXT_compiled_vertex_array`, `GL_ARB_multitexture` | the stock renderer's twelve and the two compressed `ARB` entries; no error |
| Unreal Tournament 436, utglr 3.7 | nothing: "Failed to load 'OpenGLDrv': Can't find file for package 'OpenGLDrv'", the game falls back to `SoftDrv` | - | - | the ICD is not loaded |

**utglr 3.7 and Windows 98.** utglr 3.7's `OpenGLDrv.dll` (2010) says
subsystem 5.0 in its PE header (3.3 and 3.4 say 4.0); Windows 98 does
not load it, and Unreal Tournament reports the package missing. 3.4
(2007, the C runtime linked in) loads and draws; 3.3 imports
`MSVCP60.dll`. Both name the same multi-draw and secondary-colour
switches.

**The tech demos** (`C:\GL14DEMO`, each windowed unless marked):

| Demo | The 1.4 feature | At 1.3.0 |
| --- | --- | --- |
| Delphi3D TestExt | `GL_EXT_point_parameters` (required) | stops: "Your OpenGL implementation does not support GL_EXT_point_parameters!" |
| CodeSampler Texture Addressing | `GL_MIRRORED_REPEAT_ARB` (not checked) | runs; F1/F2 step through the wrap modes; mirrored repeat gives `glTexParameteri: GL error 500 (GL_INVALID_ENUM) for 2802, 8370` and the quad keeps the mode before it; border clamp draws |
| Paul's Projects, shadow-map tutorial | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops: "I require ARB_depth_texture and ARB_shadow extensions" on its console; its GLee asks for the 1.2 imaging entries (NULL) and every 1.3 core and `ARB` entry |
| Paul's Projects, shadow-map demo | `GL_SGIX_depth_texture`, `GL_SGIX_shadow`, `GL_EXT_blend_minmax` (its hardware path) | runs its 8-bit path (multitexture and combine); `Error Log.txt`: "Hardware Shadow Mapping (SGIX_depth_texture and SGIX_shadow) Unsupported or EXT_blend_minmax unsupported" |
| Delphi3D shadowmap | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops: "This demo requires GL_ARB_depth_texture!"; one `glCopyTexSubImage2D` GL_INVALID_OPERATION before, from its paint before its setup |
| Delphi3D stencil shadows | `GL_EXT_stencil_wrap` (its "Stencil wrapping" box, ticked only when the name is there); crossbar or `GL_NV_texture_env_combine4` | runs at 60 fps on combine4 with the box unticked; its `glLightf(GL_LIGHT0, GL_SHININESS, 0)` gives GL_INVALID_ENUM (`Renderer.pas`: a material parameter given to a light) |
| Humus StencilShadows (full screen) | crossbar or `GL_NV_texture_env_combine4` | runs at 60 fps on combine4, bump-mapped and shadowed; its framework names `GL_EXT_stencil_wrap`, the blend names and `GL_SGIS_generate_mipmap` too |
| NVIDIA SDK 9.5 infinite_shadow_volumes | `GL_SGIS_generate_mipmap` (not checked) | does not start: `MSVCP71.DLL` and `MSVCR71.DLL` are not on the machine |
| Humus Volumetric Fogging (2004 build) | `GL_EXT_blend_subtract` | does not start: `OpenAL32.dll` and `vorbisfile.dll` are not in its zip; with others' copies beside it it faults in KERNEL32 before any GL call |

**What the logs show beside the names.** The Torque games list
`EXT_packed_pixels` among their disabled extensions: the name is left
out of the string by decision ([history.md](history.md), 2026-11-23),
and they take no other path for it. IL-2 does not end on WM_CLOSE (quit
through its menus). The pictures look right by eye (the
capture frames of each game in play, the GDI screenshots of the
windowed demos).

## The OpenGL programs at GL 1.4.0

**State: every OpenGL program the VM has starts and reaches play at
`GL_VERSION` 1.4.0 (release 0.9.0) with four texture units and 43
names in `GL_EXTENSIONS` (984 bytes): no stub called, no `FAULT`, `[E]`
or fence timeout, no GL error that was not there at 1.3.0. These
programs now take a 1.4 path: Quake 2's particles are attenuated round
points, Jedi Knight II and Soldier of Fortune II use the point
parameters, Soldier of Fortune II and the IL-2 Sturmovik demo the
secondary colour, Unreal Tournament, Deus Ex and utglr report
`GL_EXT_secondary_color` (utglr also multiple draws, mipmap generation
and four units), the UT2003 and UT2004 demos the crossbar, Tribes 2, the
ThinkTanks and Marble Blast demos the fog coordinate, FlightGear the
point parameters, NeHe lesson 41 runs (volumetric fog), and six tech
demos show their feature: shadow maps through the ARB and the SGIX
names, stencil wrap, mirrored repeat, attenuated points. The UT2003
fly-by runs 1.5 % faster at four units than at two. Unreal Tournament
436 and Deus Ex fault at start-up on a string of 1000 to 1023 bytes
(their launchers' log line overflows); with all twenty names it is 1015
bytes, so `GL_IBM_texture_mirrored_repeat` is not named and 15 bytes
are left. The 1.4 paths look right in the pictures taken: Jedi Knight
II's snow as attenuated points, Soldier of Fortune II's snow, Tribes 2's
fogged buildings, IL-2's and Unreal Tournament's colour sum, FlightGear's
runway lights at night.**
The version step of `docs/history/plans/gl14-plan.md` (sections 5 and 9, V14):
each program run in the reference VM with card B (2026-11-27), the
driver tab's vsync at "application" unless a row says otherwise; the
programs down to Half-Life on the build with the twenty names (1015
bytes), the others on the final build with 43. Logs, scripts and
pictures are not in the repository; the procedures are in
[tests/games.md](../tests/games.md).

**`GL_EXTENSIONS` and the Unreal engine: at most 999 bytes.** With the
twenty 1.4 names the string is 1015 bytes, inside the 1024-byte bound
of the Quake III engine's copies (Quake III 1.11 and 1.32 print it
whole, 1030 characters with "GL_EXTENSIONS: "). Unreal Tournament 436
and Deus Ex 1.112fm fault at start-up on it: "invalid page fault in
module KERNEL32.DLL", ESP 0x0052ffe0 and 0x0052fef0; the same with
`GlLog` off and on and at `GL_VERSION` 1.3.0. The bound is 999 bytes:
builds whose string a dummy last name padded to 999 and 1000 bytes
(test builds, not committed; the reference VM, card B, 2026-11-28) ran
Unreal Tournament's `DM-Turbine` botmatch to its `exit` and Deus Ex's
logo at 999, and both faulted at 1000 with the same dialog; 978 and
984 bytes ran before. The cause is in the games' launchers
(`UnrealTournament.exe` and `DeusEx.exe`, the same code in both; read
with `objdump` on the installed copies, which match the games disk's):

- `OpenGLDrv.dll` logs the string only when it is shorter than 1024
  bytes (`strlen` against 0x400, then `debugf(NAME_Init, "GL_EXTENSIONS
  : %s", appFromAnsi(...))`); its `FindExt` looks for names in
  `appFromAnsi`'s copy, which keeps the first 1023 bytes.
- The launcher's log file device (`FOutputDeviceFile::Serialize`)
  builds each line in `TCHAR Ch[1024]` with `appSprintf(Ch, "%s: %s%s",
  "Init", line, "\r\n")`, which Core.dll implements as
  `_vsnwprintf(Ch, 1024, ...)`: a line of 1024 characters or more gets
  no terminator. The copy into `ANSICHAR ACh[1024]` right above it on
  the stack (`for (i = 0; Ch[i]; i++) ACh[i] = Ch[i] < 256 ? Ch[i] :
  0x7f;`) then runs on past `Ch`, reads its own bytes back as wide
  characters (each one 0x7f) and writes 0x7f up the stack over the
  frame's saved registers, its exception-handler record and its return
  address; the process faults in KERNEL32 after it.
- The line is "Init: " (6) + "GL_EXTENSIONS : " (16) + the string + CR
  LF (2): it fits with its terminator up to a string of 999 bytes. The
  log of a 1000-byte run holds that line cut at 1024 characters (its
  CR LF the last two) followed by 0x7f bytes; at 999 the line is whole.

A string of 1024 bytes or more is not logged and would pass, but Quake
III 1.11 keeps only 1023 ([gl/design.md](../gl/design.md) 7). With 43
names the string is 984 bytes, 15 under the bound; the IBM name needs
31 (its name and a space). It is the same code as
`GL_ARB_texture_mirrored_repeat`, no program here asks for it, and it
stays in `caps.c`'s `pending[]`.

**What the programs take** (each program's own log and the ICD's
`DrvGetProcAddress` lines; `GlLog` = 1 for IL-2, the Serious Sams and
Tribes 2, otherwise the ICD's first four calls and powers of two):

| Program | What ran at 1.4.0 | The 1.4 names it takes | Against 1.3.0 |
| --- | --- | --- | --- |
| Quake 2 3.14 | `demo1.dm2` at normal speed (frames every 0.6 s), and `+set timedemo 1 +map demo1.dm2` at 1024x768 with `+set gl_swapinterval 0` (the installed configuration has 1: 59.9 fps), `gl_ext_pointparameters` 1 and 0 in turn, the CD in the drive | "...using GL_EXT_point_parameters"; `glPointParameterfEXT`, `glPointParameterfvEXT` | **the particles (blood in the frames taken) are round, smoothed points whose size falls with distance; with `gl_ext_pointparameters 0` textured triangles as before**; timedemo 378.8, 380.0, 379.0 fps with the points, 377.5, 378.2, 377.3 without (1.3.0: 382.1) |
| Quake III Arena 1.32 | `demo four` timedemo, 1024x768x32 | none | 320.3, 319.9 fps (1.3.0: 321.1); the 1015-byte string printed whole |
| Quake III Arena 1.11 | `demo001` timedemo from `C:\Q3A111` with its CD | none | 314.2, 317.5 fps (with the multisample formats: 316.6 to 320.9); the string printed whole |
| Wolfenstein 1.0 (single player) | Options, System, Driver info; `spmap escape1`, the briefing, the opening in the cell | none | **the Driver info page lists all 44 names in three columns**, the last `GL_SGIX_shadow` (the UI's array of 64 lines holds them); `CL_InitCGame` 3.42 s; as before |
| GLQuake 0.97 | `timedemo demo1` three times in its console, the tab's vsync off (`nvset vsync off`; at "application" the ICD's default interval 1 gives 59.5 fps) | none (`glColorTableEXT` NULL as before) | 704.7, 708.7, 704.0 fps; the 1.3.0 build back to back 708.0 and 709.3 |
| Jedi Knight II demo | `+map demo`: the crawl, the landing bay | "...using GL_EXT_point_parameters" | as before; no "bad getprocaddress"; no GL error this run (the two array-lock errors come and go with the run); the snow below |
| Elite Force (single player), Holomatch | `+map borg1`, `+map hm_borg2` | none | as before; the two array-lock errors |
| Soldier of Fortune II demo | `+map demo_col3`: the jungle; `+map demo_liner1`: the ship's deck in the rain | "...using GL_EXT_secondary_color", "...using GL_EXT_point_parameters", "Secondary color: enabled", "Point parameters :enabled"; `glSecondaryColor*EXT` asked | as before; the two array-lock errors; the snow below (`demo_col3` has no `_outside` brushes: `r_we snow init 1000` draws nothing there) |
| Medal of Honor demo | `+map m3l3`: the briefing, the trench's help picture | none | starts: its info text has 44 "GL_EXTENSIONS:" lines (about 2.2 KB through its 4096-byte `vsprintf`); `glOrtho` and the array-lock errors as before |
| Alice demo | `+map d_gvillage`: the first level | none | as before; 44 extension lines in its info text |
| Half-Life: Uplink | `-gl -console +map hldemo1`: the first corridor | none | as before |
| Unreal Tournament 436, OpenGLDrv | `DM-Turbine` botmatch, 1024x768x32 (an `INI=` copy); `DM-Fetid`'s fogged corridors | "Device supports: GL_EXT_secondary_color"; with `UseVertexSpecular` on, a pixel program with the colour sum ("specular add 1") | with 1000 to 1023 bytes a fault at start-up (above); with 984 the match plays, the rest as before; the colour sum below |
| Deus Ex 1.112fm, OpenGLDrv | the logo (an `INI=` copy) | "Device supports: GL_EXT_fog_coord", "GL_EXT_secondary_color"; the logo makes a pixel program with the colour sum | the same fault with 1000 to 1023 bytes; with 984 as before; the colour sum below |
| Unreal Tournament 436, utglr 3.4 | `DM-Turbine` botmatch | "Device supports" `GL_EXT_secondary_color`, `GL_SGIS_generate_mipmap`, `GL_EXT_multi_draw_arrays`; "4 Texture Mapping Units found" (2 before); `glMultiDrawArraysEXT` asked | plays; no error |
| UT2003 demo, OpenGL | the fly-by Antalus, `GlTexUnits` 2 and four units in turn (below) | "Device supports: GL_ARB_texture_env_crossbar" | no GL error |
| UT2004 demo 3334, OpenGL | `DM-Rankin` with four bots, joined | "Device supports: GL_ARB_texture_env_crossbar" | plays; the rest as before |
| Serious Sam TFE and TSE demos | the menus' level demos (Karnak, the jungle) | none: the same six and seven names with `GlLog` = 1 (the engine takes its EXT entries from `OPENGL32.DLL` by `GetProcAddress`) | as before |
| Tribes 2 | Training, Charybdis: the fly-in over the fogged hills; Shi-Draconis Alpha: a tower in red fog | `glFogCoordfEXT`, `glFogCoordPointerEXT` (17 names with `GlLog` = 1) | the distance fog over the hills looks as a fog should; the fogged tower below |
| ThinkTanks demo, Marble Blast demo | the trial screen; Marble Blast's level demo | `console.log` "Enabled Extensions": `EXT_fog_coord` (in "Disabled" before), "ARB_multitexture (Max Texture Units: 4)"; `glFogCoordPointerEXT` asked | no error |
| IL-2 Sturmovik demo | View Objects: the I-16 turning; the P-39N zoomed in | `glSecondaryColor3ubvEXT`, `glSecondaryColorPointerEXT` (`GlLog` = 1); two of its six pixel programs with the colour sum | no error; quit by `rcremote kill` or its menu; the colour sum below |
| FlightGear 0.9.8a | San Francisco at dusk and at midnight with distance attenuation | `glPointParameterfEXT`, `glPointParameterfvEXT` | the runway lights look as at 1.3.0 by eye (its attenuation keeps them about 3 pixels at these distances); at midnight below |
| NeHe lessons 1-48 | each windowed, a GDI screenshot after 6 s | 41: `glFogCoordfEXT` | lesson by lesson as with the multisample formats (the same stubs, errors and quits, formats 3 and 9 for 46); **41 now opens and draws its tunnel with orange fog at the far end** (it quit at once before); 24 lists the 43 names |
| `gldemo` | windowed and full screen, 12 s each | - | 0 failures of 12 checks each |

**The 1.4 paths in pictures** (frames of the capture device,
`capshot.py --raw`; each A/B against a test build of the same source
without the extension's rows in `caps.c`, so that the program takes its
older path, not committed; the reference VM, card B, 2026-11-28; the
ICD's log without `FAULT`, `[E]`, fence timeout or GL error but the
array-lock errors known above):

- **Jedi Knight II, snow (point parameters).** The demo's map has three
  `fx_snow` entities of 2000 flakes; snow falls in the landing bay at
  the start (Esc past the crawl and the cutscene). With the driver the
  flakes are points whose size falls with distance, from one
  pixel far off to three or four close by; without the point-parameter
  rows ("...GL_EXT_point_parameters not found") every flake is a square
  of one size.
- **Soldier of Fortune II, snow (point parameters).** `demo_liner1` is
  the ship's deck in its own rain (a `worldeffect_command` "rain init
  3000", drawn as streaks); `r_we snow init 1000` in the console adds
  snow, and `r_we rain remove` then `r_we snow init 5000` more: small
  light points against the sky and the deck. Without the
  point-parameter rows the flakes look alike at these distances. On that
  build `r_we snow init 5000` ended the game twice with an invalid page
  fault in `SOF2.EXE` at 0167:100b599b (a write in its weather code's
  grid of cells, the ICD's log clean); with the driver it ran (one run).
- **Tribes 2, fogged buildings (fog coordinate).** Shi-Draconis Alpha
  (red fog from 250 to 550 units) with the free camera placed 200 and
  300 units north of the tower `dtowr1.dif`, looking at it: the tower
  and its platform fade into the fog with distance as the terrain does.
  Without `GL_EXT_fog_coord` (the engine's other fog path) the frames
  match: the tower's mean colour 56.4/3.6/2.1 against 56.5/3.6/2.1 (of
  255) at 200 units.
- **IL-2 Sturmovik, specular (secondary colour).** View Objects, the
  P-39N-1 zoomed in under its sky: with the driver two of its six pixel
  programs add the colour sum ("specular add 1"), without
  `GL_EXT_secondary_color` none; the aircraft looks alike, its
  brightest 1 % of pixels 168/189/181 against 167/189/182: this view
  has no highlight the sum would show.
- **Unreal Tournament 436, the colour sum.** `DM-Fetid` (fog zones)
  with `VolumetricLighting=True` and `UseVertexSpecular=True` in the
  `INI=` copy (the ICD makes a pixel program with the colour sum), then
  `UseVertexSpecular` set False and True again in the console: the
  rocket launcher pickup in the green fog of the first corridor looks
  alike, the crop's mean colour 34.5/53.0/36.2 against 34.1/52.9/36.0.
- **Deus Ex, the colour sum.** Its logo (the turning mark) makes a pixel
  program with the colour sum; without `GL_EXT_secondary_color` there is
  none, and six frames of each look alike. A fogged level is not
  captured.
- **FlightGear, runway lights at night (point parameters).**
  `--timeofday=midnight` with distance attenuation at San Francisco's
  runway: the lights are round dots of about three pixels, as without
  the point-parameter rows (below the horizon 21 and 19 dots of 20 to
  27 capture pixels each).

**The UT2003 fly-by at two and four units** (`GlTexUnits` = 2 in
`HKLM\Software\w98nv50\nv50`, the load line "GlTexUnits: at most 2
texture units" in the ICD's log, then deleted; runs alternated back to
back on a quiet host, load average about 1, the tab's vsync off): four
units **216.97, 214.22, 213.90, 213.73, 214.00 fps** (mean 214.6), two
units **211.41, 211.42, 211.46, 211.61, 211.31** (mean 211.4). Four
units are 1.5 % faster; the renderer asks for up to eight
(`MaxTextureUnits=8`). No GL error in either.

**The tech demos** (`C:\GL14DEMO`; at 1.3.0 see the section above):

| Demo | At 1.4.0 |
| --- | --- |
| Delphi3D TestExt | runs: red points whose size falls with their distance |
| CodeSampler Texture Addressing | `GL_MIRRORED_REPEAT_ARB` on s draws the "5" mirrored every other copy; no GL error |
| Paul's Projects, shadow-map tutorial | runs: the torus and the spheres cast their shadows on the floor and the torus on itself, 661 fps (512 x 512 window) |
| Paul's Projects, shadow-map demo | `Error Log.txt`: "SGIX_depth_texture supported!", "SGIX_shadow supported!", "EXT_blend_minmax supported!", "Hardware Shadow Mapping Supported"; key 3 (24-bit hardware shadow mapping) draws the shadows at 570 fps, 559 at a 512 map; its default 8-bit path draws them at 384 to 387 fps, 213 at a 512 map (553 on key 3 in the same run; the tab's vsync off with `nvset vsync off`, at the application's vsync both paths 60; 2026-11-30). Before the read-back buffer (below) the 8-bit path drew 9 fps |
| Delphi3D shadowmap | runs: the teapot and the torus cast their shadows in the spotlight, 158 fps; no GL error |
| Delphi3D stencil shadows | "Stencil wrapping" ticked; shadow volumes drawn, 260 fps; its `glLightf` GL_INVALID_ENUM as before |
| Humus StencilShadows (full screen) | bump-mapped and shadowed as before, 285 fps |
| NVIDIA SDK 9.5 infinite_shadow_volumes, Humus Volumetric Fogging | not run again: the runtime DLLs they lack are still missing |

**Paul's Projects' shadow-map demo, its 8-bit path.** Each frame the
demo draws the scene's depth from the light into a 256 x 256 corner of
the window (colour writes off), reads it back with
`glReadPixels(GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE)` into its own
memory and gives it to a `GL_ALPHA8` texture with `glTexSubImage2D`
(its `Main.cpp`, `RenderFrame`); the compare is the combiners' and the
alpha test's. Before the ICD had its read-back buffer (`gl/design.md`
section 3) the CPU read the depths from the VRAM staging buffer through
BAR1, two bus reads a pixel ([hw/card.md](hw/card.md) "MMIO quirks"):
93 % of 300 CPU samples of the running demo fell in `zs_rows`, that
loop (`tools/vm/eipsample.py`, 12 s), and the demo drew 9 frames a
second (8.57 at the application's vsync, 9.03 with it off). Through
system memory it draws 384 to 387 frames a second (the step's own
timings before and after: `gl/design.md` section 11); its CPU time is
mostly its own immediate-mode and display-list drawing (`zs_rows` and
the depth packing 17 % of the samples). The reference VM, card B, the
same boot, the two `nv50gl.dll` builds swapped back to back on a quiet
host (load average about 1), 2026-11-30.

**Host load and quitting.** Under host load (the stage builds of `make
test`, load average 4 to 5) the guest misses frame slots: `ddtest`'s
frame limit by time falls short, within the tenth its check allows
([testing.md](testing.md) `ddtest`), and `gammatest` lost one info
line; on a quiet host all six gates pass with
their usual counts. The Alice demo takes no `quit` from its console,
and the agent's `wait` on it did not return, as on Jedi Knight II and
Elite Force (2026-11-23, not traced: `docs/history.md` "Decision log"
2026-11-29); it ends on `rcremote kill`.
