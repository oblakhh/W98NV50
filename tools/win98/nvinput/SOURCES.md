# nvinput.vxd provenance

`nvinput.c` and `nvinput.h` were written for nvlegacy (MIT); no DDK
header or sample was copied, and no proprietary header is in the
repository. It includes `vxd/vmm9x.h` (DDB layout, DIOCParams, control
message numbers, `Get_Sys_VM_Handle`, `Get_System_Time`, port I/O), whose
own provenance is `vxd/SOURCES.md`. Names follow the DDK so its
documentation can be searched; numbers and register conventions are
interface facts, taken from:

| Tag | What |
| --- | --- |
| RBIL | Ralf Brown's Interrupt List r61, `ref/rbil/INTERRUP.F`: INT 20h tables 01265 (VMM), 01275 (VMD/VMOUSE, VxD 000Ch), 01276 (VKD, VxD 000Dh). Service numbers and names only, no registers. |
| DDK31 | Windows 3.1 DDK "Virtual Devices" reference (vdag31qh.hlp), as published at https://dos-help.soulsphere.org/vdag31qh.hlp/ (page `VKD_Force_Keys.html`; `Out_Debug_String.html`). Read 2026-11-13. |
| DDK95 | Windows 95 DDK reference, as mirrored at https://techshelps.github.io/MSDN/WIN95DDK/HTML/ : `S2A4F.HTM` VMD_Post_Pointer_Message, `S2A4E.HTM` VMD_Post_Absolute_Pointer_Message, `S2A4D.HTM` VMD_Manipulate_Pointer_Message, `S2A4B.HTM` Mouse_Instance, `S2A69.HTM` (mouse interrupts), `S2A3E.HTM` Mouse_Event; MSDN KB Q139292 (`techshelps.github.io/MSDN/KB/Source/win32ddk/q139292.htm`) on VMD_Post_Absolute_Pointer_Message. VMM_GetDDBList as summarised from the same reference. Read 2026-11-13. |
| VM | the Win98 SE guest: nvinput's own log lines (`C:\NVAGENT.LOG`, port 0xE9) and what arrives (tools/win98/inputtest). |

| Item | RBIL | DDK31 | DDK95 | VM |
| --- | --- | --- | --- | --- |
| VKD id 000Dh, service 0007h `VKD_Force_Keys`: ESI = scan codes, ECX = count; carry = VKD's buffer overflowed, then ECX = codes that did not fit; uses flags; keys go to the focus VM | number, "force keys" | registers, carry, ECX | KB Q169588: "force scan codes into the keyboard buffer", focus VM | yes, 2026-11-13: Notepad text exact, Ctrl+Alt+Del opens Close Program, inputtest's DirectInput keyboard sees the keys (not keybd_event's), Motorhead's menu reacts. ECX comes back unchanged (= count) with carry clear |
| VMD id 000Ch, service 0003h `VMD_Post_Pointer_Message`: ESI = delta x, EDI = delta y (mickeys), AL = buttons, EDX = MOUSE_INSTANCE; carry clear | number, name | — | registers, EDX | yes, 2026-11-13: DirectInput sees dx 40 dy 0 for a 40,0 packet; positive dy moves the cursor down |
| AL button bits: bit 5 button 1 (left), bit 3 button 2 (right), bit 4 button 3 (middle), bit 2 button 4 | — | — | S2A4F, S2A69 (agree with each other) | **different**, 2026-11-13 (inputtest, DirectInput mouse): 0x20 left, 0x10 right, 0x08 middle, 0x04 button 4; nvinput.c uses the measured bits; a desktop right click opens the context menu |
| service 000Bh `VMD_Post_Absolute_Pointer_Message`: ESI = x, EDI = y (0..65535 assumed, as Mouse_Event's SF_ABSOLUTE), AL = buttons; no-op outside the system VM | number, name, "last service for Windows95 SP1" | — | registers (range not stated); Q139292: Win95's did not call USER's Mouse_Event correctly | yes, 2026-11-13: 0..65535 lands exactly on 100,100, the four corners and 512,384 at 1024x768 |
| `Mouse_Instance` 40 bytes, MI_Flags first; we pass a zeroed 64-byte block | — | — | S2A4B | works with the zeroed block, 2026-11-13 |
| VMM service 013Fh `VMM_GetDDBList`: EAX = first DDB; the list is linked through DDB_Next (offset 0), 0 at the end | number, "get start of VxD chain" | — | yes | yes, 2026-11-13: VMM's DDB first, 86 devices, VKD and VMOUSE found |
| service 0 (Get_Version) of a device that is not loaded returns with carry set | — | — | — | yes for MTRR.VXD (vxd/SOURCES.md) |
| `Out_Debug_String` (VMM 00C2h) does nothing in the retail VMM, so it is not used | number | "no effect in the retail version" | — | — |

How each unverified convention is guarded is in `nvinput.c`'s header
comment and tools/remote/README.md ("Input through nvinput.vxd"), with
the VM test that settles it. Fill the VM column from the test's log lines
and date it.
