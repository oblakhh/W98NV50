# vxd/ — nv50core.vxd (Open Watcom, phase 2)

The ring-0 owner of the GPU: the portable core (`core/*.c`) plus the Win9x
OS layer `core/os/win9x_vxd.c` and the files here.

| File | What |
| --- | --- |
| `main.c` | DDB (exported as ordinal 1) and the control procedure: a naked register-interface wrapper around `nv50vxd_control` |
| `ioctl.c` | DeviceIoControl requests over `core/include/nv50core/api.h` |
| `vmm9x.h`, `vmm9x.c` | the VMM interface we use, written fresh (provenance: `SOURCES.md`) |
| `vxd.h` | declarations shared by these files |
| `Makefile` | GNU make driving wcc386/wlink, then `tools/gen/w9xfix.py vxd` |

Build: `make -C vxd` (or `make win98`) → `build/win98/vxd/nv50core.vxd`.
`make watcom-check` step 7 links it and checks the LE fix, the DDB export
and that only clib3s's 64-bit helpers are linked.

## State (2026-11-01)

Milestone V1 works on the GTS 250 (docs/hw/STATUS.md): the VxD loads
dynamically, finds the card on PCI, maps BAR0/1/3, `nv50_core_open` reads
PMC_BOOT_0 and the VRAM size, GET_INFO and REG_PEEK answer from ring 3,
and it unloads cleanly; repeated loads reuse the same linear mappings. It
does **not** initialise the engines yet; VBEMP keeps the screen.

Implemented ioctls: GET_INFO, REG_PEEK (read-only, any build). OS layer
gaps: `os_irq_hook` (the core polls), `os_int10`, non-contiguous pinned
memory.

## Trying a build in the VM

    make -C vxd && make -C tools/win98 nvinfo
    # VM off: transfer disk D:\NV
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/vxd/nv50core.vxd ::/NV/NV50CORE.VXD
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/nvinfo/nvinfo.exe ::/NV/NVINFO.EXE
    tools/vm/run-win98.sh          # snapshot p2-base: VBEMP, COM1 disabled
    # in the guest: Run "d:\nv\nvinfo.exe"; output in D:\NV\NVINFO.TXT,
    # the VxD's log in ~/win98/serial.log

nvinfo loads the VxD from its own directory with
`CreateFile("\\.\D:\NV\NV50CORE.VXD", ..., FILE_FLAG_DELETE_ON_CLOSE)`, so
it is unloaded when nvinfo exits; to replace the file the guest need not
reboot, but the transfer disk is only safe to write with the VM off (or in
place, docs/SETUP.md).

## Next

V2: `nv50_core_init` in the VxD with VBEMP still driving VBE (the BAR1
identity window keeps its LFB where it was), then BO_ALLOC, CHAN_CREATE,
FENCE_WAIT and a ring-3 test client that fills and blits on the visible
desktop: the phase-2 milestone "our blits on the monitor". After that the
IRQ through VPICD, then loading at boot for nv50.drv.
