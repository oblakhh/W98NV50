# tools/win98: guest-side programs

Here you find the programs that run inside Windows 98 (the VM or a PC): the test
programs that check the driver through the APIs applications use
(DirectDraw, Direct3D 7 and 8, GDI, OpenGL, the gamma ramp), the
utilities that go with the driver (`nvlog`, `nvset`), and a few probes
and helpers. What each test checks, its arguments and the latest
results are in [docs/testing.md](../../docs/testing.md) section 3, and
how they are run from the host in [docs/tools.md](../../docs/tools.md).

**Build.** `make win98` (or `make -C tools/win98`) builds them into
`build/win98/<tool>/`: the 32-bit tools with MinGW
(`i686-w64-mingw32-gcc`, CRT-free: their own entry points,
`-nodefaultlibs` or kernel32/user32 only, `-march=i686 -mno-sse
-mfpmath=387 -static-libgcc`, gltest and gldemo with SSE2, like the
ICD), each binary's imports audited with `tools/gen/check_imports.py`
against the Win98 SE export lists (docs/architecture.md direction 17,
docs/toolchain.md). The Win16 ones are built with Open Watcom `wcl` and
audited with `check_ne.py`.
`tools/vm/package.sh` puts them into `install/out/bench/`, `make
deploy` onto the VM's `D:\BENCH`, `make baremetal` a subset into the
kit's `BENCH\`. Built only on request: `hellodll`, `hello-test`,
`vbetest` (`make -C tools/win98 <name>`).

