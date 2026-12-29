/* SPDX-License-Identifier: MIT */
/* test_profile.c - settings for one game (core/profile.c): the value names,
 * comparing two paths, who started whom, a game's values over the general ones. */
#include "testcore.h"
#include "profile.h"

static void general(struct nv50_settings *s)
{
    nv50_settings_defaults(s);
    s->gen = 7;
    s->primary = 2;
    s->secondary = NV50_SECONDARY_ON;
    s->fan_mode = NV50_FAN_FIXED;
    s->fan_fixed = 66;
    s->vsync = NV50_VSYNC_OFF;
    s->fps_max = 120;
    s->aniso = 8;
    s->fsaa = 4;
    s->flags = NV50_FLAG_TAA;
}

static void test_names(void)
{
    static const char *const want[NV50_PROFILE_N] = { "vsync", "fps_max", "aniso", "fsaa", "taa" };
    static const u32 val[NV50_PROFILE_N] = { NV50_VSYNC_OFF, 120, 8, 4, 1 };
    struct nv50_settings s;
    u32 i;
    general(&s);
    for (i = 0; i < NV50_PROFILE_N; i++) {
        CHECK_EQ(strcmp(nv50_profile_name(i), want[i]), 0);
        CHECK_EQ(nv50_profile_get(&s, i), val[i]);
    }
    CHECK_EQ(nv50_profile_name(NV50_PROFILE_N) == NULL, 1);
    s.flags = 0;
    CHECK_EQ(nv50_profile_get(&s, NV50_PROFILE_TAA), 0);
    CHECK_EQ(strcmp(NV50_GAMES_KEY, "Software\\W98NV50\\nv50\\Games"), 0);
}

static void test_path(void)
{
    /* as Windows reports it, against what the tab stored */
    CHECK_EQ(nv50_path_same("C:\\PP LONG FOLDER NAME\\PATH PROBE.EXE", "C:\\Pp Long Folder Name\\Path Probe.exe"), 1);
    CHECK_EQ(nv50_path_same("c:\\a.exe", "C:\\A.EXE"), 1);
    CHECK_EQ(nv50_path_same("C:\\GAME.EXE", "C:\\GAME.EX"), 0);
    CHECK_EQ(nv50_path_same("C:\\GAME.EX", "C:\\GAME.EXE"), 0);
    CHECK_EQ(nv50_path_same("C:\\ONE\\GAME.EXE", "C:\\TWO\\GAME.EXE"), 0);
    CHECK_EQ(nv50_path_same("K:\\GAME.EXE", "C:\\GAME.EXE"), 0);
    /* other letters keep the folder's case: a-umlaut is its own byte */
    CHECK_EQ(nv50_path_same("C:\\PP \xDC" "BUNG MIT \xE4\\GR\xF6\xDF" "E.EXE", "C:\\Pp \xDC" "bung mit \xE4\\Gr\xF6\xDF" "e.exe"), 1);
    CHECK_EQ(nv50_path_same("C:\\\xC4.EXE", "C:\\\xE4.EXE"), 0);
    /* the neighbours of A-Z and a-z are not letters */
    CHECK_EQ(nv50_path_same("[", "{"), 0);
    CHECK_EQ(nv50_path_same("@", "`"), 0);
    CHECK_EQ(nv50_path_same("", ""), 0);
    CHECK_EQ(nv50_path_same("", "A"), 0);
    CHECK_EQ(nv50_path_same("A", ""), 0);
}

