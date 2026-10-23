# vxd/ — nv50core.vxd (Open Watcom, phase 2)

Links `core/*.c` (minus the Linux OS layer) with `core/os/win9x_vxd.c`
and the files here:

- `ddb.asm` — Device Descriptor Block, control dispatch (Device_Init,
  Sys_Dynamic_Device_Init, W32_DeviceIoControl, destroy-thread/process hooks)
- `ioctl.c` — DeviceIoControl table over `core/include/nv50core/api.h`;
  validates sizes and copies in/out
- `pci.c`, `irq.c` — config space, VPICD hook
- `v86int10.c` — Exec_Int(10h) fallback for VBE
- `serial.c` — COM1 at 115200 for `os_log`

Template: vmdisp9x's `vxd/` directory and its `wmake` file; `wlink` with
`format windows vxd dynamic`. Build is `wmake -f makefile` with `WATCOM`
set; the top-level `make win98` calls it.
