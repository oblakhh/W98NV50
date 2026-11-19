/* SPDX-License-Identifier: MIT */
/*
 * minivdd.c - nv50core.vxd as the display's mini-VDD
 * (docs/plans/minivdd-plan.md).
 *
 * Windows' VDD (VxD 000Ah) loads the VxD the display's registry key names
 * as `minivdd` and offers it a table of entry points it calls around the
 * things it does to the display: VDD_Get_Mini_Dispatch_Table (service
 * 0Eh) returns the table in EDI and its number of entries in ECX, and an
 * entry left 0 is not called. Each entry is called with EBX = the VM and
 * EBP = its client registers, the rest per function; it keeps every
 * register. The function numbers are the interface's (vmm9x.h MINIVDD_*,
 * vxd/SOURCES.md).
 *
 * What is served (docs/ddi/runtime.md section 13 has when each comes):
 *  - PRE_HIRES_TO_VGA: the VDD is about to let a VM's INT 10h take the
 *    display from Windows' desktop (a full-screen DOS box). The display is
 *    reported lost (nv50_screen_lost: OpenGL's swaps stop), the second
 *    screen is prepared for the VBIOS's mode set (DosSecond: its output
 *    onto head 0, so both screens show the DOS program, or head 1 off) and
 *    the engine is released as MODE_RELEASE does, before the VBIOS takes
 *    the channel instead of 0.1 to 0.4 s after it. nv50.drv's release from
 *    SwitchToBgnd then finds it done.
 *  - VIRTUALIZE_CRTC_OUT and _IN, with VESA_CALL_POST_PROCESSING and
 *    PRE_INT_10_MODE_SET to know a VM's VBE mode: a DOS program's display
 *    start written as one (DosFlip, below).
 *  - POST_HIRES_TO_VGA, PRE_VGA_TO_HIRES, POST_VGA_TO_HIRES: one line with
 *    who drives which output. The way back needs nothing here (nv50.drv's
 *    RestoreDesktopMode sets the mode).
 *
 * The switches, DWORDs under HKLM\Software\nvlegacy\nv50:
 *   MiniVDD    0 = nothing is registered (the driver as it was before),
 *              1 = registered (the default); read at Init_Complete.
 *   DosSecond  a second screen in a DOS box: 1 the same picture (the
 *              default), 0 dark.
 *   DosFlip    1 the display start written as one (the default), 0 the
 *              VBIOS's three writes.
 *   DosRetrace 1 port 3DAh's retrace bit lasts 16 lines in such
 *              a program (the default; needs DosFlip), 0 the card's. The
 *              port is taken over from the VDD at Init_Complete unless
 *              this or DosFlip is 0 then.
 * DosSecond, DosFlip and DosRetrace are read again at every MODE_SET.
 * Registered only at a boot load (Init_Complete arrives), never when a
 * tool loaded the VxD beside another display driver.
 */
#include "vxd.h"
#include "vxdlog.h"
#include "disp/disp.h"
#include "hw/nv50_regs_extra.h"

static struct vxd_state *mv_vxd;
static u32 *mv_table;
static u32 mv_count;
static u32 mv_calls[MINIVDD_NFUNC];
static u32 mv_second = NV50_DOS2ND_SAME;    /* DosSecond */
static nv_bool mv_switches_logged;
static u32 mv_crtc_vm, mv_memc_vm;   /* VDD_Get_VM_Info: EDI, ESI */

/* VDD_Get_Version (service 0): carry when there is no VDD */
__declspec(naked) static u32 __cdecl vdd_version(void)
{
    _asm {
        push    ebx
        push    esi
        push    edi
        xor     eax, eax
        int     20h
        dw      0x0000
        dw      0x000A
        jnc     ok
        xor     eax, eax
        dec     eax
    ok:
        pop     edi
        pop     esi
        pop     ebx
        ret
    }
}

__declspec(naked) static void __cdecl vdd_get_table(void)
{
    _asm {
        pushad
        xor     edi, edi
        xor     ecx, ecx
        int     20h
        dw      0x000E
        dw      0x000A
        mov     mv_table, edi
        mov     mv_count, ecx
        popad
        ret
    }
}

/* VDD_Get_VM_Info (service 10h): EDI = the VM that owns the CRTC, ESI =
 * the VM that owns the video memory (as the VDD names them) */
__declspec(naked) static void __cdecl vdd_get_vm_info(void)
{
    _asm {
        pushad
        xor     edi, edi
        xor     esi, esi
        int     20h
        dw      0x0010
        dw      0x000A
        mov     mv_crtc_vm, edi
        mov     mv_memc_vm, esi
        popad
        ret
    }
}

static const char *fn_name(u32 fn)
{
    switch (fn) {
    case MINIVDD_PRE_HIRES_TO_VGA:          return "PRE_HIRES_TO_VGA";
    case MINIVDD_POST_HIRES_TO_VGA:         return "POST_HIRES_TO_VGA";
    case MINIVDD_PRE_VGA_TO_HIRES:          return "PRE_VGA_TO_HIRES";
    case MINIVDD_POST_VGA_TO_HIRES:         return "POST_VGA_TO_HIRES";
    case MINIVDD_RESTORE_REGISTERS:         return "RESTORE_REGISTERS";
    case MINIVDD_ENABLE_TRAPS:              return "ENABLE_TRAPS";
    case MINIVDD_DISABLE_TRAPS:             return "DISABLE_TRAPS";
    case MINIVDD_POST_HIRES_SAVE_RESTORE:   return "POST_HIRES_SAVE_RESTORE";
    case MINIVDD_VESA_CALL_POST_PROCESSING: return "VESA_CALL_POST_PROCESSING";
    case MINIVDD_PRE_INT_10_MODE_SET:       return "PRE_INT_10_MODE_SET";
    default:                                return "?";
    }
}

