/* SPDX-License-Identifier: MIT */
/*
 * main.c - nv50core.vxd: Device Descriptor Block and control procedure.
 *
 * Loaded at boot as the display's mini-VDD (drv16/nv50.inf "minivdd=",
 * DEVICE_INIT), or dynamically by a client's CreateFile of the .vxd file
 * (tools/win98/nvinfo; unloaded when the last FILE_FLAG_DELETE_ON_CLOSE
 * handle closes) where it is not installed. On load it finds and maps the card
 * (nv50_core_open); the engines are initialised on the first request that
 * needs them (ioctl.c), with the VBE scanout kept where it is (BAR1
 * identity window), so VBEMP keeps drawing the desktop meanwhile.
 *
 * VMM calls the control procedure with the message in EAX, the VM handle
 * in EBX and message-specific values in ECX, EDX, ESI, EDI; carry set
 * means failure (for the init messages: do not load), and for
 * W32_DEVICEIOCONTROL EAX is the result (0 or a Win32 error code).
 */
#include "vxd.h"
#include "vxdlog.h"
#include "disp/disp.h"

static void vxd_control(void);
static void vxd_pm_api(void);

/* Exported as ordinal 1 (vxd/Makefile: export NV50CORE_DDB.1). */
struct vxd_ddb NV50CORE_DDB = {
    0, DDB_SDK_VERSION_95, NV50CORE_VXD_ID, NV50VXD_MAJOR, NV50VXD_MINOR, 0,
    { 'N', 'V', '5', '0', 'C', 'O', 'R', 'E' },
    UNDEFINED_INIT_ORDER,
    (u32)vxd_control, 0, (u32)vxd_pm_api, 0, 0, 0, 0, 0, 0,
    DDB_SIG_PREV, sizeof(struct vxd_ddb), { DDB_SIG_RSV1, DDB_SIG_RSV2, DDB_SIG_RSV3 }
};

static struct vxd_state vxd;
static u32 seen_msgs[2];        /* first time each message 0..63 arrives, it is logged */

/* ------------------------------------------------------------ fan control
 * core/therm.c every FAN_TICK_MS, from a global time-out that re-arms
 * itself. Started at load when the VBIOS describes a PWM fan; until then
 * (and without one) the fan stays as the VBIOS set it. */
#define FAN_TICK_MS 500u
static u32 fan_timeout;
static nv_bool fan_on;
static void fan_timeout_entry(void);
void __cdecl nv50vxd_fan_tick(void);

/* How late the tick comes: VMM runs a global time-out when it next handles
 * events after the time is up, so a tick that arrives long after its
 * FAN_TICK_MS is a stretch in which VMM handled none (interrupts held
 * off, a long ring-0 call, an SMI). The longest lateness of each minute
 * is logged when it reaches FAN_LATE_LOG_US: the log of a session then
 * says whether timed work was held up (a DOS game's timer, sound), and
 * how long the fan can go unwatched (docs/open-points.md). The tick sees
 * only the stretches it falls into: a 100 ms one about one time in five. */
#define FAN_LATE_LOG_US 5000u
static u64 fan_last_us;
static u32 fan_late_max_us, fan_late_ticks;

static void fan_lateness(void)
{
    u64 now;
    /* not before the first client's request: while Windows starts VMM
     * serves no time-outs for seconds (10 s in the VM) */
    if (!vxd.ready) {
        fan_last_us = 0;
        fan_late_ticks = 0;
        return;
    }
    now = os_time_us();
    if (fan_last_us && now - fan_last_us > (u64)FAN_TICK_MS * 1000u) {
        u64 late = now - fan_last_us - (u64)FAN_TICK_MS * 1000u;
        if (late > 0xffffffffu) late = 0xffffffffu;
        if ((u32)late > fan_late_max_us) fan_late_max_us = (u32)late;
    }
    fan_last_us = now;
    if (++fan_late_ticks >= 60000u / FAN_TICK_MS) {
        if (fan_late_max_us >= FAN_LATE_LOG_US)
            os_info("therm: tick: up to %u ms late in the last minute (VMM handled no time-outs that long)",
                    fan_late_max_us / 1000u);
        fan_late_ticks = 0;
        fan_late_max_us = 0;
    }
}

