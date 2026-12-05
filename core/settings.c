/* SPDX-License-Identifier: MIT */
/*
 * settings.c - the driver's user settings: defaults, clamps, the store
 * SETTINGS_SET does, their registry form (T2), the one copy of the
 * former key's values (nv50_settings_migrate), and the flip rules
 * nv50hal.dll applies (docs/history/plans/drivertab-plan.md T0, T2 and T3;
 * settings.h says who uses what).
 */
#include "settings.h"

void nv50_settings_defaults(struct nv50_settings *s)
{
    u32 i;
    s->gen = 0;
    s->scale1 = NV50_SCALE_CENTRE;
    s->vsync = NV50_VSYNC_APP;
    s->fps_div = 1;
    s->fan_mode = NV50_FAN_AUTO;
    s->fan_fixed = NV50_FAN_FIXED_DEFAULT;
    s->primary = 1;
    for (i = 0; i < 3; i++) s->gamma[i] = 0;
    s->flags = 0;
    s->secondary = NV50_SECONDARY_OFF;
    s->scale2 = NV50_SCALE_CENTRE;
    s->aniso = NV50_ANISO_APP;
    s->fsaa = NV50_FSAA_APP;
    s->fps_max = 0;
}

/* 0, or the power of two at or below a inside 2..max */
static u32 pow2_level(u32 a, u32 max)
{
    u32 l = 2;
    if (a < 2) return 0;
    while (l < max && l * 2 <= a) l *= 2;
    return l;
}

static u32 aniso_level(u32 a) { return pow2_level(a, NV50_ANISO_MAX); }
static u32 fsaa_level(u32 a) { return pow2_level(a, NV50_FSAA_MAX); }

/* 0, or a inside LO..HI, down to the step */
static u32 fps_level(u32 a)
{
    if (!a) return 0;
    if (a < NV50_FPS_MAX_LO) return NV50_FPS_MAX_LO;
    if (a > NV50_FPS_MAX_HI) return NV50_FPS_MAX_HI;
    return a / NV50_FPS_MAX_STEP * NV50_FPS_MAX_STEP;
}

u32 nv50_settings_clamp(struct nv50_settings *s)
{
    u32 m = 0, i;
    if (s->scale1 > NV50_SCALE_ASPECT || s->scale1 == NV50_SCALE_NONE) { s->scale1 = NV50_SCALE_CENTRE; m |= NV50_SETTING_SCALE1; }
    if (s->scale2 > NV50_SCALE_ASPECT || s->scale2 == NV50_SCALE_NONE) { s->scale2 = NV50_SCALE_CENTRE; m |= NV50_SETTING_SCALE2; }
    if (s->vsync > NV50_VSYNC_OFF) { s->vsync = NV50_VSYNC_APP; m |= NV50_SETTING_VSYNC; }
    if (s->fps_div != 1) { s->fps_div = 1; m |= NV50_SETTING_FPS_DIV; }     /* retired: fps_max is the limit */
    if (fps_level(s->fps_max) != s->fps_max) { s->fps_max = fps_level(s->fps_max); m |= NV50_SETTING_FPS_MAX; }
    if (s->fan_mode > NV50_FAN_VBIOS) { s->fan_mode = NV50_FAN_AUTO; m |= NV50_SETTING_FAN_MODE; }
    if (s->fan_fixed > 100) { s->fan_fixed = 100; m |= NV50_SETTING_FAN_FIXED; }
    if (s->primary != 1 && s->primary != 2) { s->primary = 1; m |= NV50_SETTING_PRIMARY; }
    if (s->secondary > NV50_SECONDARY_ON) { s->secondary = NV50_SECONDARY_OFF; m |= NV50_SETTING_SECONDARY; }
    if (aniso_level(s->aniso) != s->aniso) { s->aniso = aniso_level(s->aniso); m |= NV50_SETTING_ANISO; }
    if (fsaa_level(s->fsaa) != s->fsaa) { s->fsaa = fsaa_level(s->fsaa); m |= NV50_SETTING_FSAA; }
    for (i = 0; i < 3; i++)
        if (s->gamma[i]) { s->gamma[i] = 0; m |= NV50_SETTING_RESERVED; }
    if (s->flags & ~NV50_FLAGS_KNOWN) { s->flags &= NV50_FLAGS_KNOWN; m |= NV50_SETTING_FLAGS; }
    return m;
}

/* Clamps in *cur, not in a local: nv50.drv (16-bit, SS != DS) cannot pass
 * the address of a local as a near pointer (docs/toolchain.md). */
