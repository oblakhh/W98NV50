/* SPDX-License-Identifier: MIT */
/*
 * registry.c - the driver's settings in the registry
 * (docs/history/plans/drivertab-plan.md T2): HKLM\Software\w98nv50\nv50, one
 * DWORD value per stored field of struct nv50_settings, named like the field
 * (core/settings.h NV50_SETTINGS_KEY, nv50_settings_reg_*).
 *
 * vxd_settings_migrate first, at load: the one copy of the former key's
 * values (core/settings.h nv50_settings_migrate) before anything reads the
 * key.
 *
 * vxd_settings_load at load: the defaults, every value found replaces its
 * field (DWORD, or a decimal string: nv50_settings_reg_parse), then the
 * whole set is clamped; one COM1 line per value with where it came from.
 * vxd_settings_save after a SETTINGS_SET that changed something: every
 * stored field written (the key created if needed) and flushed, so a reset
 * VM still has it; one line. The VxD is the only writer: the tab and nvset
 * go through SETTINGS_SET.
 *
 * VMM's registry services (vmm9x.h) run at task time: DEVICE_INIT and the
 * W32_DEVICEIOCONTROL / PM API request that carries the SETTINGS_SET.
 */
#include "vxd.h"
#include "vxdlog.h"

#define ERROR_FILE_NOT_FOUND 2u     /* the key or the value is not there */

/* one value's data: a DWORD, or a string of up to 63 characters */
static union {
    u32 dw;
    u8 b[64];
} val;

/* ---------------------------------------------------------------- the former key
 * The driver's internal name was nvlegacy until the rename to w98nv50
 * (docs/history.md, 2026-12-05). At load, before vxd_log_init reads LogTo,
 * vxd_settings_migrate copies the values of HKLM\NV50_SETTINGS_KEY_OLD
 * into HKLM\NV50_SETTINGS_KEY when that holds none (nv50_settings_migrate:
 * the settings, the switches, the start record, with their types); the
 * old key is only read. vxd_settings_migrate_log says what happened once
 * the log has its targets: a copy is a [W] line, a failure an [E] line,
 * nothing to do no line. */
static u32 mig_open(void *ctx, const char *path, u32 *key)
{
    (void)ctx;
    return vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, path, key);
}

static u32 mig_create(void *ctx, const char *path, u32 *key)
{
    (void)ctx;
    return vmm_reg_create_key(VMM_HKEY_LOCAL_MACHINE, path, key);
}

static void mig_close(void *ctx, u32 key)
{
    (void)ctx;
    vmm_reg_close_key(key);
}

static u32 mig_enum(void *ctx, u32 key, u32 i, char *name, u32 *name_len, u32 *type, u8 *data, u32 *size)
{
    (void)ctx;
    return vmm_reg_enum_value(key, i, name, name_len, NULL, type, data, size);
}

static u32 mig_set(void *ctx, u32 key, const char *name, u32 type, const u8 *data, u32 size)
{
    (void)ctx;
    return vmm_reg_set_value_ex(key, name, 0, type, data, size);
}

static u32 mig_flush(void *ctx, u32 key)
{
    (void)ctx;
    return vmm_reg_flush_key(key);
}

static const struct nv50_reg_ops mig_ops = { NULL, mig_open, mig_create, mig_close, mig_enum, mig_set, mig_flush };
static struct nv50_migrate_result mig;
static char mig_name[256];
static u8 mig_data[1024];

void vxd_settings_migrate(void)
{
    nv50_settings_migrate(&mig_ops, mig_name, sizeof mig_name, mig_data, sizeof mig_data, &mig);
}

