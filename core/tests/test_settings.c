/* SPDX-License-Identifier: MIT */
/* test_settings.c - the settings model (core/settings.c): defaults, clamps,
 * the store SETTINGS_SET does, the registry form (names, fields, parsing
 * the value data), the flip rule per vsync / fps setting and application
 * flags, and the take-point counting nv50hal.dll's Flip uses; plus the
 * API 8/9 layouts (API 9: the display policy's primary, secondary and
 * per-port scaling in output's and two reserved slots; aniso, fsaa and
 * fps_max in the reserved slots since, flags a bit set of switches since
 * 2026-12-01). No hardware, no fake card. */
#include "testcore.h"
#include "settings.h"

static void test_abi(void)
{
    CHECK_EQ(NV50CORE_API_VERSION, 10);
    CHECK_EQ(NV50_IOCTL_SETTINGS_GET, 0x50);
    CHECK_EQ(NV50_IOCTL_SETTINGS_SET, 0x51);
    CHECK_EQ(NV50_IOCTL_THERM_GET, 0x52);
    CHECK_EQ(NV50_IOCTL_THERM_SET, 0x53);
    CHECK_EQ(sizeof(struct nv50_settings), 68);                 /* API 10: scale3 appended, the rest as API 9 had it */
    CHECK_EQ(offsetof(struct nv50_settings, scale3), 64);
    CHECK_EQ(offsetof(struct nv50_settings, gen), 0);
    CHECK_EQ(offsetof(struct nv50_settings, scale1), 4);         /* API 8's scale */
    CHECK_EQ(offsetof(struct nv50_settings, vsync), 8);
    CHECK_EQ(offsetof(struct nv50_settings, fps_div), 12);
    CHECK_EQ(offsetof(struct nv50_settings, fan_mode), 16);
    CHECK_EQ(offsetof(struct nv50_settings, fan_fixed), 20);
    CHECK_EQ(offsetof(struct nv50_settings, primary), 24);       /* API 8's output */
    CHECK_EQ(offsetof(struct nv50_settings, gamma), 28);
    CHECK_EQ(offsetof(struct nv50_settings, flags), 40);
    CHECK_EQ(offsetof(struct nv50_settings, secondary), 44);     /* API 8's reserved[0] */
    CHECK_EQ(offsetof(struct nv50_settings, scale2), 48);
    CHECK_EQ(offsetof(struct nv50_settings, aniso), 52);         /* T9: API 9's reserved[0] */
    CHECK_EQ(offsetof(struct nv50_settings, fsaa), 56);          /* T10: the next reserved slot */
    CHECK_EQ(offsetof(struct nv50_settings, fps_max), 60);       /* T3 2026-11-10: the last reserved slot */
    CHECK_EQ(NV50_FPS_MAX_LO, 15);
    CHECK_EQ(NV50_FPS_MAX_HI, 200);
    CHECK_EQ(NV50_FPS_MAX_STEP, 5);
    CHECK_EQ(sizeof(struct nv50_therm_info_out), 64);
    CHECK_EQ(offsetof(struct nv50_therm_info_out, t_hi), 40);
    CHECK_EQ(sizeof(struct nv50_therm_set_in), 16);
    CHECK_EQ(NV50_MODE_SETF_VIEW_ONLY, 1);
}

static void test_defaults(void)
{
    struct nv50_settings s;
    u32 i;
    memset(&s, 0xa5, sizeof s);
    nv50_settings_defaults(&s);
    CHECK_EQ(s.gen, 0);
    CHECK_EQ(s.scale1, NV50_SCALE_CENTRE);              /* the policy: centred is the default */
    CHECK_EQ(s.vsync, NV50_VSYNC_APP);
    CHECK_EQ(s.fps_div, 1);
    CHECK_EQ(s.fan_mode, NV50_FAN_AUTO);
    CHECK_EQ(s.fan_fixed, 50);
    CHECK_EQ(s.primary, 1);
    CHECK_EQ(s.secondary, NV50_SECONDARY_OFF);
    CHECK_EQ(s.scale2, NV50_SCALE_CENTRE);
    CHECK_EQ(s.aniso, NV50_ANISO_APP);
    CHECK_EQ(s.fsaa, NV50_FSAA_APP);
    CHECK_EQ(s.fps_max, 0);
    CHECK_EQ(s.scale3, NV50_SCALE_CENTRE);
    for (i = 0; i < 3; i++) CHECK_EQ(s.gamma[i], 0);
    CHECK_EQ(s.flags, 0);
    CHECK_EQ(nv50_settings_clamp(&s), 0);       /* the defaults are in range */
}

