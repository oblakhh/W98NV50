/* SPDX-License-Identifier: MIT */
/*
 * games.h - looks up a program's own settings in the registry
 * (core/profile.h). Header only: nv50hal.dll (vxd.c) and nv50gl.dll
 * (gl32/vxd.c) each compile it. The registry and Toolhelp's process
 * snapshot: no disk, no Win16 lock and not the process's loader lock,
 * legal inside a HAL entry and in DllMain (docs/ddi/runtime.md section 10).
 * One caller at a time: the lookup's data is static.
 */
#ifndef NV50_GAMES_H
#define NV50_GAMES_H

#include <tlhelp32.h>
#include "profile.h"

#define GAMES_NAME 64

/* The values of a game's key into *p, its name (empty without one) into
 * name[GAMES_NAME] */
static void games_values(HKEY k, struct nv50_profile *p, char *name)
{
    char t[16];
    DWORD i, n, type;
    u32 v;
    for (i = 0; i < NV50_PROFILE_N; i++) {
        n = sizeof t;
        if (RegQueryValueExA(k, nv50_profile_name(i), NULL, &type, (BYTE *)t, &n) ||
            !nv50_settings_reg_parse(type, (const u8 *)t, n, &v))
            continue;
        p->v[i] = v;
        p->set |= 1u << i;
    }
    n = GAMES_NAME;
    if (RegQueryValueExA(k, "Name", NULL, &type, (BYTE *)name, &n) || type != REG_SZ) name[0] = 0;
    name[GAMES_NAME - 1] = 0;
}

/* The game whose Path is `path`, or with `by_folder` the one whose folder
 * holds `path`, itself or further down: the nearest, and none if two are
 * equally near. Its values into *p, its name into name[GAMES_NAME], its Path
 * into exe[MAX_PATH]. FALSE, and nothing set: no such game. */
static BOOL games_find(const char *path, BOOL by_folder, struct nv50_profile *p, char *name, char *exe)
{
    char sub[16], hit[16], t[MAX_PATH];
    DWORD i, n, type, rank = 0, best = 0;
    HKEY games, k;
    BOOL twice = FALSE;
    ZeroMemory(p, sizeof *p);
    ZeroMemory(name, GAMES_NAME);
    if (!path[0] || RegOpenKeyExA(HKEY_LOCAL_MACHINE, NV50_GAMES_KEY, 0, KEY_READ, &games)) return FALSE;
    for (i = 0; i < NV50_GAMES_MAX && (by_folder || !best); i++) {
        n = sizeof sub;
        type = RegEnumKeyExA(games, i, sub, &n, NULL, NULL, NULL, NULL);
        if (type == ERROR_NO_MORE_ITEMS) break;
        if (type || RegOpenKeyExA(games, sub, 0, KEY_READ, &k)) continue;
        n = sizeof t;
        ZeroMemory(t, sizeof t);
        if (!RegQueryValueExA(k, "Path", NULL, &type, (BYTE *)t, &n) && type == REG_SZ && !t[sizeof t - 1]) {
            rank = by_folder ? nv50_path_near(t, path) : (DWORD)nv50_path_same(t, path);
            if (rank > best) {
                best = rank;
                twice = FALSE;
                lstrcpyA(hit, sub);
                lstrcpyA(exe, t);
            } else if (rank && rank == best) {
                twice = TRUE;
            }
        }
        RegCloseKey(k);
    }
    if (twice || (best && RegOpenKeyExA(games, hit, 0, KEY_READ, &k))) best = 0;
    if (best) {
        games_values(k, p, name);
        RegCloseKey(k);
    }
    RegCloseKey(games);
    return best != 0;
}

#define GAMES_LINE (2 * MAX_PATH + GAMES_NAME + 200)
#define GAMES_PROCS 256                 /* more are left out, the newest first */

/* This process's own settings into *p: those of its own entry, else of the
 * program that started it, of the one that started that, and so on. The
 * nearest entry counts, as a whole. Where one of them was started by a
 * program that has ended, that one's path is lost: a launcher that closed.
 * Then the entry counts whose folder holds this program. line[GAMES_LINE]
 * says for the log which program this is and whose settings it has. */
static void games_lookup(struct nv50_profile *p, char *line)
{
    static struct nv50_process list[GAMES_PROCS];
    static PROCESSENTRY32 e;
    static char exe[MAX_PATH];
    char name[GAMES_NAME];
    DWORD n = 0, k;
    int own, i, last = 0;
    BOOL ok, found = FALSE;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    ZeroMemory(p, sizeof *p);
    if (h != INVALID_HANDLE_VALUE) {
        e.dwSize = sizeof e;
        for (ok = Process32First(h, &e); ok && n < GAMES_PROCS; ok = Process32Next(h, &e)) {
            list[n].pid = e.th32ProcessID;
            list[n++].parent = e.th32ParentProcessID;
            e.dwSize = sizeof e;
        }
    }
    line[0] = 0;
    own = nv50_process_find(list, n, GetCurrentProcessId());
    for (i = own; i >= 0 && !found; i = nv50_process_find(list, (DWORD)i, list[i].parent)) {
        last = i;
        e.dwSize = sizeof e;
        for (k = 0, ok = Process32First(h, &e); ok && k < (DWORD)i; k++) {
            e.dwSize = sizeof e;
            ok = Process32Next(h, &e);
        }
        if (!ok) break;
        e.szExeFile[MAX_PATH - 1] = 0;
        if (i == own) lstrcpyA(line, e.szExeFile);
        found = games_find(e.szExeFile, FALSE, p, name, exe);
        if (found && i != own) wsprintfA(line + lstrlenA(line), ", started by %s", e.szExeFile);
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    /* the walk ended below the oldest process, KERNEL32: a starter is gone */
    if (!found && i < 0 && last > 0 && (found = games_find(line, TRUE, p, name, exe)) != 0)
        wsprintfA(line + lstrlenA(line), ", by the folder of %s", exe);
    if (own < 0) lstrcpyA(line, "a program that is not in the process list");
    if (!found) {
        lstrcatA(line, ": the general settings");
        return;
    }
    wsprintfA(line + lstrlenA(line), ", the game \"%s\": %s", name, p->set ? "" : "nothing of its own");
    for (n = k = 0; n < NV50_PROFILE_N; n++)
        if (p->set & (1u << n))
            wsprintfA(line + lstrlenA(line), "%s%s %lu", k++ ? ", " : "", nv50_profile_name(n), (DWORD)p->v[n]);
}

#endif
