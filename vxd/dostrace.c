/* SPDX-License-Identifier: MIT */
/*
 * dostrace.c - TEST HOOK, DosTrace (a DWORD in the settings key, read once
 * at Init_Complete, never set in normal use): what happens around a
 * full-screen DOS program, for the shadow of the linear framebuffer
 * (docs/history/plans/shadowfb-plan.md section 14, S0).
 *
 * With the value absent or 0 nothing here is registered and every entry
 * returns at once. With 1:
 *  - every mini-VDD function that is not one per port access, every control
 *    message with a VM in EBX and every INT 10h that passes VMM's V86
 *    interrupt chain goes into a table of events: when it came first and
 *    last, and how often. The table is logged when the desktop is back.
 *  - VBEPACE's phases `s`, `2`, `a`, `b` and `k` ask for a measurement
 *    with INT 10h AX=4F03h, CX=5330h, DX=the command, ESI=its argument;
 *    EDI returns 5330h << 16 | the result.
 * It stores into no page table. It writes video memory only when VBEPACE
 * asks for it, into pages VBEPACE has mapped and draws again, never below
 * 256 KB or above 14 MB.
 */
#include "vxd.h"
#include "vxdlog.h"

#define DT_MAGIC    0x5330u
#define DT_LOW      0x40000u            /* the VBIOS's 256 KB */
#define DT_HIGH     0xE00000u
#define WIN_SIZE    ((u32)NV50_BAR3_VBE_SIZE)

nv_bool vxd_dostrace_on;
static struct vxd_state *dt_vxd;
static u32 dt_dos_vm;                   /* the VM that gave the last command */

/* ------------------------------------------------------------ events */
enum { EV_MINIVDD = 1, EV_CONTROL, EV_INT10 };
struct dt_event { u32 first_us, last_us, n, vm, a, b; u8 kind; u16 code; };
#define EV_MAX  240u
#define EV_BACK 6u                      /* the same event among the last six is counted, not added */
static struct dt_event ev[EV_MAX];
static u32 ev_n, ev_lost;
static u64 ev_t0;

/* the proof against the VDD's save: while armed each new event writes its
 * number into a slot of its own in four hidden places of VBEPACE's pages,
 * and a 10 ms time-out writes the time beside them. What the program finds
 * there after the VDD's restore was on the card when the save read it. */
#define SLOT_PLACES 4u
static const u32 slot_at[SLOT_PLACES] = { 0x60000u, 0x100000u, 0x200000u, 0x300000u };
static nv_bool slot_armed;
static u32 slot_to;
static u32 slot_ticks;

static void slot_write(u32 index, u32 v)
{
    u32 i;
    for (i = 0; i < SLOT_PLACES; i++)
        *(volatile u32 *)(dt_vxd->core.bar1.cpu + slot_at[i] + index * 4u) = v;
    os_wmb();
}

static void slot_tick_entry(void);
void __cdecl nv50vxd_dt_slot_tick(void);
void __cdecl nv50vxd_dt_slot_tick(void)
{
    slot_to = 0;
    if (!slot_armed) return;
    slot_ticks++;
    slot_write(EV_MAX, (u32)(os_time_us() - ev_t0));
    slot_to = vmm_set_global_time_out(10, 0, slot_tick_entry);
}
__declspec(naked) static void slot_tick_entry(void)
{
    _asm { pushad } _asm { call nv50vxd_dt_slot_tick } _asm { popad } _asm { ret }
}

static void event(u32 kind, u32 code, u32 vm, u32 a, u32 b)
{
    u32 now = (u32)(os_time_us() - ev_t0), i, f = cpu_save_flags_cli();
    for (i = ev_n; i > 0 && ev_n - i < EV_BACK; i--) {
        struct dt_event *e = &ev[i - 1];
        if (e->kind == kind && e->code == code && e->vm == vm) {
            e->last_us = now;
            e->n++;
            cpu_restore_flags(f);
            return;
        }
    }
    if (ev_n >= EV_MAX) {
        ev_lost++;
    } else {
        struct dt_event *e = &ev[ev_n];
        e->first_us = e->last_us = now;
        e->n = 1;
        e->vm = vm;
        e->a = a;
        e->b = b;
        e->kind = (u8)kind;
        e->code = (u16)code;
        if (slot_armed) slot_write(ev_n, 0x5E000000u | ev_n);
        ev_n++;
    }
    cpu_restore_flags(f);
}