/* how many calls of a function are logged in full: the rest are counted
 * (a DOS program's page flips come as VESA calls, thousands a second) */
#define MV_LOG_CALLS 4u

static void mv_log(u32 fn, u32 vm, const struct client_regs *r, u32 eax, u32 ecx, u32 edx)
{
    struct nv50_core *c = &mv_vxd->core;
    u32 n = mv_calls[fn]++;
    if ((fn < MINIVDD_PRE_HIRES_TO_VGA || fn > MINIVDD_POST_VGA_TO_HIRES) && n >= MV_LOG_CALLS && (n & (n - 1)))
        return;                                         /* the four switch calls always; the others' 8th, 16th, ... */
    vdd_get_vm_info();
    os_info("minivdd: %s #%u at %u ms: vm %08x%s (crtc owner %08x, memc %08x) eax %08x ecx %08x edx %08x client ax %04x bx %04x; "
            "0x6194e8 %08x 0x610200 %08x head0 total %08x", fn_name(fn), n + 1, vxd_log_ms(), vm,
            vm == vmm_get_sys_vm_handle() ? " (system)" : "", mv_crtc_vm, mv_memc_vm, eax, ecx, edx,
            r ? r->eax & 0xffffu : 0, r ? r->ebx & 0xffffu : 0,
            mv_vxd->open ? nv_rd32(c, 0x6194e8) : 0, mv_vxd->open ? nv_rd32(c, 0x610200) : 0,
            mv_vxd->open ? nv_rd32(c, 0x610af8) : 0);
}

/* Who drives what, at the four switch calls: the armed owners of the DACs
 * (0x610b58 + 8n) and SORs (0x610b70 + 8n; bit 0 head 0, bit 1 head 1),
 * both heads' rasters and line counters. With the second screen's output
 * on head 0 after the VBIOS's mode set both screens show the DOS box. */
static void mv_log_outputs(u32 fn)
{
    struct nv50_core *c = &mv_vxd->core;
    if (!mv_vxd->open) return;
    os_info("minivdd: %s: DAC %08x %08x %08x SOR %08x %08x; head 0 total %08x clock %08x line %u, head 1 total %08x clock %08x "
            "line %u", fn_name(fn), nv_rd32(c, 0x610b58), nv_rd32(c, 0x610b60), nv_rd32(c, 0x610b68), nv_rd32(c, 0x610b70),
            nv_rd32(c, 0x610b78), nv_rd32(c, 0x610af8), nv_rd32(c, 0x610ad0), nv_rd32(c, 0x616340) & 0xffffu,
            nv_rd32(c, 0x61103c), nv_rd32(c, 0x611014), nv_rd32(c, 0x616b40) & 0xffffu);
}

/* ---------------------------------------------------------------- the display start, written as one (DosFlip)
 * docs/plans/minivdd-plan.md 3.3. The VBIOS's Set Display Start (INT 10h
 * 4F07h in the DOS VM, or the protected-mode interface's copy of the same
 * code in the program) writes the start as three byte registers through
 * ports 3D4h/3D5h, CR0C and CR0D first and CR35 last, and the display
 * takes whatever they hold when its line counter reaches the picture's
 * height: a frame from a mixed address about once in 4000 unsynchronised
 * flips (docs/hw/display.md "Release and DOS boxes", 2026-11-18).
 *
 * The VDD's handler of port 3D5h calls VIRTUALIZE_CRTC_OUT (function 17)
 * for every trapped write with AL = the data and ECX = the index the VM
 * selected, and does nothing more when it returns carry; a trapped read
 * that it would answer from its copy goes to VIRTUALIZE_CRTC_IN (16), AL
 * = the answer with carry (read from the VDD's code, docs/ddi/runtime.md
 * section 13). The VDD does not trap a full-screen VM's CRTC ports, so
 * the trap is switched on here (Enable_Local_Trapping, 3D4h for the VDD's
 * copy of the index and 3D5h), only in a VM that has set a VBE mode, from
 * its 4F02h to its next AH=00h mode set. In that VM, while it owns the
 * CRTC: a write to CR0C or CR0D is held, the write to CR35 writes all
 * three with interrupts off and not across the line on which the display
 * takes the start; every other register is written at once. Held bytes
 * wait for CR35 however long the VM is off the CPU; only a VM that runs
 * on without writing it gets them written by a time-out (nv50vxd_flip_
 * flush), and after three of those in a row its low bytes are written at
 * once (a program that scrolls with the VGA's two registers alone). */
#define FLIP_POLL_MS    10u         /* the time-out that looks at held bytes */
#define FLIP_HOLD_RUN_MS 30u        /* held bytes are written when the VM has run this long without writing CR35 */
#define RETRACE_LINES   16u         /* port 3DAh's retrace bit, from the line the start is taken on */
#define FLIP_LOWONLY    3u          /* that many times in a row with no CR35 between: a program of CR0C/CR0D alone */
#define FLIP_TRACE      96u

