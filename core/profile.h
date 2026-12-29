/* SPDX-License-Identifier: MIT */
/*
 * profile.h - settings for one game (hal32/design.md "Settings for one game"):
 * the names of their registry values, whether two paths name the same
 * program, which program started which, and a game's values laid over the
 * general ones.
 *
 * nv50cpl.dll writes the keys. nv50hal.dll and nv50gl.dll read them
 * (hal32/games.h) and lay them over each copy of the settings they get
 * from the VxD, which has no part in it. Portable (CLAUDE.md rule 2), no
 * OS calls, no C library; core/tests/test_profile.c tests it.
 *
 * One key a game, NV50_GAMES_KEY\NNNN (0000 on):
 *   Path    the program's full path in the long form, REG_SZ
 *   Name    its name in the tab's list, REG_SZ
 *   and the values nv50_profile_name lists, each only where the game
 *   differs from the general setting
 */
#ifndef NV50CORE_PROFILE_H
#define NV50CORE_PROFILE_H

#include "settings.h"

#define NV50_GAMES_KEY  NV50_SETTINGS_KEY "\\Games"
#define NV50_GAMES_MAX  64u

/* The values a game may have, in v[] and as bit 1 << i in `set`. */
#define NV50_PROFILE_VSYNC      0u
#define NV50_PROFILE_FPS_MAX    1u
#define NV50_PROFILE_ANISO      2u
#define NV50_PROFILE_FSAA       3u
#define NV50_PROFILE_TAA        4u      /* 0 or 1: NV50_FLAG_TAA, the other flags stay the general ones */
#define NV50_PROFILE_N          5u

struct nv50_profile {
    u32 set;
    u32 v[NV50_PROFILE_N];
};

/* The registry name of value i, NULL past the end. */
const char *nv50_profile_name(u32 i);

/* Value i as the general settings have it. */
u32 nv50_profile_get(const struct nv50_settings *s, u32 i);

/* 1 when both paths are the same but for the case of A to Z. Windows
 * reports a program's path with those in capitals and every other letter
 * as the folder has it (docs/ddi/runtime.md section 10). An empty path is
 * no program's. */
int nv50_path_same(const char *a, const char *b);

/* How near the program `entry` is to `game`, both full paths: the length of
 * entry's folder if game is in it or somewhere below, else 0. The longest is
 * the nearest. A drive's root is nobody's folder: everything is below it. */
u32 nv50_path_near(const char *entry, const char *game);

/* The running processes, the oldest first. */
struct nv50_process {
    u32 pid, parent;
};

/* The place of process `pid` among the first n of the list, -1: not there.
 * With all of them it finds a program, and with its place for n and its
 * `parent` for pid the program that started it. A parent is older than its
 * child, so it stands before it: whatever a list holds, a walk from parent
 * to parent goes down and ends, and a newer process that has got a dead
 * parent's ID is not taken for it. */
int nv50_process_find(const struct nv50_process *list, u32 n, u32 pid);

/* *out = *general with the values the profile sets, clamped as every
 * setting (nv50_settings_clamp). gen stays general's. `out` may be
 * `general`. */
void nv50_profile_apply(const struct nv50_profile *p, const struct nv50_settings *general, struct nv50_settings *out);

#endif
