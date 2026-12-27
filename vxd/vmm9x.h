/* SPDX-License-Identifier: MIT */
/*
 * vmm9x.h - the part of the Windows 9x VMM interface nv50core.vxd uses.
 *
 * Written for W98NV50 (MIT); nothing copied. Names follow the DDK's so
 * the documentation can be searched; values and layouts are interface
 * facts, checked as listed in vxd/SOURCES.md. Open Watcom wcc386 only
 * (pragma aux, naked functions, inline assembly).
 *
 * A VxD calls another VxD with `int 20h` followed by a dword: service
 * number in the low word, device id in the high word. VMM patches the six
 * bytes into an indirect call on first use. With bit 15 of the service
 * number set it becomes an indirect jump instead, which is how the
 * C-convention services (arguments on the stack, result in EAX/EDX) are
 * wrapped: a naked function whose only content is the dynalink.
 */
#ifndef NV50_VMM9X_H
#define NV50_VMM9X_H

#include "nv50core/types.h"

/* ------------------------------------------------------------ device ids */
#define VXD_ID_UNDEFINED   0x0000u
#define VXD_ID_VMM         0x0001u
#define VXD_ID_VPICD       0x0003u
#define VXD_ID_VDD         0x000Au      /* the display's VDD (RBIL table 01273) */
#define VXD_ID_VWIN32      0x002Au      /* VWIN32.VXD (RBIL table 01293) */
#define VXD_ID_MTRR        0x004Au      /* MTRR.VXD (RBIL table 01309) */

/* ------------------------------------------------------------ VMM services
 * Numbers: RBIL table 01265 (INT 20h, VxD 0001h); vxd/SOURCES.md. */
#define VMM_Get_Cur_VM_Handle     0x0001
#define VMM_Get_Sys_VM_Handle     0x0003
#define VMM_Get_System_Time       0x003F
#define VMM__HeapAllocate         0x004F
#define VMM__HeapFree             0x0051
#define VMM__PageAllocate         0x0053
#define VMM__PageFree             0x0055
#define VMM__CopyPageTable        0x0061
#define VMM__MapPhysToLinear      0x006C
#define VMM__SelectorMapFlat      0x006E
#define VMM__GetDescriptor        0x007B
#define VMM__RegOpenKey           0x0148
#define VMM__RegCloseKey          0x0149
#define VMM__RegCreateKey         0x014A
#define VMM__RegQueryValueEx      0x0151
#define VMM__RegSetValueEx        0x0152
#define VMM__RegFlushKey          0x0155

/* _HeapAllocate flags */
#define HEAPZEROINIT       0x00000001u
/* _PageAllocate page types and flags */
#define PG_SYS             1u
#define PAGEZEROINIT       0x00000001u
#define PAGEUSEALIGN       0x00000002u
#define PAGECONTIG         0x00000004u
#define PAGEFIXED          0x00000008u

/* ------------------------------------------------------------ DDB
 * Device Descriptor Block: what VMM finds through the module's ordinal-1
 * export. 0x50 bytes; the Windows 95 extension (DDB_Win32_Service_Table
 * onwards) is marked by the 'Prev' signature and DDB_Size. */
#define DDB_SDK_VERSION_95   0x0400u
#define UNDEFINED_INIT_ORDER 0x80000000u
#define DDB_SIG_PREV         0x50726576u   /* 'Prev' as a little-endian dword: "verP" in the file */
#define DDB_SIG_RSV1         0x52737631u   /* 'Rsv1' */
#define DDB_SIG_RSV2         0x52737632u
#define DDB_SIG_RSV3         0x52737633u