void __cdecl nv50vxd_fan_tick(void)
{
    fan_timeout = 0;
    if (!fan_on) return;
    fan_lateness();
    nv50_therm_tick(&vxd.core, FAN_TICK_MS);
    fan_timeout = vmm_set_global_time_out(FAN_TICK_MS, 0, fan_timeout_entry);
    if (!fan_timeout) {                 /* nothing would drive the fan again: leave it at max */
        fan_on = NV_FALSE;
        nv50_therm_safe(&vxd.core);
        os_err("therm: Set_Global_Time_Out refused a re-arm; fan at max from now on");
    }
}

/* VMM's time-out callback: registers as VMM left them for the caller */
__declspec(naked) static void fan_timeout_entry(void)
{
    _asm {
        pushad
        call    nv50vxd_fan_tick
        popad
        ret
    }
}

/* The settings' fan mode (docs/history/plans/drivertab-plan.md T4) from the
 * start; a fixed floor below the VBIOS's minimum is raised to it in the VxD's
 * copy too, so SETTINGS_GET shows what runs. The tick runs in every mode (in
 * VBIOS mode it does nothing), so a later THERM_SET / SETTINGS_SET can
 * hand the fan back to the curve. */
static void fan_start(void)
{
    struct nv50_therm *t = &vxd.core.therm;
    if (nv50_therm_init(&vxd.core) != NV50_OK) return;
    nv50_therm_set_mode(&vxd.core, vxd.settings.fan_mode, vxd.settings.fan_fixed);
    if (t->fixed != vxd.settings.fan_fixed) {
        os_info("settings: fan_fixed %u -> %u (the VBIOS's range %u-%u %%)", vxd.settings.fan_fixed, t->fixed,
                t->min_duty, t->max_duty);
        vxd.settings.fan_fixed = t->fixed;
    }
    fan_on = NV_TRUE;
    fan_timeout = vmm_set_global_time_out(FAN_TICK_MS, 0, fan_timeout_entry);
    if (!fan_timeout) {
        fan_on = NV_FALSE;
        t->ok = NV_FALSE;               /* THERM_GET: not driven */
        os_err("therm: Set_Global_Time_Out refused; fan left as the VBIOS set it");
    }
}

static void fan_stop(void)
{
    u32 f = cpu_save_flags_cli();
    fan_on = NV_FALSE;
    if (fan_timeout) vmm_cancel_time_out(fan_timeout);
    fan_timeout = 0;
    cpu_restore_flags(f);
    nv50_therm_safe(&vxd.core);         /* unloaded: nobody watches the temperature any more */
}

/* ------------------------------------------------------------ display supervisor tick
 * core/disp (modeset M7): the ISR only records a supervisor request; the
 * stages (IED scripts, VPLL) run from nv50_disp_super_poll with interrupts
 * on. A mode set polls it itself; this tick serves requests that arrive
 * outside one (a flip's UPDATE, a lost interrupt's recovery) and reports
 * the ISR's error records; then nv50_disp_watch
 * (docs/history/plans/display-recovery-plan.md G6): a channel busy at every
 * tick for 2 s with nothing recorded is a lost request, logged and acked
 * once. A VMM time-out callback runs at event time, not inside a ring-0
 * ioctl, so it never interleaves with a mode set's poll;
 * nv50_disp_super's busy flag covers the rest. */
static u32 disp_timeout;
static nv_bool disp_tick_on;
static u32 disp_ticks, disp_stages;
static void disp_timeout_entry(void);
void __cdecl nv50vxd_disp_tick(void);

void __cdecl nv50vxd_disp_tick(void)
{
    u32 ran;
    disp_timeout = 0;
    if (!disp_tick_on) return;
    if (!vxd.core.disp) {               /* released meanwhile */
        disp_tick_on = NV_FALSE;
        os_info("disp tick: engine down, stopped after %u ticks (%u stage(s) run from the tick)", disp_ticks, disp_stages);
        return;
    }
    disp_ticks++;
    ran = nv50_disp_super_poll(&vxd.core);
    if (ran) {
        disp_stages++;
        os_info("disp tick: supervisor stage %02x run from the tick (tick %u)", ran, disp_ticks);
    }
    nv50_disp_watch(&vxd.core);
    disp_timeout = vmm_set_global_time_out(NV50VXD_DISP_TICK_MS, 0, disp_timeout_entry);
    if (!disp_timeout) {
        disp_tick_on = NV_FALSE;
        os_err("disp tick: Set_Global_Time_Out refused a re-arm; the supervisor runs only from mode sets from now on");
    }
}

