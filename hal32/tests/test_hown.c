/* SPDX-License-Identifier: MIT */
/*
 * test_hown.c - hal32/d3d/hown.h: which handle entries a DestroySurface
 * takes and who may use an entry's copy, on a model of context.c's table
 * with the cases of 2026-11-14 (`haltest stress 15 d3d8,tex7`): the DX8
 * runtime's CreateSurfaceEx locals are dead after the call and their
 * addresses come back as another process's surface locals; two processes'
 * copies have the same heap address.
 */
#include <stdio.h>
#include "d3d/hown.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

struct ent { u32 handle, orig, rec, mem, pid; int copy; };
#define N 8
static struct ent tab[N];

/* DestroySurface as context.c d3d_surface_destroyed makes it: the entries taken */
static u32 destroy(u32 s, u32 rec, u32 mem)
{
    u32 i, taken = 0;
    for (i = 0; i < N; i++)
        if (tab[i].handle && hown_destroyed(tab[i].copy, tab[i].orig, tab[i].rec, tab[i].mem, s, rec, mem)) {
            taken |= 1u << i;
            tab[i].handle = 0;
        }
    return taken;
}

static void put(u32 i, u32 handle, u32 orig, u32 rec, u32 mem, u32 pid, int copy)
{
    tab[i].handle = handle; tab[i].orig = orig; tab[i].rec = rec; tab[i].mem = mem; tab[i].pid = pid; tab[i].copy = copy;
}

int main(void)
{
    const u32 D3D8 = 0xfffd6dc5u, TEX7 = 0xfffd53b9u;
    u32 t;

    /* the D3D8 process: a vertex buffer and a managed texture's system copy
     * (system memory: no record), its video copy (record 7); the locals
     * 0x931f8d4c.. were temporary */
    put(0, 4, 0x931f8d4cu, 0, 0, D3D8, 1);
    put(1, 14, 0x931f8db0u, 0, 0, D3D8, 1);
    put(2, 9, 0x93200160u, 7, 0x8109e000u, D3D8, 1);
    /* the DX7 process: a texture whose local got the vertex buffer's
     * address, record 2 */
    put(3, 1, 0x931f8d4cu, 2, 0x81096000u, TEX7, 1);
    /* a flip chain member of a third process: no copy, its local lives */
    put(4, 1, 0x93100000u, 5, 0x80138000u, 0, 0);

    /* the DX7 texture goes: its own entry, not the vertex buffer's (the
     * same local address), which the old rule took as well */
    t = destroy(0x931f8d4cu, 2, 0x81096000u);
    CHECK(t == 1u << 3, "DX7 texture destroyed: took %x, want only its own entry (8)", t);

    /* a surface of ours without any handle at a temporary local's address:
     * nothing */
    t = destroy(0x931f8db0u, 3, 0x81099000u);
    CHECK(t == 0, "an unrelated surface at a dead local's address took %x", t);

    /* not a surface of ours (DirectDraw's own primary of another process)
     * at a dead local's address: nothing, and no entry without a record
     * matches record 0 */
    t = destroy(0x931f8db0u, 0, 0x80138000u);
    CHECK(t == 0, "a surface that is not ours took %x", t);
    t = destroy(0x931f8db0u, 0, 0);
    CHECK(t == 0, "record 0 and address 0 took %x", t);

    /* the D3D8 video texture goes, named by DirectDraw's own local (not
     * the one CreateSurfaceEx brought): found by record and address, also
     * when another process (DDHELP) destroys it */
    t = destroy(0x931fc850u, 7, 0x8109e000u);
    CHECK(t == 1u << 2, "D3D8 texture destroyed: took %x, want its entry (4)", t);

    /* a record's slot reused at another address is another surface */
    put(2, 9, 0x93200160u, 7, 0x8109e000u, D3D8, 1);
    t = destroy(0x931fc850u, 7, 0x8224f000u);
    CHECK(t == 0, "the same record at another address took %x", t);
    t = destroy(0x931fc850u, 8, 0x8109e000u);
    CHECK(t == 0, "another record at the same address took %x", t);

    /* a flip chain member: by its local, whatever memory it holds now
     * (Flip moves it), and not by its record under another local */
    t = destroy(0x93100004u, 5, 0x80138000u);
    CHECK(t == 0, "a flip member's record under another local took %x", t);
    t = destroy(0x93100000u, 6, 0x80238000u);
    CHECK(t == 1u << 4, "flip member destroyed: took %x, want its entry (16)", t);

    /* the system-memory entries are still there: only a release names them */
    CHECK(tab[0].handle == 4 && tab[1].handle == 14, "the D3D8 process's system-memory handles went");

    /* copies: only the owner's; an entry without a copy is everyone's */
    CHECK(hown_local_here(1, D3D8, D3D8), "the owner may not use its copy");
    CHECK(!hown_local_here(1, D3D8, TEX7), "another process may use a copy");
    CHECK(hown_local_here(0, 0, TEX7) && hown_local_here(0, 0, D3D8), "an entry without a copy is not shared");

    printf("test_hown: %d failure(s)\n", fails);
    return fails != 0;
}