#pragma pack(push, 1)
struct vxd_ddb {
    u32 next;                 /* 0x00 VMM's list link, 0 in the file */
    u16 sdk_version;          /* 0x04 */
    u16 device_id;            /* 0x06 needed for an INT 2Fh AX=1684h API entry; 0 = none */
    u8  major_version;        /* 0x08 */
    u8  minor_version;        /* 0x09 */
    u16 flags;                /* 0x0A VMM's, 0 */
    char name[8];             /* 0x0C blank-padded, upper case */
    u32 init_order;           /* 0x14 */
    u32 control_proc;         /* 0x18 register interface, see vxd/main.c */
    u32 v86_api_proc;         /* 0x1C */
    u32 pm_api_proc;          /* 0x20 */
    u32 v86_api_csip;         /* 0x24 */
    u32 pm_api_csip;          /* 0x28 */
    u32 reference_data;       /* 0x2C */
    u32 service_table;        /* 0x30 */
    u32 service_count;        /* 0x34 */
    u32 win32_service_table;  /* 0x38 */
    u32 prev;                 /* 0x3C DDB_SIG_PREV */
    u32 size;                 /* 0x40 sizeof(struct vxd_ddb) */
    u32 reserved[3];          /* 0x44 DDB_SIG_RSV1..3 */
};
#pragma pack(pop)
typedef char vmm9x_ddb_size_check[sizeof(struct vxd_ddb) == 0x50 ? 1 : -1];

/* ------------------------------------------------------------ control messages
 * EAX of the control procedure. Only the ones nv50core.vxd handles or
 * logs; numbers in vxd/SOURCES.md. */
#define SYS_CRITICAL_INIT        0x00
#define DEVICE_INIT              0x01
#define INIT_COMPLETE            0x02
#define SYS_VM_INIT              0x03
#define SYS_VM_TERMINATE         0x04
#define SYSTEM_EXIT              0x05
#define SYS_CRITICAL_EXIT        0x06
#define VM_NOT_EXECUTEABLE       0x0B   /* EBX = a VM that will run no more */
#define DEVICE_REBOOT_NOTIFY     0x17   /* a restart: sent instead of System_Exit, interrupts on */
#define CRIT_REBOOT_NOTIFY       0x18   /* the same, interrupts off */
#define SYS_DYNAMIC_DEVICE_INIT  0x1B
#define SYS_DYNAMIC_DEVICE_EXIT  0x1C
#define W32_DEVICEIOCONTROL      0x23
#define CREATE_PROCESS           0x33
#define DESTROY_PROCESS          0x34

/* ------------------------------------------------------------ W32_DEVICEIOCONTROL
 * ESI points at this block (VWIN32 fills it from the caller's
 * DeviceIoControl). The buffers are the caller's linear addresses, valid
 * in the caller's context, which is where the message arrives. */
struct dioc_params {
    u32 internal1;            /* 0x00 client register structure */
    u32 vm_handle;            /* 0x04 */
    u32 internal2;            /* 0x08 DDB */
    u32 io_control_code;      /* 0x0C dwIoControlCode */
    u32 in_buf;               /* 0x10 lpvInBuffer */
    u32 in_size;              /* 0x14 cbInBuffer */
    u32 out_buf;              /* 0x18 lpvOutBuffer */
    u32 out_size;             /* 0x1C cbOutBuffer */
    u32 bytes_returned;       /* 0x20 lpcbBytesReturned (may be 0) */
    u32 overlapped;           /* 0x24 lpoOverlapped */
    u32 device_handle;        /* 0x28 hDevice */
    u32 process_tag;          /* 0x2C tagProcess */
};
typedef char vmm9x_dioc_size_check[sizeof(struct dioc_params) == 0x30 ? 1 : -1];

#define DIOC_OPEN          0x00000000u   /* CreateFile; also DIOC_GETVERSION */
#define DIOC_CLOSEHANDLE   0xFFFFFFFFu   /* CloseHandle */

/* Win32 error codes a W32_DEVICEIOCONTROL handler returns in EAX
 * (GetLastError in the caller). */
#define ERROR_INVALID_FUNCTION   1u
#define ERROR_NOT_ENOUGH_MEMORY  8u
#define ERROR_INVALID_DATA       13u      /* NV50_ERR_RANGE (API 9): the primary screen cannot take the mode */
#define ERROR_GEN_FAILURE        31u
#define ERROR_NOT_SUPPORTED      50u
#define ERROR_INVALID_PARAMETER  87u
#define ERROR_INSUFFICIENT_BUFFER 122u
#define ERROR_TIMEOUT            1460u

