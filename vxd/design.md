# nv50core.vxd: design

The reference for `vxd/`: how the ring-0 VxD that owns the GPU loads,
whom it serves and how, what it does with interrupts, timers, the log,
the registry and the processes Windows announces, and how it acts as the
display's mini-VDD for DOS boxes. The portable core it carries is
described in `docs/architecture.md` section 2 and `core/README.md`; the
display engine in `core/disp/design.md`; the Windows runtime facts the
code rests on (VMM, the VDD, DOS boxes) in `docs/ddi/runtime.md` section
13; the VMM interface's provenance in `SOURCES.md`.

## 1. Loading and lifetime

- **A boot load as the display's mini-VDD.** `drv16/nv50.inf` names it
  (`HKR,DEFAULT,minivdd,,nv50core.vxd`); Windows' VDD loads it with
  `Sys_Dynamic_Device_Init` while Windows starts, and only a boot load
  gets `Init_Complete`, where the mini-VDD functions are registered
  (section 11).
- **A dynamic load** where it is not installed (a guest with another
  display driver): a client opens the file
  (`CreateFile("\\.\D:\NV\NV50CORE.VXD", ..., FILE_FLAG_DELETE_ON_CLOSE)`,
  `tools/win98/nvinfo`) and it unloads when the last such handle closes.
  It registers nothing with the VDD then.
- **At load**: the log (section 8), the registry settings (one `settings:`
  line each), the start record and the repair after a failed start
  (section 6), `nv50_core_open` (finds the card by PCI configuration
  mechanism 1, maps BAR0/1/3, unarms a PMC interrupt enable a previous
  owner left armed), the fan with the stored mode (section 9), the
  write-combining of BAR1 and of the VBE framebuffer (section 12). The
  engines are initialised on the first request that needs them
  (`ensure_ready`: `init: engines, first client request`, then the
  scanout window mapped into the GPU VM), not at load, so a failed init
  is logged and can be read back, and GET_INFO has no side effects.