void vxd_settings_migrate_log(void)
{
    switch (mig.outcome) {
    case NV50_MIGRATE_DONE:
        if (mig.failed)
            os_err("settings: MIGRATION from the former name: %u value(s) of HKLM\\%s copied to HKLM\\%s, %u NOT "
                   "copied (first error %u); the old key is left as it is", mig.copied, NV50_SETTINGS_KEY_OLD,
                   NV50_SETTINGS_KEY, mig.failed, mig.error);
        else
            os_warn("settings: MIGRATED from the former name: %u value(s) of HKLM\\%s copied to HKLM\\%s%s, once; "
                    "the old key is left as it is", mig.copied, NV50_SETTINGS_KEY_OLD, NV50_SETTINGS_KEY,
                    mig.error ? " (flush failed: on disk at shutdown)" : "");
        break;
    case NV50_MIGRATE_FAILED:
        os_err("settings: MIGRATION FAILED: HKLM\\%s cannot be created (error %u); the values of HKLM\\%s are NOT "
               "copied, the defaults apply", NV50_SETTINGS_KEY, mig.error, NV50_SETTINGS_KEY_OLD);
        break;
    case NV50_MIGRATE_OLD_EMPTY:
        os_info("settings: HKLM\\%s (the former name) holds no value: nothing to copy", NV50_SETTINGS_KEY_OLD);
        break;
    default:                            /* no old key, or the new key in use: nothing to say */
        break;
    }
}

void vxd_settings_load(struct vxd_state *v)
{
    struct nv50_settings *s = &v->settings;
    u32 key = 0, e, i, bit, found = 0, junk = 0, clamped;
    u32 raw[NV50_SETTINGS_NREG], rtype[NV50_SETTINGS_NREG], rerr[NV50_SETTINGS_NREG];

    nv50_settings_defaults(s);
    e = vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &key);
    if (e) {
        os_info("settings: no HKLM\\%s (error %u): the defaults", NV50_SETTINGS_KEY, e);
        key = 0;
    }
    for (i = 0; i < NV50_SETTINGS_NREG; i++) {
        const char *name = nv50_settings_reg_name(i, &bit);
        u32 type = 0, size = sizeof val.b - 1, n = 0;
        raw[i] = rtype[i] = rerr[i] = 0;
        if (!key) continue;
        os_memset(&val, 0, sizeof val);
        e = vmm_reg_query_value_ex(key, name, NULL, &type, val.b, &size);
        if (e == ERROR_FILE_NOT_FOUND) continue;
        if (e == 0 && size <= sizeof val.b - 1 && nv50_settings_reg_parse(type, val.b, size, &n)) {
            *nv50_settings_reg_field(s, i) = n;
            raw[i] = n;
            found |= bit;
        } else {
            /* another type, a long string, ERROR_MORE_DATA, ...: the default */
            junk |= bit;
            rtype[i] = type;
            rerr[i] = e;
        }
    }
    if (key) vmm_reg_close_key(key);
    clamped = nv50_settings_clamp(s);
    for (i = 0; i < NV50_SETTINGS_NREG; i++) {
        const char *name = nv50_settings_reg_name(i, &bit);
        u32 now = *nv50_settings_reg_field(s, i);
        if (found & bit) {
            if (clamped & bit) os_warn("settings: %s %u (registry %u, out of range: clamped)", name, now, raw[i]);
            else os_info("settings: %s %u (registry)", name, now);
        } else if (junk & bit) {
            os_warn("settings: %s %u (default: the registry value is not a number, type %u, error %u)", name, now,
                    rtype[i], rerr[i]);
        } else {
            os_info("settings: %s %u (default)", name, now);
        }
    }
}

/* One number under HKLM\NV50_SETTINGS_KEY that is not a setting (LogTo,
 * vxd/log.c): a DWORD or a decimal string. 0 when found; else the
 * registry's error (ERROR_FILE_NOT_FOUND: no key or no value) or
 * ERROR_INVALID_DATA for another type. Logs nothing: log.c asks before
 * its first line. */
u32 vxd_reg_number(const char *name, u32 *out)
{
    u32 key = 0, e, type = 0, size = sizeof val.b - 1, n = 0;
    e = vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &key);
    if (e) return e;
    os_memset(&val, 0, sizeof val);
    e = vmm_reg_query_value_ex(key, name, NULL, &type, val.b, &size);
    vmm_reg_close_key(key);
    if (e) return e;
    if (size > sizeof val.b - 1 || !nv50_settings_reg_parse(type, val.b, size, &n)) return ERROR_INVALID_DATA;
    *out = n;
    return 0;
}

