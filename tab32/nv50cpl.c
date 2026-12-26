/* SPDX-License-Identifier: MIT */
/*
 * nv50cpl.c - W98NV50's page in Display Properties > Settings > Advanced
 * (docs/history/plans/drivertab-plan.md T5): the driver's settings for the
 * GeForce GTS 250 and 8800 GT, one page "GeForce" with four groups:
 *
 *   Display     the display policy (docs/display-policy.md, API 10): the
 *               primary screen, one of the ports the card has (two, or
 *               three: three_ports lays the group out for them), each with
 *               its socket where the VBIOS names it and the screen
 *               DISP_PORTS found (its EDID name and signal type; greyed
 *               with one screen); the second screen on or off (a note says
 *               why it stays off, and that a third one stays dark); the
 *               scaling of each port
 *               (centred / full / keep aspect; a port with a digital screen
 *               only); "Identify ports", a large port number on each
 *               screen for 3 s (DISP_IDENTIFY: each display head points at
 *               a picture of its port's number, so a mirrored desktop still
 *               shows two different numbers). The group is greyed when
 *               the native display path is not up (the VBIOS chooses on
 *               the VBE path) or nv50.drv does not answer
 *               NV50_ESC_SETTINGS; after a native failure this session
 *               (disp_state FAILED) it stays usable, for the next start.
 *               A screen plugged in or pulled while Windows runs is seen
 *               when the page is shown and every 4 s while it is
 *               (DISP_RESCAN; not on the primary's port), and a wanted
 *               second screen then comes up or goes off at once
 *   Direct3D and DirectDraw (full screen)
 *               vsync (application / always on / always off), the frame
 *               limit (a trackbar: none, then at most 15, 20 .. 200 fps;
 *               beside it the value and, with the refresh SCANOUT_STATUS
 *               knows, "2x of 60 Hz" / "every 2nd refresh"; 2026-11-10,
 *               until then a list of 1/2..1/4 of the refresh) and anisotropic
 *               filtering (the application's choice, or forced 2x..16x on
 *               linear minification, T9; windowed Direct3D too), and
 *               antialiasing (FSAA, T10: the application's choice, or
 *               2x / 4x / 8x forced on the full-screen flip chains
 *               Direct3D draws into, from the next game on), with the
 *               video memory the level costs at the desktop mode and the
 *               level the driver falls back to when it does not fit; and
 *               transparency antialiasing (a checkbox: alpha to coverage
 *               on alpha-tested draws into a target with samples, the
 *               forced level's or the application's own, Direct3D and
 *               OpenGL; within 250 ms in a running game;
 *               docs/history/plans/transparency-aa-plan.md)
 *   Fan         (T4) automatic (by temperature: the VBIOS's curve), fixed
 *               N % (a floor under the curve, at least the VBIOS's minimum),
 *               do not control (the card's power-on duty, from THERM_GET's
 *               vbios_duty); a live readout of the temperature, the duty
 *               and the target, THERM_GET every second while the page is
 *               shown. Greyed when the driver does not drive the fan
 *   About       nv50core.vxd's API, the GPU, the display path and mode
 *
 * Apply (and OK): SETTINGS_SET through \\.\NV50CORE with what the page
 * shows over the VxD's current copy (the fields the page does not show
 * are kept); the VxD clamps, keeps them in the registry (T2) and the HAL
 * takes vsync and the limit from it at the next flip chain or within
 * 250 ms. When a display setting changed, ExtEscape(NV50_ESC_SETTINGS) on
 * the display DC makes nv50.drv set the mode again with them. A primary
 * screen that cannot take the desktop mode applies at the next start
 * (NV50_ESCS_NEXTBOOT; the page says so). If the set fails otherwise,
 * nv50.drv sets and stores the old values again (on the VBE path when the
 * engine itself failed), and the page says so and stays open. Only the
 * controls the user changed are applied, over the VxD's copy at Apply
 * (nvset meanwhile is not undone); the fan mode applies at once with
 * SETTINGS_SET (the VxD). Cancel: nothing was applied, nothing to undo.
 *
 * Registration (T1's finding, docs/history/hardware-2026-12-13.md "driver tab T1"): under
 * the display adapter's class key, HKR\shellex\PropertySheetHandlers\
 * W98NV50 = NV50CPL_CLSID_STR (drv16/nv50.inf; tab32/nv50cpl.reg for the
 * dev loop), so desk.cpl loads us only for our adapter. Initialize gets
 * hkeyProgID = HKLM and a data object with "Display Device"; the page is
 * added only when nv50core.vxd answers GET_INFO with our API version.
 *
 * The DLL: an in-process COM server, one class (IShellExtInit +
 * IShellPropSheetExt), vtables in C as the T1 probe (tabprobe, since removed) proved
 * them in the VM; ANSI, no C runtime (-nodefaultlibs; memset/memcpy below
 * for what GCC emits itself), imports from kernel32, user32 and gdi32
 * only (check_imports.py); comctl32 (CreatePropertySheetPageA) is bound at
 * run time with GetProcAddress, there being no Win98 SE export list for it
 * yet. Log: port 0xE9 (debugcon.log), lines "nv50cpl: ...".
 */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <prsht.h>
#include <commctrl.h>
#include <stdarg.h>
#include <stddef.h>
#include "nv50core/api.h"
#include "nv50core/version.h"
#include "msaa.h"
#include "board.h"
#include "nv50cpl.h"

/* GCC would turn these loops back into calls to themselves */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}

/* drv16/nv50drv.h: nv50.drv's private escape for the settings (no data;
 * returns 1 + NV50_ESCS_* bits; -1 the new values failed and the old ones
 * are up again natively; -2 it failed in the engine and the desktop is on
 * the VBE path until a DOS box's return or the next settings change brings
 * the native path back, or Windows restarts; nv50.drv stores the old values
 * again itself in both cases) */
#define NV50_ESC_SETTINGS   0x4E3A
#define NV50_ESCS_RESET     0x01
#define NV50_ESCS_NOTNATIVE 0x08
#define NV50_ESCS_NEXTBOOT  0x10

static const GUID clsid_nv50cpl = { 0x3A5C76D8, 0xD24B, 0x4ED9, { 0x98, 0x7B, 0x3C, 0x42, 0x73, 0x42, 0x1E, 0x6E } };

static HINSTANCE g_inst;
static LONG g_objs, g_locks, g_pages;
static UINT g_refparent;                /* PSP_USEREFPARENT: comctl32 counts live pages here */
static char g_devname[64];              /* the data object's "Display Device", e.g. \\.\Display1 */

/* ------------------------------------------------------------------ log */

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

static void plog(const char *fmt, ...)
{
    /* wvsprintfA writes at most 1024 characters and takes no size */
    char line[1100];
    va_list ap;
    lstrcpyA(line, "nv50cpl: ");
    va_start(ap, fmt);
    wvsprintfA(line + 9, fmt, ap);
    va_end(ap);
    lstrcatA(line, "\r\n");
    e9(line);
}

/* --------------------------------------------------------- the driver */

/* One api.h call on \\.\NV50CORE; 0 or the Win32 error. */
static DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD n = 0, e = 0;
    HANDLE h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        e = GetLastError();
        return e ? e : ERROR_FILE_NOT_FOUND;
    }
    if (!DeviceIoControl(h, code, in, in_size, out, out_size, &n, NULL)) {
        e = GetLastError();
        if (!e) e = ERROR_GEN_FAILURE;
    } else if (out && n != out_size) {
        e = ERROR_INVALID_DATA;
    }
    CloseHandle(h);
    return e;
}

/* A DC on our display driver: the screen's (one monitor, the owner's
 * setup), else one for the data object's device; NULL when neither
 * answers QUERYESCSUPPORT for NV50_ESC_SETTINGS. */
