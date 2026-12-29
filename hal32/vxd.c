/* SPDX-License-Identifier: MIT */
/*
 * vxd.c - nv50hal.dll's access to nv50core.vxd (DeviceIoControl).
 *
 * A DeviceIoControl handle belongs to the process that opened it, and the
 * HAL is shared by all of them: one handle per process, kept in a table
 * keyed by process id, opened on first use (with the API version check
 * every client does) and closed in DLL_PROCESS_DETACH. Buffer objects and
 * channels are global in the VxD, so any process's handle may free or use
 * what another process's handle made.
 *
 * DirectDraw does not load the HAL into the application's process, so
 * DLL_PROCESS_DETACH does not come when an application exits, and Win98
 * reuses process ids (they are process database addresses): an entry can
 * outlive its process, and the next process with that id would use a
 * handle that is not its own (seen: ERROR_INVALID_HANDLE from
 * SCANOUT_BASE when the DDEx samples ran one after the other; in another
 * process the same value may name some other device). So the process that
 * opens a handle also commits a marker page in its private arena, with a
 * cookie the slot remembers: the page goes with the process, and an entry
 * counts only if the calling process has the page with that cookie. A full
 * table gives back the slots of processes that have exited.
 *
 * The marker was a local atom until 2026-11-03: FindAtomA thunks to 16-bit
 * KERNEL and takes the Win16 lock, on every VxD call (each flip, vblank
 * poll, allocation and fence wait), inside callbacks that run under
 * DirectDraw's and Direct3D's locks. VirtualQuery goes to VMM directly.
 */
#include "hal.h"
#include "games.h"
#include <tlhelp32.h>

#define MAX_PROCESSES 64
/* A slot is claimed and given back with a locked compare-exchange on its
 * state (item 11 step 4): vxd() is reached from hal_log, which threads
 * waiting for the HAL lock call without it. A lookup matches only a
 * live slot; a slot is filled while it is busy and goes live last. */
enum { SLOT_FREE, SLOT_BUSY, SLOT_LIVE };
static struct {
    volatile LONG state;
    DWORD pid;
    HANDLE h;
    volatile DWORD *mark;               /* in the opening process's private arena */
    DWORD cookie;
    volatile LONG noted;                /* the census has this process's end (gone_note), once */
} procs[MAX_PROCESSES];
static volatile LONG cookies;
u64 fb_gpu;

/* What the registry has for the process in slot i of procs[] (games.h),
 * looked up once, at its first hal_settings. It counts only while `cookie`
 * is the slot's: the next process with the same id has another. Used
 * inside the HAL alone, under its lock. */
static struct {
    DWORD cookie;
    DWORD serial;                       /* hs_serial that s was made from */
    struct nv50_profile p;
    struct nv50_settings s;             /* p over hs, while p sets anything */
} own[MAX_PROCESSES];

/* Does the calling process own slot i: its marker page is committed,
 * readable and holds the slot's cookie and process id. */
static BOOL owns(int i)
{
    MEMORY_BASIC_INFORMATION mi;
    volatile DWORD *m = procs[i].mark;
    if (!m || VirtualQuery((LPCVOID)m, &mi, sizeof mi) != sizeof mi) return FALSE;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
        !(mi.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_READ)))
        return FALSE;
    return m[0] == procs[i].cookie && m[1] == procs[i].pid;
}

static void gone_note(DWORD key, DWORD pid);

/* give slot i back if it is still live with pid (one thread wins); gone:
 * its process has ended, which the census notes if it has not yet */
static BOOL forget(int i, DWORD pid, BOOL gone)
{
    if (procs[i].pid != pid || !__sync_bool_compare_and_swap(&procs[i].state, SLOT_LIVE, SLOT_BUSY)) return FALSE;
    if (procs[i].pid != pid) {          /* taken and filled again meanwhile: not ours to give back */
        procs[i].state = SLOT_LIVE;
        return FALSE;
    }
    if (gone && __sync_bool_compare_and_swap(&procs[i].noted, 0, 1)) gone_note(procs[i].cookie, pid);
    procs[i].pid = 0;
    procs[i].h = NULL;
    procs[i].mark = NULL;
    procs[i].cookie = 0;
    procs[i].noted = 0;
    __asm__ volatile("" : : : "memory");
    procs[i].state = SLOT_FREE;
    return TRUE;
}

BOOL hal_process_alive(DWORD pid)
{
    HANDLE p;
    DWORD code = 0;
    if (!pid || !(p = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid))) return FALSE;
    if (!GetExitCodeProcess(p, &code)) code = 0;
    CloseHandle(p);
    return code == STILL_ACTIVE;
}

/* Slots of processes that have exited (OpenProcess fails or the process
 * has an exit code). Their handles went with them: nothing to close. */
