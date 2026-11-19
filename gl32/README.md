# gl32/: nv50gl.dll, the OpenGL installable client driver

`gl32/` is the Windows side of nv50-legacy's OpenGL: the DLL that
Windows 98's own `OPENGL32.DLL` loads into a program's process when the
display driver names it. It implements the ICD interface (the `Drv*`
exports, pixel formats, windows and their drawables, the swap) and the
hooks gl/ needs from the system (`gl/gl_os.h`) over nv50core.vxd; the GL
itself is `gl/` behind `gl/gl_drv.h`. The design (the swap, pixel
formats, fault frame, switches) is `gl/design.md`; what `OPENGL32.DLL`
does on Windows 98 is `docs/ddi/runtime.md` section 15a.

## How it is reached

1. `OPENGL32.DLL` (NT 4's 4.0.1381.4 on Windows 98 SE) asks the display
   driver for its ICD's name: `QUERYESCSUPPORT` and `OPENGL_GETINFO`
   (0x1101), which nv50.drv answers with `{2, 1, "NV50GL"}`
   (`drv16/control.c`).
2. It looks the name up under
   `HKLM\Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers`
   (`NV50GL` = `nv50gl.dll`, written by `drv16/nv50.inf`, or by
   `nv50gl.reg` by hand).
3. It loads the DLL and takes `DrvValidateVersion`,
   `DrvSetCallbackProcs` and the sixteen other exports by name;
   `DrvSetContext` returns gl/'s 336-entry table, through which every
   `gl*` call goes.

Without the registry value or the DLL, OpenGL is Microsoft's software
renderer, as on any Windows 98 system.

## Files

| File | What |
| --- | --- |
| `icd.c` | the eighteen `Drv*` exports, the three pixel formats, windows and their drawables, the swap (the rule, the blank, the visible region, `SCREEN_GET`, the copy), the front present, the registry switches, the export log and fault frame |
| `vxd.c` | `gl_os` over nv50core.vxd: the handle, `CHAN_CREATE` + `CHAN_OWN`, `BO_ALLOC` + `BO_OWN`, fences on the control page then `FENCE_WAIT`, `SCREEN_GET`, `SCANOUT_STATUS`, `SETTINGS_GET` (at most every 250 ms), the log, time |
| `gl32.h` | the ICD interface's types and the functions between `icd.c` and `vxd.c` |
| `nv50gl.def` | the exports by name, as `OPENGL32.DLL` asks for them |
| `nv50gl.rc` | the version resource (`hal32/version.rc`) |
| `nv50gl.reg`, `nv50gl-remove.reg` | the `OpenGLDrivers` value, and its removal, for a manual install |
| `Makefile` | the MinGW build |

## Build

`make win98` builds `build/win98/gl32/nv50gl.dll` (and its link map
`nv50gl.map`, not installed) and copies it to `install/out/`. The
`Makefile` is the HAL's DLL recipe (`docs/toolchain.md`) without the
shared-arena rules: an ordinary DLL with private data and relocations at
image base 0x6A000000, our `DllMain` as the entry, no C runtime
(`hal32/crt.c` compiled in as it is), `-march=pentium4 -msse2`, imports
from KERNEL32 (with ordinal 96, `_ConfirmWin16Lock`), USER32, GDI32 and
ADVAPI32 only, audited against Windows 98 SE's export lists by
`tools/gen/check_imports.py`. It links gl/, `shader/` (without the IR
printer), `pushbuf/`, `core/msaa.c` and `core/settings.c`.

## Use

- Installed with the driver: the INF copies nv50gl.dll to
  `WINDOWS\SYSTEM` and writes the `OpenGLDrivers` value
  (`install/README.md`).
- Pixel formats on 16- and 32-bpp desktops only (formats 1-3: depth 24 +
  stencil 8, depth 24, depth 16); at 8 bpp, without the VxD or with
  `GlOff` the system's software renderer serves.
- Switches under `HKLM\Software\nvlegacy\nv50`, read when the DLL loads:
  `GlOff` = 1 (offer no pixel formats: the system's software renderer;
  the A/B for "is it our driver"), `GlLog` = 1 (log every export call),
  `GlClampSpec` = 1 (`GL_CLAMP` by GL 1.1's letter instead of
  clamp-to-edge).
- The driver tab's vsync, frame limit, forced anisotropy and forced FSAA
  apply to OpenGL as to Direct3D.
- Log lines start `gl: ` (`NVLOG.TXT`, or a VM's debug console). A
  fault inside an export is logged as `gl: FAULT in DrvX: ...
  nv50gl+offset` and passed on to the program; `nv50gl.map` turns the
  offset into a function.

## Test

`tools/win98/gltest` runs gl/'s scenes through `OPENGL32.DLL` and this
DLL in a window, plus the WGL cases (pixel formats and
`ChoosePixelFormat`'s picks, share lists, the swap's covered, moved,
resized and front cases, swap intervals, mode changes, gamma, dropped
frames, `GlOff`, a child that crashes inside a frame); `gldemo` draws a
visible picture in a window and full screen; `glprobe` reports what
`OPENGL32.DLL` and GDI offer. How to run them is `docs/testing.md`.