static HDC display_dc(int *created)
{
    DWORD q = NV50_ESC_SETTINGS;        /* QUERYESCSUPPORT: a 32-bit int from Win32 (GDI passes it on) */
    HDC dc = GetDC(NULL);
    *created = 0;
    if (dc && ExtEscape(dc, QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL) > 0) return dc;
    if (dc) ReleaseDC(NULL, dc);
    if (!g_devname[0]) return NULL;
    dc = CreateDCA(g_devname, NULL, NULL, NULL);
    if (dc && ExtEscape(dc, QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL) > 0) {
        *created = 1;
        return dc;
    }
    if (dc) DeleteDC(dc);
    return NULL;
}

static void display_dc_done(HDC dc, int created)
{
    if (created) DeleteDC(dc);
    else ReleaseDC(NULL, dc);
}

/* NV50_ESC_SETTINGS: 1 + NV50_ESCS_* bits, -1/-2 failed (above), 0 no such escape */
static int settings_escape(void)
{
    int created, r;
    HDC dc = display_dc(&created);
    if (!dc) return 0;
    r = ExtEscape(dc, NV50_ESC_SETTINGS, 0, NULL, 0, NULL);
    display_dc_done(dc, created);
    return r;
}

/* ------------------------------------------------------------ the page */

struct page {
    struct nv50_info info;
    struct nv50_settings cur;           /* the VxD's copy at WM_INITDIALOG / after the last Apply */
    struct nv50_disp_ports_out ports;   /* DISP_PORTS: the screens on the ports, what the heads drive */
    DWORD ports_e;                      /* its error: 0, or the native path is not there */
    DWORD hz;                           /* the display's refresh, 0 unknown */
    DWORD therm;                        /* THERM_GET's error: ERROR_NOT_SUPPORTED until T4 */
    struct nv50_therm_info_out fan;
    int native;                         /* the native display path is up: the Display group applies */
    int later;                          /* it failed this session (VBE now): it applies at the next start */
    int esc;                            /* nv50.drv answers NV50_ESC_SETTINGS */
    int ident;                          /* DISP_IDENTIFY is on (the timer turns it off) */
    int loading;                        /* WM_INITDIALOG/show: no PSM_CHANGED */
    int rescan_tick;                    /* readouts since the last DISP_RESCAN */
    int stale_tried;                    /* the escape was sent for the screens as they are now */
    int dirty;
    int nports;                         /* 3 on a card with a third port (three_ports), else 2 */
    u32 prim_shown;                     /* the primary the radio buttons show for p->cur */
    int fan_timer;                      /* the readout's timer runs (the page is shown) */
};

#define IDENT_TIMER     1
#define IDENT_MS        3000
#define FAN_TIMER       2
#define FAN_MS          1000

static const char *const scale_names[4] = { "centred", "centred", "full", "aspect" };     /* NONE is CENTRE */
static const char *const vsync_names[3] = { "application", "always on", "always off" };
static const char *const scale_items[3] = { "Centred (1:1)", "Full screen", "Keep aspect" };   /* NV50_SCALE_CENTRE.. */
static const char *const aniso_items[5] = { "Application's choice", "2x", "4x", "8x", "16x" };
static const DWORD aniso_levels[5] = { NV50_ANISO_APP, 2, 4, 8, 16 };
static const char *const fsaa_items[4] = { "Application's choice", "2x", "4x", "8x" };
static const DWORD fsaa_levels[4] = { NV50_FSAA_APP, 2, 4, 8 };

/* The frame limit's trackbar: position 0 none, k = 1..FPS_POS_MAX is
 * 10 + 5k fps (15..200) */
#define FPS_POS_MAX     ((NV50_FPS_MAX_HI - 10) / NV50_FPS_MAX_STEP)

static DWORD fps_of_pos(LRESULT pos)
{
    if (pos <= 0) return 0;
    if (pos > (LRESULT)FPS_POS_MAX) pos = FPS_POS_MAX;
    return 10 + NV50_FPS_MAX_STEP * (DWORD)pos;
}

static DWORD pos_of_fps(DWORD fps)
{
    if (!fps) return 0;
    if (fps < NV50_FPS_MAX_LO) fps = NV50_FPS_MAX_LO;
    if (fps > NV50_FPS_MAX_HI) fps = NV50_FPS_MAX_HI;
    return (fps - 10) / NV50_FPS_MAX_STEP;
}

/* Beside the trackbar: "None" or "at most 120 fps", and with a known
 * refresh how it relates to it (two lines) */
static void fps_value(HWND h, const struct page *p, DWORD fps)
{
    char t[80], r[40];
    DWORD n;
    r[0] = 0;
    if (!fps) {
        lstrcpyA(t, "None");
        if (p->hz) wsprintfA(r, "the display: %lu Hz", p->hz);
    } else {
        wsprintfA(t, "at most %lu fps", fps);
        if (p->hz && fps == p->hz) {
            lstrcpyA(r, "the refresh rate");
        } else if (p->hz && fps > p->hz && fps % p->hz == 0) {
            wsprintfA(r, "%lux of %lu Hz", fps / p->hz, p->hz);
        } else if (p->hz && fps < p->hz && p->hz % fps == 0) {
            n = p->hz / fps;
            wsprintfA(r, "every %lu%s refresh", n, n == 2 ? "nd" : n == 3 ? "rd" : "th");
        }
    }
    if (r[0]) {
        lstrcatA(t, "\r\n(");
        lstrcatA(t, r);
        lstrcatA(t, ")");
    }
    SetDlgItemTextA(h, IDC_FPS_VAL, t);
}

static int fsaa_index(DWORD a)
{
    int i;
    for (i = 0; i < 4; i++)
        if (fsaa_levels[i] == a) return i;
    return 0;
}

static int aniso_index(DWORD a)
{
    int i;
    for (i = 0; i < 5; i++)
        if (aniso_levels[i] == a) return i;
    return 0;
}

static const char *name_of(const char *const *names, DWORD n, DWORD v)
{
    return v < n ? names[v] : "?";
}

/* The note under the FSAA combo: what the level costs at the desktop mode
 * (core/msaa.h nv50_fsaa_cost: two back buffers and a stencil Z buffer,
 * the figure the HAL's fallback counts) against what DirectDraw may use
 * (hal32/surface.c vid_total: the VRAM Windows sees, 256 MB at most, less
 * the framebuffer window), and when it applies. */
static void fsaa_note(HWND h, const struct page *p, DWORD level)
{
    char t[240];
    DWORD w = p->info.fb_width, hh = p->info.fb_height, bpp = p->info.fb_bpp, vram, window, budget, cost, fit;
    if (!level) {
        lstrcpyA(t, "Games get what they ask for (DX8 multisample types). Applies to the next full-screen game.");
        SetDlgItemTextA(h, IDC_FSAA_NOTE, t);
        return;
    }
    if (!w || !hh || !bpp) { w = 1024; hh = 768; bpp = 32; }
    vram = p->info.vram_size > (256u << 20) ? 256u << 20 : (DWORD)p->info.vram_size;
    window = p->info.fb_gpu_size ? (DWORD)p->info.fb_gpu_size : 16u << 20;
    budget = vram > window ? vram - window : 0;
    cost = nv50_fsaa_cost(w, hh, bpp, level, 1, 2);
    fit = nv50_fsaa_fit(w, hh, bpp, level, 1, 2, budget);
    if (fit == level)
        wsprintfA(t, "At %lux%lux%lu: %lu MB of video memory per game (of %lu MB).\r\nApplies to the next full-screen game.",
                  w, hh, bpp, (cost + (1u << 19)) >> 20, budget >> 20);
    else
        wsprintfA(t, "At %lux%lux%lu: %lu MB does not fit the %lu MB; %s will be used.\r\nApplies to the next full-screen game.",
                  w, hh, bpp, (cost + (1u << 19)) >> 20, budget >> 20, fit > 1 ? (fit == 4 ? "4x" : "2x") : "no antialiasing");
    SetDlgItemTextA(h, IDC_FSAA_NOTE, t);
}