static void reclaim(void)
{
    int i, n = 0;
    for (i = 0; i < MAX_PROCESSES; i++) {
        DWORD pid = procs[i].pid;
        if (procs[i].state != SLOT_LIVE || hal_process_alive(pid)) continue;
        if (forget(i, pid, TRUE)) n++;
    }
    hal_log("VxD handles: %d slots of exited processes given back", n);
}

/* a free slot, claimed (busy) for the caller; -1: none */
static int claim(void)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (procs[i].state == SLOT_FREE && __sync_bool_compare_and_swap(&procs[i].state, SLOT_FREE, SLOT_BUSY))
            return i;
    return -1;
}

/* the calling process's slot, its VxD handle opened at the first call;
 * -1: the VxD does not answer */
static int vxd_slot(void)
{
    DWORD pid = GetCurrentProcessId(), got;
    struct nv50_info info;
    volatile DWORD *mark;
    HANDLE h;
    int i, slot;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (procs[i].state != SLOT_LIVE || procs[i].pid != pid) continue;
        if (owns(i)) return i;
        /* an exited process with the same id: its handle is not ours */
        if (forget(i, pid, TRUE))
            hal_log("VxD handle of an exited process %08lx dropped (slot %d)", pid, i);
    }
    if ((slot = claim()) < 0) {
        reclaim();
        if ((slot = claim()) < 0) {
            hal_log("more than %d processes use DirectDraw", MAX_PROCESSES);
            return -1;
        }
    }
    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        procs[slot].state = SLOT_FREE;
        hal_log("cannot open %s (error %lu)", NV50CORE_DEVICE_NAME, GetLastError());
        return -1;
    }
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
        info.api_version != NV50CORE_API_VERSION) {
        procs[slot].state = SLOT_FREE;
        hal_log("nv50core.vxd: GET_INFO failed or API %lu, want %u", (DWORD)info.api_version, NV50CORE_API_VERSION);
        CloseHandle(h);
        return -1;
    }
    mark = (volatile DWORD *)VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    if (!mark) {
        procs[slot].state = SLOT_FREE;
        hal_log("VirtualAlloc for the VxD handle's marker failed (error %lu)", GetLastError());
        CloseHandle(h);
        return -1;
    }
    procs[slot].cookie = (GetTickCount() ^ ((DWORD)__sync_add_and_fetch(&cookies, 1) << 16) ^ pid) | 1;
    mark[0] = procs[slot].cookie;
    mark[1] = pid;
    fb_gpu = info.fb_gpu;
    own[slot].cookie = 0;               /* the process before had it */
    procs[slot].pid = pid;
    procs[slot].h = h;
    procs[slot].mark = mark;
    __asm__ volatile("" : : : "memory");
    procs[slot].state = SLOT_LIVE;      /* filled: lookups may match it from here */
    return slot;
}

static HANDLE vxd(void)
{
    int i = vxd_slot();
    return i >= 0 ? procs[i].h : NULL;
}

DWORD hal_process_key(void)
{
    int i = vxd_slot();
    if (i >= 0) return procs[i].cookie;
    return GetCurrentProcessId();       /* the VxD not reachable: the pid (reused, but better than nothing) */
}

/* ------------------------------------------------------------ the census
 *
 * What the HAL still holds of a process that has ended (hal32/design.md
 * section 1, "The census"): its SURFRECs, flip chain buffers among them,
 * contexts with their declarations, shaders and state blocks, and
 * surface handles, counted by its key (the VxD slot's cookie: Windows 98
 * gives the next process the same pid at once). A process counts once it
 * opened its VxD handle here. Its end is found at the outermost entry
 * after it (looked for at most every GONE_POLL_MS: OpenProcess per live
 * slot), or when a new process takes its pid or a full table its slot
 * (forget). One line at once, before the entry that found it runs (often
 * DDHELP's cleanup of it), and one HAL_GONE_LATER_MS later, at the first
 * entry after that time: what DirectDraw's cleanup left, which is then
 * freed (gone_sweep: a process that died inside a DX7 texture's
 * CreateSurfaceEx leaves the texture's SURFRECs, as DirectDraw never
 * completed the surface). */
#define GONE_MAX 16
#define GONE_POLL_MS 250
enum { GONE_FREE, GONE_BUSY, GONE_NOTED, GONE_FIRST };
static struct {
    volatile LONG state;
    DWORD key, pid, t;
} gone[GONE_MAX];
static volatile LONG gone_waiting, gone_lost;
static DWORD gone_poll_t;

/* without the lock (vxd() runs from hal_log too): a slot claimed with a
 * compare-exchange, filled, then NOTED */