static void test_near(void)
{
    CHECK_EQ(nv50_path_near("C:\\GAMES\\JO\\JEDI.EXE", "C:\\GAMES\\JO\\GAMEDATA\\JK2SP.EXE"), 12);
    CHECK_EQ(nv50_path_near("C:\\Games\\Jo\\Jedi.exe", "C:\\GAMES\\JO\\JK2SP.EXE"), 12);
    CHECK_EQ(nv50_path_near("C:\\GAMES\\MENU.EXE", "C:\\GAMES\\JO\\JK2SP.EXE"), 9);
    /* a folder above the entry's, one beside it, one whose name only starts alike */
    CHECK_EQ(nv50_path_near("C:\\GAMES\\JO\\BIN\\JEDI.EXE", "C:\\GAMES\\JO\\JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("C:\\GAMES\\Q2\\QUAKE2.EXE", "C:\\GAMES\\JO\\JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("C:\\GAMES\\JO\\JEDI.EXE", "C:\\GAMES\\JO2\\JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("D:\\GAMES\\JO\\JEDI.EXE", "C:\\GAMES\\JO\\JK2SP.EXE"), 0);
    /* a drive's root, and what is no path */
    CHECK_EQ(nv50_path_near("C:\\JEDI.EXE", "C:\\GAMES\\JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("", "C:\\GAMES\\JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("JEDI.EXE", "JK2SP.EXE"), 0);
    CHECK_EQ(nv50_path_near("C:\\GAMES\\JEDI.EXE", ""), 0);
    CHECK_EQ(nv50_path_near("C:\\GAMES\\JEDI.EXE", "C:\\GAM"), 0);
}

/* from pid up to the top, as the drivers walk (hal32/games.h); each place as a digit */
static u32 walk(const struct nv50_process *l, u32 n, u32 pid)
{
    u32 path = 0, steps = 0;
    int i;
    for (i = nv50_process_find(l, n, pid); i >= 0; i = nv50_process_find(l, (u32)i, l[i].parent)) {
        path = path * 10 + (u32)i + 1;
        if (++steps > n) return 0xFFFFFFFFu;
    }
    return path;
}

static void test_parents(void)
{
    static const struct nv50_process l[] = {
        { 0xFFCF7511, 0 },              /* 1 KERNEL32 */
        { 0xFFFFCE95, 0xFFCF7511 },     /* 2 EXPLORER */
        { 0xFFFD0001, 0xFFFFCE95 },     /* 3 a launcher */
        { 0xFFFD0002, 0xFFFFCE95 },     /* 4 another */
        { 0xFFFD0003, 0xFFFD0001 },     /* 5 the first one's child */
        { 0xFFFD0004, 0xFFFD0003 },     /* 6 and its child */
        { 0xFFFD0005, 0xFFFD0009 },     /* 7 started by one that has ended */
        { 0xFFFD0006, 0xFFFD0007 },     /* 8 the same, and its parent's ID is in use again */
        { 0xFFFD0007, 0xFFFFCE95 },     /* 9 by this one */
    };
    static const struct nv50_process odd[] = { { 5, 5 }, { 6, 7 }, { 7, 6 }, { 8, 0 }, { 8, 6 } };
    CHECK_EQ(walk(l, 9, 0xFFFD0004), 65321);
    CHECK_EQ(walk(l, 9, 0xFFFD0002), 421);
    CHECK_EQ(walk(l, 9, 0xFFCF7511), 1);
    CHECK_EQ(walk(l, 9, 0xFFFD0005), 7);
    CHECK_EQ(walk(l, 9, 0xFFFD0006), 8);
    CHECK_EQ(walk(l, 9, 0xFFFD0042), 0);
    CHECK_EQ(walk(l, 0, 0xFFFD0004), 0);
    /* its own parent, two that name each other, an ID twice: the newer one is meant */
    CHECK_EQ(walk(odd, 5, 5), 1);
    CHECK_EQ(walk(odd, 5, 6), 2);
    CHECK_EQ(walk(odd, 5, 7), 32);
    CHECK_EQ(walk(odd, 5, 8), 52);
}

static void test_apply(void)
{
    struct nv50_settings g, s, w;
    struct nv50_profile p;
    u32 i;
    general(&g);
    memset(&p, 0, sizeof p);
    /* values without their bit count for nothing */
    p.v[NV50_PROFILE_VSYNC] = NV50_VSYNC_ON;
    p.v[NV50_PROFILE_FPS_MAX] = 30;
    nv50_profile_apply(&p, &g, &s);
    CHECK_EQ(memcmp(&s, &g, sizeof s), 0);
    /* one at a time: only that field changes */
    for (i = 0; i < NV50_PROFILE_N; i++) {
        static const u32 v[NV50_PROFILE_N] = { NV50_VSYNC_ON, 30, 2, 8, 0 };
        p.set = 1u << i;
        p.v[i] = v[i];
        nv50_profile_apply(&p, &g, &s);
        CHECK_EQ(nv50_profile_get(&s, i), v[i]);
        w = g;
        if (i == NV50_PROFILE_VSYNC) w.vsync = v[i];
        else if (i == NV50_PROFILE_FPS_MAX) w.fps_max = v[i];
        else if (i == NV50_PROFILE_ANISO) w.aniso = v[i];
        else if (i == NV50_PROFILE_FSAA) w.fsaa = v[i];
        else w.flags = 0;
        CHECK_EQ(memcmp(&s, &w, sizeof s), 0);
    }
    /* "application" and "none" over a general value count too */
    p.set = (1u << NV50_PROFILE_N) - 1;
    for (i = 0; i < NV50_PROFILE_N; i++) p.v[i] = 0;
    nv50_profile_apply(&p, &g, &s);
    CHECK_EQ(s.vsync, NV50_VSYNC_APP);
    CHECK_EQ(s.fps_max, 0);
    CHECK_EQ(s.aniso, NV50_ANISO_APP);
    CHECK_EQ(s.fsaa, NV50_FSAA_APP);
    CHECK_EQ(s.flags, 0);
    CHECK_EQ(s.gen, 7);
    CHECK_EQ(s.primary, 2);
    CHECK_EQ(s.fan_fixed, 66);
    /* clamped as every setting; in place */
    p.v[NV50_PROFILE_VSYNC] = 9;
    p.v[NV50_PROFILE_FPS_MAX] = 33;
    p.v[NV50_PROFILE_ANISO] = 99;
    p.v[NV50_PROFILE_FSAA] = 3;
    p.v[NV50_PROFILE_TAA] = 5;
    nv50_profile_apply(&p, &g, &g);
    CHECK_EQ(g.vsync, NV50_VSYNC_APP);
    CHECK_EQ(g.fps_max, 30);
    CHECK_EQ(g.aniso, 16);
    CHECK_EQ(g.fsaa, 2);
    CHECK_EQ(g.flags, NV50_FLAG_TAA);
}

int main(void)
{
    test_names();
    test_path();
    test_near();
    test_parents();
    test_apply();
    if (fails) {
        fprintf(stderr, "test_profile: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_profile: ok\n");
    return 0;
}