static void test_clamp(void)
{
    struct nv50_settings s, d;
    u32 m;
    nv50_settings_defaults(&d);
    /* every valid value passes unchanged */
    s = d;
    s.scale1 = NV50_SCALE_ASPECT; s.vsync = NV50_VSYNC_OFF; s.fps_max = 200; s.fan_mode = NV50_FAN_VBIOS;
    s.fan_fixed = 0; s.primary = 2; s.secondary = NV50_SECONDARY_ON; s.scale2 = NV50_SCALE_FULL; s.gen = 77;
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.scale1, NV50_SCALE_ASPECT);
    CHECK_EQ(s.vsync, NV50_VSYNC_OFF);
    CHECK_EQ(s.fps_max, 200);
    CHECK_EQ(s.fan_mode, NV50_FAN_VBIOS);
    CHECK_EQ(s.fan_fixed, 0);
    CHECK_EQ(s.primary, 2);
    CHECK_EQ(s.secondary, NV50_SECONDARY_ON);
    CHECK_EQ(s.scale2, NV50_SCALE_FULL);
    CHECK_EQ(s.gen, 77);                        /* gen is not the clamp's business */
    s.fan_fixed = 100; s.primary = 1; s.vsync = NV50_VSYNC_ON; s.scale1 = NV50_SCALE_CENTRE;
    s.scale3 = NV50_SCALE_ASPECT;
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.scale3, NV50_SCALE_ASPECT);
    s.primary = 3;                              /* API 10: port 3 */
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.primary, 3);
    /* out of range: the nearest end for numbers, the default for choices */
    s = d;
    s.scale1 = 4; s.vsync = 3; s.fps_div = 0; s.fan_mode = 3; s.fan_fixed = 101; s.primary = 4; s.secondary = 2;
    s.scale2 = 0xffffffffu; s.scale3 = 4;
    m = nv50_settings_clamp(&s);
    CHECK_EQ(m, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
                    NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                    NV50_SETTING_SCALE3);
    CHECK_EQ(s.scale3, NV50_SCALE_CENTRE);
    CHECK_EQ(s.scale1, NV50_SCALE_CENTRE);
    CHECK_EQ(s.vsync, NV50_VSYNC_APP);
    CHECK_EQ(s.fps_div, 1);
    CHECK_EQ(s.fan_mode, NV50_FAN_AUTO);
    CHECK_EQ(s.fan_fixed, 100);
    CHECK_EQ(s.primary, 1);
    CHECK_EQ(s.secondary, NV50_SECONDARY_OFF);
    CHECK_EQ(s.scale2, NV50_SCALE_CENTRE);
    /* "none" (API 8's default name for the 1:1 picture) is stored as centred */
    s.scale1 = NV50_SCALE_NONE; s.primary = 0;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_SCALE1 | NV50_SETTING_PRIMARY);
    CHECK_EQ(s.scale1, NV50_SCALE_CENTRE);
    CHECK_EQ(s.primary, 1);
    /* the retired divider: always 1 */
    s.fps_div = 2;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV);
    CHECK_EQ(s.fps_div, 1);
    s.fps_div = 0xffffffffu; s.secondary = 0x80000001u; s.vsync = 0xffffffffu;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV | NV50_SETTING_SECONDARY | NV50_SETTING_VSYNC);
    CHECK_EQ(s.fps_div, 1);
    CHECK_EQ(s.secondary, NV50_SECONDARY_OFF);
    CHECK_EQ(s.vsync, NV50_VSYNC_APP);
    /* the reserved fields go to 0 */
    s = d;
    s.gamma[1] = 140;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_RESERVED);
    CHECK_EQ(s.gamma[1], 0);
    /* flags (docs/history/plans/transparency-aa-plan.md TD9): the known switches
     * stay, the others are cleared */
    CHECK_EQ(NV50_FLAG_TAA, 1);
    CHECK_EQ(NV50_FLAGS_KNOWN, NV50_FLAG_TAA);
    CHECK_EQ(NV50_SETTING_FLAGS, 1u << 12);
    s = d;
    s.flags = NV50_FLAG_TAA;
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.flags, NV50_FLAG_TAA);
    s.flags = 0xfffffffeu;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FLAGS);
    CHECK_EQ(s.flags, 0);
    s.flags = 0x80000001u;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FLAGS);
    CHECK_EQ(s.flags, NV50_FLAG_TAA);
    s.flags = 2; s.gamma[0] = 1;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FLAGS | NV50_SETTING_RESERVED);
    CHECK_EQ(s.flags, 0);
    /* the frame limit (T3, 2026-11-10): 0 (none) or 15..200 fps in steps
     * of 5; below 15 to 15, above 200 to 200, else down to the step */
    {
        static const u32 in[] = { 0, 1, 14, 15, 16, 19, 20, 33, 60, 119, 120, 199, 200, 201, 1000, 0xffffffffu };
        static const u32 out[] = { 0, 15, 15, 15, 15, 15, 20, 30, 60, 115, 120, 195, 200, 200, 200, 200 };
        u32 i;
        for (i = 0; i < sizeof in / sizeof in[0]; i++) {
            s = d;
            s.fps_max = in[i];
            CHECK_EQ(nv50_settings_clamp(&s), in[i] == out[i] ? 0 : NV50_SETTING_FPS_MAX);
            CHECK_EQ(s.fps_max, out[i]);
        }
        /* every value the tab offers passes */
        for (i = NV50_FPS_MAX_LO; i <= NV50_FPS_MAX_HI; i += NV50_FPS_MAX_STEP) {
            s = d;
            s.fps_max = i;
            CHECK_EQ(nv50_settings_clamp(&s), 0);
        }
    }
    /* anisotropy: 0 (the application's), 2, 4, 8, 16; anything else to the
     * level at or below it */
    {
        static const u32 in[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 32, 0xffffffffu };
        static const u32 out[] = { 0, 0, 2, 2, 4, 4, 4, 8, 8, 8, 16, 16, 16, 16 };
        u32 i;
        for (i = 0; i < sizeof in / sizeof in[0]; i++) {
            s = d;
            s.aniso = in[i];
            CHECK_EQ(nv50_settings_clamp(&s), in[i] == out[i] ? 0 : NV50_SETTING_ANISO);
            CHECK_EQ(s.aniso, out[i]);
        }
    }
    /* FSAA (T10): 0 (the application's), 2, 4, 8; anything else to the
     * level at or below it, 8 at most */
    {
        static const u32 in[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 16, 99, 0xffffffffu };
        static const u32 out[] = { 0, 0, 2, 2, 4, 4, 4, 8, 8, 8, 8, 8 };
        u32 i;
        for (i = 0; i < sizeof in / sizeof in[0]; i++) {
            s = d;
            s.fsaa = in[i];
            CHECK_EQ(nv50_settings_clamp(&s), in[i] == out[i] ? 0 : NV50_SETTING_FSAA);
            CHECK_EQ(s.fsaa, out[i]);
        }
    }
}

