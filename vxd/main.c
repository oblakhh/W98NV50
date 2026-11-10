/*
 * main.c - nv50core.vxd: Device Descriptor Block and control procedure.
 *
 * A dynamically loadable VxD. For now it is loaded by a client's
 * CreateFile("\\\\.\\NV50CORE.VXD") (tools/win98/nvinfo) and unloaded when
 * the last FILE_FLAG_DELETE_ON_CLOSE handle closes; the display driver will
 * later load it at boot. On load it finds and maps the card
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

void __cdecl nv50vxd_fan_tick(void)
{
    fan_timeout = 0;
    if (!fan_on) return;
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

/* The settings' fan mode (docs/drivertab-plan.md T4) from the start; a
 * fixed floor below the VBIOS's minimum is raised to it in the VxD's copy
 * too, so SETTINGS_GET shows what runs. The tick runs in every mode (in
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
 * the ISR's error records. A VMM time-out callback runs at event time, not
 * inside a ring-0 ioctl, so it never interleaves with a mode set's poll;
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
    int r;
    vxd_log_init();                     /* the ring and LogTo, before the first line */
    (void)os_time_us();                 /* calibrates the TSC now; stamps count from the first line, 0 before this */
    os_info("nv50core.vxd %u.%u: %s, api %u, sys VM %08x", NV50VXD_MAJOR, NV50VXD_MINOR,
            msg == DEVICE_INIT ? "static" : "dynamic", NV50CORE_API_VERSION, vmm_get_sys_vm_handle());
    vxd_settings_load(&vxd);            /* the registry, before any client can ask */
    r = nv50_core_open(&vxd.core);
    vxd.open = r == NV50_OK;
    if (!vxd.open) os_err("nv50_core_open failed (%d); staying loaded for GET_INFO", r);
    else fan_start();
    return 0;
}

static void vxd_exit(void)
{
    vxd_disp_tick_stop();
    fan_stop();
    if (vxd.open) nv50_core_close(&vxd.core);   /* fini: channels, BOs, BAR1 back to linear */
    vxd.open = vxd.ready = vxd.init_tried = NV_FALSE;
    os_info("nv50core.vxd: unloaded");
    vxd_log_fini();
}

u32 __cdecl nv50vxd_control(u32 msg, u32 vm, u32 ecx, u32 edx, u32 esi, u32 edi)
{
    (void)ecx; (void)edi;
    if (msg < 64 && !(seen_msgs[msg >> 5] & (1u << (msg & 31)))) {
        seen_msgs[msg >> 5] |= 1u << (msg & 31);
        os_info("control: first message %02x (vm %08x edx %08x esi %08x)", msg, vm, edx, esi);
    }
    switch (msg) {
    case DEVICE_INIT:
    case SYS_DYNAMIC_DEVICE_INIT:
        return vxd_init(msg);
    case SYS_DYNAMIC_DEVICE_EXIT:
        vxd_exit();
        return 0;
    case W32_DEVICEIOCONTROL:
        return vxd_ioctl(&vxd, (struct dioc_params *)esi);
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
 * caller's 16:16 pointers in ECX/EDX translated through its LDT. */
static u32 far_to_linear(u32 vm, u32 farp)
{
    u32 base;
    if (!farp) return 0;
    base = vmm_selector_map_flat(vm, farp >> 16, 0);
    return base == 0xFFFFFFFFu ? 0xFFFFFFFFu : base + (farp & 0xFFFFu);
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
        p.in_buf = in_size ? far_to_linear(vm, r->ecx) : 0;
        p.in_size = in_size;
        p.out_buf = out_size ? far_to_linear(vm, r->edx) : 0;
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