/* ------------------------------------------------------------ client registers
 * A V86/PM API procedure gets EBP pointing at the caller's saved registers
 * (VMM's client register structure); results go back by changing them. */
struct client_regs {
    u32 edi, esi, ebp, reserved0;   /* 0x00 */
    u32 ebx, edx, ecx, eax;         /* 0x10 */
    u32 error, eip;                 /* 0x20 */
    u16 cs, pad1;                   /* 0x28 */
    u32 eflags, esp;                /* 0x2C */
    u16 ss, pad2, es, pad3;         /* 0x34 */
    u16 ds, pad4, fs, pad5;         /* 0x3C */
    u16 gs, pad6;                   /* 0x44 */
};
typedef char vmm9x_crs_size_check[sizeof(struct client_regs) == 0x48 ? 1 : -1];
#define CLIENT_CF 0x00000001u

/* ------------------------------------------------------------ register services */
u32 vmm_get_sys_vm_handle(void);
#pragma aux vmm_get_sys_vm_handle = 0xCD 0x20 0x03 0x00 0x01 0x00 value [ebx] modify exact [ebx];
u32 vmm_get_cur_vm_handle(void);
#pragma aux vmm_get_cur_vm_handle = 0xCD 0x20 0x01 0x00 0x01 0x00 value [ebx] modify exact [ebx];
/* milliseconds since Windows started */
u32 vmm_get_system_time(void);
#pragma aux vmm_get_system_time = 0xCD 0x20 0x3F 0x00 0x01 0x00 value [eax] modify exact [eax];

/* Set_Global_Time_Out (VMM 003Ch): EAX = milliseconds, EDX = reference
 * data, ESI = callback; returns the time-out handle in ESI (0 if none).
 * Cancel_Time_Out (003Eh): ESI = handle. Numbers as in vmdisp9x's vmm.h
 * (reference only). The callback runs asynchronously (from the timer
 * interrupt's event processing) with ECX = lateness in ms and EDX = the
 * reference data; it may only use asynchronous services, which these
 * two are, and touches nothing but MMIO (vxd/main.c fan_tick). */
u32 vmm_set_global_time_out(u32 ms, u32 ref, void (*cb)(void));
#pragma aux vmm_set_global_time_out = 0xCD 0x20 0x3C 0x00 0x01 0x00 parm [eax] [edx] [esi] value [esi] modify exact [esi];
void vmm_cancel_time_out(u32 handle);
#pragma aux vmm_cancel_time_out = 0xCD 0x20 0x3E 0x00 0x01 0x00 parm [esi] modify exact [esi];

/* ------------------------------------------------------------ C-convention services
 * vxd/vmm9x.c: naked __cdecl functions that jump into VMM. */
u32 __cdecl vmm_heap_allocate(u32 bytes, u32 flags);
u32 __cdecl vmm_heap_free(u32 addr, u32 flags);
/* returns EDX:EAX = linear address : memory handle */
unsigned long long __cdecl vmm_page_allocate(u32 pages, u32 type, u32 vm, u32 align_mask,
                                             u32 min_phys, u32 max_phys, u32 *phys, u32 flags);
u32 __cdecl vmm_page_free(u32 handle, u32 flags);
/* the page-table entries of `pages` pages from linear page number `page`
 * on, copied to buf; 0 on failure */
u32 __cdecl vmm_copy_page_table(u32 page, u32 pages, u32 *buf, u32 flags);
/* 0xFFFFFFFF on failure */
u32 __cdecl vmm_map_phys_to_linear(u32 phys, u32 bytes, u32 flags);
/* linear base of a selector in that VM's GDT/LDT, 0xFFFFFFFF on failure */
u32 __cdecl vmm_selector_map_flat(u32 vm, u32 selector, u32 flags);
/* the selector's descriptor in that VM's GDT/LDT as EDX:EAX (the high
 * and low dwords of its 8 bytes), 0 for an invalid selector */
