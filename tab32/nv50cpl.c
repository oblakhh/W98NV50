/* SPDX-License-Identifier: MIT */
/*
 * nv50cpl.c - W98NV50's three pages in Display Properties > Settings >
 * Advanced (tab32/README.md has every control and how it applies):
 *
 *   Output      the display policy (docs/display-policy.md): the screen of
 *               the desktop, the second screen, the scaling, "Identify".
 *               Greyed when the native display path is not up or nv50.drv
 *               does not answer NV50_ESC_SETTINGS. After a native failure
 *               this session (disp_state FAILED) it stays usable, for the
 *               next start. The rescan (DISP_RESCAN) runs when the page is
 *               shown and every 4 s while it is
 *   Games       vsync, the frame limit, anisotropic filtering, FSAA and
 *               transparency antialiasing, for all games or for one: a
 *               game's own values are keys of the registry that the two
 *               drivers read (core/profile.h), the VxD has no part in them
 *   GeForce     the fan, with the temperature read every second while the
 *               page is shown, the shadow framebuffer's switch for DOS games
 *               (ShadowLfb in the registry, no setting of api.h), and About
 *
 * One dialog procedure serves the three (page_proc), each with its own
 * struct page. Apply (and OK) reaches every page that was shown once: it
 * sends the controls the user changed on it over the VxD's copy of that
 * moment (SETTINGS_SET), so the pages cannot undo each other, nor nvset
 * meanwhile. The VxD clamps and keeps the values in the registry. Only
 * Output sends ExtEscape(NV50_ESC_SETTINGS), which makes nv50.drv set the
 * mode again. A primary screen that cannot take the desktop mode applies
 * at the next start (NV50_ESCS_NEXTBOOT). If the set fails otherwise,
 * nv50.drv sets and stores the old values again, the page says so and
 * answers PSNRET_INVALID: the sheet stays open and turns to it, and the
 * pages after it keep their changes until the next OK. Cancel: nothing was
 * applied, nothing to undo.
 *
 * Registration (T1's finding, docs/history/hardware-2026-12-13.md "driver tab T1"): under
 * the display adapter's class key, HKR\shellex\PropertySheetHandlers\
 * W98NV50 = NV50CPL_CLSID_STR (drv16/nv50.inf; tab32/nv50cpl.reg for the
 * dev loop), so desk.cpl loads us only for our adapter. Initialize gets
 * hkeyProgID = HKLM and a data object with "Display Device"; the pages are
 * added only when nv50core.vxd answers GET_INFO with our API version.
 *
 * The DLL: an in-process COM server, one class (IShellExtInit +
 * IShellPropSheetExt), vtables in C as the T1 probe (tabprobe, since removed) proved
 * them in the VM; ANSI, no C runtime (-nodefaultlibs; memset/memcpy below
 * for what GCC emits itself), imports from kernel32, user32, gdi32 and
 * advapi32 only (check_imports.py); comctl32 (CreatePropertySheetPageA),
 * comdlg32 (GetOpenFileNameA) and version.dll are bound at run time with
 * GetProcAddress, there being no Win98 SE export lists for them yet. Log: port 0xE9 (debugcon.log), lines "nv50cpl: ...".
 */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <prsht.h>
#include <commdlg.h>
#include <stdarg.h>
#include <stddef.h>
#include "nv50core/api.h"
#include "nv50core/version.h"
#include "board.h"
#include "profile.h"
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

/* One of the VxD's switches in the registry (vxd/design.md section 7), read
 * as the VxD reads it: absent or no number is on. */
static int switch_on(const char *name)
{
    HKEY k;
    DWORD type = 0, size = 63;
    u32 n = 1;
    BYTE b[64];
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, 0, KEY_READ, &k)) return 1;
    if (RegQueryValueExA(k, name, NULL, &type, b, &size) || !nv50_settings_reg_parse(type, b, size, &n)) n = 1;
    RegCloseKey(k);
    return n != 0;
}

