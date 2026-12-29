/* SPDX-License-Identifier: MIT */
/*
 * vxd.c - what gl/ needs from the system (gl/gl_os.h), over nv50core.vxd
 * (docs/history/plans/opengl-plan.md 4.3; core/include/nv50core/api.h).
 *
 * One handle and one channel per process. The channel is created at
 * gl_drv_open (the first context): CHAN_CREATE as NV50_CLIENT_GL with a
 * 1 MiB pushbuffer and 2048 IB entries, handed to the process with
 * CHAN_OWN, so that the VxD destroys it when the process dies; every
 * buffer object is handed over with BO_OWN the same way. The pushbuffer,
 * the IB ring and the control page are the linear addresses CHAN_CREATE
 * returns, written from ring 3 (no ioctl per submission); VRAM buffers
 * the CPU writes (the vertex ring, program code, the staging buffer)
 * are BAR1 addresses from BO_ALLOC, the read-back buffer (GL_BO_SYSMEM)
 * the linear address of the pinned system memory the core allocated.
 *
 * Fences are the channel's reference counter (pb_ref, as nv50hal.dll):
 * polled on the control page; after 2 s a FENCE_WAIT that cannot succeed
 * makes the core write its PGRAPH/PFIFO hang dump, then the wait fails
 * and gl/ marks the channel lost (rule 7).
 *
 * The log goes where the other parts write theirs (api.h "log"): port
 * 0xE9 in the VM, the VxD's ring on a PC, as LOG_WRITE's answer says.
 */
#include "gl32.h"
#include "pb.h"
#include "pb_nv50.h"
#include "../hal32/games.h"

#define GL_PB_BYTES   (1u << 20)
#define GL_IB_ENTRIES 2048u
#define WAIT_MS       2000u

static HANDLE dev = INVALID_HANDLE_VALUE;
static int dev_state;                   /* 0 not tried, 1 usable, 2 not usable (logged) */
static u32 pci_id;                      /* GET_INFO pci_id at glv_open, for GL_RENDERER (gl_os pci_id) */
static DWORD log_targets;
static struct pb pb;
static DWORD chan;

/* ------------------------------------------------------------ the log */

static void port_out(const char *s, DWORD n)
{
    if (n) __asm__ volatile("rep outsb" : "+S"(s), "+c"(n) : "d"(0xE9) : "memory");
}

static DWORD ioctl(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD got;
    if (dev == INVALID_HANDLE_VALUE) return ERROR_DEV_NOT_EXIST;
    if (!DeviceIoControl(dev, code, in, in_size, out, out_size, &got, NULL)) return GetLastError();
    return 0;
}

static void log_raw(const char *s, DWORD n)
{
    struct nv50_log_write_in in;
    struct nv50_log_write_out o;
    if (dev == INVALID_HANDLE_VALUE)
        dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (!log_targets) {
        log_targets = NV50_LOGT_PORT;   /* no VxD, or one from before LOG_WRITE: the port */
        ZeroMemory(&in, sizeof in);
        o.targets = 0;
        if (ioctl(NV50_IOCTL_LOG_WRITE, &in, sizeof in, &o, sizeof o) == 0 &&
            (o.targets & (NV50_LOGT_PORT | NV50_LOGT_RING)))
            log_targets = o.targets & (NV50_LOGT_PORT | NV50_LOGT_RING);
    }
    if (log_targets & NV50_LOGT_PORT) port_out(s, n);
    if (log_targets & NV50_LOGT_RING) {
        in.text_lin = (DWORD)s;
        in.len = n > NV50_LOG_WRITE_MAX ? NV50_LOG_WRITE_MAX : n;
        in.flags = in.reserved = 0;
        ioctl(NV50_IOCTL_LOG_WRITE, &in, sizeof in, NULL, 0);
    }
}

void glv_log(const char *fmt, ...)
{
    char line[1100];
    va_list ap;
    int n;
    lstrcpyA(line, "gl: ");
    va_start(ap, fmt);
    n = 4 + wvsprintfA(line + 4, fmt, ap);      /* at most 1024 characters */
    va_end(ap);
    line[n++] = '\r';
    line[n++] = '\n';
    log_raw(line, (DWORD)n);
}