static void gone_note(DWORD key, DWORD pid)
{
    int i;
    if (!key) return;
    for (i = 0; i < GONE_MAX; i++)
        if (gone[i].state == GONE_FREE && __sync_bool_compare_and_swap(&gone[i].state, GONE_FREE, GONE_BUSY)) {
            gone[i].key = key;
            gone[i].pid = pid;
            gone[i].t = GetTickCount();
            __asm__ volatile("" : : : "memory");
            gone[i].state = GONE_NOTED;
            __sync_add_and_fetch(&gone_waiting, 1);
            return;
        }
    __sync_add_and_fetch(&gone_lost, 1);
}

static DWORD gone_line(int i, const char *when)
{
    struct hal_recs r;
    DWORD any;
    ZeroMemory(&r, sizeof r);
    surf_recs(gone[i].key, &r);
    d3d_recs(gone[i].key, &r);
    any = r.surfs | r.ctxs | r.handles;
    hal_log("census: pid %lx (key %08lx) %s: %lu surface(s), %lu KB of video memory, %lu flip chain buffer(s), "
            "%lu shadow(s), %lu texture(s); %lu context(s) with %lu declaration(s), %lu shader(s), %lu state block(s); "
            "%lu surface handle(s)%s",
            gone[i].pid, gone[i].key, when, r.surfs, r.kb, r.window, r.shadows, r.textures, r.ctxs, r.decls, r.shaders,
            r.sbs, r.handles, any ? "" : ": nothing left");
    return any;
}

/* what is left HAL_GONE_LATER_MS after the end is DirectDraw's cleanup
 * that never comes: freed (hal.h surf_sweep, d3d_sweep) */
static void gone_sweep(int i)
{
    struct hal_recs r;
    ZeroMemory(&r, sizeof r);
    surf_sweep(gone[i].key, &r);
    d3d_sweep(gone[i].key, &r);
    hal_log("census: pid %lx (key %08lx) swept: %lu surface(s), %lu KB of video memory, %lu flip chain buffer(s), "
            "%lu context(s), %lu surface handle(s) freed; vid_used now %lu KB",
            gone[i].pid, gone[i].key, r.surfs, r.kb, r.window, r.ctxs, r.handles, vid_used >> 10);
}

void hal_gone_poll(void)
{
    DWORD now = GetTickCount();
    int i;
    if (now - gone_poll_t >= GONE_POLL_MS) {
        gone_poll_t = now;
        for (i = 0; i < MAX_PROCESSES; i++) {
            DWORD pid = procs[i].pid, key = procs[i].cookie;
            if (procs[i].state != SLOT_LIVE || procs[i].noted || !key || hal_process_alive(pid)) continue;
            if (__sync_bool_compare_and_swap(&procs[i].noted, 0, 1) && procs[i].cookie == key) gone_note(key, pid);
        }
    }
    if (gone_lost) {
        hal_log("census: %ld process end(s) not counted (more than %d at once)", (long)gone_lost, GONE_MAX);
        gone_lost = 0;
    }
    if (!gone_waiting) return;
    for (i = 0; i < GONE_MAX; i++) {
        if (gone[i].state == GONE_NOTED) {
            gone_line(i, "has ended");
            gone[i].t = now;
            gone[i].state = GONE_FIRST;
        } else if (gone[i].state == GONE_FIRST && now - gone[i].t >= HAL_GONE_LATER_MS) {
            if (gone_line(i, "5 s later")) gone_sweep(i);
            gone[i].state = GONE_FREE;
            __sync_sub_and_fetch(&gone_waiting, 1);
        }
    }
}

void vxd_close(void)
{
    DWORD pid = GetCurrentProcessId();
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (procs[i].state == SLOT_LIVE && procs[i].pid == pid && owns(i)) {   /* opened by this process */
            HANDLE h = procs[i].h;
            volatile DWORD *m = procs[i].mark;
            if (!forget(i, pid, FALSE)) continue;
            CloseHandle(h);
            VirtualFree((LPVOID)m, 0, MEM_RELEASE);
        }
}

void vxd_bo_own(DWORD handle)
{
    static BOOL unsupported;            /* a VxD from before BO_OWN: not asked again */
    static DWORD n_log;
    struct nv50_bo_own_in in;
    DWORD e;
    if (!handle || unsupported) return;
    in.handle = handle;
    in.pid = GetCurrentProcessId();
    if ((e = vxd_call(NV50_IOCTL_BO_OWN, &in, sizeof in, NULL, 0)) == 0) return;
    if (e == ERROR_NOT_SUPPORTED) unsupported = TRUE;
    if (n_log++ < 8)
        hal_log("BO_OWN %lu for pid %lx: error %lu (%s)", handle, in.pid, e,
                e == ERROR_NOT_SUPPORTED ? "a VxD from before BO_OWN: not asked again"
                                         : "the VxD did not see this process created: the buffer stays unowned");
}

