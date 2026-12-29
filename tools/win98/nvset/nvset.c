/* SPDX-License-Identifier: MIT */
/*
 * nvset.exe - the driver's settings from the command line, through
 * nv50core.vxd (SETTINGS_GET / SETTINGS_SET, api.h API 10). What the
 * driver tab's Apply will do (docs/history/plans/drivertab-plan.md T0), so every
 * step of the tab track can be tried before the tab exists:
 *
 *   NVSET                      the settings (the same as NVSET SHOW)
 *   NVSET vsync app|on|off     full-screen flips and every OpenGL swap: the
 *                              application's choice, always wait for the
 *                              display, never wait
 *   NVSET fps N                the frame limit: at most N of the same
 *                              a second, 15..200 in steps of 5 (the VxD
 *                              rounds down to the step); with vsync off a
 *                              cap on the frames a game renders (120 at
 *                              60 Hz), with vsync a whole number of
 *                              refreshes is paced on the display (30 at
 *                              60 Hz: every 2nd; 2026-11-10)
 *   NVSET fps none|off|0       no frame limit
 *   NVSET scale1 centre|full|aspect   port 1's scaling (a digital screen)
 *   NVSET scale2 centre|full|aspect   port 2's
 *   NVSET scale3 centre|full|aspect   port 3's, on a card that has one
 *   NVSET primary 1|2|3        the primary screen's port when more than one
 *                              is connected
 *   NVSET secondary on|off     the same picture on the second screen (head 1)
 *   NVSET fan auto|fixed N|vbios   the fan (T4): the VBIOS's curve by
 *                              temperature; N percent as a floor under the
 *                              curve (at least the VBIOS's minimum, 27 %);
 *                              do not control (the card's power-on duty,
 *                              73 % on the GTS 250, never changed)
 *   NVSET fan                  the temperature and the fan now (THERM_GET)
 *   NVSET aniso app|2|4|8|16   Direct3D's linear minification forced to
 *                              anisotropic filtering at that level (T9),
 *                              or the application's choice
 *   NVSET fsaa app|2|4|8       full-screen antialiasing forced on the flip
 *                              chains Direct3D draws into (T10) and on the
 *                              windows OpenGL draws into (G11): that many
 *                              samples a pixel, from the next full-screen
 *                              game (or device reset), GL window or window
 *                              size on; or the application's choice
 *   NVSET taa on|off           transparency antialiasing: alpha-tested
 *                              draws into a target with samples (forced
 *                              fsaa, a DX8 multisample type, a GL pixel
 *                              format's samples) get alpha to coverage,
 *                              within 250 ms in a running game; off by
 *                              default (docs/history/plans/transparency-aa-plan.md)
 *   NVSET reset                every setting back to its default
 *   NVSET mode                 the desktop's mode now (width, height, bits
 *                              a pixel, refresh)
 *   NVSET mode WxH[xBPP][@HZ]  the desktop's mode set and stored in the
 *                              registry (ChangeDisplaySettings with
 *                              CDS_UPDATEREGISTRY: a game that puts the
 *                              registry's mode back at start, as Unreal
 *                              Tournament's OpenGL renderer, keeps it);
 *                              the mode it was is printed first, to put
 *                              it back with the same command
 *   NVSET ports                what is on each port the card has: the
 *                              socket where the VBIOS names it, the
 *                              screen, which head drives it
 *   NVSET rescan               look at the ports again (DISP_RESCAN: a
 *                              screen plugged in or pulled while Windows
 *                              runs; not the primary's port), print what
 *                              is on them, and when the second screen is
 *                              on and the screens changed send nv50.drv
 *                              the escape, which sets the mode again: what
 *                              the Output tab does when it is shown
 *
 * Several pairs go in one call (NVSET vsync off fps 120): one SETTINGS_SET.
 * The VxD clamps (core/settings.c), keeps what it stored in the registry
 * (HKLM\Software\W98NV50\nv50, T2) and answers it, which is what is
 * printed (the frame limit as "fps none|N"). vsync and
 * fps apply at the next flip chain or within 250 ms
 * while flipping (nv50hal.dll); the display policy (primary, secondary,
 * scaling; docs/display-policy.md) at once: when one of them changed,
 * nvset sends nv50.drv the escape NV50_ESC_SETTINGS on the display, which
 * sets the mode again with them (T2); a primary that cannot take the
 * desktop mode applies at the next start. The fan mode applies at once
 * (the VxD, T4; the duty steps 3 % every 0.5 s up, 2.5 s down); nvset
 * then prints THERM_GET. aniso reaches nv50hal.dll within 250 ms; fsaa at
 * the next full-screen flip chain Direct3D draws into and the next buffers
 * nv50gl.dll makes for a window (a new window or a new size).
 *
 * Output: the console and where the driver logs (common/tlog.h: port
 * 0xE9 in the VM, "nvset: ..." in debugcon.log; the VxD's ring on a PC).
 * Exit code 0 when the settings were read (and stored), 1 when the VxD
 * refused or nv50.drv could not apply them, 2 for a usage error. CRT-free
 * like iniset and nvinfo: kernel32, user32 and gdi32 only (core/settings.c
 * for the defaults).
 */
