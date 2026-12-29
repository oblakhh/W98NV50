# tab32/ — nv50cpl.dll, the driver's three tabs

Here you find the driver's settings pages in Display Properties >
Settings > Advanced: "Output" with the display policy, "Games" with the
Direct3D, DirectDraw and OpenGL options, and "GeForce" with the fan,
the switch for DOS games and About. The DLL is a
32-bit in-process COM server that desk.cpl loads for this adapter only.
The settings themselves live in nv50core.vxd (`vxd/design.md` "Settings
and the registry"), and `tools/win98/nvset` sets the same values from the
command line. How desk.cpl finds and calls property-sheet extensions on
Windows 98 is in `docs/ddi/runtime.md` section 12.

## Contents

| File | What |
| --- | --- |
| `nv50cpl.c` | the COM server (class factory, `IShellExtInit`, `IShellPropSheetExt`, vtables in C), the pages' dialog procedure, Apply |
| `nv50cpl.h` | control ids and the CLSID |
| `nv50cpl.rc` | the pages' dialogs, each 256x218 dialog units, and the version block |
| `nv50cpl.def` | the exports (`DllGetClassObject`, `DllCanUnloadNow`) |
| `nv50cpl.reg`, `nv50cpl-remove.reg` | the registration for the development loop (the INF does it on an install) |
| `Makefile` | MinGW i686, called by `make win98` |

## The pages

| Page, group | Controls | How it applies |
| --- | --- | --- |
| Output, Desktop | the screen of the desktop (a radio button per socket: its name where DISP_PORTS has it, else its port number, and the screen's EDID name and signal type. Greyed with one screen), beside each the scaling (a socket with a digital screen only, empty otherwise) | SETTINGS_SET, then `ExtEscape(NV50_ESC_SETTINGS)` on the display DC so nv50.drv sets the mode again (`drv16/design.md` "The settings escape") |
| Output, Second screen | the same picture on a second screen, and a line that says which socket has it and which third one stays dark, or why it is off, or why the page is grey | the same |
| Output, Current setup | the desktop's mode, the timing its screen gets (DISP_PORTS), the socket of the next start when the setting's socket got its screen after this one, "Identify": a large port number on each screen for 3 s (DISP_IDENTIFY) | reads only |
| Games, top | "Settings for:": all games or one, "Add game..." (the EXE by comdlg32's dialog, then `IDD_ADDGAME` for the name), "Remove", and the game's path | the registry keys under `Games` (`core/profile.h`), which nv50hal.dll and nv50gl.dll read when the game starts |
| Games, Frame rate | vsync, the frame limit (none or 15 to 200 fps in steps of 5) | SETTINGS_SET. nv50hal.dll and nv50gl.dll take the values at the next flip chain or context and within 250 ms while running |
| Games, Picture quality | antialiasing (FSAA) and anisotropic filtering, the application's choice or forced, and transparency antialiasing (`hal32/design.md` section 15) | SETTINGS_SET. FSAA from the next game on, the others within 250 ms |
| GeForce, Fan | automatic (the VBIOS's curve), at least N % (a floor under the curve, at least the VBIOS's minimum), do not control (the card's power-on duty, named from THERM_GET's `vbios_duty`), the temperature and the duty | SETTINGS_SET (the VxD applies a fan change at once), THERM_GET |
| GeForce, DOS games | "Faster VESA graphics": the shadow framebuffer (`vxd/design.md` section 11). Greyed with the reason while `MiniVDD` or `DosFlip` is 0 | the registry value `ShadowLfb`, then SETTINGS_SET with nothing changed, at which the VxD reads its switches again |
| GeForce, About | the driver's version, the board (by GET_INFO's `pci_id`), the GPU, the memory, the desktop and the display path. "Copy" puts these lines on the clipboard | GET_INFO |

How the pages work:

- **One handler adds the three pages**: `AddPages` calls the sheet's
  callback once for each. A page's state (`struct page`) is made when
  it is shown first, and Apply reaches only pages that were.
- **Every position stands in the templates.** Output has two:
  `IDD_OUTPUT` for a card with two sockets and `IDD_OUTPUT3` for one
  with three. `AddPages` asks DISP_PORTS and takes the one that fits.
  No code moves a control.
- **Apply** (and OK) sends only the controls the user changed on the
  page, over the VxD's current copy read at Apply (what nvset changed
  meanwhile is not undone, nor what the page before stored). Of `flags`
  it sends only the transparency antialiasing bit. Only Output sends the
  escape, when a display setting changed. Cancel has nothing to undo:
  nothing is applied before Apply.
- **Settings for one game** are a model in memory (`struct games`) from
  the page's first show to Apply. The five lists show one entry of it.
  A game's lists begin with "Default (...)", which names the value for
  all games. Apply writes the games added, changed or removed, each with
  only the values that differ from "Default", then the general settings.
  The path is stored in its long form, in which Windows reports a running
  program. A new game's name is the product name from the EXE's version
  block, else its folder's name. An EXE that is in the list already is
  shown, not added twice. At 64 games "Add game..." is grey.
- **Keyboard**: every mnemonic is unique on its page and none is A, so
  Alt+A reaches the sheet's Apply (`nv50cpl.rc`).
- **When the display setting cannot apply now**: a screen that cannot
  take the desktop mode applies at the next start (the escape's
  NEXTBOOT, and the page says so). If the set fails otherwise, nv50.drv
  stores and sets the old values again (on the VBE path when the engine
  itself failed), the page says so and answers `PSNRET_INVALID`: the
  sheet stays open and turns to it. The pages after it keep their
  changes, and the next OK stores them.
- **A `primary` without a screen** shows as the socket the desktop is
  on, and is stored only when the user picks another.
- **Greyed controls say why**: Output when the native display path is
  not up (on the VBE path the VBIOS chooses) or nv50.drv does not answer
  the escape. After a native failure in this session (GET_INFO
  `disp_state` FAILED) it stays usable with "applies at the next start".
  The fan when the driver does not drive it.
- **Screens plugged in later**: Output asks DISP_RESCAN when it is shown
  and every 4 s while it is. The labels follow, and with the second
  screen wanted the escape is sent once so it comes up (or goes off) at
  once. The desktop's port is not rescanned.

## Registration and loading

Under the display adapter's class key, so desk.cpl loads it for this
adapter only and it leaves with the driver: `HKR\shellex\
PropertySheetHandlers\W98NV50` = `{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}`,
with the class under `HKCR\CLSID\{...}\InprocServer32` = `nv50cpl.dll`,
`ThreadingModel` Apartment (`drv16/nv50.inf` section `NV50.Tab`, the
DLL in `NV50.Copy`). Of the three registrations Windows 98 SE offers
(`docs/ddi/runtime.md` section 12), this one puts the pages on Settings >
Advanced. `Initialize` gets `hkeyProgID` = HKLM and a data object with
"Display Device". The pages are added only when nv50core.vxd answers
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
from KERNEL32, USER32, GDI32 and ADVAPI32 only, audited against Windows 98 SE's
export lists by `tools/gen/check_imports.py` in the Makefile. comctl32's
`CreatePropertySheetPageA`, comdlg32's `GetOpenFileNameA` and
version.dll's three functions are bound at run time with GetProcAddress,
as no export lists of these DLLs exist yet. The recipe is `docs/toolchain.md`'s MinGW DLL recipe.

## Trying it

`make win98 && make deploy`, `D:\DEVCOPY.BAT` in the guest (it copies the
DLL), restart, then Display Properties > Settings > Advanced. The
DLL logs `nv50cpl: ...` lines to port 0xE9 only (`$VM_DIR/debugcon.log`
in the VM). On a PC nothing reads them.
