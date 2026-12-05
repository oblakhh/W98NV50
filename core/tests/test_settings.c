/* SPDX-License-Identifier: MIT */
/* test_settings.c - the settings model (core/settings.c): defaults, clamps,
 * the store SETTINGS_SET does, the registry form (names, fields, parsing
 * the value data), the flip rule per vsync / fps setting and application
 * flags, and the take-point counting nv50hal.dll's Flip uses; plus the
 * API 8/9 layouts (API 9: the display policy's primary, secondary and
 * per-port scaling in output's and two reserved slots; aniso, fsaa and
 * fps_max in the reserved slots since, flags a bit set of switches since
 * 2026-12-01); the one copy of the former key's values into the new key
 * (nv50_settings_migrate) over a fake registry. No hardware, no fake card. */
#include "testcore.h"
#include "settings.h"

static void test_abi(void)
{
    CHECK_EQ(NV50CORE_API_VERSION, 9);
    CHECK_EQ(NV50_IOCTL_SETTINGS_GET, 0x50);
    CHECK_EQ(NV50_IOCTL_SETTINGS_SET, 0x51);
    CHECK_EQ(NV50_IOCTL_THERM_GET, 0x52);
    CHECK_EQ(NV50_IOCTL_THERM_SET, 0x53);
    CHECK_EQ(sizeof(struct nv50_settings), 64);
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
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    /* out of range: the nearest end for numbers, the default for choices */
    s = d;
    s.scale1 = 4; s.vsync = 3; s.fps_div = 0; s.fan_mode = 3; s.fan_fixed = 101; s.primary = 3; s.secondary = 2;
    s.scale2 = 0xffffffffu;
    m = nv50_settings_clamp(&s);
    CHECK_EQ(m, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
                    NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2);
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
    in.fsaa = 4;
    m = nv50_settings_store(&cur, &in, NULL);
    CHECK_EQ(m, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_MAX | NV50_SETTING_FAN_MODE |
                    NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                    NV50_SETTING_ANISO | NV50_SETTING_FSAA);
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
    static const char *const names[12] = { "scale1", "vsync", "fps_div", "fan_mode", "fan_fixed", "primary", "secondary",
                                           "scale2", "aniso", "fsaa", "fps_max", "flags" };
    struct nv50_settings s, d;
    u32 i, bit, all = 0, bits[12];
    u32 *f;
    CHECK_EQ(NV50_SETTINGS_NREG, 12);
    CHECK(strcmp(NV50_SETTINGS_KEY, "Software\\w98nv50\\nv50") == 0);
    CHECK(strcmp(NV50_SETTINGS_KEY_OLD, "Software\\nvlegacy\\nv50") == 0);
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
        CHECK((u8 *)f >= (u8 *)&s.scale1 && (u8 *)f <= (u8 *)&s.fps_max);
        CHECK(!((u8 *)f >= (u8 *)&s.gamma[0] && (u8 *)f <= (u8 *)&s.gamma[2]));
        CHECK(nv50_settings_reg_name(i, NULL) == n);
    }
    CHECK_EQ(all, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
                      NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                      NV50_SETTING_ANISO | NV50_SETTING_FSAA | NV50_SETTING_FPS_MAX | NV50_SETTING_FLAGS);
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
    CHECK_EQ(s.gen, 0);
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
    /* 640x480 VBE: 525 lines, take at 447 (docs/hw/history.md 2026-11-02) */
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

/* ---------------------------------------------------------------- the copy from the former key
 * A registry of two keys with RegEnumValue's behaviour (the value's name
 * and its length, ERROR_MORE_DATA for a short buffer, ERROR_NO_MORE_ITEMS
 * past the last), and refusals to order. */
#define FR_VALUES 40
struct fr_value {
    char name[300];
    u32 type, size;
    u8 data[600];
};
struct fr_key {
    const char *path;
    int exists;
    u32 n;
    struct fr_value v[FR_VALUES];
};
struct fr_reg {
    struct fr_key key[2];               /* 0 the new key, 1 the old one */
    int open;                           /* keys open now */
    u32 sets, flushes;
    u32 create_err, set_err, flush_err, enum_err;
    const char *set_refused;            /* a value name set_value refuses */
};
static struct fr_reg fr;