static void enable(HWND h, int id, BOOL on)
{
    HWND c = GetDlgItem(h, id);
    if (c) EnableWindow(c, on);
}

static const char *screen_word(DWORD s)
{
    return s == NV50_SCREEN_DIGITAL ? "digital" : s == NV50_SCREEN_ANALOG ? "analog" : "";
}

static BOOL port_there(const struct page *p, int i)
{
    return !p->ports_e && (p->ports.port[i].dcb_dac != 0xffffffffu || p->ports.port[i].dcb_tmds != 0xffffffffu);
}

/* The Display group on a card with a third port: port 3's radio button and
 * scaling shown, the others moved closer (dialog units; the group and the
 * page keep their size). With two ports the template stays as it is. */
static void three_ports(HWND h)
{
    static const struct { WORD id; short x, y, w, h; } at[] = {
        { IDC_PRIM_LBL, 12, 14, 56, 8 },     { IDC_PRIM_1, 70, 13, 174, 10 },     { IDC_PRIM_2, 70, 23, 174, 10 },
        { IDC_PRIM_3, 70, 33, 174, 10 },     { IDC_SEC_LBL, 12, 46, 56, 8 },      { IDC_SEC_ON, 70, 45, 62, 10 },
        { IDC_SEC_OFF, 134, 45, 30, 10 },    { IDC_SCALE1_LBL, 12, 59, 56, 8 },   { IDC_SCALE1, 70, 57, 62, 48 },
        { IDC_SCALE2_LBL, 142, 59, 28, 8 },  { IDC_SCALE2, 172, 57, 62, 48 },     { IDC_SCALE3_LBL, 12, 73, 56, 8 },
        { IDC_SCALE3, 70, 71, 62, 48 },      { IDC_IDENTIFY, 172, 71, 62, 14 },   { IDC_DISP_NOTE, 12, 86, 232, 17 } };
    unsigned i;
    for (i = 0; i < sizeof at / sizeof at[0]; i++) {
        HWND c = GetDlgItem(h, at[i].id);
        RECT r;
        r.left = at[i].x;
        r.top = at[i].y;
        r.right = at[i].x + at[i].w;
        r.bottom = at[i].y + at[i].h;
        MapDialogRect(h, &r);
        if (c) SetWindowPos(c, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    SetDlgItemTextA(h, IDC_SCALE2_LBL, "port 2:");
}

/* "Port 1: ENC EV2436W (analog)", "Port 2: nothing found", with the
 * socket where the VBIOS names it: "Port 3 (HDMI): nothing found" */
static void port_label(char *t, const struct page *p, int i)
{
    const struct nv50_port_info *o = &p->ports.port[i];
    static const char *const sockets[4] = { "", " (DVI)", " (VGA)", " (HDMI)" };
    const char *name = (const char *)o->name, *sock = p->ports_e || o->socket > NV50_SOCKET_HDMI ? "" : sockets[o->socket];
    if (p->ports_e || o->screen == NV50_SCREEN_NONE)
        wsprintfA(t, "Port &%d%s: nothing found", i + 1, sock);
    else if (!o->edid)
        wsprintfA(t, "Port &%d%s: a screen without EDID (%s)", i + 1, sock, screen_word(o->screen));
    else
        wsprintfA(t, "Port &%d%s: %s (%s)", i + 1, sock, name[0] ? name : "unnamed", screen_word(o->screen));
}

static u32 scale_of(const struct nv50_settings *s, int i)
{
    return i == 0 ? s->scale1 : i == 1 ? s->scale2 : s->scale3;
}

static const WORD scale_ids[3] = { IDC_SCALE1, IDC_SCALE2, IDC_SCALE3 };
static const WORD scale_lbls[3] = { IDC_SCALE1_LBL, IDC_SCALE2_LBL, IDC_SCALE3_LBL };

/* The port of a third screen, 0 when at most two are connected: the one
 * that is neither the primary nor the lowest other (docs/display-policy.md) */
static int third_port(const struct nv50_disp_ports_out *po)
{
    int i, second = 0;
    if (po->screens < 3 || !po->primary) return 0;
    for (i = 1; i <= (int)NV50_PORT_MAX; i++) {
        if (i == (int)po->primary || po->port[i - 1].screen == NV50_SCREEN_NONE) continue;
        if (second) return i;
        second = i;
    }
    return 0;
}

/* The radio buttons, the combo boxes and the notes from p->cur and what
 * the ports have. */
static void show(HWND h, struct page *p)
{
    const struct nv50_settings *s = &p->cur;
    const struct nv50_disp_ports_out *po = &p->ports;
    BOOL disp = ((p->native && p->esc) || p->later) && !p->ports_e;
    BOOL two = disp && po->screens >= 2;
    char t[300];
    int i, third;
    p->loading = 1;
    for (i = 0; i < p->nports; i++) {
        port_label(t, p, i);
        SetDlgItemTextA(h, IDC_PRIM_1 + i, t);
    }
    p->prim_shown = s->primary >= 1 && s->primary <= (u32)p->nports ? s->primary : 1;
    CheckRadioButton(h, IDC_PRIM_1, IDC_PRIM_3, IDC_PRIM_1 + (int)p->prim_shown - 1);
    CheckRadioButton(h, IDC_SEC_ON, IDC_SEC_OFF, s->secondary ? IDC_SEC_ON : IDC_SEC_OFF);
    for (i = 0; i < 3; i++) {
        u32 v = scale_of(s, i);
        SendDlgItemMessageA(h, scale_ids[i], CB_SETCURSEL, (WPARAM)(v >= 1 && v <= 3 ? v - 1 : 0), 0);
    }
    CheckRadioButton(h, IDC_VSYNC_APP, IDC_VSYNC_OFF, IDC_VSYNC_APP + (int)(s->vsync <= 2 ? s->vsync : 0));
    SendDlgItemMessageA(h, IDC_FPS, TBM_SETPOS, TRUE, (LPARAM)pos_of_fps(s->fps_max));
    fps_value(h, p, s->fps_max);
    SendDlgItemMessageA(h, IDC_ANISO, CB_SETCURSEL, (WPARAM)aniso_index(s->aniso), 0);
    SendDlgItemMessageA(h, IDC_FSAA, CB_SETCURSEL, (WPARAM)fsaa_index(s->fsaa), 0);
    fsaa_note(h, p, s->fsaa);
    CheckDlgButton(h, IDC_TAA, (s->flags & NV50_FLAG_TAA) ? BST_CHECKED : BST_UNCHECKED);

    enable(h, IDC_GRP_DISP, disp);
    enable(h, IDC_PRIM_LBL, two);
    for (i = 0; i < p->nports; i++)               /* greyed with one screen: it is the primary */
        enable(h, IDC_PRIM_1 + i, two && po->port[i].screen != NV50_SCREEN_NONE);
    enable(h, IDC_SEC_LBL, disp);
    enable(h, IDC_SEC_ON, disp);
    enable(h, IDC_SEC_OFF, disp);
    for (i = 0; i < p->nports; i++) {
        /* analog screens never scale, nor one without EDID (it gets the mode's own timing) */
        BOOL dig = disp && po->port[i].screen == NV50_SCREEN_DIGITAL && po->port[i].edid;
        enable(h, scale_lbls[i], dig);
        enable(h, scale_ids[i], dig);
    }
    enable(h, IDC_IDENTIFY, p->native && !p->ports_e && po->primary);
    if (p->later)
        lstrcpyA(t, "The native display failed this session: applies at the next start.");
    else if (!p->native || p->ports_e)
        lstrcpyA(t, "Not available: the VBE path drives the display (the VBIOS chooses).");
    else if (!p->esc)
        lstrcpyA(t, "Not available: nv50.drv does not take settings (an older driver?).");
    else if (po->blind)
        wsprintfA(t, "No screen was recognised: port %lu gets %s, at most 1024x768 at 60 Hz.", (DWORD)po->blind,
                  po->blind <= NV50_PORT_MAX && (po->port[po->blind - 1].dcb_dac == 0xffffffffu ||
                                                 po->port[po->blind - 1].dcb_tmds == 0xffffffffu) ? "a signal" : "both signals");
    else if (s->secondary && po->sec_why == NV50_SEC_NOFIT)
        wsprintfA(t, "The second screen stays off: nothing it declares fits %lux%lu.", (DWORD)p->info.fb_width,
                  (DWORD)p->info.fb_height);
    else if (s->secondary && po->sec_why == NV50_SEC_NOSCREEN)
        lstrcpyA(t, "The second screen stays off: only one screen is connected.");
    else if (s->secondary && po->sec_why == NV50_SEC_FAILED)
        lstrcpyA(t, "The second screen did not come up (debug logs); the primary is fine.");
    else if (po->primary && po->port[po->primary - 1].head == 0)
        wsprintfA(t, "Primary: port %lu at %lux%lu, %lu Hz%s.", (DWORD)po->primary,
                  (DWORD)po->port[po->primary - 1].width, (DWORD)po->port[po->primary - 1].height,
                  (DWORD)po->port[po->primary - 1].refresh, po->secondary ? "; the second screen shows the same" : "");
    else
        lstrcpyA(t, "Applies at once: the desktop mode is set again.");
    if (disp && !p->later && !po->blind && (third = third_port(po)) != 0) {
        if (s->secondary) wsprintfA(t + lstrlenA(t), "\r\nThree screens are connected: the one on port %d stays dark.", third);
        else lstrcatA(t, "\r\nThree screens are connected: at most two can show the desktop.");
    }
    SetDlgItemTextA(h, IDC_DISP_NOTE, t);         /* enabled always: it says why the rest is grey */
    p->loading = 0;
}

/* The radio button checked in a row of n, -1 if none. */
static int checked(HWND h, int first, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (IsDlgButtonChecked(h, first + i) == BST_CHECKED) return i;
    return -1;
}

/* Into *s (the VxD's copy now) the controls the user changed against
 * what the page showed (p->cur): a value nvset or another sheet changed
 * meanwhile is kept unless the page changed it too. */
static void read_controls(HWND h, const struct page *p, struct nv50_settings *s)
{
    LRESULT sel;
    int v, i;
    if ((v = checked(h, IDC_PRIM_1, p->nports)) >= 0 && (u32)v + 1 != p->prim_shown) s->primary = (u32)v + 1;
    if ((v = checked(h, IDC_SEC_ON, 2)) >= 0 && (u32)(v == 0) != p->cur.secondary) s->secondary = v == 0 ? NV50_SECONDARY_ON : NV50_SECONDARY_OFF;
    for (i = 0; i < p->nports; i++) {
        u32 *f = i == 0 ? &s->scale1 : i == 1 ? &s->scale2 : &s->scale3;
        sel = SendDlgItemMessageA(h, scale_ids[i], CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < 3 && (u32)sel + 1 != scale_of(&p->cur, i)) *f = (u32)sel + 1;
    }
    if ((v = checked(h, IDC_VSYNC_APP, 3)) >= 0 && (u32)v != p->cur.vsync) s->vsync = (u32)v;
    sel = SendDlgItemMessageA(h, IDC_FPS, TBM_GETPOS, 0, 0);
    if (fps_of_pos(sel) != p->cur.fps_max) s->fps_max = fps_of_pos(sel);
    s->fps_div = 1;                     /* retired (api.h): the VxD stores 1 */
    sel = SendDlgItemMessageA(h, IDC_ANISO, CB_GETCURSEL, 0, 0);
    if (sel >= 0 && sel < 5 && aniso_levels[sel] != p->cur.aniso) s->aniso = aniso_levels[sel];
    sel = SendDlgItemMessageA(h, IDC_FSAA, CB_GETCURSEL, 0, 0);
    if (sel >= 0 && sel < 4 && fsaa_levels[sel] != p->cur.fsaa) s->fsaa = fsaa_levels[sel];
    /* the switch's bit alone, the other bits as the VxD has them */
    v = IsDlgButtonChecked(h, IDC_TAA) == BST_CHECKED;
    if (v != ((p->cur.flags & NV50_FLAG_TAA) != 0)) s->flags = v ? s->flags | NV50_FLAG_TAA : s->flags & ~NV50_FLAG_TAA;
    if ((v = checked(h, IDC_FAN_AUTO, 3)) >= 0 && (u32)v != p->cur.fan_mode) s->fan_mode = (u32)v;
    if (IsWindowEnabled(GetDlgItem(h, IDC_FAN_PCT))) {
        BOOL ok = FALSE;
        UINT n = GetDlgItemInt(h, IDC_FAN_PCT, &ok, FALSE);
        if (ok && n != p->cur.fan_fixed) s->fan_fixed = n > 100 ? 100 : n;   /* the VxD raises it to the minimum */
    }
}

static void fill_lists(HWND h, const struct page *p)
{
    DWORD f;
    int i;
    (void)p;
    /* the frame limit: arrows one step (5 fps), page up/down 20 fps; ticks
     * at 30, 60 .. 180 fps (and the ends) */
    SendDlgItemMessageA(h, IDC_FPS, TBM_SETRANGE, TRUE, MAKELONG(0, FPS_POS_MAX));
    SendDlgItemMessageA(h, IDC_FPS, TBM_SETLINESIZE, 0, 1);
    SendDlgItemMessageA(h, IDC_FPS, TBM_SETPAGESIZE, 0, 4);
    for (f = 30; f < NV50_FPS_MAX_HI; f += 30) SendDlgItemMessageA(h, IDC_FPS, TBM_SETTIC, 0, (LPARAM)pos_of_fps(f));
    for (i = 0; i < 3; i++) {
        SendDlgItemMessageA(h, IDC_SCALE1, CB_ADDSTRING, 0, (LPARAM)scale_items[i]);
        SendDlgItemMessageA(h, IDC_SCALE2, CB_ADDSTRING, 0, (LPARAM)scale_items[i]);
        SendDlgItemMessageA(h, IDC_SCALE3, CB_ADDSTRING, 0, (LPARAM)scale_items[i]);
    }
    for (i = 0; i < 5; i++) SendDlgItemMessageA(h, IDC_ANISO, CB_ADDSTRING, 0, (LPARAM)aniso_items[i]);
    for (i = 0; i < 4; i++) SendDlgItemMessageA(h, IDC_FSAA, CB_ADDSTRING, 0, (LPARAM)fsaa_items[i]);
}

/* The readout from p->fan (THERM_GET): two lines beside the radio buttons */
static void fan_readout(HWND h, const struct page *p)
{
    char t[160], temp[24];
    if (p->therm == 0 && p->fan.temp != NV50_THERM_NOTEMP) wsprintfA(temp, "%lu C", (DWORD)p->fan.temp);
    else lstrcpyA(temp, "no reading");
    if (p->therm == 0 && p->fan.ok)
        wsprintfA(t, "Temperature: %s\r\nFan: %lu %% (target %lu %%)", temp, (DWORD)p->fan.duty, (DWORD)p->fan.target);
    else if (p->therm == 0)
        wsprintfA(t, "Temperature: %s\r\nThe VBIOS drives the fan.", temp);
    else if (p->therm == ERROR_NOT_SUPPORTED)
        lstrcpyA(t, "Not available: an older nv50core.vxd.");
    else
        wsprintfA(t, "No fan data (error %lu).", p->therm);
    SetDlgItemTextA(h, IDC_FAN_NOTE, t);
}

/* THERM_GET again, for the timer and after Apply */
static void fan_refresh(HWND h, struct page *p)
{
    struct nv50_therm_info_out f;
    DWORD e;
    memset(&f, 0, sizeof f);
    e = vxd_call(NV50_IOCTL_THERM_GET, NULL, 0, &f, sizeof f);
    if (e != p->therm) plog("fan: THERM_GET %lu (was %lu)", e, p->therm);
    p->therm = e;
    if (!e) p->fan = f;
    fan_readout(h, p);
}

static void fan_enable(HWND h, const struct page *p)
{
    BOOL on = p->therm == 0 && p->fan.ok;
    enable(h, IDC_GRP_FAN, on);
    enable(h, IDC_FAN_AUTO, on);
    enable(h, IDC_FAN_FIXED, on);
    enable(h, IDC_FAN_VBIOS, on);
    enable(h, IDC_FAN_PCT, on && IsDlgButtonChecked(h, IDC_FAN_FIXED) == BST_CHECKED);
    enable(h, IDC_FAN_PCT_LBL, on);
}

/* The radio buttons and the floor from p->cur, the card default from
 * THERM_GET */
static void fill_fan(HWND h, struct page *p)
{
    char t[80];
    int was = p->loading;
    p->loading = 1;
    if (p->therm == 0 && p->fan.ok)
        wsprintfA(t, "Do &not control (card default, %lu %%)", (DWORD)p->fan.vbios_duty);
    else
        lstrcpyA(t, "Do &not control (card default)");
    SetDlgItemTextA(h, IDC_FAN_VBIOS, t);
    CheckRadioButton(h, IDC_FAN_AUTO, IDC_FAN_VBIOS, IDC_FAN_AUTO + (int)(p->cur.fan_mode <= 2 ? p->cur.fan_mode : 0));
    SendDlgItemMessageA(h, IDC_FAN_PCT, EM_LIMITTEXT, 3, 0);
    SetDlgItemInt(h, IDC_FAN_PCT, p->cur.fan_fixed, FALSE);
    fan_enable(h, p);
    fan_readout(h, p);
    p->loading = was;
}

static void fill_about(HWND h, const struct page *p)
{
    const struct nv50_info *i = &p->info;
    const struct nv50_board *b = nv50_board_find(i->pci_id);
    char t[400], disp[160], rate[24], board[40];
    rate[0] = 0;
    if (p->hz) wsprintfA(rate, ", %lu Hz", p->hz);
    if (p->native)
        wsprintfA(disp, "native, %lux%lu at %lu bpp on %lux%lu%s", (DWORD)i->fb_width, (DWORD)i->fb_height,
                  (DWORD)i->fb_bpp, (DWORD)i->disp_out_width, (DWORD)i->disp_out_height, rate);
    else
        wsprintfA(disp, "VBE, %lux%lu at %lu bpp%s", (DWORD)i->fb_width, (DWORD)i->fb_height, (DWORD)i->fb_bpp, rate);
    wsprintfA(t, W98NV50_NAME_STR " " W98NV50_VERSION_STR ": nv50core.vxd API %lu, this page API %lu.\r\n"
                 "%s%s, GPU NV%02lX, %lu MB VRAM.\r\nDisplay: %s.", (DWORD)i->api_version, (DWORD)NV50CORE_API_VERSION,
              nv50_board_name(i->pci_id, i->chipset, board, sizeof board), b && b->confirmed ? "" : " (not confirmed)",
              (DWORD)i->chipset, (DWORD)(i->vram_size >> 20), disp);
    SetDlgItemTextA(h, IDC_ABOUT, t);
}

/* GET_INFO, DISP_PORTS and SCANOUT_STATUS again (after an Apply) */
static void refresh_state(struct page *p)
{
    struct nv50_scanout_status_out sc;
    DWORD e1, e3;
    memset(&p->info, 0, sizeof p->info);
    memset(&p->ports, 0, sizeof p->ports);
    memset(&sc, 0, sizeof sc);
    e1 = vxd_call(NV50_IOCTL_GET_INFO, NULL, 0, &p->info, sizeof p->info);
    p->ports_e = vxd_call(NV50_IOCTL_DISP_PORTS, NULL, 0, &p->ports, sizeof p->ports);
    e3 = vxd_call(NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &sc, sizeof sc);
    p->hz = !e3 && sc.frame_us ? (1000000u + sc.frame_us / 2) / sc.frame_us : 0;
    p->native = !e1 && (p->info.core_flags & NV50_COREF_NATIVE_DISP) && p->info.disp_state == NV50_DISPS_UP;
    p->later = !e1 && (p->info.core_flags & NV50_COREF_NATIVE_DISP) && p->info.disp_state == NV50_DISPS_FAILED;
    plog("page: GET_INFO %lu (API %lu, disp state %lu, screens %lx, heads %lx), DISP_PORTS %lu (%lu screen(s), primary "
         "port %lu, secondary port %lu, why %lu; port 1 %s \"%s\", port 2 %s \"%s\", port 3 %s \"%s\"), SCANOUT_STATUS %lu (%lu Hz)", e1,
         (DWORD)p->info.api_version, (DWORD)p->info.disp_state, (DWORD)p->info.disp_screens, (DWORD)p->info.disp_heads,
         p->ports_e, (DWORD)p->ports.screens, (DWORD)p->ports.primary, (DWORD)p->ports.secondary, (DWORD)p->ports.sec_why,
         screen_word(p->ports.port[0].screen), (const char *)p->ports.port[0].name, screen_word(p->ports.port[1].screen),
         (const char *)p->ports.port[1].name, port_there(p, 2) ? screen_word(p->ports.port[2].screen) : "none",
         (const char *)p->ports.port[2].name, e3, p->hz);
}

static void page_init(HWND h, struct page *p)
{
    DWORD e2;
    int created = 0;
    HDC dc;
    memset(&p->cur, 0, sizeof p->cur);
    memset(&p->fan, 0, sizeof p->fan);
    refresh_state(p);
    p->nports = port_there(p, 2) ? 3 : 2;       /* the board's: the same for the page's life */
    if (p->nports == 3) three_ports(h);
    e2 = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &p->cur, sizeof p->cur);
    p->therm = vxd_call(NV50_IOCTL_THERM_GET, NULL, 0, &p->fan, sizeof p->fan);
    dc = display_dc(&created);
    p->esc = dc != NULL;
    if (dc) display_dc_done(dc, created);
    plog("page: SETTINGS_GET %lu (gen %lu: primary %lu, secondary %lu, scaling %s/%s/%s, vsync %s, fps %lu (0 none)), THERM_GET %lu; "
         "native %d (failed this session %d), escape %s%s", e2, (DWORD)p->cur.gen, (DWORD)p->cur.primary,
         (DWORD)p->cur.secondary, name_of(scale_names, 4, p->cur.scale1), name_of(scale_names, 4, p->cur.scale2),
         name_of(scale_names, 4, p->cur.scale3), name_of(vsync_names, 3, p->cur.vsync), (DWORD)p->cur.fps_max, p->therm, p->native, p->later,
         p->esc ? "yes" : "no", created ? " (on the data object's device)" : "");
    if (e2) {
        /* nothing to show: the defaults, and Apply will try again */
        p->cur.primary = 1;
        p->cur.scale1 = p->cur.scale2 = p->cur.scale3 = NV50_SCALE_CENTRE;
        p->cur.fps_div = 1;
    }
    fill_lists(h, p);
    fill_fan(h, p);
    fill_about(h, p);
    show(h, p);
}

static void complain(HWND h, const char *text)
{
    MessageBoxA(GetParent(h), text, "GeForce", MB_OK | MB_ICONEXCLAMATION);
}

/* "Identify ports": a large port number on each screen for 3 s
 * (DISP_IDENTIFY: each head points at a picture of its port's number,
 * the desktop comes back on the timer) */
static void identify(HWND h, struct page *p, int on)
{
    struct nv50_disp_identify_in in;
    DWORD e;
    in.on = on ? 1u : 0u;
    in.reserved = 0;
    if (!on && !p->ident) return;
    e = vxd_call(NV50_IOCTL_DISP_IDENTIFY, &in, sizeof in, NULL, 0);
    plog("identify: %s -> %lu", on ? "on" : "off", e);
    if (on) {
        if (e) {
            complain(h, "The ports cannot be shown now (the native display is not up).");
            return;
        }
        p->ident = 1;
        SetTimer(h, IDENT_TIMER, IDENT_MS, NULL);
    } else {
        KillTimer(h, IDENT_TIMER);
        p->ident = 0;
    }
}

/* A screen plugged in or pulled while Windows runs: DISP_RESCAN looks at
 * the ports again (not the primary's), when the page is shown and every
 * RESCAN_TICKS readouts while it is. What changed shows in the port
 * labels at once; when the second screen is wanted and the mode up was
 * set with other screens, nv50.drv sets it again (the settings escape,
 * as after an Apply), unless the page has changes the user has not
 * applied yet (Apply does it then). An older nv50core.vxd answers an
 * error and nothing happens. */
#define RESCAN_TICKS 4
static void rescan(HWND h, struct page *p)
{
    struct nv50_disp_rescan_out rs;
    char t[240];
    DWORD e;
    int i, r = 0, want;
    if (!p->native || p->ident) return;
    memset(&rs, 0, sizeof rs);
    e = vxd_call(NV50_IOCTL_DISP_RESCAN, NULL, 0, &rs, sizeof rs);
    if (e) return;
    if (!rs.stale) p->stale_tried = 0;
    want = rs.stale && p->cur.secondary && !p->dirty && p->esc && !p->stale_tried;     /* once per change */
    if (!rs.changed && !want) return;
    if (want) {
        p->stale_tried = 1;
        r = settings_escape();
    }
    plog("rescan: changed %lu, stale %lu, %lu screen(s); NV50_ESC_SETTINGS -> %d", (DWORD)rs.changed, (DWORD)rs.stale,
         (DWORD)rs.screens, r);
    refresh_state(p);
    fill_about(h, p);
    if (!p->dirty) {
        show(h, p);
    } else {
        for (i = 0; i < p->nports; i++) {       /* the labels only: the user's choices stay */
            port_label(t, p, i);
            SetDlgItemTextA(h, IDC_PRIM_1 + i, t);
        }
    }
}

/* PSN_APPLY: TRUE when the page may close. */
static BOOL apply(HWND h, struct page *p)
{
    struct nv50_settings now, want, got, back;
    char t[400];
    DWORD e;
    int r, r2, display;
    if (!p->dirty) return TRUE;
    memset(&now, 0, sizeof now);
    if ((e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &now, sizeof now)) != 0) {
        plog("apply: SETTINGS_GET error %lu", e);
        wsprintfA(t, "nv50core.vxd did not answer (error %lu); nothing was changed.", e);
        complain(h, t);
        return FALSE;
    }
    want = now;
    read_controls(h, p, &want);
    memset(&got, 0, sizeof got);
    if ((e = vxd_call(NV50_IOCTL_SETTINGS_SET, &want, sizeof want, &got, sizeof got)) != 0) {
        plog("apply: SETTINGS_SET error %lu", e);
        wsprintfA(t, "nv50core.vxd refused the settings (error %lu); nothing was changed.", e);
        complain(h, t);
        return FALSE;
    }
    plog("apply: SETTINGS_SET gen %lu -> %lu: primary %lu, secondary %lu, scaling %s/%s/%s, vsync %s, fps %lu (0 none), fan mode %lu "
         "at %lu %%, anisotropy %lu, fsaa %lu, taa %s", (DWORD)now.gen, (DWORD)got.gen, (DWORD)got.primary,
         (DWORD)got.secondary, name_of(scale_names, 4, got.scale1), name_of(scale_names, 4, got.scale2),
         name_of(scale_names, 4, got.scale3), name_of(vsync_names, 3, got.vsync), (DWORD)got.fps_max, (DWORD)got.fan_mode, (DWORD)got.fan_fixed,
         (DWORD)got.aniso, (DWORD)got.fsaa, got.flags & NV50_FLAG_TAA ? "on" : "off");
    p->cur = got;
    p->dirty = 0;
    fan_refresh(h, p);
    fill_fan(h, p);                     /* what the VxD stored: a floor below the minimum shows raised */
    display = got.primary != now.primary || got.secondary != now.secondary || got.scale1 != now.scale1 ||
              got.scale2 != now.scale2 || got.scale3 != now.scale3;
    if (display) {
        r = settings_escape();
        plog("apply: NV50_ESC_SETTINGS -> %d", r);
        if (r <= 0) {
            /* nv50.drv stored the old values again itself (-1, -2); without
             * the escape (0) they are still the new ones: store the old
             * ones here, then read back what the VxD has */
            if (r == 0) {
                back = got;
                back.primary = now.primary;
                back.secondary = now.secondary;
                back.scale1 = now.scale1;
                back.scale2 = now.scale2;
                back.scale3 = now.scale3;
                e = vxd_call(NV50_IOCTL_SETTINGS_SET, &back, sizeof back, &got, sizeof got);
                plog("apply: the display settings back: SETTINGS_SET %lu", e);
            }
            e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &got, sizeof got);
            if (!e) p->cur = got;
            if (r == -2) {
                /* the native path is gone until a restart: what the page offers changes */
                r2 = (int)vxd_call(NV50_IOCTL_GET_INFO, NULL, 0, &p->info, sizeof p->info);
                (void)r2;
            }
            refresh_state(p);
            fill_about(h, p);
            show(h, p);
            complain(h, r == -2 ? "The display engine failed with the new display settings. The previous ones are "
                                  "stored again; the desktop runs on the VBE path until the next DOS box or "
                                  "settings change brings the native path back, or Windows restarts. "
                                  "debugcon.log and serial.log have the reasons."
                        : r == -1 ? "The display could not be set with the new display settings; the previous ones "
                                    "are back. debugcon.log has nv50.drv's reasons."
                                  : "nv50.drv did not take the new display settings; the previous ones are back.");
            return FALSE;
        }
        refresh_state(p);
        fill_about(h, p);
        if ((r - 1) & NV50_ESCS_NEXTBOOT) {
            wsprintfA(t, "The screen on port %lu cannot show the current desktop mode (%lux%lu). The choice is saved: at "
                         "the next start the desktop comes up on port %lu, in 640x480 at 60 Hz if it must, and you can "
                         "pick a mode it takes.", (DWORD)got.primary, (DWORD)p->info.fb_width, (DWORD)p->info.fb_height,
                      (DWORD)got.primary);
            complain(h, t);
        }
    }
    show(h, p);
    return TRUE;
}

