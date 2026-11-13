# tools/win98 — guest-side utilities (MinGW i686)

Where the test tools' result lines go: `common/tlog.h` (32-bit tools) and
`common/tlog16.h` (Win16 tools, through the VxD's PM API entry) follow the
driver's log target (api.h "log"). On first use they ask nv50core.vxd
with an empty LOG_WRITE; then each line goes to port 0xE9 (QEMU's
debugcon: the VM, `~/win98/debugcon.log`, as always), into the VxD's log
ring (a PC: read it with `nvlog`), or both, as the VxD answers (LogTo).
Without the VxD, or with an older one that does not know LOG_WRITE: port
0xE9. Lines keep their prefix (`ddtest: ...`), so host scripts that grep
debugcon.log work unchanged. Users: ddtest, d3dtest, d3d8test, gammatest, gdibench,
nvset, dispprobe, xmmtest, tabprobe, pm16test, vbetest, inputtest. e9test probes the
port itself and stays on it; nvinfo, nvblit and the hello loader write
the console / files only.

- `fbdump.c` — dumps the primary surface to `D:\fbdump.raw` through the DirectDraw
  primary lock, for screen checks without a capture dongle (phase 3).
- `dp2rec/` — a shim `d3d8.dll`/`ddraw.dll` proxy that records the DP2 token
  stream a game sends, for the Linux replay tool (phase 5).
- `nvinfo.c` — opens `\\.\NV50CORE`, calls GET_INFO and prints it; the first
  thing to run after the VxD loads (phase 2).
- `nvlog/` — nv50core.vxd's log ring (api.h "log", LOG_READ) into a file,
  for a PC where nothing listens on port 0xE9 or COM1
  (install/BAREMETAL.md): `nvlog [file]` everything the ring holds into
  `C:\NVLOG.TXT` (the three before it become `C:\NVLOG.1` to `.3`) and a message
  box, `/q` without it; `nvlog /follow [file]` the same, then every new
  line as it comes, on the console too and flushed to disk each time, until
  Ctrl+C; `nvlog /clear` empties the ring. In the VM it shows the VxD's
  own lines (COM1's, with time stamps); nv50.drv's and nv50hal.dll's join
  them with `LogTo` 3 (api.h).
- `nvset/` — the driver's settings through nv50core.vxd (SETTINGS_GET/SET,
  api.h API 9; docs/drivertab-plan.md T0), what the driver tab's Apply
  will do: `nvset` prints them, `nvset vsync app|on|off`, `nvset fps 1..4`
  (refresh / N), `nvset primary 1|2`, `nvset secondary on|off`, `nvset
  scale1|scale2 centre|full|aspect` (docs/display-policy.md), `nvset fan
  auto|vbios|fixed N`, `nvset reset`;
  several pairs in one call. Prints what the VxD stored (it clamps) to the
  console and the log (see the top). Only vsync and fps are applied today (the HAL,
  T3); the others are stored for T2/T4/T6, and nothing survives a reboot
  until T2 (the registry).
- `gdibench/` — measures and checks nv50.drv's 2D path through plain GDI
  calls; all output goes to the log (see the top; `~/win98/debugcon.log` in the VM), nothing to
  disk. Uses nv50.drv's private escapes 0x4E35..0x4E38 (`drv16/nv50drv.h`).
  - `gdibench`: times fills, scrolls, PATINVERT, text, memory<->screen with
    GPU drawing on, off, on again.
  - `gdibench check`: 27 cases drawn on the GPU and by the DIB engine on the
    same background, compared pixel by pixel.
  - `gdibench matrix`: the check in every mode of 8 bpp and up, switched live.
  - `gdibench soak N`: N minutes of random drawing with the cursor visible,
    the check every minute, a mode switch every ten (D4 "hours of use").
  - `gdibench stats`: the driver's BitBlt statistics into the log.
  - `gdibench trap`: provokes a PGRAPH trap and times the recovery (IRQ path).
  Copy `build/win98/gdibench/gdibench.exe` to the transfer disk (`D:\BENCH`)
  and restart the guest (SETUP.md "Dev loop") before running it.
- `ddtest/` — checks of nv50hal.dll, the DirectDraw HAL (hal32/README.md);
  one line per check to the log (see the top), failures say FAIL, the last line counts
  them. H0: DirectDrawCreate, caps, the primary written through Lock and
  read back with GDI. H1: video-memory surfaces at 8/16/32 bpp written and
  read back, a 64-surface leak check, a 16 MB surface, a blit to the
  primary. H2 (bltcheck): every Blt case on video memory (the HAL) and on
  system memory (DirectDraw's emulation), compared: fills, copies,
  overlaps, clip lists, source colour keys, stretches (the source carries
  its own coordinates, so each pixel's origin is checked against the
  HAL's sampling rule). Then exclusive full screen at 640x480x8/16/32
  (switches the mode; `ddtest desktop` skips this part).
- `tabprobe/` — driver tab step T1 (docs/drivertab-plan.md): a shell
  extension DLL (COM in-process server, IShellExtInit + IShellPropSheetExt,
  no CRT) with one CLSID per candidate registration: A = our driver key
  `Class\Display\0002\shellex\PropertySheetHandlers`, B = `Controls
  Folder\Display\...`, C = `Controls Folder\Device\...`
  ({9357C772-D8A5-47F1-8BC9-19843DE8BA01/02/03}). `tabprobe.reg` registers
  all three at once (DLL at `C:\WINDOWS\SYSTEM\TABPROBE.DLL`; check first
  that `0002` is the key whose `DEFAULT\drv` is nv50.drv),
  `tabprobe-remove.reg` takes them out. Every page it adds is titled
  "nvprobe A/B/C". Everything the shell calls is logged (see the top) and
  `C:\TABPROBE.LOG` (lines `tabprobe ...`): the CLSID asked, every
  QueryInterface, Initialize's pidlFolder, data object formats and data,
  hkeyProgID's values and which known key it matches, AddPages,
  ReplacePage's page id, the page's WM_INITDIALOG with the sheet's tabs,
  and once per process the display driver keys and the handlers already
  registered.
  (switches the mode; `ddtest desktop` skips this part), under vsync
  "application" and frame limit 1/1 whatever the settings were (put back
  at the end), and the T3 flip-rate check (`ddtest vsync` alone): for 20
  combinations of the vsync / frame-limit settings (set through the VxD)
  and DDFLIP_WAIT / NOVSYNC / INTERVALn, the flips in 2 s at 640x480x16
  against refresh / n, or at least 1.5 x refresh when nothing holds them.
- `d3d8test/` — the DX8 path (hal32/README.md D7, phase 6 shaders), then
  the T3 check (`d3d8test present` alone): Present's rate in a full-screen
  640x480 device for each PresentationInterval under the vsync /
  frame-limit settings, as ddtest's.
- `gammatest/` — the gamma ramp (hal32/README.md "Gamma"): GDI's
  SetDeviceGammaRamp on the desktop, IDirectDrawGammaControl exclusive at
  640x480x8/16/32, IDirect3DDevice8::SetGammaRamp full screen at 32 and
  16 bpp, then a child killed with a ramp set (`gammatest gdi|ddraw|d3d8|
  crash` alone; `gammatest hold` keeps GDI's "half" ramp 20 s). Each ramp
  is read back through the API and checked against nv50core.vxd
  (GAMMA_GET, and GAMMA_LUT: head 0's armed LUT methods and every entry
  of the table it reads), held 3 s after a `HOLD` line for the capture
  card, and the identity is put back.

- `nvagent/` — remote control agent for the bare-metal bench PC (TCP 9898,
  token in `C:\NVAGENT.KEY`): run/kill programs, files both ways, keyboard
  and mouse injection, GDI screenshots, reboot. Host side, protocol,
  install and security: `tools/remote/README.md`. `nvagent /install` sets
  it up to start with Windows (RunServices); `nvagent.reg` /
  `nvagent-remove.reg` do the same by hand. WSOCK32.DLL is bound at run
  time (no Win98 SE export list for it in `exports/` yet: copy
  `C:\WINDOWS\SYSTEM\WSOCK32.DLL` out of the guest and add
  `exports/win98se/wsock32.txt` to audit it like the rest).
- `nvinput/` — `nvinput.vxd`, nvagent's input VxD (Open Watcom, its own
  Makefile with vxd/Makefile's recipe; interface `nvinput.h`, provenance
  `SOURCES.md`): scan codes through VKD_Force_Keys and mouse packets
  through VMOUSE, below USER, so DirectInput games and Ctrl+Alt+Del see
  them. Not part of the driver: shipped in BENCH only, loaded and unloaded
  by nvagent (`tools/remote/README.md` "Input through nvinput.vxd", with
  the conventions it assumes and the VM test plan).
- `inputtest/` — what DirectInput receives: a window plus a DirectInput 5
  keyboard and mouse (exclusive foreground by default, `/kbd` and `/mouse
  ex|nonex|off`), every key (DIK = scan code), mouse delta and button,
  and the window's WM_KEY*/WM_CHAR/WM_*BUTTON*/WM_MOUSEMOVE and the cursor
  position for N seconds (`inputtest [seconds]`, default 30), to the log
  (see the top) and `C:\INPUTTEST.LOG`. DINPUT.DLL is bound at run time.
  In the bare-metal kit as `BENCH\INPTEST.EXE` (8.3).

All built with `i686-w64-mingw32-gcc -march=i686 -mno-sse -mfpmath=387 -static-libgcc`
and audited with `objdump -p` against Win98 exports (CLAUDE.md direction 17).