**Where the lines go.** `common/tlog.h` (32-bit tools) and
`common/tlog16.h` (Win16 tools, through the VxD's PM API entry) follow
the driver's log target (api.h "log"). On first use they ask
nv50core.vxd with an empty LOG_WRITE. Then each line goes to port 0xE9
(QEMU's debugcon: the VM, `$VM_DIR/debugcon.log`), into the VxD's log
ring (a PC: read it with `nvlog`), or both, as the VxD answers (`LogTo`).
Without the VxD, or with one that does not know LOG_WRITE: port 0xE9.
Lines keep their prefix (`ddtest: ...`), so host scripts grep
debugcon.log. nvinfo and the hello loader write the console and files
only.

## The programs

| Directory | What | In the kit |
| --- | --- | --- |
| `ddtest/` | DirectDraw HAL checks (nv50hal.dll) | yes |
| `d3dtest/` | DX7 Direct3D checks | yes |
| `d3d8test/` (with `shaders.asm`, assembled at build time by `tools/gen/d3dasm.c`: Windows 98 has no d3dx8 assembler) | DX8 path and shader checks, Present rates | yes |
| `gammatest/` | gamma ramps through GDI, DirectDraw, D3D8 | |
| `haltest/` | the HAL from several processes at once: stress, state blocks, killed owners (TerminateProcess, and End Task by hand: `haltest endtask`), a launcher for the settings of one game (`haltest start`), the lock's switches, and faults injected into each entry point (`haltest fault`, the `SehTest` switches) | |
| `sehtest/` | the HAL's structured-exception frame (`hal32/seh.h`) in an ordinary process | |
| `gdibench/` | nv50.drv's 2D path: timings, a pixel check against the DIB engine, every mode, a soak | yes |
| `gltest/` | the OpenGL conformance scenes (`gl/tests/scenes*.c`) through the system's `OPENGL32.DLL` (bound by name at run time, as games bind it), the pixel-format list, the window and display cases, `wglShareLists`, process death, the generic fallback. It links `gl/tests/scenes*.c` and `hal32/crt.c` | yes |
| `gldemo/` | a visible OpenGL program doing what a game does with its window and the display: a textured cube over a floor in a window or full screen (`full=WxHxBPP`), `interval=N`, `gamma=G`, `front`, `always`, `nap=N`, `secs=N`, `modes`, `cycle=N`. Alt+Tab as a game handles it, keys Esc, V, G, F. It checks four corner marks of its picture on the screen once a second, shows the frame rate and a bar that crosses the picture once a second (tearing) | |
| `glprobe/` | what Windows 98's `OPENGL32.DLL` and GDI offer an OpenGL ICD, read-only, lines also in `C:\GLPROBE.TXT` | yes |
| `xmmtest/` | SSE state across task switches (exit code 0 = all good) | yes |
| `dispprobe/` | where the VBE display start lives and how vertical blank looks (registers around VBE 4F07, the line counter, port 3DA). Answered for the VM's VBIOS, in the kit for a PC's | yes |
| `inputtest/` | what DirectInput 5 and the window messages receive: a window plus a DirectInput keyboard and mouse (exclusive foreground by default, `/kbd` and `/mouse ex\|nonex\|off`), every key (DIK = scan code), mouse delta and button, the window's messages and the cursor position for N seconds (default 30), to the log and `C:\INPUTTEST.LOG`, DINPUT.DLL bound at run time. The check of rcagent's input VxD rcinput.vxd | as `INPTEST.EXE` in `out/bench` only |
| `nvlog/` | the VxD's log ring into a file, after the driver's record of the last start (below) | yes |
| `nvset/` | the driver's settings from the command line (below) | yes |
| `iniset/` | one key of an INI file (SYSTEM.INI `[display]` for a test boot) | |
| `regpeek/` | `REGPEEK ADDR[xN] ...`: card registers through the installed nv50core.vxd's read-only REG_PEEK, each once or N times 1 ms apart, to the console and appended to `C:\REGPEEK.TXT`. For the display engine while a full-screen DOS box or a game owns the screen | yes |
| `modlist/` | `MODLIST [NAME]`: the 32-bit modules (base, end, size, path) of each running process whose path holds NAME, through Toolhelp32, to the log and `C:\MODLIST.TXT`. It has no window, so it runs beside a full-screen game without taking the focus. 16-bit modules are not listed. For profiles with `tools/vm/eipsample.py` | |
| `wcopy/` | `WCOPY SRC DST`: a file or a tree copied with CopyFileA, same-size files skipped, one line per file to the console and `C:\WCOPY.TXT`. A Win32 copy inside the guest (Windows 98's XCOPY and XCOPY32 are DOS stubs that open a DOS box) | |
| `mklnk/` | `MKLNK LNK TARGET [ARGS [DIR [ICON [N]]]]` or `MKLNK /f LIST` (one shortcut a tab-separated line): `.LNK` shortcuts through the shell's IShellLink, folders created, "Start in" the target's folder by default, to the console and `C:\MKLNK.TXT`. Sets up a PC's Start menu from the host. Imports ole32 | |
| `dfree/` | `DFREE [D:\ ...]`: free and total MB of each drive (default `C:\`) through GetDiskFreeSpaceExA, to the console and `C:\DFREE.TXT`. A PC's free space from the host without a DOS box | |
| `nvinfo/` | loads nv50core.vxd from its own directory, GET_INFO, a few REG_PEEKs, unloads. The first probe on a guest without the installed driver (with the driver installed it loads a second copy, so it is not in the kit) | |
| `vbetest/` | `drv16/vbe.c`'s VBE mode list from a Win16 app through DPMI, then the VBIOS's VBE/DDC read (4F15h: its capabilities, EDID block 0's header, maker, checksum, descriptors). `list` or `ddc` runs one of them. For the VBE fallback path (`NativeDisplay=0`) | |
| `hellodll/` | the toolchain probe DLL with the HAL's link recipe. `make mingw-check` builds and audits it | |
| `hello/loader.c` | runs the probe DLL variants on Windows 98 (`make -C tools/win98 hello-test`, writes `D:\HELLO.TXT`): the way to confirm that a changed MinGW still makes DLLs Windows 98 loads | |
| `exports/win98se/*.txt` | the Win98 SE export lists (KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT and DDRAW: 5825 names), the import audit's authority (docs/toolchain.md "Import audit tool") | |
| `common/` | `tlog.h`, `tlog16.h` (above) | |

The remote-control agent `rcagent` and its input VxD `rcinput.vxd` are
RCAGENT's, from its own repository (docs/environment.md 5.17).
`tools/remote/rcremote.py` runs its host client.

## Notes on single programs

- **nvlog**: nv50core.vxd's log ring (api.h "log", LOG_READ) into a
  file, for a PC where nothing listens on port 0xE9 or COM1
  (INSTALL.md section 6). In the VM it shows the VxD's own lines (COM1's,
  with time stamps), and nv50.drv's and nv50hal.dll's join them with
  `LogTo` 3. The file starts with the
  driver's record of the last start, read from the registry (the last
  report, the last failed one, the failures in a row, the last good
  start's mode, the repair: `vxd/design.md` 6), so after a failed start
  the next boot's nvlog has its reason. Where the VxD does not run (a
  boot on vga.drv without the driver's VxD) the file holds that record
  alone.
  - `nvlog [file]`: everything the ring holds into `C:\NVLOG.TXT` (the
    three before it become `C:\NVLOG.1` to `.3`) and a message box,
    `/q` without it.
  - `nvlog /follow [file]`: the same, then every new line as it comes,
    on the console too and flushed to disk each time, until Ctrl+C, a
    WM_CLOSE or the end of the session (it gives a hidden console up at
    once so Windows' shutdown is not held up, docs/environment.md 5.9).
  - `nvlog /clear` empties the ring.
- **nvset**: the driver's settings through nv50core.vxd (SETTINGS_GET /
  SETTINGS_SET, api.h), what Apply on the driver's tabs does. `nvset`
  alone prints them. Its commands: `vsync app|on|off`, `fps N|none` (15..200 in steps of
  5), `scale1|scale2|scale3 centre|full|aspect` (docs/display-policy.md),
  `primary 1|2|3`, `secondary on|off`, `fan auto|fixed N|vbios` (and `fan`
  alone: THERM_GET), `aniso app|2|4|8|16`, `fsaa app|2|4|8`, `taa
  on|off` (transparency antialiasing, off by default), `reset`,
  `ports` (DISP_PORTS: each port the card has, its socket where the
  VBIOS names it, its screen, the head on it), `rescan` (DISP_RESCAN: a screen plugged in or pulled. When the second
  screen is on and the screens changed, the settings escape goes to
  nv50.drv, as the tab does), `mode [WxH[xBPP][@HZ]]` (the desktop's mode shown,
  or set and stored in the registry with ChangeDisplaySettings and
  CDS_UPDATEREGISTRY, the old one printed first: for a game that puts the
  registry's mode back at start). Several pairs in one call make one SETTINGS_SET. The
  VxD clamps, stores the settings in `HKLM\Software\W98NV50\nv50` and
  answers what it stored, which is what is printed (to the console and
  the log). vsync and fps apply at the next flip chain or within 250 ms,
  the display policy at once (nv50.drv sets the mode again), the fan at
  once, aniso and taa within 250 ms, fsaa at the next full-screen flip
  chain and the next GL window buffers. The header of `nvset/nvset.c` has every
  detail.
- **gdibench**: uses nv50.drv's private escapes 0x4E35..0x4E38
  (`drv16/nv50drv.h`). `gdibench` times fills, scrolls, PATINVERT, text,
  memory<->screen with GPU drawing on, off, on again. `check` (27 cases
  against the DIB engine), `matrix` (every mode of 8 bpp and up, switched
  live), `soak N` (N minutes of random drawing with the cursor visible, a
  check every minute, a mode switch every ten), `stats` (the driver's
  BitBlt statistics), `trap` (a PGRAPH trap and its recovery time).
- **ddtest**: the primary (DirectDrawCreate, caps, Lock, read back with
  GDI), video-memory surfaces, every Blt case on video memory (the HAL)
  and on system memory (DirectDraw's emulation) compared (stretches
  carry their own coordinates, so each pixel's origin is checked against
  the HAL's sampling rule), exclusive full screen at 640x480x8/16/32
  under vsync "application" and frame limit 1/1 (put back at the end),
  and the flip-rate check (`ddtest vsync`): for 20 combinations of the
  vsync / frame-limit settings and DDFLIP_WAIT / NOVSYNC / INTERVALn, the
  flips in 2 s at 640x480x16 against refresh / n, or at least 1.5 x
  refresh when nothing holds them. `ddtest flipat 1920 1200 32 2` is a
  triple-buffered chain of the largest native mode. `ddtest exclkill`
  (not in the suite): a full-screen child killed with its flip chain on
  display, what the display and the mode show afterwards, and a second
  start.
- **d3d8test present**: Present's rate in a full-screen 640x480 device
  for each PresentationInterval under the vsync / frame-limit settings,
  as ddtest's.
- **gammatest**: GDI's SetDeviceGammaRamp on the desktop,
  IDirectDrawGammaControl exclusive at 640x480x8/16/32,
  IDirect3DDevice8::SetGammaRamp full screen at 32 and 16 bpp, then a
  child killed with a ramp set. Each ramp is read back through the API,
  checked against nv50core.vxd (GAMMA_GET, and GAMMA_LUT: head 0's armed
  LUT methods and every entry of the table it reads), held 3 s after a
  `HOLD` line for the capture device, and the identity put back. Then
  the ramp around a game's own changes: `ddmode` (a flip chain and an
  offscreen surface of the process's own, SetDisplayMode to 800x600x32
  and 640x480x16, the chain made again), `d3dreset` (Reset to the same
  640x480 and to 800x600), `d3drelease` (a device at the desktop's own
  mode released with the ramp on), each reported as `info` lines (the
  VxD's ramp, head 0's LUT, the API's answer) with a `HOLD` after each
  change, and the gamma rule: `gdimode` (a ramp set through GDI while
  the process has an OpenGL context current, ChangeDisplaySettings to
  800x600 and back, then the context deleted), `gdiloader` (a child
  without video memory sets a ramp and exits, then a mode change),
  `gdiexit` (a child with an OpenGL context sets a ramp and exits). `crash` also runs with the
  VxD's `GammaDeathReset` 0.