static void test_store(void)
{
    struct nv50_settings cur, in;
    u32 m, c;
    nv50_settings_defaults(&cur);
    /* the same values: nothing changes, gen stays; the input's gen is ignored */
    in = cur;
    in.gen = 1234;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, 0);
    CHECK_EQ(cur.gen, 0);
    /* one value: gen + 1 */
    in.vsync = NV50_VSYNC_OFF;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_VSYNC);
    CHECK_EQ(cur.gen, 1);
    CHECK_EQ(cur.vsync, NV50_VSYNC_OFF);
    /* again the same: no bump */
    CHECK_EQ(nv50_settings_store(&cur, &in, NULL), 0);
    CHECK_EQ(cur.gen, 1);
    /* out of range: clamped, reported, stored clamped */
    in.fps_max = 999; in.fan_fixed = 400; in.flags = 3; in.gamma[2] = 9;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_FPS_MAX | NV50_SETTING_FAN_FIXED | NV50_SETTING_FLAGS);
    CHECK_EQ(c, NV50_SETTING_FPS_MAX | NV50_SETTING_FAN_FIXED | NV50_SETTING_FLAGS | NV50_SETTING_RESERVED);
    CHECK_EQ(cur.fps_max, 200);
    CHECK_EQ(cur.fan_fixed, 100);
    CHECK_EQ(cur.flags, NV50_FLAG_TAA);
    CHECK_EQ(cur.gamma[2], 0);
    CHECK_EQ(cur.gen, 2);
    /* a value clamped to what is stored already changes nothing */
    in.fps_max = 200; in.fan_fixed = 100; in.flags = NV50_FLAG_TAA; in.gamma[2] = 0;
    in.primary = 7;                     /* unknown port -> 1, which it is */
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, NV50_SETTING_PRIMARY);
    CHECK_EQ(cur.gen, 2);
    /* every field */
    in.scale1 = NV50_SCALE_FULL; in.vsync = NV50_VSYNC_ON; in.fps_max = 30; in.fan_mode = NV50_FAN_FIXED;
    in.fan_fixed = 40; in.primary = 2; in.secondary = NV50_SECONDARY_ON; in.scale2 = NV50_SCALE_ASPECT; in.aniso = 8;
    in.fsaa = 4; in.scale3 = NV50_SCALE_FULL;
    m = nv50_settings_store(&cur, &in, NULL);
    CHECK_EQ(m, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_MAX | NV50_SETTING_FAN_MODE |
                    NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                    NV50_SETTING_ANISO | NV50_SETTING_FSAA | NV50_SETTING_SCALE3);
    CHECK_EQ(cur.scale3, NV50_SCALE_FULL);
    CHECK_EQ(cur.aniso, 8);
    CHECK_EQ(cur.fsaa, 4);
    CHECK_EQ(m & NV50_SETTING_DISPLAY, NV50_SETTING_DISPLAY);
    CHECK_EQ(cur.gen, 3);
    CHECK_EQ(cur.fan_fixed, 40);
    /* fsaa clamped on the way in (6 -> 4): stored as 4, which it is */
    in.fsaa = 6;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, NV50_SETTING_FSAA);
    CHECK_EQ(cur.fsaa, 4);
    CHECK_EQ(cur.gen, 3);
    /* the retired divider asked: stored 1, reported clamped, nothing changed */
    in.fsaa = 4;
    in.fps_div = 3;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, NV50_SETTING_FPS_DIV);
    CHECK_EQ(cur.fps_div, 1);
    CHECK_EQ(cur.gen, 3);
    /* the limit back to none */
    in.fps_max = 0;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_FPS_MAX);
    CHECK_EQ(cur.fps_max, 0);
    CHECK_EQ(cur.gen, 4);
    /* the switch alone: off, then on again */
    in.flags = 0;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_FLAGS);
    CHECK_EQ(c, NV50_SETTING_FPS_DIV);  /* in.fps_div is still 3 */
    CHECK_EQ(cur.flags, 0);
    CHECK_EQ(cur.gen, 5);
    in.flags = NV50_FLAG_TAA;
    CHECK_EQ(nv50_settings_store(&cur, &in, NULL), NV50_SETTING_FLAGS);
    CHECK_EQ(cur.flags, NV50_FLAG_TAA);
    CHECK_EQ(cur.gen, 6);
    /* gen wraps past 0 */
    cur.gen = 0xffffffffu;
    in.fan_fixed = 41;
    nv50_settings_store(&cur, &in, NULL);
    CHECK_EQ(cur.gen, 1);
}

/* The registry form: names, bits and fields line up, every stored field
 * once, and a load as the VxD does it (defaults, the values found, clamp). */
