/* SPDX-License-Identifier: MIT */
/*
 * registry.c - the driver's settings in the registry
 * (docs/history/plans/drivertab-plan.md T2): HKLM\Software\nvlegacy\nv50, one
 * DWORD value per stored field of struct nv50_settings, named like the field
 * (core/settings.h NV50_SETTINGS_KEY, nv50_settings_reg_*).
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
