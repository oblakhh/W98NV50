# vxd/ — nv50core.vxd (Open Watcom, phase 2)

The ring-0 owner of the GPU: the portable core (`core/*.c`) plus the Win9x
OS layer `core/os/win9x_vxd.c` and the files here.

| File | What |
| --- | --- |
| `minivdd.c` | the VDD's mini-VDD functions (docs/plans/minivdd-plan.md): the release in PRE_HIRES_TO_VGA before the VBIOS's mode set, a DOS program's display start written as one (the CRTC port trap), the retrace bit made longer for it (CR11), the switches `MiniVDD`, `DosSecond`, `DosFlip`, `DosRetrace` |
| `main.c` | DDB (exported as ordinal 1), the control procedure (a naked register-interface wrapper around `nv50vxd_control`), the 16-bit PM API entry, the fan timer and the display supervisor tick |
| `ioctl.c` | the requests of `core/include/nv50core/api.h`, for DeviceIoControl and the PM API alike |
| `log.c`, `vxdlog.h` | the log ring (1 MiB locked, `core/logring.c`): every `os_log` line with a time stamp, LOG_WRITE from nv50.drv and nv50hal.dll, LOG_READ for `tools/win98/nvlog`; where each part logs (LogTo, the port 0xE9 test; api.h "log") |
| `registry.c` | the driver's settings in `HKLM\Software\nvlegacy\nv50` (and LogTo), and the refresh rates into the display class key's `MODES` (API 9) |
| `vmm9x.h`, `vmm9x.c` | the VMM/VPICD interface we use, written fresh (provenance: `SOURCES.md`) |
| `vxd.h` | declarations shared by these files |
| `Makefile` | GNU make driving wcc386/wlink, then `tools/gen/w9xfix.py vxd` |

Build: `make -C vxd` (or `make win98`) → `build/win98/vxd/nv50core.vxd`.
`make watcom-check` step 7 links it and checks the LE fix, the DDB export
and that only clib3s's 64-bit helpers are linked.

## State (2026-11-10, checked against the code)

The ring-0 owner of the GPU. History: V1/V2 (dynamic load from nvinfo,
our blits on the VBEMP desktop) passed 2026-11-01 (docs/hw/STATUS.md);
what follows is what the code does now.

- **Loading.** Installed by `drv16/nv50.inf` (`HKR,DEFAULT,minivdd,,
  nv50core.vxd`) and loaded at boot as the display's mini-VDD (DEVICE_INIT,
  STATUS.md 2026-11-01); a dynamic load (`SYS_DYNAMIC_DEVICE_INIT`, nvinfo's
  `CreateFile("\\.\D:\NV\NV50CORE.VXD")`) still works when it is not
  installed. At `Init_Complete` (a boot load only) it registers twelve
  of the VDD's mini-VDD functions (`minivdd.c`, since 2026-11-19;
  `MiniVDD` 0 in the settings key: none, as before). At load: the registry settings (`settings:` lines),
  `nv50_core_open` (finds the card, maps BAR0/1/3), the fan (`therm:`
  lines, the stored fan mode). The engines are initialised on the first
  request that needs them (`init: engines, first client request`), not at
  load.
- **Clients.** Win32 (nv50hal.dll, nv50cpl.dll, the tools) through
  `CreateFile("\\.\NV50CORE")` + DeviceIoControl; nv50.drv (16-bit)
  through the PM API (`INT 2Fh AX=1684h BX=4E35h`, `drv16/nvvxd.c`: code
  in EAX, the 16:16 in/out pointers in ECX/EDX, sizes from
  `vxd_ioctl_sizes`).
- **Requests** (api.h): GET_INFO, REG_PEEK (read-only), BO_ALLOC/BO_FREE,
  CHAN_CREATE/CHAN_DESTROY, SUBMIT, FENCE_WAIT; the native display path
  (`core/disp/`, modeset M7/M8): MODE_LIST, MODE_SET, MODE_RELEASE,
  DISP_PORTS, DISP_IDENTIFY, SCANOUT_BASE, SCANOUT_STATUS, PALETTE_SET,
  CURSOR_SET, CURSOR_MOVE; SETTINGS_GET/SET (API 8, every SET logged as
  `settings: SET gen N`), THERM_GET/SET, CLOCKS_GET.
- **Interrupts.** The card's INTx through VPICD, shared
  (`core/os/win9x_vxd.c` os_irq_hook, STATUS.md 2026-11-02): PGRAPH/PFIFO
  traps and the display engine's interrupts are decoded by `core/intr.c`
  as they arrive. If VPICD refuses the line the core polls from its waits.
  Fence waits still spin (`core/fence.c`, 100 µs steps, at most 10 s per
  FENCE_WAIT); they do not sleep on the interrupt.
- **Timers.** A global time-out every 500 ms drives the fan curve
  (`core/therm.c`); a 20 ms display supervisor tick runs, while the native
  display is ours, the supervisor stages the ISR recorded outside a mode
  set (`disp tick:` lines) and watches the core channel
  (`nv50_disp_watch`: busy at every tick for 2 s with nothing recorded is
  a lost request, logged and acked once). It starts with a MODE_SET that
  succeeded and stops with one that failed or with MODE_RELEASE.