static u32 mv_flip;                 /* DosFlip */
static u32 mv_flip_vm;              /* the VM whose CRTC ports are trapped; 0: none */
static u32 mv_pend;                 /* held: bit 0 CR0C, bit 1 CR0D */
static u8  mv_held[2];
static nv_bool mv_lowonly;
static u64 mv_hold_us;              /* the last held write */
static u32 mv_hold_run;             /* the VM's execution time at the first held write */
static u32 mv_low_seen, mv_tri_row; /* while written at once: low bytes seen, CR35 after them in a row */
static u32 mv_low_row;              /* held bytes written late, in a row with no CR35 */
static u32 mv_gap_max;              /* the longest CR0C/CR0D -> CR35, us */
static u64 mv_last_commit;
/* where the starts were written: head 0's line counter at the CR35 write
 * by raster region, and the time from one start to the next */
#define FLIP_LINES 6u
#define FLIP_GAPS  7u
static u32 mv_h_line[FLIP_LINES], mv_h_gap[FLIP_GAPS];
static u32 mv_sync_end, mv_first, mv_total;
static u32 mv_n_4f07[3];            /* INT 10h 4F07h calls: BL=00h, BL=80h, other */
/* port 3DAh (DosRetrace) */
static u32 mv_retrace, mv_old_3da, mv_n_3da, mv_n_3da_wide;
static u32 mv_3da_lo, mv_3da_hi, mv_3da_h[16];
static u32 mv_tk_ecx;
static u32 mv_exec_ms;
static u32 mv_flush_to;
static u32 mv_take[2];              /* head 0's lines before which a commit waits (the line counter's value) */
static u32 mv_n_traps, mv_n_commit, mv_n_guard, mv_n_flush, mv_n_arm;
static u32 mv_trace[FLIP_TRACE], mv_trace_n;
static nv_bool mv_trace_logged, mv_trace_on;
static u32 mv_n_first;

/* Enable_Local_Trapping (VMM 0098h) / Disable_Local_Trapping (009Ah):
 * EBX = the VM, EDX = the port */
__declspec(naked) static void __cdecl vmm_trap_on(u32 vm, u32 port)
{
    (void)vm; (void)port;
    _asm {
        pushad
        mov     ebx, [esp + 36]
        mov     edx, [esp + 40]
        int     20h
        dw      0x0098
        dw      0x0001
        popad
        ret
    }
}

__declspec(naked) static void __cdecl vmm_trap_off(u32 vm, u32 port)
{
    (void)vm; (void)port;
    _asm {
        pushad
        mov     ebx, [esp + 36]
        mov     edx, [esp + 40]
        int     20h
        dw      0x009A
        dw      0x0001
        popad
        ret
    }
}

/* Get_VM_Exec_Time (VMM 0040h): EBX = the VM; EAX = the milliseconds it
 * has run */
__declspec(naked) static void __cdecl vmm_vm_exec_time(u32 vm)
{
    (void)vm;
    _asm {
        pushad
        mov     ebx, [esp + 36]
        int     20h
        dw      0x0040
        dw      0x0001
        mov     mv_exec_ms, eax
        popad
        ret
    }
}

/* VDD_Takeover_VGA_Port (VDD 13h): EDX = the port, ECX = the new routine;
 * returns the VDD's in ECX */
__declspec(naked) static void __cdecl vdd_takeover(u32 port, u32 handler)
{
    (void)port; (void)handler;
    _asm {
        pushad
        mov     edx, [esp + 36]
        mov     ecx, [esp + 40]
        int     20h
        dw      0x0013
        dw      0x000A
        mov     mv_tk_ecx, ecx
        popad
        ret
    }
}

static void flip_trace(u32 in, u32 index, u32 data)
{
    if (mv_trace_on && mv_trace_n < FLIP_TRACE) mv_trace[mv_trace_n++] = in << 31 | (index & 0xffu) << 8 | (data & 0xffu);
}

static void flip_trace_log(void)
{
    char line[200];
    u32 i, n = 0;
    static const char hex[] = "0123456789abcdef";
    if (mv_trace_logged || !mv_trace_n) return;
    mv_trace_logged = NV_TRUE;
    os_info("minivdd: flip: %u trapped CRTC accesses from the VM's fourth CR0C/CR0D write on (index=data written, index? "
            "read):", mv_trace_n);
    for (i = 0; i < mv_trace_n; i++) {
        u32 t = mv_trace[i];
        line[n++] = hex[(t >> 12) & 15u];
        line[n++] = hex[(t >> 8) & 15u];
        if (t >> 31) {
            line[n++] = '?';
        } else {
            line[n++] = '=';
            line[n++] = hex[(t >> 4) & 15u];
            line[n++] = hex[t & 15u];
        }
        line[n++] = ' ';
        if (n > 150 || i + 1 == mv_trace_n) {
            line[n] = 0;
            os_info("minivdd: flip:   %s", line);
            n = 0;
        }
    }
}

static void crtc_out(u32 idx, u32 v)
{
    io_out8(0x3d4, (u8)idx);
    io_out8(0x3d5, (u8)v);
}

/* One start written: how long CR35 came after the low bytes, where the
 * raster was (a program that waits for the retrace writes in the sync or
 * just after it), and how long after the start before (one frame is
 * 16.7 ms in the VBIOS's raster). */
static void flip_stats(u32 line)
{
    u64 now = os_time_us();
    u32 gap = (u32)(now - mv_hold_us), k, d;
    if (gap > mv_gap_max) mv_gap_max = gap;
    if (line <= mv_sync_end) k = 0;                                 /* the sync */
    else if (line < mv_first) k = 1;                                /* after it, before the picture */
    else if (line < mv_first + (mv_take[1] - mv_first) / 2u) k = 2; /* the picture's upper half */
    else if (line < mv_take[0]) k = 3;                              /* its lower half, before the start is taken */
    else if (line < mv_take[1]) k = 4;                              /* after that, to the blank */
    else k = 5;                                                     /* the blank before the sync */
    mv_h_line[k]++;
    if (mv_last_commit) {
        d = (u32)(now - mv_last_commit);
        k = d < 5000u ? 0 : d < 14000u ? 1 : d < 20000u ? 2 : d < 30000u ? 3 : d < 37000u ? 4 : d < 54000u ? 5 : 6;
        mv_h_gap[k]++;
    }
    mv_last_commit = now;
}