static void test_reg_map(void)
{
    static const char *const names[13] = { "scale1", "vsync", "fps_div", "fan_mode", "fan_fixed", "primary", "secondary",
                                           "scale2", "aniso", "fsaa", "fps_max", "flags", "scale3" };
    struct nv50_settings s, d;
    u32 i, bit, all = 0, bits[13];
    u32 *f;
    CHECK_EQ(NV50_SETTINGS_NREG, 13);
    CHECK(strcmp(NV50_SETTINGS_KEY, "Software\\W98NV50\\nv50") == 0);
    nv50_settings_defaults(&s);
    for (i = 0; i < NV50_SETTINGS_NREG; i++) {
        const char *n = nv50_settings_reg_name(i, &bit);
        CHECK(n != NULL && strcmp(n, names[i]) == 0);
        CHECK(bit && !(bit & (bit - 1)));           /* one bit each */
        CHECK(!(all & bit));
        CHECK(bit != NV50_SETTING_RESERVED);
        all |= bit;
        bits[i] = bit;
        f = nv50_settings_reg_field(&s, i);
        CHECK(f != NULL);
        /* the field sits inside the struct, past gen, not in gamma[] */
        CHECK((u8 *)f >= (u8 *)&s.scale1 && (u8 *)f <= (u8 *)&s.scale3);
        CHECK(!((u8 *)f >= (u8 *)&s.gamma[0] && (u8 *)f <= (u8 *)&s.gamma[2]));
        CHECK(nv50_settings_reg_name(i, NULL) == n);
    }
    CHECK_EQ(all, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
                      NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                      NV50_SETTING_ANISO | NV50_SETTING_FSAA | NV50_SETTING_FPS_MAX | NV50_SETTING_FLAGS |
                      NV50_SETTING_SCALE3);
    CHECK(nv50_settings_reg_name(NV50_SETTINGS_NREG, &bit) == NULL);
    CHECK(nv50_settings_reg_field(&s, NV50_SETTINGS_NREG) == NULL);
    /* each name names its field: a distinct value per field comes back by name */
    CHECK(nv50_settings_reg_field(&s, 0) == &s.scale1 && bits[0] == NV50_SETTING_SCALE1);
    CHECK(nv50_settings_reg_field(&s, 1) == &s.vsync && bits[1] == NV50_SETTING_VSYNC);
    CHECK(nv50_settings_reg_field(&s, 2) == &s.fps_div && bits[2] == NV50_SETTING_FPS_DIV);
    CHECK(nv50_settings_reg_field(&s, 3) == &s.fan_mode && bits[3] == NV50_SETTING_FAN_MODE);
    CHECK(nv50_settings_reg_field(&s, 4) == &s.fan_fixed && bits[4] == NV50_SETTING_FAN_FIXED);
    CHECK(nv50_settings_reg_field(&s, 5) == &s.primary && bits[5] == NV50_SETTING_PRIMARY);
    CHECK(nv50_settings_reg_field(&s, 6) == &s.secondary && bits[6] == NV50_SETTING_SECONDARY);
    CHECK(nv50_settings_reg_field(&s, 7) == &s.scale2 && bits[7] == NV50_SETTING_SCALE2);
    CHECK(nv50_settings_reg_field(&s, 8) == &s.aniso && bits[8] == NV50_SETTING_ANISO);
    CHECK(nv50_settings_reg_field(&s, 9) == &s.fsaa && bits[9] == NV50_SETTING_FSAA);
    CHECK(nv50_settings_reg_field(&s, 10) == &s.fps_max && bits[10] == NV50_SETTING_FPS_MAX);
    CHECK(nv50_settings_reg_field(&s, 11) == &s.flags && bits[11] == NV50_SETTING_FLAGS);
    CHECK(nv50_settings_reg_field(&s, 12) == &s.scale3 && bits[12] == NV50_SETTING_SCALE3);
    /* a load: four values found (one out of range), four absent */
    nv50_settings_defaults(&d);
    nv50_settings_defaults(&s);
    *nv50_settings_reg_field(&s, 0) = NV50_SCALE_FULL;
    *nv50_settings_reg_field(&s, 2) = 9;
    *nv50_settings_reg_field(&s, 5) = 2;
    *nv50_settings_reg_field(&s, 6) = NV50_SECONDARY_ON;
    *nv50_settings_reg_field(&s, 11) = 0x11;   /* the switch and an unknown bit */
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV | NV50_SETTING_FLAGS);
    CHECK_EQ(s.flags, NV50_FLAG_TAA);
    CHECK_EQ(s.scale1, NV50_SCALE_FULL);
    CHECK_EQ(s.fps_div, 1);
    CHECK_EQ(s.primary, 2);
    CHECK_EQ(s.secondary, NV50_SECONDARY_ON);
    CHECK_EQ(s.scale2, d.scale2);
    CHECK_EQ(s.vsync, d.vsync);
    CHECK_EQ(s.fan_mode, d.fan_mode);
    CHECK_EQ(s.fan_fixed, d.fan_fixed);
    CHECK_EQ(s.scale3, d.scale3);
    CHECK_EQ(s.gen, 0);
    /* the key a 0.13.0 driver (API 9) wrote: its twelve values, by name;
     * every one keeps its meaning, scale3 is absent and its default */
    {
        static const struct { const char *name; u32 v; } old[12] = {
            { "scale1", 2 }, { "vsync", 1 }, { "fps_div", 1 }, { "fan_mode", 1 }, { "fan_fixed", 60 }, { "primary", 2 },
            { "secondary", 1 }, { "scale2", 3 }, { "aniso", 8 }, { "fsaa", 4 }, { "fps_max", 120 }, { "flags", 1 } };
        u32 k, found = 0;
        nv50_settings_defaults(&s);
        for (i = 0; i < NV50_SETTINGS_NREG; i++)
            for (k = 0; k < 12; k++)
                if (!strcmp(nv50_settings_reg_name(i, NULL), old[k].name)) { *nv50_settings_reg_field(&s, i) = old[k].v; found++; }
        CHECK_EQ(found, 12);
        CHECK_EQ(nv50_settings_clamp(&s), 0);
        CHECK_EQ(s.primary, 2); CHECK_EQ(s.secondary, NV50_SECONDARY_ON);
        CHECK_EQ(s.scale1, NV50_SCALE_FULL); CHECK_EQ(s.scale2, NV50_SCALE_ASPECT); CHECK_EQ(s.scale3, NV50_SCALE_CENTRE);
        CHECK_EQ(s.vsync, NV50_VSYNC_ON); CHECK_EQ(s.fan_mode, NV50_FAN_FIXED); CHECK_EQ(s.fan_fixed, 60);
        CHECK_EQ(s.aniso, 8); CHECK_EQ(s.fsaa, 4); CHECK_EQ(s.fps_max, 120); CHECK_EQ(s.flags, NV50_FLAG_TAA);
    }
}