static INT_PTR CALLBACK page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct page *p = (struct page *)GetWindowLongA(h, DWL_USER);
    switch (msg) {
    case WM_INITDIALOG:
        p = (struct page *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *p);
        SetWindowLongA(h, DWL_USER, (LONG)p);
        if (!p) {
            plog("page: no memory");
            return TRUE;
        }
        p->loading = 1;
        page_init(h, p);
        return TRUE;
    case WM_COMMAND: {
        WORD id = LOWORD(wp), code = HIWORD(wp);
        if (!p || p->loading) break;
        if (code == BN_CLICKED && id == IDC_IDENTIFY) {
            identify(h, p, 1);
            break;
        }
        if (code == BN_CLICKED && id >= IDC_FAN_AUTO && id <= IDC_FAN_VBIOS) fan_enable(h, p);
        if (code == CBN_SELCHANGE && id == IDC_FSAA) {
            LRESULT sel = SendDlgItemMessageA(h, IDC_FSAA, CB_GETCURSEL, 0, 0);
            fsaa_note(h, p, sel >= 0 && sel < 4 ? fsaa_levels[sel] : 0);
        }
        if ((code == BN_CLICKED && ((id >= IDC_PRIM_1 && id <= IDC_PRIM_3) || id == IDC_SEC_ON || id == IDC_SEC_OFF ||
                                    (id >= IDC_VSYNC_APP && id <= IDC_VSYNC_OFF) ||
                                    (id >= IDC_FAN_AUTO && id <= IDC_FAN_VBIOS) || id == IDC_TAA)) ||
            (code == CBN_SELCHANGE && (id == IDC_SCALE1 || id == IDC_SCALE2 || id == IDC_SCALE3 || id == IDC_ANISO || id == IDC_FSAA)) ||
            (code == EN_CHANGE && id == IDC_FAN_PCT)) {
            p->dirty = 1;
            SendMessageA(GetParent(h), PSM_CHANGED, (WPARAM)h, 0);
        }
        break;
    }
    case WM_HSCROLL:                    /* the frame limit's trackbar moved */
        if (p && !p->loading && lp && GetDlgCtrlID((HWND)lp) == IDC_FPS) {
            DWORD fps = fps_of_pos(SendDlgItemMessageA(h, IDC_FPS, TBM_GETPOS, 0, 0));
            fps_value(h, p, fps);
            if (fps != p->cur.fps_max && !p->dirty) {
                p->dirty = 1;
                SendMessageA(GetParent(h), PSM_CHANGED, (WPARAM)h, 0);
            }
        }
        break;
    case WM_TIMER:
        if (p && wp == IDENT_TIMER) identify(h, p, 0);
        if (p && wp == FAN_TIMER) {
            fan_refresh(h, p);
            if (++p->rescan_tick >= RESCAN_TICKS) {
                p->rescan_tick = 0;
                rescan(h, p);
            }
        }
        break;
    case WM_NOTIFY: {
        const NMHDR *nm = (const NMHDR *)lp;
        switch (nm->code) {
        case PSN_APPLY:
            if (p) identify(h, p, 0);
            SetWindowLongA(h, DWL_MSGRESULT, p && !apply(h, p) ? PSNRET_INVALID_NOCHANGEPAGE : PSNRET_NOERROR);
            return TRUE;
        case PSN_SETACTIVE:            /* shown: the readout every second */
            if (p && !p->fan_timer && SetTimer(h, FAN_TIMER, FAN_MS, NULL)) p->fan_timer = 1;
            if (p) fan_refresh(h, p);
            if (p) {
                p->rescan_tick = 0;
                rescan(h, p);
            }
            SetWindowLongA(h, DWL_MSGRESULT, 0);
            return TRUE;
        case PSN_KILLACTIVE:
            if (p && p->fan_timer) {
                KillTimer(h, FAN_TIMER);
                p->fan_timer = 0;
            }
            if (p) identify(h, p, 0);
            SetWindowLongA(h, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        break;
    }
    case WM_DESTROY:
        if (p && p->fan_timer) KillTimer(h, FAN_TIMER);
        if (p) identify(h, p, 0);
        if (p) HeapFree(GetProcessHeap(), 0, p);
        SetWindowLongA(h, DWL_USER, 0);
        break;
    }
    return FALSE;
}

static UINT CALLBACK page_cb(HWND h, UINT msg, LPPROPSHEETPAGEA psp)
{
    (void)h;
    (void)psp;
    if (msg == PSPCB_RELEASE) InterlockedDecrement(&g_pages);
    return 1;
}

typedef HPROPSHEETPAGE (WINAPI *create_page_fn)(LPCPROPSHEETPAGEA);
typedef BOOL (WINAPI *destroy_page_fn)(HPROPSHEETPAGE);
typedef void (WINAPI *init_cc_fn)(void);

static HMODULE comctl32(void)
{
    HMODULE m = GetModuleHandleA("COMCTL32.DLL");
    return m ? m : LoadLibraryA("COMCTL32.DLL");
}

/* ------------------------------------------------------- the extension */

struct cpl {
    IShellExtInit init;             /* also the object's IUnknown */
    IShellPropSheetExt sheet;
    LONG refs;
    int ours;                       /* Initialize found our driver */
};

#define FROM_INIT(p)  ((struct cpl *)(void *)(p))
#define FROM_SHEET(p) ((struct cpl *)(void *)((char *)(p) - offsetof(struct cpl, sheet)))

static int guid_eq(const GUID *a, const GUID *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

#define OLE_GUID(l) { l, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
static const GUID iid_unknown = OLE_GUID(0x00000000);
static const GUID iid_classfactory = OLE_GUID(0x00000001);
static const GUID iid_shellextinit = OLE_GUID(0x000214E8);
static const GUID iid_shellpropsheetext = OLE_GUID(0x000214E9);

static HRESULT cpl_qi(struct cpl *o, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (guid_eq(riid, &iid_unknown) || guid_eq(riid, &iid_shellextinit))
        *ppv = &o->init;
    else if (guid_eq(riid, &iid_shellpropsheetext))
        *ppv = &o->sheet;
    if (!*ppv) return E_NOINTERFACE;
    InterlockedIncrement(&o->refs);
    return S_OK;
}

static ULONG cpl_addref(struct cpl *o)
{
    return (ULONG)InterlockedIncrement(&o->refs);
}

static ULONG cpl_release(struct cpl *o)
{
    LONG r = InterlockedDecrement(&o->refs);
    if (r == 0) {
        HeapFree(GetProcessHeap(), 0, o);
        InterlockedDecrement(&g_objs);
    }
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE init_qi(IShellExtInit *t, REFIID riid, void **ppv) { return cpl_qi(FROM_INIT(t), riid, ppv); }
static ULONG STDMETHODCALLTYPE init_addref(IShellExtInit *t) { return cpl_addref(FROM_INIT(t)); }
static ULONG STDMETHODCALLTYPE init_release(IShellExtInit *t) { return cpl_release(FROM_INIT(t)); }

/* The data object's "Display Device" (UTF-16 on Win98 SE, T1; ANSI taken
 * too) into g_devname. The medium is not freed: ReleaseStgMedium is
 * ole32's, and GlobalFree of an HGLOBAL the data object might hand out
 * again is the riskier side; a few bytes per sheet (the T1 probe did the same). */
static void read_display_device(IDataObject *d)
{
    FORMATETC fe;
    STGMEDIUM m;
    const BYTE *b;
    DWORD n, i, j = 0;
    UINT cf;
    g_devname[0] = 0;
    if (!d || !(cf = RegisterClipboardFormatA("Display Device"))) return;
    fe.cfFormat = (CLIPFORMAT)cf;
    fe.ptd = NULL;
    fe.dwAspect = DVASPECT_CONTENT;
    fe.lindex = -1;
    fe.tymed = TYMED_HGLOBAL;
    memset(&m, 0, sizeof m);
    if (FAILED(IDataObject_GetData(d, &fe, &m))) return;
    if (m.tymed == TYMED_HGLOBAL && (b = (const BYTE *)GlobalLock(m.hGlobal)) != NULL) {
        n = (DWORD)GlobalSize(m.hGlobal);
        if (n >= 2 && b[1] == 0) {                  /* UTF-16 */
            for (i = 0; i + 1 < n && j < sizeof g_devname - 1; i += 2) {
                WORD c = (WORD)(b[i] | b[i + 1] << 8);
                if (!c) break;
                g_devname[j++] = c < 0x80 ? (char)c : '?';
            }
        } else {
            for (i = 0; i < n && b[i] && j < sizeof g_devname - 1; i++) g_devname[j++] = (char)b[i];
        }
        g_devname[j] = 0;
        GlobalUnlock(m.hGlobal);
    }
    if (m.pUnkForRelease) IUnknown_Release(m.pUnkForRelease);
}

static HRESULT STDMETHODCALLTYPE init_initialize(IShellExtInit *t, PCIDLIST_ABSOLUTE pidl, IDataObject *dobj, HKEY key)
{
    struct cpl *o = FROM_INIT(t);
    struct nv50_info info;
    DWORD e;
    (void)pidl;
    read_display_device(dobj);
    memset(&info, 0, sizeof info);
    e = vxd_call(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info);
    o->ours = !e && info.api_version == NV50CORE_API_VERSION && info.chipset != 0;
    plog("Initialize: hkeyProgID %08lX, display device \"%s\"; nv50core.vxd GET_INFO %lu: API %lu (ours %lu), chipset "
         "%02lX: %s", (DWORD)(ULONG_PTR)key, g_devname, e, (DWORD)info.api_version, (DWORD)NV50CORE_API_VERSION,
         (DWORD)info.chipset, o->ours ? "our adapter, the page follows" : "NOT ours (or another build): no page");
    return o->ours ? S_OK : E_FAIL;
}

static HRESULT STDMETHODCALLTYPE sheet_qi(IShellPropSheetExt *t, REFIID riid, void **ppv) { return cpl_qi(FROM_SHEET(t), riid, ppv); }
static ULONG STDMETHODCALLTYPE sheet_addref(IShellPropSheetExt *t) { return cpl_addref(FROM_SHEET(t)); }
static ULONG STDMETHODCALLTYPE sheet_release(IShellPropSheetExt *t) { return cpl_release(FROM_SHEET(t)); }

static HRESULT STDMETHODCALLTYPE sheet_addpages(IShellPropSheetExt *t, LPFNSVADDPROPSHEETPAGE add, LPARAM lp)
{
    struct cpl *o = FROM_SHEET(t);
    HMODULE cc;
    create_page_fn create;
    destroy_page_fn destroy;
    PROPSHEETPAGEA psp;
    HPROPSHEETPAGE hp;
    BOOL ok;
    if (!o->ours) return E_FAIL;
    cc = comctl32();
    if (cc) {                           /* the trackbar's class (registered already where desk.cpl runs) */
        init_cc_fn icc = (init_cc_fn)(void *)GetProcAddress(cc, "InitCommonControls");
        if (icc) icc();
    }
    create = cc ? (create_page_fn)(void *)GetProcAddress(cc, "CreatePropertySheetPageA") : NULL;
    destroy = cc ? (destroy_page_fn)(void *)GetProcAddress(cc, "DestroyPropertySheetPage") : NULL;
    if (!create) {
        plog("AddPages: no CreatePropertySheetPageA in comctl32");
        return E_FAIL;
    }
    memset(&psp, 0, sizeof psp);
    psp.dwSize = PROPSHEETPAGEA_V1_SIZE;
    psp.dwFlags = PSP_USECALLBACK | PSP_USEREFPARENT;   /* the title is the dialog's caption, "GeForce" */
    psp.hInstance = g_inst;
    psp.pszTemplate = MAKEINTRESOURCEA(IDD_PAGE);
    psp.pfnDlgProc = page_proc;
    psp.pfnCallback = page_cb;
    psp.pcRefParent = &g_refparent;
    hp = create(&psp);
    if (!hp) {
        plog("AddPages: CreatePropertySheetPageA failed, error %lu", GetLastError());
        return E_FAIL;
    }
    InterlockedIncrement(&g_pages);
    ok = add(hp, lp);
    plog("AddPages: page %s", ok ? "added" : "refused by the sheet");
    if (!ok && destroy) destroy(hp);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sheet_replacepage(IShellPropSheetExt *t, EXPPS id, LPFNSVADDPROPSHEETPAGE rep, LPARAM lp)
{
    (void)t;
    (void)id;
    (void)rep;
    (void)lp;
    return E_NOTIMPL;
}

static const IShellExtInitVtbl init_vtbl = { init_qi, init_addref, init_release, init_initialize };
static const IShellPropSheetExtVtbl sheet_vtbl = { sheet_qi, sheet_addref, sheet_release, sheet_addpages,
                                                   sheet_replacepage };

/* ------------------------------------------------------ class factory */

static HRESULT STDMETHODCALLTYPE cf_qi(IClassFactory *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!guid_eq(riid, &iid_unknown) && !guid_eq(riid, &iid_classfactory)) return E_NOINTERFACE;
    *ppv = t;
    IClassFactory_AddRef(t);
    return S_OK;
}

/* the factory is static; a reference held by the shell keeps the DLL */
static ULONG STDMETHODCALLTYPE cf_addref(IClassFactory *t)
{
    (void)t;
    return (ULONG)InterlockedIncrement(&g_locks);
}

static ULONG STDMETHODCALLTYPE cf_release(IClassFactory *t)
{
    (void)t;
    return (ULONG)InterlockedDecrement(&g_locks);
}

static HRESULT STDMETHODCALLTYPE cf_create(IClassFactory *t, IUnknown *outer, REFIID riid, void **ppv)
{
    struct cpl *o;
    HRESULT hr;
    (void)t;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    o = (struct cpl *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *o);
    if (!o) return E_OUTOFMEMORY;
    o->init.lpVtbl = &init_vtbl;
    o->sheet.lpVtbl = &sheet_vtbl;
    o->refs = 1;
    InterlockedIncrement(&g_objs);
    hr = cpl_qi(o, riid, ppv);
    cpl_release(o);
    return hr;
}

static HRESULT STDMETHODCALLTYPE cf_lock(IClassFactory *t, BOOL lock)
{
    (void)t;
    if (lock)
        InterlockedIncrement(&g_locks);
    else
        InterlockedDecrement(&g_locks);
    return S_OK;
}

static const IClassFactoryVtbl cf_vtbl = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static IClassFactory factory = { &cf_vtbl };

/* -------------------------------------------------------------- exports */

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!guid_eq(rclsid, &clsid_nv50cpl)) return CLASS_E_CLASSNOTAVAILABLE;
    return cf_qi(&factory, riid, ppv);
}

STDAPI DllCanUnloadNow(void)
{
    return g_objs == 0 && g_locks == 0 && g_pages == 0 && g_refparent == 0 ? S_OK : S_FALSE;
}

/* Entry point (-nostartfiles: no MinGW CRT startup). */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char host[MAX_PATH];
        g_inst = inst;
        DisableThreadLibraryCalls(inst);
        host[0] = 0;
        GetModuleFileNameA(NULL, host, sizeof host);
        plog("nv50cpl.dll " W98NV50_VERSION_STR " loaded in %s (API %lu)", host, (DWORD)NV50CORE_API_VERSION);
    } else if (reason == DLL_PROCESS_DETACH) {
        plog("unloaded: objects %ld, factory refs %ld, pages %ld", g_objs, g_locks, g_pages);
    }
    return TRUE;
}
