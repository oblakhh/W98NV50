/* test_settings.c - the settings model (core/settings.c): defaults, clamps,
 * the store SETTINGS_SET does, the registry form (names, fields, parsing
 * the value data), the flip rule per vsync / fps setting and application
 * flags, and the take-point counting nv50hal.dll's Flip uses; plus the
 * API 8/9 layouts (API 9: the display policy's primary, secondary and
 * per-port scaling in output's and two reserved slots; aniso, fsaa and
 * fps_mul in the reserved slots since). No hardware, no fake card. */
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
    CHECK_EQ(offsetof(struct nv50_settings, fps_mul), 60);       /* T3 2026-11-10: the last reserved slot */
    CHECK_EQ(NV50_FPS_MUL_MAX, 3);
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
    CHECK_EQ(s.fps_mul, 0);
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
    s.scale1 = NV50_SCALE_ASPECT; s.vsync = NV50_VSYNC_OFF; s.fps_div = 4; s.fan_mode = NV50_FAN_VBIOS;
    s.fan_fixed = 0; s.primary = 2; s.secondary = NV50_SECONDARY_ON; s.scale2 = NV50_SCALE_FULL; s.gen = 77;
    CHECK_EQ(nv50_settings_clamp(&s), 0);
    CHECK_EQ(s.scale1, NV50_SCALE_ASPECT);
    CHECK_EQ(s.vsync, NV50_VSYNC_OFF);
    CHECK_EQ(s.fps_div, 4);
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
    s.fps_div = 5;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV);
    CHECK_EQ(s.fps_div, 4);
    s.fps_div = 0xffffffffu; s.secondary = 0x80000001u; s.vsync = 0xffffffffu;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV | NV50_SETTING_SECONDARY | NV50_SETTING_VSYNC);
    CHECK_EQ(s.fps_div, 4);
    CHECK_EQ(s.secondary, NV50_SECONDARY_OFF);
    CHECK_EQ(s.vsync, NV50_VSYNC_APP);
    /* the reserved fields go to 0 */
    s = d;
    s.gamma[1] = 140; s.flags = 1;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_RESERVED);
    CHECK_EQ(s.gamma[1], 0);
    CHECK_EQ(s.flags, 0);
    /* the multiplier (T3, 2026-11-10): 0..3 with fps_div 1; above 3 to 3;
     * with a divider above 1 to 0 (one limit at a time), the divider stays */
    {
        static const u32 in[] = { 0, 1, 2, 3, 4, 9, 0xffffffffu };
        static const u32 out[] = { 0, 1, 2, 3, 3, 3, 3 };
        u32 i, div;
        for (i = 0; i < sizeof in / sizeof in[0]; i++) {
            s = d;
            s.fps_mul = in[i];
            CHECK_EQ(nv50_settings_clamp(&s), in[i] == out[i] ? 0 : NV50_SETTING_FPS_MUL);
            CHECK_EQ(s.fps_mul, out[i]);
            CHECK_EQ(s.fps_div, 1);
        }
        for (div = 2; div <= NV50_FPS_DIV_MAX; div++)
            for (i = 0; i < sizeof in / sizeof in[0]; i++) {
                s = d;
                s.fps_div = div;
                s.fps_mul = in[i];
                CHECK_EQ(nv50_settings_clamp(&s), in[i] ? NV50_SETTING_FPS_MUL : 0);
                CHECK_EQ(s.fps_mul, 0);
                CHECK_EQ(s.fps_div, div);
            }
        /* a divider clamped into range still wins: 9 -> 4, the multiplier 0 */
        s = d;
        s.fps_div = 9;
        s.fps_mul = 2;
        CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV | NV50_SETTING_FPS_MUL);
        CHECK_EQ(s.fps_div, 4);
        CHECK_EQ(s.fps_mul, 0);
        /* a divider 0 is 1: the multiplier stays */
        s = d;
        s.fps_div = 0;
        s.fps_mul = 3;
        CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV);
        CHECK_EQ(s.fps_div, 1);
        CHECK_EQ(s.fps_mul, 3);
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
    in.fps_div = 9; in.fan_fixed = 400; in.flags = 3;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_FIXED);
    CHECK_EQ(c, NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_FIXED | NV50_SETTING_RESERVED);
    CHECK_EQ(cur.fps_div, 4);
    CHECK_EQ(cur.fan_fixed, 100);
    CHECK_EQ(cur.flags, 0);
    CHECK_EQ(cur.gen, 2);
    /* a value clamped to what is stored already changes nothing */
    in.fps_div = 4; in.fan_fixed = 100; in.flags = 0;
    in.primary = 7;                     /* unknown port -> 1, which it is */
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, NV50_SETTING_PRIMARY);
    CHECK_EQ(cur.gen, 2);
    /* every field */
    in.scale1 = NV50_SCALE_FULL; in.vsync = NV50_VSYNC_ON; in.fps_div = 2; in.fan_mode = NV50_FAN_FIXED;
    in.fan_fixed = 40; in.primary = 2; in.secondary = NV50_SECONDARY_ON; in.scale2 = NV50_SCALE_ASPECT; in.aniso = 8;
    in.fsaa = 4;
    m = nv50_settings_store(&cur, &in, NULL);
    CHECK_EQ(m, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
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
    /* the multiplier with the divider 2 still asked: stored 0, reported
     * clamped, nothing changed; with the divider back to 1 it is stored */
    in.fsaa = 4;
    in.fps_mul = 2;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, 0);
    CHECK_EQ(c, NV50_SETTING_FPS_MUL);
    CHECK_EQ(cur.fps_mul, 0);
    CHECK_EQ(cur.gen, 3);
    in.fps_div = 1;
    m = nv50_settings_store(&cur, &in, &c);
    CHECK_EQ(m, NV50_SETTING_FPS_DIV | NV50_SETTING_FPS_MUL);
    CHECK_EQ(c, 0);
    CHECK_EQ(cur.fps_div, 1);
    CHECK_EQ(cur.fps_mul, 2);
    CHECK_EQ(cur.gen, 4);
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
    static const char *const names[11] = { "scale1", "vsync", "fps_div", "fan_mode", "fan_fixed", "primary", "secondary",
                                           "scale2", "aniso", "fsaa", "fps_mul" };
    struct nv50_settings s, d;
    u32 i, bit, all = 0, bits[11];
    u32 *f;
    CHECK_EQ(NV50_SETTINGS_NREG, 11);
    CHECK(strcmp(NV50_SETTINGS_KEY, "Software\\nvlegacy\\nv50") == 0);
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
        /* the field sits inside the struct, past gen, not in gamma[] or flags */
        CHECK((u8 *)f >= (u8 *)&s.scale1 && (u8 *)f <= (u8 *)&s.fps_mul);
        CHECK(!((u8 *)f >= (u8 *)&s.gamma[0] && (u8 *)f <= (u8 *)&s.flags));
        CHECK(nv50_settings_reg_name(i, NULL) == n);
    }
    CHECK_EQ(all, NV50_SETTING_SCALE1 | NV50_SETTING_VSYNC | NV50_SETTING_FPS_DIV | NV50_SETTING_FAN_MODE |
                      NV50_SETTING_FAN_FIXED | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2 |
                      NV50_SETTING_ANISO | NV50_SETTING_FSAA | NV50_SETTING_FPS_MUL);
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
    CHECK(nv50_settings_reg_field(&s, 10) == &s.fps_mul && bits[10] == NV50_SETTING_FPS_MUL);
    /* a load: four values found (one out of range), four absent */
    nv50_settings_defaults(&d);
    nv50_settings_defaults(&s);
    *nv50_settings_reg_field(&s, 0) = NV50_SCALE_FULL;
    *nv50_settings_reg_field(&s, 2) = 9;
    *nv50_settings_reg_field(&s, 5) = 2;
    *nv50_settings_reg_field(&s, 6) = NV50_SECONDARY_ON;
    CHECK_EQ(nv50_settings_clamp(&s), NV50_SETTING_FPS_DIV);
    CHECK_EQ(s.scale1, NV50_SCALE_FULL);
    CHECK_EQ(s.fps_div, NV50_FPS_DIV_MAX);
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