static void events_log(const char *why)
{
    static const char *const kind[4] = { "?", "mini-VDD", "control", "INT 10h" };
    u32 i;
    os_info("dostrace: %u events (%s), %u lost; the System VM is %08x", ev_n, why, ev_lost, vmm_get_sys_vm_handle());
    for (i = 0; i < ev_n; i++) {
        const struct dt_event *e = &ev[i];
        os_info("dostrace: #%u %s %x vm %08x a %08x b %08x: %u us, last %u us, x%u", i, kind[e->kind & 3], e->code, e->vm,
                e->a, e->b, e->first_us, e->last_us, e->n);
    }
    ev_n = ev_lost = 0;
    ev_t0 = os_time_us();
}

static void slots_off(const char *why)
{
    if (!slot_armed) return;
    slot_armed = NV_FALSE;
    os_info("dostrace: slots: off (%s) at %u us, %u ticks written", why, (u32)(os_time_us() - ev_t0), slot_ticks);
}

/* ------------------------------------------------------------ the window's page tables, read only */
u32 dt_cr0(void);
#pragma aux dt_cr0 = "mov eax, cr0" value [eax] modify exact [eax];
u32 dt_cr3(void);
#pragma aux dt_cr3 = "mov eax, cr3" value [eax] modify exact [eax];
u32 dt_cr4(void);
#pragma aux dt_cr4 = 0x0F 0x20 0xE0 value [eax] modify exact [eax];
void dt_invlpg(u32 lin);
#pragma aux dt_invlpg = "invlpg [eax]" parm [eax] modify exact [];
void dt_movsd(u32 dst, u32 src, u32 dwords);
#pragma aux dt_movsd = "cld" "rep movsd" parm [edi] [esi] [ecx] modify exact [edi esi ecx];

static u32 pg_cr3, pg_pd, pg_pde[5], pg_pt[5], pg_sum;

static u32 window(void) { return (u32)dt_vxd->core.bar3.cpu + (u32)NV50_BAR3_VBE_OFFSET; }

static u32 pte_of(u32 lin)
{
    u32 k = (lin >> 22) - (window() >> 22);
    if (k >= 5u || !pg_pt[k]) return 0;
    return ((volatile u32 *)pg_pt[k])[(lin >> 12) & 0x3FFu];
}

/* the entries' sum without A and D, and how many are what they should be */
static u32 ptes_sum(u32 *good, u32 *wc, u32 *acc, u32 *dirty)
{
    u32 i, sum = 0, w = window(), phys = (u32)dt_vxd->core.bar3.phys + (u32)NV50_BAR3_VBE_OFFSET;
    *good = *wc = *acc = *dirty = 0;
    for (i = 0; i < WIN_SIZE >> 12; i++) {
        u32 p = pte_of(w + (i << 12));
        sum = sum * 31u + (p & ~0x60u);
        if ((p & 1u) && (p & ~0xFFFu) == phys + (i << 12)) (*good)++;
        if (p & 0x80u) (*wc)++;
        if (p & 0x20u) (*acc)++;
        if (p & 0x40u) (*dirty)++;
    }
    return sum;
}

static void paging_log(const char *where)
{
    u32 cr3 = dt_cr3(), i, good, wc, acc, dirty, sum, same = 0;
    if (!pg_pd) return;
    for (i = 0; i < 5; i++) if (((volatile u32 *)pg_pd)[(window() >> 22) + i] == pg_pde[i]) same++;
    sum = ptes_sum(&good, &wc, &acc, &dirty);
    os_info("dostrace: paging (%s): CR0 %08x CR3 %08x (%s) CR4 %08x (PGE %u, VME %u), %u of 5 PDEs as at the start", where,
            dt_cr0(), cr3, cr3 == pg_cr3 ? "as at the start" : "ANOTHER", dt_cr4(), (dt_cr4() >> 7) & 1u, dt_cr4() & 1u, same);
    os_info("dostrace: paging (%s): window %08x: first PTE %08x, %u of %u map it, PAT on %u, accessed %u, dirty %u, sum %08x "
            "(%s)", where, window(), pte_of(window()), good, WIN_SIZE >> 12, wc, acc, dirty, sum,
            sum == pg_sum ? "as at the start" : "CHANGED");
}