void vxd_settings_save(struct vxd_state *v)
{
    u32 key = 0, e, i, bad = 0, first = 0;
    e = vmm_reg_create_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &key);
    if (e) {
        os_err("settings: gen %u NOT written: HKLM\\%s cannot be created (error %u); it lasts until the reboot",
               v->settings.gen, NV50_SETTINGS_KEY, e);
        return;
    }
    for (i = 0; i < NV50_SETTINGS_NREG; i++) {
        const char *name = nv50_settings_reg_name(i, NULL);
        u32 d = *nv50_settings_reg_field(&v->settings, i);
        e = vmm_reg_set_value_ex(key, name, 0, VMM_REG_DWORD, &d, sizeof d);
        if (e && !bad++) first = e;
    }
    e = vmm_reg_flush_key(key);
    vmm_reg_close_key(key);
    if (bad) os_err("settings: gen %u: %u of %u values NOT written to HKLM\\%s (error %u)", v->settings.gen, bad,
                    NV50_SETTINGS_NREG, NV50_SETTINGS_KEY, first);
    else os_info("settings: gen %u written to HKLM\\%s (%u values%s)", v->settings.gen, NV50_SETTINGS_KEY,
                 NV50_SETTINGS_NREG, e ? ", flush failed: on disk at shutdown" : ", flushed");
}

/* ---------------------------------------------------------------- the refresh rates in MODES
 * Display Properties (desk.cpl, Settings > Advanced > Adapter) offers the
 * refresh rates a mode's key under the display class key lists in its
 * default value, "60,72,75" (Win9x DDK: a display INF writes them as
 * HKR,"MODES\bpp\w,h",,,"rates"; our INF lists the modes without rates).
 * The display policy (docs/display-policy.md "Windows' Display
 * Properties") wants only what the primary screen can take, so after
 * every MODE_LIST whose verdicts differ from the ones written last, the
 * VxD writes each native mode's rates for the primary screen (MODE_LIST's
 * refresh_mask) into its existing key; a mode the primary cannot take
 * gets "60" (ValidateMode keeps it out of the list anyway; no other
 * screen's list stays behind). Only keys that exist are
 * touched (the INF made them); the class key is the one whose DEFAULT
 * names nv50core.vxd as its minivdd. One line per write pass. */

#define CLASS_DISPLAY "System\\CurrentControlSet\\Services\\Class\\Display\\"

static u32 str_put(char *d, u32 at, u32 max, const char *s)
{
    while (*s && at + 1 < max) d[at++] = *s++;
    d[at] = 0;
    return at;
}

static u32 num_put(char *d, u32 at, u32 max, u32 v, u32 width)
{
    char t[12];
    u32 n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < sizeof t);
    while (n < width && n < sizeof t) t[n++] = '0';
    while (n && at + 1 < max) d[at++] = t[--n];
    d[at] = 0;
    return at;
}

static nv_bool ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return NV_FALSE;
    }
    return *a == *b;
}

/* "System\...\Display\NNNN" of our adapter into `path`, its length; 0 none */
static u32 class_key(char *path, u32 max)
{
    u32 i, n, key, type, size, e;
    for (i = 0; i < 16; i++) {
        n = str_put(path, 0, max, CLASS_DISPLAY);
        n = num_put(path, n, max, i, 4);
        str_put(path, n, max, "\\DEFAULT");
        if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, path, &key)) continue;
        os_memset(&val, 0, sizeof val);
        size = sizeof val.b - 1;
        type = 0;
        e = vmm_reg_query_value_ex(key, "minivdd", NULL, &type, val.b, &size);
        vmm_reg_close_key(key);
        if (e == 0 && type == NV50_REG_SZ && ieq((const char *)val.b, "nv50core.vxd")) {
            path[n] = 0;
            return n;
        }
    }
    return 0;
}