/* The driver's settings (SETTINGS_GET, api.h API 8; hal.h). One copy for
 * every process, as the VxD keeps one: read at each flip chain and
 * Direct3D context, else at most every HAL_SETTINGS_MS (the flip path asks
 * at every Flip; nvset or the tab may change them while a game runs). A
 * new gen is logged. Clamped again here, so a policy never sees a value
 * out of range. A game with settings of its own gets a copy of its own
 * (own_settings). */
static struct nv50_settings hs;
static DWORD hs_tick, hs_state;         /* 0 never read, 1 read, 2 the last read failed */
static DWORD hs_serial;                 /* counts what hs has held: the games' copies follow it */

/* The process own_settings found last, its slot and the slot's cookie */
static struct {
    DWORD pid, cookie;
    int slot;
} found;

/* The program is found by Toolhelp's process list, not by
 * GetModuleFileNameA: that one waits for the process's loader lock, whose
 * owner may be waiting for the Win16 lock most entries arrive with
 * (docs/ddi/runtime.md section 10). */
static void own_lookup(int i)
{
    static char line[GAMES_LINE];
    DWORD cookie = procs[i].cookie;
    ZeroMemory(&own[i], sizeof own[i]);
    games_lookup(&own[i].p, line);
    hal_log("settings: pid %lx is %s", GetCurrentProcessId(), line);
    own[i].cookie = cookie;             /* last: a thread that dies above leaves nothing behind */
}

/* The calling process's settings: hs, or its own copy. This runs on every
 * draw, so vxd_slot(), which asks VirtualQuery, is left out while the
 * process is the one of the last call and its slot's cookie the same. That
 * a new process has the id of a dead one cannot mislead it: what uses the
 * settings is a flip chain or a context, and making one goes through
 * vxd_slot() (hal_process_key), which finds the dead one's slot and drops
 * its cookie. LockOff, a debug switch, lets two processes in at once: the
 * general settings for all. */
static const struct nv50_settings *own_settings(void)
{
    DWORD pid = GetCurrentProcessId();
    int i = found.slot;
    if (hal_lock_off) return &hs;
    if (pid != found.pid || procs[i].cookie != found.cookie) {
        if ((i = vxd_slot()) < 0) return &hs;
        if (own[i].cookie != procs[i].cookie) own_lookup(i);
        found.pid = pid;
        found.slot = i;
        found.cookie = procs[i].cookie;
    }
    if (!own[i].p.set) return &hs;
    if (own[i].serial != hs_serial) {
        nv50_profile_apply(&own[i].p, &hs, &own[i].s);
        own[i].serial = hs_serial;
        hal_log("settings: pid %lx gets vsync %lu, frame limit %lu fps, anisotropy %lu, fsaa %lu, taa %s (gen %lu)", pid,
                (DWORD)own[i].s.vsync, (DWORD)own[i].s.fps_max, (DWORD)own[i].s.aniso, (DWORD)own[i].s.fsaa,
                own[i].s.flags & NV50_FLAG_TAA ? "on" : "off", (DWORD)own[i].s.gen);
    }
    return &own[i].s;
}

/* hs from the VxD */
static void read_settings(void)
{
    struct nv50_settings s;
    DWORD e;
    ZeroMemory(&s, sizeof s);
    if ((e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &s, sizeof s)) != 0) {
        /* never read: the defaults; else the last good copy stays (a
         * game under "off" must not fall back to "application") */
        if (hs_state == 0) {
            nv50_settings_defaults(&hs);
            hs_serial++;
        }
        if (hs_state != 2)
            hal_log("SETTINGS_GET: error %lu; %s", e, hs_state ? "the last settings read stay" : "the default settings");
        hs_state = 2;
        return;
    }
    nv50_settings_clamp(&s);
    if (hs_state != 1 || s.gen != hs.gen) {
        hal_log("settings gen %lu: vsync %lu (0 application, 1 on, 2 off), frame limit %lu fps (0 none), anisotropy %lu "
                "(0 application), taa %s", (DWORD)s.gen, (DWORD)s.vsync, (DWORD)s.fps_max, (DWORD)s.aniso,
                s.flags & NV50_FLAG_TAA ? "on" : "off");
        hs_serial++;
    }
    hs = s;
    hs_state = 1;
}

const struct nv50_settings *hal_settings(BOOL now)
{
    DWORD t = GetTickCount();
    if (!hs_state || now || t - hs_tick >= HAL_SETTINGS_MS) {
        hs_tick = t;
        read_settings();
    }
    return own_settings();
}

