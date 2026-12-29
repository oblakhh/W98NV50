/* SPDX-License-Identifier: MIT */
/*
 * ioctl.c - DeviceIoControl requests on \\.\NV50CORE (api.h).
 *
 * Buffers are the calling process's linear addresses; W32_DEVICEIOCONTROL
 * runs in that process's context, so they are read and written directly
 * after the size checks. Results go back through out_buf and, when the
 * caller passed one, *bytes_returned. Core status codes (enum nv50_status)
 * are mapped to Win32 errors for GetLastError; the out structs carry the
 * detail where api.h has a status field.
 *
 * The engines are initialised on the first request that needs them
 * (BO_ALLOC, CHAN_CREATE), not at load: GET_INFO and REG_PEEK stay free of
 * side effects, and a failed init can be read back through the log.
 *
 * Owner of what a client allocates: 0 (nobody's, never reclaimed) unless
 * the client hands a BO to its process with BO_OWN or a channel with
 * CHAN_OWN (api.h); process.c and core/owner.c free those when Windows
 * destroys the process.
 */
#include "vxd.h"
#include "vxdlog.h"
#include "disp/disp.h"

static u32 reply(struct dioc_params *p, const void *data, u32 size)
{
    if (!p->out_buf || p->out_size < size) return ERROR_INSUFFICIENT_BUFFER;
    os_memcpy((void *)p->out_buf, data, size);
    if (p->bytes_returned) *(u32 *)p->bytes_returned = size;
    return 0;
}

static u32 request(struct dioc_params *p, void *in, u32 size)
{
    if (!p->in_buf || p->in_size < size) return ERROR_INVALID_PARAMETER;
    os_memcpy(in, (const void *)p->in_buf, size);
    return 0;
}

static u32 win32_error(int status)
{
    switch (status) {
    case NV50_OK:          return 0;
    case NV50_ERR_INVAL:   return ERROR_INVALID_PARAMETER;
    case NV50_ERR_NOMEM:   return ERROR_NOT_ENOUGH_MEMORY;
    case NV50_ERR_UNSUPP:  return ERROR_NOT_SUPPORTED;
    case NV50_ERR_TIMEOUT: return ERROR_TIMEOUT;
    case NV50_ERR_RANGE:   return ERROR_INVALID_DATA;
    default:               return ERROR_GEN_FAILURE;
    }
}

/* The display recovery's test switches
 * (docs/history/plans/display-recovery-plan.md section 9), DWORDs under
 * HKLM\Software\W98NV50\nv50 read at every MODE_SET, so a test arms them
 *   without a reboot: DispTest = kind << 8 | count, armed once per value (the
 *     same value again does nothing; a new value, or the value after a reboot,
 *     arms again): 1 the next count sets fail before they push (fail_set),
 *     2 the next count core inits take the first idle read as up
 *     (early_take), 3 the next init fails at step count (1-3, fail_init),
 *     4 the next count supervisor requests dropped (skip_super; kind 4
 *     with stage 1 wedges the engine: a session's last test), 5 the next
 *     count supervisor requests left unacked (stick_intr: the storm guard
 *     trips, interrupts are polled for the rest of the boot), 6 the storm
 *     guard allows count x 1000 passes (stuck_passes);
 *   DispFallback = the mode set's give-up B (nv50_disp_hooks.fallback):
 *     0 the engine initialised again and released LEAVE (the default), 1
 *     the old FULL release, 2 LEAVE without the re-init. */
static u32 disptest_armed;