static LONG switch_set(const char *name, DWORD v)
{
    HKEY k;
    LONG e = RegCreateKeyExA(HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL);
    if (e) return e;
    e = RegSetValueExA(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    if (!e) RegFlushKey(k);             /* a DOS game may take Windows down */
    RegCloseKey(k);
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

/* ----------------------------------------------------------- the pages */

static const struct page_def {
    WORD id;                            /* its dialog template */
    const char *title;                  /* as the template's caption, for its messages and the log */
} page_defs[] = { { IDD_OUTPUT, "Output" }, { IDD_GAMES, "Games" }, { IDD_GEFORCE, "GeForce" } };
#define NPAGES  (sizeof page_defs / sizeof page_defs[0])

/* The Games page's model: what the user has chosen and not applied yet
 * too. The controls show one game of it, or all games. */
#define NAME_MAX 64
struct game {
    char key[16];                       /* its registry key, empty: not stored yet */
    char name[NAME_MAX];
    char path[MAX_PATH];
    struct nv50_profile p;              /* its own values; a value without its bit is "Default" */
    int dirty;
};
struct games {
    struct nv50_profile all;            /* the general values the user changed */
    struct game g[NV50_GAMES_MAX];      /* sorted by name */
    int n;
    int sel;                            /* the game shown, -1 all games */
    char gone[NV50_GAMES_MAX][16];      /* the keys of the games removed */
    int ngone;
};

struct page {
    const struct page_def *def;
    struct nv50_info info;
    struct nv50_settings cur;           /* the VxD's copy at WM_INITDIALOG / after the last Apply */
    struct nv50_disp_ports_out ports;   /* DISP_PORTS: the screens on the ports, what the heads drive */
    DWORD ports_e;                      /* its error: 0, or the native path is not there */
    DWORD hz;                           /* the display's refresh, 0 unknown */
    DWORD therm;                        /* THERM_GET's error */
    struct nv50_therm_info_out fan;
    int native;                         /* the native display path is up: Output applies */
    int later;                          /* it failed this session (VBE now): it applies at the next start */
    int shadow;                         /* ShadowLfb as shown: 0 or 1 */
    int esc;                            /* nv50.drv answers NV50_ESC_SETTINGS */
    int ident;                          /* DISP_IDENTIFY is on (the timer turns it off) */
    int loading;                        /* WM_INITDIALOG/show: no PSM_CHANGED */
    int stale_tried;                    /* the escape was sent for the screens as they are now */
    int dirty;
    int nports;                         /* 3 in IDD_OUTPUT3, else 2 */
    struct games *games;                /* the Games page's, else NULL */
    u32 prim_shown;                     /* the primary the radio buttons show for p->cur */
    int timer;                          /* SHOWN_TIMER runs (the page is shown) */
};

#define IDENT_TIMER     1
#define IDENT_MS        3000
#define SHOWN_TIMER     2               /* while the page is shown: Output's rescan, GeForce's readout */
#define RESCAN_MS       4000
#define FAN_MS          1000

static const char *const scale_names[4] = { "centred", "centred", "full", "aspect" };     /* NONE is CENTRE */
static const char *const vsync_names[3] = { "application", "always on", "always off" };
static const char *const scale_items[3] = { "Centred", "Full screen", "Keep aspect ratio" };   /* NV50_SCALE_CENTRE.. */
static const char *const vsync_items[3] = { "Application-controlled", "Always on", "Always off" };  /* NV50_VSYNC_APP.. */
static const char *const aniso_items[5] = { "Application-controlled", "2x", "4x", "8x", "16x" };
static const DWORD aniso_levels[5] = { NV50_ANISO_APP, 2, 4, 8, 16 };
static const char *const fsaa_items[4] = { "Application-controlled", "2x", "4x", "8x" };
static const DWORD fsaa_levels[4] = { NV50_FSAA_APP, 2, 4, 8 };
static const char *const taa_items[2] = { "Off", "On" };
static const DWORD taa_levels[2] = { 0, 1 };

/* The frame limit's list: entry 0 none, k = 1..FPS_LAST is 10 + 5k fps
 * (15..200) */
#define FPS_LAST        ((NV50_FPS_MAX_HI - 10) / NV50_FPS_MAX_STEP)

static DWORD fps_of(DWORD k)
{
    return k ? 10 + NV50_FPS_MAX_STEP * k : 0;
}

static DWORD fps_index(DWORD fps)
{
    if (!fps) return 0;
    if (fps < NV50_FPS_MAX_LO) fps = NV50_FPS_MAX_LO;
    if (fps > NV50_FPS_MAX_HI) fps = NV50_FPS_MAX_HI;
    return (fps - 10) / NV50_FPS_MAX_STEP;
}

/* A list's chosen entry when it is one of n, else -1. */
static int chosen(HWND h, int id, int n)
{
    LRESULT sel = SendDlgItemMessageA(h, id, CB_GETCURSEL, 0, 0);
    return sel >= 0 && sel < n ? (int)sel : -1;
}

static void choose(HWND h, int id, int i)
{
    SendDlgItemMessageA(h, id, CB_SETCURSEL, (WPARAM)i, 0);
}

static void fill(HWND h, int id, const char *const *items, int n)
{
    int i;
    for (i = 0; i < n; i++) SendDlgItemMessageA(h, id, CB_ADDSTRING, 0, (LPARAM)items[i]);
}

/* Games' lists, in core/profile.h's order. levels NULL: the entry is the
 * value (vsync), items NULL: the frame limit. */
static const struct {
    WORD id;
    int n;
    const char *const *items;
    const DWORD *levels;
} lists[NV50_PROFILE_N] = {
    { IDC_VSYNC, 3, vsync_items, NULL },
    { IDC_FPS, FPS_LAST + 1, NULL, NULL },
    { IDC_ANISO, 5, aniso_items, aniso_levels },
    { IDC_FSAA, 4, fsaa_items, fsaa_levels },
    { IDC_TAA, 2, taa_items, taa_levels },
};

static u32 item_value(int i, int k)
{
    return !lists[i].items ? fps_of((DWORD)k) : lists[i].levels ? lists[i].levels[k] : (u32)k;
}

static int item_index(int i, u32 v)
{
    int k;
    if (!lists[i].items) return (int)fps_index(v);
    for (k = 0; k < lists[i].n; k++)
        if (item_value(i, k) == v) return k;
    return 0;
}

static void item_text(char *t, int i, int k)
{
    if (lists[i].items) lstrcpyA(t, lists[i].items[k]);
    else if (!k) lstrcpyA(t, "None");
    else wsprintfA(t, "%lu frames per second", fps_of((DWORD)k));
}

static const char *name_of(const char *const *names, DWORD n, DWORD v)
{
    return v < n ? names[v] : "?";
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

/* The card has socket i. */
static BOOL port_there(const struct nv50_disp_ports_out *po, int i)
{
    return po->port[i].dcb_dac != 0xffffffffu || po->port[i].dcb_tmds != 0xffffffffu;
}

/* Socket i's name: "1 DVI", or "port 1" where the VBIOS names no sockets
 * (a card with two DVI-I sockets). */
static void sock_name(char *t, const struct page *p, int i)
{
    static const char *const sockets[4] = { "", "DVI", "VGA", "HDMI" };
    DWORD k = p->ports_e ? 0 : p->ports.port[i].socket;
    if (k >= NV50_SOCKET_DVI && k <= NV50_SOCKET_HDMI) wsprintfA(t, "%d %s", i + 1, sockets[k]);
    else wsprintfA(t, "port %d", i + 1);
}

/* The socket's radio button: "1  DVI: ENC EV2436W (digital)", "2  VGA:
 * nothing connected", "Port 1: Unknown screen (analog)". The digit is the
 * access key. */
static void port_label(char *t, const struct page *p, int i)
{
    const struct nv50_port_info *o = &p->ports.port[i];
    const char *name = o->edid && o->name[0] ? (const char *)o->name : "Unknown screen";
    char sock[16];
    sock_name(sock, p, i);
    if (sock[0] == 'p') wsprintfA(t, "Port &%d: ", i + 1);
    else wsprintfA(t, "&%d  %s: ", i + 1, sock + 2);
    if (p->ports_e || o->screen == NV50_SCREEN_NONE) lstrcatA(t, "nothing connected");
    else wsprintfA(t + lstrlenA(t), "%s (%s)", name, screen_word(o->screen));
}

static u32 scale_of(const struct nv50_settings *s, int i)
{
    return i == 0 ? s->scale1 : i == 1 ? s->scale2 : s->scale3;
}

static const WORD scale_ids[3] = { IDC_SCALE1, IDC_SCALE2, IDC_SCALE3 };

/* The port of a third screen, 0 when at most two are connected: the one
 * that is neither the desktop's nor the lowest other (docs/display-policy.md) */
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

/* The line under "Same picture on a second screen": where the second
 * screen is, why it is off, or why the page is grey. It has room for one
 * line (232 dialog units). */
static void second_note(char *t, const struct page *p, BOOL disp)
{
    const struct nv50_disp_ports_out *po = &p->ports;
    char a[16], b[16];
    int third;
    t[0] = 0;
    if (p->later) {
        lstrcpyA(t, "The native display failed this session: applies at the next start.");
    } else if (!p->native || p->ports_e) {
        lstrcpyA(t, "Not available: the VBE path drives the display (the VBIOS chooses).");
    } else if (!disp) {
        lstrcpyA(t, "Not available: nv50.drv does not take settings (an older driver?).");
    } else if (po->blind && po->blind <= NV50_PORT_MAX) {
        sock_name(a, p, (int)po->blind - 1);
        wsprintfA(t, "No screen was recognised: %s gets at most 1024x768 at 60 Hz.", a);
    } else if (po->screens < 2) {
        lstrcpyA(t, "Only one screen is connected.");
    } else if (!p->cur.secondary && po->primary) {
        sock_name(a, p, (int)po->primary - 1);
        wsprintfA(t, "Only %s shows the desktop.", a);
    } else if (po->secondary) {
        sock_name(a, p, (int)po->secondary - 1);
        wsprintfA(t, "Now on %s.", a);
        if ((third = third_port(po)) != 0) {
            sock_name(b, p, third - 1);
            if (b[0] == 'p') b[0] = 'P';
            wsprintfA(t + lstrlenA(t), " %s stays dark: the card drives two screens.", b);
        }
    } else if (po->sec_why == NV50_SEC_NOFIT) {
        wsprintfA(t, "The second screen stays off: nothing it declares fits %lux%lu.", (DWORD)p->info.fb_width,
                  (DWORD)p->info.fb_height);
    } else if (po->sec_why == NV50_SEC_FAILED) {
        lstrcpyA(t, "The second screen did not come up (debug logs); the primary is fine.");
    }
}

/* Output's controls and lines from p->cur and what the ports have. */
static void show_output(HWND h, struct page *p)
{
    const struct nv50_settings *s = &p->cur;
    const struct nv50_disp_ports_out *po = &p->ports;
    BOOL disp = ((p->native && p->esc) || p->later) && !p->ports_e;
    BOOL two = disp && po->screens >= 2;
    char t[200];
    int i;
    p->loading = 1;
    for (i = 0; i < p->nports; i++) {
        port_label(t, p, i);
        SetDlgItemTextA(h, IDC_PRIM_1 + i, t);
    }
    /* the setting, or where the desktop is while that socket has no screen */
    p->prim_shown = s->primary >= 1 && s->primary <= (u32)p->nports ? s->primary : 1;
    if (!p->ports_e && po->port[p->prim_shown - 1].screen == NV50_SCREEN_NONE && po->primary >= 1 && po->primary <= (u32)p->nports)
        p->prim_shown = po->primary;
    CheckRadioButton(h, IDC_PRIM_1, IDC_PRIM_1 + p->nports - 1, IDC_PRIM_1 + (int)p->prim_shown - 1);
    CheckDlgButton(h, IDC_SECOND, s->secondary ? BST_CHECKED : BST_UNCHECKED);

    enable(h, IDC_GRP_DESK, disp);
    enable(h, IDC_PRIM_LBL, two);
    enable(h, IDC_SCALE_LBL, disp);
    enable(h, IDC_GRP_SECOND, disp);
    enable(h, IDC_SECOND, disp);
    for (i = 0; i < p->nports; i++) {
        /* greyed with one screen: it is the desktop's */
        BOOL dig = disp && po->port[i].screen == NV50_SCREEN_DIGITAL && po->port[i].edid;
        u32 v = scale_of(s, i);
        enable(h, IDC_PRIM_1 + i, two && po->port[i].screen != NV50_SCREEN_NONE);
        /* analog screens never scale, nor one without EDID (it gets the mode's own timing) */
        choose(h, scale_ids[i], !dig ? -1 : v >= 1 && v <= 3 ? (int)v - 1 : 0);
        enable(h, scale_ids[i], dig);
    }
    enable(h, IDC_IDENTIFY, p->native && !p->ports_e && po->primary);
    second_note(t, p, disp);
    SetDlgItemTextA(h, IDC_SECOND_NOTE, t);       /* enabled always: it says why the rest is grey */

    wsprintfA(t, "Desktop: %lux%lu, %lu bit.", (DWORD)p->info.fb_width, (DWORD)p->info.fb_height, (DWORD)p->info.fb_bpp);
    if (p->native && !p->ports_e && po->primary >= 1 && po->primary <= NV50_PORT_MAX && po->port[po->primary - 1].width) {
        const struct nv50_port_info *o = &po->port[po->primary - 1];
        char sock[16];
        sock_name(sock, p, (int)po->primary - 1);
        /* the setting's socket got its screen after the start: the desktop
         * moves there at the next one (docs/display-policy.md) */
        if (po->primary != s->primary && s->primary >= 1 && s->primary <= (u32)p->nports &&
            po->port[s->primary - 1].screen != NV50_SCREEN_NONE) {
            sock_name(sock, p, (int)s->primary - 1);
            wsprintfA(t + lstrlenA(t), " At the next start: %s.", sock);
            sock_name(sock, p, (int)po->primary - 1);
        }
        if (sock[0] == 'p') sock[0] = 'P';
        wsprintfA(t + lstrlenA(t), "\r\n%s shows it as %lux%lu at %lu Hz.", sock, (DWORD)o->width, (DWORD)o->height,
                  (DWORD)o->refresh);
    }
    SetDlgItemTextA(h, IDC_SETUP, t);
    p->loading = 0;
}

/* Value i for all games: the user's choice, else the VxD's */
static u32 all_value(const struct page *p, int i)
{
    const struct nv50_profile *a = &p->games->all;
    return a->set & (1u << i) ? a->v[i] : nv50_profile_get(&p->cur, (u32)i);
}

/* The list of games, the one shown chosen in it */
static void show_names(HWND h, const struct page *p)
{
    const struct games *g = p->games;
    int i;
    SendDlgItemMessageA(h, IDC_GAME, CB_RESETCONTENT, 0, 0);
    SendDlgItemMessageA(h, IDC_GAME, CB_ADDSTRING, 0, (LPARAM)"All games");
    for (i = 0; i < g->n; i++) SendDlgItemMessageA(h, IDC_GAME, CB_ADDSTRING, 0, (LPARAM)g->g[i].name);
    choose(h, IDC_GAME, g->sel + 1);
}

/* A path into a control one line high, its middle left out if it is too long */
static void show_path(HWND h, int id, const char *path)
{
    char t[MAX_PATH + 8];
    HWND c = GetDlgItem(h, id);
    HDC dc = GetDC(c);
    HGDIOBJ old = SelectObject(dc, (HGDIOBJ)SendMessageA(c, WM_GETFONT, 0, 0));
    RECT r;
    GetClientRect(c, &r);
    lstrcpynA(t, path, MAX_PATH);
    DrawTextA(dc, t, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS | DT_MODIFYSTRING);
    SelectObject(dc, old);
    ReleaseDC(c, dc);
    SetWindowTextA(c, t);
}

/* The game's controls: its values, or those of all games */
static void show_games(HWND h, struct page *p)
{
    const struct games *g = p->games;
    const struct game *one = g->sel >= 0 ? &g->g[g->sel] : NULL;
    char t[80], d[64];
    int i, k;
    p->loading = 1;
    if (one) show_path(h, IDC_GAME_PATH, one->path);
    else SetDlgItemTextA(h, IDC_GAME_PATH, "For every game that has no settings of its own.");
    enable(h, IDC_GAME_ADD, g->n < (int)NV50_GAMES_MAX);
    enable(h, IDC_GAME_REMOVE, one != NULL);
    for (i = 0; i < (int)NV50_PROFILE_N; i++) {
        SendDlgItemMessageA(h, lists[i].id, CB_RESETCONTENT, 0, 0);
        if (one) {
            item_text(d, i, item_index(i, all_value(p, i)));
            wsprintfA(t, "Default (%s)", d);
            SendDlgItemMessageA(h, lists[i].id, CB_ADDSTRING, 0, (LPARAM)t);
        }
        for (k = 0; k < lists[i].n; k++) {
            item_text(t, i, k);
            SendDlgItemMessageA(h, lists[i].id, CB_ADDSTRING, 0, (LPARAM)t);
        }
        if (!one) k = item_index(i, all_value(p, i));
        else k = one->p.set & (1u << i) ? item_index(i, one->p.v[i]) + 1 : 0;
        choose(h, lists[i].id, k);
    }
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
 * what the page showed (p->cur), one function a page: a value nvset or
 * another page changed meanwhile is kept unless this page changed it too. */
static void read_output(HWND h, const struct page *p, struct nv50_settings *s)
{
    int v, i;
    if ((v = checked(h, IDC_PRIM_1, p->nports)) >= 0 && (u32)v + 1 != p->prim_shown) s->primary = (u32)v + 1;
    v = IsDlgButtonChecked(h, IDC_SECOND) == BST_CHECKED;
    if (v != (p->cur.secondary != 0)) s->secondary = v ? NV50_SECONDARY_ON : NV50_SECONDARY_OFF;
    for (i = 0; i < p->nports; i++) {
        u32 *f = i == 0 ? &s->scale1 : i == 1 ? &s->scale2 : &s->scale3;
        if ((v = chosen(h, scale_ids[i], 3)) >= 0 && (u32)v + 1 != scale_of(&p->cur, i)) *f = (u32)v + 1;
    }
}

/* The user chose an entry of list i: into the model. */
static void game_chosen(HWND h, struct page *p, int i)
{
    struct games *g = p->games;
    struct nv50_profile *f = g->sel >= 0 ? &g->g[g->sel].p : &g->all;
    int own = g->sel >= 0, k = chosen(h, lists[i].id, lists[i].n + own) - own;     /* -1: "Default" */
    if (k < -own) return;
    if (k >= 0) f->v[i] = item_value(i, k);
    if (own ? k >= 0 : f->v[i] != nv50_profile_get(&p->cur, (u32)i)) f->set |= 1u << i;
    else f->set &= ~(1u << i);
    if (own) g->g[g->sel].dirty = 1;
}

static void read_geforce(HWND h, const struct page *p, struct nv50_settings *s)
{
    int v;
    if ((v = checked(h, IDC_FAN_AUTO, 3)) >= 0 && (u32)v != p->cur.fan_mode) s->fan_mode = (u32)v;
    if (IsWindowEnabled(GetDlgItem(h, IDC_FAN_PCT))) {
        BOOL ok = FALSE;
        UINT n = GetDlgItemInt(h, IDC_FAN_PCT, &ok, FALSE);
        if (ok && n != p->cur.fan_fixed) s->fan_fixed = n > 100 ? 100 : n;   /* the VxD raises it to the minimum */
    }
}

/* The readout from p->fan (THERM_GET), beside the radio buttons */
static void fan_readout(HWND h, const struct page *p)
{
    char t[160], temp[24];
    if (p->therm == 0 && p->fan.temp != NV50_THERM_NOTEMP) wsprintfA(temp, "%lu \xB0" "C", (DWORD)p->fan.temp);
    else lstrcpyA(temp, "no reading");
    if (p->therm == 0 && p->fan.ok)
        wsprintfA(t, "Temperature: %s\r\nFan: %lu %%", temp, (DWORD)p->fan.duty);
    else if (p->therm == 0)
        wsprintfA(t, "Temperature: %s\r\nThe VBIOS drives the fan.", temp);
    else if (p->therm == ERROR_NOT_SUPPORTED)
        lstrcpyA(t, "Not available: an older nv50core.vxd.");
    else
        wsprintfA(t, "No fan data (error %lu).", p->therm);
    SetDlgItemTextA(h, IDC_FAN_NOTE, t);
}

/* THERM_GET again: when the page is shown, on its timer and after Apply */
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

/* The radio buttons and the floor from p->cur, the duty the card starts
 * with from THERM_GET */
static void fill_fan(HWND h, struct page *p)
{
    char t[80];
    int was = p->loading;
    p->loading = 1;
    if (p->therm == 0 && p->fan.ok)
        wsprintfA(t, "Do &not control (stays at %lu %%)", (DWORD)p->fan.vbios_duty);
    else
        lstrcpyA(t, "Do &not control");
    SetDlgItemTextA(h, IDC_FAN_VBIOS, t);
    CheckRadioButton(h, IDC_FAN_AUTO, IDC_FAN_VBIOS, IDC_FAN_AUTO + (int)(p->cur.fan_mode <= 2 ? p->cur.fan_mode : 0));
    SendDlgItemMessageA(h, IDC_FAN_PCT, EM_LIMITTEXT, 3, 0);
    SetDlgItemInt(h, IDC_FAN_PCT, p->cur.fan_fixed, FALSE);
    fan_enable(h, p);
    fan_readout(h, p);
    p->loading = was;
}

/* "Faster VESA graphics": grey while a switch it needs is off. */
static void fill_dos(HWND h, struct page *p)
{
    const char *off = !switch_on("MiniVDD") ? "MiniVDD" : !switch_on("DosFlip") ? "DosFlip" : NULL;
    char t[100];
    p->shadow = switch_on("ShadowLfb");
    CheckDlgButton(h, IDC_SHADOW, p->shadow ? BST_CHECKED : BST_UNCHECKED);
    enable(h, IDC_GRP_DOS, !off);
    enable(h, IDC_SHADOW, !off);
    if (off) wsprintfA(t, "Not available while the switch %s is 0.", off);
    else lstrcpyA(t, "Turn it off if a game shows a wrong picture. Applies to the next game.");
    SetDlgItemTextA(h, IDC_SHADOW_NOTE, t);
}

static void fill_about(HWND h, const struct page *p)
{
    const struct nv50_info *i = &p->info;
    const struct nv50_board *b = nv50_board_find(i->pci_id);
    char t[400], shown[48], board[40];
    shown[0] = 0;
    if (p->native && i->disp_out_width && p->hz)
        wsprintfA(shown, ", shown as %lux%lu at %lu Hz", (DWORD)i->disp_out_width, (DWORD)i->disp_out_height, p->hz);
    else if (p->hz)
        wsprintfA(shown, " at %lu Hz", p->hz);
    wsprintfA(t, W98NV50_NAME_STR " " W98NV50_VERSION_STR "\r\n%s (GPU NV%02lX%s), %lu MB video memory\r\n"
                 "Desktop %lux%lu, %lu bit%s\r\nDisplay path: %s.",
              nv50_board_name(i->pci_id, i->chipset, board, sizeof board), (DWORD)i->chipset,
              b && b->confirmed ? "" : ", not confirmed", (DWORD)(i->vram_size >> 20), (DWORD)i->fb_width,
              (DWORD)i->fb_height, (DWORD)i->fb_bpp, shown, p->native ? "native" : "VBE");
    SetDlgItemTextA(h, IDC_ABOUT, t);
}

/* "Copy": About's lines on the clipboard, for a report. */
static void copy_about(HWND h)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 400);
    char *t = g ? (char *)GlobalLock(g) : NULL;
    BOOL ok = FALSE;
    if (t) {
        GetDlgItemTextA(h, IDC_ABOUT, t, 398);
        lstrcatA(t, "\r\n");
        GlobalUnlock(g);
        if (OpenClipboard(h)) {
            EmptyClipboard();
            ok = SetClipboardData(CF_TEXT, g) != NULL;      /* the clipboard's now */
            CloseClipboard();
        }
    }
    if (g && !ok) GlobalFree(g);
    plog("copy: %s", ok ? "on the clipboard" : "failed");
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
    if (!p->info.fb_width) {                                /* on the VBE path the VxD does not know the mode, Windows does */
        HDC dc = GetDC(NULL);
        p->info.fb_width = (u32)GetSystemMetrics(SM_CXSCREEN);
        p->info.fb_height = (u32)GetSystemMetrics(SM_CYSCREEN);
        p->info.fb_bpp = (u32)(GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES));
        ReleaseDC(NULL, dc);
    }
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
         (const char *)p->ports.port[1].name, !p->ports_e && port_there(&p->ports, 2) ? screen_word(p->ports.port[2].screen) : "none",
         (const char *)p->ports.port[2].name, e3, p->hz);
}