void vxd_modes_refresh(struct vxd_state *v, const struct nv50_mode_list_out *list)
{
    static char path[160];
    static char rates[48];
    u32 base, i, k, sum = 0x811c9dc5u, wrote = 0, absent = 0, bad = 0;
    if (!list->count || !(list->modes[0].flags & NV50_MODEF_NATIVE)) return;
    for (i = 0; i < list->count; i++)
        sum = (sum ^ (list->modes[i].refresh_mask | list->modes[i].refresh << 16 | (list->modes[i].flags & NV50_MODEF_FITS) << 28)) * 16777619u;
    if (v->modes_written && sum == v->modes_sum) return;
    base = class_key(path, sizeof path);
    if (!base) {
        os_warn("modes: no display class key names nv50core.vxd as its minivdd: the refresh rates are not written");
        v->modes_written = NV_TRUE;
        v->modes_sum = sum;
        return;
    }
    for (i = 0; i < list->count; i++) {
        const struct nv50_mode *m = &list->modes[i];
        u32 n = 0, key, e;
        rates[0] = 0;
        for (k = 0; k < NV50_REFRESH_N; k++) {
            if (!(m->refresh_mask & (1u << k))) continue;
            if (n) n = str_put(rates, n, sizeof rates, ",");
            n = num_put(rates, n, sizeof rates, NV50_REFRESH_RATE(k), 0);
        }
        if (!n && (m->flags & NV50_MODEF_FITS) && m->refresh) n = num_put(rates, 0, sizeof rates, m->refresh, 0);
        if (!n) n = num_put(rates, 0, sizeof rates, 60, 0);    /* not the primary's: hidden by ValidateMode; no stale list */
        k = str_put(path, base, sizeof path, "\\MODES\\");
        k = num_put(path, k, sizeof path, m->bpp, 0);
        k = str_put(path, k, sizeof path, "\\");
        k = num_put(path, k, sizeof path, m->width, 0);
        k = str_put(path, k, sizeof path, ",");
        num_put(path, k, sizeof path, m->height, 0);
        if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, path, &key)) { absent++; continue; }
        e = vmm_reg_set_value_ex(key, "", 0, NV50_REG_SZ, rates, n + 1);
        vmm_reg_close_key(key);
        if (e) bad++;
        else wrote++;
    }
    path[base] = 0;
    os_info("modes: the primary's refresh rates written to %u mode key(s) under HKLM\\%s\\MODES (%u not there, %u failed)",
            wrote, path, absent, bad);
    v->modes_written = NV_TRUE;
    v->modes_sum = sum;
}

/* ---------------------------------------------------------------- the start record
 * nv50.drv reports its start once (drv16/design.md 13): "OK WxHxB on the
 * ... path" after the first mode set that worked, "FAILED <where>: <why>"
 * for each attempt before it (a LOG_WRITE whose text begins with
 * "nv50drv: start: ", log.c). The VxD keeps it under NV50_SETTINGS_KEY, so
 * that the next boot knows how the last start went whatever runs then
 * (nvlog, the VxD itself; vxd/design.md 6):
 *   StartLast    REG_SZ  the last report, as nv50.drv wrote it
 *   StartFail    REG_SZ  the last FAILED report (a good start keeps it)
 *   StartFails   DWORD   boots in a row whose start failed; 0 after a good one
 *   StartGood    REG_SZ  "W,H,B": the desktop of the last good start
 *   StartRepair  DWORD   1: Windows' display settings were put back for
 *                        the failures in a row (vxd_start_check); 0 after a
 *                        good start
 * A failed start counts once per boot (one boot may report more than one
 * attempt). */

static u32 set_sz(u32 key, const char *name, const char *s)
{
    u32 n = 0;
    while (s[n]) n++;
    return vmm_reg_set_value_ex(key, name, 0, NV50_REG_SZ, s, n + 1);
}

static u32 set_dw(u32 key, const char *name, u32 d)
{
    return vmm_reg_set_value_ex(key, name, 0, VMM_REG_DWORD, &d, sizeof d);
}