/* gl/'s lines come formatted and prefixed */
static void os_log(void *ctx, const char *text)
{
    char line[600];
    int n = 0;
    (void)ctx;
    while (text[n] && n < (int)sizeof line - 2) line[n] = text[n], n++;
    line[n++] = '\r';
    line[n++] = '\n';
    log_raw(line, (DWORD)n);
}

/* ------------------------------------------------------------ the VxD */

int glv_open(void)
{
    struct nv50_info info;
    struct nv50_screen scr;
    DWORD e;
    if (dev_state) return dev_state != 1;
    dev_state = 2;
    if (dev == INVALID_HANDLE_VALUE)
        dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) {
        glv_log("cannot open %s (error %lu): no pixel formats", NV50CORE_DEVICE_NAME, GetLastError());
        return 1;
    }
    ZeroMemory(&info, sizeof info);
    if ((e = ioctl(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info)) != 0 || info.api_version != NV50CORE_API_VERSION) {
        glv_log("nv50core.vxd: GET_INFO error %lu, API %lu, want %u: no pixel formats", e, (DWORD)info.api_version,
                NV50CORE_API_VERSION);
        return 1;
    }
    /* a VxD from before SCREEN_GET (and CHAN_OWN, which came with it)
     * cannot tell the swap where the desktop is */
    if ((e = ioctl(NV50_IOCTL_SCREEN_GET, NULL, 0, &scr, sizeof scr)) != 0) {
        glv_log("nv50core.vxd: SCREEN_GET error %lu (a VxD from before it): no pixel formats", e);
        return 1;
    }
    pci_id = info.pci_id;
    dev_state = 1;
    return 0;
}

void glv_close(void)
{
    if (dev != INVALID_HANDLE_VALUE) CloseHandle(dev);
    dev = INVALID_HANDLE_VALUE;
    dev_state = 0;
    log_targets = 0;
}

int glv_screen(struct nv50_screen *s)
{
    ZeroMemory(s, sizeof *s);
    return ioctl(NV50_IOCTL_SCREEN_GET, NULL, 0, s, sizeof *s) != 0;
}

int glv_scanout(struct nv50_scanout_status_out *st)
{
    ZeroMemory(st, sizeof *st);
    return ioctl(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st) != 0 || !st->total;
}

/* The driver's settings (SETTINGS_GET; api.h: vsync and fps_max are the
 * swap's, core/settings.c nv50_flip_rule), as nv50hal.dll reads them
 * (hal32/vxd.c hal_settings): at the first context and at most every
 * 250 ms after it, since the tab or nvset may change them while a game
 * runs; clamped again here, with this game's own values over them. A read
 * that fails keeps the last copy, the defaults before the first. */
#define SETTINGS_MS 250u
static struct nv50_profile own;

/* DllMain, once: this program's own settings */
void glv_game(void)
{
    static char line[GAMES_LINE];
    games_lookup(&own, line);
    glv_log("settings: %s", line);
}

const struct nv50_settings *glv_settings(int now)
{
    static struct nv50_settings cur;
    static DWORD tick, state;           /* 0 never read, 1 read, 2 the last read failed */
    struct nv50_settings s;
    DWORD t = GetTickCount(), e;
    if (state && !now && t - tick < SETTINGS_MS) return &cur;
    tick = t;
    ZeroMemory(&s, sizeof s);
    if ((e = ioctl(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) != 0) {
        if (state == 0) {
            nv50_settings_defaults(&cur);
            nv50_profile_apply(&own, &cur, &cur);
        }
        if (state != 2) glv_log("SETTINGS_GET: error %lu; %s", e, state ? "the last settings read stay" : "the default settings");
        state = 2;
        return &cur;
    }
    nv50_profile_apply(&own, &s, &s);
    if (state != 1 || s.gen != cur.gen)
        glv_log("settings gen %lu: vsync %lu (0 application, 1 on, 2 off), frame limit %lu fps (0 none), anisotropy %lu "
                "(0 application), fsaa %lu (0 application), taa %s", (DWORD)s.gen, (DWORD)s.vsync, (DWORD)s.fps_max,
                (DWORD)s.aniso, (DWORD)s.fsaa, s.flags & NV50_FLAG_TAA ? "on" : "off");
    cur = s;
    state = 1;
    return &cur;
}

DWORD WINAPI K32_ConfirmWin16Lock(void);        /* KERNEL32 ordinal 96 (hal32/k32ord.def) */
DWORD glv_win16(void)
{
    return K32_ConfirmWin16Lock();
}

/* ------------------------------------------------------------ gl_os */

static void *os_alloc(void *ctx, u32 bytes)
{
    (void)ctx;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes ? bytes : 1);
}