- **Display recovery test switches** (docs/plans/display-recovery-plan.md
  section 9, `ioctl.c` `disp_test_switches`): `DispTest` (kind << 8 |
  count, armed once per value: fail_set, early_take, fail_init, skip_super,
  stick_intr, the storm guard's count) and `DispFallback` (the mode set's
  give-up B: 0 re-init and LEAVE, 1 FULL, 2 LEAVE as it is) under
  `HKLM\Software\nvlegacy\nv50`, read at every MODE_SET; docs/testing.md
  2.3 has the kinds.
- **Interrupt storms.** A source a handler counted as handled that stays
  set for 1000 passes in a row trips the storm guard (`core/intr.c`, an
  `intr: STORM` block): PMC interrupts stay off, `irq_service` answers
  "not ours" and the core polls for the rest of the boot.
- **COM1** (`core/os/win9x_vxd.c`): written only when `LogTo` asks (or
  under QEMU's debugcon); a UART whose line status reads 0xFF is absent,
  and one whose transmitter does not empty for 16 characters in a row
  (100000 status reads each, interrupts off) is switched off for the
  session with one line in the ring (docs/plans/display-recovery-plan.md
  G7).
- **Settings** (docs/plans/drivertab-plan.md T2): one DWORD per field of
  `struct nv50_settings`, named like it (`scale1`, `vsync`, `fps_div`,
  `fan_mode`, `fan_fixed`, `primary`, `secondary`, `scale2`, `aniso`,
  `fsaa`, `fps_max`; a decimal string is read too): read at load through
  VMM's `_RegOpenKey`/`_RegQueryValueEx` (the defaults of
  `core/settings.c` for what is absent, then clamped; one `settings: <name>
  <value> (registry | default | ...)` line each), written back with
  `_RegCreateKey`/`_RegSetValueEx`/`_RegFlushKey` by every SET that changed
  a value. The VxD is the only writer; the tab and nvset go through
  SETTINGS_SET. A changed fan mode or floor applies at once. After a
  successful MODE_LIST the primary's refresh rates go into the display
  class key's `MODES` values (`vxd_modes_refresh`).

### Gaps (verified against the code 2026-11-10)

- **Owner tracking (2026-11-10, to confirm in the VM)**: BO_ALLOC and
  CHAN_CREATE still record owner 0 (nobody's, never reclaimed); a client
  hands a BO to its process with BO_OWN (api.h; nv50hal.dll does for a
  surface's memory, shadows, Z companions and texture copies). The
  control procedure keeps the processes Windows announced
  (`Create_Process`, EDX = the process id) and has not destroyed
  (`process.c`); BO_OWN takes only such a pid. At `Destroy_Process` the
  process's BOs become orphans (`core/owner.c`), freed once the GPU is
  idle (every channel fetched and drained, PGRAPH not busy) and the
  display does not show them: at once (up to 200 ms of polling), else at
  a later BO_ALLOC or BO_STATS. A channel is owned only through CHAN_OWN
  (nv50gl.dll's, one per process, phase 8; never the GDI or DirectDraw
  channel): at `Destroy_Process` it is destroyed first, once the GPU is
  idle on it (its kicks fetched, or the core stopped it, and PGRAPH not
  busy), else it waits with its slot and is logged with the hang state;
  CHAN_CREATE tries again too, and CHAN_DESTROY leaves it alone. A
  process announced twice without a Destroy_Process makes the old one's
  BOs and channels nobody's. BO_STATS reports counts (ddtest's reclaim
  check; `channels`, the channels that exist). nv50.drv's and the HAL's
  shared BOs stay until unload, as before.
- **The screen** (SCREEN_GET/SCREEN_SET, phase 8 step G4): the VxD
  learns of a VBE mode set from nv50.drv's report (`core/screen.c`); it
  clears the "Windows'" state itself at every native MODE_SET and
  MODE_RELEASE, and at the mini-VDD's PRE_HIRES_TO_VGA before a
  full-screen DOS box (`minivdd.c`; with `MiniVDD` 0 only SwitchToBgnd's
  report says so, after the VBIOS took the display).
- **No INT 10h**: `os_int10` returns -1. MODE_LIST/MODE_SET are the
  native display path only (`core/mode_vbe.c` answers NV50_ERR_UNSUPP
  without it); VBE modes are set by nv50.drv itself (`drv16/vbe.c`).
- **Contiguous pinned memory only**: `os_pinned_alloc` always asks
  `_PageAllocate` for PAGECONTIG (the core maps only contiguous sysmem,
  `core/bo.c`), so large system-memory BOs fail on a fragmented heap.
- **The PM API's selector limits** (`main.c` far_to_linear, 2026-11-10)
  are checked against `_GetDescriptor`, which is not yet confirmed in the
  VM: if its base disagrees with `_SelectorMapFlat`'s, a `pm api:
  _GetDescriptor ...` line says so and the limits go unchecked.
- Fences spin rather than sleep.

## Trying a build in the VM

    make win98 && make deploy      # out/ to the share and, VM off, the transfer disk
    # in the guest: D:\DEVCOPY.BAT, reboot (docs/environment.md); the VxD's
    # log is COM1, $VM_DIR/serial.log on the host

For a VxD that is not installed (a guest with another display driver),
nvinfo loads it from its own directory with
`CreateFile("\\.\D:\NV\NV50CORE.VXD", ..., FILE_FLAG_DELETE_ON_CLOSE)`,
so it is unloaded when nvinfo exits (`make -C tools/win98 nvinfo`;
output in `D:\NV\NVINFO.TXT`). A console tool that draws on the screen
needs "start /m", or the console window's repaint on exit erases part of
the drawing.

## Next

Fences that sleep on the interrupt.
