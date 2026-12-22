# tab32/ — nv50cpl.dll, the GeForce tab

Here you find the driver's settings page in Display Properties >
Settings > Advanced:
one page titled "GeForce" with the display policy, the full-screen
Direct3D and DirectDraw options, the fan and an About line. It is a
32-bit in-process COM server that desk.cpl loads for this adapter only.
The settings themselves live in nv50core.vxd (`vxd/design.md` "Settings
and the registry"), and `tools/win98/nvset` sets the same values from the
command line. How desk.cpl finds and calls property-sheet extensions on
Windows 98 is in `docs/ddi/runtime.md` section 12.

## Contents

| File | What |
| --- | --- |
| `nv50cpl.c` | the COM server (class factory, `IShellExtInit`, `IShellPropSheetExt`, vtables in C), the tab's dialog procedure, Apply |
| `nv50cpl.h` | control ids and the CLSID |
| `nv50cpl.rc` | the tab's dialog (`IDD_PAGE`, 256x312 dialog units) and the version block |
| `nv50cpl.def` | the exports (`DllGetClassObject`, `DllCanUnloadNow`) |
| `nv50cpl.reg`, `nv50cpl-remove.reg` | the registration for the development loop (the INF does it on an install) |
| `Makefile` | MinGW i686, called by `make win98` |

## The page

| Group | Controls | How it applies |
| --- | --- | --- |
| Display | the primary screen (a line per port the card has, each with its socket where DISP_PORTS names it and the screen found there: its EDID name and signal type. Greyed with one screen), the second screen (same picture / off, with the reason when it stays off and the port of a third screen, which stays dark), the scaling of each port (centred / full / keep aspect: a port with a digital screen only), "Identify ports" (a large port number on each screen for 3 s, DISP_IDENTIFY) | SETTINGS_SET, then `ExtEscape(NV50_ESC_SETTINGS)` on the display DC so nv50.drv sets the mode again (`drv16/design.md` "The settings escape") |
| Direct3D and DirectDraw (full screen) | vsync, the frame limit, anisotropic filtering, antialiasing (FSAA), transparency antialiasing (each below the table) | SETTINGS_SET. nv50hal.dll takes the values at the next flip chain or context and within 250 ms while running, FSAA from the next game on, transparency antialiasing within 250 ms (nv50hal.dll, nv50gl.dll) |
| Fan | automatic (the VBIOS's curve), fixed N % (a floor under the curve, at least the VBIOS's minimum), do not control (the card's power-on duty, named from THERM_GET's `vbios_duty`). The temperature, duty and target are read every second while the page is shown | SETTINGS_SET (the VxD applies a fan change at once), THERM_GET |
| About | nv50core.vxd's API, the board (by GET_INFO's `pci_id`), the GPU, VRAM, the display path and mode | GET_INFO |

The Direct3D and DirectDraw group's controls:

- **vsync** ("V-sync" on the page): "Application", "Always on", "Always off".
- **The frame limit**: a trackbar, none or 15 to 200 fps in steps of 5,
  with "2x of 60 Hz" or "every 2nd refresh" beside it when the refresh
  SCANOUT_STATUS reports divides.
- **Anisotropic filtering**: the application's choice, or 2x to 16x
  forced.
- **Antialiasing (FSAA)**: the application's choice, or 2x/4x/8x forced,
  with the video memory the level costs at the desktop mode and the
  level the driver falls back to when it does not fit, from
  `core/msaa.c`.
- **Transparency antialiasing**: a checkbox under the FSAA combo: alpha
  to coverage of a sharpened alpha instead of the alpha test on
  alpha-tested draws into a target with 4 or 8 samples, Direct3D and
  OpenGL (`hal32/design.md` section 15).

- **Apply** (and OK) sends only the controls the user changed, over the
  VxD's current copy read at Apply (what nvset changed meanwhile is not
  undone). Of `flags` it sends only the transparency antialiasing bit,
  and only when its checkbox changed. The escape follows only when a
  display setting changed.
  Cancel has nothing to undo: nothing is applied before Apply.
- **Keyboard**: every mnemonic of the page is unique and none is A, so
  Alt+A reaches the sheet's Apply (`nv50cpl.rc`).