static void os_free(void *ctx, void *p)
{
    (void)ctx;
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

static int os_bo_alloc(void *ctx, u64 size, u32 memtype, u32 flags, struct gl_bo *out)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out o;
    struct nv50_bo_own_in own;
    DWORD e;
    (void)ctx;
    ZeroMemory(out, sizeof *out);
    ZeroMemory(&in, sizeof in);
    ZeroMemory(&o, sizeof o);
    in.size = size;
    in.align = 4096;
    in.domain = (flags & GL_BO_SYSMEM) ? NV50_BO_DOMAIN_SYSMEM : NV50_BO_DOMAIN_VRAM;
    in.memtype = memtype;
    in.layout = memtype ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    in.flags = ((flags & GL_BO_CPU) ? NV50_BO_FLAG_CPU_MAP : 0) | ((flags & GL_BO_COMPRESS) ? NV50_BO_FLAG_COMPRESS : 0) |
               ((flags & GL_BO_SYSMEM) ? NV50_BO_FLAG_CONTIG : 0);   /* the core maps only contiguous pages */
    if ((e = ioctl(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &o, sizeof o)) != 0 || !o.handle) {
        glv_log("BO_ALLOC %lu KB%s, kind %02lx%s: error %lu", (DWORD)(size >> 10),
                (flags & GL_BO_SYSMEM) ? " of system memory" : "", (DWORD)memtype,
                (flags & GL_BO_COMPRESS) ? " compressed" : "", e);
        return 1;
    }
    own.handle = o.handle;
    own.pid = GetCurrentProcessId();
    if ((e = ioctl(NV50_IOCTL_BO_OWN, &own, sizeof own, NULL, 0)) != 0)
        glv_log("BO_OWN %lu for pid %lx: error %lu (the buffer stays unowned)", (DWORD)o.handle, own.pid, e);
    if ((flags & GL_BO_CPU) && !o.cpu_lin) {
        struct nv50_bo_free_in fr;
        ZeroMemory(&fr, sizeof fr);
        fr.handle = o.handle;
        ioctl(NV50_IOCTL_BO_FREE, &fr, sizeof fr, NULL, 0);
        glv_log("BO_ALLOC %lu KB: no CPU mapping", (DWORD)(size >> 10));
        return 1;
    }
    out->handle = o.handle;
    out->gpu = o.gpu;
    out->cpu = (flags & GL_BO_CPU) ? (void *)o.cpu_lin : NULL;
    out->size = size;
    return 0;
}

static void os_bo_free(void *ctx, struct gl_bo *b)
{
    struct nv50_bo_free_in fr;
    DWORD e;
    (void)ctx;
    ZeroMemory(&fr, sizeof fr);
    fr.handle = b->handle;
    if ((e = ioctl(NV50_IOCTL_BO_FREE, &fr, sizeof fr, NULL, 0)) != 0)
        glv_log("BO_FREE %lu: error %lu", (DWORD)b->handle, e);
}

/* pb.c asks this while it waits for pushbuffer or IB space (rule 7) */
static DWORD ring_t0;
static int ring_wait(struct pb *p, u32 polls, void *ctx)
{
    (void)p; (void)ctx;
    if (polls % 4096 != 4095) return 0;
    if (polls == 4095) ring_t0 = GetTickCount();
    else if (GetTickCount() - ring_t0 > WAIT_MS) {
        struct nv50_fence_wait_in in;
        struct nv50_fence_wait_out out;
        ZeroMemory(&in, sizeof in);
        in.chan = chan;
        in.seq = *pb.fence + 1;              /* cannot be reached (pb_ref fences do not write the fence page): the core logs the hang state */
        in.timeout_ms = 50;
        ioctl(NV50_IOCTL_FENCE_WAIT, &in, sizeof in, &out, sizeof out);
        glv_log("no pushbuffer/IB space for %u ms on channel %lu; the hang state is in the core's log", WAIT_MS, chan);
        return 1;
    }
    return 0;
}