/* one string value under an open key into str (NUL-terminated, up to 255
 * characters); NV_FALSE when absent, longer or not a string */
static char str[256];
static nv_bool get_sz(u32 key, const char *name)
{
    u32 type = 0, size = sizeof str - 1;
    os_memset(str, 0, sizeof str);
    return vmm_reg_query_value_ex(key, name, NULL, &type, str, &size) == 0 && type == NV50_REG_SZ;
}

/* "WxH" (sep 'x') or "W,H" (sep ',') and so on: count numbers at s into
 * out; NV_FALSE when they are not there */
static nv_bool parse_nums(const char *s, char sep, u32 count, u32 *out)
{
    u32 i;
    for (i = 0; i < count; i++) {
        u32 v = 0, digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 6) { v = v * 10u + (u32)(*s++ - '0'); digits++; }
        if (!digits) return NV_FALSE;
        out[i] = v;
        if (i + 1 < count && *s++ != sep) return NV_FALSE;
    }
    return NV_TRUE;
}

void vxd_start_report(struct vxd_state *v, const char *line)
{
    static char good[40];
    u32 key = 0, e, fails = 0, m[3], n;
    nv_bool ok = line[0] == 'O' && line[1] == 'K' && line[2] == ' ';
    e = vmm_reg_create_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &key);
    if (e) {
        os_err("start: nv50.drv reports \"%s\": NOT recorded, HKLM\\%s cannot be created (error %u)", line,
               NV50_SETTINGS_KEY, e);
        return;
    }
    set_sz(key, "StartLast", line);
    if (ok) {
        if (parse_nums(line + 3, 'x', 3, m)) {
            n = num_put(good, 0, sizeof good, m[0], 0);
            n = str_put(good, n, sizeof good, ",");
            n = num_put(good, n, sizeof good, m[1], 0);
            n = str_put(good, n, sizeof good, ",");
            num_put(good, n, sizeof good, m[2], 0);
            set_sz(key, "StartGood", good);
        }
        set_dw(key, "StartFails", 0);
        set_dw(key, "StartRepair", 0);
        os_info("start: nv50.drv started: %s (recorded: StartGood %s, StartFails 0)", line, good);
    } else {
        set_sz(key, "StartFail", line);
        if (vxd_reg_number("StartFails", &fails)) fails = 0;
        if (!v->start_failed) {
            v->start_failed = NV_TRUE;  /* one count per boot */
            set_dw(key, "StartFails", ++fails);
        }
        os_err("start: nv50.drv's start FAILED: %s (recorded: StartFails %u)", line, fails);
    }
    vmm_reg_flush_key(key);
    vmm_reg_close_key(key);
}

/* At load (Device_Init / Sys_Dynamic_Device_Init of the boot load): the
 * record of the last start into the log, and the repair (vxd/design.md
 * section 6, the decision of 2026-12-03 in docs/history.md). After a
 * failed start Windows goes to 16 colours for good when the user answers
 * its message with OK, OK and Yes: BitsPerPixel "4" and Resolution
 * "640,480" under Config\<current config>\Display\Settings, and then runs
 * vga.drv at every boot (docs/ddi/runtime.md 12). The VxD loads under
 * vga.drv too, as the class key's mini-VDD. When it finds those 4 bits,
 * this VxD installed as the display's mini-VDD (vxd_modes_refresh's class
 * key), a failed start recorded (StartFails) and no repair made for it
 * yet, it writes the last good start's BitsPerPixel and Resolution back
 * (StartGood) and sets StartRepair. The VxD loads (as the mini-VDD) before
 * Windows reads its display settings for the display driver, so the same
 * boot runs nv50.drv again (the reference VM, 2026-12-04).
 * When the start after a repair fails too, Windows stays on vga.drv, said
 * once here; the way back is the user's (INSTALL.md 8). A good
 * start clears StartFails and StartRepair (vxd_start_report). */