static void paging_start(void)
{
    static const struct { u32 off, size; } again[4] = {
        { 0, WIN_SIZE }, { 0, 0x400000u }, { 0x100000u, 0x10000u }, { 480000u, 480000u }
    };
    u32 i, good, wc, acc, dirty, w = window(), phys = (u32)dt_vxd->core.bar3.phys + (u32)NV50_BAR3_VBE_OFFSET;
    pg_cr3 = dt_cr3();
    pg_pd = vmm_map_phys_to_linear(pg_cr3 & ~0xFFFu, 4096, 0);
    if (pg_pd == 0xFFFFFFFFu) { pg_pd = 0; return; }
    for (i = 0; i < 5; i++) {
        pg_pde[i] = ((volatile u32 *)pg_pd)[(w >> 22) + i];
        if (i * 0x400000u >= WIN_SIZE + (w & 0x3FFFFFu) || (pg_pde[i] & 0x81u) != 1u) continue;
        pg_pt[i] = vmm_map_phys_to_linear(pg_pde[i] & ~0xFFFu, 4096, 0);
        if (pg_pt[i] == 0xFFFFFFFFu) pg_pt[i] = 0;
    }
    pg_sum = ptes_sum(&good, &wc, &acc, &dirty);
    os_info("dostrace: PDEs %08x %08x %08x %08x %08x; PDE 3FE %08x, 3FF %08x", pg_pde[0], pg_pde[1], pg_pde[2], pg_pde[3],
            pg_pde[4], ((volatile u32 *)pg_pd)[0x3FE], ((volatile u32 *)pg_pd)[0x3FF]);
    paging_log("start");
    for (i = 0; i < 4; i++) {
        u32 lin = vmm_map_phys_to_linear(phys + again[i].off, again[i].size, 0);
        os_info("dostrace: _MapPhysToLinear(%08x, %x) again: %08x (%s)", phys + again[i].off, again[i].size, lin,
                lin == w + again[i].off ? "inside the VxD's mapping" : "ANOTHER address");
    }
    paging_log("after the repeated mappings");
    {   /* where VMM's service is: the dynalink is an indirect jump by now (vmm9x.c) */
        const u8 *j = (const u8 *)vmm_map_phys_to_linear;
        if (j[0] == 0xFFu && j[1] == 0x25u)
            os_info("dostrace: _MapPhysToLinear is at %08x", **(u32 **)(j + 2));
    }
}

/* ------------------------------------------------------------ time-outs */
#define LT_N 9u
static const u32 lt_edge[LT_N - 1] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
static u32 lt_h[LT_N], lt_n, lt_early, lt_max, lt_ms, lt_to, lt_nested;
static u64 lt_at;
static volatile u32 lt_inside;
static nv_bool lt_on;
static void late_entry(void);

static void late_arm(void)
{
    lt_at = os_time_us();
    lt_to = vmm_set_global_time_out(lt_ms, 0, late_entry);
    if (!lt_to) lt_on = NV_FALSE;
}

void __cdecl nv50vxd_dt_late(void);
void __cdecl nv50vxd_dt_late(void)
{
    u32 us = (u32)(os_time_us() - lt_at), k = 0;
    lt_to = 0;
    if (!lt_on) return;
    lt_n++;
    if (lt_inside) lt_nested++;
    if (us < lt_ms * 1000u) {
        lt_early++;
    } else {
        us -= lt_ms * 1000u;
        while (k < LT_N - 1u && us >= lt_edge[k]) k++;
        lt_h[k]++;
        if (us > lt_max) lt_max = us;
    }
    late_arm();
}
__declspec(naked) static void late_entry(void)
{
    _asm { pushad } _asm { call nv50vxd_dt_late } _asm { popad } _asm { ret }
}