u32 nv50_settings_store(struct nv50_settings *cur, const struct nv50_settings *in, u32 *clamped)
{
    struct nv50_settings old = *cur;
    u32 c, m = 0;
    *cur = *in;
    c = nv50_settings_clamp(cur);
    if (clamped) *clamped = c;
    if (cur->scale1 != old.scale1) m |= NV50_SETTING_SCALE1;
    if (cur->vsync != old.vsync) m |= NV50_SETTING_VSYNC;
    if (cur->fps_div != old.fps_div) m |= NV50_SETTING_FPS_DIV;
    if (cur->fan_mode != old.fan_mode) m |= NV50_SETTING_FAN_MODE;
    if (cur->fan_fixed != old.fan_fixed) m |= NV50_SETTING_FAN_FIXED;
    if (cur->primary != old.primary) m |= NV50_SETTING_PRIMARY;
    if (cur->secondary != old.secondary) m |= NV50_SETTING_SECONDARY;
    if (cur->scale2 != old.scale2) m |= NV50_SETTING_SCALE2;
    if (cur->aniso != old.aniso) m |= NV50_SETTING_ANISO;
    if (cur->fsaa != old.fsaa) m |= NV50_SETTING_FSAA;
    if (cur->fps_max != old.fps_max) m |= NV50_SETTING_FPS_MAX;
    if (cur->flags != old.flags) m |= NV50_SETTING_FLAGS;
    /* the reserved fields are 0 on both sides after a clamp */
    cur->gen = old.gen;
    if (m) {
        cur->gen++;
        if (cur->gen == 0) cur->gen = 1;
    }
    return m;
}

/* in the order the VxD logs them */
static const char *const reg_names[NV50_SETTINGS_NREG] = {
    "scale1", "vsync", "fps_div", "fan_mode", "fan_fixed", "primary", "secondary", "scale2", "aniso", "fsaa", "fps_max",
    "flags"
};
static const u32 reg_bits[NV50_SETTINGS_NREG] = {
    NV50_SETTING_SCALE1, NV50_SETTING_VSYNC, NV50_SETTING_FPS_DIV, NV50_SETTING_FAN_MODE, NV50_SETTING_FAN_FIXED,
    NV50_SETTING_PRIMARY, NV50_SETTING_SECONDARY, NV50_SETTING_SCALE2, NV50_SETTING_ANISO, NV50_SETTING_FSAA,
    NV50_SETTING_FPS_MAX, NV50_SETTING_FLAGS
};

const char *nv50_settings_reg_name(u32 i, u32 *bit)
{
    if (i >= NV50_SETTINGS_NREG) return NULL;
    if (bit) *bit = reg_bits[i];
    return reg_names[i];
}

u32 *nv50_settings_reg_field(struct nv50_settings *s, u32 i)
{
    switch (i) {
    case 0: return &s->scale1;
    case 1: return &s->vsync;
    case 2: return &s->fps_div;
    case 3: return &s->fan_mode;
    case 4: return &s->fan_fixed;
    case 5: return &s->primary;
    case 6: return &s->secondary;
    case 7: return &s->scale2;
    case 8: return &s->aniso;
    case 9: return &s->fsaa;
    case 10: return &s->fps_max;
    case 11: return &s->flags;
    default: return NULL;
    }
}

int nv50_settings_reg_parse(u32 type, const u8 *data, u32 len, u32 *v)
{
    u32 n = 0, i = 0, digits = 0;
    if (type == NV50_REG_DWORD || type == NV50_REG_BINARY) {
        if (len != 4) return 0;
        *v = (u32)data[0] | (u32)data[1] << 8 | (u32)data[2] << 16 | (u32)data[3] << 24;
        return 1;
    }
    if (type != NV50_REG_SZ) return 0;
    while (i < len && (data[i] == ' ' || data[i] == '\t')) i++;
    for (; i < len && data[i] >= '0' && data[i] <= '9'; i++, digits++) {
        u32 d = (u32)(data[i] - '0');
        if (n > (0xffffffffu - d) / 10u) return 0;
        n = n * 10u + d;
    }
    if (!digits) return 0;
    *v = n;
    return 1;
}

/* RegEnumValue of value i into the caller's buffers; the name ends in a NUL */
static u32 migrate_enum(const struct nv50_reg_ops *r, u32 key, u32 i, char *name, u32 name_max, u8 *data,
                        u32 data_max, u32 *type, u32 *size)
{
    u32 n = name_max, e;
    *type = 0;
    *size = data_max;
    e = r->enum_value(r->ctx, key, i, name, &n, type, data, size);
    if (e == 0 && (n >= name_max || *size > data_max)) e = NV50_REG_ERROR_MORE_DATA;
    if (e == 0) name[n] = 0;
    return e;
}