static void init_output(HWND h, struct page *p)
{
    int i, created = 0;
    HDC dc = display_dc(&created);
    p->esc = dc != NULL;
    if (dc) display_dc_done(dc, created);
    p->nports = GetDlgItem(h, IDC_PRIM_3) ? 3 : 2;      /* as the template has them (sheet_addpages) */
    plog("Output: primary %lu, secondary %lu, scaling %s/%s/%s; native %d (failed this session %d), escape %s%s",
         (DWORD)p->cur.primary, (DWORD)p->cur.secondary, name_of(scale_names, 4, p->cur.scale1),
         name_of(scale_names, 4, p->cur.scale2), name_of(scale_names, 4, p->cur.scale3), p->native, p->later,
         p->esc ? "yes" : "no", created ? " (on the data object's device)" : "");
    for (i = 0; i < p->nports; i++) fill(h, scale_ids[i], scale_items, 3);
    show_output(h, p);
}

/* ------------------------------------------------- settings for one game */

/* A string value into t[size], empty when it is not there */
static void reg_text(HKEY k, const char *name, char *t, DWORD size)
{
    DWORD type = 0, n = size;
    memset(t, 0, size);
    if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)t, &n) || type != REG_SZ) t[0] = 0;
    t[size - 1] = 0;
}