#include <windows.h>
#include "nv50core/api.h"
#include "../common/tlog.h"
#include "settings.h"

/* drv16/nv50drv.h: nv50.drv's private escape for the settings */
#define NV50_ESC_SETTINGS   0x4E3A
#define NV50_ESCS_RESET     0x01
#define NV50_ESCS_INI_SCALE 0x02
#define NV50_ESCS_INI_OUT   0x04
#define NV50_ESCS_NOTNATIVE 0x08
#define NV50_ESCS_NEXTBOOT  0x10

/* no C runtime: GCC may emit these for struct copies and zeroing loops
 * (core/settings.c) */
void *memset(void *d, int c, unsigned int n);
void *memcpy(void *d, const void *s, unsigned int n);
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}
void *memcpy(void *d, const void *s, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    const BYTE *q = (const BYTE *)s;
    while (n--) *p++ = *q++;
    return d;
}

static void say(const char *fmt, ...)
{
    char buf[600];
    DWORD n;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("nvset: ", buf);
    lstrcatA(buf, "\r\n");
    if (h != INVALID_HANDLE_VALUE && h != NULL) WriteFile(h, buf, (DWORD)lstrlenA(buf), &n, NULL);
}

/* Split the command line in place; quotes group words. Returns argc. */
static int split(char *p, char **argv, int max)
{
    int argc = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc == max) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    return argc;
}

static const char *const vsync_names[3] = { "app", "on", "off" };
static const char *const scale_names[4] = { "centre", "centre", "full", "aspect" };   /* 0 (none) is centre */
static const char *const fan_names[3] = { "auto", "fixed", "vbios" };
static const char *const onoff_names[2] = { "off", "on" };

static const char *name_of(const char *const *names, DWORD n, DWORD v)
{
    return v < n ? names[v] : "?";
}

/* index of word in names, or the number it spells (0..n-1); -1 if neither */
static int choice(const char *word, const char *const *names, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (lstrcmpiA(word, names[i]) == 0) return i;
    if (word[0] >= '0' && word[0] < '0' + n && !word[1]) return word[0] - '0';
    return -1;
}

/* a decimal number, -1 if the word is not one */
static int number(const char *w)
{
    int v = 0;
    if (!*w) return -1;
    for (; *w; w++) {
        if (*w < '0' || *w > '9' || v > 100000) return -1;
        v = v * 10 + (*w - '0');
    }
    return v;
}

/* "WxH[xBPP][@HZ]" -> dm's fields; FALSE if the word is not one */
static BOOL parse_mode(const char *w, DEVMODEA *dm)
{
    DWORD v[4] = { 0, 0, 0, 0 };
    int k = 0, digits = 0;
    for (; *w; w++) {
        if (*w >= '0' && *w <= '9') {
            if (v[k] > 100000) return FALSE;
            v[k] = v[k] * 10 + (DWORD)(*w - '0');
            digits++;
        } else if (((*w == 'x' || *w == 'X') && k < 2) || (*w == '@' && k >= 1 && k < 3)) {
            if (!digits) return FALSE;
            if (*w == '@') k = 3;
            else k++;
            digits = 0;
        } else {
            return FALSE;
        }
    }
    if (!digits || k < 1 || !v[0] || !v[1]) return FALSE;
    dm->dmPelsWidth = v[0];
    dm->dmPelsHeight = v[1];
    dm->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    if (v[2]) { dm->dmBitsPerPel = v[2]; dm->dmFields |= DM_BITSPERPEL; }
    if (v[3]) { dm->dmDisplayFrequency = v[3]; dm->dmFields |= DM_DISPLAYFREQUENCY; }
    return TRUE;
}