static u32 fr_open(void *ctx, const char *path, u32 *key)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < 2; i++)
        if (!strcmp(path, fr.key[i].path) && fr.key[i].exists) {
            *key = 100 + i;
            fr.open++;
            return 0;
        }
    return 2;                           /* ERROR_FILE_NOT_FOUND */
}
static u32 fr_create(void *ctx, const char *path, u32 *key)
{
    u32 i;
    (void)ctx;
    if (fr.create_err) return fr.create_err;
    for (i = 0; i < 2; i++)
        if (!strcmp(path, fr.key[i].path)) fr.key[i].exists = 1;
    return fr_open(ctx, path, key);
}
static void fr_close(void *ctx, u32 key)
{
    (void)ctx;
    CHECK(key == 100 || key == 101);
    fr.open--;
}
static u32 fr_enum(void *ctx, u32 key, u32 i, char *name, u32 *name_len, u32 *type, u8 *data, u32 *size)
{
    struct fr_key *k = &fr.key[key - 100];
    struct fr_value *v;
    u32 n;
    (void)ctx;
    if (fr.enum_err && key == 101 && i == 1) return fr.enum_err;
    if (i >= k->n) return NV50_REG_ERROR_NO_MORE_ITEMS;
    v = &k->v[i];
    n = (u32)strlen(v->name);
    if (n + 1 > *name_len || v->size > *size) return NV50_REG_ERROR_MORE_DATA;
    memcpy(name, v->name, n + 1);
    *name_len = n;
    *type = v->type;
    memcpy(data, v->data, v->size);
    *size = v->size;
    return 0;
}
static u32 fr_set(void *ctx, u32 key, const char *name, u32 type, const u8 *data, u32 size)
{
    struct fr_key *k = &fr.key[key - 100];
    u32 i;
    (void)ctx;
    CHECK_EQ(key, 100);                 /* never the old key */
    if (fr.set_err || (fr.set_refused && !strcmp(name, fr.set_refused))) return fr.set_err ? fr.set_err : 5;
    fr.sets++;
    for (i = 0; i < k->n && strcmp(k->v[i].name, name); i++) {}
    if (i == k->n) {
        if (k->n == FR_VALUES) return 1450;
        k->n++;
    }
    strcpy(k->v[i].name, name);
    k->v[i].type = type;
    k->v[i].size = size;
    memcpy(k->v[i].data, data, size);
    return 0;
}
static u32 fr_flush(void *ctx, u32 key)
{
    (void)ctx;
    CHECK_EQ(key, 100);
    fr.flushes++;
    return fr.flush_err;
}

static const struct nv50_reg_ops fr_ops = { NULL, fr_open, fr_create, fr_close, fr_enum, fr_set, fr_flush };

static void fr_reset(int new_exists, int old_exists)
{
    memset(&fr, 0, sizeof fr);
    fr.key[0].path = NV50_SETTINGS_KEY;
    fr.key[1].path = NV50_SETTINGS_KEY_OLD;
    fr.key[0].exists = new_exists;
    fr.key[1].exists = old_exists;
}
static void fr_put(int k, const char *name, u32 type, const void *data, u32 size)
{
    struct fr_value *v = &fr.key[k].v[fr.key[k].n++];
    strcpy(v->name, name);
    v->type = type;
    v->size = size;
    memcpy(v->data, data, size);
}
static void fr_dword(int k, const char *name, u32 d)
{
    u8 b[4];
    b[0] = (u8)d; b[1] = (u8)(d >> 8); b[2] = (u8)(d >> 16); b[3] = (u8)(d >> 24);
    fr_put(k, name, NV50_REG_DWORD, b, 4);
}
/* the old key as an installed 0.9.0 has it: settings, switches, the start record */
static void fr_old_090(void)
{
    static const char good[] = "OK 1024x768x32 on the native path";
    fr_dword(1, "scale1", 2);
    fr_dword(1, "vsync", 1);
    fr_dword(1, "fan_mode", 1);
    fr_dword(1, "fan_fixed", 45);
    fr_dword(1, "aniso", 8);
    fr_dword(1, "fsaa", 4);
    fr_dword(1, "fps_max", 60);
    fr_dword(1, "LogTo", 3);
    fr_put(1, "StartLast", NV50_REG_SZ, good, sizeof good);
    fr_put(1, "StartGood", NV50_REG_SZ, "1024,768,32", 12);
    fr_put(1, "", NV50_REG_SZ, "default", 8);
    fr_put(1, "TaaVariant", NV50_REG_BINARY, "\x02\x00\x00\x00", 4);
}

