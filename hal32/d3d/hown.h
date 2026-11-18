/* SPDX-License-Identifier: MIT */
/*
 * hown.h - whose a surface handle entry is (context.c), as two rules free
 * of Windows types, so hal32/tests/test_hown.c checks them on Linux.
 *
 * The handle table is in the DLL's shared data and every DirectDraw
 * process calls in, so nothing in an entry may be taken for a surface on
 * the strength of a pointer alone:
 *
 * - `orig`, the runtime's local as CreateSurfaceEx gave it, is dead after
 *   the call for the DX8 runtime (docs/ddi/runtime.md section 9), and it
 *   came from DirectDraw's shared heap: the next surface local of any
 *   process may get the same address. Until 2026-11-14 DestroySurface of
 *   that surface took the entry with it: a DX7 process releasing textures
 *   removed a D3D8 process's vertex buffer and texture handles (`haltest
 *   stress 15 d3d8,tex7`: 0.4 % of the D3D8 draws wrong, or all of them).
 * - a copy (SURFCOPY) lives in the heap of the process that made it, and
 *   two processes' heaps hand out the same addresses.
 *
 * What does not change for the life of a surface of ours is its record
 * (SURFREC, 1-based index) together with its memory's address; an entry
 * with a copy is found by those. An entry without a copy (a flip chain
 * member) hands out `orig` itself, which therefore is a local that lives
 * as long as the surface: found by it, as its memory moves on Flip.
 */
#ifndef NV50HAL_HOWN_H
#define NV50HAL_HOWN_H

#include "nv50core/types.h"

/* Does DestroySurface of the local at `s`, whose memory at `mem` is our
 * record `rec` (0: not a surface of ours), name the surface of an entry
 * made from the local at e_orig for record e_rec (0: none) at e_mem? */
static __inline int hown_destroyed(int e_has_copy, u32 e_orig, u32 e_rec, u32 e_mem, u32 s, u32 rec, u32 mem)
{
    if (!e_has_copy) return e_orig == s;
    return rec && e_rec == rec && e_mem == mem;
}

/* May process `pid` read the local an entry hands out, or take a pointer
 * it holds for the entry's copy? Only the process whose heap holds the
 * copy; an entry without one hands out DirectDraw's own local (shared). */
static __inline int hown_local_here(int e_has_copy, u32 e_pid, u32 pid)
{
    return !e_has_copy || e_pid == pid;
}

#endif