static void parse_ok(u32 type, const char *data, u32 len, u32 want, int line)
{
    u32 v = 0xa5a5a5a5u;
    if (!nv50_settings_reg_parse(type, (const u8 *)data, len, &v) || v != want) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: parse type %u len %u: %08x, expected %08x\n", __FILE__, line, type, len, v, want);
    }
}

static void parse_bad(u32 type, const char *data, u32 len, int line)
{
    u32 v = 0xa5a5a5a5u;
    if (nv50_settings_reg_parse(type, (const u8 *)data, len, &v) || v != 0xa5a5a5a5u) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: parse type %u len %u accepted (%08x)\n", __FILE__, line, type, len, v);
    }
}
#define PARSE_OK(t, d, l, w) parse_ok(t, d, l, w, __LINE__)
#define PARSE_BAD(t, d, l) parse_bad(t, d, l, __LINE__)

static void test_reg_parse(void)
{
    CHECK_EQ(NV50_REG_SZ, 1);
    CHECK_EQ(NV50_REG_BINARY, 3);
    CHECK_EQ(NV50_REG_DWORD, 4);
    /* DWORD and 4-byte BINARY, little-endian */
    PARSE_OK(NV50_REG_DWORD, "\x03\x00\x00\x00", 4, 3);
    PARSE_OK(NV50_REG_DWORD, "\x78\x56\x34\x12", 4, 0x12345678u);
    PARSE_OK(NV50_REG_DWORD, "\xff\xff\xff\xff", 4, 0xffffffffu);
    PARSE_OK(NV50_REG_BINARY, "\x02\x00\x00\x00", 4, 2);
    PARSE_BAD(NV50_REG_DWORD, "\x03\x00", 2);
    PARSE_BAD(NV50_REG_DWORD, "\x03\x00\x00\x00\x00", 5);
    PARSE_BAD(NV50_REG_BINARY, "\x03", 1);
    /* strings: what Win9x returns includes the NUL; blanks before, anything after the digits */
    PARSE_OK(NV50_REG_SZ, "3", 2, 3);
    PARSE_OK(NV50_REG_SZ, "3", 1, 3);
    PARSE_OK(NV50_REG_SZ, "  40", 5, 40);
    PARSE_OK(NV50_REG_SZ, "\t2 % of it", 11, 2);
    PARSE_OK(NV50_REG_SZ, "0", 2, 0);
    PARSE_OK(NV50_REG_SZ, "4294967295", 11, 0xffffffffu);
    PARSE_OK(NV50_REG_SZ, "123", 2, 12);            /* len bounds the read */
    PARSE_BAD(NV50_REG_SZ, "4294967296", 11);       /* more than 32 bits */
    PARSE_BAD(NV50_REG_SZ, "99999999999", 12);
    PARSE_BAD(NV50_REG_SZ, "", 1);
    PARSE_BAD(NV50_REG_SZ, "", 0);
    PARSE_BAD(NV50_REG_SZ, "  ", 3);
    PARSE_BAD(NV50_REG_SZ, "aspect", 7);
    PARSE_BAD(NV50_REG_SZ, "-1", 3);
    /* other types */
    PARSE_BAD(2, "3", 2);                           /* REG_EXPAND_SZ */
    PARSE_BAD(7, "3\0", 3);                         /* REG_MULTI_SZ */
    PARSE_BAD(0, "\x03\x00\x00\x00", 4);            /* REG_NONE */
}

/* The rule for vsync, the frame limit, the application's flags and a
 * frame time. The retired fps_div is set to 3 in every case: it must not
 * count. */
static void rule(u32 vsync, u32 fps, u32 novsync, u32 interval, u32 frame, u32 takes, u32 nowait, u32 latest,
                 u32 min_us, int line)
{
    struct nv50_settings s;
    struct nv50_flip_rule r;
    nv50_settings_defaults(&s);
    s.vsync = vsync;
    s.fps_div = 3;
    s.fps_max = fps;
    memset(&r, 0xa5, sizeof r);
    nv50_flip_rule(&s, novsync, interval, frame, &r);
    if (r.takes != takes || r.nowait != nowait || r.latest != latest || r.min_us != min_us) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: vsync %u fps %u novsync %u interval %u frame %u: takes %u nowait %u latest %u "
                        "min_us %u, expected %u %u %u %u\n", __FILE__, line, vsync, fps, novsync, interval, frame,
                r.takes, r.nowait, r.latest, r.min_us, takes, nowait, latest, min_us);
    }
}
#define RULE(v, f, nv, i, fr, t, w, l, us) rule(v, f, nv, i, fr, t, w, l, us, __LINE__)
#define F60     16683u              /* 59.94 Hz, 1080p60 native and the VBE modes */