/* the three registers as one, interrupts off: not on the two lines before
 * the display takes the start (a line is 32 us in the VBIOS's raster, the
 * six port writes take a few) */
static void flip_commit(u32 cr35)
{
    struct nv50_core *c = &mv_vxd->core;
    u32 f = cpu_save_flags_cli(), line, n = 0, k;
    for (;;) {
        line = nv_rd32(c, 0x616340) & 0xffffu;
        for (k = 0; k < 2; k++) if (mv_take[k] && line + 2u >= mv_take[k] && line < mv_take[k]) break;
        if (k == 2 || ++n > 4000u) break;
    }
    if (n) mv_n_guard++;
    if (mv_pend & 2u) crtc_out(0x0d, mv_held[1]);
    if (mv_pend & 1u) crtc_out(0x0c, mv_held[0]);
    crtc_out(0x35, cr35);               /* last: the index the VM selected stays selected */
    mv_pend = 0;
    mv_low_row = 0;
    mv_n_commit++;
    cpu_restore_flags(f);
    flip_stats(line);
}

static void flush_timeout_entry(void);

static void flip_flush_arm(void)
{
    if (!mv_flush_to) mv_flush_to = vmm_set_global_time_out(FLIP_POLL_MS, 0, flush_timeout_entry);
}

/* The time-out while bytes are held. CR35 normally follows within
 * microseconds of the VM's own time; a VM that lost the CPU between the
 * writes (89 ms on the test PC while a game loaded, 2026-11-19) writes it
 * when it runs again, and until then nothing may go out: the low bytes
 * with the old CR35 are the frame from a wrong start. So the clock is the
 * VM's execution time: only a VM that has run FLIP_HOLD_RUN_MS without
 * writing CR35 gets its low bytes written, and only FLIP_LOWONLY of those
 * in a row with no CR35 between make it a program of the two VGA
 * registers alone, whose writes then go out at once. */
void __cdecl nv50vxd_flip_flush(void);
void __cdecl nv50vxd_flip_flush(void)
{
    u32 f, idx;
    mv_flush_to = 0;
    if (!mv_pend || !mv_flip_vm) return;
    vmm_vm_exec_time(mv_flip_vm);
    if (mv_exec_ms - mv_hold_run < FLIP_HOLD_RUN_MS) {
        flip_flush_arm();
        return;
    }
    vdd_get_vm_info();
    f = cpu_save_flags_cli();
    if (mv_crtc_vm == mv_flip_vm) {
        idx = io_in8(0x3d4);
        if (mv_pend & 2u) crtc_out(0x0d, mv_held[1]);
        if (mv_pend & 1u) crtc_out(0x0c, mv_held[0]);
        io_out8(0x3d4, (u8)idx);
    }
    mv_pend = 0;
    mv_n_flush++;
    mv_low_row++;
    cpu_restore_flags(f);
    if (mv_low_row >= FLIP_LOWONLY && !mv_lowonly) {
        mv_lowonly = NV_TRUE;
        os_warn("minivdd: flip: vm %08x wrote CR0C/CR0D %u times in a row with no CR35 in %u ms of its own time each: its "
                "low bytes are written at once from now on", mv_flip_vm, mv_low_row, FLIP_HOLD_RUN_MS);
    } else if (mv_n_flush <= 4u) {
        os_warn("minivdd: flip: vm %08x: CR0C/CR0D held with no CR35 in %u ms of the VM's own time: written late (%u in a row)",
                mv_flip_vm, FLIP_HOLD_RUN_MS, mv_low_row);
    }
}

__declspec(naked) static void flush_timeout_entry(void)
{
    _asm {
        pushad
        call    nv50vxd_flip_flush
        popad
        ret
    }
}

/* VIRTUALIZE_CRTC_OUT: 1 = written (or held) here, 0 = the VDD's */
u32 __cdecl nv50vxd_crtc_out(u32 vm, u32 index, u32 data);
u32 __cdecl nv50vxd_crtc_out(u32 vm, u32 index, u32 data)
{
    u32 r, f;
    index &= 0xffu;
    data &= 0xffu;
    r = index - 0x0cu;
    if (!mv_flip_vm || vm != mv_flip_vm) return 0;      /* another VM: the VDD's virtual CRTC */
    vdd_get_vm_info();
    if (mv_crtc_vm != vm) return 0;                     /* not on the display */
    mv_n_traps++;
    if (r < 2u && !mv_trace_on && mv_n_first++ >= 3u) mv_trace_on = NV_TRUE;   /* the trace: from the fourth flip on */
    flip_trace(0, index, data);
    if (r < 2u && !mv_lowonly) {
        if (!mv_pend) {
            vmm_vm_exec_time(vm);
            mv_hold_run = mv_exec_ms;
        }
        mv_held[r] = (u8)data;
        mv_pend |= 1u << r;
        mv_hold_us = os_time_us();
        flip_flush_arm();
        return 1;
    }
    if (index == 0x35u && mv_pend) {
        flip_commit(data);
        return 1;
    }
    /* written at once (a program of the low bytes alone): CR35 after the
     * low bytes again, FLIP_LOWONLY times in a row, and they are held again */
    if (mv_lowonly) {
        if (r < 2u) {
            if (mv_low_seen == 2u) mv_tri_row = 0;      /* low bytes again with no CR35 since */
            if (r == 1u) mv_low_seen = 2u; else if (!mv_low_seen) mv_low_seen = 1u;
        } else if (index == 0x35u && mv_low_seen) {
            mv_low_seen = 0;
            if (++mv_tri_row >= FLIP_LOWONLY) {
                mv_lowonly = NV_FALSE;
                mv_low_row = mv_tri_row = 0;
                os_info("minivdd: flip: vm %08x writes CR35 after CR0C/CR0D again: held until CR35 from now on", vm);
            }
        }
    }
    f = cpu_save_flags_cli();
    crtc_out(index, data);
    cpu_restore_flags(f);
    return 1;
}