static const char *file_part(const char *path)
{
    const char *f = path;
    for (; *path; path++)
        if (*path == '\\') f = path + 1;
    return f;
}

/* A new game's place in the list, which is sorted by name */
static struct game *game_insert(struct games *g, const char *name)
{
    int i = g->n++;
    for (; i > 0 && lstrcmpiA(g->g[i - 1].name, name) > 0; i--) g->g[i] = g->g[i - 1];
    memset(&g->g[i], 0, sizeof g->g[i]);
    lstrcpynA(g->g[i].name, name, NAME_MAX);
    return &g->g[i];
}

static void games_load(struct games *g)
{
    char sub[16], path[MAX_PATH], name[NAME_MAX];
    HKEY games, k;
    DWORD i, n;
    LONG e;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, NV50_GAMES_KEY, 0, KEY_READ, &games)) return;
    for (i = 0; i < NV50_GAMES_MAX; i++) {
        n = sizeof sub;
        if ((e = RegEnumKeyExA(games, i, sub, &n, NULL, NULL, NULL, NULL)) == ERROR_NO_MORE_ITEMS) break;
        if (e || RegOpenKeyExA(games, sub, 0, KEY_READ, &k)) continue;
        reg_text(k, "Path", path, sizeof path);
        reg_text(k, "Name", name, sizeof name);
        if (path[0]) {
            struct game *o = game_insert(g, name[0] ? name : file_part(path));
            lstrcpyA(o->key, sub);
            lstrcpyA(o->path, path);
            for (n = 0; n < NV50_PROFILE_N; n++) {
                DWORD type = 0, size = 63;
                BYTE b[64];
                if (!RegQueryValueExA(k, nv50_profile_name(n), NULL, &type, b, &size) &&
                    nv50_settings_reg_parse(type, b, size, &o->p.v[n]))
                    o->p.set |= 1u << n;
            }
        }
        RegCloseKey(k);
    }
    RegCloseKey(games);
    plog("Games: %d game(s) with settings of their own", g->n);
}