/* The gamma caps (DDCAPS2_PRIMARYGAMMA, D3DCAPS2_FULLSCREENGAMMA): while
 * the VxD's display path has the gamma ramp (GAMMA_GET answers with
 * NV50_GAMMAF_NATIVE: a native mode is up); asked whenever caps are
 * built (each mode set's DDCREATEDRIVEROBJECT, each GETD3DCAPS8). An
 * older VxD (no GAMMA_GET) or the VBE path: no gamma. hal32/design.md
 * "9. Gamma". */
BOOL hal_gamma(void)
{
    static struct nv50_gamma g;
    static DWORD logged = ~0u;
    BOOL on;
    ZeroMemory(&g, sizeof g);
    on = vxd_call(NV50_IOCTL_GAMMA_GET, NULL, 0, &g, sizeof g) == 0 && (g.flags & NV50_GAMMAF_NATIVE);
    if (logged != (DWORD)on) {
        hal_log("gamma: %s (GAMMA_GET flags %lx)", on ? "the primary has a gamma ramp (native mode)" : "no gamma ramp",
                (DWORD)g.flags);
        logged = (DWORD)on;
    }
    return on;
}

DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    HANDLE h = vxd();
    DWORD got, t0 = GetTickCount(), r = 0, dt;
    unsigned long long p0 = 0;
    if (!h) return ERROR_DEV_NOT_EXIST;
    if (prof_on) {
        prof_k[PK_VXD]++;
        prof_push_(PC_VXD);
        p0 = prof_tsc();
    }
    if (!DeviceIoControl(h, code, in, in_size, out, out_size, &got, NULL)) r = GetLastError();
    if (prof_on) {
        prof_vxd_(code, prof_tsc() - p0);
        prof_pop_(PC_VXD);
    }
    if ((dt = GetTickCount() - t0) > 200) hal_log("VxD call %08lx took %lu ms (pid %lx)", code, dt, GetCurrentProcessId());
    return r;
}

/* LOG_WRITE (api.h "log") for hal_log: not through vxd_call, so the
 * profile does not count the log as VxD calls (hal_log is PC_LOG) and a
 * slow call does not log about itself. `out` may be NULL. */
DWORD vxd_log_write(const char *s, DWORD n, struct nv50_log_write_out *out)
{
    struct nv50_log_write_in in;
    HANDLE h = vxd();
    DWORD got;
    if (!h) return ERROR_DEV_NOT_EXIST;
    in.text_lin = (DWORD)s;
    in.len = n;
    in.flags = in.reserved = 0;
    if (!DeviceIoControl(h, NV50_IOCTL_LOG_WRITE, &in, sizeof in, out, out ? sizeof *out : 0, &got, NULL))
        return GetLastError();
    return 0;
}

/* The lock's debug switches (docs/history/plans/hal-lock-plan.md section 5.7),
 * DWORDs of HKLM\Software\W98NV50\nv50, absent = 0; read at DriverInit
 * and at every ContextCreate (as PsDebug is), so they change without a
 * reboot. A new value is logged.
 *   LockHoldMs = n: every outermost CreateSurfaceEx (LockOff: every one)
 *     stays inside n ms after it entered (Sleep(1) in a loop, with the
 *     lock held): it widens the window CreateSurfaceEx opens (it arrives
 *     without the Win16 lock, docs/ddi/runtime.md section 5), and makes a thread
 *     that is killed there die inside (haltest kill). */
DWORD hal_lock_hold_ms;

/*   LockCensus = 1: hal_enter counts, per entry point, the calls that
 *     arrive with the Win16 lock (KERNEL32 ordinal 96, _ConfirmWin16Lock,
 *     k32ord.def) and without it, per process (the first CENSUS_N pairs),
 *     and logs both counts whenever one of them reaches a power of two
 *     (docs/ddi/runtime.md section 5 is that table). */
DWORD WINAPI K32_ConfirmWin16Lock(void);
static DWORD census_on;
#define CENSUS_N 128
static struct { const char *what; DWORD pid, with, without; } census[CENSUS_N];
static DWORD census_full;

static BOOL pow2(DWORD n) { return n && !(n & (n - 1)); }
static void census_count(const char *what);

void hal_census(const char *what)
{
    if (census_on) census_count(what);
}

static void census_count(const char *what)
{
    DWORD w16 = K32_ConfirmWin16Lock(), i, n, pid = GetCurrentProcessId();
    for (i = 0; i < CENSUS_N && census[i].what && (census[i].what != what || census[i].pid != pid); i++)
        ;
    if (i == CENSUS_N) {
        if (!census_full++) hal_log("census: more than %u entry points and processes", CENSUS_N);
        return;
    }
    census[i].what = what;
    census[i].pid = pid;
    n = w16 ? ++census[i].with : ++census[i].without;
    if (pow2(n))
        hal_log("census: %s (pid %lx): %lu with the Win16 lock, %lu without (this one %s, count %lu)", what,
                GetCurrentProcessId(), census[i].with, census[i].without, w16 ? "with" : "without", w16);
}