static void rule(u32 vsync, u32 div, u32 novsync, u32 interval, u32 takes, u32 nowait, u32 latest, int line)
{
    struct nv50_settings s;
    struct nv50_flip_rule r;
    nv50_settings_defaults(&s);
    s.vsync = vsync;
    s.fps_div = div;
    memset(&r, 0xa5, sizeof r);
    nv50_flip_rule(&s, novsync, interval, 16683, &r);
    if (r.takes != takes || r.nowait != nowait || r.latest != latest || r.mul != 0 || r.min_us != 0) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: vsync %u div %u novsync %u interval %u: takes %u nowait %u latest %u, "
                        "expected %u %u %u\n", __FILE__, line, vsync, div, novsync, interval, r.takes, r.nowait,
                r.latest, takes, nowait, latest);
    }
}
#define RULE(v, d, nv, i, t, w, l) rule(v, d, nv, i, t, w, l, __LINE__)

static void test_rule(void)
{
    /* application (the default): its flags decide */
    RULE(NV50_VSYNC_APP, 1, 0, 0, 1, 0, 0);     /* DDFLIP_WAIT: today's flip, one a refresh */
    RULE(NV50_VSYNC_APP, 1, 0, 1, 1, 0, 0);
    RULE(NV50_VSYNC_APP, 1, 1, 0, 1, 1, 1);     /* NOVSYNC: latest wins */
    RULE(NV50_VSYNC_APP, 1, 0, 2, 2, 0, 0);     /* INTERVAL2..4 */
    RULE(NV50_VSYNC_APP, 1, 0, 3, 3, 0, 0);
    RULE(NV50_VSYNC_APP, 1, 0, 4, 4, 0, 0);
    RULE(NV50_VSYNC_APP, 1, 0, 7, 4, 0, 0);     /* 5..7 (bits 24-26) count as 4 */
    RULE(NV50_VSYNC_APP, 1, 1, 3, 1, 1, 1);     /* NOVSYNC wins over an interval (Wine's ddraw does the same) */
    /* force on: the flags do not count */
    RULE(NV50_VSYNC_ON, 1, 1, 0, 1, 0, 0);
    RULE(NV50_VSYNC_ON, 1, 0, 3, 1, 0, 0);
    RULE(NV50_VSYNC_ON, 1, 0, 0, 1, 0, 0);
    /* force off: neither */
    RULE(NV50_VSYNC_OFF, 1, 0, 0, 1, 1, 1);
    RULE(NV50_VSYNC_OFF, 1, 0, 4, 1, 1, 1);
    RULE(NV50_VSYNC_OFF, 1, 1, 0, 1, 1, 1);
    /* the limiter: a ceiling with every vsync setting, the larger divider wins */
    RULE(NV50_VSYNC_APP, 2, 0, 0, 2, 0, 0);
    RULE(NV50_VSYNC_APP, 2, 0, 3, 3, 0, 0);
    RULE(NV50_VSYNC_APP, 3, 0, 2, 3, 0, 0);
    RULE(NV50_VSYNC_APP, 2, 1, 0, 2, 1, 0);     /* NOVSYNC under a limiter: held by the divider, no wait on the buffer */
    RULE(NV50_VSYNC_ON, 4, 0, 2, 4, 0, 0);
    RULE(NV50_VSYNC_OFF, 2, 0, 0, 2, 1, 0);
    RULE(NV50_VSYNC_OFF, 3, 0, 4, 3, 1, 0);
    /* settings a clamp would correct: what the clamp makes of them */
    RULE(NV50_VSYNC_APP, 0, 0, 0, 1, 0, 0);
    RULE(NV50_VSYNC_APP, 9, 0, 0, 4, 0, 0);
    RULE(5, 1, 1, 0, 1, 1, 1);                  /* unknown vsync = APP */
}