__declspec(naked) static void disp_timeout_entry(void)
{
    _asm {
        pushad
        call    nv50vxd_disp_tick
        popad
        ret
    }
}

void vxd_disp_tick_start(void)
{
    if (disp_tick_on) return;
    disp_tick_on = NV_TRUE;
    disp_ticks = disp_stages = 0;
    disp_timeout = vmm_set_global_time_out(NV50VXD_DISP_TICK_MS, 0, disp_timeout_entry);
    if (!disp_timeout) {
        disp_tick_on = NV_FALSE;
        os_err("disp tick: Set_Global_Time_Out refused; the supervisor runs only from mode sets");
        return;
    }
    os_info("disp tick: started, every %u ms", NV50VXD_DISP_TICK_MS);
}

void vxd_disp_tick_stop(void)
{
    u32 f = cpu_save_flags_cli();
    if (disp_tick_on && disp_timeout) vmm_cancel_time_out(disp_timeout);
    disp_timeout = 0;
    if (disp_tick_on) os_info("disp tick: stopped after %u ticks (%u stage(s) run from the tick)", disp_ticks, disp_stages);
    disp_tick_on = NV_FALSE;
    cpu_restore_flags(f);
}

static u32 vxd_init(u32 msg)
{
    u32 refuse = 0;
    int r;
    vxd_log_init();                     /* the ring and LogTo, before the first line */
    (void)os_time_us();                 /* calibrates the TSC now; stamps count from the first line, 0 before this */
    os_info("nv50core.vxd " W98NV50_VERSION_STR ": %s, api %u, sys VM %08x",
            msg == DEVICE_INIT ? "static" : "dynamic", NV50CORE_API_VERSION, vmm_get_sys_vm_handle());
    vxd_settings_load(&vxd);            /* the registry, before any client can ask */
    vxd_start_check(&vxd);              /* the last start's record; the repair after a failed one (registry.c) */
    /* RefuseCardTest, a test switch (design.md section 7): 1 the card check
     * refuses the card at the engines' first init, as for a unit mask the
     * core refuses; 2 the open is left out, as for a chip the driver is
     * not for (nothing written, GET_INFO says "no device") */
    if (vxd_reg_number("RefuseCardTest", &refuse)) refuse = 0;
    if (refuse == 2) {
        os_err("init: RefuseCardTest 2: TEST HOOK: the card is refused as at the open, nothing written");
        r = NV50_ERR_HW;
    } else {
        r = nv50_core_open(&vxd.core);
    }
    vxd.open = r == NV50_OK;
    if (!vxd.open) os_err("nv50_core_open failed (%d); staying loaded for GET_INFO", r);
    if (vxd.open && refuse == 1) {
        vxd.core.refuse_test = NV_TRUE;
        os_warn("init: RefuseCardTest 1: TEST HOOK armed: the card check refuses this card");
    } else if (refuse > 2) {
        os_warn("init: RefuseCardTest %u is not 1 or 2: no test", refuse);
    }
    if (vxd.open) fan_start();
    return 0;
}

static void vxd_exit(void)
{
    vxd_disp_tick_stop();
    fan_stop();
    if (vxd.open) nv50_core_close(&vxd.core);   /* fini: channels, BOs, BAR1 back to linear */
    vxd.open = vxd.ready = vxd.init_tried = vxd.exited = NV_FALSE;
    os_info("nv50core.vxd: unloaded");
    vxd_log_fini();
}

/* Windows is going down (System_Exit at a shut down, Device_Reboot_Notify
 * at a restart: the System VM still exists, interrupts are on; nv50.drv's
 * Disable has released the display before either). The VxD is not unloaded on this path and the card would keep
 * PMC_INTR_EN = 1 and its BARs in VM mode through the reset and the next
 * POST (docs/hw/display.md "What survives the VM's POST"): leave it as an
 * owner should, without touching the display the VBIOS now drives for the
 * shutdown screen. Once; no request is served afterwards. */
