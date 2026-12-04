/* SPDX-License-Identifier: MIT */
/*
 * shader.c - DX8 vertex and pixel shader tokens (phase 6).
 *
 * CREATEVERTEXSHADER (with code) and CREATEPIXELSHADER hand the driver
 * the shader's tokens; the programs are compiled at the draw that uses
 * them (draw.c), with the state they depend on (ps 1.x texture types and
 * projection), and cached there by the entry's serial. The tokens stay
 * here, in one arena in the DLL's shared data like the contexts, by
 * (context, kind, handle); a vertex shader's declaration is kept before
 * its code (its CONSTMEM constants apply at SETVERTEXSHADER). Full: the
 * arena is compacted; still full or out of entries: the creation is
 * logged and draws with the handle are refused.
 */
#include "d3d/d3d.h"

#define MAX_SH   1024
#define SH_ARENA (2ul << 20)
static struct { DWORD ctx, handle, off, npre, ncode, serial; BYTE live, kind, bad; } sh[MAX_SH];
static DWORD arena[SH_ARENA / 4];
static DWORD top, serial_next, n_log;

int d3dsh_find(DWORD ctx_id, DWORD kind, DWORD handle)
{
    int i;
    for (i = 0; i < MAX_SH; i++)
        if (sh[i].live && sh[i].ctx == ctx_id && sh[i].kind == kind && sh[i].handle == handle) return i;
    return -1;
}

DWORD d3dsh_serial(int i) { return i >= 0 && i < MAX_SH && sh[i].live ? sh[i].serial : 0; }
int d3dsh_live(int i, DWORD serial) { return serial && i >= 0 && i < MAX_SH && sh[i].live && sh[i].serial == serial; }
const DWORD *d3dsh_code(int i, DWORD *n) { *n = sh[i].ncode; return arena + sh[i].off + sh[i].npre; }
const DWORD *d3dsh_pre(int i, DWORD *n) { *n = sh[i].npre; return arena + sh[i].off; }
BYTE *d3dsh_bad(int i) { return &sh[i].bad; }

static void compact(void)
{
    DWORD t = 0;
    for (;;) {
        int i, low = -1;
        for (i = 0; i < MAX_SH; i++)
            if (sh[i].live && sh[i].off >= t && (low < 0 || sh[i].off < sh[low].off)) low = i;
        if (low < 0) break;
        if (sh[low].off != t) MoveMemory(arena + t, arena + sh[low].off, (sh[low].npre + sh[low].ncode) * 4);
        sh[low].off = t;
        t += sh[low].npre + sh[low].ncode;
    }
    top = t;
}

DWORD d3dsh_create(DWORD ctx_id, DWORD kind, DWORD handle, const DWORD *pre, DWORD npre, const DWORD *code, DWORD ncode)
{
    DWORD n = npre + ncode;
    int i = d3dsh_find(ctx_id, kind, handle);
    if (i >= 0) sh[i].live = 0;         /* a handle created again: the new shader */
    for (i = 0; i < MAX_SH && sh[i].live; i++) {}
    if (i == MAX_SH || n > SH_ARENA / 4) {
        if (n_log++ < 16) hal_log("shader: no room for %s shader %lx of ctx %lu (%lu DWORDs)", kind ? "pixel" : "vertex",
                                  handle, ctx_id, n);
        return 0;
    }
    if (top + n > SH_ARENA / 4) compact();
    if (top + n > SH_ARENA / 4) {
        if (n_log++ < 16) hal_log("shader: the arena is full (%s shader %lx, %lu DWORDs)", kind ? "pixel" : "vertex", handle, n);
        return 0;
    }
    if (npre) CopyMemory(arena + top, pre, npre * 4);
    if (ncode) CopyMemory(arena + top + npre, code, ncode * 4);
    sh[i].ctx = ctx_id;
    sh[i].kind = (BYTE)kind;
    sh[i].handle = handle;
    sh[i].off = top;
    sh[i].npre = npre;
    sh[i].ncode = ncode;
    sh[i].bad = 0;
    if (!++serial_next) serial_next = 1;
    sh[i].serial = serial_next;
    sh[i].live = 1;
    top += n;
    return sh[i].serial;
}

void d3dsh_delete(DWORD ctx_id, DWORD kind, DWORD handle)
{
    int i = d3dsh_find(ctx_id, kind, handle);
    if (i >= 0) sh[i].live = 0;
}

void d3dsh_forget(DWORD ctx_id)
{
    int i;
    for (i = 0; i < MAX_SH; i++)
        if (sh[i].ctx == ctx_id) sh[i].live = 0;
}

DWORD d3dsh_count(DWORD ctx_id)
{
    DWORD i, n = 0;
    for (i = 0; i < MAX_SH; i++)
        if (sh[i].live && sh[i].ctx == ctx_id) n++;
    return n;
}