/* The multiplier (T3, 2026-11-10): the rule for vsync, divider, flags and
 * multiplier at a frame time; takes/nowait/latest as without it */
static void mrule(u32 vsync, u32 div, u32 mul, u32 novsync, u32 interval, u32 frame, u32 takes, u32 latest, u32 rmul,
                  u32 min_us, int line)
{
    struct nv50_settings s;
    struct nv50_flip_rule r;
    nv50_settings_defaults(&s);
    s.vsync = vsync;
    s.fps_div = div;
    s.fps_mul = mul;
    memset(&r, 0xa5, sizeof r);
    nv50_flip_rule(&s, novsync, interval, frame, &r);
    if (r.takes != takes || r.latest != latest || r.mul != rmul || r.min_us != min_us) {
        fails++;
        fprintf(stderr, "FAIL %s:%d: vsync %u div %u mul %u novsync %u interval %u frame %u: takes %u latest %u mul %u "
                        "min_us %u, expected %u %u %u %u\n", __FILE__, line, vsync, div, mul, novsync, interval, frame,
                r.takes, r.latest, r.mul, r.min_us, takes, latest, rmul, min_us);
    }
}
#define MRULE(v, d, m, nv, i, f, t, l, rm, us) mrule(v, d, m, nv, i, f, t, l, rm, us, __LINE__)