/*   LockOff = 1: hal_enter takes no lock and keeps the detector of
 *     before (the "entered while" line), for the A/B and to show a race. */
DWORD hal_lock_off;

/*   LockTest bit 0: the next CreateSurfaceEx returns without hal_leave,
 *     once (the abandon rule and the 10 s takeover, haltest abandon); with
 *     LockTestPid set, the next one of that process. It arms when a read
 *     finds the bit set and the read before did not, so a value left in
 *     the registry does not arm every ContextCreate; the bit is consumed
 *     in the HAL's copy. (DriverInit ran once per boot in the runs of
 *     2026-11-14, not once per DirectDraw object: ContextCreate is the
 *     read a test can cause, and the arming process's own device creation
 *     would take the arm without LockTestPid.) */
static DWORD lock_test_reg, lock_test_pid;
static volatile LONG lock_test_armed;

BOOL hal_lock_test_abandon(void)
{
    if (!lock_test_armed || (lock_test_pid && lock_test_pid != GetCurrentProcessId()) ||
        !__sync_lock_test_and_set(&lock_test_armed, 0))
        return FALSE;
    hal_log("LockTest: CreateSurfaceEx (pid %lx tid %lx) returns without leaving the HAL%s", GetCurrentProcessId(),
            GetCurrentThreadId(), hal_lock_off ? " (LockOff: no lock, the detector's in_pid stays set)" : "");
    return TRUE;
}

void hal_lock_settings(void)
{
    DWORD v = hal_reg_dword("LockTest");
    lock_test_pid = hal_reg_dword("LockTestPid");
    if ((v & 1) && !(lock_test_reg & 1)) {
        lock_test_armed = 1;
        hal_log("LockTest %lx: the next CreateSurfaceEx%s returns without leaving the HAL (pid %lx)", v,
                lock_test_pid ? " of that process" : "", lock_test_pid);
    }
    lock_test_reg = v;
    v = hal_reg_dword("LockOff") & 1;
    if (v != hal_lock_off)
        hal_log("LockOff %lu: %s", v, v ? "no HAL lock (the entered-while detector instead)" : "the HAL lock on");
    hal_lock_off = v;
    v = hal_reg_dword("LockHoldMs");
    if (v > 60000) v = 60000;
    if (v != hal_lock_hold_ms) hal_log("LockHoldMs %lu (was %lu): CreateSurfaceEx stays inside that long", v, hal_lock_hold_ms);
    hal_lock_hold_ms = v;
    v = hal_reg_dword("LockCensus") & 1;
    if (v != census_on) {
        hal_log("LockCensus %lu: %s", v, v ? "the entry points counted with and without the Win16 lock" : "off");
        if (v) ZeroMemory(census, sizeof census);
    }
    census_on = v;
    hal_seh_settings();                 /* SehOff and the fault injection (guard.c) */
}

void hal_hold(const DWORD *save)
{
    DWORD n = hal_lock_hold_ms, t0;
    if (!n || ((save[0] & SV_LOCKED) && !(save[0] & SV_OUTER))) return;    /* LockOff: every one */
    t0 = GetTickCount();
    while (GetTickCount() - t0 < n) Sleep(1);
}

/* ------------------------------------------------------------ the HAL lock */

/* The HAL lock (lock.h; docs/history/plans/hal-lock-plan.md section 5): one
 * recursive lock in the shared data around every entry point, taken in
 * hal_enter and given back in hal_leave, also by DriverInit and DllMain.
 * Its hooks: KERNEL32's thread and process ids, hal_process_alive,
 * GetTickCount, Sleep (a VxDCall into VWIN32, no thunk: legal with the
 * Win16 lock held), and hal_log, which needs no lock (interlocked slots)
 * and touches the profile only for the lock's owner. */
static void lock_note(char *b);
#define HL_TID() GetCurrentThreadId()
#define HL_PID() GetCurrentProcessId()
#define HL_ALIVE(p) hal_process_alive(p)
#define HL_TICK() GetTickCount()
#define HL_SLEEP(ms) Sleep(ms)
#define HL_LOG(...) hal_log(__VA_ARGS__)
#define HL_NOTE(b) lock_note(b)
#include "lock.h"

static struct hal_lock L;

/* the loud line's end: what the channel holds unkicked (read without the
 * lock), and whether the waiter holds the Win16 lock (then all 16-bit
 * code waits with it) */
static void lock_note(char *b)
{
    DWORD w16 = K32_ConfirmWin16Lock();
    wsprintfA(b, "; unkicked words %lu; the waiter %s the Win16 lock", chan_pending_words(),
              w16 ? "holds" : "does not hold");
}