/* One game into its key, a free one (0000 on) when it is new */
static LONG game_store(HKEY games, struct game *o)
{
    DWORD i, how;
    HKEY k;
    LONG e;
    if (o->key[0]) {
        e = RegCreateKeyExA(games, o->key, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL);
    } else {
        for (i = 0;; i++) {
            wsprintfA(o->key, "%04lu", i);
            e = RegCreateKeyExA(games, o->key, 0, NULL, 0, KEY_WRITE, NULL, &k, &how);
            if (e || how == REG_CREATED_NEW_KEY) break;
            RegCloseKey(k);
        }
        if (e) o->key[0] = 0;
    }
    if (e) return e;
    e = RegSetValueExA(k, "Path", 0, REG_SZ, (const BYTE *)o->path, (DWORD)lstrlenA(o->path) + 1);
    if (!e) e = RegSetValueExA(k, "Name", 0, REG_SZ, (const BYTE *)o->name, (DWORD)lstrlenA(o->name) + 1);
    for (i = 0; i < NV50_PROFILE_N && !e; i++) {
        DWORD v = o->p.v[i];
        if (o->p.set & (1u << i)) e = RegSetValueExA(k, nv50_profile_name(i), 0, REG_DWORD, (const BYTE *)&v, sizeof v);
        else RegDeleteValueA(k, nv50_profile_name(i));
    }
    RegCloseKey(k);
    plog("apply Games: key %s \"%s\" %s: own values %lx (error %ld)", o->key, o->name, o->path, (DWORD)o->p.set, e);
    return e;
}

/* The games removed, added and changed, into the registry. What an error
 * leaves is tried again at the next Apply. */
