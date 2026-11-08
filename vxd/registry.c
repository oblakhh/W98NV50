/*
 * registry.c - the driver's settings in the registry (docs/drivertab-plan.md
 * T2): HKLM\Software\nvlegacy\nv50, one DWORD value per stored field of
 * struct nv50_settings, named like the field (core/settings.h
 * NV50_SETTINGS_KEY, nv50_settings_reg_*).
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
