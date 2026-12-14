# Architecture

Here you find how W98NV50 is built, as the code stands: the binaries
and how they fit together, the contracts between them (the ioctl API,
the shared block, the pushbuffer), how a frame flows, and where
everything lives in the repository. Each section names its code
folder's `README.md` (the files, the build, the tests) and `design.md`
(the reference), where you find the details. The design and the
reasons behind it are in [design.md](design.md), how it evolved in
[history.md](history.md), and the terms in the
[glossary](README.md#glossary). Code and documents cite this page by
section number, so the numbers stay. When this page and the code
disagree, it is decided case by case, as for our other design
documents (`docs/README.md` "When a document and the code disagree").

W98NV50 is a native Windows 98 SE display driver for the GeForce GTS
250 (G92b, chipset NV92, NVIDIA's Tesla generation, "NV50 family" in
nouveau's terms). It gives Windows 98 an accelerated GDI desktop, a
DirectDraw HAL, and Direct3D at the full DirectX 8.1 feature level (fixed
function, hardware T&L, vertex shaders 1.1, pixel shaders 1.1 to 1.4)
under the DirectX 9.0c runtime, an OpenGL ICD with a native OpenGL
1.4, native modesetting with flat-panel scaling, a second screen on
its own timing, a hardware cursor, gamma ramps, forced FSAA, a driver
page in Display Properties, and a mini-VDD for full-screen DOS boxes.
Shader models 2.0 and 3.0 are not supported (`docs/design.md` "Goals and
scope").

Everything is written from public sources: nouveau (the kernel driver,
ported register sequence by register sequence), Mesa's nv50 Gallium driver
(3D state, formats, the blitter), envytools (register database, ISA
tables, bit-exact ALU models) and the public descriptions of the Windows
9x driver model.

## 1. The binaries

Five binaries make up the driver: the core in ring 0, which owns the
card, and four clients in ring 3. Three of them, nv50.drv, nv50hal.dll
and nv50gl.dll, get memory and channels from the core and then feed the
GPU themselves. The fourth, nv50cpl.dll, is the GeForce tab in Display
Properties, which reads and sets the core's settings.

```
 Win32 applications, games            Win16/GDI applications
   |  ddraw / d3d8 / d3d9 (9.0c)         |  GDI (gdi.exe, user.exe)
   |  DDRAW16 (16-bit half)              |
   v                                     v
 nv50hal.dll  <-- shared block -->   nv50.drv            nv50cpl.dll
 32-bit HAL,   (DPMI memory, 16 KB)   16-bit display      Display Properties
 DirectDraw + Direct3D,               driver, DIB engine  page (desk.cpl)
 shader compiler                      minidriver
   |  DeviceIoControl                    |  PM API (INT 2Fh 1684h)       |
   |  + direct pushbuffer writes         |  + direct pushbuffer writes   | DeviceIoControl
   v                                     v                               v
 ---------------------------- nv50core.vxd (ring 0) ----------------------------
   GPU core (core/): BARs, VRAM heap, GPU VM, channels, fences, interrupts,
   display engine, VBIOS interpreter, fan, settings, log ring
 ------------------------------------------------------------------------------
                                     |
                         GeForce GTS 250 (PCIe, 1 GB)
```

| Binary | What it does | Loaded by | Source | Toolchain |
| --- | --- | --- | --- | --- |
| `nv50core.vxd` | Owns the GPU: maps the BARs, brings the engines up (nouveau's order), allocates VRAM and GPU virtual memory, creates channels, serves fences, decodes interrupts and traps, drives the display engine, the fan and the settings, keeps the log ring. Every other part is its client. | VDD, at boot, as the display class's `minivdd` (`drv16/nv50.inf`). A client can also load it dynamically with `CreateFile("\\.\...\NV50CORE.VXD")` | `vxd/` + `core/` | Open Watcom `wcc386`, LE fixed by `tools/gen/w9xfix.py vxd` |
| `nv50.drv` | The display driver GDI talks to: a DIB-engine (DIBENG) minidriver forked from vmdisp9x. Sets modes (native or VBE), accelerates BitBlt and SaveScreenBitmap on the 2D engine, hands DirectDraw the HAL, owns the palette, gamma ramp and hardware cursor entry points. | GDI, as the display driver (`HKR,DEFAULT,drv,,nv50.drv`) | `drv16/` | Open Watcom `wcc` 16-bit, small model, NE, `check_ne.py` audit |
| `nv50hal.dll` | The DirectDraw HAL and the Direct3D HAL (DX5 to DX8 interfaces through the 9.0c runtime), with the shader compiler linked in. Writes its own pushbuffer and kicks the GPU without an ioctl per frame. | DirectDraw, by the name nv50.drv gives it (`DDGET32BITDRIVERNAME`). One image in the Win9x shared arena, every section shared | `hal32/` + `shader/` + `pushbuf/` | MinGW-w64 i686 GCC, `-march=pentium4 -msse2`, no CRT, imports from KERNEL32, USER32, ADVAPI32 only |
| `nv50cpl.dll` | The "GeForce" page in Display Properties > Settings > Advanced: display policy, vsync, frame limit, anisotropy, FSAA, fan. | `desk.cpl`, as a property sheet handler registered under the adapter's class key | `tab32/` | MinGW-w64 i686 GCC, x87, no CRT, imports from KERNEL32, USER32, GDI32 |
| `nv50gl.dll` | The OpenGL installable client driver (section 11): the `Drv*` exports, the pixel formats, the swap, and the OpenGL 1.4 implementation `gl/` with the shader compiler's fixed-function generators. Its own channel per process, its own pushbuffer. | Windows 98's `OPENGL32.DLL`, into each application that uses OpenGL: nv50.drv answers `OPENGL_GETINFO` with `NV50GL`, the registry's `OpenGLDrivers` names the DLL | `gl32/` + `gl/` + `shader/` + `pushbuf/` | MinGW-w64 i686 GCC, SSE2, no CRT (`hal32/crt.c`), an ordinary DLL (private data, relocations), imports from KERNEL32, USER32, GDI32, ADVAPI32 |

The INF (`drv16/nv50.inf`) copies all five into `WINDOWS\SYSTEM`
(`DestinationDirs` 11), registers the VxD as the mini-VDD, lists every
mode the card can do under `MODES` (the driver refuses what the screen
cannot take), maps 16 colours to `vga.drv`, registers the tab's COM
class and writes the OpenGL driver's name (`NV50GL` = `nv50gl.dll`
under `HKLM\Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers`). `install/` holds the update script, the bare-metal kit and the
registry snippets (`install/README.md`).

**The same core on Linux: `nv50tool`.** The core (`core/*.c`) is portable
C behind a small OS layer (`core/os/os.h`: map a BAR, PCI config space,
pinned memory, IRQ hook, one lock, time, log). It builds twice: with
`core/os/win9x_vxd.c` into the VxD, and with `core/os/linux_vfio.c` into
`nv50tool` (`tools/linux/`), a user-space driver that owns the card through
VFIO (BARs by region mmap, INTx through an eventfd, DMA through the
IOMMU). Hardware bring-up, the stress test, the native display work and
the shader tests on the card all happened there first: a GPU hang costs a
process, not a Windows reboot, and Windows 98 only receives code that has
already run on the card. The same api.h structures pass between `nv50tool`
and the in-process core, so the Linux tests exercise the real ABI.

**Toolchains per directory.**

| Directory | Compiler | Runs in | Depends on |
| --- | --- | --- | --- |
| `core/` | GCC (Linux library, tests) and Open Watcom `wcc386` (VxD) | Linux ring 3, Win98 ring 0 | `core/os/` only |
| `pushbuf/` | GCC, Open Watcom `wcc` (16-bit) and `wcc386`, MinGW | every client | `core/include`, `core/hw` |
| `vxd/` | Open Watcom `wcc386`, `wlink` | Win98 ring 0 | `core/` |
| `drv16/` | Open Watcom `wcc` 16-bit, `wasm`, `wrc` | Win98 GDI (16-bit protected mode) | `pushbuf/`, `core/include`, `hal32/nv50dd.h` |
| `hal32/` | MinGW i686 | Win98, in the shared arena | `pushbuf/`, `shader/`, `core/include`, `core/settings.c`, `core/msaa.c` |
| `shader/` | GCC (tests, interpreter, simulator), MinGW (into the HAL and the ICD) | Linux and Win98 | nothing |
| `tab32/` | MinGW i686, `windres` | Win98, in desk.cpl's process | `core/include`, `core/msaa.c` |
| `gl/` | GCC (tests, `gl-gpu`), MinGW (into nv50gl.dll) | Linux, Win98 in the game's process | `pushbuf/`, `shader/`, `core/include` |
| `tools/linux/` | GCC | Linux host | `core/`, `pushbuf/`, `shader/` |
| `tools/win98/` | MinGW (Win32 tools), Open Watcom (the Win16 tests) | Win98 | `core/include` |
| `tools/dos/` | DOS tools (VBE and timing probes) | DOS boxes, plain DOS | nothing |

`core/` and `shader/` compile with both GCC and Open Watcom, in the C99
subset `docs/toolchain.md` documents (rule 2, `make watcom-check`). SSE2
intrinsics appear only in HAL-specific headers (`hal32/d3d/idx.h`,
`vtx.h`, `zconv.h`). The VxD and nv50.drv stay x87/integer.

## 2. The GPU core (nv50core.vxd)

The core is the part that owns the card: it brings the card up, hands
out memory and channels to the clients that draw, and serves fences,
interrupts, the display, the fan, the settings and the log.

One `struct nv50_core` (`core/include/nv50core/core.h`) holds the whole
device: BAR mappings, the VRAM heap, instance memory, the shared GPU VM,
the BAR VMs, 32 channel slots, the BO list, the display state and the fan.
The core's design is `core/design.md`: 2.1 to 2.6 below summarise it and
name its sections. The VxD's own side (loading and lifetime, the request
path, interrupts, timers, processes and reclaim, the settings and
registry switches, the log, the fan, the mini-VDD, write-combining) is
`vxd/design.md`: 2.7 to 2.10 summarise its services and point there.

### 2.1 Bring-up order

At load the VxD opens the device (`nv50_core_open`) and starts the fan.
The engines are initialised on the first request that needs them, by
`nv50_core_init` (`core/bar.c`) in nouveau's order: the card check, the
PMC reset, interrupts, the VRAM heap, instance memory, FB, the GPU VM,
the BAR VMs, PFIFO, PGRAPH. The steps, their functions and nouveau's:
`core/design.md` sections 1 and 2.

### 2.2 Memory

BAR0 is MMIO, BAR1 the CPU window onto VRAM, BAR3 the instance-memory
window with the VBE alias in its upper half. VRAM holds, from the
bottom, what the VBIOS owns (rule 6), the scanout window that BAR1 maps
by identity, the untyped first-fit heap of the buffer objects, instance
memory and the VBIOS's tail. Windows sees at most 256 MiB. One 40-bit
GPU VM is shared by every channel, with 4 KiB and 64 KiB pages,
compression tags and pinned system memory, and ring 3 gets linear
addresses in api.h's `*_lin` fields. The layout, the rules and the
figures: `core/design.md` section 3.

### 2.3 Buffer objects

`nv50_bo_alloc` (`core/bo.c`) allocates from the heap or pinned memory,
maps the buffer into the GPU VM and, on request, into the BAR1 VM, and
returns a handle that is never reused. A free can wait for a fence:
`core/design.md` section 4.

### 2.4 Channels

Channels run in indirect-buffer mode. Each has its pushbuffer, IB ring
and fence page, the M2MF, 2D and 3D objects on fixed handles and
subchannels, and a control page in BAR0 that the client writes itself:
no ioctl per submission. A running system has the GDI channel
(nv50.drv) and one DirectDraw channel for all processes, with Direct3D
on it. An OpenGL process owns a channel of its own. A `DMA_PUSHER` error
kills only the offending channel. The objects, the channel table and
the teardown with its bounded wait: `core/design.md` sections 5 and 6.

### 2.5 Fences

Two fences count from one sequence per channel: `pb_ref`, the FIFO's
reference counter, with which nv50.drv and nv50hal.dll end every kick,
and `pb_fence`, the 3D class's query write into the fence page, which
the tools and `FENCE_WAIT` use. Hangs are loud (rule 7): a wait that
times out dumps PMC, PFIFO, the channel, PGRAPH and PFB before anything
else. Both fences, the dump and the clients' side of the rule:
`core/design.md` section 7.

### 2.6 Interrupts

Legacy INTx through VPICD as a shared IRQ. `nv50_intr` runs the
handlers in nouveau's order, every source is cleared, and one recursive
lock serialises the handler and the core's entry points:
`core/design.md` section 8.

### 2.7 Process ownership and reclaim

Win98 games crash, and a crashed process gets no cleanup from DirectDraw
or OpenGL. The VxD records the Win32 processes VMM announces
(`vxd/process.c`). A client hands a buffer object to its process with
`BO_OWN` and a channel with `CHAN_OWN` (nv50gl.dll's channel only, not
the GDI or the DirectDraw channel, nor nv50.drv's and the HAL's shared
buffers). When the process is destroyed its channels go first, then its
buffers, each once the GPU is idle on it and the display does not show
it (`core/owner.c`). The rules, the timing and the verification:
`vxd/design.md` section 5. The HAL's own part, a process killed inside
an entry point with the HAL lock held, is `hal32/design.md` section 3
(section 5 here).

### 2.8 Settings

The user settings are `struct nv50_settings` (api.h), modelled in
`core/settings.c`. The VxD is the only writer: it reads them from
`HKLM\Software\W98NV50\nv50` at load, and `SETTINGS_SET` (the tab,
`nvset`) stores, clamps and writes them back. nv50.drv reads the display
policy, nv50hal.dll and nv50gl.dll read vsync, the frame limit,
anisotropy and FSAA, the VxD itself the fan fields. The value names, who
reads what and when, the engineering switches in the same key and the
`MODES` refresh lists: `vxd/design.md` sections 6 and 7, nv50.drv's
`SYSTEM.INI` switches: `drv16/design.md` section 5, the HAL's switches:
`hal32/README.md` "Registry switches".

### 2.9 Fan and clocks

**Fan** (`core/therm.c`, nouveau's `therm/nv50.c` and `g84.c`). The VBIOS
leaves the fan at a fixed duty that nothing under Win98 would change. The
core drives it from a 500 ms tick in one of three modes (the VBIOS's
curve, a fixed floor under it, hands off). `THERM_GET`/`THERM_SET` serve
the tab's live readout. The modes and their safety rules:
`vxd/design.md` section 9, the card's tables and measured temperatures:
`docs/hw/card.md` "Thermal and fan".

**Clocks** (`core/clk.c`, nouveau's `clk/nv50.c` read paths). The card
runs at the clocks the VBIOS set at power-on. The driver does not
reprogram the clock PLLs (`docs/history.md` "Decision log" 2026-11-09).
`CLOCKS_GET` decodes core, shader, memory, vdec, host and dom6 from the
PLL registers for the log and the profile. The values and why nouveau
cannot reclock this card from its init tables either: `docs/hw/card.md`
"Clocks" and "Tables (DCB, I2C, display scripts, PLL limits)".

### 2.10 The log ring

The VxD keeps a 4 MiB ring of text in locked memory (`core/logring.c`,
`vxd/log.c`) for its own `os_log` lines and those the clients send with
`LOG_WRITE`. `LOG_READ` hands it to `tools/win98/nvlog`. The ring's
rules and the `LogTo` targets: `vxd/design.md` section 8. Section 12
here has where each part logs.

## 3. The ioctl API

`core/include/nv50core/api.h` is the ABI between the VxD and every
client, and it is the documentation of each call's arguments. Win32
clients open `\\.\NV50CORE` and call DeviceIoControl with the code and
the api.h structs. nv50.drv (16-bit) far-calls the VxD's protected-mode
API entry (INT 2Fh AX=1684h BX=4E35h) with the code in EAX and 16:16
pointers to the structs in ECX/EDX (`drv16/nvvxd.c`), and gets 0 or a
Win32 error code in EAX. Core statuses map to Win32 errors
(`vxd/ioctl.c win32_error`).

**Version and the bump rule.** `NV50CORE_API_VERSION` is **9**. Every
client calls `GET_INFO` first and refuses to run on a mismatch. An
incompatible change (a layout change, a changed meaning) bumps the
version (rule 3). New calls are appended, a code is not given out twice,
and an addition that changes no layout (a new call, a new flag bit an
old VxD ignores safely) does not bump: an older VxD answers
`ERROR_NOT_SUPPORTED`, and the clients fall back. Structures hold only
u32/u64 fields, naturally aligned with explicit padding, so the layout
is the same under Open Watcom 16-bit (`-zp2`), `wcc386`, MinGW and
x86-64 GCC. `tools/gen/abi_layout.py` (`make watcom-check`) compares all
four.

| Code | Call | What it does |
| --- | --- | --- |
| 0x0001 | `GET_INFO` | API version, chipset, VRAM size and usable size, BAR1 size and linear address, GPU VA range, framebuffer offset/geometry and its GPU address (`fb_gpu`, the scanout window), native display state, ports and heads, cursor page |
| 0x0010 | `BO_ALLOC` | a buffer object: size, alignment, domain, layout/tile mode, PTE kind, flags. Returns handle, GPU address, CPU address, VRAM offset |
| 0x0011 | `BO_FREE` | free a BO, optionally after a channel's fence-page sequence |
| 0x0012 | `BO_OWN` | hand an unowned BO to the calling Win32 process, freed if it dies (API 9, no bump) |
| 0x0013 | `BO_STATS` | BO counts and KiB: all, owned, waiting, reclaimed, live processes, channels. Reaps first |
| 0x0020 | `CHAN_CREATE` | an IB-mode channel with M2MF/2D/3D bound. Returns its pushbuffer, IB ring, control page and fence page |
| 0x0021 | `CHAN_DESTROY` | drain and destroy a channel, or hand it to the reclaim when its work is not done in 200 ms (not one of a destroyed process: the reclaim's) |
| 0x0022 | `CHAN_OWN` | hand an unowned channel (not GDI's or DirectDraw's) to the calling Win32 process, destroyed once idle if it dies (API 9, no bump) |
| 0x0030 | `FENCE_WAIT` | wait for a sequence on the channel's fence page (at most 10 s). Hang dump on timeout |
| 0x0031 | `SUBMIT` | debug path: validate IB entries, then write IB_PUT |
| 0x0040 | `MODE_LIST` | the native mode table with per-mode verdicts and refresh masks for the primary screen. Probes the ports on first use. `NV50_ERR_UNSUPP` without a native path |
| 0x0041 | `MODE_SET` | set a native mode with the display policy (primary, secondary, per-port scaling, refresh). Reports both heads |
| 0x0042 | `SCANOUT_BASE` | move the displayed picture's start (flips). VBE: VGA CRTC start, native: `HEAD_SET_OFFSET` + UPDATE on every head up |
| 0x0043 | `SCANOUT_STATUS` | raster line, frame geometry, take line, frame time, picture rows (GetScanLine under scaling) |
| 0x0044 | `PALETTE_SET` | 8 bpp palette: the DAC mirror (VBE) or the head's LUT (native) |
| 0x0045 | `MODE_RELEASE` | park the native display for the VBIOS (DOS box, Disable) with a policy: LEAVE, FINI or FULL |
| 0x0046 | `CURSOR_SET` | convert USER's CURSORSHAPE into the hardware cursor (native only). Answers HW, OFF or SOFT |
| 0x0047 | `CURSOR_MOVE` | position the hardware cursor (clients at interrupt time write the user page instead) |
| 0x0048 | `DISP_PORTS` | what is on each port (screen type, EDID name, preferred timing, current timing, scaling) and which head drives it |
| 0x0049 | `DISP_IDENTIFY` | show each port's number on its screen, or the desktop again |
| 0x004A | `GAMMA_SET` | the display's gamma ramp (768 16-bit words) into the heads' LUT (native, VBE takes the identity only) |
| 0x004B | `GAMMA_GET` | the ramp as set and the heads it is shown on |
| 0x004C | `GAMMA_LUT` | read back the armed LUT methods and the LUT table (tests) |
| 0x004D | `SCREEN_GET` | the desktop as nv50.drv reported it (size, depth, pitch, VRAM offset, `fb_gpu`), whether the display is Windows' now, whether a native mode is up, a generation (API 9, no bump) |
| 0x004E | `SCREEN_SET` | nv50.drv's report: not Windows' before every mode set, at SwitchToBgnd and Disable. Windows' with the mode after every set (API 9, no bump) |
| 0x004F | `DISP_RESCAN` | look at the ports again (not the primary's): changed, stale, the screens now |
| 0x0050 | `SETTINGS_GET` | the VxD's copy of the settings |
| 0x0051 | `SETTINGS_SET` | replace them (clamped, stored in the registry) |
| 0x0052 | `THERM_GET` | temperature, duty, target, mode, the VBIOS's range and curve |
| 0x0053 | `THERM_SET` | a fan mode now, not stored |
| 0x0054 | `CLOCKS_GET` | the clocks as the PLLs are set, and the raw registers (read only) |
| 0x0060 | `LOG_WRITE` | lines into the VxD's log ring. Answers where the caller should log |
| 0x0061 | `LOG_READ` | the ring's text from a position (DeviceIoControl only) |
| 0x00F0 | `REG_PEEK` | read a BAR0 register (served read-only in every build) |
| 0x00F1 | `REG_POKE` | write a BAR0 register: reserved, not served by the VxD (`nv50tool poke` does it in-process) |

## 4. The 16-bit display driver (nv50.drv)

nv50.drv is a DIB-engine minidriver: Windows' DIB engine draws everything
in software into the framebuffer, and the driver takes over what is worth
taking. It is forked from vmdisp9x (itself from Michal Necasek's boxv9x).
`drv16/FORKED.md` lists the forked files and what changed, and the 16-bit
DDK structures are written fresh in `drv16/ddi16/`. `drv16/README.md`
has the file table, `drv16/design.md` is the reference (its section
numbers below). This section is what the driver does and whom it talks
to.

- **The VxD** (design section 2). DriverInit finds nv50core.vxd's
  protected-mode API, checks `GET_INFO`'s API version and gets the BAR1
  mapping, over which GDI's framebuffer selector lies. No call into the
  VxD runs at interrupt time.
- **The GDI channel** (section 3). The driver owns one channel and writes
  its pushbuffer itself, with `pushbuf/pb.c` compiled 16-bit through far
  pointers and single 32-bit loads and stores (the code also runs at
  mouse-interrupt time). BitBlt with the screen as source or no source
  (fills, pattern fills, copies) and SaveScreenBitmap run on the 2D
  engine, pixel for pixel as the DIB engine draws them. Text, small
  fills, memory-to-screen blits and stretches stay in the DIB engine,
  which writes through the write-combined BAR1. GPU work is
  asynchronous: something waits for it only before the CPU touches the
  screen (`deBeginAccess`, the software cursor, mode sets, screen
  switches, Disable), with the loud wait of section 2.5.
- **Modes** (sections 4 to 6). On the native path the mode list and every
  mode set come from the VxD's display engine (`MODE_LIST`, `MODE_SET`
  with the settings' display policy, the framebuffer at VRAM 1 MiB). If
  the VxD has no native path, refuses or fails, the driver sets VBE
  modes itself through INT 10h (the VxD has no INT 10h). After a give-up
  that leaves the engine alive, a DOS box's return or a settings change
  tries the native path again, twice a session at most. `ValidateMode`
  accepts what the primary screen can take. `NativeDisplay=0` in
  `SYSTEM.INI` forces the VBE path.
- **Palettes** (section 7): one `PALETTE_SET` per `SetRAMDAC` instead of
  768 trapped port writes.
- **DOS boxes and Disable** (section 8). Before the VBIOS gets the
  display (a full-screen DOS box, text mode at exit) the native display
  is parked with `MODE_RELEASE`. The way back sets the desktop mode
  again, which re-initialises the display engine. The VxD's mini-VDD
  releases the engine first, before the VBIOS's mode set, and serves the
  DOS program's flips and retrace waits (`vxd/design.md` section 11,
  the engine's side, the fold of a second screen onto head 0 and the
  recovery when a re-take fails: `core/disp/design.md` sections 12, 13
  and 16). Around all of it nv50.drv reports to the VxD whether the
  screen is Windows' (`SCREEN_SET`), which nv50gl.dll's swap asks
  (`SCREEN_GET`) before it writes the desktop.
- **The hardware cursor** (section 9, native modes): `SetCursor` hands
  USER's shape to `CURSOR_SET`. `MoveCursor`, at mouse-interrupt time,
  writes the cursor channel's user page directly. The VBE path keeps the
  DIB engine's software cursor.
- **Gamma** (section 10). On the native path GDI's
  `SetDeviceGammaRamp`/`GetDeviceGammaRamp` reach `DDIGammaRamp` and
  from there `GAMMA_SET`/`GAMMA_GET`. DirectDraw's and Direct3D 8's
  gamma calls end in the same DDI on Win9x.
- **The settings escape** (section 11). `ExtEscape(NV50_ESC_SETTINGS)`
  makes nv50.drv read the settings again and set the mode again when the
  display policy or the screens changed. The tab and `nvset` send it.
- **The DirectDraw hand-off** (section 12, `docs/ddi/runtime.md` section 2 for the
  runtime's side). DirectDraw asks the display driver through
  `Control(DCICOMMAND)` for the 32-bit HAL's name. nv50.drv answers
  `NV50HAL.DLL` and a 16 KiB block in the shared arena (`hal32/nv50dd.h`)
  that both halves keep using: the framebuffer's place, the
  Windows-facing VRAM total, the GDI channel's control page and last
  fence (so the HAL can wait for GDI), the DirectDraw channel's state
  (it outlives the DLL), and nv50.drv's count of its drawing onto the
  screen while a flip chain exists.

## 5. The DirectDraw HAL (nv50hal.dll)

`hal32/` builds one 32-bit DLL for DirectDraw and Direct3D. This section
is the overview. `hal32/design.md` is the reference (its sections are
numbered and stable, and named below) and `hal32/README.md` has the
files, the build, the tests and the registry switches.

- **One image for every process** (section 1). The DLL is linked into
  the Win9x shared arena with every section shared: DirectDraw keeps one
  driver object with the HAL's callback addresses for all processes, so
  the HAL's data (surface records, contexts, handle tables, the program
  cache) is global. Hence no C runtime, imports only from DLLs in the
  shared arena, one VxD handle per process, and nothing in a callback
  that takes the Win16 lock.
- **The HAL lock** (section 3): every callback runs between `hal_enter`
  and `hal_leave`, one recursive lock across processes. A dead owner's
  lock is taken over and `hal_recover` drops unkicked words and emits
  the 2D and 3D state again.
- **Crash protection** (section 4): every callback is a `HAL_ENTRY`
  inside a structured-exception frame. A fault is logged, the entry
  answers an error, the lock is given back and the application goes on.
- **Surfaces** (section 5): a VRAM buffer object per off-screen surface
  (`BO_ALLOC`, pitch-linear, CPU-mapped through BAR1, handed to the
  process with `BO_OWN`). The primary is GDI's screen. Flip chains live
  in the scanout window. What the CPU, GDI, the emulation and the
  display read stays pitch-linear. What the 3D engine renders into or
  samples is block-linear (section 6 below). Two VRAM budgets: the
  application's surfaces against the Windows-facing total (section
  2.2), and the HAL's GPU-only copies against the rest of the heap.
- **Blt** on NV50_2D (section 6): fills, copies, stretches, source
  colour keys. Everything else goes to DirectDraw's emulation. A blit
  that touches the primary is ordered against the GDI channel on both
  sides. Blits between off-screen surfaces stay asynchronous.
- **Flips, vsync and the frame limit** (section 7): `Flip` writes the
  new start with `SCANOUT_BASE`, taken only at the display's take point,
  so a flip does not tear. Each Flip gets a rule from
  `core/settings.c nv50_flip_rule` (the `vsync` setting, `fps_max`, the
  application's interval). Section 7 here follows a frame through it.
- **Palettes and gamma** (sections 8 and 9): no palette callbacks (see
  nv50.drv, section 4). Gamma ramps reach `GAMMA_SET`.
- **Process reclaim**: section 2.7 here. **Overlays** are not offered.

## 6. The Direct3D HAL

Direct3D lives in `hal32/d3d/` of the same DLL (files:
`hal32/README.md`). The 9x runtimes reach it through `DDHALINFO`,
`GetDriverInfo` and `GetDriverInfo2` (`docs/ddi/runtime.md` section 3). The
texture layout and the TIC and TSC words are not the HAL's own:
`pushbuf/g3d_tex.c` builds them from API-neutral descriptions for the
HAL and the OpenGL driver (section 11). This section is an overview.
`hal32/design.md` sections 10-25 are the reference.

- **The DP2 token loop** (`dp2.c`, section 16). `DrawPrimitives2` walks
  every token. State tokens only update the context's shadow state and
  its dirty groups. `CLEAR`, `TEXBLT`, `BUFFERBLT` and the draw tokens
  act.
- **The draw path** (`draw.c`, section 16), per draw: bind the
  framebuffer (the render target's shadow and the Z buffer or its
  companion). Bring the textures' block-linear copies up to date. Pick
  the programs (fixed-function keys or the application's shader, through
  the program cache, section 8 here). Upload only the constant words that
  changed. Emit the render states that are 3D-class state and the
  viewport. Copy the vertices the draw uses into the vertex ring. Draw.
  The pushbuffer is kicked at the end of the DrawPrimitives2 call or
  when the ring wraps (section 7).
- **Vertex streams and the vertex ring** (section 17). The runtimes keep
  vertex and index buffers in their own system memory and do not tell
  the HAL of their locks, so each call's vertices are copied once into a
  fenced VRAM ring. Indices are pushed inline, rebased to the copied
  range. There is no GPU index fetch.
- **Textures** (`texture.c`, section 18): one block-linear copy of each
  texture's chain in Mesa's miptree layout, a TIC entry per texture,
  sampler states through a TSC cache.
- **Render targets and Z** (sections 13 and 14). The 3D engine draws
  into a block-linear shadow of each render target. Whichever side was
  written last is newer and the 2D engine copies on the DirectDraw
  channel in order with the 3D work. Every Z buffer is block-linear
  Z32_FLOAT, whatever depth the application asked for (`docs/history.md`
  "Decision log" 2026-11-10).
- **FSAA** (`shadow.c`, `core/msaa.h`, section 15): a multisampled
  shadow, asked for by a DX8 multisample type or forced on the flip
  chains by the `fsaa` setting, resolved by the 2D engine.
- **State blocks** (section 21) are the driver's job on the DX8 runtime:
  recorded raw and replayed through the normal token path.
- **Legacy DX5/DX6, dither, colour keying, fog, points, ZBIAS**
  (sections 23 and 24) run in the generated programs or as 3D-class
  state, only when an application asks for them.
- **Caps** (rule 1, `hal32/d3d/init.c`, section 25): each cap is backed
  by a passing `d3dtest`, `d3d8test` or `shader/tests` case. The list
  with the test behind each cap is there.
- **The DX9.0c runtime and a DX8-level device** (section 20). The HAL is
  a DDI 8 driver. What the 9.0c runtime does with it is
  `docs/ddi/runtime.md` section 8.

## 7. How a frame flows

Here is one frame of a game, from its draw calls to the picture on the
screen, with the points where the CPU waits for the GPU. A Direct3D 8
game in full screen, vsync on, single-sample:

1. **Recording.** The game's draw calls and state changes go into the
   runtime's command buffer. The runtime hands it to the HAL as one
   `DrawPrimitives2` call when the buffer fills or at `Present`.
   `hal_enter` first runs `flip_poll` (a start that waits for a take
   point is written) and refreshes the settings if 250 ms passed.
2. **The token walk** (`dp2.c`). State tokens update the context's
   shadow state. Each draw token runs the draw path of section 6: the
   render target's shadow is bound, textures and programs are made
   current, and methods are written into the DirectDraw channel's
   pushbuffer, which lives in VRAM and is written through the
   write-combined BAR1. The vertices are copied into the vertex ring.
   *Sync point:* reusing a ring segment waits for the fence of its last
   use. Writing a TIC/TSC entry or resetting the program cache may wait
   for the channel.
3. **Submission.** At the end of the call (or when the ring wraps) the
   HAL appends `REF_CNT` with the next sequence (`pb_ref`), closes the
   segment into an IB entry and writes IB_PUT into the channel's control
   page in BAR0 (`pb_kick`). No ioctl, no ring-0 transition.
4. **PFIFO.** The pusher reads the new IB entry, fetches the pushbuffer
   segment through the channel's VM and hands the methods to PGRAPH by
   subchannel (M2MF, 2D, 3D) in order.
5. **PGRAPH** executes the methods with the channel's context: the 3D
   engine runs the vertex and fragment programs from the code segments
   and draws into the block-linear shadow. When the engine has gone idle
   the puller sets the reference counter: the CPU sees the sequence at
   control page +0x48.
6. **Present → Flip.** The runtime calls `Flip`. The HAL computes the rule
   (`nv50_flip_rule`). If the last start has not been taken yet, Flip
   answers `DDERR_WASSTILLDRAWING` and the runtime retries. Otherwise the
   back buffer's shadow is copied into its linear surface by the 2D
   engine on the same channel (a resolve at FSAA levels), submitted with
   its own REF.
7. **Writing the start.** *Sync point:* the HAL waits for the target's
   last fence (REF), then calls `SCANOUT_BASE` (DeviceIoControl into the
   VxD). VBE path: the core writes the VGA CRTC start through the display
   engine's mirror. Native path: the core pushes `HEAD_SET_OFFSET` for
   each head up and an UPDATE into the EVO core channel. The display arms
   it for the next vertical blank.
8. **The display** switches to the new start when its raster reaches the
   take point. The HAL counts take points from `SCANOUT_STATUS` (the next
   Flip, `GetFlipStatus`, and every Lock or Blt on the buffer that left
   the screen wait for it).

With vsync off the same steps run under the latest-wins rule: Flip is not
held, a Direct3D frame whose GPU work is not done waits in `flip_queued`
and is written by the first HAL entry that finds it done, and each Flip
waits for the GPU work of the Flip two before it (`FLIP_LEAD`). With FSAA
forced, step 6's copy is the resolve. A windowed application's "flip" is
a Blt from its back buffer onto the primary, which first waits for the
GDI channel.

**GDI alongside.** GDI's drawing reaches nv50.drv, which writes its own
pushbuffer on the GDI channel and kicks it the same way. The DIB
engine's `deBeginAccess` waits for it before the CPU touches the screen.
The HAL waits for the GDI channel's last fence (mirrored into the shared
block at every GDI kick) before it touches the primary. The two channels
do not wait for each other in the GPU.

## 8. The shader compiler

`shader/` turns D3D shader bytecode and fixed-function state into NV50
machine code plus the 3D-class state the HAL programs. It builds with GCC
for the Linux tests and with MinGW into nv50hal.dll and nv50gl.dll
(without the IR printer, the interpreter and the simulator).
`shader/include/shader.h` is its only public interface. `shader/README.md`
is the overview of its parts, builds and tests.

```
 D3D tokens --sh_parse_tokens (d3dsm.c)--> vec4 IR --+--> NV50 backend --> sh_program
 FF key ---- sh_build_ffvs/ffps ---------> vec4 IR --+    (lower, opt,     (code + sh_nv50_info)
 internal -- sh_build_internal ----------> vec4 IR --+     ra, emit, link)
                                                     +--> CPU interpreter (tests only)
```

- **Front ends** (`shader/frontend/`, its `README.md` and `design.md`).
  The D3D token front end translates `vs_1_0`/`vs_1_1` and `ps_1_0` to
  `ps_1_4` (sm2 and sm3 decode but are refused) and makes everything a
  D3D shader means explicit. The fixed-function generators build a
  vertex and a pixel program from keys (canonical bytes, hashed for the
  cache, constant-only state stays out of the keys, alpha test, cull,
  blend and depth stay hardware state). The OpenGL driver sets a few
  OpenGL-only key fields. Epilogues append D3D's fixed-function stages
  (fog, user clip planes, the point size clamp, the 16-bpp dither)
  behind an application's shader.
- **The IR** (`shader/ir/`, contract `shader/ir/design.md`): a linear
  list of vec4 instructions with explicit modifiers and an I/O slot
  table linked by semantic. The backend does not see D3D tokens or
  versions.
- **The backend** (`shader/backend/nv50/`, its `README.md` for the
  stages, `design.md` for the contract): lowering to a scalar LIR,
  optimisation, register allocation, emission, linkage
  (`sh_nv50_info`, the constant upload contract). Two constant spaces
  per stage: the application's (or the fixed-function) constants and
  the aux constants.
- **Hardware rules the backend obeys**, each measured on the card (when
  a texture fetch's results arrive and the register-group rule,
  `MUL_ZERO_WINS`, cube map coordinates and filtering, the exit flag,
  saturate, constant reads beyond the bound size, flat shading):
  `docs/hw/3d.md` and `shader/backend/nv50/design.md` sections 4-6.
- **The CPU interpreter** (`shader/interp/`, Linux only) is the
  executable definition of the IR and the test oracle. **the ISA
  simulator** (`shader/backend/nv50/sim/`) decodes the emitted code
  independently of the backend's encoder and computes bit-exactly.
  Every difference between the two is a documented row of
  `shader/backend/nv50/design.md` section 5. The same fixtures then run on the card
  (`shader/tests/gpu`, `make hw-test`).
- **The program cache in VRAM** belongs to the client: the HAL's is
  `hal32/design.md` section 22 (compiled programs keyed by stage and
  key bytes, the code in one segment per stage of the 3D context's code
  buffer, reset as a whole when full). gl/'s is `gl/design.md`.

## 9. The display engine

The display engine drives the screens: modes, scaling, the second
screen, the cursor, gamma and flips. Native modesetting is a port of
nouveau's NV50 display code (`nvkm/engine/disp/nv50.c` with the G84
class, and the dispnv50 side: `core507d`, `head507d`, `sor507d`,
`dac507d`). It was developed on Linux with `nv50tool disp-*` and runs in
the VxD behind the api.h display calls. `core/disp/README.md` has the
file table and the tests, `core/disp/design.md` is the reference (its
section numbers below), `core/bios/README.md` the VBIOS tables and the
init-script interpreter the engine runs, `docs/display-policy.md` the
policy, `docs/hw/display.md` what the hardware showed.

- **Ports and screens** (sections 6-8 and 14). The card's two DVI-I
  connectors are port 1 and port 2, each with an analog (DAC) and a
  digital (TMDS, SOR) entry. The probe (the first `MODE_LIST` or
  `DISP_PORTS`) only reads. The VBIOS's picture stays. A digital screen
  runs at its EDID's preferred timing with the desktop scaled in, an
  analog screen at the desktop mode's own timing. A second screen is
  head 1 on the same framebuffer. `DISP_RESCAN` looks again at every
  port but the primary's.
- **Mode set** (sections 3, 4, 8). A fixed mode table. The first
  `MODE_SET` (and the first after a release) initialises the engine,
  taking it over from the VBIOS. The framebuffer starts at VRAM 1 MiB
  inside the scanout window (section 2.2). The engine stays up across
  mode changes.
- **Recovery** (sections 15 and 16). Every wait has a timeout and logs
  the PDISPLAY state first. A failed set goes through the recovery
  ladder (with the safe set, head 0 alone without the cursor channels,
  as its last rung) and then gives the display up in a defined state. The native
  path is then FAILED and nv50.drv's VBE fallback runs. After give-up B
  (the engine alive) a later mode set runs the ladder again, twice a
  session at most. Give-ups A and C are final for the session.
- **Cursor, gamma, flips** (sections 9-11): the hardware cursor composed
  as GDI's AND/XOR model, the double-buffered LUT (a ramp kept across
  mode sets while its program holds video memory, the identity back
  otherwise and at every release), `SCANOUT_BASE` taken at the vertical
  blank.
- **Release** (sections 12 and 13). Before the VBIOS gets the display
  back (a full-screen DOS box, Disable) `MODE_RELEASE` parks the engine
  under a policy (LEAVE by default). The DOS-box side is section 4 here
  and `vxd/design.md` section 11.
- **The VBE fallback** (`core/mode_vbe.c`). Without a native path the
  display stays the VBIOS's: nv50.drv sets VBE modes itself, and
  `SCANOUT_BASE`, `SCANOUT_STATUS` and `PALETTE_SET` work through the
  display engine's mirrors of the VGA CRTC and DAC (`docs/hw/display.md`).
  The cursor is the DIB engine's, gamma is the identity only, and
  `MODE_LIST`/`MODE_SET` answer `NV50_ERR_UNSUPP`.

## 10. The driver tab (nv50cpl.dll)

`tab32/nv50cpl.c` is an in-process COM server that desk.cpl loads for
this adapter only (the INF registers it under the display class key). It
adds its page only when the VxD answers `GET_INFO` with the API version
it was built for. The page "GeForce" has four groups: Display (applied
by `SETTINGS_SET` and then `ExtEscape(NV50_ESC_SETTINGS)`, so nv50.drv
sets the mode again), Direct3D and DirectDraw, Fan and About.
`tools/win98/nvset` sets the same values from the command line. The DLL
is an ordinary per-process DLL. The controls, the rules for greyed
controls, the registration and the build are in `tab32/README.md`. The
settings themselves in `vxd/design.md` "Settings and the registry".

## 11. The OpenGL driver (gl/)

`nv50gl.dll` is the fifth binary: an installable client driver that
Windows 98's own `OPENGL32.DLL` loads into a game's process. Its GL
implementation is `gl/`. Its Windows shell is `gl32/`. The detailed
account (the pieces of gl/, textures, units, arrays, clip planes, fog,
combine, lighting, coordinate generation, cube maps, forced FSAA, the
shell's exports, the swap, the log) is `gl/design.md`. What OPENGL32.DLL
really does is `docs/ddi/runtime.md` 15a. In summary:

- **A narrow interface.** `gl/gl_drv.h` is everything a shell asks of
  gl/ (the process's GL, contexts, drawables, make current, the
  336-entry dispatch table in `GLDISPATCHTABLE` order, extension
  functions by name, the copy out of a back buffer, "the channel is
  lost"). `gl/gl_os.h` is everything gl/ asks of its host (memory, a log
  line, buffer objects, the channel and its fences, time, the driver's
  forced anisotropy and FSAA, the VRAM free). gl/ has no OS header and no
  C runtime beyond memcpy/memset/memcmp. GCC builds it for the tests and
  the card runner, MinGW for the DLL.
- **Its own channel.** One channel per process (`NV50_CLIENT_GL`, owned
  with `CHAN_OWN`, section 2.7), its own PGRAPH context, nothing shared
  at run time with nv50hal.dll. Source is shared at build time:
  `pushbuf/` (pb, g3d, g3d_tex for the texture layout and the TIC/TSC
  entries) and the shader compiler's fixed-function generators. Every
  draw runs a generated program pair: `gl/ffmap.c` turns GL state into
  the generators' `struct ff_d3d_state` and the GL matrices into their
  constants.
- **GL's conventions on the hardware** (`gl/hwstate.c`, `docs/hw/3d.md`
  "OpenGL's conventions"): buffers stored top-down with the viewport
  flipping y, clip z in [-w, w], the front face not flipped, flat shading
  from the last vertex, GL's numbers for comparisons, blend factors and
  stencil operations passed through.
- **The entry points** come from `gl/gen/gl_entries.[ch]`, generated by
  `tools/gen/gldispatch.py` from `gl/gen/gl11.in`, `gl_impl.in` and
  `glext.in`: every GL 1.1 entry and every core entry of 1.2 to 1.4 is
  implemented or a generated conversion, each in the file of its family (an entry not built would
  log its name once). Extension entries are handed out only while
  `gl/caps.c` reports their extension (rule 1).
- **The shell** (`gl32/`): nv50.drv answers `OPENGL_GETINFO` with
  `NV50GL`, the eighteen `Drv*` exports, twelve pixel formats on a 16- or
  32-bpp desktop (three plain ones and their twins with 2, 4 and 8
  samples). The swap, always a 2D-engine copy on the GL channel into
  the window's visible region under the flip rule of section 7, dropped
  while the display is not Windows' (`SCREEN_GET`). `gl_os` over the VxD.
  A fault frame around each export.
- **Tests**: `gl/tests` (host, `make test`, a fake channel),
  `tools/linux/gl-gpu` (the card, `make hw-test`), `gltest` in the guest
  through `OPENGL32.DLL`, all running the scenes of `gl/tests/scenes*.c`.
  `tools/linux/gl-ref` runs the same scenes on the host's Mesa as a check
  of their models.

## 12. Logging and diagnostics

Every part logs, and where its lines end up depends on the part and on
the `LogTo` setting:

| Source | Where its lines go |
| --- | --- |
| core and VxD (`os_log`, levels E/W/I/D) | always the VxD's log ring. Also COM1 under QEMU or when `LogTo` asks. Linux: stderr |
| nv50.drv (`dbg_printf`, debug build) | port 0xE9 (QEMU's debugcon) or `LOG_WRITE` into the ring, as the VxD answers |
| nv50hal.dll (`hal_log`), nv50gl.dll | port 0xE9 or `LOG_WRITE` into the ring, as the VxD answers |
| nv50cpl.dll | port 0xE9 |

**`LogTo`** (read by the VxD at load) decides between them: automatic
means port 0xE9 and COM1 under QEMU, the ring on a real PC
(`vxd/design.md` section 8). `tools/win98/nvlog` writes the ring to
`C:\NVLOG.TXT` (`tools/win98/README.md`). The kit's `logcom1.reg` and
`logauto.reg` set `LogTo` (`install/README.md`).

**Hang dumps.** Section 2.5. PGRAPH traps, PFIFO errors and VM faults are
decoded into nouveau-style lines as they arrive (`fb: trapped write at
... on channel N ... reason ...`), with the BO behind the address. The
display engine logs its state (`nv50_disp_log_state`: the PDISPLAY
registers, the channel's PUT/GET, the error record, the method mirror)
before any wait gives up (`core/disp/design.md` section 15).

**The HAL's aids**: `PsDebug` (bisecting an application's ps 1.4
program) and `Profile` (RDTSC timing of every HAL entry point, logged
per interval and context) are DWORDs in the settings key, read at every
`ContextCreate`: `hal32/design.md` sections 28 and 29. The HAL also logs
each flip chain's rule and a summary at its end, the first sightings of
each DP2 token and state, and every refused allocation. `BO_STATS` and
the `vid_used`/`vid_gpu_used` lines show memory.

**On Linux**, `nv50tool dump`, `peek`, `disp-state` and `clocks` read
the card. `tools/linux/nouveau-dump.sh` and `mmiotrace-nouveau.sh`
produce the nouveau reference dumps.

## 13. Testing hooks

Most of the driver is tested without the card and without Windows. The
core runs unmodified against **simgpu** (`tools/simgpu/`), an independent
G92 model of BAR0/1/3, PFIFO, PGRAPH's M2MF, 2D and fence query, and the
VM with its faults, written from
envytools' documentation without reading the core (`core/os/sim_os.c`,
`core/tests/sim/`: bring-up, channels, fills, copies, faults, stress). A
**fake OS** (`core/tests/fake_os.c`) records every register access with
the nouveau line it ports, and `core/tests/traces/` holds the golden
traces of the bring-up steps. The VBIOS interpreter, EDID parser,
display sequences, settings, log ring, MSAA model and owner tracking have
unit tests in `core/tests/`. The shader compiler is tested by the **CPU
interpreter** (the oracle), the **ISA simulator** (bit-exact ALU models),
Windows-recorded results ported from Wine's d3d8/d3d9 test suites, random
IR programs and random fixed-function states, and `make shader-hw-check`
round-trips every emitted program through envydis/envyas. Header-only HAL
helpers are tested on Linux (`hal32/tests/`: the lock, the fault
handler's stage machine, state blocks, the handle index), the DDI headers' layouts
against references (`make ddi-check`), the ABI layout under four compilers
(`make watcom-check`). On the card, `make hw-test` runs `nv50tool` and the
shader fixtures through the 3D engine (`shader/tests/gpu`). In the VM, the
Win32 test programs (`ddtest`, `d3dtest`, `d3d8test`, `gdibench`,
`gammatest`) check the HAL and nv50.drv against DirectDraw's emulation,
the reference rasterizer and computed pictures. `haltest` runs the HAL
from several processes at once and injects faults into any entry point
(`haltest fault`, the HAL's `SehTest` switches) with a victim and a
bystander process. `sehtest` checks the fault frame itself in an
ordinary process. Procedures:
`docs/testing.md`.

## 14. Repository layout

Here is where everything lives in the repository. Generated files are
committed with their generator and its input. `ref/` (nouveau, Mesa,
Wine, envytools, vmdisp9x, vmhal9x clones) is gitignored except
`ref/dumps/` and is not needed to build (rule 4). `build/` and
`install/out/` are build output.

```
w98nv50/
├── README.md                           the front door, and down to its kit-end marker the kit's README.TXT
├── INSTALL.md                          the install guide (the kit's INSTALL.TXT)
├── GAMES.md                            the tested games and their results (the kit's GAMES.TXT)
├── LICENSE (MIT), Makefile (Linux build, tests, win98, deploy, baremetal)
├── RELEASE-NOTES.md                    the release notes, one section per release (the kit's RELNOTES.TXT)
├── CLAUDE.md, CONTRIBUTING.md          entry points for agents and contributors
├── docs/                               documentation (docs/README.md is the map)
│   ├── README.md                       the map of the documentation
│   ├── design.md                       the design and its decisions
│   ├── architecture.md                 this page
│   ├── roadmap.md, open-points.md      what comes next; the single list of open items
│   ├── history.md, gates.md            timeline and decision log; the passed gates
│   ├── display-policy.md               ports, screens, scaling
│   ├── build.md, toolchain.md          build targets; what is proven about Open Watcom, MinGW, Win98 binaries
│   ├── environment.md, reference-setup.md, testing.md, tools.md
│   ├── software.md                     what each game, benchmark and SDK sample does and needs
│   ├── plans/                          plans not yet executed
│   ├── history/                        the frozen archive: old design, roadmap, gate log, executed plans
│   ├── hw/                             what is known about the card: card.md, bringup.md, 3d.md, display.md,
│   │                                   ctxprog.md, registers.md; history.md (the dated hardware log)
│   └── ddi/                            what the Win9x runtime and DDI really do (hand-off, D3D handshake,
│                                       runtime behaviour, headers, settled questions)
├── core/                               the GPU core: portable C, GCC and Open Watcom
│   ├── include/nv50core/api.h          the ioctl ABI (rule 3)
│   ├── include/nv50core/core.h         the core's internal API and struct nv50_core
│   ├── include/nv50core/types.h        fixed-width types for every compiler
│   ├── include/nv50core/version.h      the release version, the one place it is kept (build.md "The version")
│   ├── os/os.h                         the OS layer
│   ├── os/win9x_vxd.c                  ... over VMM/VPICD (the VxD)
│   ├── os/linux_vfio.c                 ... over VFIO (nv50tool)
│   ├── os/sim_os.c                     ... over simgpu (tests)
│   ├── bar.c                           device open, bring-up order, BAR1/BAR3 VMs, GET_INFO
│   ├── vram.c, bo.c                    VRAM heap; buffer objects
│   ├── instmem.c, mmu.c, comptag.c     instance memory; GPU VM and PTEs; compression tags
│   ├── fifo.c, gr.c, gr_ctxprog*.c     PFIFO, channels, RAMHT, DMA objects; PGRAPH, traps; NV92 context programs (generated)
│   ├── fence.c, intr.c, owner.c        fence waits; PMC, interrupts, hang dump; process reclaim (BOs, channels)
│   ├── screen.c                        the desktop as nv50.drv reports it (SCREEN_GET/SCREEN_SET)
│   ├── therm.c, clk.c                  fan control; clock read-out
│   ├── settings.c/.h, logring.c/.h     the settings model and flip rule; the log ring
│   ├── msaa.c/.h                       the multisampling model (shared with the HAL and the tab)
│   ├── mode_vbe.c                      the api.h display calls: VBE path and dispatch to native
│   ├── bios/                           VBIOS tables, init-script interpreter, POST
│   ├── disp/                           native modesetting: EVO, heads, SOR/DAC, EDID, I2C, cursor, policy
│   ├── hw/                             register and method headers generated from envytools rnndb;
│   │   └── gen/                        gen_regs.py and the rnndb snapshot it ran on
│   └── tests/                          unit tests, fake OS, golden traces, simgpu integration tests
├── pushbuf/                            the pushbuffer writer every client shares
│   ├── pb.h, pb.c                      method headers, ring and IB management, kicks, fences
│   ├── pb_nv50.h, pb_nv50.c            channel object setup and 2D operations
│   ├── g3d.h, g3d.c                    NV84_3D sequences (HAL, OpenGL driver, the Linux shader runner)
│   ├── g3d_tex.h, g3d_tex.c            texture layout, formats, TIC and TSC entries (HAL and gl/)
│   └── nv50_classes.h                  classes, RAMHT handles, the fence query word
├── vxd/                                nv50core.vxd (Open Watcom): main.c, ioctl.c, process.c,
│                                       registry.c, log.c, vmm9x.c/.h, SOURCES.md
├── drv16/                              nv50.drv (Open Watcom 16-bit), forked from vmdisp9x (FORKED.md);
│   ├── ddi16/                          16-bit DDK structures written fresh, the DIB engine import library
│   ├── res/                            fonts, colour table, version resources
│   └── nv50.inf                        the installation INF
├── hal32/                              nv50hal.dll (MinGW): DirectDraw HAL; version.rc, the MinGW DLLs' version resource
│   ├── d3d/                            the Direct3D HAL
│   ├── ddi/                            Win9x DDI headers (dx9ddi.h and parts), SOURCES.md, layout tests
│   └── tests/                          Linux tests of the header-only helpers
├── shader/                             the shader compiler
│   ├── include/shader.h                its public interface
│   ├── ir/                             vec4 IR: build, validate, print, the compile entry points
│   ├── frontend/                       D3D token front end, fixed-function generators, keys, epilogues
│   ├── backend/nv50/                   lowering, optimisation, RA, emission, linkage; sim/ ISA simulator
│   ├── interp/                         the CPU interpreter (test oracle)
│   └── tests/                          fixtures, interpreter/simulator/FF tests; gpu/ runs them on the card
├── tab32/                              nv50cpl.dll (MinGW): the Display Properties page
├── gl32/                               nv50gl.dll (MinGW): the OpenGL ICD's Windows shell (section 11),
│                                       nv50gl.reg for a system installed before the INF had it
├── gl/                                 the OpenGL driver (GCC, MinGW; section 11): gl_drv.h, gl_os.h, the
│   ├── gen/                            GL 1.1 entry table generated from gl11.in, gl_impl.in and glext.in
│   └── tests/                          host tests (fake channel), the conformance scenes shared with gl-gpu
├── install/                            the release kit: README.md (its files),
│                                       baremetal.sh; install.bat, registry snippets for LogTo and the colour depth
├── tests/                              sdk/README.md (SDK samples per phase), games.md
└── tools/
    ├── linux/                          nv50tool, the stress test, bring-up helpers, hw-test.sh, nouveau dump scripts,
    │                                   gl-gpu/ (gl/ on the card)
    ├── simgpu/                         the G92 device model for tests
    ├── gen/                            generators and checkers: fetch-refs.sh, extract-ctxprog.sh and ctxprog/,
    │                                   abi_layout.py, check_imports.py, check_ne.py, check_portable.py,
    │                                   check_headers.py, check_version.py, watcom_check.py and watcom_probes/, w9xfix.py,
    │                                   rs2c.py, d3dasm.c, mmt2trace.py, nvbios_fixture.py, rnnwalk.c, gldispatch.py
    ├── win98/                          guest tools: nvinfo, nvset, nvlog, ddtest, d3dtest, d3d8test,
    │                                   gdibench, gammatest, dispprobe, vbetest, xmmtest,
    │                                   inputtest, exports/
    ├── vm/                             the passthrough VM: run-win98.sh, vmctl.py, deploy/package scripts,
    │                                   capshot.py, fbdump.py, host-setup.sh, switch-gpu.sh, vbe-iso/
    ├── dos/                            DOS tools: vbepace, vgatest, lfbtest, pcidump
    ├── capture/                        compare.py (image diff)
    └── remote/                         rcremote.py (a shim: the rcagent repository's host client), winupdate.sh
```

Directory toolchains are in the table of section 1. Build commands and
dependencies: `docs/build.md`, the host and VM setup:
`docs/environment.md`, every tool: `docs/tools.md`.

## 15. Rules and decisions that shape the code

These rules and decisions explain much of what you see in the code. The
reason behind each rule is in `CONTRIBUTING.md` "What the code relies
on".

**The rules of `CLAUDE.md`, and where they show:**

1. **Caps follow passing tests.** No shader version, texture format or
   multisample type is advertised without a passing conformance test
   (`hal32/d3d/init.c`, whose comments name the test behind each cap,
   cap-only commits after a VM confirmation).
2. **`core/` and `shader/` compile with both GCC and Open Watcom**, in a
   C99 subset (no VLAs, compound literals, `_Static_assert`, non-constant
   aggregate initialisers, fixed-width types from `types.h`).
   `make watcom-check` and `check_portable.py` enforce it.
3. **`api.h` is an ABI.** Version 9. Incompatible changes bump it. Every
   client checks it in `GET_INFO`.
4. **Generated files are committed** with the generator and its input
   (`core/hw/gen/`, `gr_ctxprog_nv92_*.c` from `tools/gen/ctxprog/`, the VBIOS
   script fixture). A build does not need `ref/`.
5. **Diff first, write second.** Init code is checked against nouveau's
   register dumps (`ref/dumps/`), and every ported register sequence
   carries an `NV_SRC("file:line")` tag naming the nouveau line.
6. **The VRAM the VBIOS owns stays as it is**: the driver allocates
   nothing in the first 256 KiB and the last 1 MiB
   (`VRAM_RSVD_HEAD/TAIL`, the native framebuffer at 1 MiB).
7. **Hangs are loud.** Every fence wait has a timeout that logs PGRAPH and
   PFIFO status before anything else. Display waits log PDISPLAY first.

**Standing design decisions the code follows** (dates and reasons in
`docs/history.md` "Decision log"):

- **Direct3D ends at DX8.1**: vs 1.1, ps 1.1-1.4, a DDI 8
  driver. Shader models 2 and 3 decode in the front end but are
  refused.
- **No typed VRAM heap**: the heap is untyped, so bank-swizzled kinds
  are refused and **every Z buffer is Z32_FLOAT** (with S8 when stencil
  is asked), whatever depth the application asked for.
- **Boot clocks**: the driver reads the clocks and does not reprogram
  them. It drives only the fan.
- **256 MiB Windows-facing VRAM**: what Windows and DirectDraw see is
  capped. The GPU uses all of its memory.
- **No networking or remote control in the driver.** Remote control of a
  test PC is `rcagent.exe` (a test tool) and the input injection it needs
  is `rcinput.vxd`, a separate dynamic VxD loaded on demand. Both live in
  their own repository, RCAGENT (not in the driver's kit,
  `docs/environment.md` 5.17). nv50core.vxd
  and api.h have no part in it.
- **Legacy down to DX5** without cost to newer paths: the DX5/DX6 states,
  colour keying, 16-bpp dither and L6V5U5 run only when an application
  asks for them.
- **One DirectDraw channel for all processes, with Direct3D on it**. One
  GDI channel. One OpenGL channel per process that uses OpenGL, owned by
  it.
- **OpenGL is native** (OpenGL 1.4, `gl/README.md`), not Mesa, behind
  the narrow interface `gl/gl_drv.h` (section 11).
- **The display's recovery ladder stops at rung 2**: the PDISPLAY reset
  (rung 3) is not on it (`docs/hw/display.md` "Recovering a wedged
  engine").
- **The mini-VDD's switches are on by default** (`MiniVDD`, `DosSecond`,
  `DosFlip`, `DosRetrace`, `LfbWC`), each a DWORD that turns its part
  off.
- **The display policy** (`docs/display-policy.md`): ports, not outputs,
  digital screens at their native timing with GPU scaling. Analog screens
  at the desktop mode's timing. A secondary screen on its own timing. A
  640x480 fallback. Screen limits checked at every mode set.
- **Fan modes**: AUTO (the VBIOS's curve), FIXED as a floor under it,
  VBIOS ("do not control").
- **Fresh headers**: the 16-bit DDK structures, the VMM interface and the
  DDI headers are written from interface facts with recorded provenance
  (`SOURCES.md` files, `drv16/FORKED.md`). Nothing is copied from the
  DDK.