static void vxd_system_exit(u32 msg)
{
    if (vxd.exited) return;
    vxd.exited = NV_TRUE;
    vxd_shadow_stop();
    vxd_disp_tick_stop();
    if (!vxd.open) return;
    os_info("control: message %02x, Windows is going down: the card is left for the next owner", msg);
    nv50_core_quiesce(&vxd.core);
}

u32 __cdecl nv50vxd_control(u32 msg, u32 vm, u32 ecx, u32 edx, u32 esi, u32 edi)
{
    (void)ecx; (void)edi;
    if (msg < 64 && !(seen_msgs[msg >> 5] & (1u << (msg & 31)))) {
        seen_msgs[msg >> 5] |= 1u << (msg & 31);
        os_info("control: first message %02x (vm %08x edx %08x esi %08x)", msg, vm, edx, esi);
    }
    if (vxd_dostrace_on) vxd_dostrace_control(msg, vm, edx, esi);
    switch (msg) {
    case DEVICE_INIT:
    case SYS_DYNAMIC_DEVICE_INIT:
        return vxd_init(msg);
    case INIT_COMPLETE:                 /* only a boot load gets it: the VDD loaded us as the display's mini-VDD */
        vxd_minivdd_register(&vxd);
        return 0;
    case VM_NOT_EXECUTEABLE:
        vxd_minivdd_vm_gone(vm);
        return 0;
    case SYS_DYNAMIC_DEVICE_EXIT:
        vxd_exit();
        return 0;
    case SYSTEM_EXIT:               /* shut down (VM, 2026-11-15: 04, 05, then their "2" forms 24, 25) */
    case SYS_CRITICAL_EXIT:
    case DEVICE_REBOOT_NOTIFY:      /* restart (17, 18, 2d, 2e: no System_Exit comes) */
    case CRIT_REBOOT_NOTIFY:
        vxd_system_exit(msg);
        return 0;
    case W32_DEVICEIOCONTROL:
        return vxd_ioctl(&vxd, (struct dioc_params *)esi);
    case CREATE_PROCESS:                /* EDX: the process id (process.c) */
        vxd_process_created(&vxd, edx);
        return 0;
    case DESTROY_PROCESS:
        vxd_process_destroyed(&vxd, edx);
        return 0;
    default:
        return 0;
    }
}

/* Register interface -> __cdecl, then carry = (result != 0). ECX and EDX
 * are kept; the C function keeps EBX, ESI, EDI and EBP. */
__declspec(naked) static void vxd_control(void)
{
    _asm {
        push    ecx
        push    edx
        push    edi
        push    esi
        push    edx
        push    ecx
        push    ebx
        push    eax
        call    nv50vxd_control
        add     esp, 24
        pop     edx
        pop     ecx
        cmp     eax, 1
        cmc
        ret
    }
}

/* ------------------------------------------------------------ 16-bit PM API
 * api.h "16-bit callers": the same requests as DeviceIoControl, with the
 * caller's 16:16 pointers in ECX/EDX translated through its LDT.
 *
 * The request's struct must lie inside the selector's limit (vxd/design.md
 * section 2, review 2026-11-06): a caller with a short segment would
 * otherwise have the VxD read or write past it. The descriptor comes from
 * _GetDescriptor and is trusted only when its base is the one
 * _SelectorMapFlat maps: a wrong reading of the service must not take
 * every call of the display driver down, so then the limits go unchecked,
 * said once on COM1. Refused: a selector that is not a present code or
 * data segment, an output buffer that is not writable data, an input
 * buffer in execute-only code, a struct that ends past the limit (for an
 * expand-down segment: starts at or below it). The first 16 refusals are
 * logged. */
#define DESC_P      0x00008000u     /* in the high dword: present */
#define DESC_S      0x00001000u     /* code or data, not a system descriptor */
#define DESC_CODE   0x00000800u
#define DESC_EXPDN  0x00000400u     /* data: expand-down */
#define DESC_W_R    0x00000200u     /* data: writable; code: readable */
#define DESC_B      0x00400000u     /* data: 32-bit (an expand-down segment ends at 4 GB, not 64 KB) */
#define DESC_G      0x00800000u     /* limit in 4 KB units */
static u32 pm_refused;
static nv_bool pm_desc_untrusted;

