# vmm9x.h provenance

`vxd/vmm9x.h` and `vxd/vmm9x.c` were written for W98NV50 (MIT). No
Microsoft DDK text and no vmdisp9x code was copied (decision of
2026-11-01, docs/history.md#2026-11-01-headers-written-fresh). Names follow the DDK so its documentation can
be searched; numbers and layouts are interface facts, checked against:

| Tag | What | How it is used |
| --- | --- | --- |
| RBIL | Ralf Brown's Interrupt List r61, `INTERRUP.F`, INT 20h "VMM - VxD SERVICES", table 01265 (`ref/rbil/`, fetched from www.cs.cmu.edu/~ralf/interrupt-list/) | VMM service numbers |
| vmd | `ref/vmdisp9x/vmm.h` @ 767761d (MIT at repository level, but by its own header partly derived from DDK98's VMM.H) | reference only: service numbers, DDB layout and signature values, control message numbers, DIOC codes |
| VM | the Win98 SE guest, nv50core.vxd's log (docs/history/hardware-2026-12-13.md 2026-11-01) | runtime confirmation |

| Item | RBIL | vmd | VM |
| --- | --- | --- | --- |
| `Get_Cur_VM_Handle` 0x0001, `Get_Sys_VM_Handle` 0x0003 | yes | yes | sys VM handle returned |
| `Get_System_Time` 0x003F | yes | yes | TSC calibration got 50 ms |
| `_HeapAllocate` 0x004F, `_HeapFree` 0x0051 | yes | yes | used at every boot (`os_malloc`: the native probe's ROM buffer and others) |
| `_PageAllocate` 0x0053, `_PageFree` 0x0055 | yes | yes | used at every boot (the log ring, pinned system memory) |
| `_MapPhysToLinear` 0x006C | yes ("map physical address to linear address") | yes | BAR0/1/3 mapped |
| DDB layout (0x50 bytes), 'Prev', DDB_Size, 'Rsv1'..'Rsv3', SDK version 0x0400, `Undefined_Init_Order` | — | yes | VxD loads |
| control messages `Sys_Dynamic_Device_Init` 0x1B, `Sys_Dynamic_Device_Exit` 0x1C, `W32_DeviceIoControl` 0x23 | — | yes | received in that order on load/ioctl/unload |
| control messages `System_Exit` 0x05, `Device_Reboot_Notify` 0x17, `Crit_Reboot_Notify` 0x18 | — | yes | received: 04, 24, 05, 25 at a shut down, 17, 2d, 18, 2e at a restart (VM, 2026-11-15); the VxD quiesces the card at 05 and 17 |
| other control message numbers in vmm9x.h | — | yes | `Init_Complete` 0x02 received at a boot load (the mini-VDD registers there), `Sys_VM_Terminate` 0x04 at a shut down (the row above); `Sys_Critical_Init` 0x00, `Device_Init` 0x01, `Sys_VM_Init` 0x03, `Sys_Critical_Exit` 0x06 and `VM_Not_Executeable` 0x0B are handled or defined but not confirmed by a log line |
| `DIOCParams` layout, `DIOC_OPEN` 0, `DIOC_CLOSEHANDLE` -1 | — | yes | GET_INFO/REG_PEEK buffers arrive at +0x10..+0x20 |
| `PG_SYS`, `PAGE*` flags, `HEAPZEROINIT` | — | yes | used by the calls above |
| `_SelectorMapFlat` 0x006E | yes | yes | pm16test's 16:16 pointers resolve |
| `_GetDescriptor` 0x007B (C convention: selector, VM handle, flags; the descriptor in EDX:EAX, 0 when invalid) | yes ("get descriptor") | yes (`VMM___GetDescriptor` 123) | yes, 2026-11-10: the PM API's selector checks run on every call; main.c trusts the descriptor when its base matches `_SelectorMapFlat`'s or the system VM's high-linear alias (nv50.drv's DGROUP below 1 MB reads back through CB_High_Linear) |
| client register structure (EAX at 0x1C, EFlags at 0x2C, 0x48 bytes) | — | yes | PM API results reach the 16-bit caller |
| VPICD (0003h) services 0001h Virtualize_IRQ, 0004h Phys_EOI, 0009h Physically_Unmask, 0011h Force_Default_Behavior; VPICD_IRQ_Descriptor layout, VPICD_OPT_CAN_SHARE 0x0002 | yes (service numbers) | yes (`vpicd.h`) | IRQ 11 virtualized, a provoked PGRAPH trap serviced |
| MTRR.VXD id 004Ah, service 0 Get_Version, service 1 MTRRSetPhysicalCacheTypeRange (4 stdcall arguments, cache type 2 = framebuffer/WC) | yes (id, services 0 and 1, no names for 1) | yes (`mtrr.h`, `vxd_mtrr.c`) | Get_Version present; service 1 returns c00000bb (not supported) in the reference VM (QEMU pentium3 CPU model on an Intel host) |
| control messages 0x0F, 0x1D, 0x1E, 0x20, 0x21, 0x33 | — | yes (Set_Device_Focus, Create_Thread, Thread_Init, Thread_Not_Executeable, Destroy_Thread, Create_Process) | received |
| `Create_Process` 0x33 / `Destroy_Process` 0x34 with the process in EDX, the value `GetCurrentProcessId` returns in ring 3 (handled since 2026-11-10, `process.c`) | — | yes (`CREATE_PROCESS`, `DESTROY_PROCESS`; `vxd_main.c` passes EDX of 0x34 as the "PID" to its cleanup, citing the codeproject article "The Ultimate Process/Thread spy for Windows 9x", and its clients store `GetCurrentProcessId()`) | both received with EDX ffcf72e3 / fffe71eb, the family of the HAL's logged pids (fffd2065, ...), not ring-0 addresses (serial.log, 2026-11-10). `BO_OWN` and `CHAN_OWN` take a pid only if a Create_Process announced it, so a wrong reading would own and free nothing (`BO_OWN ... not announced`); two OpenGL test children killed inside a frame had their buffers and channels reclaimed (`gltest crash`, VM, 2026-11-15) |
| VWIN32 (002Ah) service 000Dh `VWIN32_GetCurrentProcessHandle`: the current Win32 process's ring-0 handle in EAX (`vmm9x.c` keeps every other register itself) | yes (the name, table 01293, no registers) | — (`VWIN32_DEVICE_ID` only) | yes, 2026-12-04: one value per process, the same at every call of it (gammatest's 91d63cc8 at each of its GAMMA_SETs and BO_OWNs), equal to DIOCParams `tagProcess` in its DeviceIoControl calls, and the process's pid XOR one value per boot (6e2b148d in that boot) for every process that owned a buffer (`process.c`, `docs/ddi/runtime.md` section 10) |
| `_RegOpenKey` 0x0148, `_RegCloseKey` 0x0149, `_RegCreateKey` 0x014A, `_RegQueryValueEx` 0x0151, `_RegSetValueEx` 0x0152, `_RegFlushKey` 0x0155 (C convention, the Win32 registry calls' arguments and results), `HKEY_LOCAL_MACHINE` 0x80000002, `REG_DWORD` 4 | yes (`INTERRUP.F` 0148h-0155h) | yes (`VMM___Reg*` 328-341 decimal, `HKEY_LOCAL_MACHINE`; `vxd_lib.c` RegReadConf calls them from Device_Init) | yes, 2026-11-08: the settings are read and written under the driver's key (driver tab T2, `docs/ddi/runtime.md`) |
| the mini-VDD interface (`minivdd.c`, vmm9x.h `MINIVDD_*`): VDD 000Ah services 00h Get_Version, 0Eh Get_Mini_Dispatch_Table (EDI = the table, ECX = its entries), 10h Get_VM_Info (EDI = the CRTC's owner); the function numbers 4-7, 9, 13, 14, 16, 17, 40, 47, 48; VMM 0098h Enable_Local_Trapping, 009Ah Disable_Local_Trapping (EBX = the VM, EDX = the port), 0040h Get_VM_Exec_Time (EBX = the VM; EAX = ms); control message 0Bh VM_Not_Executeable | yes (the service numbers and names, tables 01265 and 01273; 13h Takeover_VGA_Port's registers) | yes (`vxd_vdd.h`: the function numbers and VDD service numbers; `vxd_main.c` fills the table the same way) | yes, 2026-11-19: 62 entries returned, every registered function called (docs/ddi/runtime.md section 13); what functions 16 and 17 get and return was read from the VDD's own code in the guest's memory (0xC025DB1C), not from a document; the trap services switch a full-screen VM's 3D4h/3D5h traps on and off; `VDD_Takeover_VGA_Port` (13h) was used for 3DAh for a day (it returned 0xC025DBB4; flags and EDI are its routines' inputs) and is not used now |