/* VIRTUALIZE_CRTC_IN: bit 31 = answered here (the low byte), 0 = the VDD's */
u32 __cdecl nv50vxd_crtc_in(u32 vm, u32 index);
u32 __cdecl nv50vxd_crtc_in(u32 vm, u32 index)
{
    u32 r, f, v;
    index &= 0xffu;
    r = index - 0x0cu;
    if (!mv_flip_vm || vm != mv_flip_vm) return 0;
    vdd_get_vm_info();
    if (mv_crtc_vm != vm) return 0;
    mv_n_traps++;
    flip_trace(1, index, 0);
    if (r < 2u && (mv_pend & (1u << r))) return 0x80000000u | mv_held[r];
    f = cpu_save_flags_cli();
    io_out8(0x3d4, (u8)index);
    v = io_in8(0x3d5);
    cpu_restore_flags(f);
    return 0x80000000u | v;
}

/* The VDD's calls: AL = the data, EBX = the VM, ECX = the index, EDX =
 * the port; carry back = handled here. */
__declspec(naked) static void mv_e17(void)
{
    _asm {
        pushad
        push    eax
        push    ecx
        push    ebx
        call    nv50vxd_crtc_out
        add     esp, 12
        shr     eax, 1
        popad
        ret
    }
}

__declspec(naked) static void mv_e16(void)
{
    _asm {
        pushad
        push    ecx
        push    ebx
        call    nv50vxd_crtc_in
        add     esp, 8
        test    eax, eax
        js      a16
        popad
        clc
        ret
    a16:
        mov     byte ptr [esp + 28], al
        popad
        stc
        ret
    }
}

/* ---- port 3DAh: a longer retrace bit (DosRetrace)
 * A program that waits for the vertical retrace polls bit 3 of port 3DAh.
 * In the VBIOS's VBE rasters the card sets it when head 0's line counter
 * reaches the picture's height, the line on which the display takes the
 * start, for 3 to 6 lines (105 us on the test PC, 2026-11-18; lines 600 to
 * 605 of 628 in the VM, 2026-11-19): a start written at the bit is shown
 * from the frame after the next. Windows takes the DOS VM off the CPU for
 * 100 to 250 us about 70 times a second, so now and then the whole pulse
 * falls into such a stretch and the wait takes the next one: a frame
 * shown twice, about once in 500. A start written a few lines later is
 * shown with the same frame, so in the trapped VM the bit is reported set
 * for RETRACE_LINES from that line on (0.5 ms in the 525-line raster),
 * read from the line counter; the other bits are the port's.
 *
 * The port is the VDD's: VDD_Takeover_VGA_Port puts this routine in
 * front of the VDD's own, which it hands back. Those routines are entered
 * with EAX = the data, EBX = the VM, EDX = the port, EDI = the VDD's data
 * of the VM, and the flags as input (ZF set: a write; CF set: the VM has
 * the hardware), one byte at a time (docs/ddi/runtime.md section 13): every
 * register and the flags go on to the VDD's routine as they came unless
 * the read is answered here. */
u32 __cdecl nv50vxd_io_3da(u32 vm);
u32 __cdecl nv50vxd_io_3da(u32 vm)
{
    struct nv50_core *c = &mv_vxd->core;
    u32 v, line;
    if (!mv_retrace || !mv_flip_vm || vm != mv_flip_vm) return 0;
    vdd_get_vm_info();
    if (mv_crtc_vm != vm) return 0;
    v = io_in8(0x3da);
    line = nv_rd32(c, 0x616340) & 0xffffu;
    mv_n_3da++;
    if ((v & 8u) && mv_total) {
        if (line < mv_3da_lo) mv_3da_lo = line;
        if (line > mv_3da_hi) mv_3da_hi = line;
        mv_3da_h[(line * 16u / mv_total) & 15u]++;
    }
    if (mv_take[0] && mv_total > mv_take[0] && (line + mv_total - mv_take[0]) % mv_total < RETRACE_LINES) {
        if (!(v & 8u)) mv_n_3da_wide++;
        v |= 8u;
    }
    return 0x80000000u | v;
}

__declspec(naked) static void mv_io_3da(void)
{
    _asm {
        pushfd
        jz      c3da                    ; a write: the VDD's
        cmp     ebx, mv_flip_vm
        jne     c3da
        pushad
        push    ebx
        call    nv50vxd_io_3da
        add     esp, 4
        test    eax, eax
        js      a3da
        popad
    c3da:
        popfd
        jmp     dword ptr mv_old_3da
    a3da:
        mov     byte ptr [esp + 28], al
        popad
        popfd
        ret
    }
}