static LONG games_store(struct games *g)
{
    HKEY games;
    LONG e = 0;
    int i, work = g->ngone;
    for (i = 0; i < g->n; i++) work |= g->g[i].dirty;
    if (!work) return 0;
    if ((e = RegCreateKeyExA(HKEY_LOCAL_MACHINE, NV50_GAMES_KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &games, NULL)) != 0) return e;
    while (g->ngone && !e) {
        e = RegDeleteKeyA(games, g->gone[g->ngone - 1]);
        plog("apply Games: key %s removed (error %ld)", g->gone[g->ngone - 1], e);
        if (e == ERROR_FILE_NOT_FOUND) e = 0;
        if (!e) g->ngone--;
    }
    for (i = 0; i < g->n && !e; i++)
        if (g->g[i].dirty && !(e = game_store(games, &g->g[i]))) g->g[i].dirty = 0;
    RegCloseKey(games);
    return e;
}

/* The product's name from the EXE's version block, FALSE without one */
static BOOL product_name(char *t, const char *path)
{
    typedef DWORD (WINAPI *size_fn)(LPCSTR, LPDWORD);
    typedef BOOL (WINAPI *info_fn)(LPCSTR, DWORD, DWORD, LPVOID);
    typedef BOOL (WINAPI *query_fn)(LPCVOID, LPCSTR, LPVOID *, PUINT);
    HMODULE m = LoadLibraryA("VERSION.DLL");
    size_fn size = m ? (size_fn)(void *)GetProcAddress(m, "GetFileVersionInfoSizeA") : NULL;
    info_fn info = m ? (info_fn)(void *)GetProcAddress(m, "GetFileVersionInfoA") : NULL;
    query_fn query = m ? (query_fn)(void *)GetProcAddress(m, "VerQueryValueA") : NULL;
    DWORD n, zero;
    void *b = NULL;
    char sub[60];
    const char *v;
    WORD *tr;
    UINT len;
    t[0] = 0;
    if (size && info && query && (n = size(path, &zero)) != 0 && (b = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n)) != NULL &&
        info(path, 0, n, b) && query(b, "\\VarFileInfo\\Translation", (void **)&tr, &len) && len >= 4) {
        wsprintfA(sub, "\\StringFileInfo\\%04x%04x\\ProductName", tr[0], tr[1]);
        if (query(b, sub, (void **)&v, &len) && len) {
            while (*v == ' ') v++;
            lstrcpynA(t, v, NAME_MAX);
        }
    }
    if (b) HeapFree(GetProcessHeap(), 0, b);
    if (m) FreeLibrary(m);
    return t[0] != 0;
}

/* The name to begin with: the product's, else the folder's, else (a
 * program in a drive's root) the file's */
static void propose_name(char *t, const char *path)
{
    char dir[MAX_PATH];
    if (product_name(t, path)) return;
    lstrcpyA(dir, path);
    if (file_part(dir) > dir) dir[file_part(dir) - dir - 1] = 0;
    lstrcpynA(t, file_part(dir) > dir ? file_part(dir) : file_part(path), NAME_MAX);
}

/* The dialog after the choice of the EXE. lp: the new game, its path and
 * a name to begin with filled in */
static INT_PTR CALLBACK name_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct game *o = (struct game *)GetWindowLongA(h, DWL_USER);
    char *t;
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        o = (struct game *)lp;
        SetWindowLongA(h, DWL_USER, (LONG)lp);
        show_path(h, IDC_ADD_PATH, o->path);
        SendDlgItemMessageA(h, IDC_ADD_NAME, EM_LIMITTEXT, NAME_MAX - 1, 0);
        SetDlgItemTextA(h, IDC_ADD_NAME, o->name);
        SendDlgItemMessageA(h, IDC_ADD_NAME, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(h, IDC_ADD_NAME));
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_ADD_NAME && HIWORD(wp) == EN_CHANGE && o) {
            GetDlgItemTextA(h, IDC_ADD_NAME, o->name, NAME_MAX);
            for (t = o->name; *t == ' '; t++) {}
            enable(h, IDOK, *t != 0);
            for (i = 0; t[i]; i++) o->name[i] = t[i];       /* without the blanks before it */
            o->name[i] = 0;
        } else if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            EndDialog(h, LOWORD(wp));
        } else {
            break;
        }
        return TRUE;
    }
    return FALSE;
}

/* "Add game...": the EXE, then its name. TRUE when the model changed. */
static BOOL game_add(HWND h, struct page *p)
{
    typedef BOOL (WINAPI *open_fn)(LPOPENFILENAMEA);
    struct games *g = p->games;
    HMODULE m = LoadLibraryA("COMDLG32.DLL");
    open_fn open = m ? (open_fn)(void *)GetProcAddress(m, "GetOpenFileNameA") : NULL;
    char file[MAX_PATH];
    struct game o, *n;
    OPENFILENAMEA of;
    BOOL ok;
    DWORD len;
    int i;
    memset(&of, 0, sizeof of);
    memset(&o, 0, sizeof o);
    file[0] = 0;
    of.lStructSize = OPENFILENAME_SIZE_VERSION_400A;        /* Windows 98 takes no other */
    of.hwndOwner = GetParent(h);
    of.lpstrFilter = "Programs (*.exe)\0*.exe\0";
    of.lpstrFile = file;
    of.nMaxFile = sizeof file;
    of.lpstrTitle = "Add game";
    of.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    ok = open && open(&of);
    if (m) FreeLibrary(m);
    if (!ok) return FALSE;
    /* the form in which Windows reports a running program */
    len = GetLongPathNameA(file, o.path, sizeof o.path);
    if (!len || len >= sizeof o.path) lstrcpyA(o.path, file);
    for (i = 0; i < g->n; i++)
        if (nv50_path_same(g->g[i].path, o.path)) {         /* there already: shown */
            g->sel = i;
            return FALSE;
        }
    propose_name(o.name, o.path);
    if (DialogBoxParamA(g_inst, MAKEINTRESOURCEA(IDD_ADDGAME), GetParent(h), name_proc, (LPARAM)&o) != IDOK) return FALSE;
    n = game_insert(g, o.name);
    lstrcpyA(n->path, o.path);
    n->dirty = 1;
    g->sel = (int)(n - g->g);
    return TRUE;
}

static void game_remove(struct games *g)
{
    int i = g->sel;
    if (i < 0) return;
    if (g->g[i].key[0]) lstrcpyA(g->gone[g->ngone++], g->g[i].key);
    for (g->n--; i < g->n; i++) g->g[i] = g->g[i + 1];
    g->sel = -1;
}

static void page_init(HWND h, struct page *p)
{
    DWORD e;
    refresh_state(p);
    e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &p->cur, sizeof p->cur);
    plog("page %s: SETTINGS_GET %lu (gen %lu)", p->def->title, e, (DWORD)p->cur.gen);
    if (e) {
        /* nothing to show: the defaults, and Apply will try again */
        p->cur.primary = 1;
        p->cur.scale1 = p->cur.scale2 = p->cur.scale3 = NV50_SCALE_CENTRE;
        p->cur.fps_div = 1;
    }
    switch (p->def->id) {
    case IDD_OUTPUT:
        init_output(h, p);
        break;
    case IDD_GAMES:
        p->games = (struct games *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *p->games);
        if (!p->games) break;
        p->games->sel = -1;
        games_load(p->games);
        show_names(h, p);
        show_games(h, p);
        break;
    default:
        p->therm = vxd_call(NV50_IOCTL_THERM_GET, NULL, 0, &p->fan, sizeof p->fan);
        fill_fan(h, p);
        fill_dos(h, p);
        fill_about(h, p);
    }
    p->loading = 0;
}