unsigned long long __cdecl vmm_get_descriptor(u32 selector, u32 vm, u32 flags);

/* The registry for VxDs (VMM 0148h-0155h, RBIL table 01265): the Win32
 * registry calls of the same names, with the same arguments and results
 * (ERROR_SUCCESS 0 or a Win32 error code); keys are u32 handles, the
 * predefined roots as in Win32. Task time only (an ioctl, a control
 * message), never from a time-out or an interrupt. vxd/registry.c. */
#define VMM_HKEY_LOCAL_MACHINE   0x80000002u
#define VMM_REG_DWORD            4u
u32 __cdecl vmm_reg_open_key(u32 key, const char *sub, u32 *out);
u32 __cdecl vmm_reg_create_key(u32 key, const char *sub, u32 *out);
u32 __cdecl vmm_reg_close_key(u32 key);
u32 __cdecl vmm_reg_query_value_ex(u32 key, const char *name, u32 *reserved, u32 *type, void *data, u32 *size);
u32 __cdecl vmm_reg_set_value_ex(u32 key, const char *name, u32 reserved, u32 type, const void *data, u32 size);
u32 __cdecl vmm_reg_flush_key(u32 key);

/* ------------------------------------------------------------ VPICD
 * Register-interface services of VxD 0003h (RBIL table 01266): 0001h
 * Virtualize_IRQ (EDI = descriptor; EAX = IRQ handle, carry on failure),
 * 0004h Phys_EOI, 0009h Physically_Unmask, 0011h Force_Default_Behavior
 * (EAX = IRQ handle). The descriptor (VPICD_IRQ_Descriptor, 0x24 bytes)
 * and option bits as the DDK names them; cross-checked against vmdisp9x's
 * vpicd.h (reference only). The hardware interrupt procedure is entered
 * with EAX = IRQ handle and EBX = the current VM and returns with carry
 * set when the interrupt was not its device's (shared line). */
struct vpicd_irq_descriptor {
    u16 irq_number;
    u16 options;
    u32 hw_int_proc;
    u32 virt_int_proc;
    u32 eoi_proc;
    u32 mask_change_proc;
    u32 iret_proc;
    u32 iret_time_out;
    u32 hw_int_ref;
};
#define VPICD_OPT_READ_HW_IRR   0x0001u
#define VPICD_OPT_CAN_SHARE     0x0002u
u32 vpicd_virtualize_irq(struct vpicd_irq_descriptor *vid);     /* 0 on failure */
#pragma aux vpicd_virtualize_irq = 0xCD 0x20 0x01 0x00 0x03 0x00 /* int 20h; VPICD_Virtualize_IRQ */ \
    0x73 0x02                                       /* jnc +2 */ \
    0x33 0xC0                                       /* xor eax, eax */ \
    parm [edi] value [eax] modify exact [eax ecx edx];
void vpicd_phys_eoi(u32 handle);
#pragma aux vpicd_phys_eoi = 0xCD 0x20 0x04 0x00 0x03 0x00 parm [eax] modify exact [eax ecx edx];
void vpicd_physically_unmask(u32 handle);
#pragma aux vpicd_physically_unmask = 0xCD 0x20 0x09 0x00 0x03 0x00 parm [eax] modify exact [eax ecx edx];
void vpicd_force_default_behavior(u32 handle);
#pragma aux vpicd_force_default_behavior = 0xCD 0x20 0x11 0x00 0x03 0x00 parm [eax] modify exact [eax ecx edx];

/* ------------------------------------------------------------ the mini-VDD interface
 * The VDD's table of mini-VDD entry points (VDD service 0Eh
 * Get_Mini_Dispatch_Table: EDI = the table, ECX = its entries) by
 * function number; minivdd.c has the ones served and how they are called.
 * Numbers: interface facts, as in vmdisp9x's vxd_vdd.h (reference only);
 * vxd/SOURCES.md. */