static void late_start(u32 ms)
{
    if (lt_on || !ms || ms > 100u) return;
    os_memset(lt_h, 0, sizeof lt_h);
    lt_n = lt_early = lt_max = lt_nested = 0;
    lt_ms = ms;
    lt_on = NV_TRUE;
    late_arm();
}

static void late_stop(void)
{
    u32 f = cpu_save_flags_cli();
    lt_on = NV_FALSE;
    if (lt_to) vmm_cancel_time_out(lt_to);
    lt_to = 0;
    cpu_restore_flags(f);
    os_info("dostrace: a %u ms time-out: %u, early %u, late by <50us %u <100 %u <200 %u <500 %u <1ms %u <2 %u <5 %u <10 %u "
            "more %u, at most %u us; %u inside the CRTC trap", lt_ms, lt_n, lt_early, lt_h[0], lt_h[1], lt_h[2], lt_h[3],
            lt_h[4], lt_h[5], lt_h[6], lt_h[7], lt_h[8], lt_max, lt_nested);
}

/* minivdd.c: the CRTC trap is entered (1) or left (0) */
void vxd_dostrace_inside(u32 in) { lt_inside = in; }

/* ------------------------------------------------------------ the CRTC writes of one call */
#define CT_MAX 64u
static u32 ct[CT_MAX], ct_n;
static nv_bool ct_on;

void vxd_dostrace_crtc(u32 index, u32 data)
{
    if (ct_on && ct_n < CT_MAX) ct[ct_n++] = index << 8 | data;
}

static void crtc_log(void)
{
    u32 i;
    os_info("dostrace: %u CRTC writes trapped", ct_n);
    for (i = 0; i + 3 < ct_n + 3u; i += 4)
        os_info("dostrace:   index<<8|data %04x %04x %04x %04x", ct[i], i + 1 < ct_n ? ct[i + 1] : 0,
                i + 2 < ct_n ? ct[i + 2] : 0, i + 3 < ct_n ? ct[i + 3] : 0);
}

/* ------------------------------------------------------------ _PageAllocate, by context */
static u32 pa_event_us;
static u64 pa_t;

static void page_alloc_try(const char *where)
{
    u64 t0 = os_time_us(), h;
    u32 us, r = 0;
    h = vmm_page_allocate(64, PG_SYS, 0, 0, 0, 0, NULL, PAGEFIXED);
    us = (u32)(os_time_us() - t0);
    if ((u32)(h >> 32) || (u32)h) r = vmm_page_free((u32)h ? (u32)h : (u32)(h >> 32), 0);
    os_info("dostrace: _PageAllocate(64 fixed) from %s: %08x:%08x in %u us, freed %u", where, (u32)(h >> 32), (u32)h, us, r);
}

/* Schedule_VM_Event (VMM 000Fh): EBX = the VM, ESI = the callback, EDX =
 * reference data */
u32 dt_schedule_vm_event(u32 vm, void (*cb)(void), u32 ref);
#pragma aux dt_schedule_vm_event = 0xCD 0x20 0x0F 0x00 0x01 0x00 parm [ebx] [esi] [edx] value [esi] modify exact [esi];

void __cdecl nv50vxd_dt_vm_event(void);
void __cdecl nv50vxd_dt_vm_event(void)
{
    pa_event_us = (u32)(os_time_us() - pa_t);
    page_alloc_try("a VM event");
    os_info("dostrace: the VM event came %u us after the time-out scheduled it (current VM %08x, asked for %08x)",
            pa_event_us, vmm_get_cur_vm_handle(), dt_dos_vm);
}
__declspec(naked) static void vm_event_entry(void)
{
    _asm { pushad } _asm { call nv50vxd_dt_vm_event } _asm { popad } _asm { ret }
}
void __cdecl nv50vxd_dt_pa_timeout(void);
void __cdecl nv50vxd_dt_pa_timeout(void)
{
    pa_t = os_time_us();
    dt_schedule_vm_event(dt_dos_vm, vm_event_entry, 0);
}
__declspec(naked) static void pa_timeout_entry(void)
{
    _asm { pushad } _asm { call nv50vxd_dt_pa_timeout } _asm { popad } _asm { ret }
}