static void test_rule(void)
{
    /* no limit. application (the default): its flags decide */
    RULE(NV50_VSYNC_APP, 0, 0, 0, F60, 1, 0, 0, 0);     /* DDFLIP_WAIT: today's flip, one a refresh */
    RULE(NV50_VSYNC_APP, 0, 0, 1, F60, 1, 0, 0, 0);
    RULE(NV50_VSYNC_APP, 0, 1, 0, F60, 1, 1, 1, 0);     /* NOVSYNC: latest wins */
    RULE(NV50_VSYNC_APP, 0, 0, 2, F60, 2, 0, 0, 0);     /* INTERVAL2..4 */
    RULE(NV50_VSYNC_APP, 0, 0, 3, F60, 3, 0, 0, 0);
    RULE(NV50_VSYNC_APP, 0, 0, 4, F60, 4, 0, 0, 0);
    RULE(NV50_VSYNC_APP, 0, 0, 7, F60, 4, 0, 0, 0);     /* 5..7 (bits 24-26) count as 4 */
    RULE(NV50_VSYNC_APP, 0, 1, 3, F60, 1, 1, 1, 0);     /* NOVSYNC wins over an interval (Wine's ddraw does the same) */
    /* force on: the flags do not count */
    RULE(NV50_VSYNC_ON, 0, 1, 0, F60, 1, 0, 0, 0);
    RULE(NV50_VSYNC_ON, 0, 0, 3, F60, 1, 0, 0, 0);
    RULE(NV50_VSYNC_ON, 0, 0, 0, F60, 1, 0, 0, 0);
    /* force off: neither */
    RULE(NV50_VSYNC_OFF, 0, 0, 0, F60, 1, 1, 1, 0);
    RULE(NV50_VSYNC_OFF, 0, 0, 4, F60, 1, 1, 1, 0);
    RULE(NV50_VSYNC_OFF, 0, 1, 0, F60, 1, 1, 1, 0);
    RULE(5, 0, 1, 0, F60, 1, 1, 1, 0);                  /* unknown vsync = APP */
    RULE(NV50_VSYNC_OFF, 0, 0, 0, 0, 1, 1, 1, 0);       /* frame time unknown: the same */
}

/* The frame limit (T3, 2026-11-10) */
static void test_rule_limit(void)
{
    /* vsync off: kept by time, 1e6 / fps between two Flips let through;
     * latest wins stays (a start not taken yet is replaced) */
    RULE(NV50_VSYNC_OFF, 120, 0, 0, F60, 1, 1, 1, 8333);
    RULE(NV50_VSYNC_OFF, 180, 0, 0, F60, 1, 1, 1, 5555);
    RULE(NV50_VSYNC_OFF, 200, 0, 0, F60, 1, 1, 1, 5000);
    RULE(NV50_VSYNC_OFF, 60, 0, 0, F60, 1, 1, 1, 16666);
    RULE(NV50_VSYNC_OFF, 30, 0, 0, F60, 1, 1, 1, 33333);    /* below the refresh too: no wait, by time */
    RULE(NV50_VSYNC_OFF, 15, 0, 0, F60, 1, 1, 1, 66666);
    RULE(NV50_VSYNC_OFF, 120, 1, 4, F60, 1, 1, 1, 8333);    /* the flags do not count under off */
    RULE(NV50_VSYNC_OFF, 120, 0, 0, 0, 1, 1, 1, 8333);      /* the refresh unknown: by time all the same */
    /* the application's NOVSYNC (IMMEDIATE) under APP: the same */
    RULE(NV50_VSYNC_APP, 120, 1, 0, F60, 1, 1, 1, 8333);
    RULE(NV50_VSYNC_APP, 30, 1, 2, F60, 1, 1, 1, 33333);
    /* flips wait for the display, the limit a whole number of refreshes
     * (within 1 %): counted on the display, no timer */
    RULE(NV50_VSYNC_ON, 30, 0, 0, F60, 2, 0, 0, 0);         /* 59.94 Hz: every 2nd (33366 against 33333 us) */
    RULE(NV50_VSYNC_ON, 20, 0, 0, F60, 3, 0, 0, 0);
    RULE(NV50_VSYNC_ON, 15, 0, 0, F60, 4, 0, 0, 0);
    RULE(NV50_VSYNC_ON, 30, 0, 0, 16667, 2, 0, 0, 0);       /* 60.00 Hz */
    RULE(NV50_VSYNC_ON, 25, 0, 0, 13333, 3, 0, 0, 0);       /* 75 Hz */
    RULE(NV50_VSYNC_ON, 35, 0, 0, 14286, 2, 0, 0, 0);       /* 70 Hz (VGA text timing) */
    RULE(NV50_VSYNC_ON, 15, 0, 0, 8333, 8, 0, 0, 0);        /* 120 Hz: 8, the most counted */
    RULE(NV50_VSYNC_APP, 30, 0, 0, F60, 2, 0, 0, 0);        /* the application waits */
    RULE(NV50_VSYNC_APP, 30, 0, 3, F60, 3, 0, 0, 0);        /* INTERVAL3 is the larger */
    RULE(NV50_VSYNC_APP, 20, 0, 2, F60, 3, 0, 0, 0);        /* the limit's 3 the larger */
    RULE(NV50_VSYNC_ON, 30, 1, 0, F60, 2, 0, 0, 0);         /* on: NOVSYNC ignored */
    /* a wait, the limit not a whole number of refreshes: by time on top */
    RULE(NV50_VSYNC_ON, 45, 0, 0, F60, 1, 0, 0, 22222);
    RULE(NV50_VSYNC_ON, 40, 0, 0, F60, 1, 0, 0, 25000);     /* 1.5 frames */
    RULE(NV50_VSYNC_ON, 30, 0, 0, 13333, 1, 0, 0, 33333);   /* 75 Hz: 2.5 frames */
    RULE(NV50_VSYNC_ON, 30, 0, 0, 16000, 1, 0, 0, 33333);   /* 62.5 Hz: 2 frames are 4 % off */
    RULE(NV50_VSYNC_ON, 15, 0, 0, 6944, 1, 0, 0, 66666);    /* 144 Hz: 9.6 frames */
    RULE(NV50_VSYNC_ON, 30, 0, 0, 0, 1, 0, 0, 33333);       /* the refresh unknown */
    RULE(NV50_VSYNC_APP, 45, 0, 2, F60, 2, 0, 0, 22222);    /* INTERVAL2 and the time */
    /* a wait and a limit at or above the refresh: the time changes nothing
     * (flips cannot outrun the refresh), the rule keeps it all the same */
    RULE(NV50_VSYNC_ON, 60, 0, 0, F60, 1, 0, 0, 16666);
    RULE(NV50_VSYNC_ON, 120, 0, 0, F60, 1, 0, 0, 8333);
    RULE(NV50_VSYNC_APP, 200, 0, 0, F60, 1, 0, 0, 5000);
    /* values a clamp would correct: what the clamp makes of them */
    RULE(NV50_VSYNC_OFF, 7, 0, 0, F60, 1, 1, 1, 66666);     /* 15 */
    RULE(NV50_VSYNC_OFF, 999, 0, 0, F60, 1, 1, 1, 5000);    /* 200 */
    RULE(NV50_VSYNC_ON, 33, 0, 0, F60, 2, 0, 0, 0);         /* 30 */
}