#define MINIVDD_PRE_HIRES_TO_VGA           4u
#define MINIVDD_POST_HIRES_TO_VGA          5u
#define MINIVDD_PRE_VGA_TO_HIRES           6u
#define MINIVDD_POST_VGA_TO_HIRES          7u
#define MINIVDD_RESTORE_REGISTERS          9u
#define MINIVDD_ENABLE_TRAPS               13u
#define MINIVDD_DISABLE_TRAPS              14u
#define MINIVDD_VIRTUALIZE_CRTC_IN          16u
#define MINIVDD_VIRTUALIZE_CRTC_OUT         17u
#define MINIVDD_PRE_HIRES_SAVE_RESTORE     39u
#define MINIVDD_POST_HIRES_SAVE_RESTORE    40u
#define MINIVDD_VESA_SUPPORT               41u     /* before the VBIOS runs a VBE call */
#define MINIVDD_CHECK_SCREEN_SWITCH_OK     43u
#define MINIVDD_VESA_CALL_POST_PROCESSING  47u     /* after it */
#define MINIVDD_PRE_INT_10_MODE_SET        48u
#define MINIVDD_NFUNC_40                   49u     /* the table of Windows 95 */
#define MINIVDD_NFUNC                      62u     /* the table of Windows 98 */


/* ------------------------------------------------------------ MTRR.VXD
 * Service 0 Get_Version (RBIL 01309; carry set when the VxD is not
 * loaded, as for any VxD's service 0), service 1
 * MTRRSetPhysicalCacheTypeRange(phys_lo, phys_hi, bytes, type), stdcall
 * (as vmdisp9x's vxd_mtrr.c calls it); type 2 = MTRR_FRAMEBUFFERCACHED,
 * write-combining. vxd/vmm9x.c. */
#define MTRR_FRAMEBUFFERCACHED   2u
u32 __cdecl mtrr_get_version(void);     /* 0: MTRR.VXD not loaded */
u32 __stdcall mtrr_set_physical_cache_type_range(u32 phys_lo, u32 phys_hi, u32 bytes, u32 type);

/* ------------------------------------------------------------ VWIN32
 * Service 000Dh VWIN32_GetCurrentProcessHandle (RBIL table 01293, names
 * only): EAX = the ring-0 handle of the Win32 process whose thread runs
 * now (the register read off the VM's log, vxd/SOURCES.md). Register
 * interface, no arguments; the wrapper keeps every other register itself,
 * so nothing depends on which ones the service uses. Task time only.
 * vxd/vmm9x.c; how the value relates to a pid: vxd/process.c. */
u32 __cdecl vwin32_current_process(void);

/* ------------------------------------------------------------ CPU */
u32 cpu_save_flags_cli(void);
#pragma aux cpu_save_flags_cli = "pushfd" "cli" "pop eax" value [eax] modify exact [eax];
void cpu_restore_flags(u32 f);
#pragma aux cpu_restore_flags = "push eax" "popfd" parm [eax] modify exact [];
unsigned long long cpu_rdtsc(void);
#pragma aux cpu_rdtsc = 0x0F 0x31 value [edx eax] modify exact [edx eax];
void cpu_halt_forever(void);
#pragma aux cpu_halt_forever = "cli" "L1: hlt" "jmp L1" aborts;

u8 io_in8(u16 port);
#pragma aux io_in8 = "in al, dx" parm [dx] value [al] modify exact [al];
void io_out8(u16 port, u8 v);
#pragma aux io_out8 = "out dx, al" parm [dx] [al] modify exact [];
u32 io_in32(u16 port);
#pragma aux io_in32 = "in eax, dx" parm [dx] value [eax] modify exact [eax];
void io_out32(u16 port, u32 v);
#pragma aux io_out32 = "out dx, eax" parm [dx] [eax] modify exact [];

#endif /* NV50_VMM9X_H */
