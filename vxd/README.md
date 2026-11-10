# vxd/ — nv50core.vxd (Open Watcom, phase 2)

The ring-0 owner of the GPU: the portable core (`core/*.c`) plus the Win9x
OS layer `core/os/win9x_vxd.c` and the files here.

| File | What |
| --- | --- |
| `main.c` | DDB (exported as ordinal 1) and the control procedure: a naked register-interface wrapper around `nv50vxd_control` |
| `ioctl.c` | DeviceIoControl requests over `core/include/nv50core/api.h` |
| `log.c`, `vxdlog.h` | the log ring (1 MiB locked, `core/logring.c`): every `os_log` line with a time stamp, LOG_WRITE from nv50.drv and nv50hal.dll, LOG_READ for `tools/win98/nvlog`; where each part logs (LogTo, the port 0xE9 test; api.h "log") |
| `registry.c` | the settings in `HKLM\Software\nvlegacy\nv50` (and LogTo) |
| `vmm9x.h`, `vmm9x.c` | the VMM interface we use, written fresh (provenance: `SOURCES.md`) |
| `vxd.h` | declarations shared by these files |
| `Makefile` | GNU make driving wcc386/wlink, then `tools/gen/w9xfix.py vxd` |

Build: `make -C vxd` (or `make win98`) → `build/win98/vxd/nv50core.vxd`.
`make watcom-check` step 7 links it and checks the LE fix, the DDB export
and that only clib3s's 64-bit helpers are linked.

## State (2026-11-01)

V1 and V2 work on the GTS 250 (docs/hw/STATUS.md):

- V1: loads dynamically, finds the card, maps BAR0/1/3, `nv50_core_open`,
  GET_INFO and REG_PEEK from ring 3, unloads cleanly; reloads reuse the same
  linear mappings.
- V2, the phase-2 milestone "our blits on the monitor": the first
  BO_ALLOC/CHAN_CREATE initialises the engines (`nv50_core_init`) and maps
  the VBE scanout window into the GPU VM (`nv50_scanout_map`, GET_INFO
  `fb_gpu`); `tools/win98/nvblit` fills and blits on the live VBEMP desktop
  from a ring-3 pushbuffer. VBEMP keeps working through the BAR1 identity
  window and after unload.

Ioctls: GET_INFO, REG_PEEK (read-only), BO_ALLOC, BO_FREE, CHAN_CREATE,
CHAN_DESTROY, SUBMIT, FENCE_WAIT (since then: the MODE_*, SCANOUT_*,
PALETTE_SET and CURSOR_* calls of the display path; API 8, 2026-11-08:
SETTINGS_GET/SET, the driver's settings, every SET logged as `settings:
SET gen N`; since T4 THERM_GET reports the fan and the sensor and
THERM_SET sets a mode without storing it, and a SETTINGS_SET that
changes `fan_mode`/`fan_fixed` applies them at once; the stored mode is
applied at load after `therm:` init, with a line `therm: fan mode
...`). Since docs/drivertab-plan.md T2 (`registry.c`) the settings live in `HKLM\Software\nvlegacy\nv50`, one DWORD per field
named like it (`scale1`, `vsync`, `fps_div`, `fan_mode`, `fan_fixed`,
`primary`, `secondary`, `scale2` since API 9, `aniso` since T9, `fsaa`
since T10, `fps_max` since 2026-11-10, `fps_div` stored 1 since; a decimal
string is read too): read at load through VMM's
`_RegOpenKey`/`_RegQueryValueEx` (the defaults of `core/settings.c` for
what is absent, then clamped; one `settings: <name> <value> (registry |
default | ...)` line each), written back with `_RegCreateKey`/
`_RegSetValueEx`/`_RegFlushKey` by every SET that changed a value
(`settings: gen N written to HKLM\...`). The VxD is the only writer; the
tab and nvset go through SETTINGS_SET. Gaps: no IRQ (`os_irq_hook`; fences
poll), no `os_int10`/MODE_*, no owner tracking (everything is owner 0;
unload frees it all), non-contiguous pinned memory, not loadable at boot
yet.

## Trying a build in the VM

    make -C vxd && make -C tools/win98 nvinfo nvblit
    # VM off: transfer disk D:\NV
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/vxd/nv50core.vxd ::/NV/NV50CORE.VXD
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/nvinfo/nvinfo.exe ::/NV/NVINFO.EXE
    tools/vm/run-win98.sh          # snapshot p2-base: VBEMP, COM1 disabled
    # in the guest: Run "d:\nv\nvinfo.exe"; output in D:\NV\NVINFO.TXT,
    # the VxD's log in ~/win98/serial.log. Tools that draw on the screen
    # (nvblit): Run "start /m d:\nv\nvblit.exe", or the console window's
    # repaint on exit erases part of the drawing.

nvinfo loads the VxD from its own directory with
`CreateFile("\\.\D:\NV\NV50CORE.VXD", ..., FILE_FLAG_DELETE_ON_CLOSE)`, so
it is unloaded when nvinfo exits; to replace the file the guest need not
reboot, but the transfer disk is only safe to write with the VM off (or in
place, docs/SETUP.md).

## Next

IRQ through VPICD (fences sleep instead of spin), loading at boot (the
display driver's `minivdd=` or SYSTEM.INI), owner tracking via the
process-termination hook, then nv50.drv on top (drv16/README.md).