static u32 os_kick(void *ctx)
{
    u32 seq;
    (void)ctx;
    if (!chan) return 0;
    if ((seq = pb_ref(&pb)) == 0 || pb_kick(&pb)) return 0;
    return seq;
}

static int os_passed(void *ctx, u32 seq)
{
    (void)ctx;
    return !chan || pb_ref_passed(&pb, seq);
}

static int os_wait(void *ctx, u32 seq)
{
    struct nv50_fence_wait_in in;
    struct nv50_fence_wait_out out;
    DWORD t0 = GetTickCount(), n = 0;
    (void)ctx;
    if (!chan) return 1;
    while (!pb_ref_passed(&pb, seq)) {
        if ((++n & 0xff) == 0 && GetTickCount() - t0 > WAIT_MS) {
            ZeroMemory(&in, sizeof in);
            in.chan = chan;
            in.seq = *pb.fence + 1;
            in.timeout_ms = 50;
            ZeroMemory(&out, sizeof out);
            ioctl(NV50_IOCTL_FENCE_WAIT, &in, sizeof in, &out, sizeof out);
            glv_log("fence %lx not reached in %u ms on channel %lu (REF %lx); the hang state is in the core's log",
                    (DWORD)seq, WAIT_MS, chan, (DWORD)PB_RD32(pb.ctrl + PB_CHAN_REF));
            return 1;
        }
    }
    return 0;
}

static void os_chan_close(void *ctx)
{
    struct nv50_chan_destroy_in in;
    DWORD e;
    (void)ctx;
    if (!chan) return;
    in.chan = chan;
    if ((e = ioctl(NV50_IOCTL_CHAN_DESTROY, &in, sizeof in, NULL, 0)) != 0)
        glv_log("CHAN_DESTROY %lu: error %lu", chan, e);
    else
        glv_log("channel %lu destroyed", chan);
    chan = 0;
}

static int os_chan_open(void *ctx, struct pb **out)
{
    struct nv50_chan_create_in in;
    struct nv50_chan_create_out ch;
    struct nv50_chan_own_in own;
    DWORD e;
    u32 seq;
    (void)ctx;
    *out = NULL;
    if (glv_open()) return 1;
    ZeroMemory(&in, sizeof in);
    in.client_type = NV50_CLIENT_GL;
    in.pb_size = GL_PB_BYTES;
    in.ib_entries = GL_IB_ENTRIES;
    ZeroMemory(&ch, sizeof ch);
    if ((e = ioctl(NV50_IOCTL_CHAN_CREATE, &in, sizeof in, &ch, sizeof ch)) != 0 || !ch.chan || !ch.ctrl_lin) {
        glv_log("CHAN_CREATE: error %lu", e);
        return 1;
    }
    chan = ch.chan;
    own.chan = chan;
    own.pid = GetCurrentProcessId();
    if ((e = ioctl(NV50_IOCTL_CHAN_OWN, &own, sizeof own, NULL, 0)) != 0)
        glv_log("CHAN_OWN %lu for pid %lx: error %lu (the channel stays unowned)", chan, own.pid, e);
    pb_init(&pb, &ch);
    pb.wait = ring_wait;
    pb.submit = NULL;                   /* direct: IB_PUT in the control page */
    /* U8 (opengl-plan section 11): the first words this process writes
     * through the VxD's linear addresses, and the first kick */
    if (pb_nv50_hwctx(&pb) || (seq = os_kick(NULL)) == 0 || os_wait(NULL, seq)) {
        glv_log("channel %lu: the hardware context did not come up", chan);
        os_chan_close(NULL);
        return 1;
    }
    glv_log("channel %lu (pid %lx): pb %08lx (%lu KB), ib %08lx (%lu entries), control %08lx; first fence %lx passed",
            chan, own.pid, (DWORD)ch.pb_lin, (DWORD)(ch.pb_size >> 10), (DWORD)ch.ib_lin, (DWORD)ch.ib_entries,
            (DWORD)ch.ctrl_lin, (DWORD)seq);
    *out = &pb;
    return 0;
}