static void complain(HWND h, const struct page *p, const char *text)
{
    MessageBoxA(GetParent(h), text, p->def->title, MB_OK | MB_ICONEXCLAMATION);
}

/* "Identify": a large port number on each screen for 3 s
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
            complain(h, p, "The ports cannot be shown now (the native display is not up).");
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
 * the ports again (not the primary's), when Output is shown and every
 * RESCAN_MS while it is. What changed shows in the port
 * labels at once; when the second screen is wanted and the mode up was
 * set with other screens, nv50.drv sets it again (the settings escape,
 * as after an Apply), unless the page has changes the user has not
 * applied yet (Apply does it then). An older nv50core.vxd answers an
 * error and nothing happens. */
static void rescan(HWND h, struct page *p)
{
    struct nv50_disp_rescan_out rs;
    char t[100];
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
    if (!p->dirty) {
        show_output(h, p);
    } else {
        for (i = 0; i < p->nports; i++) {       /* the labels only: the user's choices stay */
            port_label(t, p, i);
            SetDlgItemTextA(h, IDC_PRIM_1 + i, t);
        }
    }
}

/* Output's second half of an Apply, when a display setting changed from
 * *now to *stored: nv50.drv sets the mode again. FALSE when it could not. */
static BOOL apply_display(HWND h, struct page *p, const struct nv50_settings *now, const struct nv50_settings *stored)
{
    struct nv50_settings got = *stored, back;
    char t[400];
    DWORD e;
    int r = settings_escape();
    plog("apply: NV50_ESC_SETTINGS -> %d", r);
    if (r <= 0) {
        /* nv50.drv stored the old values again itself (-1, -2); without
         * the escape (0) they are still the new ones: store the old
         * ones here, then read back what the VxD has */
        if (r == 0) {
            back = got;
            back.primary = now->primary;
            back.secondary = now->secondary;
            back.scale1 = now->scale1;
            back.scale2 = now->scale2;
            back.scale3 = now->scale3;
            e = vxd_call(NV50_IOCTL_SETTINGS_SET, &back, sizeof back, &got, sizeof got);
            plog("apply: the display settings back: SETTINGS_SET %lu", e);
        }
        e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &got, sizeof got);
        if (!e) p->cur = got;
        refresh_state(p);               /* -2: the native path is gone, what the page offers changes */
        show_output(h, p);
        complain(h, p, r == -2 ? "The display engine failed with the new display settings. The previous ones are "
                              "stored again; the desktop runs on the VBE path until the next DOS box or "
                              "settings change brings the native path back, or Windows restarts. "
                              "debugcon.log and serial.log have the reasons."
                    : r == -1 ? "The display could not be set with the new display settings; the previous ones "
                                "are back. debugcon.log has nv50.drv's reasons."
                              : "nv50.drv did not take the new display settings; the previous ones are back.");
        return FALSE;
    }
    refresh_state(p);
    if ((r - 1) & NV50_ESCS_NEXTBOOT) {
        char sock[16];
        sock_name(sock, p, (int)got.primary - 1);
        wsprintfA(t, "The screen on %s cannot show the current desktop mode (%lux%lu). The choice is saved: at "
                     "the next start the desktop comes up on %s, in 640x480 at 60 Hz if it must, and you can "
                     "pick a mode it takes.", sock, (DWORD)p->info.fb_width, (DWORD)p->info.fb_height, sock);
        complain(h, p, t);
    }
    return TRUE;
}

/* PSN_APPLY: TRUE when the page may close. */
static BOOL apply(HWND h, struct page *p)
{
    struct nv50_settings now, want, got;
    char t[120];
    DWORD e;
    int v;
    if (!p->dirty) return TRUE;
    memset(&now, 0, sizeof now);
    if ((e = vxd_call(NV50_IOCTL_SETTINGS_GET, NULL, 0, &now, sizeof now)) != 0) {
        plog("apply %s: SETTINGS_GET error %lu", p->def->title, e);
        wsprintfA(t, "nv50core.vxd did not answer (error %lu); nothing was changed.", e);
        complain(h, p, t);
        return FALSE;
    }
    want = now;
    switch (p->def->id) {
    case IDD_OUTPUT: read_output(h, p, &want); break;
    case IDD_GAMES:
        if (!p->games) return TRUE;
        if ((e = (DWORD)games_store(p->games)) != 0) {
            wsprintfA(t, "The registry did not take the settings of a game (error %lu).", e);
            complain(h, p, t);
            return FALSE;
        }
        nv50_profile_apply(&p->games->all, &now, &want);
        break;
    default:
        read_geforce(h, p, &want);
        /* the registry first: at every SETTINGS_SET, one that changes
         * nothing too, the VxD reads its switches again */
        v = IsDlgButtonChecked(h, IDC_SHADOW) == BST_CHECKED;
        if (v != p->shadow) {
            e = (DWORD)switch_set("ShadowLfb", (DWORD)v);
            plog("apply %s: ShadowLfb %d written (error %lu)", p->def->title, v, e);
            if (e) {
                wsprintfA(t, "The registry did not take the switch for DOS games (error %lu); nothing was changed.", e);
                complain(h, p, t);
                return FALSE;
            }
            p->shadow = v;
        }
    }
    memset(&got, 0, sizeof got);
    if ((e = vxd_call(NV50_IOCTL_SETTINGS_SET, &want, sizeof want, &got, sizeof got)) != 0) {
        plog("apply %s: SETTINGS_SET error %lu", p->def->title, e);
        wsprintfA(t, "nv50core.vxd refused the settings (error %lu).", e);
        complain(h, p, t);
        return FALSE;
    }
    plog("apply %s: SETTINGS_SET gen %lu -> %lu: primary %lu, secondary %lu, scaling %s/%s/%s, vsync %s, fps %lu (0 none), fan mode %lu "
         "at %lu %%, anisotropy %lu, fsaa %lu, taa %s", p->def->title, (DWORD)now.gen, (DWORD)got.gen, (DWORD)got.primary,
         (DWORD)got.secondary, name_of(scale_names, 4, got.scale1), name_of(scale_names, 4, got.scale2),
         name_of(scale_names, 4, got.scale3), name_of(vsync_names, 3, got.vsync), (DWORD)got.fps_max, (DWORD)got.fan_mode, (DWORD)got.fan_fixed,
         (DWORD)got.aniso, (DWORD)got.fsaa, got.flags & NV50_FLAG_TAA ? "on" : "off");
    p->cur = got;
    p->dirty = 0;
    switch (p->def->id) {
    case IDD_OUTPUT:
        if ((got.primary != now.primary || got.secondary != now.secondary || got.scale1 != now.scale1 ||
             got.scale2 != now.scale2 || got.scale3 != now.scale3) && !apply_display(h, p, &now, &got)) return FALSE;
        show_output(h, p);
        break;
    case IDD_GAMES:
        p->games->all.set = 0;
        show_games(h, p);
        break;
    default:
        fan_refresh(h, p);
        fill_fan(h, p);                 /* what the VxD stored: a floor below the minimum shows raised */
    }
    return TRUE;
}

