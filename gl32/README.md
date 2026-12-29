# gl32/: nv50gl.dll, the OpenGL installable client driver

Here you find the Windows side of W98NV50's OpenGL: the DLL that
Windows 98's own `OPENGL32.DLL` loads into a program's process when the
display driver names it. It implements the ICD interface (the `Drv*`
exports, pixel formats, windows and their drawables, the swap) and the
hooks gl/ needs from the system (`gl/gl_os.h`) over nv50core.vxd. The
GL itself is `gl/` behind `gl/gl_drv.h`. The design (the swap, pixel
formats, fault frame, switches) is in `gl/design.md`, and what
`OPENGL32.DLL` does on Windows 98 in `docs/ddi/runtime.md` section 15a.

## How it is reached

`OPENGL32.DLL` asks the display driver for its ICD's name (nv50.drv
answers `OPENGL_GETINFO` with `{2, 1, "NV50GL"}`, `drv16/control.c`),
looks the name up under
`HKLM\Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers`
(`NV50GL` = `nv50gl.dll`, written by `drv16/nv50.inf`, or by
`nv50gl.reg` by hand), loads the DLL and takes its eighteen `Drv*`
exports by name. `DrvSetContext` returns gl/'s 336-entry table, through
which every `gl*` call goes. The steps as `OPENGL32.DLL` takes them:
`docs/ddi/runtime.md` 15a, "How OPENGL32.DLL finds and loads an ICD".

Without the registry value or the DLL, OpenGL is Microsoft's software
renderer, as on any Windows 98 system.

## Files

| File | What |
| --- | --- |
| `icd.c` | the eighteen `Drv*` exports, the pixel formats (`gl/caps.c`'s rows through `gl/pf.c`), windows and their drawables, the swap (the rule, the blank, the visible region, `SCREEN_GET`, the copy), the front present, the registry switches, the export log and fault frame |
| `wgl.c` | the five WGL functions `DrvGetProcAddress` hands out (`wglGetExtensionsStringARB`/`EXT`, `wglGetPixelFormatAttribivARB`/`fvARB`, `wglChoosePixelFormatARB`): `__stdcall`, inside the exports' frame, with no context needed, errors by `SetLastError` |
| `vxd.c` | `gl_os` over nv50core.vxd: the handle, `CHAN_CREATE` + `CHAN_OWN`, `BO_ALLOC` + `BO_OWN`, fences on the control page then `FENCE_WAIT`, `SCREEN_GET`, `SCANOUT_STATUS`, `SETTINGS_GET` (at most every 250 ms) with the game's own values over it, the log, time |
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
printer), `pushbuf/`, `core/msaa.c`, `core/settings.c` and
`core/profile.c`.

## Use

- Installed with the driver: the INF copies nv50gl.dll to
  `WINDOWS\SYSTEM` and writes the `OpenGLDrivers` value
  (`install/README.md`).
- Pixel formats on 16- and 32-bpp desktops only: 1-3 depth 24 + stencil
  8, depth 24, depth 16, then their twins with 2, 4 and 8 samples (4-12,
  `gl/design.md` section 9). At 8 bpp, without the VxD or with `GlOff`
  the system's software renderer serves.
- Switches under `HKLM\Software\W98NV50\nv50`, read when the DLL loads:
  `GlOff`, `GlLog`, `GlClampSpec` (each = 1), `GlMsFormats` (default 1,
  and 0 offers the three plain formats only), `GlTexUnits` (2, 3 or 4: at
  most that many texture units, for an A/B run), `PalTextures` (1: the
  paletted textures' extensions), `TaaVariant` (transparency
  antialiasing's variant for comparison and debugging, shared with
  nv50hal.dll: `hal32/README.md` "Registry switches"). What
  they do is in `gl/design.md` section 8.
- The driver tab's vsync, frame limit, forced anisotropy, forced FSAA
  and transparency antialiasing apply to OpenGL as to Direct3D.
- Log lines start `gl: ` (`NVLOG.TXT`, or a VM's debug console). A
  fault inside an export is a `gl: FAULT in DrvX` line, which
  `nv50gl.map` resolves (`gl/design.md` section 8).

## Test

`tools/win98/gltest` runs gl/'s scenes through `OPENGL32.DLL` and this
DLL in a window, plus the WGL cases (pixel formats and
`ChoosePixelFormat`'s picks, the WGL extension functions with and
without a context, every format's attributes and drawable, share lists with display lists and
textures, `wglCopyContext`, `wglUseFontBitmaps` and `wglUseFontOutlines`
against the system's software renderer, the core entries of GL 1.2 and
1.3 through `wglGetProcAddress` by the version reported, the swap's covered, moved,
resized and front cases, swap intervals, mode changes, gamma, dropped
frames, `GlOff`, a child that crashes inside a frame). `gldemo` draws a
visible picture in a window and full screen (`ms=N`: a format with N
samples through `wglChoosePixelFormatARB`). `glprobe` reports what
`OPENGL32.DLL` and GDI offer. How to run them is `docs/testing.md`.