void vxd_start_check(struct vxd_state *v)
{
    static char path[96], good[40], cfg[16], res[24];
    u32 key = 0, fails = 0, repair = 0, m[3], n, e;
    (void)v;
    if (vxd_reg_number("StartFails", &fails)) fails = 0;
    if (vxd_reg_number("StartRepair", &repair)) repair = 0;
    good[0] = 0;
    if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &key) == 0) {
        if (get_sz(key, "StartLast")) os_info("start: the last start (registry): %s", str);
        else os_info("start: no start recorded in the registry");
        if (fails && get_sz(key, "StartFail")) os_info("start: the last failed start: %s", str);
        if (get_sz(key, "StartGood")) str_put(good, 0, sizeof good, str);
        vmm_reg_close_key(key);
    }
    os_info("start: StartFails %u, StartGood %s, StartRepair %u", fails, good[0] ? good : "none", repair);

    /* Windows' display settings: Config\<CurrentConfig>\Display\Settings */
    if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\IDConfigDB", &key)) return;
    e = get_sz(key, "CurrentConfig") ? 0 : 1;
    vmm_reg_close_key(key);
    if (e || !str[0]) return;
    str_put(cfg, 0, sizeof cfg, str);
    n = str_put(path, 0, sizeof path, "Config\\");
    n = str_put(path, n, sizeof path, cfg);
    str_put(path, n, sizeof path, "\\Display\\Settings");
    if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, path, &key)) return;
    if (!get_sz(key, "BitsPerPixel") || str[0] != '4' || str[1]) {
        vmm_reg_close_key(key);
        return;                         /* not 16 colours: nothing to do */
    }
    {
        static char cls[160];
        if (!class_key(cls, sizeof cls)) {
            os_info("start: Windows runs 16 colours and no display class key names nv50core.vxd: left as it is");
            vmm_reg_close_key(key);
            return;
        }
    }
    if (!fails) {
        os_info("start: Windows runs 16 colours (vga.drv) and no failed start of nv50.drv is recorded: left as it is "
                "(the user's choice)");
    } else if (repair) {
        /* Two lines: an os_log line holds at most 254 characters, and one line lost its end. */
        os_err("start: Windows runs 16 colours (vga.drv) after %u failed starts in a row, and its display settings "
               "were put back once already for them: Windows STAYS ON vga.drv", fails);
        os_err("start: the way back: Display Properties, or NV50MODE.REG and a restart (INSTALL.TXT section 8). "
               "NVLOG has the reason");
    } else if (!good[0] || !parse_nums(good, ',', 3, m) || (m[2] != 8 && m[2] != 16 && m[2] != 32)) {
        os_err("start: Windows runs 16 colours (vga.drv) after a failed start, and no good start is recorded: nothing "
               "to put back, Windows stays on vga.drv");
    } else {
        n = num_put(res, 0, sizeof res, m[0], 0);
        n = str_put(res, n, sizeof res, ",");
        num_put(res, n, sizeof res, m[1], 0);
        num_put(good, 0, sizeof good, m[2], 0);
        e = set_sz(key, "BitsPerPixel", good);
        if (!e) e = set_sz(key, "Resolution", res);
        vmm_reg_flush_key(key);
        if (e) {
            os_err("start: REPAIR FAILED: HKLM\\%s cannot be written (error %u): Windows stays on vga.drv", path, e);
        } else {
            u32 k2 = 0;
            if (vmm_reg_open_key(VMM_HKEY_LOCAL_MACHINE, NV50_SETTINGS_KEY, &k2) == 0) {
                set_dw(k2, "StartRepair", 1);
                vmm_reg_flush_key(k2);
                vmm_reg_close_key(k2);
            }
            /* Two lines: an os_log line holds at most 254 characters, and one line lost its end. */
            os_err("start: REPAIR: Windows went to 16 colours (vga.drv) after a failed start of nv50.drv (StartFails %u): "
                   "its display settings put back to %s at %s bits (HKLM\\%s), the last good start's", fails, res,
                   good, path);
            os_err("start: REPAIR: written before Windows reads them, so nv50.drv starts again. Once: if it fails again, "
                   "Windows stays on vga.drv");
        }
    }
    vmm_reg_close_key(key);
}