static void flip_traps(u32 vm, nv_bool on)
{
    if (on) {
        vmm_trap_on(vm, 0x3d4);
        vmm_trap_on(vm, 0x3d5);
        if (mv_old_3da && mv_retrace) vmm_trap_on(vm, 0x3da);
    } else {
        vmm_trap_off(vm, 0x3d4);
        vmm_trap_off(vm, 0x3d5);
        if (mv_old_3da) vmm_trap_off(vm, 0x3da);
    }
}

static void flip_disarm(const char *why, nv_bool vm_alive)
{
    u32 vm = mv_flip_vm;
    if (!vm) return;
    mv_flip_vm = 0;
    mv_pend = 0;
    if (vm_alive) {
        vdd_get_vm_info();
        if (mv_crtc_vm == vm) flip_traps(vm, NV_FALSE);     /* full screen: the VDD has them off; else its own setting stays */
    }
    os_info("minivdd: flip: vm %08x: off (%s): %u trapped accesses, %u start(s) written as one (%u waited for the line), "
            "%u late; CR35 at most %u us after the low bytes", vm, why, mv_n_traps, mv_n_commit, mv_n_guard, mv_n_flush,
            mv_gap_max);
    os_info("minivdd: flip: starts written with the raster in the sync %u, after it %u, the picture's upper half %u, lower "
            "half %u, after the take line %u, the blank %u; INT 10h 4F07h calls: %u BL=00h, %u BL=80h, %u other (the rest "
            "came without one: the protected-mode interface)", mv_h_line[0], mv_h_line[1], mv_h_line[2], mv_h_line[3],
            mv_h_line[4], mv_h_line[5], mv_n_4f07[0], mv_n_4f07[1], mv_n_4f07[2]);
    os_info("minivdd: flip: from one start to the next: under 5 ms %u, to 14 ms %u, one frame (14-20 ms) %u, 20-30 ms %u, two "
            "frames (30-37 ms) %u, 37-54 ms %u, longer %u; port 3DAh: %u trapped reads, %u answered \"retrace\" where the "
            "port said no", mv_h_gap[0], mv_h_gap[1], mv_h_gap[2], mv_h_gap[3], mv_h_gap[4], mv_h_gap[5], mv_h_gap[6],
            mv_n_3da, mv_n_3da_wide);
    os_info("minivdd: flip: the port's own retrace bit seen set at lines %u to %u; by sixteenths of the raster: %u %u %u %u %u %u "
            "%u %u %u %u %u %u %u %u %u %u", mv_3da_lo, mv_3da_hi, mv_3da_h[0], mv_3da_h[1], mv_3da_h[2], mv_3da_h[3], mv_3da_h[4],
            mv_3da_h[5], mv_3da_h[6], mv_3da_h[7], mv_3da_h[8], mv_3da_h[9], mv_3da_h[10], mv_3da_h[11], mv_3da_h[12],
            mv_3da_h[13], mv_3da_h[14], mv_3da_h[15]);
    flip_trace_log();
}

static void flip_arm(u32 vm, u32 mode)
{
    struct nv50_core *c = &mv_vxd->core;
    u32 first, end;
    if (mv_flip_vm && mv_flip_vm != vm) flip_disarm("another VM set a VBE mode", NV_TRUE);
    vdd_get_vm_info();
    if (mv_crtc_vm != vm) return;                   /* not on the display */
    /* head 0's raster as the VBIOS armed it: the start is taken when the
     * counter reaches the picture's height (docs/hw/display.md "Display
     * start"); the blank's first line is guarded too */
    first = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_END(0) + 4) >> 16;       /* the armed copies */
    end = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_START(0) + 4) >> 16;
    mv_take[0] = end > first ? end - first : 0;
    mv_take[1] = end;
    mv_first = first;
    mv_sync_end = nv_rd32(c, NV_PDISPLAY_HEAD_SYNC_END(0) + 4) >> 16;
    mv_total = nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(0) + 4) >> 16;
    if (mv_flip_vm != vm) {
        mv_n_traps = mv_n_commit = mv_n_guard = mv_n_flush = 0;
        mv_low_row = mv_gap_max = mv_n_3da = mv_n_3da_wide = mv_low_seen = mv_tri_row = 0;
        mv_last_commit = 0;
        mv_3da_lo = 0xffffu; mv_3da_hi = 0;
        os_memset(mv_3da_h, 0, sizeof mv_3da_h);
        os_memset(mv_h_line, 0, sizeof mv_h_line);
        os_memset(mv_h_gap, 0, sizeof mv_h_gap);
        os_memset(mv_n_4f07, 0, sizeof mv_n_4f07);
        mv_trace_n = 0;
        mv_n_first = 0;
        mv_trace_logged = mv_trace_on = NV_FALSE;
        mv_lowonly = NV_FALSE;
        mv_pend = 0;
    }
    mv_flip_vm = vm;
    flip_traps(vm, NV_TRUE);
    if (mv_n_arm++ < 16u)
        os_info("minivdd: flip: vm %08x set VBE mode %04x: CRTC ports trapped, the display start written as one (head 0: "
                "sync to line %u, picture from %u, takes the start at %u, blank at %u, total %u); port 3DAh %s", vm, mode,
                mv_sync_end, mv_first, mv_take[0], mv_take[1], mv_total,
                mv_old_3da && mv_retrace ? "trapped: the retrace bit lasts 16 lines" : "not trapped");
}