static const char *desc_refusal(u32 hi, u32 limit, u32 off, u32 size, nv_bool out)
{
    u32 upper = (hi & DESC_B) ? 0xFFFFFFFFu : 0xFFFFu;
    if (!(hi & DESC_P) || !(hi & DESC_S)) return "not a present code or data segment";
    if (out && ((hi & DESC_CODE) || !(hi & DESC_W_R))) return "not writable data";
    if (!out && (hi & DESC_CODE) && !(hi & DESC_W_R)) return "execute-only code";
    if (!(hi & DESC_CODE) && (hi & DESC_EXPDN)) {   /* valid offsets: limit + 1 .. upper */
        if (off <= limit || size - 1u > upper - off) return "the struct lies outside the expand-down segment";
        return NULL;
    }
    if (off > limit || size - 1u > limit - off) return "the struct ends past the selector's limit";
    return NULL;
}

static u32 far_to_linear(u32 vm, u32 code, u32 farp, u32 size, nv_bool out)
{
    u32 sel = farp >> 16, off = farp & 0xFFFFu, base, lo, hi, limit = 0, dbase;
    unsigned long long d;
    const char *why = NULL;
    if (!farp) return 0;
    base = vmm_selector_map_flat(vm, sel, 0);
    if (base == 0xFFFFFFFFu) {
        why = "no such selector";
        lo = hi = 0;
    } else {
        d = vmm_get_descriptor(sel, vm, 0);
        lo = (u32)d;
        hi = (u32)(d >> 32);
        dbase = (lo >> 16) | (hi & 0xFFu) << 16 | (hi & 0xFF000000u);
        limit = (lo & 0xFFFFu) | (hi & 0x000F0000u);
        if (hi & DESC_G) limit = limit << 12 | 0xFFFu;
        /* a selector of the VM's own memory below 1 MB + 64 KB (nv50.drv's
         * DGROUP, seen 2026-11-10: descriptor base 0001cbd0) is reached by the
         * VMM through the VM's high-linear alias: _SelectorMapFlat gives base +
         * CB_High_Linear (the control block's second dword, VMM.INC cb_s;
         * c2800000 in the system VM then), so both are right */
        if (dbase < 0x110000u && base - dbase == ((const u32 *)vm)[1]) dbase = base;
        if (!pm_desc_untrusted && (!d || dbase != base)) {
            pm_desc_untrusted = NV_TRUE;
            os_err("pm api: _GetDescriptor(%04x) gave %08x:%08x, base %08x, not _SelectorMapFlat's %08x: "
                   "selector limits go unchecked from now on", sel, hi, lo, dbase, base);
        }
        if (!pm_desc_untrusted) why = desc_refusal(hi, limit, off, size, out);
    }
    if (!why) return base + off;
    if (pm_refused++ < 16)
        os_err("pm api: request %x refused: %s buffer %04x:%04x, %u bytes: %s (limit %x, descriptor %08x:%08x)", code,
               out ? "out" : "in", sel, off, size, why, limit, hi, lo);
    return 0xFFFFFFFFu;
}

void __cdecl nv50vxd_pm_api(u32 vm, struct client_regs *r)
{
    struct dioc_params p;
    u32 e, in_size, out_size;
    os_memset(&p, 0, sizeof p);
    p.vm_handle = vm;
    p.io_control_code = r->eax;
    if (!vxd_ioctl_sizes(r->eax, &in_size, &out_size)) {
        e = ERROR_NOT_SUPPORTED;
    } else {
        p.in_buf = in_size ? far_to_linear(vm, r->eax, r->ecx, in_size, NV_FALSE) : 0;
        p.in_size = in_size;
        p.out_buf = out_size ? far_to_linear(vm, r->eax, r->edx, out_size, NV_TRUE) : 0;
        p.out_size = out_size;
        if (p.in_buf == 0xFFFFFFFFu || p.out_buf == 0xFFFFFFFFu) e = ERROR_INVALID_PARAMETER;
        else e = vxd_ioctl(&vxd, &p);
    }
    r->eax = e;
    if (e) r->eflags |= CLIENT_CF;
    else r->eflags &= ~CLIENT_CF;
}

/* VMM calls the PM API procedure with EBX = VM handle, EBP = client
 * registers. */
__declspec(naked) static void vxd_pm_api(void)
{
    _asm {
        push    ebp
        push    ebx
        call    nv50vxd_pm_api
        add     esp, 8
        ret
    }
}