static void test_migrate(void)
{
    static char name[256];
    static u8 data[512];
    struct nv50_migrate_result m;
    struct nv50_settings s;
    u32 i, n, bit;

    /* the old key full, no new key: everything copied, the old key as it was */
    fr_reset(0, 1);
    fr_old_090();
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_DONE);
    CHECK_EQ(m.copied, 12);
    CHECK_EQ(m.failed, 0);
    CHECK_EQ(m.error, 0);
    CHECK_EQ(fr.key[0].exists, 1);
    CHECK_EQ(fr.key[0].n, 12);
    CHECK_EQ(fr.key[1].n, 12);
    CHECK_EQ(fr.flushes, 1);
    CHECK_EQ(fr.open, 0);
    for (i = 0; i < 12; i++) {
        CHECK(!strcmp(fr.key[0].v[i].name, fr.key[1].v[i].name));
        CHECK_EQ(fr.key[0].v[i].type, fr.key[1].v[i].type);
        CHECK_EQ(fr.key[0].v[i].size, fr.key[1].v[i].size);
        CHECK(!memcmp(fr.key[0].v[i].data, fr.key[1].v[i].data, fr.key[1].v[i].size));
    }
    /* the settings load (vxd_settings_load) reads the copied values from the new key */
    nv50_settings_defaults(&s);
    for (i = 0; i < NV50_SETTINGS_NREG; i++) {
        const char *rn = nv50_settings_reg_name(i, &bit);
        for (n = 0; n < fr.key[0].n; n++)
            if (!strcmp(fr.key[0].v[n].name, rn))
                CHECK(nv50_settings_reg_parse(fr.key[0].v[n].type, fr.key[0].v[n].data, fr.key[0].v[n].size,
                                              nv50_settings_reg_field(&s, i)));
    }
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.fan_fixed, 45);
    CHECK_EQ(s.fps_max, 60);
    CHECK_EQ(s.aniso, 8);
    /* the next start: the new key holds values, nothing more happens */
    fr.sets = fr.flushes = 0;
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_IN_USE);
    CHECK_EQ(m.copied, 0);
    CHECK_EQ(fr.sets, 0);
    CHECK_EQ(fr.flushes, 0);
    CHECK_EQ(fr.open, 0);

    /* a new key that holds a value of its own is never touched */
    fr_reset(1, 1);
    fr_old_090();
    fr_dword(0, "vsync", 2);
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_IN_USE);
    CHECK_EQ(fr.key[0].n, 1);
    CHECK_EQ(fr.sets, 0);
    /* ... even when that value does not fit the buffers */
    fr_reset(1, 1);
    fr_old_090();
    fr_put(0, "StartFail", NV50_REG_SZ, data, 400);
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, 64, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_IN_USE);
    CHECK_EQ(fr.sets, 0);

    /* a new key that is there but empty (a SETTINGS_SET that failed half-way, regedit) is filled */
    fr_reset(1, 1);
    fr_old_090();
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_DONE);
    CHECK_EQ(m.copied, 12);
    CHECK_EQ(fr.key[0].n, 12);

    /* no old key: nothing, and no new key made */
    fr_reset(0, 0);
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_NO_OLD);
    CHECK_EQ(fr.key[0].exists, 0);
    CHECK_EQ(fr.open, 0);
    /* an old key without values: nothing, no new key */
    fr_reset(0, 1);
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_OLD_EMPTY);
    CHECK_EQ(fr.key[0].exists, 0);
    CHECK_EQ(fr.open, 0);

    /* the new key cannot be created: nothing copied, the error kept */
    fr_reset(0, 1);
    fr_old_090();
    fr.create_err = 5;
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_FAILED);
    CHECK_EQ(m.error, 5);
    CHECK_EQ(m.copied, 0);
    CHECK_EQ(fr.sets, 0);
    CHECK_EQ(fr.open, 0);

    /* a value longer than the buffer and one the registry refuses: the others still copied */
    fr_reset(0, 1);
    fr_old_090();
    fr_put(1, "StartFail", NV50_REG_SZ, data, 500);
    fr.set_refused = "fsaa";
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, 64, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_DONE);
    CHECK_EQ(m.copied, 11);
    CHECK_EQ(m.failed, 2);
    CHECK_EQ(m.error, 5);               /* fsaa comes first */
    CHECK_EQ(fr.key[0].n, 11);
    CHECK_EQ(fr.open, 0);
    /* a name longer than the name buffer counts the same */
    fr_reset(0, 1);
    fr_dword(1, "vsync", 1);
    fr_dword(1, "a_value_name_of_forty_characters_or_so__", 1);
    nv50_settings_migrate(&fr_ops, name, 16, data, sizeof data, &m);
    CHECK_EQ(m.copied, 1);
    CHECK_EQ(m.failed, 1);

    /* the old key stops reading after its first value: the copy ends there */
    fr_reset(0, 1);
    fr_old_090();
    fr.enum_err = 1010;                 /* ERROR_BADKEY */
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_DONE);
    CHECK_EQ(m.copied, 1);
    CHECK_EQ(m.failed, 1);
    CHECK_EQ(m.error, 1010);
    CHECK_EQ(fr.open, 0);

    /* a flush that fails is reported, the values stay written */
    fr_reset(0, 1);
    fr_old_090();
    fr.flush_err = 1016;
    nv50_settings_migrate(&fr_ops, name, sizeof name, data, sizeof data, &m);
    CHECK_EQ(m.outcome, NV50_MIGRATE_DONE);
    CHECK_EQ(m.copied, 12);
    CHECK_EQ(m.failed, 0);
    CHECK_EQ(m.error, 1016);
}

int main(void)
{
    test_abi();
    test_defaults();
    test_clamp();
    test_store();
    test_reg_map();
    test_reg_parse();
    test_migrate();
    test_rule();
    test_rule_limit();
    test_takes_line();
    test_takes_time();
    test_lead();
    if (fails) {
        fprintf(stderr, "test_settings: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_settings: ok\n");
    return 0;
}