- **When the display setting cannot apply now**: a primary screen that
  cannot take the desktop mode applies at the next start (the escape's
  NEXTBOOT, and the page says so). If the set fails otherwise, nv50.drv stores
  and sets the old values again (on the VBE path when the engine itself
  failed), the page says so and stays open
  (`PSNRET_INVALID_NOCHANGEPAGE`).
- **A card with a third port** gets port 3's radio button and scaling.
  The template holds them hidden, and `three_ports` in `nv50cpl.c` shows
  them and moves the Display group's other controls closer, so the group
  and the page keep their size. A card with two ports shows the template
  as it is. A `primary` the card has no port for shows as port 1 and is
  stored only when the user picks another.
- **Greyed controls say why**: the Display group when the native display
  path is not up (on the VBE path the VBIOS chooses) or nv50.drv does not
  answer the escape. After a native failure in this session (GET_INFO
  `disp_state` FAILED) it stays usable with "applies at the next start".
  The Fan group when the driver does not drive the fan.
- **The FSAA note** (`IDC_FSAA_NOTE` under the combo `IDC_FSAA`,
  `nv50cpl.c` `fsaa_note`): the cost of the level at the desktop mode is
  `nv50_fsaa_cost(width, height, bpp, level, stencil 1, back buffers 2)`
  (`core/msaa.c`, the figure the HAL's fallback counts), set against what
  DirectDraw may use: min(VRAM, 256 MB) less the framebuffer window
  (GET_INFO `fb_gpu_size`, 16 MB when it is 0). It reads "At WxHxB: N MB
  of video memory per game (of M MB)", or "N MB does not fit the M MB;
  4x will be used" (the level `nv50_fsaa_fit` finds, or "no
  antialiasing"), then "Applies to the next full-screen game." At 4x and
  1024x768x32 it shows 48 MB of 240 MB (the reference VM, 2026-11-10).
- **Screens plugged in later**: the page asks DISP_RESCAN when it is shown
  and every 4 s while it is. The labels follow, and with the second screen
  wanted the escape is sent once so it comes up (or goes off) at once. The
  primary's port is not rescanned.

## Registration and loading

Under the display adapter's class key, so desk.cpl loads it for this
adapter only and it leaves with the driver: `HKR\shellex\
PropertySheetHandlers\W98NV50` = `{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}`,
with the class under `HKCR\CLSID\{...}\InprocServer32` = `nv50cpl.dll`,
`ThreadingModel` Apartment (`drv16/nv50.inf` section `NV50.Tab`, the
DLL in `NV50.Copy`). Of the three registrations Windows 98 SE offers
(`docs/ddi/runtime.md` section 12), this one puts the page on Settings >
Advanced. `Initialize` gets `hkeyProgID` = HKLM and a data object with
"Display Device". The page is added only when nv50core.vxd answers
GET_INFO with the API version the DLL was built for.

`nv50cpl.reg` writes the same keys for the development loop under
`Class\Display\0002`, the reference VM's adapter key. Another machine's
index differs (`tools/vm/w9xreg.py SYSTEM.DAT 'class\display'` prints
it).

## Building

    make -C tab32        # or: make win98  ->  build/win98/tab32/nv50cpl.dll, also in install/out/

MinGW i686 with no C runtime (`-nostartfiles -nodefaultlibs`, its own
`memset`/`memcpy`, `DllMain` as the entry, libgcc static), x87 code,
ANSI. An ordinary per-process DLL (not the HAL's shared arena). Imports
from KERNEL32, USER32 and GDI32 only, audited against Windows 98 SE's
export lists by `tools/gen/check_imports.py` in the Makefile. comctl32's
`CreatePropertySheetPageA` is bound at run time with GetProcAddress, as
no comctl32 export list exists yet. `core/msaa.c` is compiled in for the
FSAA cost line. The recipe is `docs/toolchain.md`'s MinGW DLL recipe.

## Trying it

`make win98 && make deploy`, `D:\DEVCOPY.BAT` in the guest (it copies the
DLL), restart, then Display Properties > Settings > Advanced > GeForce. The
DLL logs `nv50cpl: ...` lines to port 0xE9 only (`$VM_DIR/debugcon.log`
in the VM). On a PC nothing reads them.