/* ------------------------------------------------------------ the card view and the costs */
static u32 view_compare(u32 off)
{
    volatile u32 *a = (volatile u32 *)(window() + off), *b = (volatile u32 *)(dt_vxd->core.bar1.cpu + off);
    u32 i, bad = 0, x = 0, sum = 0;
    os_wmb();
    for (i = 0; i < 1024; i++) {
        u32 va = a[i], vb = b[i];
        if (va != vb && !bad++) x = i;
        sum = sum * 31u + vb;
    }
    os_info("dostrace: view: window and BAR1 at %08x: %u of 1024 dwords differ (first %u: %08x %08x), first dword %08x, sum %08x",
            off, bad, x, a[x], b[x], b[0], sum);
    return bad;
}

static u32 view_write(u32 off)
{
    volatile u32 *b = (volatile u32 *)(dt_vxd->core.bar1.cpu + off);
    u32 i;
    if (off < DT_LOW || off > DT_HIGH - 4096u || (off & 0xFFFu)) return 1;
    for (i = 0; i < 1024; i++) b[i] = 0xCA000000u | off >> 4 | i;
    os_wmb();
    return 0;
}

static u8 *copy_mem;

static void costs(u32 off)
{
    u32 dst = (u32)dt_vxd->core.bar1.cpu + off, i, k, inv, base, wr, rd, w = window();
    volatile u32 sink = 0;
    u64 t0;
    if (off < DT_LOW || off > DT_HIGH - 0x40000u || !copy_mem) return;
    /* a page's entry thrown away and the page read again, against the read
     * alone: 64 pages of ordinary memory, 256 times */
    t0 = os_time_us();
    for (k = 0; k < 256; k++) for (i = 0; i < 64; i++) sink += *(volatile u32 *)(copy_mem + (i << 12));
    base = (u32)(os_time_us() - t0);
    t0 = os_time_us();
    for (k = 0; k < 256; k++) for (i = 0; i < 64; i++) {
        dt_invlpg((u32)copy_mem + (i << 12));
        sink += *(volatile u32 *)(copy_mem + (i << 12));
    }
    inv = (u32)(os_time_us() - t0);
    os_info("dostrace: INVLPG and the read after it: %u ns a page, the read alone %u ns (%u us, %u us for 16384)",
            (inv >> 4) * 1000u >> 10, (base >> 4) * 1000u >> 10, inv, base);
    t0 = os_time_us();
    for (k = 0; k < 4096; k++) dt_invlpg(w + (k << 12));
    inv = (u32)(os_time_us() - t0);
    os_info("dostrace: INVLPG over the window's 4096 pages: %u us", inv);
    t0 = os_time_us();
    for (k = 0; k < 16; k++) dt_movsd(dst, (u32)copy_mem, 0x10000u);
    os_wmb();
    wr = (u32)(os_time_us() - t0);
    t0 = os_time_us();
    dt_movsd((u32)copy_mem, dst, 0x4000u);
    rd = (u32)(os_time_us() - t0);
    os_info("dostrace: rep movsd through BAR1: 4 MB written in %u us (%u ns a page), 64 KB read in %u us (%u us a page)", wr,
            wr * 1000u / 1024u, rd, rd / 16u);
    os_memset(copy_mem, 0, 0x40000u);
}

static void regs_log(void)
{
    struct nv50_core *c = &dt_vxd->core;
    u32 i;
    for (i = 0; i < 0x60u; i += 16)
        os_info("dostrace: CRTC mirror %02x: %08x %08x %08x %08x", i, nv_rd32(c, 0x619400u + i), nv_rd32(c, 0x619404u + i),
                nv_rd32(c, 0x619408u + i), nv_rd32(c, 0x61940cu + i));
}