static void disp_test_switches(void)
{
    u32 v = 0, kind, count;
    if (vxd_reg_number("DispFallback", &v)) v = 0;
    if (v > 2) {
        os_warn("disp: DispFallback %u is not 0, 1 or 2: 0", v);
        v = 0;
    }
    if (v != nv50_disp_hooks.fallback) os_warn("disp: DispFallback %u (give-up B: %s)", v,
                                               v == 1 ? "the FULL release" : v == 2 ? "LEAVE without a re-init" : "re-init, LEAVE");
    nv50_disp_hooks.fallback = v;
    v = 0;
    if (vxd_reg_number("DispTest", &v)) v = 0;
    if (v == disptest_armed) return;
    disptest_armed = v;
    if (!v) return;
    kind = v >> 8;
    count = v & 0xff;
    switch (kind) {
    case 1: nv50_disp_hooks.fail_set = count; break;
    case 2: nv50_disp_hooks.early_take = count; break;
    case 3:
        if (count < 1 || count > 3) { os_warn("disp: DispTest %04x: kind 3 takes the init step 1-3", v); return; }
        nv50_disp_hooks.fail_init = count;
        nv50_disp_hooks.fail_init_count = 1;
        break;
    case 4: nv50_disp_hooks.skip_super = count; break;
    case 5: nv50_disp_hooks.stick_intr = count; break;
    case 6: nv50_disp_hooks.stuck_passes = count * 1000u; break;
    default: os_warn("disp: DispTest %04x: no kind %u", v, kind); return;
    }
    os_warn("disp: DispTest %04x: TEST HOOK armed: %s %u", v,
            kind == 1 ? "fail_set" : kind == 2 ? "early_take" : kind == 3 ? "fail_init at step" : kind == 4 ? "skip_super" :
            kind == 5 ? "stick_intr" : "stuck_passes x 1000:", count);
}

static int ensure_ready(struct vxd_state *v)
{
    int r;
    if (v->ready) return NV50_OK;
    if (!v->open || v->init_tried) return NV50_ERR_HW;
    v->init_tried = NV_TRUE;
    os_info("init: engines, first client request");
    r = nv50_core_init(&v->core);
    if (r != NV50_OK) {
        os_err("init: nv50_core_init failed (%d)", r);
        return r;
    }
    r = nv50_scanout_map(&v->core);
    if (r != NV50_OK) {
        os_err("init: scanout map failed (%d)", r);
        return r;
    }
    v->ready = NV_TRUE;
    os_info("init: ready, PMC_ENABLE %08x", nv_rd32(&v->core, 0x000200));
    return NV50_OK;
}