- **Shutdown and restart**: at `System_Exit` (a shut down) and
  `Device_Reboot_Notify` (a restart, which sends no `System_Exit`) the
  VxD quiesces the card (`nv50_core_quiesce`: PMC_INTR_EN 0x140 = 0,
  BAR1 and BAR3 back to linear with 0x1708 = 0x170c = 0, nothing of the
  display written; `core/bar.c`), so the next boot
  finds no interrupt armed (`docs/hw/display.md` "What survives the VM's
  POST"). The control messages it receives, in their order, are in
  `SOURCES.md`.
- **The DDB** is exported as ordinal 1 (`NV50CORE_DDB`), device id
  0x4E35 (free in RBIL table 02642), name `NV50CORE`. The control
  procedure is a naked register-interface wrapper around
  `nv50vxd_control`.

## 2. Clients and the request path

- **Win32 clients** (nv50hal.dll, nv50gl.dll, nv50cpl.dll, the tools)
  open `\\.\NV50CORE` and call DeviceIoControl with the api.h codes
  (`W32_DeviceIoControl`).
- **nv50.drv** (16-bit) calls the protected-mode API entry
  (`DDB_PM_API_Proc`), found with `INT 2Fh AX=1684h BX=4E35h`
  (`drv16/nvvxd.c`): the code in EAX, the 16:16 in and out pointers in
  ECX and EDX, their sizes from `vxd_ioctl_sizes`. The pointers are
  translated with `_SelectorMapFlat` and their limits checked against
  `_GetDescriptor`; a descriptor is trusted when its base equals
  `_SelectorMapFlat`'s or the system VM's high-linear alias of it
  (nv50.drv's DGROUP lies below 1 MiB and reads back through
  `CB_High_Linear`).
- `ioctl.c` serves both paths with the same code: GET_INFO, REG_PEEK
  (read only), BO_ALLOC/FREE/OWN/STATS, CHAN_CREATE/DESTROY/OWN, SUBMIT,
  FENCE_WAIT; the display calls (MODE_LIST, MODE_SET, MODE_RELEASE,
  DISP_PORTS, DISP_RESCAN, DISP_IDENTIFY, SCANOUT_BASE, SCANOUT_STATUS,
  PALETTE_SET, GAMMA_SET/GET/LUT, CURSOR_SET, CURSOR_MOVE); SCREEN_GET/SET;
  SETTINGS_GET/SET, THERM_GET/SET, CLOCKS_GET; LOG_WRITE/READ. The
  arguments are documented in `core/include/nv50core/api.h`.
- **MODE_LIST and MODE_SET** bring the core up first and log every step;
  MODE_SET reads the display test switches and the mini-VDD's switches
  from the registry each time (section 7); a MODE_SET that succeeded
  starts the supervisor tick (section 4).
- **No INT 10h from ring 0**: `os_int10` returns -1. MODE_LIST and
  MODE_SET are the native display path only (`core/mode_vbe.c` answers
  `NV50_ERR_UNSUPP` without it); nv50.drv sets VBE modes itself.

## 3. Interrupts

The card's INTx is virtualised through VPICD as a shared IRQ
(`core/os/win9x_vxd.c` `os_irq_hook`); if VPICD refuses the line the core
polls from its waits. `core/intr.c` decodes PGRAPH and PFIFO traps, VM
faults and the display engine's interrupts as they arrive. The line is
hooked at the first client request, not at load. The storm guard
(`core/disp/design.md` section 5) turns PMC interrupts off and makes the
handler answer "not ours" when a handled source never drops. The core
lock is `pushfd`, `cli`: no call holds it long (section 13), and the waits
that can take long poll with it let go between the polls (CHAN_DESTROY,
section 5) or outside it (the display's waits). Fence waits spin
(`core/fence.c`: a short spin, then 100 us steps, at most 10 s per
FENCE_WAIT) and do not sleep on the interrupt.

## 4. Timers

Two VMM global time-outs, which run at event time, never inside a ring-0
call:

- **The fan tick**, every 500 ms (`FAN_TICK_MS`), drives `core/therm.c`.
  It measures its own lateness and logs the worst of each minute when it
  reaches 5 ms (`therm: tick: up to N ms late`): a late tick is a stretch
  in which VMM handled no events (interrupts held off, a long ring-0 call,
  a system-management interrupt).
- **The display supervisor tick**, every 20 ms, while the native display
  is ours: it runs the supervisor stages the ISR recorded outside a mode
  set (`disp tick:` lines), reports the ISR's records and watches the core
  channel (`nv50_disp_watch`: busy at every tick for 2 s with nothing
  recorded is a lost request, logged and acked once). It starts with a
  MODE_SET that succeeded and stops with one that failed, with
  MODE_RELEASE and with the mini-VDD's release.

## 5. Processes and reclaim

Win98 games crash, and a crashed process gets no cleanup from DirectDraw
or OpenGL. `process.c` keeps the processes Windows announced with
`Create_Process` (0x33, EDX = the process id, the value
`GetCurrentProcessId` returns in ring 3; `SOURCES.md`) and has not
destroyed with `Destroy_Process` (0x34).

- BO_ALLOC and CHAN_CREATE record owner 0 (nobody's, never reclaimed). A
  client hands a BO to its process with BO_OWN and a channel with
  CHAN_OWN; both take only a pid the VxD saw created and not destroyed
  (else `BO_OWN ... not announced`, and nothing is owned).
- At `Destroy_Process` the process's channels are destroyed first, each
  once the GPU is idle on it (its kicks fetched, or the core stopped it,
  and PGRAPH not busy, twice 2 ms apart); its BOs become orphans
  (`core/owner.c`), freed once the GPU is idle and the display does not
  show them: at once (up to 200 ms of polling), else at a later BO_ALLOC
  or BO_STATS. A channel still busy waits with its slot and is logged
  with the hang state; CHAN_CREATE tries again, CHAN_DESTROY leaves it
  alone. The idle test is `core/fifo.c` `nv50_chan_gpu_idle`: everything
  kicked fetched and out of CACHE1, and PGRAPH not busy; words written
  and never kicked are never run.
- **CHAN_DESTROY** waits up to 200 ms for the channel's work (the same
  idle test), with interrupts on between its polls; a channel still busy
  then goes to the same reclaim, which destroys it once the GPU is idle
  on it and tears it down 10 s after at the latest. The call answers
  success either way (`core/include/nv50core/core.h`
  `NV50_CHAN_DESTROY_MSEC`, `core/design.md` "Channel teardown"). Channel ids are reused, the lowest free one; BO handles are never
  reused, so a later BO_FREE of a reclaimed BO finds nothing. A process
  announced twice without a `Destroy_Process` makes the old one's BOs
  and channels nobody's. The identity gamma ramp is put back when a
  process that owned buffers dies, and the gamma rule's when the process
  whose ramp it keeps ends or frees its last buffer or channel (after
  every BO_FREE and CHAN_DESTROY, `core/disp/design.md` section 10).
  `GammaDeathReset` 0 leaves both out (section 7).
- **The calling process** (`vxd_process_current`): a request through
  nv50.drv's PM API carries no pid, so the VxD asks VWIN32 for the ring-0
  handle of the Win32 process that runs (`VWIN32_GetCurrentProcessHandle`,
  `vmm9x.h`). BO_OWN and CHAN_OWN run in their client's process and name
  it, so each keeps that handle beside the pid in the table, and a later
  request from a process that owns a buffer or a channel finds its pid by
  its handle. A pid is the handle XOR one value per boot
  (`docs/ddi/runtime.md` section 10): each pair is checked against the
  first one's, and that value names the other processes in the log.
  GAMMA_SET goes to the core with its setter (`nv50_gamma_set_by`, the
  gamma rule) and logs it, what that process holds (`nv50_owner_held`)
  and the ramp, the first 64 of a boot and then when the setter or the
  identity changes (`gamma: GAMMA_SET ...`). Before every MODE_SET the
  rule arms the native set's keep (`nv50_gamma_mode_set_keep`).
- nv50.drv's and the HAL's shared BOs and the GDI and DirectDraw
  channels are never owned; they stay until unload.
- BO_STATS reports the counts (`channels`: the channels that exist).
  Verified with two OpenGL test children killed inside a frame: BO_STATS'
  buffers and channels back to before (`gltest crash`, VM, 2026-11-15);
  for DirectDraw clients the runtime's own cleanup runs first
  (`ddtest reclaim`, VM, 2026-11-10).

## 6. Settings and the registry

The user settings are `struct nv50_settings` (api.h, 68 bytes; model in
`core/settings.c`: defaults, clamps, registry form, the flip rule). **The VxD is the only writer** of the key
`HKLM\Software\W98NV50\nv50`. The Windows 98 registry ignores the case
of key names and keeps the spelling a key was created with, so a key
created as `Software\w98nv50` is the same key and its values stay in
force (the reference VM's settings read from it and the key exported
with `regedit /e`, 2026-12-08, [decision
log](../docs/history.md#2026-12-08-capitals)).

- At load it reads one DWORD per field, named like the field (`scale1`,
  `vsync`, `fps_div`, `fan_mode`, `fan_fixed`, `primary`, `secondary`,
  `scale2`, `aniso`, `fsaa`, `fps_max`, `flags`, `scale3`; a decimal
  string is taken too)
  through VMM's `_RegOpenKey`/`_RegQueryValueEx`, takes the defaults of
  `core/settings.c` for what is absent and clamps; one `settings: <name>
  <value> (registry | default | ...)` line each. No INF writes defaults:
  absent means default.
- SETTINGS_SET (the tab, `nvset`) stores a clamped copy, bumps `gen` when
  a value changed (logged as `settings: SET gen N`) and writes the values
  back with `_RegCreateKey`/`_RegSetValueEx`/`_RegFlushKey`. A changed fan
  mode or floor applies at once. SETTINGS_SET reports a value it clamped
  (a fan floor below the VBIOS's minimum is raised to it). Every
  SETTINGS_SET, one that changes nothing too, reads the mini-VDD's
  switches again (section 7): the GeForce tab applies `ShadowLfb` so.
- Readers: nv50.drv (the display policy, at DriverInit, before every
  native set and on its settings escape), nv50hal.dll (vsync, frame
  limit, anisotropy, FSAA, the transparency antialiasing switch of
  `flags`, at every flip chain and context and at most every 250 ms
  while running), nv50gl.dll (the same five, per context), the VxD
  itself (the fan).
- **MODES**: after a successful MODE_LIST the VxD writes the primary
  screen's refresh rates into the display class key's `MODES\bpp\w,h`
  values, which Display Properties' refresh box shows
  (`vxd_modes_refresh`; `docs/ddi/runtime.md` section 12).
- **The start record** (`vxd_start_report`): nv50.drv's start report
  (`drv16/design.md` 13), a LOG_WRITE whose text begins with `nv50drv:
  start: `, goes into the same key: `StartLast` (the last report),
  `StartFail` (the last failed one, kept after a good start),
  `StartFails` (boots in a row whose start failed, one count per boot, 0
  after a good start), `StartGood` (`W,H,B`, the desktop of the last good
  start) and `StartRepair` (below). One `start:` line each, an `[E]` line
  for a failure. `nvlog` prints them at the top of its file, through the
  registry, so also in a boot where the VxD does not run.
- **The repair after a failed start** (`vxd_start_check`, at load): a
  failed start runs vga.drv for that boot only, and Windows goes to 16
  colours for good when the user answers its message with OK, OK and Yes
  (`docs/ddi/runtime.md` 12). The VxD loads under vga.drv too. At load
  it logs the record and, when Windows' `BitsPerPixel` under
  `Config\<IDConfigDB CurrentConfig>\Display\Settings` is "4", a
  display class key names nv50core.vxd as its mini-VDD, `StartFails` is
  not 0 and `StartRepair` is 0, it writes `StartGood`'s `BitsPerPixel` and
  `Resolution` back and sets `StartRepair` 1, with a `start: REPAIR:`
  line. The VDD loads the VxD before Windows reads its display settings
  for the display driver, so the same boot runs nv50.drv again: the boot
  after the user's 16-colour answers came up on nv50.drv with the
  repaired settings (StartTest 2, the reference VM, 2026-12-04). The mode
  put back is the last good start's, which may differ from a desktop
  chosen later in that session. A good start clears `StartFails` and
  `StartRepair`. When the start after a repair fails too and the user
  answers the same way, Windows stays on vga.drv with a `STAYS ON
  vga.drv` line, and the way back is the user's (`INSTALL.md`
  8). 16 colours without a failed start on record (`VGAMODE.REG`, the
  user's own choice) are left as they are.

## 7. Registry switches

DWORDs in the same key; absent means the default. The GeForce tab writes
`ShadowLfb` (`tab32/README.md`), the kit's `.REG` files and
`tools/vm/nvreg.sh` set the others.

| Value | Read | Meaning |
| --- | --- | --- |
| `LogTo` | at load | where the log goes (section 8) |
| `MiniVDD` | at `Init_Complete` (a restart applies it) | 1 (default): the mini-VDD functions are registered; 0: nothing is registered, the driver as without a mini-VDD |
| `DosSecond` | `Init_Complete`, every MODE_SET and every SETTINGS_SET | a second screen in a full-screen DOS box: 1 (default) its output onto head 0 before the VBIOS's mode set, 0 head 1 off |
| `DosFlip` | the same | 1 (default): a DOS program's display start written as one (section 11); 0 the VBIOS's three writes |
| `DosRetrace` | the same | 1 (default): the retrace bit lasts 15 lines in such a program; 0 as the VBIOS set it. Needs `DosFlip` |
| `LfbWC` | at load | 1 (default): write-combining for the VBE modes' linear framebuffer (section 12); 0 uncached |
| `ShadowLfb` | the same | 1 (default): a DOS program's linear framebuffer is kept in ordinary memory (section 11, "The shadow framebuffer"); 0 none of it runs. Needs `MiniVDD` and `DosFlip` |
| `ShadowLfbKB` | the first time `ShadowLfb` is 1 (a restart applies a change) | how much memory it may use, default 8192. The rest of the framebuffer stays direct |
| `ShadowLfbTest` | with `ShadowLfb` | test hook: that many clean pages of the picture on show are compared with the card after every flip and tick (about 0.7 ms a page) |
| `DispFallback` | every MODE_SET | the mode set's give-up B (`core/disp/design.md` section 16): 0 (default) re-init and LEAVE, 1 FULL, 2 LEAVE as it is |
| `DispTest` | every MODE_SET, armed once per value | test hook, `kind << 8 \| count`: 1 the next count sets fail before they push (`fail_set`), 2 the next count inits take the first idle read (`early_take`), 3 the next init fails at step count 1-3 (`fail_init`), 4 the next count supervisor requests dropped (`skip_super`; at stage 1 it wedges the engine: a session's last test), 5 the next count requests left unacked (`stick_intr`: the storm guard trips, interrupts are polled for the rest of the boot), 6 the storm guard allows count x 1000 passes |
| `DosFlipRate` | with the mini-VDD's switches | for measuring: 1 to 60 logs a DOS program's page flips a second (`flip: ... starts in ... ms`) every so many seconds. 0 (default): no line |
| `DosFlipTest` | with the mini-VDD's switches | test hook: starts written inside a moving window of lines are split 40 us apart, to find the line on which the display takes the start (`docs/testing.md`) |
| `DosTrace` | at `Init_Complete` (a restart applies it) | test hook (`dostrace.c`): 1 logs which of the VDD's calls, control messages and INT 10h calls come around a full-screen DOS box, and lets `VBEPACE` ask for measurements (`docs/testing.md` section 2.3). It hooks INT 10h and registers eleven more mini-VDD functions. Absent or 0: none of that |
| `RescanTest` | every DISP_RESCAN | test hook: port 2's DAC load test answers its low byte (1: a screen without EDID; 0 the DAC's own answer), so a VM without a second screen can plug one in, and port 1's its second byte (257: both, two more screens for a card whose own is on port 3) |
| `EdidTest` | every DISP_RESCAN | test hook: 1 reads every port's EDID once more through the core's DDC code and logs it with the rescan's address probe (0x50 answered or not), the primary's too (the rescan skips it), after probing the ports when nothing has (the VBE path); nothing is kept (`nv50_native_edid_test`) |
| `GammaDeathReset` | when a program ends: the death of a process that owned buffers, or the end or last buffer of the program whose ramp the gamma rule keeps | test hook: 0 leaves out the identity ramp the VxD puts back then (section 5), with a `TEST HOOK` line, so that what Windows does after a killed program shows (`gammatest crash`). Absent or 1: the reset |
| `RefuseCardTest` | at load | test hook: 1 the card check refuses the card at the engines' first init (`refuse_test`, nothing written to the engines), 2 the open is skipped as if it had refused the card. Each is a `TEST HOOK` line. Shows what Windows does on a card the driver refuses (`docs/testing.md` section 2.3) |

`docs/testing.md` has the procedures that use the test hooks. nv50hal.dll
reads `PsDebug` and `Profile` from the same key (`hal32/`).

## 8. Logging

- **The log ring** (`log.c`, `core/logring.c`): 4 MiB of locked pages
  (`_PageAllocate(PG_SYS, PAGEFIXED)`) so `os_log` may write it at
  interrupt time; a 2 KiB static early ring takes the lines before
  Device_Init and is moved in. Every `os_log` line goes in with a time
  stamp (seconds since the VxD loaded), as do the lines nv50.drv, nv50hal.dll and nv50gl.dll send with LOG_WRITE
  (one PM API call or DeviceIoControl per line);
  LOG_READ hands it to `tools/win98/nvlog`. When it is full, whole lines
  at the oldest end go. Copies to and from a caller's buffer go through a
  256-byte stack chunk with interrupts on (the caller's pages may be
  paged out). The memory does not survive a reboot: for a hang,
  `nvlog /follow` keeps a file up to date while it happens. One `os_log`
  line holds at most 254 characters with its level tag
  (`core/os/win9x_vxd.c`), and a longer one is cut off at its end, so a
  long message goes out as two lines.
- **Targets** (`LogTo`, api.h `NV50_LOGTO_*`): automatic (0 or absent)
  tests whether port 0xE9 reads back 0xE9 (QEMU's debugcon answers with its
  `readback` default, 0xE9: `port 0xE9 reads e9` in the reference VM's
  log, 2026-11-15; the test PC's reads 0xFF, 2026-12-08): there the
  clients log to port 0xE9 and the VxD to COM1, as in the VM; elsewhere
  the clients log into the ring and the VxD stays off COM1 (its UART
  would make every character wait ~87 us with interrupts off, and
  Windows' serial driver owns it on a PC). Otherwise the sum of: 1 the
  clients to port 0xE9 and the VxD to COM1, 2 the clients to the ring, 4
  the clients to the ring with the VxD copying their lines to COM1. The
  clients ask with an empty LOG_WRITE before their first line.
- **COM1** (`core/os/win9x_vxd.c`; 115200 8N1, direct port I/O): written only when `LogTo` asks or
  under QEMU's debugcon. A UART whose line status reads 0xFF is absent; a
  transmitter that does not empty for 16 characters in a row (100000
  status reads each, interrupts off) switches COM1 off for the session
  with one line in the ring (a phantom port on a PC).

## 9. The fan

`core/therm.c` (`docs/hw/gts250.md` "Thermal and fan" has the card's
tables and the diff against nouveau). The core reads the VBIOS's fan
tables through PROM and the temperature from the on-die sensor, and
drives the PWM on the GPIO line the DCB names; anything unexpected (trip
points, no fan table, an unknown line, no sensor) leaves the fan alone
or at maximum. The fan tick drives it; the settings choose the mode:

- **auto** (the default): the VBIOS's linear curve, in 3 % steps at the
  VBIOS's bump and slow-down periods;
- **fixed N %**: a floor under the curve (duty = the larger of N and the
  curve's target), never below the VBIOS's minimum (27 % on this card);
- **do not control**: the PWM goes back exactly as init found it (the
  VBIOS's power-on duty) and the tick leaves the fan alone; unload
  leaves it there.

A board whose GPU drives no fan gets no fan control. The GeForce 8800
GT is one: an ADT7473 on the board runs the fan from the GPU's diode
once the VBIOS's POST has programmed it, and the core writes nothing to
that chip (`docs/hw/8800gt.md` "The 8800 GT's fan controller"). THERM_GET
still reports the temperature there (`ok` 0, the modes do nothing). That
VBIOS leaves the on-die sensor switched off, so the core switches it on
at init as nouveau does.

The same VBIOS arms PTHERM's thermal input 1 (GPIO 9, the ADT7473's
THERM line) to halve the core clock, with the polarity of an active-high
input for a line its GPIO table calls active low. Left so, the core
clock runs halved from POST on. `nv50_therm_init` sets the input's
polarity bit at load, before the engines start, and logs it once
(`therm: GPIO 9 (THERM_EVENT_DETECT, active low) ... NEG_1 set`). It
writes only while the line reads high and the divider is active, and it
puts the bit back when the divider stays. The clock then halves only
while the ADT7473 signals its THERM limit. A
board without that GPIO entry, the GTS 250s, sees no access to these
registers. Nothing in a Windows session runs the VBIOS's init scripts
again, so the fix holds until the next POST (`docs/hw/8800gt.md` "The
halved core clock").

In the driven modes 90 C and above, or an unreadable sensor, means the
maximum duty, and `nv50_therm_safe` sets the maximum whenever the driver
stops driving it. The hardware thermal alarms nouveau programs
(0x20480/0x204c0/0x204c4/0x20414) are not programmed; the polled floor
covers the same ground. THERM_GET reports the sensor (read on the call),
duty, target, mode, the effective floor, the VBIOS's duty and the curve;
THERM_SET sets a mode without storing it (nv50tool's `therm`; the tab
uses SETTINGS_SET).

## 10. The screen reports

SCREEN_GET/SET (`core/screen.c`) tell OpenGL's swaps whether the display
shows Windows' desktop (with the desktop's geometry, format and
`fb_offset`, whether a native mode is up, and a generation number that
every report bumps). nv50.drv reports VBE mode sets and the DOS-box
switches; the core clears "Windows'" itself at every native MODE_SET and
MODE_RELEASE, and the mini-VDD reports the screen lost in
PRE_HIRES_TO_VGA, before the VBIOS draws (with `MiniVDD` 0 only
`SwitchToBgnd`'s report says so, after the VBIOS took the display).

## 11. The mini-VDD

`minivdd.c`. Windows 98 SE's VDD (VxD 000Ah, version 4.00) returns a
dispatch table of 62 entries, all 0, from `VDD_Get_Mini_Dispatch_Table`
(service 0Eh: EDI the table, ECX its entries); it calls an entry that is
not 0 around what it does to the display, with EBX = the VM and EBP = its
client registers; the entry keeps every register. The function numbers
are interface facts (`vmm9x.h` `MINIVDD_*`, `SOURCES.md`); what each call
means was read from the VDD's behaviour and code in the guest
(`docs/ddi/runtime.md` section 13). No second binary is needed: the
mini-VDD is part of nv50core.vxd, which the INF names already.

**Registration** (`vxd_minivdd_register`, at `Init_Complete` of a boot
load, unless `MiniVDD` is 0): `VDD_Get_Version`, the table (at least the
49 entries of Windows 95), then twelve functions: PRE_HIRES_TO_VGA (4),
POST_HIRES_TO_VGA (5), PRE_VGA_TO_HIRES (6), POST_VGA_TO_HIRES (7),
RESTORE_REGISTERS (9), ENABLE_TRAPS (13), DISABLE_TRAPS (14),
VIRTUALIZE_CRTC_IN (16), VIRTUALIZE_CRTC_OUT (17),
POST_HIRES_SAVE_RESTORE (40), VESA_CALL_POST_PROCESSING (47),
PRE_INT_10_MODE_SET (48). `vxd_minivdd_register` is the only entry that
changes what the VDD does; `MiniVDD` 0 is the rollback.

**The release in PRE_HIRES_TO_VGA.** The VDD calls it before it lets a
VM's INT 10h take the display from Windows' desktop (a full-screen DOS
box), with the engine still the driver's; the VBIOS's mode set follows
150 to 170 ms later. When the native display is up and no request of the
driver is being served, the call:

1. reports the screen lost (`nv50_screen_lost`: OpenGL's swaps stop);
2. releases the engine as MODE_RELEASE does (`nv50_mode_release(SWITCH,
   LEAVE)`), which first puts a second screen's output onto head 0
   (`DosSecond`; `core/disp/design.md` section 13), then parks the
   cursor and makes the engine quiet;
3. stops the supervisor tick.

nv50.drv's release from `SwitchToBgnd` (0.1 to 0.4 s later) then answers
"released already"; when the mini-VDD is off or its call did not come it
does what it always did. On the VBE path the call only reports the
screen lost (seen in the reference VM, 2026-12-03). When a VBE program comes back from the
background, `SwitchToBgnd` comes before PRE_HIRES_TO_VGA, and its release
prepares the second screen itself. The way back needs nothing here:
PRE_VGA_TO_HIRES, nv50.drv's `RestoreDesktopMode` (the re-take with both
heads), POST_VGA_TO_HIRES. POST_HIRES_TO_VGA, PRE_VGA_TO_HIRES and
POST_VGA_TO_HIRES log one line with who drives which output. A call that
arrives inside a request of the driver (a fault's blue screen while the
VxD works) does nothing but say so.

**The display start written as one** (`DosFlip`). The VBIOS's Set Display
Start (INT 10h 4F07h in the DOS VM, or the protected-mode interface's
copy in the program) writes the start as three byte registers through
ports 3D4h/3D5h, CR0C and CR0D first and CR35 last; the display takes
whatever they hold when its line counter reaches the picture's height,
so about one unsynchronised flip in 4000 showed a frame from a mixed
address (`docs/hw/display.md` "Release and DOS boxes"). The only way in
is the I/O trap:

- The VDD owns the trap handlers of 3D4h/3D5h and calls
  VIRTUALIZE_CRTC_OUT (17) for every trapped write to 3D5h (AL the data,
  ECX the index; carry back = done) and VIRTUALIZE_CRTC_IN (16) for the
  reads it would answer from its copy. `VDD_Takeover_VGA_Port` is not
  used (it hands out the VDD's internal routines, whose inputs are flags
  and EDI).
- The VDD does not trap a full-screen VM's CRTC ports, so the driver
  switches the trap on (`Enable_Local_Trapping`, 3D4h and 3D5h) for a VM
  when VESA_CALL_POST_PROCESSING (47) reports a successful 4F02h with a
  mode from 100h while that VM owns the CRTC (`VDD_Get_VM_Info`), and off
  at its next AH=00h mode set (PRE_INT_10_MODE_SET, 48). VGA and text
  programs are never trapped. The traps are switched on again whenever
  the VDD announces it set them (ENABLE_TRAPS, DISABLE_TRAPS,
  RESTORE_REGISTERS, POST_HIRES_SAVE_RESTORE).
- In that VM, while it owns the CRTC: a write to CR0C or CR0D is held;
  the write to CR35 commits all three with interrupts off through the
  engine's mirror of the CRTC (two dword stores, 0x61940c then 0x619434,
  read back; well under a microsecond between the halves), not on the
  two lines before head 0's counter reaches the picture's height or the
  blank's first line. Every other CRTC register is written at once and
  read from the hardware. (The first commit, six port writes, let a whole
  wrong picture through now and then on a scaled raster; the mirror
  stores closed it on the test PC, 2026-11-19.)
- Held bytes wait for CR35 however long the VM is off the CPU: only when
  the VM has run 30 ms of its own time (`Get_VM_Exec_Time`) without
  writing CR35 does a 10 ms time-out write them, and after three such in
  a row with no CR35 between the VM's low bytes go out at once (a program
  that scrolls with CR0C/CR0D alone); CR35 after the low bytes three times
  in a row takes it back. (A first rule, one 2 ms time-out by the clock,
  gave up for a whole game session after the VM lost the CPU between the
  VBIOS's writes.)
- The log counts the starts by value, those equal to the one before and
  those out of the ring's order, where in the raster each was written,
  the time from one start to the next, 4F07h calls by BL, the longest
  wait for CR35.

The trap's measured cost (in the reference VM and on the test PC) and
the counts of a game session are in `docs/hw/display.md` "The display
start written as one": flips that wait for the retrace keep their rate.
The trap depends on the VBIOS writing CR35 last (both cards' VBIOSes do).

**The longer retrace bit** (`DosRetrace`). A program that waits for the
retrace polls bit 3 of port 3DAh, 105 us long in the VBIOS's raster;
Windows takes the DOS VM off the CPU for 100 to 250 us about 70 times a
second, so about one wait in 500 missed the bit and a frame was shown
twice. The bit is the VGA CRTC's (it starts on CR10's line and ends when
the line counter's low four bits equal CR11's; the head's raster does
not follow those registers), so when a DOS VM has set a VBE mode the
driver sets CR11's end 15 lines after the start and puts the VM's value
back when the trap ends. Nothing is trapped for it. (A trap of port 3DAh
answering the bit was the first version; Duke Nukem 3D read the port
82000 times a second through it and its sound fell behind.) A program
that measures the retrace's length sees 15 lines.

Serving INT 10h 4F07h in the driver was considered and not built: the
program the pacing was seen in does not call it, a hook of the interrupt
does not reach the protected-mode interface's copy, and a wait for the
display inside ring 0 would hold up the game's timer interrupts.

**The shadow framebuffer** (`shadow.c`, `ShadowLfb`, on by default).
While a DOS program is full screen in a VBE mode with the linear
framebuffer, the page-table entries of the window it draws into point at
ordinary memory, so its reads and writes run at memory speed. The driver
copies what changed to the card. `core/shadowfb.c` keeps the books, and
`docs/history/plans/shadowfb-plan.md` has the reasons.

- **Start**: the first time the switch is 1, the window's page tables are
  mapped, all 4096 entries checked, INT 10h hooked in VMM's V86 chain and
  the mini-VDD functions 39 and 43 registered. A failure says so, and the
  driver works as without the switch.
- **On** at the first function 47 after a 4F02h with the linear bit. The
  memory (`ShadowLfbKB`) is allocated then, in pieces of 256 KB. After a
  mode set that clears, the VBIOS's 256 KB are read from the card and the
  other pages zeroed on both sides. About 40 ms, nearly all of it the
  reading. After a mode set that keeps the memory, pages come by use.
- **A display start** copies the dirty pages of its picture before it is
  committed. **A time-out every 16 ms** takes pages the program has begun
  to use, for at most 1.5 ms, and copies what is dirty in the picture on
  show. It leaves a tick out while the BIOS draws or sets a mode.
- **The card gets everything back** before a mode set, a BIOS call that
  draws, the VDD's save (43 pauses, because the VDD makes bank calls of
  its own before 39) and at the VM's end. After the VDD's restore the
  pages the program had used are read back in one go.
- **Windows programs in the background lose nothing to it.** The mode
  set clears video memory from 256 KB to 8 MB, where the desktop is. The
  surfaces of a windowed program lie above 32 MB. DirectDraw refuses their
  drawing while the DOS program has the display (`ddtest background`).
- **Switched off** while a program runs, the card gets everything back at
  once, or at the end of the event that is under way: function 47 can
  give up the CPU while it allocates the memory.
- **A program that uses the bank window** (4F05h, or a write to CR1C to
  CR1F from outside the BIOS) has its pages direct until its next mode
  set.
- **An entry that is not what the driver left there** ends the shadow
  until the restart. The memory is freed only when all 4096 entries hold
  the window again, and never when Windows goes down.

Each session ends with two `shadow: ... ended` lines: pages zeroed, read
and copied, what took them back, and the longest flip and tick.

## 12. Write-combining

- **BAR1** (the scanout window and every CPU mapping of VRAM): MTRR.VXD
  (`MTRRSetPhysicalCacheTypeRange`, cache type 2) where it accepts the
  range, else PAT on the VxD's mapping (`docs/hw/basics.md` "BAR1
  write-combining", with what MTRR.VXD answers where and the measured
  effect; the GDI driver's gain: `drv16/design.md` section 3).
- **The VBE modes' linear framebuffer** (`LfbWC`): BAR3's upper 16 MiB,
  which the VBIOS's VBE modes hand a DOS program (an alias of VRAM from
  0; `docs/hw/display.md` "Framebuffer address"); BAR3's lower half is
  instance memory and stays uncached. MTRR.VXD first; where it refuses
  (the VM; the test PC, whose firmware has an uncached range over
  f0000000-ffffffff) PAT write-combining on the VxD's own mapping of
  those 16 MiB, 4096 PTEs, each checked to map the expected page first.
  VMM maps a physical range once, so the DOS program's DPMI mapping is
  these PTEs, and PAT write-combining holds under an uncached MTRR. The
  VxD logs the CPU's variable MTRRs after the calls (`mtrr: ...`). The
  effect (rows fifty times faster, columns not at all) is measured in
  `docs/hw/display.md` "The VBE framebuffer's caching". A program that
  reads its framebuffer back reads as slowly as without it.

## 13. Limits

- **Contiguous pinned memory only**: `os_pinned_alloc` always asks
  `_PageAllocate` for PAGECONTIG (the core maps only contiguous system
  memory, `core/bo.c`), so a large system-memory BO can fail on a
  fragmented heap.
- **Fence waits spin** rather than sleep on the interrupt (section 3).
- **Interrupts held off** by the core lock: at most for `nv50_core_init`
  (36 ms) and a channel's creation (25 ms); CHAN_DESTROY lets go of the
  lock between its polls and the reclaim's teardown of a channel whose
  work never ends holds it under a millisecond (card B under Linux,
  `core/design.md` "Channel teardown"). A ring-0 call still runs no
  VMM event: the fan tick waits for the call's end (a starved tick
  leaves the duty where it was). Through `gltest crash`, `gltest`,
  `gltest scenes` beside seven runs of `d3d8test draw` and `gates.sh
  --hal` the tick was at most 104 ms late, no channel was handed over
  and no teardown took 50 ms (the reference VM, card B, 2026-12-04). In
  the minutes with full-screen DOS-box switches it was up to 1.4 s late
  (the same VM, `dosbox-rt.sh`, 2026-12-04; not a channel's).
- **A killed owner with an interrupt pending**: Windows takes the line
  (VPICD) long before it loads a display's VxD, so a storm left by a
  killed tool or emulator lasts until the VxD's open unarms it (minutes
  in the VM).
- **The mini-VDD runs in every DOS-box switch**: its release is a mode
  set in ring 0 at the VDD's call, with the mode set's own waits and log
  lines; a fold that fails falls back to head 1 off, a release that fails
  leaves what the VBIOS would have found without it. A PRE_HIRES_TO_VGA
  that no switch follows would leave the desktop released (never seen:
  the call comes only with a real switch; nv50.drv sets the mode again
  at the next `SwitchToFgnd` or settings change).