/* the desktop's mode now: one line */
static void show_mode(const char *what)
{
    DEVMODEA dm;
    ZeroMemory(&dm, sizeof dm);
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm))
        say("mode %s: %lux%lux%lu@%lu", what, dm.dmPelsWidth, dm.dmPelsHeight, dm.dmBitsPerPel, dm.dmDisplayFrequency);
    else
        say("mode %s: EnumDisplaySettings failed (error %lu)", what, GetLastError());
}

/* THERM_GET: one line */
static void show_fan(HANDLE h)
{
    struct nv50_therm_info_out t;
    DWORD n = 0;
    char temp[24];
    ZeroMemory(&t, sizeof t);
    if (!DeviceIoControl(h, NV50_IOCTL_THERM_GET, NULL, 0, &t, sizeof t, &n, NULL) || n != sizeof t) {
        say("fan: THERM_GET failed (error %lu)", GetLastError());
        return;
    }
    if (t.temp == NV50_THERM_NOTEMP) lstrcpyA(temp, "no reading");
    else wsprintfA(temp, "%lu C", (DWORD)t.temp);
    if (!t.ok) {
        say("fan: %s; the driver does not drive this fan (the VBIOS's setting; serial.log has why)", temp);
        return;
    }
    say("fan: %s, %lu %% now, target %lu %%; mode %s (fixed floor %lu %%, card default %lu %%); curve %lu-%lu %% over "
        "%lu-%lu C", temp, (DWORD)t.duty, (DWORD)t.target,
        t.mode == NV50_FAN_FIXED ? "fixed" : t.mode == NV50_FAN_VBIOS ? "do not control" : "auto (by temperature)",
        (DWORD)t.fixed, (DWORD)t.vbios_duty, (DWORD)t.min_duty, (DWORD)t.max_duty, (DWORD)t.t_lo, (DWORD)t.t_hi);
}

static void show(const char *what, const struct nv50_settings *s)
{
    char an[16], fs[16], fp[16];
    const char *taa = s->flags & NV50_FLAG_TAA ? "on" : "off";
    if (s->fps_max) wsprintfA(fp, "%lu", (DWORD)s->fps_max);
    else lstrcpyA(fp, "none");
    if (s->aniso) wsprintfA(an, "%lux", (DWORD)s->aniso);
    else lstrcpyA(an, "app");
    if (s->fsaa) wsprintfA(fs, "%lux", (DWORD)s->fsaa);
    else lstrcpyA(fs, "app");
    say("%s gen %lu: primary port %lu, secondary %s, scaling port 1 %s port 2 %s port 3 %s, vsync %s, fps %s, fan %s (fixed %lu %%), "
        "aniso %s, fsaa %s, taa %s", what, (DWORD)s->gen, (DWORD)s->primary, name_of(onoff_names, 2, s->secondary),
        name_of(scale_names, 4, s->scale1), name_of(scale_names, 4, s->scale2),
        name_of(scale_names, 4, s->scale3), name_of(vsync_names, 3, s->vsync),
        fp, name_of(fan_names, 3, s->fan_mode), (DWORD)s->fan_fixed, an, fs, taa);
}

/* DISP_PORTS: one line for each port the card has */
static void show_ports(HANDLE h)
{
    static const char *const sockets[4] = { "", " (DVI)", " (VGA)", " (HDMI)" };
    static struct nv50_disp_ports_out po;
    DWORD n = 0, i;
    ZeroMemory(&po, sizeof po);
    if (!DeviceIoControl(h, NV50_IOCTL_DISP_PORTS, NULL, 0, &po, sizeof po, &n, NULL) || n != sizeof po) {
        say("DISP_PORTS failed (error %lu): no native display path", GetLastError());
        return;
    }
    for (i = 0; i < NV50_PORT_MAX; i++) {
        const struct nv50_port_info *p = &po.port[i];
        if (p->dcb_dac == 0xffffffffu && p->dcb_tmds == 0xffffffffu) continue;
        say("port %lu%s: %s \"%s\"%s%s%s", i + 1, name_of(sockets, 4, p->socket), p->screen == NV50_SCREEN_DIGITAL ? "digital" :
            p->screen == NV50_SCREEN_ANALOG ? "analog" : "nothing", (const char *)p->name,
            po.primary == i + 1 ? ", the primary (head 0)" : "", po.secondary == i + 1 ? ", the second screen (head 1)" : "",
            po.blind == i + 1 ? ", driven blind" : "");
    }
    if (po.screens > 2) say("%lu screens: two are shown at a time, the others stay dark", (DWORD)po.screens);
}