static void flip_event(u32 fn, u32 vm, const struct client_regs *r, u32 eax, u32 edx)
{
    (void)eax;
    if (!mv_vxd->open) return;
    switch (fn) {
    case MINIVDD_VESA_CALL_POST_PROCESSING:
        if ((edx & 0xffffu) == 0x4f07u && vm == mv_flip_vm && r)
            mv_n_4f07[(r->ebx & 0xffu) == 0x00u ? 0 : (r->ebx & 0xffu) == 0x80u ? 1 : 2]++;
        if ((edx & 0xffffu) != 0x4f02u || vm == vmm_get_sys_vm_handle()) break;
        if (!r || (r->eax & 0xffffu) != 0x004fu) break;
        if (((edx >> 16) & 0x1ffu) >= 0x100u) flip_arm(vm, edx >> 16);
        else if (vm == mv_flip_vm) flip_disarm("a VGA mode set through 4F02h", NV_TRUE);
        break;
    case MINIVDD_PRE_INT_10_MODE_SET:
        if (vm == mv_flip_vm) flip_disarm("an INT 10h AH=00h mode set", NV_TRUE);
        break;
    case MINIVDD_PRE_VGA_TO_HIRES:                  /* the desktop comes back: nothing held goes out */
        mv_pend = 0;
        break;
    case MINIVDD_ENABLE_TRAPS:
    case MINIVDD_DISABLE_TRAPS:
    case MINIVDD_RESTORE_REGISTERS:
    case MINIVDD_POST_HIRES_SAVE_RESTORE:
        /* the VDD set the VM's traps its own way: ours again while it is on the display */
        if (vm == mv_flip_vm && vm) {
            vdd_get_vm_info();
            if (mv_crtc_vm == vm) flip_traps(vm, NV_TRUE);
        }
        break;
    default:
        break;
    }
}

/* main.c: a VM is going (VM_Not_Executeable) */
void vxd_minivdd_vm_gone(u32 vm)
{
    if (vm && vm == mv_flip_vm) flip_disarm("the VM ended", NV_FALSE);
}

/* PRE_HIRES_TO_VGA: the VDD is about to let this VM's INT 10h take the
 * display from the desktop; the VBIOS's mode set follows within
 * milliseconds (VM, 2026-11-19: POST_HIRES_TO_VGA 172 ms later with the
 * VBIOS done). The display is given up here, in the order nv50.drv's
 * SwitchToBgnd does it later (and then finds done): the screen reported
 * lost, the release (which prepares the second screen, DosSecond), the
 * tick stopped. When the VM is a VBE program coming back from the
 * background nv50.drv's release comes first and this finds it done. Nothing inside a request of ours, on the VBE path, or after
 * Windows began to go down. */
static u32 mv_to_vga_n;

static void mv_to_vga(u32 vm)
{
    struct vxd_state *v = mv_vxd;
    struct nv50_core *c = &v->core;
    u64 t0;
    int r;
    (void)vm;
    if (!v->open || !v->ready || v->exited) return;
    if (v->in_request) {
        os_err("minivdd: PRE_HIRES_TO_VGA inside a request of the driver (%u deep): the display engine is left alone",
               v->in_request);
        return;
    }
    if (!nv50_native_up(c)) {
        nv50_screen_lost(c, "PRE_HIRES_TO_VGA");
        return;
    }
    t0 = os_time_us();
    nv50_screen_lost(c, "PRE_HIRES_TO_VGA");
    r = nv50_mode_release(c, NV50_RELEASE_SWITCH, NV50_PARK_LEAVE);    /* the second screen as core.dos_second says */
    vxd_disp_tick_stop();
    mv_to_vga_n++;
    os_info("minivdd: PRE_HIRES_TO_VGA: display released for the VBIOS before its mode set (%d) in %u us; #%u", r,
            (u32)(os_time_us() - t0), mv_to_vga_n);
}

/* One call of the VDD. The result's bit 0 is the carry it gets back; the
 * functions served here are notifications (no answer is read). */
u32 __cdecl nv50vxd_minivdd(u32 fn, u32 vm, struct client_regs *r, u32 eax, u32 ecx, u32 edx)
{
    if (fn >= MINIVDD_NFUNC || !mv_vxd) return 0;
    mv_log(fn, vm, r, eax, ecx, edx);
    if (fn >= MINIVDD_PRE_HIRES_TO_VGA && fn <= MINIVDD_POST_VGA_TO_HIRES) mv_log_outputs(fn);
    if (fn == MINIVDD_PRE_HIRES_TO_VGA) mv_to_vga(vm);
    if (mv_flip) flip_event(fn, vm, r, eax, edx);
    return 0;
}

__declspec(naked) static void mv_common(void)
{
    _asm {
        pushad
        mov     esi, esp
        push    dword ptr [esi + 20]    ; edx
        push    dword ptr [esi + 24]    ; ecx
        push    dword ptr [esi + 28]    ; eax
        push    ebp                     ; the client registers
        push    ebx                     ; the VM
        push    dword ptr [esi + 32]    ; the function number
        call    nv50vxd_minivdd
        add     esp, 24
        shr     eax, 1                  ; carry = the result's bit 0
        popad
        lea     esp, [esp + 4]
        ret
    }
}

#define MV_ENTRY(name, fn) __declspec(naked) static void name(void) { _asm { push fn } _asm { jmp mv_common } }
MV_ENTRY(mv_e4, 4)
MV_ENTRY(mv_e5, 5)
MV_ENTRY(mv_e6, 6)
MV_ENTRY(mv_e7, 7)
MV_ENTRY(mv_e9, 9)
MV_ENTRY(mv_e13, 13)
MV_ENTRY(mv_e14, 14)
MV_ENTRY(mv_e40, 40)
MV_ENTRY(mv_e47, 47)
MV_ENTRY(mv_e48, 48)