static u32 ioctl_do(struct vxd_state *v, struct dioc_params *p)
{
    struct nv50_core *c = &v->core;
    u32 e;
    int r;

    switch (p->io_control_code) {
    case DIOC_OPEN:
    case DIOC_CLOSEHANDLE:
        return 0;
    default:
        /* after System_Exit the card is quiesced (main.c vxd_system_exit):
         * BAR1 and BAR3 are linear again and nothing of the core may run */
        if (v->exited) return ERROR_GEN_FAILURE;
        break;
    }

    switch (p->io_control_code) {

    case NV50_IOCTL_GET_INFO: {
        struct nv50_info info;
        nv50_core_get_info(c, &info);
        if (!v->open) info.chipset = 0;        /* client sees "no device" */
        return reply(p, &info, sizeof info);
    }

    case NV50_IOCTL_REG_PEEK: {
        /* Read-only, any build: reads have no side effects on the
         * registers clients are expected to look at (ids, scanout state). */
        struct nv50_reg_in in;
        struct nv50_reg_out out;
        if (!v->open) return ERROR_GEN_FAILURE;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if ((in.offset & 3u) || in.offset >= c->bar0.size) return ERROR_INVALID_PARAMETER;
        out.value = nv_rd32(c, in.offset);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_BO_ALLOC: {
        struct nv50_bo_alloc_in in;
        struct nv50_bo_alloc_out out;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        os_memset(&out, 0, sizeof out);
        if ((r = nv50_bo_alloc(c, &in, 0, &out)) != NV50_OK) return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_BO_FREE: {
        struct nv50_bo_free_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        r = nv50_bo_free_client(c, in.handle, in.chan, in.fence_seq);
        vxd_process_gamma_check(v, 0);  /* the ramp's program gave up its last buffer: the gamma rule */
        return win32_error(r);
    }

    case NV50_IOCTL_BO_OWN: {
        struct nv50_bo_own_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        if (!vxd_process_alive(in.pid)) {
            vxd_process_refused("BO_OWN", "buffer", in.handle, in.pid, p->process_tag);
            return ERROR_INVALID_PARAMETER;
        }
        vxd_process_learn(in.pid, p->process_tag);
        return win32_error(nv50_bo_own(c, in.handle, in.pid));
    }

    /* api.h CHAN_OWN (opengl-plan G4): nv50gl.dll's channel, destroyed by
     * core/owner.c when the process dies; one line per channel (one per
     * process that uses OpenGL) */
    case NV50_IOCTL_CHAN_OWN: {
        struct nv50_chan_own_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        if (!vxd_process_alive(in.pid)) {
            vxd_process_refused("CHAN_OWN", "channel", in.chan, in.pid, p->process_tag);
            return ERROR_INVALID_PARAMETER;
        }
        vxd_process_learn(in.pid, p->process_tag);
        r = nv50_chan_own(c, in.chan, in.pid);
        if (r == NV50_OK) os_info("chan %u: owned by process %08x", in.chan, in.pid);
        else os_warn("CHAN_OWN %u for process %08x refused: no such channel, owned already, or a shared one", in.chan, in.pid);
        return win32_error(r);
    }

    case NV50_IOCTL_BO_STATS: {
        struct nv50_bo_stats_out out;
        if (v->ready) nv50_bo_stats(c, &out);
        else os_memset(&out, 0, sizeof out);
        out.processes = vxd_processes();
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_CHAN_CREATE: {
        struct nv50_chan_create_in in;
        struct nv50_chan_create_out out;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        os_memset(&out, 0, sizeof out);
        if ((r = nv50_chan_create(c, &in, 0, &out)) != NV50_OK) return win32_error(r);
        os_info("chan %u: pb %08x ib %08x ctrl %08x fence %08x", out.chan, out.pb_lin, out.ib_lin,
                out.ctrl_lin, out.fence_lin);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_CHAN_DESTROY: {
        struct nv50_chan_destroy_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        r = nv50_chan_destroy_client(c, in.chan);
        vxd_process_gamma_check(v, 0);
        return win32_error(r);
    }

    /* The native display path (core/disp/native.c, modeset M7). MODE_LIST
     * probes (ROM, DCB, EDID) and needs the core up; MODE_SET initialises
     * the display engine on the first call and after a MODE_RELEASE, and
     * starts the supervisor tick (main.c) that runs the stages the ISR
     * records outside any wait. Every step logs to COM1. */
    /* API 9: MODE_LIST takes the primary port the caller applies (each
     * mode's verdict for that screen); without an in buffer the stored
     * setting's. After a successful probe the refresh rates the primary
     * takes go into the display class key's MODES values for Display
     * Properties (registry.c vxd_modes_refresh). */
    case NV50_IOCTL_MODE_LIST: {
        static struct nv50_mode_list_out out;    /* 2 KB: not on the VxD stack */
        struct nv50_mode_list_in in;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        in.primary = v->settings.primary;
        in.reserved = 0;
        if (p->in_buf && p->in_size >= sizeof in && (e = request(p, &in, sizeof in)) != 0) return e;
        os_info("ioctl: MODE_LIST for primary port %u", in.primary);
        r = nv50_mode_list(c, &in, &out);
        os_info("ioctl: MODE_LIST -> %d, %u mode(s)%s", r, out.count, (out.count && (out.modes[0].flags & NV50_MODEF_NATIVE)) ? " (native)" : "");
        if (r != NV50_OK) return win32_error(r);
        vxd_modes_refresh(v, &out);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_DISP_PORTS: {
        struct nv50_disp_ports_out out;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        r = nv50_disp_ports(c, &out);
        if (r != NV50_OK) return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    /* API 9 (no bump): the ports looked at again (the tab when it is shown,
     * nv50.drv on the settings escape); a line only when something changed
     * (native.c logs it) */
    case NV50_IOCTL_DISP_RESCAN: {
        struct nv50_disp_rescan_out out;
        u32 t = 0;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        /* RescanTest (a DWORD beside DispTest, read at every rescan): port
         * 2's DAC load test answers its low byte, so a VM without a second
         * screen can plug one in (1: a screen without EDID; 0: the DAC's
         * own answer again), port 1's its second byte (0x101: both, for a
         * card whose screen is on port 3) */
        if (vxd_reg_number("RescanTest", &t)) t = 0;
        if ((t & 0xffu) != nv50_native_hooks.load[1]) {
            os_warn("native: RescanTest %u: TEST HOOK: port 2's load test answers %u from now on", t, t & 0xffu);
            nv50_native_hooks.load[1] = t & 0xffu;
        }
        if (((t >> 8) & 0xffu) != nv50_native_hooks.load[0]) {
            os_warn("native: RescanTest %u: TEST HOOK: port 1's load test answers %u from now on", t, (t >> 8) & 0xffu);
            nv50_native_hooks.load[0] = (t >> 8) & 0xffu;
        }
        /* EdidTest (read at every rescan): 1 reads every port's EDID once
         * more and logs it, the primary's too, probing the ports first when
         * nothing has (the VBE path): a probe's look at the DDC lines */
        t = 0;
        if (!vxd_reg_number("EdidTest", &t) && t == 1) {
            nv50_native_probe(c);
            nv50_native_edid_test(c);
        }
        r = nv50_disp_rescan(c, &out);
        if (r != NV50_OK) return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    /* API 9: the tab's "Identify ports" (on, then off 3 s later) */
    case NV50_IOCTL_DISP_IDENTIFY: {
        struct nv50_disp_identify_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        r = nv50_disp_identify(c, in.on);
        os_info("ioctl: DISP_IDENTIFY %u -> %d", in.on, r);
        return win32_error(r);
    }

    case NV50_IOCTL_MODE_SET: {
        struct nv50_mode_set_in in;
        struct nv50_mode_set_out out;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if ((r = ensure_ready(v)) != NV50_OK) return win32_error(r);
        os_info("ioctl: MODE_SET id %u refresh %u flags %x primary %u secondary %u scale %u/%u/%u", in.id, in.refresh, in.flags,
                in.primary, in.secondary, in.scale1, in.scale2, in.scale3);
        disp_test_switches();
        vxd_minivdd_switches();
        vxd_process_gamma_mode_set(v);
        r = nv50_mode_set(c, &in, &out);
        /* the framebuffer's VRAM offset is what every client must draw at
         * (API 5): a dark screen with a wrong base is diagnosed from here
         * and nv50.drv's "framebuffer at VRAM" line in debugcon */
        os_info("ioctl: MODE_SET -> %d: %ux%ux%u pitch %u at VRAM %x; head 0 port %u picture %ux%u on %ux%u @ %u Hz; "
                "secondary port %u %ux%u @ %u Hz (why %u)", r, out.width, out.height, out.bpp, out.fb_pitch, out.fb_offset,
                out.primary, out.view_width, out.view_height, out.out_width, out.out_height, out.refresh, out.secondary,
                out.sec_width, out.sec_height, out.sec_refresh, out.sec_why);
        /* the tick starts only with a mode up
         * (docs/history/plans/display-recovery-plan.md G8); a failure that
         * gave the engine up (released or down) stops it, one that left it
         * up (no memory for the LUT) keeps it */
        if (r == NV50_OK && c->disp) vxd_disp_tick_start();
        else if (r != NV50_OK && (!c->disp || c->disp->released)) vxd_disp_tick_stop();
        if (r != NV50_OK) return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_MODE_RELEASE: {
        struct nv50_mode_release_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        os_info("ioctl: MODE_RELEASE reason %u policy %u", in.reason, in.policy);
        r = nv50_mode_release(c, in.reason, in.policy);
        /* released: the VBIOS may take the channel (policy LEAVE keeps the
         * engine), so no polling until the next MODE_SET starts the tick */
        vxd_disp_tick_stop();
        os_info("ioctl: MODE_RELEASE -> %d, engine %s", r, c->disp ? "still up (leave)" : "down");
        return win32_error(r);
    }

    /* The hardware cursor (M8, core/disp/curs.c). CURSOR_SET reads the
     * shape's masks from the caller's linear address (a ring-3 buffer in
     * the current context, as the in/out buffers are); the core converts
     * and shows it. nv50.drv moves the cursor through the user page GET_INFO
     * maps (curs_lin), CURSOR_MOVE is for the other clients. Neither logs
     * per call (SetCursor is frequent; a MoveCursor client more so). */
    case NV50_IOCTL_CURSOR_SET: {
        struct nv50_cursor_set_in in;
        struct nv50_cursor_set_out out;
        const u8 *bits = NULL;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        if (!(in.flags & NV50_CURSORF_HIDE)) {
            if (!in.bits_lin || in.bits_size > 64u * 8u + 64u * 64u * 4u) return ERROR_INVALID_PARAMETER;
            bits = (const u8 *)in.bits_lin;
        }
        r = nv50_cursor_set(c, &in, bits, &out);
        if (r != NV50_OK && r != NV50_ERR_UNSUPP) os_warn("ioctl: CURSOR_SET -> %d (mode %u reason %u)", r, out.mode, out.reason);
        if (r != NV50_OK) return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_CURSOR_MOVE: {
        struct nv50_cursor_move_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        return win32_error(nv50_cursor_move(c, (s32)in.x, (s32)in.y));
    }

    case NV50_IOCTL_SCANOUT_BASE: {
        struct nv50_scanout_base_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        return win32_error(nv50_scanout_base(c, in.vram_offset, in.wait_vblank != 0));
    }

    case NV50_IOCTL_SCANOUT_STATUS: {
        struct nv50_scanout_status_out out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_scanout_status(c, &out);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_PALETTE_SET: {
        static struct nv50_palette_set_in in;    /* 1 KB: not on the VxD stack */
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        return win32_error(nv50_palette_set(c, in.first, in.count, in.rgb));
    }

    /* the gamma ramp (api.h GAMMA_*): from nv50.drv's DDIGammaRamp (GDI's
     * SetDeviceGammaRamp, where DirectDraw's and Direct3D's gamma controls
     * end) and from tests; 1.5-2 KB structs, not on the VxD stack. The PM
     * API's requests carry no DIOC process tag. */
    case NV50_IOCTL_GAMMA_SET: {
        static struct nv50_gamma in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        return win32_error(vxd_process_gamma(v, &in, p->process_tag == 0));
    }

    case NV50_IOCTL_GAMMA_GET: {
        static struct nv50_gamma out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_gamma_get(c, &out);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_GAMMA_LUT: {
        static struct nv50_gamma_lut_out out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_gamma_lut(c, &out);
        return reply(p, &out, sizeof out);
    }

    /* api.h SCREEN_GET/SCREEN_SET (opengl-plan G4): the desktop as
     * nv50.drv reports it, around every mode set and at its screen
     * switches (through the PM API, at INT 2Fh time too); the GET comes
     * at every OpenGL swap and does not log. Neither needs the engines
     * (core/screen.c checks the window when they are up). */
    case NV50_IOCTL_SCREEN_GET: {
        struct nv50_screen out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_screen_get(c, &out);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_SCREEN_SET: {
        struct nv50_screen in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        return win32_error(nv50_screen_set(c, &in));
    }

    case NV50_IOCTL_SUBMIT: {
        struct nv50_submit_in in;
        struct nv50_submit_out out;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        if ((r = nv50_chan_submit(c, in.chan, in.ib_first, in.ib_count, &out.fence_seq)) != NV50_OK)
            return win32_error(r);
        return reply(p, &out, sizeof out);
    }

    /* The driver's settings (api.h API 8,
     * docs/history/plans/drivertab-plan.md): kept here for every reader, read
     * from the registry at load and written back by every SET that changed a
     * value (registry.c, T2). SET logs what it stored; GET logs nothing (the
     * HAL reads it while flipping). A changed fan mode or floor applies at
     * once (T4); the floor is clamped to the VBIOS's range first when the
     * driver drives the fan. */
    case NV50_IOCTL_SETTINGS_GET:
        return reply(p, &v->settings, sizeof v->settings);

    case NV50_IOCTL_SETTINGS_SET: {
        struct nv50_settings in;
        const struct nv50_settings *s = &v->settings;
        u32 changed, clamped, fan = 0;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (v->open && c->therm.ok && in.fan_fixed <= 100 && nv50_therm_clamp_fixed(&c->therm, in.fan_fixed) != in.fan_fixed) {
            in.fan_fixed = nv50_therm_clamp_fixed(&c->therm, in.fan_fixed);
            fan = NV50_SETTING_FAN_FIXED;
        }
        changed = nv50_settings_store(&v->settings, &in, &clamped);
        clamped |= fan;
        os_info("settings: SET gen %u: primary port %u, secondary %s, scaling %u/%u/%u, vsync %u, frame limit %u fps "
                "(0 none), fan mode %u at %u %%, anisotropy %u, fsaa %u, taa %s (changed %x, clamped %x)", s->gen,
                s->primary, s->secondary ? "on" : "off", s->scale1, s->scale2, s->scale3, s->vsync, s->fps_max, s->fan_mode,
                s->fan_fixed, s->aniso, s->fsaa, s->flags & NV50_FLAG_TAA ? "on" : "off", changed, clamped);
        if (changed) vxd_settings_save(v);
        /* the DOS box switches too: the GeForce tab writes ShadowLfb and then
         * sends this with nothing changed, since a DOS box brings no MODE_SET */
        vxd_minivdd_switches();
        if (v->open && (changed & (NV50_SETTING_FAN_MODE | NV50_SETTING_FAN_FIXED)))
            nv50_therm_set_mode(c, s->fan_mode, s->fan_fixed);
        if (!p->out_buf) return 0;      /* the stored copy back is optional */
        return reply(p, s, sizeof *s);
    }

    /* The fan (T4). GET: the sensor read now, the duty, the mode and the
     * VBIOS's curve; no log (the tab asks every second). SET: a mode now,
     * not stored (SETTINGS_SET persists), logged by core/therm.c;
     * ERROR_NOT_SUPPORTED when the driver does not drive this fan. */
    case NV50_IOCTL_THERM_GET: {
        struct nv50_therm_info_out out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_therm_info(c, &out);
        return reply(p, &out, sizeof out);
    }

    case NV50_IOCTL_THERM_SET: {
        struct nv50_therm_set_in in;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->open) return ERROR_GEN_FAILURE;
        if (in.mode > NV50_FAN_VBIOS || in.flags) return ERROR_INVALID_PARAMETER;
        if (!c->therm.ok) return ERROR_NOT_SUPPORTED;
        nv50_therm_set_mode(c, in.mode, in.fixed);
        return 0;
    }

    /* Read only, no log: the HAL asks every couple of seconds while it
     * profiles (hal32/prof.c). */
    case NV50_IOCTL_CLOCKS_GET: {
        struct nv50_clocks out;
        if (!v->open) return ERROR_GEN_FAILURE;
        nv50_clk_read(c, &out);
        return reply(p, &out, sizeof out);
    }

    /* The log ring (api.h "log", vxd/log.c): with or without the card,
     * and never logged per call (the HAL may send a line per frame). */
    case NV50_IOCTL_LOG_WRITE: {
        static char line[256];
        e = vxd_log_write(p);
        if (!e && vxd_log_take_start(line, sizeof line)) vxd_start_report(v, line);
        return e;
    }

    case NV50_IOCTL_LOG_READ:
        return vxd_log_read(p);

    case NV50_IOCTL_FENCE_WAIT: {
        struct nv50_fence_wait_in in;
        struct nv50_fence_wait_out out;
        if ((e = request(p, &in, sizeof in)) != 0) return e;
        if (!v->ready) return ERROR_GEN_FAILURE;
        /* the wait spins in ring 0 and Win9x runs nothing else meanwhile:
         * at most 10 s from a client (clients wait in 50 ms slices) */
        out.status = (u32)nv50_fence_wait(c, in.chan, in.seq, in.timeout_ms < 10000u ? in.timeout_ms : 10000u);
        out.current_seq = nv50_fence_current(c, in.chan);
        return reply(p, &out, sizeof out);
    }

    default:
        return ERROR_NOT_SUPPORTED;
    }
}

/* One request. in_request tells the mini-VDD's calls (minivdd.c) that
 * they arrived inside one (a fault's text screen while the VxD works):
 * they leave the engine alone then. */
u32 vxd_ioctl(struct vxd_state *v, struct dioc_params *p)
{
    u32 e;
    v->in_request++;
    e = ioctl_do(v, p);
    v->in_request--;
    return e;
}

nv_bool vxd_ioctl_sizes(u32 code, u32 *in_size, u32 *out_size)
{
    u32 i = 0, o = 0;
    switch (code) {
    case NV50_IOCTL_GET_INFO:     o = sizeof(struct nv50_info); break;
    case NV50_IOCTL_REG_PEEK:     i = sizeof(struct nv50_reg_in); o = sizeof(struct nv50_reg_out); break;
    case NV50_IOCTL_BO_ALLOC:     i = sizeof(struct nv50_bo_alloc_in); o = sizeof(struct nv50_bo_alloc_out); break;
    case NV50_IOCTL_BO_FREE:      i = sizeof(struct nv50_bo_free_in); break;
    case NV50_IOCTL_BO_OWN:       i = sizeof(struct nv50_bo_own_in); break;
    case NV50_IOCTL_BO_STATS:     o = sizeof(struct nv50_bo_stats_out); break;
    case NV50_IOCTL_CHAN_CREATE:  i = sizeof(struct nv50_chan_create_in); o = sizeof(struct nv50_chan_create_out); break;
    case NV50_IOCTL_CHAN_DESTROY: i = sizeof(struct nv50_chan_destroy_in); break;
    case NV50_IOCTL_CHAN_OWN:     i = sizeof(struct nv50_chan_own_in); break;
    case NV50_IOCTL_SUBMIT:       i = sizeof(struct nv50_submit_in); o = sizeof(struct nv50_submit_out); break;
    case NV50_IOCTL_FENCE_WAIT:   i = sizeof(struct nv50_fence_wait_in); o = sizeof(struct nv50_fence_wait_out); break;
    case NV50_IOCTL_MODE_LIST:    i = sizeof(struct nv50_mode_list_in); o = sizeof(struct nv50_mode_list_out); break;
    case NV50_IOCTL_DISP_PORTS:   o = sizeof(struct nv50_disp_ports_out); break;
    case NV50_IOCTL_DISP_RESCAN:  o = sizeof(struct nv50_disp_rescan_out); break;
    case NV50_IOCTL_DISP_IDENTIFY: i = sizeof(struct nv50_disp_identify_in); break;
    case NV50_IOCTL_MODE_SET:     i = sizeof(struct nv50_mode_set_in); o = sizeof(struct nv50_mode_set_out); break;
    case NV50_IOCTL_MODE_RELEASE: i = sizeof(struct nv50_mode_release_in); break;
    case NV50_IOCTL_SCANOUT_BASE: i = sizeof(struct nv50_scanout_base_in); break;
    case NV50_IOCTL_SCANOUT_STATUS: o = sizeof(struct nv50_scanout_status_out); break;
    case NV50_IOCTL_PALETTE_SET:  i = sizeof(struct nv50_palette_set_in); break;
    case NV50_IOCTL_GAMMA_SET:    i = sizeof(struct nv50_gamma); break;
    case NV50_IOCTL_GAMMA_GET:    o = sizeof(struct nv50_gamma); break;
    case NV50_IOCTL_GAMMA_LUT:    o = sizeof(struct nv50_gamma_lut_out); break;
    case NV50_IOCTL_SCREEN_GET:   o = sizeof(struct nv50_screen); break;
    case NV50_IOCTL_SCREEN_SET:   i = sizeof(struct nv50_screen); break;
    case NV50_IOCTL_CURSOR_SET:   i = sizeof(struct nv50_cursor_set_in); o = sizeof(struct nv50_cursor_set_out); break;
    case NV50_IOCTL_CURSOR_MOVE:  i = sizeof(struct nv50_cursor_move_in); break;
    case NV50_IOCTL_SETTINGS_GET: o = sizeof(struct nv50_settings); break;
    case NV50_IOCTL_SETTINGS_SET: i = sizeof(struct nv50_settings); o = sizeof(struct nv50_settings); break;
    case NV50_IOCTL_CLOCKS_GET:   o = sizeof(struct nv50_clocks); break;
    case NV50_IOCTL_THERM_GET:    o = sizeof(struct nv50_therm_info_out); break;
    case NV50_IOCTL_THERM_SET:    i = sizeof(struct nv50_therm_set_in); break;
    /* LOG_READ's out buffer has no fixed size: DeviceIoControl only */
    case NV50_IOCTL_LOG_WRITE:    i = sizeof(struct nv50_log_write_in); o = sizeof(struct nv50_log_write_out); break;
    default: return NV_FALSE;
    }
    *in_size = i;
    *out_size = o;
    return NV_TRUE;
}