static void usage(void)
{
    say("usage: NVSET [show | reset | ports | rescan | vsync app|on|off | fps none|15..200 |");
    say("              scale1 centre|full|aspect | scale2 ... | scale3 ... |");
    say("              primary 1|2|3 | secondary on|off | fan [auto|fixed N|vbios] | aniso app|2|4|8|16 |");
    say("              fsaa app|2|4|8 | taa on|off | mode [WxH[xBPP][@HZ]]] ...");
}

/* "centre", "center", "none", "full", "aspect" (or 1..3) -> NV50_SCALE_*, -1 */
static int scale_choice(const char *w)
{
    if (lstrcmpiA(w, "center") == 0 || lstrcmpiA(w, "none") == 0 || lstrcmpiA(w, "centered") == 0) return (int)NV50_SCALE_CENTRE;
    return choice(w, scale_names, 4);
}

void __stdcall start(void)
{
    static char line[1024];
    char *argv[24];
    struct nv50_info info;
    struct nv50_settings cur, want, got;
    HANDLE h;
    DWORD n = 0;
    int argc, i, v;
    BOOL set = FALSE, rescan = FALSE, ports = FALSE, escape = FALSE, mode_show = FALSE, mode_set = FALSE;
    DEVMODEA dm;
    UINT rc = 0;

    lstrcpynA(line, GetCommandLineA(), sizeof line);
    argc = split(line, argv, 24);           /* argv[0] = the program */

    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        say("cannot open %s (error %lu): is nv50core.vxd loaded (the W98NV50 driver installed)?", NV50CORE_DEVICE_NAME,
            GetLastError());
        ExitProcess(1);
    }
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &n, NULL) ||
        info.api_version != NV50CORE_API_VERSION) {
        say("nv50core.vxd: GET_INFO error %lu, API %lu (nvset is API %lu: the VxD and nvset come from different "
            "builds)", GetLastError(), (DWORD)info.api_version, (DWORD)NV50CORE_API_VERSION);
        ExitProcess(1);
    }
    ZeroMemory(&cur, sizeof cur);
    if (!DeviceIoControl(h, NV50_IOCTL_SETTINGS_GET, NULL, 0, &cur, sizeof cur, &n, NULL) || n != sizeof cur) {
        say("SETTINGS_GET failed (error %lu, %lu bytes)", GetLastError(), n);
        ExitProcess(1);
    }
    want = cur;

    for (i = 1; i < argc && !rc; i++) {
        const char *k = argv[i], *val = i + 1 < argc ? argv[i + 1] : "";
        if (lstrcmpiA(k, "show") == 0) continue;
        if (lstrcmpiA(k, "fan") == 0 && (!*val || lstrcmpiA(val, "show") == 0)) {
            if (*val) i++;
            continue;                       /* shown below */
        }
        if (lstrcmpiA(k, "rescan") == 0) {
            rescan = TRUE;
            continue;
        }
        if (lstrcmpiA(k, "ports") == 0) {
            ports = TRUE;
            continue;
        }
        if (lstrcmpiA(k, "mode") == 0) {
            ZeroMemory(&dm, sizeof dm);
            dm.dmSize = sizeof dm;
            if (*val && parse_mode(val, &dm)) {
                mode_set = TRUE;
                i++;
            } else if (*val && val[0] >= '0' && val[0] <= '9') {
                say("not understood: mode %s (WxH, WxHxBPP or WxHxBPP@HZ)", val);
                rc = 2;
                break;
            }
            mode_show = TRUE;
            continue;
        }
        if (lstrcmpiA(k, "reset") == 0) {
            nv50_settings_defaults(&want);
            set = TRUE;
            continue;
        }
        if (lstrcmpiA(k, "vsync") == 0 && (v = choice(val, vsync_names, 3)) >= 0) {
            want.vsync = (u32)v;
        } else if (lstrcmpiA(k, "fps") == 0 && (lstrcmpiA(val, "off") == 0 || lstrcmpiA(val, "none") == 0)) {
            want.fps_max = 0;
        } else if (lstrcmpiA(k, "fps") == 0 && (v = number(val)) >= 0) {
            want.fps_max = (u32)v;          /* the VxD clamps to 15..200 in steps of 5, 0 none */
        } else if ((lstrcmpiA(k, "scale1") == 0 || lstrcmpiA(k, "scale") == 0) && (v = scale_choice(val)) >= 0) {
            want.scale1 = (u32)(v ? v : (int)NV50_SCALE_CENTRE);
        } else if (lstrcmpiA(k, "scale2") == 0 && (v = scale_choice(val)) >= 0) {
            want.scale2 = (u32)(v ? v : (int)NV50_SCALE_CENTRE);
        } else if (lstrcmpiA(k, "scale3") == 0 && (v = scale_choice(val)) >= 0) {
            want.scale3 = (u32)(v ? v : (int)NV50_SCALE_CENTRE);
        } else if (lstrcmpiA(k, "primary") == 0 && val[0] >= '1' && val[0] < '1' + (int)NV50_PORT_MAX && !val[1]) {
            want.primary = (u32)(val[0] - '0');
        } else if (lstrcmpiA(k, "secondary") == 0 && (v = choice(val, onoff_names, 2)) >= 0) {
            want.secondary = (u32)v;
        } else if (lstrcmpiA(k, "aniso") == 0 && (lstrcmpiA(val, "app") == 0 || lstrcmpiA(val, "application") == 0)) {
            want.aniso = NV50_ANISO_APP;
        } else if (lstrcmpiA(k, "aniso") == 0 && ((v = number(val)) == 2 || v == 4 || v == 8 || v == 16)) {
            want.aniso = (u32)v;
        } else if (lstrcmpiA(k, "fsaa") == 0 && (lstrcmpiA(val, "app") == 0 || lstrcmpiA(val, "application") == 0 ||
                                                 lstrcmpiA(val, "off") == 0)) {
            want.fsaa = NV50_FSAA_APP;
        } else if (lstrcmpiA(k, "fsaa") == 0 && ((v = number(val)) == 2 || v == 4 || v == 8)) {
            want.fsaa = (u32)v;
        } else if (lstrcmpiA(k, "taa") == 0 && (v = choice(val, onoff_names, 2)) >= 0) {
            want.flags = v ? want.flags | NV50_FLAG_TAA : want.flags & ~NV50_FLAG_TAA;
        } else if (lstrcmpiA(k, "fan") == 0 && (v = choice(val, fan_names, 3)) >= 0) {
            want.fan_mode = (u32)v;
            if (v == (int)NV50_FAN_FIXED && i + 2 < argc && number(argv[i + 2]) >= 0) {
                want.fan_fixed = (u32)number(argv[i + 2]);
                i++;
            }
        } else {
            say("not understood: %s %s", k, val);
            usage();
            rc = 2;
            break;
        }
        set = TRUE;
        i++;                                /* the value */
    }
    if (rc) ExitProcess(rc);

    if (rescan) {
        struct nv50_disp_rescan_out rs;
        ZeroMemory(&rs, sizeof rs);
        if (!DeviceIoControl(h, NV50_IOCTL_DISP_RESCAN, NULL, 0, &rs, sizeof rs, &n, NULL) || n != sizeof rs) {
            say("DISP_RESCAN failed (error %lu): an nv50core.vxd without it?", GetLastError());
            ExitProcess(1);
        }
        say("rescan: display state %lu, %s, %lu screen(s)%s", (DWORD)rs.state, rs.changed ? "the screens CHANGED" : "nothing new",
            (DWORD)rs.screens, rs.stale ? "; the mode up was set with other screens" : "");
        show_ports(h);
        escape = rs.stale && cur.secondary;
        if (rs.stale && !cur.secondary) say("the second screen is off (NVSET secondary on shows the desktop on it)");
    }
    if (ports && !rescan) show_ports(h);
    if (mode_show) {
        show_mode(mode_set ? "was" : "now");
        if (mode_set) {
            LONG r = ChangeDisplaySettingsA(&dm, CDS_UPDATEREGISTRY);
            if (r != DISP_CHANGE_SUCCESSFUL) {
                say("mode: ChangeDisplaySettings %ld (%s)", r, r == DISP_CHANGE_BADMODE ? "no such mode" :
                    r == DISP_CHANGE_RESTART ? "the change needs a restart" : r == DISP_CHANGE_NOTUPDATED ?
                    "set, but the registry was not written" : "failed");
                if (r != DISP_CHANGE_NOTUPDATED) rc = 1;
            }
            show_mode("now");
        }
        if (!set && !rescan) {
            CloseHandle(h);
            ExitProcess(rc);
        }
    }
    if (!set && !escape) {
        if (!rescan && !ports) {
            show("settings", &cur);
            show_fan(h);
        }
        ExitProcess(0);
    }
    got = cur;
    if (set) {
    show("was", &cur);
    ZeroMemory(&got, sizeof got);
    if (!DeviceIoControl(h, NV50_IOCTL_SETTINGS_SET, &want, sizeof want, &got, sizeof got, &n, NULL) || n != sizeof got) {
        say("SETTINGS_SET failed (error %lu, %lu bytes)", GetLastError(), n);
        ExitProcess(1);
    }
    show("now", &got);
    if (got.fps_max != want.fps_max || got.fan_fixed != want.fan_fixed ||
        got.scale1 != want.scale1 || got.vsync != want.vsync || got.fan_mode != want.fan_mode || got.primary != want.primary)
        say("the VxD clamped what was asked (fps %lu, fan fixed %lu %%) to the range it takes", (DWORD)want.fps_max,
            (DWORD)want.fan_fixed);
    if (got.gen == cur.gen) say("nothing changed");
    if (got.fan_mode != cur.fan_mode || got.fan_fixed != cur.fan_fixed || want.fan_fixed != got.fan_fixed) {
        if (want.fan_fixed != got.fan_fixed)
            say("fan: a fixed %lu %% is outside what the card takes: %lu %%", (DWORD)want.fan_fixed, (DWORD)got.fan_fixed);
        show_fan(h);
    }
    }
    if (escape || got.scale1 != cur.scale1 || got.scale2 != cur.scale2 || got.scale3 != cur.scale3 || got.primary != cur.primary ||
        got.secondary != cur.secondary) {
        /* nv50.drv takes the display policy from the VxD; the escape makes
         * it look now (a mode set again when it differs from the mode up) */
        HDC dc = GetDC(NULL);
        DWORD q = NV50_ESC_SETTINGS;        /* QUERYESCSUPPORT: a 32-bit int from Win32 (GDI passes it on) */
        int r = dc ? ExtEscape(dc, QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL) : 0;
        if (r <= 0) {
            say("nv50.drv does not take NV50_ESC_SETTINGS (QUERYESCSUPPORT %d): the display settings apply at the next "
                "mode set", r);
        } else {
            r = ExtEscape(dc, NV50_ESC_SETTINGS, 0, NULL, 0, NULL);
            if (r <= 0) {
                say("nv50.drv: NV50_ESC_SETTINGS %d: the display could not take them; nv50.drv stored the previous "
                    "display settings again%s (debugcon.log has why)", r,
                    r == -2 ? " and the desktop is on the VBE path until Windows restarts" : "");
                rc = 1;
            } else {
                r -= 1;
                say("nv50.drv: %s", (r & NV50_ESCS_RESET) ? "the mode was set again with them" :
                    (r & NV50_ESCS_NEXTBOOT) ? "that primary screen cannot take the desktop mode: stored, it applies at "
                    "the next start (in 640x480 at 60 Hz if it must)" :
                    (r & NV50_ESCS_NOTNATIVE) ? "the VBE path: the display settings do not apply" : "nothing to set again");
            }
        }
        if (dc) ReleaseDC(NULL, dc);
    }
    CloseHandle(h);
    ExitProcess(rc);
}