static void test_takes_line(void)
{
    /* 640x480 VBE: 525 lines, take at 447 (docs/history/hardware-2026-12-13.md 2026-11-02) */
    const u32 take = 447;
    /* written before the take point: taken in the same frame */
    CHECK_EQ(nv50_flip_takes_line(100, take, 0, 100), 0);
    CHECK_EQ(nv50_flip_takes_line(100, take, 0, 446), 0);
    CHECK_EQ(nv50_flip_takes_line(100, take, 0, 447), 1);
    CHECK_EQ(nv50_flip_takes_line(100, take, 0, 524), 1);
    CHECK_EQ(nv50_flip_takes_line(100, take, 1, 0), 1);
    CHECK_EQ(nv50_flip_takes_line(100, take, 1, 446), 1);
    CHECK_EQ(nv50_flip_takes_line(100, take, 1, 447), 2);
    CHECK_EQ(nv50_flip_takes_line(100, take, 2, 50), 2);
    CHECK_EQ(nv50_flip_takes_line(100, take, 2, 500), 3);
    CHECK_EQ(nv50_flip_takes_line(100, take, 3, 10), 3);
    CHECK_EQ(nv50_flip_takes_line(100, take, 3, 450), 4);
    /* written at or after it: the first take is in the next frame */
    CHECK_EQ(nv50_flip_takes_line(447, take, 0, 447), 0);
    CHECK_EQ(nv50_flip_takes_line(447, take, 0, 524), 0);
    CHECK_EQ(nv50_flip_takes_line(500, take, 1, 0), 0);
    CHECK_EQ(nv50_flip_takes_line(500, take, 1, 446), 0);
    CHECK_EQ(nv50_flip_takes_line(500, take, 1, 447), 1);
    CHECK_EQ(nv50_flip_takes_line(500, take, 2, 3), 1);
    CHECK_EQ(nv50_flip_takes_line(500, take, 2, 447), 2);
    CHECK_EQ(nv50_flip_takes_line(500, take, 4, 0), 3);
    CHECK_EQ(nv50_flip_takes_line(500, take, 4, 460), 4);
    /* the old rule (hal32/flip.c before T3), taken once, for every write
     * line and counter position over two frames: the same answer */
    {
        u32 wl, l, w, bad = 0;
        for (wl = 0; wl < 525; wl += 3)
            for (w = 0; w < 3; w++)
                for (l = 0; l < 525; l += 2) {
                    int old = wl < take ? (w || l >= take) : (w >= 2 || (w && l >= take));
                    if (w == 0 && l < wl) continue;     /* not a reachable sample */
                    if ((nv50_flip_takes_line(wl, take, w, l) >= 1) != old) bad++;
                }
        CHECK_EQ(bad, 0);
    }
}

static void test_takes_time(void)
{
    /* 1080p60 native: 1125 lines, 16683 us a frame */
    const u32 total = 1125, frame = 16683;
    u32 first = 562 * frame / total + frame;        /* 562 lines to the take point */
    CHECK_EQ(nv50_flip_takes_time(0, 562, total, frame), 0);
    CHECK_EQ(nv50_flip_takes_time(first - 1, 562, total, frame), 0);
    CHECK_EQ(nv50_flip_takes_time(first, 562, total, frame), 1);
    CHECK_EQ(nv50_flip_takes_time(first + frame - 1, 562, total, frame), 1);
    CHECK_EQ(nv50_flip_takes_time(first + frame, 562, total, frame), 2);
    CHECK_EQ(nv50_flip_takes_time(first + 3 * frame, 562, total, frame), 4);
    /* the old time limit: lines * frame / total + frame, exactly */
    CHECK_EQ(nv50_flip_takes_time(1 * frame / total + frame, 1, total, frame), 1);
    CHECK_EQ(nv50_flip_takes_time(1 * frame / total + frame - 1, 1, total, frame), 0);
    CHECK_EQ(nv50_flip_takes_time(1124u * frame / total + frame, 1124, total, frame), 1);
    CHECK_EQ(nv50_flip_takes_time(1124u * frame / total + frame - 1, 1124, total, frame), 0);
    /* unknown frame time: one per 50 ms */
    CHECK_EQ(nv50_flip_takes_time(49999, 100, 0, 0), 0);
    CHECK_EQ(nv50_flip_takes_time(50000, 100, 0, 0), 1);
    CHECK_EQ(nv50_flip_takes_time(200000, 100, 525, 0), 4);
    /* large values do not overflow: a 2 s wait at 50 Hz VBE */
    CHECK_EQ(nv50_flip_takes_time(2000000, 625, 625, 20000), 99);
}