void nv50_settings_migrate(const struct nv50_reg_ops *r, char *name, u32 name_max, u8 *data, u32 data_max,
                           struct nv50_migrate_result *out)
{
    u32 nkey = 0, okey = 0, e, i, type, size;
    out->outcome = NV50_MIGRATE_NO_OLD;
    out->copied = out->failed = out->error = 0;
    if (r->open_key(r->ctx, NV50_SETTINGS_KEY, &nkey) == 0) {
        /* any answer but "no value" (a value, a long one, an error) keeps the key as it is */
        e = migrate_enum(r, nkey, 0, name, name_max, data, data_max, &type, &size);
        r->close_key(r->ctx, nkey);
        if (e != NV50_REG_ERROR_NO_MORE_ITEMS) {
            out->outcome = NV50_MIGRATE_IN_USE;
            return;
        }
    }
    if (r->open_key(r->ctx, NV50_SETTINGS_KEY_OLD, &okey) != 0) return;
    if (migrate_enum(r, okey, 0, name, name_max, data, data_max, &type, &size) == NV50_REG_ERROR_NO_MORE_ITEMS) {
        r->close_key(r->ctx, okey);
        out->outcome = NV50_MIGRATE_OLD_EMPTY;
        return;
    }
    e = r->create_key(r->ctx, NV50_SETTINGS_KEY, &nkey);
    if (e != 0) {
        r->close_key(r->ctx, okey);
        out->outcome = NV50_MIGRATE_FAILED;
        out->error = e;
        return;
    }
    out->outcome = NV50_MIGRATE_DONE;
    for (i = 0; i < NV50_MIGRATE_MAX; i++) {
        e = migrate_enum(r, okey, i, name, name_max, data, data_max, &type, &size);
        if (e == NV50_REG_ERROR_NO_MORE_ITEMS) break;
        if (e == 0) e = r->set_value(r->ctx, nkey, name, type, data, size);
        else if (e != NV50_REG_ERROR_MORE_DATA) i = NV50_MIGRATE_MAX;  /* the old key does not read: stop */
        if (e == 0) {
            out->copied++;
        } else {
            out->failed++;
            if (!out->error) out->error = e;
        }
    }
    e = r->flush_key(r->ctx, nkey);
    if (e != 0 && !out->error) out->error = e;
    r->close_key(r->ctx, nkey);
    r->close_key(r->ctx, okey);
}

void nv50_flip_rule(const struct nv50_settings *s, u32 app_novsync, u32 app_interval, u32 frame_us,
                    struct nv50_flip_rule *r)
{
    u32 n = 1, lim = fps_level(s->fps_max);
    switch (s->vsync) {
    case NV50_VSYNC_ON:
        r->nowait = 0;
        break;
    case NV50_VSYNC_OFF:
        r->nowait = 1;
        break;
    default:                            /* APP, and anything a clamp would make APP */
        r->nowait = app_novsync ? 1u : 0u;
        if (!app_novsync && app_interval > 1) n = app_interval < NV50_FPS_DIV_MAX ? app_interval : NV50_FPS_DIV_MAX;
        break;
    }
    r->takes = n;
    r->min_us = 0;
    if (lim) {
        u32 iv = 1000000u / lim, k = 0, d;
        if (!r->nowait && frame_us) {
            /* flips wait for the display: a whole number of refreshes,
             * within 1 %, is counted on the display (no jitter) */
            k = (iv + frame_us / 2) / frame_us;
            d = k * frame_us > iv ? k * frame_us - iv : iv - k * frame_us;
            if (k < 2 || k > NV50_FLIP_TAKES_MAX || d * 100u > iv) k = 0;
        }
        if (k) {
            if (k > r->takes) r->takes = k;
        } else {
            r->min_us = iv;
        }
    }
    r->latest = r->nowait && r->takes == 1 ? 1u : 0u;
}

u32 nv50_flip_takes_line(u32 wline, u32 take, u32 wraps, u32 line)
{
    u32 at = line >= take ? 1u : 0u;    /* the counter is at or past the take point in this frame */
    if (wline < take) return wraps + at;        /* the first take is in the frame of the write */
    return wraps ? wraps - 1 + at : 0;          /* written at or after it: the first take is in the next */
}

u32 nv50_flip_takes_time(u32 us, u32 lines, u32 total, u32 frame_us)
{
    u32 first;
    if (!frame_us || !total) return us / 50000u;
    first = lines * (frame_us / total) + lines * (frame_us % total) / total + frame_us;
    return us < first ? 0 : 1 + (us - first) / frame_us;
}

u32 nv50_flip_lead(u32 *hist, u32 n, u32 *pos, u32 seq)
{
    u32 oldest;
    if (!n) return seq;
    if (*pos >= n) *pos = 0;
    oldest = hist[*pos];                /* a ring, not a shift: a shift loop becomes a memmove call,
                                         * which the CRT-less tools (nvset) do not link */
    hist[*pos] = seq;
    *pos = *pos + 1 == n ? 0 : *pos + 1;
    return oldest;
}
