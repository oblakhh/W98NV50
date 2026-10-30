/*
 * win9x_vxd.c - OS layer for nv50core.vxd (Open Watcom, 32-bit flat, ring 0).
 *
 * NOT YET IMPLEMENTED. Phase 2 work. Each function maps onto a VMM or
 * VPICD service; the mapping is written down here so the port is
 * mechanical when the Linux core is proven.
 *
 *   os_device_open      _PCI config via VPICD? No: use the VMM PCI services
 *                       (CONFIGMG / Configuration Manager: CM_Get_Alloc_Log_Conf
 *                       for the BARs the PnP enumerator assigned, or direct
 *                       port 0xCF8/0xCFC config access as vmdisp9x does).
 *   os_bar_map          _MapPhysToLinear(phys, size, 0). Result is in the
 *                       system arena: ring-3 readable in every process.
 *   os_pci_read32/write32  0xCF8/0xCFC, with the bus/dev/fn found at open.
 *   os_pinned_alloc     _PageAllocate(pages, PG_SYS, 0, 0, 0, 0, &phys,
 *                       PAGEFIXED | PAGEUSEALIGN | (contiguous ? PAGECONTIG : 0)).
 *                       Physical page list via _CopyPageTable for scatter-gather
 *                       into the GPU page table.
 *   os_malloc           _HeapAllocate(size, HEAPZEROINIT) / _HeapFree.
 *   os_irq_hook         VPICD_Virtualize_IRQ with a VPICD_IRQ_Descriptor; the
 *                       Hw_Int_Proc calls fn, then VPICD_Phys_EOI. IRQ number
 *                       from PCI config 0x3C.
 *   os_lock/os_unlock   pushfd; cli on entry, popfd on exit, with the saved
 *                       flags on a small per-CPU stack (nesting; the core's
 *                       lock is recursive). The VPICD Hw_Int_Proc runs with
 *                       interrupts off, so it can never preempt a holder;
 *                       its own os_lock is then a no-op save/restore. Keep
 *                       held sections short (no Time_Slice_Sleep inside:
 *                       os_sleep_us must spin while the lock is held).
 *   os_time_us          Get_System_Time (ms) refined with the PIT or TSC (rdtsc
 *                       calibrated once at open; the i3/i5 TSCs are invariant).
 *   os_sleep_us         Time_Slice_Sleep for >= 1 ms when not in an interrupt,
 *                       else spin on os_time_us.
 *   os_int10            Exec_Int(0x10) in the System VM via Begin_Nest_V86_Exec,
 *                       with a low-memory buffer from _Allocate_Global_V86_Data_Area.
 *   os_log              Direct COM1 I/O: 0x3F8 data, 0x3FD status bit 5; 115200 8N1,
 *                       set up once at open (see vxd/serial.c).
 *   os_panic            log, then `cli; hlt` loop so the serial log is complete.
 *
 * Build: vxd/makefile compiles this file with -bt=windows -3s -s -zl.
 */
#include "os/os.h"

#if defined(__WATCOMC__) && !defined(NV50_HOST_LINUX)
#error "win9x_vxd.c is not implemented yet (phase 2); see the mapping table in this file"
#endif