/* the raster outside the picture: where a Blt that shows a frame goes out */
static void test_blank(void)
{
    u32 left = 0, line, bad = 0, sum = 0;
    /* native, 1024x768 scaled to 1440x1080 on 1125 lines, the picture on lines 41..1120 */
    CHECK_EQ(nv50_blank_since(41, 1125, 1121, 1121, 41, 1080, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(1120, 1125, 1121, 1121, 41, 1080, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(1121, 1125, 1121, 1121, 41, 1080, &left), 0);
    CHECK_EQ(left, 45);
    CHECK_EQ(nv50_blank_since(1124, 1125, 1121, 1121, 41, 1080, &left), 3);
    CHECK_EQ(left, 42);
    CHECK_EQ(nv50_blank_since(0, 1125, 1121, 1121, 41, 1080, &left), 4);
    CHECK_EQ(left, 41);
    CHECK_EQ(nv50_blank_since(40, 1125, 1121, 1121, 41, 1080, &left), 44);
    CHECK_EQ(left, 1);
    /* native, 768 lines centred on 1080: the bars belong to it */
    CHECK_EQ(nv50_blank_since(964, 1125, 1121, 1121, 197, 768, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(965, 1125, 1121, 1121, 197, 768, &left), 0);
    CHECK_EQ(left, 357);
    CHECK_EQ(nv50_blank_since(196, 1125, 1121, 1121, 197, 768, &left), 356);
    CHECK_EQ(left, 1);
    /* VBE 1024x768: visible on lines 35..802, the frame fetched from line 0 to 767 */
    CHECK_EQ(nv50_blank_since(0, 806, 803, 768, 35, 768, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(767, 806, 803, 768, 35, 768, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(768, 806, 803, 768, 35, 768, &left), 0);
    CHECK_EQ(left, 38);
    CHECK_EQ(nv50_blank_since(805, 806, 803, 768, 35, 768, &left), 37);
    CHECK_EQ(left, 1);
    /* a counter past its total, or a picture longer than the frame: nothing to go by */
    CHECK_EQ(nv50_blank_since(1125, 1125, 1121, 1121, 41, 1080, &left), NV50_IN_PICTURE);
    CHECK_EQ(nv50_blank_since(3, 525, 480, 480, 100, 480, &left), NV50_IN_PICTURE);
    /* every line is in the picture or in the one blank */
    for (line = 0; line < 1125; line++) {
        u32 s = nv50_blank_since(line, 1125, 1121, 1121, 41, 1080, &left);
        if (s == NV50_IN_PICTURE) continue;
        sum++;
        if (s + left != 45) bad++;
    }
    CHECK_EQ(sum, 45);
    CHECK_EQ(bad, 0);
}

/* the bounded run-ahead: Flip k waits for the fence of Flip k - n */
static void test_lead(void)
{
    u32 h[4], p = 0, i;
    for (i = 0; i < 4; i++) h[i] = 0;
    /* n = 2 (hal32/flip.c FLIP_LEAD): the first two Flips wait for nothing
     * (fence 0 = none), the third for the first's fence, and so on */
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 101), 0);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 102), 0);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 103), 101);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 104), 102);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 105), 103);
    CHECK_EQ(h[0], 105);                /* the ring: the oldest (104) is at p */
    CHECK_EQ(h[1], 104);
    CHECK_EQ(p, 1);
    /* n = 1: the previous Flip's fence (one frame ahead, the run-ahead
     * settle of 2026-11-09) */
    h[0] = 0;
    p = 0;
    CHECK_EQ(nv50_flip_lead(h, 1, &p, 7), 0);
    CHECK_EQ(nv50_flip_lead(h, 1, &p, 8), 7);
    CHECK_EQ(nv50_flip_lead(h, 1, &p, 9), 8);
    CHECK_EQ(p, 0);
    /* n = 4: the whole history is kept in order */
    for (i = 0; i < 4; i++) h[i] = 0;
    for (i = 1; i <= 4; i++) CHECK_EQ(nv50_flip_lead(h, 4, &p, 200 + i), 0);
    for (i = 5; i <= 12; i++) CHECK_EQ(nv50_flip_lead(h, 4, &p, 200 + i), 200 + i - 4);
    /* n = 0 (no bound): the fence itself, so a wait on it is a wait for
     * this Flip's own work (how Flip waited before the run-ahead) */
    CHECK_EQ(nv50_flip_lead(h, 0, &p, 55), 55);
    /* a position past the end (a smaller n than before) starts over */
    p = 7;
    for (i = 0; i < 4; i++) h[i] = 0;
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 400), 0);
    CHECK_EQ(p, 1);
    /* a chain reset (hal32/flip.c flip_new_chain zeroes both): the first
     * Flips of the next chain wait for nothing again */
    for (i = 0; i < 4; i++) h[i] = 0;
    p = 0;
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 300), 0);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 301), 0);
    CHECK_EQ(nv50_flip_lead(h, 2, &p, 302), 300);
}

int main(void)
{
    test_abi();
    test_defaults();
    test_clamp();
    test_store();
    test_reg_map();
    test_reg_parse();
    test_rule();
    test_rule_limit();
    test_takes_line();
    test_takes_time();
    test_blank();
    test_lead();
    if (fails) {
        fprintf(stderr, "test_settings: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_settings: ok\n");
    return 0;
}