/* the calling thread may touch the shared data: it owns the lock, or there
 * is none (LockOff) */
BOOL hal_inside(void)
{
    return hal_lock_off || L.owner == GetCurrentThreadId();
}

void hal_lock_report(const char *when)
{
    char f[96];
    if (hal_faults)
        wsprintfA(f, "; faults caught %lu (the last in %s, pid %lx, eip %08lx)", hal_faults,
                  hal_fault_last_what ? hal_fault_last_what : "?", hal_fault_last_pid, hal_fault_last_eip);
    else
        lstrcpyA(f, "; faults caught 0");
    hal_log("lock (%s): taken %lu, waited %lu (%lu ms, at most %lu ms), owner gone %lu, taken over after 10 s %lu, "
            "abandoned %lu, late leaves %ld; now %s%s",
            when, L.n_taken, L.n_waited, L.wait_ms, L.max_wait_ms, L.n_dead, L.n_stolen, L.n_abandoned, (long)L.n_late,
            L.owner ? "owned" : "free", f);
}

/* A thread left the HAL without leaving (it died inside, a fault the
 * runtime caught, a takeover after 10 s), and the caller now owns the
 * lock (docs/history/plans/hal-lock-plan.md section 5.5): the words it wrote
 * and did not kick are dropped (they may name memory the VxD frees with its
 * process), the cached 2D and 3D state is emitted again at the next use
 * (every context's state with it: d3dhw_state_lost), the per-call state
 * of a DrawPrimitives2 and the profile's open categories are forgotten.
 * Not repaired: a table the old owner was halfway through; the line
 * names its entry point. */
enum { RECOVER_DEAD = HL_DEAD, RECOVER_STOLEN = HL_STOLEN, RECOVER_ABANDONED = HL_ABANDONED, RECOVER_FAULT = 10 };

static void hal_recover(int why, const struct hl_took *t, const char *by)
{
    static const char *const whys[] = { "?", "?", "its process is gone", "taken over after 10 s",
                                        "it entered again without leaving" };
    DWORD n = chan_drop_unkicked();
    d3d_call_forget();
    if (prof_on) prof_reset_stack();
    hal_log("lock: recovered for %s (pid %lx tid %lx): %s (pid %lx tid %lx) left %s after %lu ms, %s; %lu unkicked words "
            "dropped, the 2D and 3D state emitted again",
            by, GetCurrentProcessId(), GetCurrentThreadId(), why == RECOVER_FAULT ? "a fault" : "the owner", t->pid, t->tid,
            t->what ? t->what : "?", t->held_ms, why == RECOVER_FAULT ? "item 12's handler" : whys[why], n);
}

/* save[0]: SV_* flags; save[1]: the thread id; save[2]: the entry point
 * (the lock's) or the previous in_pid (LockOff); save[3]: the previous
 * in_what (LockOff) */
static DWORD lock_take(const char *what, DWORD *save, u32 lflags)
{
    struct hl_took t;
    int why;
    unsigned long long p0 = prof_on ? prof_tsc() : 0;
    save[1] = GetCurrentThreadId();
    save[2] = (DWORD)what;
    why = hal_lock_enter(&L, what, (uptr)save, lflags, &t);
    save[0] = SV_LOCKED | (why != HL_NESTED ? SV_OUTER : 0);
    if (why == HL_DEAD || why == HL_STOLEN || why == HL_ABANDONED) hal_recover(why, &t, what);
    if (prof_on && hal_inside()) prof_lock_wait_(t.waited_ms ? prof_tsc() - p0 : 0);
    return save[0];
}

/* The fault handler's leave stage (guard.c; docs/history/plans/seh-plan.md
 * 5.4), by what the faulting entry's hal_enter did:
 *   - nothing (save[0] 0: the fault came before or while it waited for
 *     the lock): nothing, another thread may be inside;
 *   - the lock, outermost: hal_recover, the lock given back;
 *   - the lock, nested: hal_recover, one level back (the outer entry of
 *     this thread still runs and owns the lock);
 *   - LockOff: hal_recover, in_pid/in_what back as hal_leave does.
 * A lock taken over meanwhile (the 10 s rule) is not this thread's: no
 * recovery (the new owner is inside), nothing given back. */
static volatile DWORD in_pid, in_t0;
static const char *volatile in_what;