static const struct { u32 fn; void (*entry)(void); } mv_entries[] = {
    { MINIVDD_PRE_HIRES_TO_VGA, mv_e4 }, { MINIVDD_POST_HIRES_TO_VGA, mv_e5 },
    { MINIVDD_PRE_VGA_TO_HIRES, mv_e6 }, { MINIVDD_POST_VGA_TO_HIRES, mv_e7 },
    { MINIVDD_RESTORE_REGISTERS, mv_e9 },
    { MINIVDD_ENABLE_TRAPS, mv_e13 }, { MINIVDD_DISABLE_TRAPS, mv_e14 },
    { MINIVDD_POST_HIRES_SAVE_RESTORE, mv_e40 },
    { MINIVDD_VESA_CALL_POST_PROCESSING, mv_e47 }, { MINIVDD_PRE_INT_10_MODE_SET, mv_e48 }
};

/* DosSecond and DosFlip, read at Init_Complete and again at every
 * MODE_SET (ioctl.c), so a change applies from the next mode set on: the
 * next return from a DOS box, a settings change. Task time (the registry). */
void vxd_minivdd_switches(void)
{
    u32 n, sec = NV50_DOS2ND_SAME, flip = 1, ret = 1;
    if (!mv_vxd) return;
    if (!vxd_reg_number("DosSecond", &n)) sec = n ? NV50_DOS2ND_SAME : NV50_DOS2ND_DARK;
    if (!vxd_reg_number("DosFlip", &n)) flip = n ? 1u : 0u;
    if (!vxd_reg_number("DosRetrace", &n)) ret = n ? 1u : 0u;
    if (!mv_vxd->open) flip = 0;
    if (!flip || !mv_old_3da) ret = 0;
    if (sec == mv_second && flip == mv_flip && ret == mv_retrace && mv_switches_logged) return;
    mv_switches_logged = NV_TRUE;
    mv_second = sec;
    mv_vxd->core.dos_second = sec;
    mv_flip = flip;
    mv_retrace = ret;
    if (!flip && mv_flip_vm) flip_disarm("DosFlip 0", NV_TRUE);
    os_info("minivdd: DosSecond %u (a second screen %s), DosFlip %u (a DOS program's display start in a VBE mode is %s), "
            "DosRetrace %u (its port 3DAh %s)", mv_second,
            mv_second == NV50_DOS2ND_SAME ? "shows the DOS box too" : "is dark in a DOS box", mv_flip,
            mv_flip ? "written as one: CR0C and CR0D held until CR35" : "the VBIOS's three writes", mv_retrace,
            mv_retrace ? "shows the retrace for 16 lines" : !mv_old_3da && mv_flip ? "is the card's: not taken over at "
            "the start" : "is the card's");
}

/* Init_Complete of a boot load: the VDD loaded us as the display's
 * mini-VDD (drv16/nv50.inf `minivdd`). */
void vxd_minivdd_register(struct vxd_state *v)
{
    u32 on = 1, ver, i, taken = 0;
    if (mv_vxd) return;
    if (vxd_reg_number("MiniVDD", &on)) on = 1;
    if (!on) {
        os_warn("minivdd: MiniVDD 0: no function registered with the VDD (the driver as before 2026-11-19)");
        return;
    }
    ver = vdd_version();
    if (ver == 0xFFFFFFFFu) {
        os_warn("minivdd: no VDD answers; nothing registered");
        return;
    }
    vdd_get_table();
    if (!mv_table || mv_count < MINIVDD_NFUNC_40) {
        os_warn("minivdd: VDD %x: dispatch table %08x with %u entries (%u needed); nothing registered", ver, (u32)mv_table,
                mv_count, MINIVDD_NFUNC_40);
        return;
    }
    mv_vxd = v;
    for (i = 0; i < sizeof mv_entries / sizeof mv_entries[0]; i++) {
        if (mv_table[mv_entries[i].fn]) taken++;
        mv_table[mv_entries[i].fn] = (u32)mv_entries[i].entry;
    }
    /* port 3DAh is taken over once and for good, unless DosRetrace was 0
     * (or DosFlip, which it needs) when Windows started */
    i = 1;
    if (!vxd_reg_number("DosRetrace", &i) && !i) i = 0; else i = 1;
    if (i && !vxd_reg_number("DosFlip", &i) && !i) i = 0; else if (i) i = 1;
    if (i && v->open) {
        vdd_takeover(0x3da, (u32)mv_io_3da);
        if (mv_tk_ecx >= 0xC0000000u && mv_tk_ecx != (u32)mv_io_3da) mv_old_3da = mv_tk_ecx;
        if (mv_old_3da) os_info("minivdd: port 3DAh taken over from the VDD (its routine at %08x)", mv_old_3da);
        else os_err("minivdd: VDD_Takeover_VGA_Port(3DAh) answered %08x: not a routine of the VDD", mv_tk_ecx);
    }
    mv_table[MINIVDD_VIRTUALIZE_CRTC_IN] = (u32)mv_e16;
    mv_table[MINIVDD_VIRTUALIZE_CRTC_OUT] = (u32)mv_e17;
    os_info("minivdd: VDD %x: dispatch table at %08x, %u entries; %u function(s) registered (%u had an entry before)", ver,
            (u32)mv_table, mv_count, (u32)(sizeof mv_entries / sizeof mv_entries[0]) + 2u, taken);
    vxd_minivdd_switches();
}