static u64 os_time_us(void *ctx)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    (void)ctx;
    if (!f.QuadPart && (!QueryPerformanceFrequency(&f) || !f.QuadPart)) return (u64)GetTickCount() * 1000u;
    QueryPerformanceCounter(&t);
    return (u64)t.QuadPart / (u64)f.QuadPart * 1000000u + (u64)t.QuadPart % (u64)f.QuadPart * 1000000u / (u64)f.QuadPart;
}

u64 glv_time_us(void)
{
    return os_time_us(NULL);
}

/* the tab's forced anisotropy (api.h nv50_settings.aniso), as nv50hal.dll
 * takes it (hal32/d3d/texture.c: hal_settings(FALSE)->aniso): gl/ asks
 * once a batch, the settings are read again at most every 250 ms */
static u32 os_aniso(void *ctx)
{
    (void)ctx;
    return glv_settings(0)->aniso;
}

/* the tab's transparency antialiasing (api.h nv50_settings.flags
 * NV50_FLAG_TAA), as nv50hal.dll takes it (hal32/d3d/draw.c prepare):
 * gl/ asks once a batch, the settings are read again at most every 250 ms */
static u32 os_taa(void *ctx)
{
    (void)ctx;
    return (glv_settings(0)->flags & NV50_FLAG_TAA) != 0;
}

/* the tab's forced FSAA (api.h nv50_settings.fsaa), read afresh when gl/
 * makes a drawable's buffers (a rare event; G11) */
static u32 os_fsaa(void *ctx)
{
    (void)ctx;
    return glv_settings(1)->fsaa;
}

/* The VRAM a drawable's multisampled buffers may still take (G11): the
 * core's heap as nv50hal.dll counts it (hal32/surface.c vid_budget_init:
 * the usable VRAM less the BAR1 identity window, the instance memory
 * carved from the heap's tail, VRAM / 16 within 8..16 MB, and a margin of
 * 32 MB for the core's and nv50.drv's own buffers) less every buffer
 * object that exists now (BO_STATS, all processes and the core). ~0 when
 * the VxD cannot tell. */
#define VRAM_MARGIN (32ull << 20)
static u64 os_vram_free(void *ctx)
{
    struct nv50_info info;
    struct nv50_bo_stats_out st;
    u64 heap, im, take;
    DWORD e;
    (void)ctx;
    ZeroMemory(&info, sizeof info);
    ZeroMemory(&st, sizeof st);
    if ((e = ioctl(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info)) != 0 ||
        (e = ioctl(NV50_IOCTL_BO_STATS, NULL, 0, &st, sizeof st)) != 0) {
        glv_log("VRAM free: GET_INFO/BO_STATS error %lu: not known", e);
        return ~0ull;
    }
    im = info.vram_size / 16;
    if (im < (8ull << 20)) im = 8ull << 20;
    if (im > (16ull << 20)) im = 16ull << 20;
    take = (info.fb_gpu_size ? info.fb_gpu_size : (16ull << 20)) + im + VRAM_MARGIN + (u64)st.kb * 1024u;
    heap = info.vram_usable > take ? info.vram_usable - take : 0;
    glv_log("VRAM free: %lu MB (usable %lu MB, %lu buffer objects of %lu MB)", (DWORD)(heap >> 20),
            (DWORD)(info.vram_usable >> 20), (DWORD)st.count, (DWORD)(st.kb >> 10));
    return heap;
}

void glv_os(struct gl_os *os)
{
    ZeroMemory(os, sizeof *os);
    os->mem_alloc = os_alloc;
    os->mem_free = os_free;
    os->log = os_log;
    os->bo_alloc = os_bo_alloc;
    os->bo_free = os_bo_free;
    os->chan_open = os_chan_open;
    os->chan_close = os_chan_close;
    os->kick = os_kick;
    os->wait = os_wait;
    os->passed = os_passed;
    os->time_us = os_time_us;
    os->aniso = os_aniso;
    os->fsaa = os_fsaa;
    os->taa = os_taa;
    os->vram_free = os_vram_free;
    os->pci_id = pci_id;
}