DWORD hal_leave_fault(const DWORD *save)
{
    struct hl_took t;
    DWORD tid = GetCurrentThreadId();
    if (!(save[0] & (SV_LOCKED | SV_NOLOCK))) return HLF_NONE;
    ZeroMemory(&t, sizeof t);
    t.tid = save[1];
    t.pid = GetCurrentProcessId();
    if (save[0] & SV_LOCKED) {
        if (!hal_lock_mine(&L, tid)) {
            hal_log("lock: the fault handler of %s (pid %lx tid %lx) does not own the lock (taken over meanwhile): "
                    "nothing recovered, nothing given back",
                    (const char *)save[2], t.pid, tid);
            return HLF_TAKEN;
        }
        t.what = (const char *)save[2];
        t.held_ms = GetTickCount() - L.t0;
        hal_recover(RECOVER_FAULT, &t, "the fault handler");
        if (save[0] & SV_OUTER) {
            hal_lock_leave_fault(&L, tid);
            return HLF_GIVEN;
        }
        hal_lock_leave(&L, tid, t.what);
        return HLF_NESTED;
    }
    t.what = in_what;
    t.held_ms = GetTickCount() - in_t0;
    hal_recover(RECOVER_FAULT, &t, "the fault handler (LockOff)");
    in_pid = save[2];
    in_what = (const char *)save[3];
    return HLF_LOCKOFF;
}

DWORD hal_lock_depth(void)
{
    return hal_lock_mine(&L, GetCurrentThreadId()) ? L.depth : 0;
}

static void lock_give(const DWORD *save)
{
    if (save[0] & SV_LOCKED) hal_lock_leave(&L, save[1], (const char *)save[2]);
}

/* DllMain's: the lock alone (no logging of its own, no flip poll, no
 * VxD handle opened inside the loader's call) */
void hal_lock_dllmain(const char *what, DWORD *save, BOOL process_gone)
{
    save[0] = 0;
    if (!hal_lock_off) lock_take(what, save, process_gone ? HL_F_OWN_PID_GONE : 0);
}

void hal_unlock_dllmain(const DWORD *save)
{
    lock_give(save);
}

/* ------------------------------------------------------------ hal_enter */

/* Which process is inside a HAL entry point, without the lock (LockOff):
 * a call from another process meanwhile is logged. The first calls after
 * a change of process are logged in both modes (a budget of 300), which
 * shows what a second DirectDraw process asked for. */
static volatile DWORD last_pid, switches;   /* in_pid, in_t0, in_what: above hal_leave_fault */

/* LockOff only (with the lock, a thread that dies inside owns it, and
 * whoever takes it over drops the words: hal_recover). The process that
 * entered the HAL last. If it is gone while methods
 * are still unkicked, it died inside (End Task kills a thread anywhere):
 * its words may name buffers the VxD frees at its Destroy_Process, and
 * the next kick from any process would hand them to the GPU (review
 * 2026-11-10). Asked only when words are pending and another process
 * enters: a live process inside at the same time is never taken for gone. */
static volatile DWORD last_enter;

void hal_drop_dead_batch(void)
{
    DWORD me = GetCurrentProcessId(), w = last_enter;
    if (w && w != me && chan_unkicked() && !hal_process_alive(w)) chan_drop_dead(w);
    last_enter = me;
}

void hal_enter_flags(const char *what, DWORD *save, DWORD flags)
{
    DWORD me = GetCurrentProcessId();
    if (!hal_lock_off) {
        lock_take(what, save, 0);
    } else {
        save[0] = SV_NOLOCK | (in_pid ? 0 : SV_OUTER);  /* outermost: nobody inside (as before the lock) */
        save[1] = GetCurrentThreadId();
        save[2] = in_pid;
        save[3] = (DWORD)in_what;
        if (in_pid && in_pid != me)
            hal_log("%s (pid %lx) entered while %s (pid %lx) is inside for %lu ms", what, me, in_what ? in_what : "?",
                    in_pid, GetTickCount() - in_t0);
        in_pid = me;
        in_what = what;
        in_t0 = GetTickCount();
    }
    if (census_on) census_count(what);
    if (!(save[0] & SV_LOCKED)) hal_drop_dead_batch();     /* LockOff: at every entry, as before the lock */
    if (me != last_pid) {
        if (switches < 300) hal_log("pid %lx: %s (after pid %lx)", me, what, last_pid);
        switches++;
        last_pid = me;
    }
    if (save[0] & SV_OUTER) hal_gone_poll();   /* the census: processes that have ended */
    if (prof_on) prof_enter_();         /* PROF_ENTRY retags it for the entries counted apart */
    /* vsync off: a start waiting for the display's take point; not in
     * Flip, which writes the newer target itself */
    if ((save[0] & SV_OUTER) && !(flags & HAL_E_NOPOLL)) flip_poll();
    if (hal_seh_test_armed) hal_seh_test(what, save);  /* SehTest (guard.c): the injection point */
}

void hal_leave(const DWORD *save)
{
    if (prof_on) prof_leave_();         /* may log the profile's summary (every 2 s) */
    if (save[0] & SV_LOCKED) {
        lock_give(save);
    } else {
        in_pid = save[2];
        in_what = (const char *)save[3];
    }
}