static u32 command(u32 cmd, u32 arg)
{
    if (!dt_vxd->open) return 0xFFFFu;
    switch (cmd) {
    case 1: paging_log("the DOS VM"); regs_log(); return 0;
    case 2: return arg <= DT_HIGH - 4096u && !(arg & 0xFFFu) ? view_compare(arg) : 0xFFFFu;
    case 3: return view_write(arg);
    case 4:
        events_log("asked for");
        slot_ticks = 0;
        slot_armed = NV_TRUE;
        nv50vxd_dt_slot_tick();
        return 0;
    case 5: costs(arg); return 0;
    case 6: late_start(arg); return 0;
    case 7: late_stop(); return 0;
    case 8:
        page_alloc_try("a mini-VDD function");
        vmm_set_global_time_out(1, 0, pa_timeout_entry);
        return 0;
    case 9: ct_n = 0; ct_on = NV_TRUE; return 0;
    case 10: ct_on = NV_FALSE; crtc_log(); return 0;
    case 11: slots_off("asked for"); events_log("asked for"); return 0;
    default: return 0xFFFFu;
    }
}

/* ------------------------------------------------------------ the entries */
/* minivdd.c, every registered function */
void vxd_dostrace_minivdd(u32 fn, u32 vm, struct client_regs *r, u32 eax, u32 edx)
{
    if (!vxd_dostrace_on) return;
    event(EV_MINIVDD, fn, vm, eax, edx);
    if (fn == MINIVDD_VESA_SUPPORT && (eax & 0xFFFFu) == 0x4F03u && r && (r->ecx & 0xFFFFu) == DT_MAGIC) {
        dt_dos_vm = vm;
        r->edi = DT_MAGIC << 16 | (command(r->edx & 0xFFFFu, r->esi) & 0xFFFFu);
    }
    if (fn == MINIVDD_PRE_VGA_TO_HIRES) slots_off("PRE_VGA_TO_HIRES");
    if (fn == MINIVDD_POST_VGA_TO_HIRES) events_log("the desktop is back");
}

/* main.c, every control message */
void vxd_dostrace_control(u32 msg, u32 vm, u32 edx, u32 esi)
{
    if (!vxd_dostrace_on || msg == W32_DEVICEIOCONTROL || (msg >= 0x1Du && msg <= 0x21u) || msg == CREATE_PROCESS ||
        msg == DESTROY_PROCESS) return;                 /* the threads' and processes' messages */
    event(EV_CONTROL, msg, vm, edx, esi);
}

void __cdecl nv50vxd_dt_int10(u32 vm, struct client_regs *r);
void __cdecl nv50vxd_dt_int10(u32 vm, struct client_regs *r)
{
    if ((r->eax & 0xFF00u) == 0x0E00u) return;          /* text, one call a character */
    event(EV_INT10, r->eax & 0xFFFFu, vm, (r->ebx & 0xFFFFu) << 16 | (r->edx & 0xFFFFu), (u32)r->cs << 16 | (r->eip & 0xFFFFu));
}
/* carry set: the next hook and the VM's own handler run as without this */
__declspec(naked) static void int10_entry(void)
{
    _asm {
        pushad
        push    ebp
        push    ebx
        call    nv50vxd_dt_int10
        add     esp, 8
        popad
        stc
        ret
    }
}

/* Hook_V86_Int_Chain (VMM 0041h): EAX = the interrupt, ESI = the hook;
 * carry when it is refused */
u32 dt_hook_v86(u32 n, void (*proc)(void));
#pragma aux dt_hook_v86 = 0xCD 0x20 0x41 0x00 0x01 0x00 0x0F 0x92 0xC0 0x0F 0xB6 0xC0 parm [eax] [esi] value [eax] \
    modify exact [eax];

/* minivdd.c, at Init_Complete with the functions registered */
nv_bool vxd_dostrace_start(struct vxd_state *v)
{
    u32 n = 0, refused;
    struct os_pinned p;
    if (vxd_reg_number("DosTrace", &n) || !n || !v->open) return NV_FALSE;
    dt_vxd = v;
    ev_t0 = os_time_us();
    if (os_pinned_alloc(0x40000u, NV_FALSE, &p) == 0) copy_mem = (u8 *)p.cpu;
    refused = dt_hook_v86(0x10, int10_entry);
    vxd_dostrace_on = NV_TRUE;
    os_warn("dostrace: DosTrace %u: TEST HOOK: the calls around a DOS box are logged; the INT 10h chain hook was %s", n,
            refused ? "REFUSED" : "taken");
    paging_start();
    return NV_TRUE;
}