/* The user changed a control: Apply becomes available. */
static void changed(HWND h, struct page *p)
{
    p->dirty = 1;
    SendMessageA(GetParent(h), PSM_CHANGED, (WPARAM)h, 0);
}

/* The page is shown: what may have changed since is read again, and
 * SHOWN_TIMER runs until another page is. */
static void page_shown(HWND h, struct page *p)
{
    UINT ms = 0;
    if (p->def->id == IDD_OUTPUT) {
        rescan(h, p);
        ms = RESCAN_MS;
    } else if (p->def->id == IDD_GEFORCE) {
        refresh_state(p);               /* Output may have set another mode */
        fill_about(h, p);
        fan_refresh(h, p);
        ms = FAN_MS;
    }
    if (ms && !p->timer && SetTimer(h, SHOWN_TIMER, ms, NULL)) p->timer = 1;
}

static void page_hidden(HWND h, struct page *p)
{
    if (p->timer) KillTimer(h, SHOWN_TIMER);
    p->timer = 0;
    identify(h, p, 0);
}

static INT_PTR CALLBACK page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct page *p = (struct page *)GetWindowLongA(h, DWL_USER);
    if (msg == WM_INITDIALOG) {
        p = (struct page *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *p);
        SetWindowLongA(h, DWL_USER, (LONG)p);
        if (!p) {
            plog("page: no memory");
            return TRUE;
        }
        p->def = (const struct page_def *)((const PROPSHEETPAGEA *)lp)->lParam;
        p->loading = 1;
        page_init(h, p);
        return TRUE;
    }
    if (!p) return FALSE;
    switch (msg) {
    case WM_COMMAND: {
        WORD id = LOWORD(wp), code = HIWORD(wp);
        if (p->loading || !lp) break;
        if (code == BN_CLICKED && id == IDC_IDENTIFY) {
            identify(h, p, 1);
            break;
        }
        if (code == BN_CLICKED && id == IDC_COPY) {
            copy_about(h);
            break;
        }
        if (p->def->id == IDD_GAMES) {
            int i;
            if (!p->games) break;
            if (code == CBN_SELCHANGE && id == IDC_GAME) {
                if ((i = chosen(h, IDC_GAME, p->games->n + 1)) >= 0) p->games->sel = i - 1;
                show_games(h, p);
                break;
            }
            if (code == BN_CLICKED && (id == IDC_GAME_ADD || id == IDC_GAME_REMOVE)) {
                BOOL new = id == IDC_GAME_REMOVE || game_add(h, p);
                if (id == IDC_GAME_REMOVE) game_remove(p->games);
                show_names(h, p);
                show_games(h, p);
                /* the button with the focus may be grey now */
                SendMessageA(h, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(h, IDC_GAME), TRUE);
                if (new) changed(h, p);
                break;
            }
            if (code != CBN_SELCHANGE) break;
            for (i = 0; i < (int)NV50_PROFILE_N; i++)
                if (lists[i].id == id) game_chosen(h, p, i);
        }
        if (code == BN_CLICKED && id >= IDC_FAN_AUTO && id <= IDC_FAN_VBIOS) fan_enable(h, p);
        /* every other button, every list and the fan's edit is a setting */
        if (code == BN_CLICKED || code == CBN_SELCHANGE || (code == EN_CHANGE && id == IDC_FAN_PCT)) changed(h, p);
        break;
    }
    case WM_TIMER:
        if (wp == IDENT_TIMER) identify(h, p, 0);
        else if (wp == SHOWN_TIMER && p->def->id == IDD_OUTPUT) rescan(h, p);
        else if (wp == SHOWN_TIMER) fan_refresh(h, p);
        break;
    case WM_NOTIFY:
        switch (((const NMHDR *)lp)->code) {
        case PSN_APPLY:
            identify(h, p, 0);
            SetWindowLongA(h, DWL_MSGRESULT, apply(h, p) ? PSNRET_NOERROR : PSNRET_INVALID);
            return TRUE;
        case PSN_SETACTIVE:
            page_shown(h, p);
            SetWindowLongA(h, DWL_MSGRESULT, 0);
            return TRUE;
        case PSN_KILLACTIVE:
            page_hidden(h, p);
            SetWindowLongA(h, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        page_hidden(h, p);
        SetWindowLongA(h, DWL_USER, 0);
        if (p->games) HeapFree(GetProcessHeap(), 0, p->games);
        HeapFree(GetProcessHeap(), 0, p);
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
         (DWORD)info.chipset, o->ours ? "our adapter, the pages follow" : "NOT ours (or another build): no page");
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
    unsigned i;
    BOOL ok, three;
    struct nv50_disp_ports_out ports;
    if (!o->ours) return E_FAIL;
    cc = comctl32();
    create = cc ? (create_page_fn)(void *)GetProcAddress(cc, "CreatePropertySheetPageA") : NULL;
    destroy = cc ? (destroy_page_fn)(void *)GetProcAddress(cc, "DestroyPropertySheetPage") : NULL;
    if (!create) {
        plog("AddPages: no CreatePropertySheetPageA in comctl32");
        return E_FAIL;
    }
    memset(&psp, 0, sizeof psp);
    psp.dwSize = PROPSHEETPAGEA_V1_SIZE;
    psp.dwFlags = PSP_USECALLBACK | PSP_USEREFPARENT;   /* the title is the dialog's caption */
    psp.hInstance = g_inst;
    psp.pfnDlgProc = page_proc;
    psp.pfnCallback = page_cb;
    psp.pcRefParent = &g_refparent;
    memset(&ports, 0, sizeof ports);
    three = !vxd_call(NV50_IOCTL_DISP_PORTS, NULL, 0, &ports, sizeof ports) && port_there(&ports, 2);
    for (i = 0; i < NPAGES; i++) {
        psp.pszTemplate = MAKEINTRESOURCEA(page_defs[i].id == IDD_OUTPUT && three ? IDD_OUTPUT3 : page_defs[i].id);
        psp.lParam = (LPARAM)&page_defs[i];
        hp = create(&psp);
        if (!hp) {
            plog("AddPages: %s: CreatePropertySheetPageA failed, error %lu", page_defs[i].title, GetLastError());
            continue;
        }
        InterlockedIncrement(&g_pages);
        ok = add(hp, lp);
        plog("AddPages: page %s %s", page_defs[i].title, ok ? "added" : "refused by the sheet");
        if (!ok && destroy) destroy(hp);
    }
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