static void test_rule_mul(void)
{
    /* vsync off at 59.94 Hz (16683 us): 1x 16683, 2x 8341, 3x 5561 us
     * between two accepted Flips; latest wins stays (a start not taken
     * yet is replaced) */
    MRULE(NV50_VSYNC_OFF, 1, 1, 0, 0, 16683, 1, 1, 1, 16683);
    MRULE(NV50_VSYNC_OFF, 1, 2, 0, 0, 16683, 1, 1, 2, 8341);
    MRULE(NV50_VSYNC_OFF, 1, 3, 0, 0, 16683, 1, 1, 3, 5561);
    MRULE(NV50_VSYNC_OFF, 1, 2, 0, 0, 16667, 1, 1, 2, 8333);       /* 60.00 Hz */
    MRULE(NV50_VSYNC_OFF, 1, 3, 0, 0, 13333, 1, 1, 3, 4444);       /* 75 Hz */
    MRULE(NV50_VSYNC_OFF, 1, 0, 0, 0, 16683, 1, 1, 0, 0);          /* none */
    MRULE(NV50_VSYNC_OFF, 1, 2, 1, 4, 16683, 1, 1, 2, 8341);       /* the flags do not count under off */
    /* the application's NOVSYNC (IMMEDIATE) under APP: the same */
    MRULE(NV50_VSYNC_APP, 1, 2, 1, 0, 16683, 1, 1, 2, 8341);
    MRULE(NV50_VSYNC_APP, 1, 3, 1, 3, 16683, 1, 1, 3, 5561);
    /* a wait for the display: the multiplier changes nothing (flips cannot
     * outrun the refresh) */
    MRULE(NV50_VSYNC_ON, 1, 1, 0, 0, 16683, 1, 0, 0, 0);
    MRULE(NV50_VSYNC_ON, 1, 3, 1, 0, 16683, 1, 0, 0, 0);
    MRULE(NV50_VSYNC_APP, 1, 2, 0, 0, 16683, 1, 0, 0, 0);          /* the application waits */
    MRULE(NV50_VSYNC_APP, 1, 3, 0, 2, 16683, 2, 0, 0, 0);          /* INTERVAL2 */
    /* a divider (a clamp would have made the multiplier 0): the divider */
    MRULE(NV50_VSYNC_OFF, 2, 2, 0, 0, 16683, 2, 0, 0, 0);
    MRULE(NV50_VSYNC_OFF, 9, 1, 0, 0, 16683, 4, 0, 0, 0);
    /* unknown frame time: no limit (hal32/flip.c logs it once) */
    MRULE(NV50_VSYNC_OFF, 1, 2, 0, 0, 0, 1, 1, 2, 0);
    /* out of range: as the clamp makes it, 3 */
    MRULE(NV50_VSYNC_OFF, 1, 7, 0, 0, 16683, 1, 1, 3, 5561);
}

static void test_limit_name(void)
{
    CHECK(strcmp(nv50_fps_limit_name(1, 0), "none") == 0);
    CHECK(strcmp(nv50_fps_limit_name(0, 0), "none") == 0);
    CHECK(strcmp(nv50_fps_limit_name(1, 1), "1x") == 0);
    CHECK(strcmp(nv50_fps_limit_name(1, 2), "2x") == 0);
    CHECK(strcmp(nv50_fps_limit_name(1, 3), "3x") == 0);
    CHECK(strcmp(nv50_fps_limit_name(1, 8), "3x") == 0);
    CHECK(strcmp(nv50_fps_limit_name(2, 0), "1/2") == 0);
    CHECK(strcmp(nv50_fps_limit_name(3, 0), "1/3") == 0);
    CHECK(strcmp(nv50_fps_limit_name(4, 0), "1/4") == 0);
    CHECK(strcmp(nv50_fps_limit_name(9, 0), "1/4") == 0);
    CHECK(strcmp(nv50_fps_limit_name(2, 3), "1/2") == 0);           /* the divider wins */
}

static void test_takes_line(void)
{
    /* 640x480 VBE: 525 lines, take at 447 (STATUS.md 2026-11-02) */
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

int main(void)
{
    test_abi();
    test_defaults();
    test_clamp();
    test_store();
    test_reg_map();
    test_reg_parse();
    test_rule();
    test_rule_mul();
    test_limit_name();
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
