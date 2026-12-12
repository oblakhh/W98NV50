# Game list

Here you find the games and benchmarks W98NV50 is tested with: which
DirectX or OpenGL interface each uses and what it needs of the driver,
one line each, and then how to handle each title in a test run. Every
title's state, measurements and defects are in
[docs/compat.md](../docs/compat.md) (its "Overview" table has the state
of each, the linked section the detail). The titles still to choose are
an open item in [docs/open-points.md](../docs/open-points.md), section
"Maintainer".

In the reference VM the games live on the games disk (E:), CD images go
in through the QEMU monitor (data tracks only). On the test PC they are
copied to `C:\GAMES` or installed by their installers
([docs/testing.md](../docs/testing.md) 4.2), and the Start menu's
`Games` group starts each title ("On the test PC" below).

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
| Motorhead (patch p3.1) | DX5 | fixed function. Reads its Z buffer back every frame | [compat.md](../docs/compat.md#motorhead) |
| Sega Bass Fishing | DX6 | fixed function, hardware T&L, flat shading | [compat.md](../docs/compat.md#sega-bass-fishing) |
| Quake 2 (3.14, the 3.20 executable on the test PC) | OpenGL | GL 1.1, `WGL_EXT_swap_control`, `GL_EXT_point_parameters` for its particles (optional) | [compat.md](../docs/compat.md#quake-2) |
| Quake III Arena (1.11 and 1.32) | OpenGL | GL 1.1, `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (all optional) | [compat.md](../docs/compat.md#quake-iii-arena-111-and-132) |
| Return to Castle Wolfenstein 1.0 | OpenGL | as Quake III. `GL_NV_fog_distance` with its cvar on | [compat.md](../docs/compat.md#return-to-castle-wolfenstein-10) |
| Unreal Tournament 436 with its OpenGL renderer | OpenGL | GL 1.1. Uses `GL_SGIS_texture_lod` and the edge clamp without asking. `GL_EXT_secondary_color` (optional). Faults on a `GL_EXTENSIONS` of 1000 to 1023 bytes | [compat.md](../docs/compat.md#unreal-tournament-436-with-its-opengl-renderer-in-the-vm) |
| Unreal Tournament 2003 demo with its OpenGL renderer | OpenGL | `GL_EXT_bgra` and `glDrawRangeElements` required. Up to eight texture units. Probes `GL_ARB_texture_env_crossbar` | [compat.md](../docs/compat.md#unreal-tournament-2003-demo-2206-with-its-opengl-renderer-in-the-vm) |
| Deus Ex with its OpenGL renderer | OpenGL | as Unreal Tournament's (the same bound on `GL_EXTENSIONS`), plus `GL_EXT_fog_coord` (optional, not used) | [compat.md](../docs/compat.md#deus-ex-v1112fm) |
| Serious Sam: The First Encounter demo, The Second Encounter demo | OpenGL | `glGetTexLevelParameteriv` | [compat.md](../docs/compat.md#the-serious-sam-demos) |
| Star Wars Jedi Knight II: Jedi Outcast demo | OpenGL | as Quake III. A gamma ramp. `GL_EXT_point_parameters` (optional, its entries required when named) | [compat.md](../docs/compat.md#star-wars-jedi-knight-ii-jedi-outcast-demo) |
| Star Trek Voyager: Elite Force demo (single player and Holomatch) | OpenGL | as Quake III | [compat.md](../docs/compat.md#star-trek-voyager-elite-force-demo) |
| Soldier of Fortune II demo | OpenGL | as Quake III. `GL_EXT_point_parameters` and `GL_EXT_secondary_color` (optional). `GL_ARB_multisample`, `WGL_ARB_pixel_format` and `WGL_ARB_multisample` with `r_ext_multisample` (optional) | [compat.md](../docs/compat.md#soldier-of-fortune-ii-demo) |
| Medal of Honor: Allied Assault demo | OpenGL | as Quake III. `glDrawPixels`, `glPixelZoom` | [compat.md](../docs/compat.md#medal-of-honor-allied-assault-demo) |
| American McGee's Alice demo | OpenGL | GL 1.1, 16 bpp pixel format | [compat.md](../docs/compat.md#american-mcgees-alice-demo) |
| GLQuake 0.97 (Quake shareware 1.06) | OpenGL | GL 1.1. `glColorTableEXT` (optional) | [compat.md](../docs/compat.md#glquake-half-life-uplink-and-unreal) |
| Half-Life: Uplink (demo) | OpenGL (or software, Direct3D) | GL 1.1 | [compat.md](../docs/compat.md#glquake-half-life-uplink-and-unreal) |
| NeHe OpenGL lessons 1-48 | OpenGL | display lists, attribute stack, raster position, 1D textures, selection, `glCopyTexImage2D`, `glPixelTransferf`. `GL_EXT_fog_coord` (lesson 41). `WGL_ARB_multisample` (lesson 46) | [compat.md](../docs/compat.md#the-nehe-lessons) |
| Tribes 2 (build 25034, the free release) | OpenGL | GL 1.1, multitexture, CVA. `GL_EXT_fog_coord` for its fogged interiors (optional) | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| ThinkTanks demo, Marble Blast demo 1.3 (Torque engine) | OpenGL | as Tribes 2. `GL_EXT_fog_coord` (optional) | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| IL-2 Sturmovik demo 1.0 | OpenGL | multitexture, CVA. `GL_EXT_secondary_color` for its specular (optional) | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| FlightGear 0.9.8a | OpenGL (GLUT) | GL 1.1. `GL_EXT_point_parameters` or `GL_ARB_point_parameters` for its light points (optional) | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| Unreal Tournament 2004 demo (3334) with its OpenGL renderer | OpenGL | as the UT2003 demo's. Probes `GL_ARB_texture_env_crossbar` | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| Unreal Tournament 436 with utglr 3.4 | OpenGL | as the stock renderer. `GL_EXT_multi_draw_arrays`, `GL_EXT_secondary_color` (optional) | [compat.md](../docs/compat.md#the-gl-14-test-programs) |
| GL 1.4 tech demos (Paul's Projects, Delphi3D, CodeSampler, Humus, NVIDIA SDK 9.5) | OpenGL | each one feature of 1.4: depth textures and shadows, stencil wrap, mirrored repeat, point parameters, crossbar, mipmap generation | [compat.md](../docs/compat.md#the-gl-14-tech-demos) |
| Duke Nukem 3D Atomic | DOS, VBE 2.0, 800x600 | a full-screen DOS box | [compat.md](../docs/compat.md#duke-nukem-3d-in-a-full-screen-dos-box) |
| Doom and Doom II | DOS | a full-screen DOS box | [compat.md](../docs/compat.md#doom-and-doom-ii-in-a-full-screen-dos-box) |
| Comanche 3 | DOS | not recorded | [compat.md](../docs/compat.md#comanche-3) |
| The Neverhood | DirectDraw | 2D, 8 bpp. Its CD's `DATA\*.BLB` beside `nhc.exe` replace the CD | [compat.md](../docs/compat.md#the-neverhood) |
| Thief: The Dark Project demo | DX6, ContextCreate interface 2 | fixed function. Its level asks for no fog | [compat.md](../docs/compat.md#thief-the-dark-project-demo) |
| Star Wars: Shadows of the Empire demo | Direct3D, ContextCreate interface 0 | execute buffers, a Z buffer cleared through a Lock every frame. Its level asks for no fog | [compat.md](../docs/compat.md#star-wars-shadows-of-the-empire-demo) |

## Handling in a test run

The short form for a test run. What each title does behind these rules,
and the evidence, is in its section of `docs/compat.md`.

- **On the test PC** the Start menu group `Games` (`C:\WINDOWS\Start
  Menu\Programs\Games`) holds one shortcut per title: the installers'
  own shortcuts copied there, `.LNK` files made with
  `tools/win98/mklnk` for copied games, the tech demos in its `OpenGL
  tech demos` folder, and a `.PIF` per DOS game. Copied from the games
  disk to `C:\GAMES`: Deus Ex, Max Payne, Max Payne 2, Motorhead, Sega
  Bass Fishing, The Neverhood. Installed by their installers into
  their default folders: Dink Smallwood, 3DMark2000, the Thief demo
  (`C:\Thief Demo`), the Shadows of the Empire demo (`C:\Shadows
  Demo`) and the OpenGL demos of `C:\DEMOS` as listed below for the
  VM, Unreal's Special Edition demo in `C:\UnrealSpecial` (its
  `CdPath` set to that folder), Half-Life: Uplink in `C:\HLUPL`.
  `C:\UTGLR` is the utglr 3.4 copy described below, its
  `UTGLR.ini` pointing at `C:\GAMES\Unreal Tournament`. Motorhead asks
  for its CD there (the PC has no CD image drive). GLQuake's
  `C:\QUAKE\opengl32.dll` from its setup is renamed `opengl32.3dfx`.
  NVIDIA's shadow-volume demo has `MSVCP71.DLL` and `MSVCR71.DLL`
  beside it (Max Payne 2's). Humus' volumetric fog demo has no
  shortcut (its DLLs are missing).
- **Benchmarks** compare only on a quiet host, run back to back
  ([docs/testing.md](../docs/testing.md) 4.3). `tools/vm/run3dm.sh` runs
  3DMark2001 SE with the driver's vsync off and no frame limit.
- **DirectInput games** (Motorhead, Sega Bass Fishing) ignore
  `keybd_event`. Drive them with QEMU's `sendkey` or rcinput.vxd's keys.
  The VxD's mouse (`click --vxd`, `down --vxd`, ...) needs VMOUSE, which
  the VM has and the test PC has not (`docs/ddi/runtime.md` section 14,
  `docs/reference-setup.md` section 4): there `--vxd` mouse input falls
  back to `mouse_event`, which DirectInput does not see, and `--vxd`
  keys work.
  QEMU's PS/2 mouse needs `mouse_set 2` once per VM start
  (`docs/compat.md` "How applications are run and judged").
- **Motorhead**: quit through its menus (Esc, Quit to menu, Esc, Yes)
  rather than by terminating its process. Terminated in its 8-bit main
  menu, it leaves the desktop at 640x480x8 with its palette until the
  next mode set (`docs/compat.md` "Motorhead"). Options:
  `E:\Motorhead\Game\MotorHead.CFG`.
- **Sega Bass Fishing**: Enter in a 3D attract scene skips ahead, Enter
  on the title reached that way opens the menu. EXIT ends the game.
- **Quake III Arena and Wolfenstein archive every setting at exit**: put
  the configuration file (`q3config.cfg`, `wolfconfig.cfg`) and the files
  Wolfenstein writes on E: back around each run. Console commands in a
  game need their slash.
- **Quake 2 3.14 and Quake III 1.11 want their CD in the drive**. The
  3.20 executable and Quake III 1.32 do not. Quake 2's installed
  configuration has `gl_swapinterval 1` (vsync, 59.9 fps): a timedemo
  takes `+set gl_swapinterval 0`. `+set gl_ext_pointparameters 0` or `1`
  switches its point particles for an A/B run (both archived: put
  `config.cfg` back). Its window is dragged by the title bar with QEMU's
  PS/2 mouse (`vmctl.py click X Y move`, `hmp "mouse_button 1"`,
  `mouse_move` in small steps, `mouse_button 0`) after `in_mouse 0` in
  its console (archived as well). rcremote's `down`, `move` and `up`
  (`mouse_event`) do not start a title-bar drag. Its data-track ISO is
  made from the image's raw sectors (2048 bytes after each 16-byte
  header of the 2352, the first track's 190284 sectors).
  `E:\Quake III Arena` is 1.32. 1.11 runs from its `quake3.exe` alone in
  a folder on C: with `+set fs_cdpath F:\Quake3` and its CD image in the
  drive (the data from the CD, `q3config.cfg` and the console log land
  in the folder's `baseq3`: delete the folder afterwards). A CD change
  opens the disc's autorun program or an Explorer window: close an
  Explorer window by its window (focus, Alt+F4), not with rcremote's
  `kill` of its process. That process is Explorer itself, so killing it
  closes the shell (`run C:\WINDOWS\EXPLORER.EXE` brings it back).
- **Wolfenstein 1.0's single player** starts without a map on its
  command line: with `+spmap MAP` it stops on its logo (one frame
  drawn), with `+map MAP` a key during the load ends it with "VM_Call
  with NULL vm". Esc past the intro, then `spmap MAP` in the console.
  Its console log's `CL_InitCGame: N seconds` is the level's load time.
  The first load after a boot is cold (3.6 s against 1.5 s for escape1).
  Its list of extension names is Options, System, Driver info, reached
  with QEMU's PS/2 mouse (`mouse_set 2`, about 1.3 pixels a mickey at
  1024x768, a button highlights only after a small extra move, then
  `mouse_button 1` and `0`).
- **Unreal Tournament and the UT2003 demo**: choose the renderer in a
  copy of the `.ini` given with `INI=` (Unreal Tournament 436, with a
  map, `DM-Turbine?game=Botpack.DeathMatchPlus`, fire starts the match,
  `exit` in the console ends it) or `-ini=`/`-userini=` (the UT2003
  demo). The UT2003 demo's benchmark batch files return at once: wait
  for `Benchmark\Results\avgfps-*.log`, the fly-by's 2310 frames take
  about 11 s at 200 fps. An A/B run of the OpenGL fly-by at two texture
  units sets `GlTexUnits` 2 (`tools/vm/nvreg.sh GlTexUnits 2`, deleted
  afterwards, the ICD's load line says "GlTexUnits: at most 2 texture
  units"). After a start that faulted, Unreal Tournament and Deus Ex
  open a Recovery Mode window: its first button runs the game. **Deus Ex** takes the renderer the same way
  (`DeusEx.exe INI=COPY.ini` from `System`, the copy with
  `GameRenderDevice=OpenGLDrv.OpenGLRenderDevice`). Its menus take
  QEMU's PS/2 mouse (`mouse_set 2`, then `mouse_move` in small steps
  from where the pointer is, about one mickey a pixel at 1024x768), its
  Load Game list the arrow keys. Loading a save copies it into
  `Save\Current` (empty it afterwards). It ends on rcremote `kill`
  (WM_CLOSE, exit code 0). A map named on its command line is not taken
  (the intro map starts).
- **Which entries an OpenGL program asks for**: the ICD logs every
  `DrvGetProcAddress` only with `GlLog` = 1 (`tools/vm/nvreg.sh GlLog
  1`, read when a program loads the DLL, `GlLog del` afterwards), and
  otherwise the first four calls and then powers of two
  ([gl/design.md](../gl/design.md) 8): a comparison of the names asked
  for between two builds needs it on both runs. `GlLog` = 1 logs every
  other ICD call too, each `DrvSwapBuffers` among them: no frame rate is
  taken with it (the UT2003 fly-by 156 fps with it, 214 without,
  2026-11-23).
- **Texture compression in a run**: the ICD logs "context encoded N K
  texels into S3TC blocks in M ms" when a context that compressed
  images ends, and the first image of 64 K texels or more it encodes.
  Precompressed uploads (`glCompressedTexImage2DARB`) log nothing but
  their errors. The switches: Quake III 1.11 `r_ext_compress_textures`
  (on by default), 1.32, Wolfenstein and Medal of Honor
  `r_ext_compressed_textures`, Elite Force, Alice and Jedi Knight II
  `r_ext_compress_textures` (Jedi Knight II's installed configuration
  on), Soldier of Fortune II `r_tf_solid_compressed
  GL_COMPRESSED_RGB_DXT1` and `r_tf_alpha_compressed
  GL_COMPRESSED_RGBA_DXT5` (installed: placeholders that compress
  nothing), Unreal Tournament and Deus Ex `UseS3TC=True` in the
  renderer's section of the `INI=` copy, the Serious Sams
  `tex_iNormalQuality` 33 in `Scripts\PersistentSymbols.ini`. The UT2003
  demo compresses whenever the driver offers it.
- **Multisample pixel formats in a run**: the ICD logs each window's
  format ("window N: drawable WxH, format F (...)"), a format's samples
  ("drawable WxHxB: msaa 4x of its pixel format") and every
  `wglChoosePixelFormatARB` with its request and answer, with `GlLog`
  off. A format above 3 that a program did not ask for through
  `wglChoosePixelFormatARB` is a regression. Soldier of Fortune II asks
  only with `+set r_ext_multisample N` (latched and archived: put
  `myconfig.cfg` back), NeHe lesson 46 asks by itself, M stops its
  squares for a still picture, and Space toggles `GL_MULTISAMPLE` once
  a frame while held (one `rcremote keys space` toggles it or not:
  judge each picture). Quake 2's timedemo ends in its open console:
  type `quit` without the console key. Medal of Honor's trench opens
  with a help picture: Esc before the console. It writes an autosave
  `save\unnamedsoldier\m3l3000N` each run (delete it afterwards).
  Alice's `+set logfile 2` creates `demo\qconsole.log`.
- **The 1.4 paths in pictures**: an A/B of one extension runs the
  program on the driver and on a local build of the same source without
  that name's rows in `gl/caps.c`'s `exts[]` (not committed, `rcremote
  put` of the build's `nv50gl.dll` into `C:\WINDOWS\SYSTEM` between
  runs, the installed one put back afterwards). The ICD's pixel-program
  lines say "specular add 1" where the colour sum is drawn. Where each
  feature shows: Jedi Knight II's snow in `+map demo`'s landing bay
  right after the crawl and the cutscene (Esc twice). Soldier of Fortune
  II's on `+map demo_liner1` (the deck in its own rain) after `r_we snow
  init 1000` in the console (`r_we rain remove` stops the rain,
  `demo_col3` has no `_outside` brushes and shows no weather). Tribes 2's
  fogged buildings in Training, Shi-Draconis Alpha, from the free
  camera (`LocalClientConnection.camera.setTransform("107 186 200 0 0 1
  3.14159"); LocalClientConnection.setControlObject(LocalClientConnection.camera);`
  in its console: 200 units north of a tower, looking at it). IL-2's
  colour sum in View Objects, Aircraft, an aircraft zoomed in with the
  right button held (QEMU's `mouse_button 2` and `mouse_move`). Unreal
  Tournament's on `DM-Fetid` with `VolumetricLighting=True` and
  `UseVertexSpecular=True` in the renderer's section of the `INI=`
  copy (`set OpenGLDrv.OpenGLRenderDevice UseVertexSpecular False` in
  its console switches it). FlightGear's runway lights with
  `--timeofday=midnight`. Tribes 2 writes `ServerPrefs.cs` and
  `banlist.cs` in `base\prefs` and changes `ClientPrefs.cs`'s
  `lastBackground` (put `ClientPrefs.cs` back). IL-2 rewrites `conf.ini`
  (`StencilBits`, `SamplingRate`: put it back), Soldier of Fortune II
  saves `save\auto_<map>.sof2` at each level's start (delete a new one).
- **Duke Nukem 3D** needs a PIF with a fixed DPMI memory size (16384 KB
  or more instead of "Auto").
- **The OpenGL demos** live on the reference VM's C:, installed from a
  CD image of the downloads (`hmp change ide1-cd1`, sources and checksums
  kept with the downloads, not in the repository, guest writes to E:
  stalled the guest in these installs, 2026-11-20), each into the
  installer's default folder: `C:\Program Files\Croteam\Serious Sam
  Demo` and `...\Serious Sam - The Second Encounter Demo`, `C:\Program
  Files\LucasArts\Star Wars JK II Jedi Outcast Demo`, `C:\Program
  Files\Raven\Star Trek Voyager Elite Force Demo`, `C:\Program
  Files\Soldier of Fortune II - SP Demo`, `C:\Program Files\EA
  GAMES\MOHAADemo`, `C:\Program Files\EA Games\American McGee's Alice
  Demo`, Quake in `C:\QUAKE_SW` (its DOS installer `DEICE.EXE` and
  `RESOURCE.EXE` in a DOS box, then GLQuake's setup), Half-Life: Uplink
  in `C:\HLUPL\Half-LifeUplink` (a 2025 repack from archive.org, a RAR
  inside a zip, unpacked with the guest's 7-Zip 9.20). Start each from
  rcagent with its folder as working directory: `Bin\SeriousSam.exe`
  (both Serious Sams, their menus take QEMU's `sendkey` and rcremote's
  `click`, movement wants
  held keys through rcinput.vxd, `rcremote keydown --vxd w`, fire the
  mouse button through it, `rcremote down --vxd left` and `up --vxd
  left`, `+level Levels\KarnakDemo.wld` starts The First Encounter's
  level at once, Esc closes NETRICSA, The Second Encounter's `+script`
  runs before its intro, which replaces a demo the script starts, and
  its menu plays the auto demos after a while, "Sierra de Chiapas"
  first, quit through
  the menu: Quit, Yes, Esc past the credits, then close the AfterSam
  window The First Encounter opens, rcremote `kill` closes either too,
  and its AfterSam `DEMO32.EXE` after it). What lasts one frame (The
  First Encounter's muzzle flash) is seen with the tab's `NVSET fps 20`
  (`NVSET fps none` afterwards). The Quake III engine games with
  `+set logfile 2` (`GameData\jk2sp.exe`, `stvoy.exe`/`stvoyHM.exe`,
  `SoF2.exe`, `MOHAADemo.exe`, the console log lands in `demo\`, `DemoEf\`,
  `demo\`, `main\`), console with Shift+grave (Jedi Knight II, Elite
  Force, Soldier of Fortune II) or grave (Medal of Honor, only with
  `+set ui_console 1`, which it archives, `+map m3l3` starts the demo's
  level at its briefing, whose Continue takes the PS/2 mouse), then
  `quit` (Jedi Knight II and Elite Force's single player take `/quit` and
  `\quit` as text, Holomatch says a plain `quit` as chat and takes
  `/quit`, type it with `vmctl.py type`: while an rcremote `wait` on the
  game runs, rcagent answers no other command, 2026-11-23). Jedi Knight
  II's `gfxinfo` gives the overbright bits in use.
  `alice.exe` (its menus take QEMU's PS/2 mouse, `vmctl.py click`: New
  Game, Easy starts the intro in the engine, `+map d_gvillage` the first
  level at once, it ends on rcremote `kill`,
  WM_CLOSE, exit code 0). Soldier of Fortune II with `+map demo_col3`
  starts the demo's level without its menus.
  `glquake.exe` (3dfx's `opengl32.dll`, which GLQuake's setup copies
  beside it, renamed to `opengl32.3dfx`: it would replace ours, started
  with `+timedemo demo1` its window stays minimised and draws nothing:
  start it plain, `rcremote focus` its window, type `scr_conspeed 99999`
  and `timedemo demo1` in its console, which opens again by itself when
  the timedemo ends (read the fps line there, the console key would
  close it), it sets no swap interval, so a timedemo wants the tab's
  vsync off, `nvset vsync off` and `nvset vsync app` afterwards (59.5
  fps at "application"), `quit` asks for Y).
  `hldemo.exe` with the renderer chosen in its Video modes page, or
  `hldemo.exe -gl -console +map hldemo1` (the level at once, `quit` in
  its console) (the
  repack's splash window wants a click, which rcremote gives as `move`
  then `down` and `up` (its `click` is ignored there), Esc in the game
  returns to the launcher, whose Quit asks for Ok). Take captures of dark-blue frames
  (Jedi Knight II's menu) and of Quake 2's dark levels with
  `capshot.py --raw`: its plane swap misfires on them (a purple
  picture). Menus that ignore the tablet (Medal of Honor,
  Soldier of Fortune II) take QEMU's PS/2 mouse (`mouse_set 2`, `mouse_move`, `mouse_button`) or
  rcremote's relative `rmove` and `down`/`up`. They write their
  configuration on C: (`jk2config.cfg`, `efconfig.cfg`, `hmconfig.cfg`,
  `myconfig.cfg`, Medal of Honor's `newconfig.cfg` and
  `configs\unnamedsoldier.cfg`, Alice's `config.cfg`, the Serious Sams'
  `Scripts\PersistentSymbols.ini`, GLQuake's `id1\config.cfg`): back it
  up around a run that changes settings.
- **NeHe lessons** are not copied into the guest: they run from the same
  CD image (`F:\NEHE\LessonNN`). Start `LessonNN.exe` with its own
  folder as working directory (data files are relative), answer "Start
  FullScreen?" with N for a window, Esc quits (21 ignores it: close
  it). Lesson 32's moving targets are hit with clicks aimed from capd's
  `latest.jpg` (a GDI screenshot takes too long). Lesson 47 needs
  NVIDIA's `cgGL.dll`, which is not installed.
- **The GL 1.4 test programs** (the downloads of `tmp/dl/`, with their
  sources and checksums, not in the repository) are installed on the
  reference VM's C: from a CD image of the installers
  (`genisoimage -J -joliet-long -R` over a folder of hard links to the
  downloads, then `hmp change ide1-cd1`, the image is deleted after the
  install) by running each installer from rcagent. The tech demos are
  copied with `rcremote put -r`. Each installer keeps its default
  folder. Arguments with a space are split by rcagent's `run`: give
  paths in their 8.3 form (`C:\PROGRA~1\FLIGHT~1`, `E:\UNREAL~1`).
  Games on full screen are seen with `capshot.py`: a GDI screenshot
  can keep an older picture (ThinkTanks in play). What each one does on the way:
  - **Tribes 2**: `tribes2_gsi.exe` (a Wise installer that unpacks to
    `C:\WINDOWS\TEMP\tempinstall`, then installs to
    `C:\Dynamix\Tribes2`, untick DirectX 8a, the registration, the
    readme and the launch, delete `tempinstall` afterwards). Start
    `GameData\Tribes2.exe -nologin` with `GameData` as working
    directory. The in-game license wants ACCEPT, a new warrior a name
    (click the field, type with `vmctl.py type`, DONE), then TRAINING,
    Charybdis, START: the first mission's fly-in shows the fogged
    hills. The renderer and the fog path are in
    `GameData\base\prefs\ClientPrefs.cs` (`$pref::Video::displayDevice
    = "OpenGL"`, `$pref::Interior::TexturedFog = "0"`,
    `$pref::OpenGL::disableEXTFogCoord = "0"`, the defaults). It writes
    no console log (`setLogMode(2)` in an `autoexec.cs` beside the
    executable or in `base` does nothing). It ends on rcremote `kill`
    (WM_CLOSE, exit code 0).
  - **ThinkTanks demo** (`C:\Program Files\Think Tanks`, a 60-minute
    trial build) and **Marble Blast demo 1.3** (`C:\Program
    Files\Marble Blast Demo`): start `ThinkTanks.exe -log 2` and
    `MarbleBlastDemo.exe -log 2` from their folders, `console.log`
    there lists the extensions the engine takes and leaves ("OpenGL
    Init: Enabled Extensions", "Disabled Extensions"). ThinkTanks opens
    on its trial screen (BUY LATER), then a player name (NEW PLAYER,
    type, Enter, ACCEPT, the tutorial YES, TARGET PRACTICE). In play
    it takes mouse and keys only through rcinput.vxd (`click --vxd`,
    `keys --vxd`, the mouse only in the VM, see DirectInput games above). Marble Blast's Play starts the first level.
    `keydown --vxd w` rolls the marble. Both end on rcremote `kill`
    (exit code 0) with the desktop's mode back.
  - **IL-2 Sturmovik demo**: `IL2.rar` is unpacked in the guest with
    7-Zip (`7zG.exe x F:\IL2\IL2.rar -oC:\IL2RAR`), its `SETUP.EXE`
    installs to `C:\Program Files\Ubi Soft\IL2 Demo` and runs
    `il2setup.exe` (Provider OpenGL, full screen 1024x768x32, the
    profile "NVidia GeForce 2 GTS/MX/256", which writes
    `TexFlags.SecondaryColorExt=1`, `Specular=2` into `conf.ini`
    `[Render_OpenGL]`). Start `il2.exe` from its folder. Its menus
    take only QEMU's PS/2 mouse (`mouse_set 2`, `mouse_move` at about
    one pixel a mickey, `mouse_button 1` then `0`). View Objects,
    Aircraft, View Object shows an aircraft turning. WM_CLOSE does not
    end it: quit through its menus (rcremote `kill` terminates it after
    the grace).
  - **FlightGear 0.9.8a** (`C:\Program Files\FlightGear`): start
    `bin\win32\fgfs.exe` with `bin\win32` as working directory and
    `--fg-root=C:\PROGRA~1\FLIGHT~1\data
    --fg-scenery=C:\PROGRA~1\FLIGHT~1\data\Scenery --timeofday=dusk
    --enable-distance-attenuation --enable-enhanced-lighting
    --geometry=1024x768`: the aircraft at San Francisco's runway with
    its lights on, about a minute after the start. It is a console
    program: its console window stays after rcremote `kill` (WM_CLOSE,
    exit code 0) and asks to be terminated (Yes).
  - **Unreal Tournament 2004 demo** (`C:\UT2004Demo`, a WinZip
    self-extractor that starts the setup): the OpenGL renderer through
    `System\GL.ini`, a copy of `UT2004.ini` with
    `RenderDevice=OpenGLDrv.OpenGLRenderDevice` in `[Engine.Engine]`:
    `UT2004.exe DM-Rankin?game=XGame.xDeathMatch?NumBots=4 -ini=GL.ini`
    from `System`. Fire (`down --vxd left`, `up --vxd left`) joins, the
    console key is `grave_accent`, `exit` ends it.
    `System\UT2004.log` has the "Device supports" lines.
  - **Unreal Tournament 436 with utglr**: the games disk stays as it
    is. `C:\UTGLR` holds a copy of the game's `System` (`D:\BENCH\WCOPY.EXE
    E:\UNREAL~1\SYSTEM C:\UTGLR\System`), its `Help` (the splash
    bitmap: without it "Assertion failed: Bitmap.LoadFile") and
    `Textures\Palettes.utx` (without it "Cd Required At Startup"),
    utglr 3.4's `OpenGLDrv.dll` replaces the copy's, and
    `System\UTGLR.ini` is a copy of the games disk's
    `UNREALTOURNAMENT.ini` with the OpenGL renderer, the `Paths` of
    maps, textures, sounds and music pointing to `E:\Unreal
    Tournament\...`, 1024x768 and `UseMultiDrawArrays=True`,
    `UseVertexSpecular=True`, `UseMultiTexture=True` in
    `[OpenGLDrv.OpenGLRenderDevice]`. Start
    `C:\UTGLR\System\UnrealTournament.exe
    DM-Turbine?game=Botpack.DeathMatchPlus INI=UTGLR.ini`. Fire, console
    and `exit` as for the UT2003 demo. A start that ended badly brings
    its Recovery Mode window (Run Unreal Tournament). utglr 3.7 does
    not load on Windows 98 (the game falls back to its software
    renderer).
  - **The tech demos** are in `C:\GL14DEMO\<name>`, each started with
    its own folder as working directory: `PPSMT\Shadow Mapping.exe`
    and `PPSHMAP\Shadow Mapping.exe` (Paul's Projects' shadow-map
    tutorial and demo), `D3DSHMAP\ShadowMap.exe`,
    `D3DSTENC\ShadowVolumes.exe` and `D3DEXT\TestExt.exe` (Delphi3D),
    `CSTEXADR\ogl_texture_addressing.exe` (CodeSampler, F1 and F2 step
    through the S and T wrap modes), `HUMUSSTN\bin\StencilShadows.exe`
    (Humus, full screen), `HUMUSFOG\VolumetricFogging\VolumetricFogging.exe`
    (Humus) and `NVISV\DEMOS\OpenGL\bin\release\infinite_shadow_volumes.exe`
    (NVIDIA). Paul's two and Delphi3D's shadow-map and stencil demos
    need `glut32.dll` beside them: the copy from NVIDIA's zip is there. Paul's shadow-map demo writes
    `Error Log.txt` with the paths it takes. Its keys 1, 2 and 3 choose
    the 8-bit, the 16-bit (register combiners) and the 24-bit hardware
    path (`GL_SGIX_depth_texture`, `GL_SGIX_shadow`), up and down arrows
    the map's size. Its FPS line (top left) stops at the refresh rate
    under the application's vsync, so its uncapped rate is taken with
    `D:\BENCH\NVSET.EXE vsync off` (and `vsync app` afterwards). Esc
    or rcremote `kill` ends each.
