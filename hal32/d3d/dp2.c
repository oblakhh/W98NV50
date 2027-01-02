/* SPDX-License-Identifier: MIT */
/*
 * dp2.c - DrawPrimitives2 and the other per-context calls (hal32/design.md
 * sections 10 and 16).
 *
 * The walk is the parser later steps build on: every token's payload size
 * from the DDK layouts (hal32/ddi/d3dhal9x.h). Primitive tokens carry
 * wPrimitiveCount, state tokens wStateCount records; the IMM tokens' inline
 * vertices start at the next DWORD boundary (the command header is 4 bytes,
 * but the previous payload may end on a WORD). Tokens we do not know go to
 * the runtime's parser (GUID_D3DParseUnknownCommandCallback), which hands
 * back where to resume. D3DOP_EXIT (11), the last instruction of a DX3
 * execute buffer, ends the walk.
 */
#include "d3d/d3d.h"
#include "d3d/sb.h"
#include "d3d/idx.h"
#include "d3d/paltab.h"

static const char *opname(DWORD op)
{
    switch (op) {
    case D3DDP2OP_POINTS: return "POINTS";
    case D3DDP2OP_INDEXEDLINELIST: return "INDEXEDLINELIST";
    case D3DDP2OP_INDEXEDTRIANGLELIST: return "INDEXEDTRIANGLELIST";
    case D3DDP2OP_RENDERSTATE: return "RENDERSTATE";
    case D3DDP2OP_LINELIST: return "LINELIST";
    case D3DDP2OP_LINESTRIP: return "LINESTRIP";
    case D3DDP2OP_INDEXEDLINESTRIP: return "INDEXEDLINESTRIP";
    case D3DDP2OP_TRIANGLELIST: return "TRIANGLELIST";
    case D3DDP2OP_TRIANGLESTRIP: return "TRIANGLESTRIP";
    case D3DDP2OP_INDEXEDTRIANGLESTRIP: return "INDEXEDTRIANGLESTRIP";
    case D3DDP2OP_TRIANGLEFAN: return "TRIANGLEFAN";
    case D3DDP2OP_INDEXEDTRIANGLEFAN: return "INDEXEDTRIANGLEFAN";
    case D3DDP2OP_TRIANGLEFAN_IMM: return "TRIANGLEFAN_IMM";
    case D3DDP2OP_LINELIST_IMM: return "LINELIST_IMM";
    case D3DDP2OP_TEXTURESTAGESTATE: return "TEXTURESTAGESTATE";
    case D3DDP2OP_INDEXEDTRIANGLELIST2: return "INDEXEDTRIANGLELIST2";
    case D3DDP2OP_INDEXEDLINELIST2: return "INDEXEDLINELIST2";
    case D3DDP2OP_VIEWPORTINFO: return "VIEWPORTINFO";
    case D3DDP2OP_WINFO: return "WINFO";
    case D3DDP2OP_SETPALETTE: return "SETPALETTE";
    case D3DDP2OP_UPDATEPALETTE: return "UPDATEPALETTE";
    case D3DDP2OP_ZRANGE: return "ZRANGE";
    case D3DDP2OP_SETMATERIAL: return "SETMATERIAL";
    case D3DDP2OP_SETLIGHT: return "SETLIGHT";
    case D3DDP2OP_CREATELIGHT: return "CREATELIGHT";
    case D3DDP2OP_SETTRANSFORM: return "SETTRANSFORM";
    case D3DDP2OP_EXT: return "EXT";
    case D3DDP2OP_TEXBLT: return "TEXBLT";
    case D3DDP2OP_STATESET: return "STATESET";
    case D3DDP2OP_SETPRIORITY: return "SETPRIORITY";
    case D3DDP2OP_SETRENDERTARGET: return "SETRENDERTARGET";
    case D3DDP2OP_CLEAR: return "CLEAR";
    case D3DDP2OP_SETTEXLOD: return "SETTEXLOD";
    case D3DDP2OP_SETCLIPPLANE: return "SETCLIPPLANE";
    case D3DDP2OP_CREATEVERTEXSHADER: return "CREATEVERTEXSHADER";
    case D3DDP2OP_DELETEVERTEXSHADER: return "DELETEVERTEXSHADER";
    case D3DDP2OP_SETVERTEXSHADER: return "SETVERTEXSHADER";
    case D3DDP2OP_SETVERTEXSHADERCONST: return "SETVERTEXSHADERCONST";
    case D3DDP2OP_SETSTREAMSOURCE: return "SETSTREAMSOURCE";
    case D3DDP2OP_SETSTREAMSOURCEUM: return "SETSTREAMSOURCEUM";
    case D3DDP2OP_SETINDICES: return "SETINDICES";
    case D3DDP2OP_DRAWPRIMITIVE: return "DRAWPRIMITIVE";
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE: return "DRAWINDEXEDPRIMITIVE";
    case D3DDP2OP_CREATEPIXELSHADER: return "CREATEPIXELSHADER";
    case D3DDP2OP_DELETEPIXELSHADER: return "DELETEPIXELSHADER";
    case D3DDP2OP_SETPIXELSHADER: return "SETPIXELSHADER";
    case D3DDP2OP_SETPIXELSHADERCONST: return "SETPIXELSHADERCONST";
    case D3DDP2OP_CLIPPEDTRIANGLEFAN: return "CLIPPEDTRIANGLEFAN";
    case D3DDP2OP_DRAWPRIMITIVE2: return "DRAWPRIMITIVE2";
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE2: return "DRAWINDEXEDPRIMITIVE2";
    case D3DDP2OP_DRAWRECTPATCH: return "DRAWRECTPATCH";
    case D3DDP2OP_DRAWTRIPATCH: return "DRAWTRIPATCH";
    case D3DDP2OP_VOLUMEBLT: return "VOLUMEBLT";
    case D3DDP2OP_BUFFERBLT: return "BUFFERBLT";
    case D3DDP2OP_MULTIPLYTRANSFORM: return "MULTIPLYTRANSFORM";
    case D3DDP2OP_ADDDIRTYRECT: return "ADDDIRTYRECT";
    case D3DDP2OP_ADDDIRTYBOX: return "ADDDIRTYBOX";
    }
    return "?";
}

/* DX8 draws (D7): from the stream sources, not the call's vertices */
static int is_draw8(DWORD op)
{
    return op == D3DDP2OP_DRAWPRIMITIVE || op == D3DDP2OP_DRAWINDEXEDPRIMITIVE || op == D3DDP2OP_CLIPPEDTRIANGLEFAN ||
           op == D3DDP2OP_DRAWPRIMITIVE2 || op == D3DDP2OP_DRAWINDEXEDPRIMITIVE2;
}

/* the tokens with a header and then `extra` bytes of payload per record */
static const BYTE *walk_var(const BYTE *p, const BYTE *end, DWORD n, DWORD hdr, int kind)
{
    DWORD i;
    for (i = 0; i < n; i++) {
        DWORD extra;
        if (p + hdr > end) return p + hdr;      /* overruns: the caller reports it */
        switch (kind) {
        case 0: {
            DWORD a = ((const D3DHAL_DP2CREATEVERTEXSHADER *)p)->dwDeclSize,
                  b = ((const D3DHAL_DP2CREATEVERTEXSHADER *)p)->dwCodeSize;
            if (a > 0x10000000ul || b > 0x10000000ul) return end + 1;   /* nonsense: no wrap into range */
            extra = a + b;
            break;
        }
        case 1:
            if (((const D3DHAL_DP2SETVERTEXSHADERCONST *)p)->dwCount > 0x0FFFFFFFul) return end + 1;
            extra = ((const D3DHAL_DP2SETVERTEXSHADERCONST *)p)->dwCount * 16;
            break;
        case 2: extra = ((const D3DHAL_DP2CREATEPIXELSHADER *)p)->dwCodeSize; break;
        default: {                          /* patches: segment floats and info by flags */
            DWORD f = ((const D3DHAL_DP2DRAWRECTPATCH *)p)->Flags;
            extra = ((f & RTPATCHFLAG_HASSEGS) ? (kind == 3 ? 4 : 3) * sizeof(float) : 0) +
                    ((f & RTPATCHFLAG_HASINFO) ? (kind == 3 ? sizeof(D3DRECTPATCH_INFO) : sizeof(D3DTRIPATCH_INFO)) : 0);
            break;
        }
        }
        if (extra > (DWORD)(end - p)) return end + 1;
        p += hdr + extra;
    }
    return p;
}

static int is_draw(DWORD op)
{
    return (op >= D3DDP2OP_POINTS && op <= D3DDP2OP_INDEXEDTRIANGLELIST) ||
           (op >= D3DDP2OP_LINELIST && op <= D3DDP2OP_LINELIST_IMM) || op == D3DDP2OP_INDEXEDTRIANGLELIST2 ||
           op == D3DDP2OP_INDEXEDLINELIST2;
}

/* Where the token at c ends, or NULL for a token we cannot size. */
static const BYTE *token_end(const D3DHAL_DP2COMMAND *c, const BYTE *end, DWORD stride)
{
    const BYTE *p = (const BYTE *)(c + 1), *imm = (const BYTE *)(((DWORD)p + 3) & ~3ul);
    DWORD n = c->wPrimitiveCount, i;
    switch (c->bCommand) {
    case D3DDP2OP_POINTS: return p + n * sizeof(D3DHAL_DP2POINTS);
    case D3DDP2OP_INDEXEDLINELIST: return p + n * sizeof(D3DHAL_DP2INDEXEDLINELIST);
    case D3DDP2OP_INDEXEDTRIANGLELIST: return p + n * sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST);
    case D3DDP2OP_RENDERSTATE: return p + n * sizeof(D3DHAL_DP2RENDERSTATE);
    case D3DDP2OP_LINELIST:
    case D3DDP2OP_LINESTRIP:
    case D3DDP2OP_TRIANGLELIST:
    case D3DDP2OP_TRIANGLESTRIP:
    case D3DDP2OP_TRIANGLEFAN: return p + sizeof(WORD);     /* one start vertex */
    case D3DDP2OP_INDEXEDLINESTRIP: return p + (n + 1) * sizeof(WORD);
    case D3DDP2OP_INDEXEDTRIANGLESTRIP:
    case D3DDP2OP_INDEXEDTRIANGLEFAN: return p + (n + 2) * sizeof(WORD);
    case D3DDP2OP_TRIANGLEFAN_IMM: return imm + sizeof(D3DHAL_DP2TRIANGLEFAN_IMM) + (n + 2) * stride;
    case D3DDP2OP_LINELIST_IMM: return imm + n * 2 * stride;
    case D3DDP2OP_TEXTURESTAGESTATE: return p + n * sizeof(D3DHAL_DP2TEXTURESTAGESTATE);
    case D3DDP2OP_INDEXEDTRIANGLELIST2: return p + sizeof(D3DHAL_DP2STARTVERTEX) + n * sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST2);
    case D3DDP2OP_INDEXEDLINELIST2: return p + sizeof(D3DHAL_DP2STARTVERTEX) + n * sizeof(D3DHAL_DP2INDEXEDLINELIST);
    case D3DDP2OP_VIEWPORTINFO: return p + n * sizeof(D3DHAL_DP2VIEWPORTINFO);
    case D3DDP2OP_WINFO: return p + n * sizeof(D3DHAL_DP2WINFO);
    case D3DDP2OP_SETPALETTE: return p + n * sizeof(D3DHAL_DP2SETPALETTE);
    case D3DDP2OP_UPDATEPALETTE:        /* one structure whatever the count (paltab.h); past the end: the overrun check */
        return paltab_update_end(p, end) ? paltab_update_end(p, end) : end + 1;
    case D3DDP2OP_ZRANGE: return p + n * sizeof(D3DHAL_DP2ZRANGE);
    case D3DDP2OP_SETMATERIAL: return p + n * sizeof(D3DHAL_DP2SETMATERIAL);
    case D3DDP2OP_SETLIGHT:
        for (i = 0; i < n && p + sizeof(D3DHAL_DP2SETLIGHT) <= end; i++)
            p += sizeof(D3DHAL_DP2SETLIGHT) +
                 (((const D3DHAL_DP2SETLIGHT *)p)->dwDataType == D3DHAL_SETLIGHT_DATA ? sizeof(D3DLIGHT7) : 0);
        return p;
    case D3DDP2OP_CREATELIGHT: return p + n * sizeof(D3DHAL_DP2CREATELIGHT);
    case D3DDP2OP_SETTRANSFORM: return p + n * sizeof(D3DHAL_DP2SETTRANSFORM);
    case D3DDP2OP_TEXBLT: return p + n * sizeof(D3DHAL_DP2TEXBLT);
    case D3DDP2OP_STATESET: return p + n * sizeof(D3DHAL_DP2STATESET);
    case D3DDP2OP_SETPRIORITY: return p + n * sizeof(D3DHAL_DP2SETPRIORITY);
    case D3DDP2OP_SETRENDERTARGET: return p + n * sizeof(D3DHAL_DP2SETRENDERTARGET);
    case D3DDP2OP_CLEAR: return p + offsetof(D3DHAL_DP2CLEAR, Rects) + n * sizeof(RECT);
    case D3DDP2OP_SETTEXLOD: return p + n * sizeof(D3DHAL_DP2SETTEXLOD);
    case D3DDP2OP_SETCLIPPLANE: return p + n * sizeof(D3DHAL_DP2SETCLIPPLANE);
    /* DX8 (D7) */
    case D3DDP2OP_CREATEVERTEXSHADER: return walk_var(p, end, n, sizeof(D3DHAL_DP2CREATEVERTEXSHADER), 0);
    case D3DDP2OP_DELETEVERTEXSHADER:
    case D3DDP2OP_SETVERTEXSHADER: return p + n * sizeof(D3DHAL_DP2VERTEXSHADER);
    case D3DDP2OP_SETVERTEXSHADERCONST:
    case D3DDP2OP_SETPIXELSHADERCONST: return walk_var(p, end, n, sizeof(D3DHAL_DP2SETVERTEXSHADERCONST), 1);
    case D3DDP2OP_SETSTREAMSOURCE: return p + n * sizeof(D3DHAL_DP2SETSTREAMSOURCE);
    case D3DDP2OP_SETSTREAMSOURCEUM: return p + n * sizeof(D3DHAL_DP2SETSTREAMSOURCEUM);
    case D3DDP2OP_SETINDICES: return p + n * sizeof(D3DHAL_DP2SETINDICES);
    case D3DDP2OP_DRAWPRIMITIVE: return p + n * sizeof(D3DHAL_DP2DRAWPRIMITIVE);
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE: return p + n * sizeof(D3DHAL_DP2DRAWINDEXEDPRIMITIVE);
    case D3DDP2OP_CREATEPIXELSHADER: return walk_var(p, end, n, sizeof(D3DHAL_DP2CREATEPIXELSHADER), 2);
    case D3DDP2OP_DELETEPIXELSHADER:
    case D3DDP2OP_SETPIXELSHADER: return p + n * sizeof(D3DHAL_DP2PIXELSHADER);
    case D3DDP2OP_CLIPPEDTRIANGLEFAN: return p + n * sizeof(D3DHAL_CLIPPEDTRIANGLEFAN);
    case D3DDP2OP_DRAWPRIMITIVE2: return p + n * sizeof(D3DHAL_DP2DRAWPRIMITIVE2);
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE2: return p + n * sizeof(D3DHAL_DP2DRAWINDEXEDPRIMITIVE2);
    case D3DDP2OP_DRAWRECTPATCH: return walk_var(p, end, n, sizeof(D3DHAL_DP2DRAWRECTPATCH), 3);
    case D3DDP2OP_DRAWTRIPATCH: return walk_var(p, end, n, sizeof(D3DHAL_DP2DRAWTRIPATCH), 4);
    case D3DDP2OP_VOLUMEBLT: return p + n * sizeof(D3DHAL_DP2VOLUMEBLT);
    case D3DDP2OP_BUFFERBLT: return p + n * sizeof(D3DHAL_DP2BUFFERBLT);
    case D3DDP2OP_MULTIPLYTRANSFORM: return p + n * sizeof(D3DHAL_DP2MULTIPLYTRANSFORM);
    case D3DDP2OP_ADDDIRTYRECT: return p + n * sizeof(D3DHAL_DP2ADDDIRTYRECT);
    case D3DDP2OP_ADDDIRTYBOX: return p + n * sizeof(D3DHAL_DP2ADDDIRTYBOX);
    }
    return NULL;
}

/* One past the highest vertex the call's draw tokens reference, relative
 * to dwVertexOffset. The HAL copies and binds the call's vertices by
 * count, and the GPU reads past the array limit as zeros: a position
 * (0, 0, 0, 0) has w = 0 after the transform, so its triangles reach to
 * the edge of the screen. dwVertexLength is what the runtime says the
 * call uses; this is what its tokens use. *lo gets the lowest vertex they
 * reference (0 without draws), *all whether the scan saw every token:
 * the walk stops at a token only the runtime's parser knows, and the
 * draws after it are not counted. */
static DWORD vertices_used(const BYTE *start, const BYTE *end, DWORD stride, DWORD *lo, BOOL *all)
{
    const BYTE *cmd, *next;
    DWORD need = 0, low = 0xFFFFFFFFul;
    *all = TRUE;
    PROF_PUSH(PC_SCAN);
    for (cmd = start; cmd + sizeof(D3DHAL_DP2COMMAND) <= end; cmd = next) {
        const D3DHAL_DP2COMMAND *c = (const D3DHAL_DP2COMMAND *)cmd;
        const BYTE *p = (const BYTE *)(c + 1);
        const WORD *idx = NULL;
        DWORD n = c->wPrimitiveCount, i, top = 0, base = 0, cnt = 0, per = 1, step = 1;
        DWORD bottom = 0xFFFFFFFFul;
        next = token_end(c, end, stride);
        if (!next || next > end) {          /* the runtime's parser's tokens: the main loop's business */
            *all = FALSE;
            break;
        }
        switch (c->bCommand) {
        case D3DDP2OP_POINTS:
            for (i = 0; i < n; i++) {
                const D3DHAL_DP2POINTS *q = (const D3DHAL_DP2POINTS *)p + i;
                if ((DWORD)q->wVStart + q->wCount > top) top = (DWORD)q->wVStart + q->wCount;
                if (q->wCount && q->wVStart < bottom) bottom = q->wVStart;
            }
            break;
        case D3DDP2OP_LINELIST: bottom = *(const WORD *)p; top = bottom + 2 * n; break;
        case D3DDP2OP_LINESTRIP: bottom = *(const WORD *)p; top = bottom + n + 1; break;
        case D3DDP2OP_TRIANGLELIST: bottom = *(const WORD *)p; top = bottom + 3 * n; break;
        case D3DDP2OP_TRIANGLESTRIP:
        case D3DDP2OP_TRIANGLEFAN: bottom = *(const WORD *)p; top = bottom + n + 2; break;
        case D3DDP2OP_INDEXEDLINELIST: idx = (const WORD *)p; cnt = 2 * n; per = 2; step = 2; break;
        case D3DDP2OP_INDEXEDLINESTRIP: idx = (const WORD *)p; cnt = n + 1; break;
        case D3DDP2OP_INDEXEDTRIANGLELIST: idx = (const WORD *)p; cnt = 3 * n; per = 3; step = 4; break;
        case D3DDP2OP_INDEXEDTRIANGLESTRIP:
        case D3DDP2OP_INDEXEDTRIANGLEFAN: idx = (const WORD *)p; cnt = n + 2; break;
        case D3DDP2OP_INDEXEDTRIANGLELIST2:
            base = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
            idx = (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX));
            cnt = 3 * n; per = 3; step = 3;
            break;
        case D3DDP2OP_INDEXEDLINELIST2:
            base = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
            idx = (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX));
            cnt = 2 * n; per = 2; step = 2;
            break;
        default:
            break;
        }
        if (idx) PROF_BYTES(PB_SCAN, cnt * 2);
        if (idx && cnt && step == per) {      /* contiguous: SSE2 (idx.h) */
            u32 a, b;
            idx_range16(idx, cnt, &a, &b);
            top = base + b + 1;
            bottom = base + a;
        } else
            for (i = 0; idx && i < cnt; i++) {
                DWORD v = base + idx[(i / per) * step + i % per];
                if (v + 1 > top) top = v + 1;
                if (v < bottom) bottom = v;
            }
        if (top > need) need = top;
        if (top && bottom < low) low = bottom;
    }
    PROF_POP(PC_SCAN);
    *lo = low == 0xFFFFFFFFul ? 0 : low;
    return need;
}

/* first sightings, for the log */
static DWORD seen_op[4], seen_rs[8], seen_tss[2];
static int first(DWORD *bits, DWORD n, DWORD max)
{
    if (n >= max) return 0;
    if (bits[n / 32] & (1ul << (n % 32))) return 0;
    bits[n / 32] |= 1ul << (n % 32);
    return 1;
}

static void log_token(const D3DHAL_DP2COMMAND *c, D3DCTX *ctx)
{
    const BYTE *p = (const BYTE *)(c + 1);
    DWORD n = c->wPrimitiveCount, i;
    ctx->tokens[c->bCommand & 127]++;
    /* details of the first few of each kind per context */
    if (ctx->logged[c->bCommand & 127]++ >= 4 && c->bCommand != D3DDP2OP_RENDERSTATE &&
        c->bCommand != D3DDP2OP_TEXTURESTAGESTATE && c->bCommand != D3DDP2OP_SETTRANSFORM)
        return;
    if (first(seen_op, c->bCommand, 128))
        D3D_LOG("  ctx %lu: first %s (%u), count %lu", ctx->id, opname(c->bCommand), c->bCommand, n);
    switch (c->bCommand) {
    case D3DDP2OP_RENDERSTATE:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2RENDERSTATE *r = (const D3DHAL_DP2RENDERSTATE *)p + i;
            if (first(seen_rs, (DWORD)r->RenderState, 256)) D3D_LOG("    render state %lu = %08lx", (DWORD)r->RenderState, r->dwState);
        }
        break;
    case D3DDP2OP_TEXTURESTAGESTATE:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2TEXTURESTAGESTATE *t = (const D3DHAL_DP2TEXTURESTAGESTATE *)p + i;
            if (first(seen_tss, t->TSState, 64)) D3D_LOG("    stage %u state %u = %08lx", t->wStage, t->TSState, t->dwValue);
        }
        break;
    case D3DDP2OP_VIEWPORTINFO: {
        const D3DHAL_DP2VIEWPORTINFO *v = (const D3DHAL_DP2VIEWPORTINFO *)p;
        D3D_LOG("    viewport %lu,%lu %lux%lu", v->dwX, v->dwY, v->dwWidth, v->dwHeight);
        break;
    }
    case D3DDP2OP_SETRENDERTARGET: {
        const D3DHAL_DP2SETRENDERTARGET *r = (const D3DHAL_DP2SETRENDERTARGET *)p;
        D3D_LOG("    set render target %lu, z %lu", r->hRenderTarget, r->hZBuffer);
        break;
    }
    case D3DDP2OP_TEXBLT: {
        const D3DHAL_DP2TEXBLT *t = (const D3DHAL_DP2TEXBLT *)p;
        D3D_LOG("    texblt %lu <- %lu at %ld,%ld src %ld,%ld-%ld,%ld flags %lx", t->dwDDDestSurface, t->dwDDSrcSurface,
                t->pDest.x, t->pDest.y, t->rSrc.left, t->rSrc.top, t->rSrc.right, t->rSrc.bottom, t->dwFlags);
        break;
    }
    case D3DDP2OP_CLEAR: {
        const D3DHAL_DP2CLEAR *k = (const D3DHAL_DP2CLEAR *)p;
        D3D_LOG("    clear flags %lx colour %08lx, %lu rects", k->dwFlags, k->dwFillColor, n);
        break;
    }
    case D3DDP2OP_SETTRANSFORM: {
        const D3DHAL_DP2SETTRANSFORM *t = (const D3DHAL_DP2SETTRANSFORM *)p;
        if (first(seen_op, 64 + ((DWORD)t->xfrmType & 63), 128)) D3D_LOG("    transform type %lu", (DWORD)t->xfrmType);
        break;
    }
    default:
        break;
    }
}

static DWORD n_unknown_rt;           /* SETRENDERTARGET handles we do not know, logged */

/* ------------------------------------------------------ DX8 tokens (D7) */

/* this call's user-memory vertices (SETSTREAMSOURCEUM), for every context
 * of the process: DrawPrimitives2 sets them before it walks the tokens */
static const BYTE *call_um;

/* the per-call state of a DrawPrimitives2 another thread left halfway
 * (hal_recover): its user-memory vertices and the copies made of them */
void d3d_call_forget(void)
{
    call_um = NULL;
    d3d_vtx_forget();
}
static DWORD call_um_len;               /* the call's dwVertexLength: logged, not trusted (draw8) */
#define UM_SIZE_UNKNOWN 0xFFFFFFFFul    /* stream_mem's size of user memory: draw8 bounds it by the draw */
static DWORD n_bad8;                    /* DX8 draws refused, logged */

static DWORD verts_for(DWORD pt, DWORD n)
{
    switch (pt) {
    case D3DPT_POINTLIST: return n;
    case D3DPT_LINELIST: return 2 * n;
    case D3DPT_LINESTRIP: return n + 1;
    case D3DPT_TRIANGLELIST: return 3 * n;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return n + 2;
    }
    return 0;
}

/* a vertex or index buffer surface: its memory (system memory for the
 * runtime's buffers; a linear address for video memory) and its size */
static DWORD n_trace_buf;
static const BYTE *buffer_of_(D3DCTX *ctx, DWORD handle, DWORD *size);
static const BYTE *buffer_of(D3DCTX *ctx, DWORD handle, DWORD *size)
{
    const BYTE *r;
    PROF_PUSH(PC_LOOKUP);
    r = buffer_of_(ctx, handle, size);
    PROF_POP(PC_LOOKUP);
    return r;
}

static const BYTE *buffer_of_(D3DCTX *ctx, DWORD handle, DWORD *size)
{
    BOOL ours = FALSE;
    LPDDRAWI_DDRAWSURFACE_LCL s = handle ? d3d_surface_ours(ctx->ddlcl, handle, &ours) : NULL;
    if (n_trace_buf < 8) {
        n_trace_buf++;
        hal_log("buffer_of handle %lu: lcl %08lx (readable %d, our copy %d), gbl %08lx", handle, (DWORD)s,
                s ? !IsBadReadPtr(s, sizeof *s) : 0, ours, s && !IsBadReadPtr(s, sizeof *s) ? (DWORD)s->lpGbl : 0);
    }
    /* a local of the runtime may be gone (context.c); our copy lives as
     * long as its handle, so only the runtime's are probed (two
     * IsBadReadPtr calls per stream per draw until 2026-11-09) */
    if (!s || (!ours && (IsBadReadPtr(s, sizeof *s) || IsBadReadPtr(s->lpGbl, sizeof *s->lpGbl))) || !s->lpGbl->fpVidMem)
        return NULL;
    *size = s->lpGbl->dwLinearSize;
    return (const BYTE *)s->lpGbl->fpVidMem;
}

/* stream s's memory and size: a vertex buffer, or the call's user memory */
static const BYTE *stream_mem(D3DCTX *ctx, DWORD s, DWORD *size)
{
    if (ctx->strm_um & (1u << s)) { *size = UM_SIZE_UNKNOWN; return call_um; }
    return buffer_of(ctx, ctx->strm_handle[s], size);
}

/* Vertex declarations (CREATEVERTEXSHADER without code: fixed-function
 * "shaders"), their layouts by (context, handle). The table is the DLL's
 * shared data like the contexts; full: the creation is logged and draws
 * with the handle are refused. */
#define MAX_DECL8 512
static struct { DWORD ctx, handle; BYTE ok; D3DVLAYOUT lay; } decl8[MAX_DECL8];
static DWORD n_decl_log;

static int decl_find(DWORD ctx_id, DWORD handle)
{
    int i;
    for (i = 0; i < MAX_DECL8; i++)
        if (decl8[i].ctx == ctx_id && decl8[i].handle == handle) return i;
    return -1;
}

static void sb_forget(DWORD ctx_id);

void d3d_decl_forget(DWORD ctx_id)
{
    int i;
    for (i = 0; i < MAX_DECL8; i++)
        if (decl8[i].ctx == ctx_id) decl8[i].ctx = 0;
    sb_forget(ctx_id);
    d3dsh_forget(ctx_id);
}

static DWORD n_psh_log, n_vsh_log;

/* a shader's tokens into the log, 8 to a line (phase 6 bring-up) */
static void log_tokens(const char *what, const DWORD *t, DWORD n)
{
    DWORD i, k;
    for (i = 0; i < n; i += 8) {
        char line[8 * 9 + 1], *o = line;
        for (k = i; k < n && k < i + 8; k++) o += wsprintfA(o, "%08lx ", t[k]);
        *o = 0;
        hal_log("  %s %3lu: %s", what, i, line);
    }
}

static void decl_create(D3DCTX *ctx, const D3DHAL_DP2CREATEVERTEXSHADER *v)
{
    const DWORD *tok = (const DWORD *)(v + 1);
    const char *why;
    int i = decl_find(ctx->id, v->dwHandle);
    if (i < 0) {
        for (i = 0; i < MAX_DECL8 && decl8[i].ctx; i++) {}  /* a free entry */
        if (i == MAX_DECL8) {
            hal_log("DP2 ctx %lu: CREATEVERTEXSHADER %lx: the declaration table is full (%u)", ctx->id, v->dwHandle,
                    MAX_DECL8);
            return;
        }
    }
    why = d3d_parse_decl(tok, v->dwDeclSize / 4, &decl8[i].lay, v->dwCodeSize != 0);
    /* phase 6: a vertex shader; its code (and declaration, for CONSTMEM)
     * into shader.c */
    if (!why && v->dwCodeSize && n_vsh_log++ < 32) log_tokens("vs", tok + v->dwDeclSize / 4, v->dwCodeSize / 4);
    if (!why && v->dwCodeSize &&
        !d3dsh_create(ctx->id, D3DSH_VS, v->dwHandle, tok, v->dwDeclSize / 4, tok + v->dwDeclSize / 4, v->dwCodeSize / 4))
        why = "no room for the shader";
    decl8[i].ctx = ctx->id;
    decl8[i].handle = v->dwHandle;
    decl8[i].ok = !why;
    if ((n_decl_log < 24 || why) && n_decl_log < 48) {     /* formatted only when it goes out */
        DWORD k, n = v->dwDeclSize / 4 < 12 ? v->dwDeclSize / 4 : 12;
        char hex[12 * 9 + 1], *o = hex;
        n_decl_log++;
        for (k = 0; k < n; k++) o += wsprintfA(o, "%08lx ", tok[k]);
        *o = 0;
        hal_log("DP2 ctx %lu: declaration %lx (%lu bytes, code %lu): %s; streams %x; %s", ctx->id, v->dwHandle,
                v->dwDeclSize, v->dwCodeSize, why ? why : "ok", decl8[i].lay.streams, hex);
    }
}

static void bad8(D3DCTX *ctx, const char *what, DWORD a, DWORD b)
{
    if (n_bad8++ < 16) hal_log("DP2 ctx %lu: DX8 draw skipped: %s (%lu, %lu)", ctx->id, what, a, b);
}

/* The most bytes of vertices one draw may copy: a ring segment (4 MB,
 * hw.c). Bigger draws are refused with a log line. */
#define DRAW8_MAX_BYTES (4ul << 20)

/* the smallest and largest of n indices of istride bytes */
static void index_range(const BYTE *ib, DWORD istride, DWORD n, DWORD *lo, DWORD *hi)
{
    u32 a = 0, b = 0;
    PROF_PUSH(PC_IDX);
    PROF_BYTES(PB_SCAN, n * istride);
    if (n) {                            /* SSE2 (idx.h) */
        if (istride == 4) idx_range32((const u32 *)ib, n, &a, &b);
        else idx_range16((const u16 *)ib, n, &a, &b);
    }
    *lo = a;
    *hi = b;
    PROF_POP(PC_IDX);
}

/* one DX8 draw token record: the stream 0 range and the indices */
/* each (token, FVF, stride) once: the format and the first vertex, raw
 * (what the runtime's own vertex processing sends, 2026-11-07: 3DMark2001's
 * skinned meshes drew black) */
static struct { BYTE op; DWORD fvf, stride, ctx; } seen8[96];
static DWORD n_seen8, next_seen8;     /* full: the oldest entry goes (new contexts are logged too) */
static DWORD last_seen8;              /* the entry the last draw matched: tried first (every DX8 draw comes here) */
static void first_format(D3DCTX *ctx, DWORD op, const BYTE *v, DWORD stride, DWORD vsize)
{
    char hex[3 * 32 + 1];
    DWORD i, n;
    static const char dig[] = "0123456789abcdef";
#define SEEN8(i) (seen8[i].op == op && seen8[i].fvf == ctx->fvf8 && seen8[i].stride == stride && seen8[i].ctx == ctx->id)
    if (last_seen8 < n_seen8 && SEEN8(last_seen8)) return;
    for (i = 0; i < n_seen8; i++)
        if (SEEN8(i)) { last_seen8 = i; return; }
#undef SEEN8
    i = next_seen8;
    next_seen8 = (next_seen8 + 1) % (sizeof seen8 / sizeof seen8[0]);
    if (n_seen8 < sizeof seen8 / sizeof seen8[0]) n_seen8++;
    seen8[i].op = (BYTE)op;
    seen8[i].fvf = ctx->fvf8;
    seen8[i].stride = stride;
    seen8[i].ctx = ctx->id;
    n = stride < 32 ? stride : 32;
    if (!v || vsize < n || IsBadReadPtr(v, n)) n = 0;
    for (i = 0; i < n; i++) {
        hex[3 * i] = dig[v[i] >> 4];
        hex[3 * i + 1] = dig[v[i] & 15];
        hex[3 * i + 2] = ' ';
    }
    hex[3 * n] = 0;
    hal_log("DX8 ctx %lu %s: FVF %lx (shader handle %lx), stride %lu, first vertex %s", ctx->id, opname(op), ctx->fvf8,
            ctx->vs_handle, stride, hex);
    if (ctx->rs[D3DRS_LIGHTING] && (ctx->fvf8 & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW) {
        /* floats as thousandths (wvsprintf has no %f) */
#define K(x) ((LONG)((x) * 1000.0f))
        const D3DMATERIAL7 *m = &ctx->mat;
        DWORD k;
        hal_log("  material diffuse %ld %ld %ld %ld ambient %ld %ld %ld emissive %ld %ld %ld; colorvertex %lu "
                "src diff/spec/amb/emis %lu/%lu/%lu/%lu normalize %lu localviewer %lu vertexblend %lu",
                K(m->dcvDiffuse.r), K(m->dcvDiffuse.g), K(m->dcvDiffuse.b), K(m->dcvDiffuse.a), K(m->dcvAmbient.r),
                K(m->dcvAmbient.g), K(m->dcvAmbient.b), K(m->dcvEmissive.r), K(m->dcvEmissive.g), K(m->dcvEmissive.b),
                ctx->rs[141], ctx->rs[145], ctx->rs[146], ctx->rs[147], ctx->rs[148], ctx->rs[143], ctx->rs[142],
                ctx->rs[151]);
        for (k = 0; k < D3D_MAX_LIGHTS; k++) {
            const D3DLIGHT7 *l = &ctx->light[k].l;
            if (!ctx->light[k].used || !ctx->light[k].on) continue;
            hal_log("  light %lu (slot %lu): type %lu diffuse %ld %ld %ld pos %ld %ld %ld dir %ld %ld %ld range %ld att %ld %ld %ld",
                    ctx->light[k].index, k, (DWORD)l->dltType, K(l->dcvDiffuse.r), K(l->dcvDiffuse.g), K(l->dcvDiffuse.b), K(l->dvPosition.x),
                    K(l->dvPosition.y), K(l->dvPosition.z), K(l->dvDirection.x), K(l->dvDirection.y),
                    K(l->dvDirection.z), l->dvRange > 2e6f ? 2000000000L : K(l->dvRange), K(l->dvAttenuation0),
                    K(l->dvAttenuation1), K(l->dvAttenuation2));
        }
#undef K
    }
    hal_log("  rs: lighting %lu fog %lu/%lu/%lu specular %lu blend %lu %lu/%lu alphatest %lu tfactor %08lx ambient %08lx",
            ctx->rs[D3DRS_LIGHTING], ctx->rs[D3DRS_FOGENABLE], ctx->rs[D3DRS_FOGTABLEMODE], ctx->rs[D3DRS_FOGVERTEXMODE],
            ctx->rs[D3DRS_SPECULARENABLE], ctx->rs[D3DRS_ALPHABLENDENABLE], ctx->rs[D3DRS_SRCBLEND],
            ctx->rs[D3DRS_DESTBLEND], ctx->rs[D3DRS_ALPHATESTENABLE], ctx->rs[D3DRS_TEXTUREFACTOR], ctx->rs[D3DRS_AMBIENT]);
    for (i = 0; i < 3; i++)
        hal_log("  stage %lu: tex %lu, color %lu(%lx,%lx) alpha %lu(%lx,%lx) tci %lx ttff %lx result %lx", i,
                ctx->tex_handle[i], ctx->ts[i][D3DTSS_COLOROP], ctx->ts[i][D3DTSS_COLORARG1], ctx->ts[i][D3DTSS_COLORARG2],
                ctx->ts[i][D3DTSS_ALPHAOP], ctx->ts[i][D3DTSS_ALPHAARG1], ctx->ts[i][D3DTSS_ALPHAARG2],
                ctx->ts[i][D3DTSS_TEXCOORDINDEX], ctx->ts[i][D3DTSS_TEXTURETRANSFORMFLAGS], ctx->ts[i][28]);
}

static DWORD n_trace8;                  /* the first DX8 draws, step by step */
static DWORD n_um8;                     /* DX8 draws from user memory, logged */

/* One DX8 draw token record. The layout's streams start at one vertex
 * index, vfirst; DRAWPRIMITIVE2, CLIPPEDTRIANGLEFAN and
 * DRAWINDEXEDPRIMITIVE2 give stream 0's start in bytes instead (off0),
 * and the other streams then start at off0 / stride 0. Indexed draws copy
 * the vertices the indices use, [lo, hi] from the base, not
 * MinIndex/NumVertices: applications pass loose ranges, and a vertex
 * outside the copy reads as (0, 0, 0, 0), w = 0, a spike across the
 * screen (3DMark2000's monks, docs/history/hardware-2026-12-13.md 2026-11-03; 2026-11-07 review). */
static void draw8(D3DCTX *ctx, DWORD op, const BYTE *rec)
{
    const D3DVLAYOUT *L = &ctx->lay8;
    const BYTE *mem[D3D_MAX_STREAMS], *vb[D3D_MAX_STREAMS], *ib = NULL;
    DWORD size[D3D_MAX_STREAMS], avail[D3D_MAX_STREAMS], s, pt, nprims, nv, istride = 0, lo = 0, hi = 0, ni = 0;
    DWORD stride0 = ctx->strm_stride[0];
    __int64 vfirst = 0, off0 = 0, total = 0;
    BOOL by_off0 = FALSE;
    if (!ctx->lay8_ok) {
        bad8(ctx, ctx->vs_handle & 1 ? "a declaration we cannot draw with" : "no FVF set", ctx->vs_handle, 0);
        return;
    }
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        mem[s] = vb[s] = NULL;
        size[s] = avail[s] = 0;
        if (!(L->streams & (1u << s))) continue;
        if (!(mem[s] = stream_mem(ctx, s, &size[s]))) { bad8(ctx, "no vertices on a stream", s, ctx->strm_handle[s]); return; }
    }
    switch (op) {
    case D3DDP2OP_DRAWPRIMITIVE: {
        const D3DHAL_DP2DRAWPRIMITIVE *d = (const D3DHAL_DP2DRAWPRIMITIVE *)rec;
        pt = d->primType; nprims = d->PrimitiveCount;
        vfirst = d->VStart;
        nv = verts_for(pt, nprims);
        break;
    }
    case D3DDP2OP_DRAWPRIMITIVE2: {
        const D3DHAL_DP2DRAWPRIMITIVE2 *d = (const D3DHAL_DP2DRAWPRIMITIVE2 *)rec;
        pt = d->primType; nprims = d->PrimitiveCount;
        off0 = d->FirstVertexOffset; by_off0 = TRUE;
        nv = verts_for(pt, nprims);
        break;
    }
    case D3DDP2OP_CLIPPEDTRIANGLEFAN: {
        const D3DHAL_CLIPPEDTRIANGLEFAN *d = (const D3DHAL_CLIPPEDTRIANGLEFAN *)rec;
        pt = D3DPT_TRIANGLEFAN; nprims = d->PrimitiveCount;
        off0 = d->FirstVertexOffset; by_off0 = TRUE;
        nv = nprims + 2;
        break;
    }
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE:
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE2: {
        DWORD ioff, isize = 0;
        istride = ctx->ib_stride;
        if (op == D3DDP2OP_DRAWINDEXEDPRIMITIVE) {
            const D3DHAL_DP2DRAWINDEXEDPRIMITIVE *d = (const D3DHAL_DP2DRAWINDEXEDPRIMITIVE *)rec;
            pt = d->primType; nprims = d->PrimitiveCount;
            vfirst = (__int64)d->BaseVertexIndex;
            ioff = d->StartIndex * istride;
        } else {
            const D3DHAL_DP2DRAWINDEXEDPRIMITIVE2 *d = (const D3DHAL_DP2DRAWINDEXEDPRIMITIVE2 *)rec;
            pt = d->primType; nprims = d->PrimitiveCount;
            off0 = d->BaseVertexOffset; by_off0 = TRUE;
            ioff = d->StartIndexOffset;
        }
        ib = buffer_of(ctx, ctx->ib_handle, &isize);
        ni = verts_for(pt, nprims);
        if (!ib || (istride != 2 && istride != 4)) { bad8(ctx, "no index buffer", ctx->ib_handle, istride); return; }
        if ((u64)ioff + (u64)ni * istride > isize) { bad8(ctx, "indices past the buffer", ioff, ni); return; }
        ib += ioff;
        index_range(ib, istride, ni, &lo, &hi);
        nv = hi - lo + 1;
        break;
    }
    default:
        return;
    }
    if (by_off0) vfirst = stride0 ? off0 / (__int64)stride0 : 0;
    else off0 = vfirst * (__int64)stride0;
    vfirst += lo;
    off0 += (__int64)lo * stride0;
    if (!nv || !verts_for(pt, nprims)) { bad8(ctx, "empty or unknown primitive", pt, nprims); return; }
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        __int64 start, bytes;
        if (!mem[s]) continue;
        start = s == 0 ? off0 : vfirst * (__int64)ctx->strm_stride[s];
        bytes = (__int64)(nv - 1) * ctx->strm_stride[s] + L->vsize[s];
        /* A stride shorter than the layout is legal in DX8 (nothing checks
         * it): the elements then read into the next vertex, and the last
         * vertex's past the buffer. CubeMap's teapot: FVF 0x112 (32 bytes)
         * over a 24-byte vertex buffer; its texture coordinates are
         * generated, so the bytes read are unused (2026-11-07). Every
         * vertex must start inside the buffer; what lies past it reads
         * as 0 (draw.c copy_streams). */
        avail[s] = size[s] == UM_SIZE_UNKNOWN ? UM_SIZE_UNKNOWN
                 : start < (__int64)size[s] ? (DWORD)((__int64)size[s] - start) : 0;
        if (ctx->strm_um & (1u << s)) {
            /* User memory (DrawPrimitiveUP / DrawIndexedPrimitiveUP) has
             * no size the HAL is told: the call's dwVertexLength is not
             * it for DX8 calls (the logged calls of every DX8 context
             * since 2026-11-07 give 10 vertices of size 32, whatever they
             * draw, also with no draw at all), and the DP2 header's
             * wPrimitiveCount counts the draw records, each with its own
             * PrimitiveCount and start (DDK D3DHAL_DP2DRAWPRIMITIVE;
             * draw8 runs once per record). The application's array holds
             * the draw's vertices at stride bytes each, so that is what is
             * read: nv vertices from start, the last only up to its stride
             * when the layout is longer (the rest reads as 0, as past a
             * vertex buffer). */
            DWORD st = ctx->strm_stride[s], last = st && st < L->vsize[s] ? st : L->vsize[s];
            avail[s] = (DWORD)((__int64)(nv - 1) * st + last);
            if (n_um8++ < 8)
                hal_log("DP2 ctx %lu: %s: stream %lu from user memory: %lu vertices from byte %ld, stride %lu, "
                        "layout %u: %lu bytes read (dwVertexLength %lu)", ctx->id, opname(op), s, nv, (long)start, st,
                        L->vsize[s], avail[s], call_um_len);
        }
        if (start < 0 || (size[s] != UM_SIZE_UNKNOWN &&
                          start + (__int64)(nv - 1) * ctx->strm_stride[s] >= (__int64)size[s])) {
            if (n_bad8 < 16)
                hal_log("DP2 ctx %lu: %s: stream %lu from byte %ld, %lu vertices of stride %lu (%lu bytes, layout %u) "
                        "past its %lu bytes (handle %lu%s), indices %lu..%lu", ctx->id, opname(op), s, (long)start, nv,
                        ctx->strm_stride[s], (DWORD)bytes, L->vsize[s], size[s], ctx->strm_handle[s],
                        ctx->strm_um & (1u << s) ? ", user memory" : "", lo, hi);
            bad8(ctx, "vertices past the buffer", s, (DWORD)start);
            return;
        }
        total += (bytes + 15) & ~(__int64)15;  /* as the ring copy aligns them (draw.c copy_streams) */
        vb[s] = mem[s] + (DWORD)start;
    }
    if (total > DRAW8_MAX_BYTES) { bad8(ctx, "draw larger than a ring segment", nv, (DWORD)total); return; }
    first_format(ctx, op, vb[0], stride0, size[0]);
    if (n_trace8 < 12)
        hal_log("DX8 draw %lu: %s, streams %x, stream 0 handle %lu%s stride %lu, %lu vertices from %08lx, shader %lx, "
                "rec %08lx %08lx %08lx", n_trace8, opname(op), L->streams, ctx->strm_handle[0],
                ctx->strm_um & 1 ? " (user memory)" : "", stride0, nv, (DWORD)vb[0], ctx->vs_handle,
                ((const DWORD *)rec)[0], ((const DWORD *)rec)[1], ((const DWORD *)rec)[2]);
    n_trace8++;
    d3d_draw8(ctx, pt, nprims, vb, ctx->strm_stride, avail, nv, ib, istride, lo);
}

static DWORD rec_size8(DWORD op)
{
    switch (op) {
    case D3DDP2OP_DRAWPRIMITIVE: return sizeof(D3DHAL_DP2DRAWPRIMITIVE);
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE: return sizeof(D3DHAL_DP2DRAWINDEXEDPRIMITIVE);
    case D3DDP2OP_CLIPPEDTRIANGLEFAN: return sizeof(D3DHAL_CLIPPEDTRIANGLEFAN);
    case D3DDP2OP_DRAWPRIMITIVE2: return sizeof(D3DHAL_DP2DRAWPRIMITIVE2);
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE2: return sizeof(D3DHAL_DP2DRAWINDEXEDPRIMITIVE2);
    }
    return 0;
}

/* SETVERTEXSHADER of a shader with code: its entry, and the constants
 * its declaration carries (D3DVSD_CONST: count vec4 from address) */
static void vs_bind(D3DCTX *ctx)
{
    const DWORD *t;
    DWORD n, i;
    ctx->vs_idx = d3dsh_find(ctx->id, D3DSH_VS, ctx->vs_handle);
    ctx->vs_serial = d3dsh_serial(ctx->vs_idx);
    if (!ctx->vs_serial) { ctx->lay8_ok = 0; return; }
    t = d3dsh_pre(ctx->vs_idx, &n);
    for (i = 0; i < n && t[i] != 0xFFFFFFFFul; i++) {
        DWORD type = t[i] >> 29;
        if (type == 4) {                /* CONSTMEM */
            DWORD cnt = (t[i] >> 25) & 0xF, addr = t[i] & 0x7F, k;
            for (k = 0; k < cnt && i + 4 * (k + 1) < n; k++)
                if (addr + k < 256) CopyMemory(ctx->vs_const[addr + k], &t[i + 1 + 4 * k], 16);
            i += 4 * cnt;
            ctx->dirty |= D3DDIRTY_VSCONST;
        } else if (type == 5) i += (t[i] >> 24) & 0x1F;
    }
}

static DWORD n_note8;                   /* DX8 tokens we accept without acting, logged */
static void note8(D3DCTX *ctx, const char *what, DWORD a, DWORD b)
{
    if (n_note8++ < 32) hal_log("DP2 ctx %lu: %s (%lx, %lx)", ctx->id, what, a, b);
}

static void execute8(const D3DHAL_DP2COMMAND *c, D3DCTX *ctx)
{
    const BYTE *p = (const BYTE *)(c + 1);
    DWORD n = c->wStateCount, i;
    switch (c->bCommand) {
    case D3DDP2OP_SETVERTEXSHADER:
        if (!n) break;
        ctx->vs_handle = ((const D3DHAL_DP2VERTEXSHADER *)p)[n - 1].dwHandle;
        ctx->fvf8 = 0;
        ctx->lay8_ok = 0;
        ctx->vs_serial = 0;
        if (!(ctx->vs_handle & 1)) {
            ctx->fvf8 = ctx->vs_handle;
            d3d_parse_fvf(ctx->fvf8, &ctx->lay8);
            ctx->lay8_ok = ctx->lay8.pos.present;
        } else {
            int k = decl_find(ctx->id, ctx->vs_handle);
            if (k >= 0 && decl8[k].ok) {
                ctx->lay8 = decl8[k].lay;
                ctx->lay8_ok = 1;
                if (ctx->lay8.vreg_mask) vs_bind(ctx);
            } else note8(ctx, k < 0 ? "SETVERTEXSHADER: no such declaration" : "SETVERTEXSHADER: a declaration we cannot draw with",
                         ctx->vs_handle, 0);
        }
        break;
    case D3DDP2OP_SETSTREAMSOURCE:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2SETSTREAMSOURCE *q = (const D3DHAL_DP2SETSTREAMSOURCE *)p + i;
            if (n_trace8 < 12) hal_log("SETSTREAMSOURCE stream %lu handle %lu stride %lu", q->dwStream, q->dwVBHandle, q->dwStride);
            if (q->dwStream < D3D_MAX_STREAMS) {
                ctx->strm_handle[q->dwStream] = q->dwVBHandle;
                ctx->strm_stride[q->dwStream] = q->dwStride;
                ctx->strm_um &= (WORD)~(1u << q->dwStream);
            } else note8(ctx, "SETSTREAMSOURCE on a stream above 15", q->dwStream, q->dwVBHandle);
        }
        break;
    case D3DDP2OP_SETSTREAMSOURCEUM:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2SETSTREAMSOURCEUM *q = (const D3DHAL_DP2SETSTREAMSOURCEUM *)p + i;
            if (q->dwStream < D3D_MAX_STREAMS) {
                ctx->strm_handle[q->dwStream] = 0;
                ctx->strm_stride[q->dwStream] = q->dwStride;
                ctx->strm_um |= (WORD)(1u << q->dwStream);
            } else note8(ctx, "SETSTREAMSOURCEUM on a stream above 15", q->dwStream, 0);
        }
        break;
    case D3DDP2OP_SETINDICES:
        if (!n) break;
        ctx->ib_handle = ((const D3DHAL_DP2SETINDICES *)p)[n - 1].dwVBHandle;
        ctx->ib_stride = ((const D3DHAL_DP2SETINDICES *)p)[n - 1].dwStride;
        break;
    case D3DDP2OP_DRAWPRIMITIVE:
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE:
    case D3DDP2OP_CLIPPEDTRIANGLEFAN:
    case D3DDP2OP_DRAWPRIMITIVE2:
    case D3DDP2OP_DRAWINDEXEDPRIMITIVE2:
        for (i = 0; i < c->wPrimitiveCount; i++) draw8(ctx, c->bCommand, p + i * rec_size8(c->bCommand));
        break;
    case D3DDP2OP_MULTIPLYTRANSFORM:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2MULTIPLYTRANSFORM *t = (const D3DHAL_DP2MULTIPLYTRANSFORM *)p + i;
            tnl_multiply_transform(ctx, (DWORD)t->xfrmType, &t->matrix);
        }
        break;
    case D3DDP2OP_BUFFERBLT:
        d3d_draw_flush(ctx);            /* draws before it read the old contents */
        d3d_vtx_forget();               /* and later ones the new: no copy made before it serves them */
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2BUFFERBLT *b = (const D3DHAL_DP2BUFFERBLT *)p + i;
            DWORD ds = 0, ss = 0;
            BYTE *dst = (BYTE *)buffer_of(ctx, b->dwDDDestSurface, &ds);
            const BYTE *src = buffer_of(ctx, b->dwDDSrcSurface, &ss);
            if (dst && src && (u64)b->rSrc.Offset + b->rSrc.Size <= ss && (u64)b->dwOffset + b->rSrc.Size <= ds) {
                PROF_PUSH(PC_CPUCOPY);
                PROF_BYTES(PB_CPUCOPY, b->rSrc.Size);
                CopyMemory(dst + b->dwOffset, src + b->rSrc.Offset, b->rSrc.Size);
                PROF_POP(PC_CPUCOPY);
            } else note8(ctx, "BUFFERBLT outside the buffers", b->dwDDDestSurface, b->dwDDSrcSurface);
        }
        break;
    case D3DDP2OP_SETPIXELSHADER:
        if (!n) break;
        ctx->ps_handle = ((const D3DHAL_DP2PIXELSHADER *)p)[n - 1].dwHandle;
        ctx->ps_serial = 0;
        if (ctx->ps_handle) {
            ctx->ps_idx = d3dsh_find(ctx->id, D3DSH_PS, ctx->ps_handle);
            ctx->ps_serial = d3dsh_serial(ctx->ps_idx);
            /* a handle we do not have: its draws are skipped (as with a
             * pixel shader that does not compile) rather than drawn with
             * fixed function */
            if (!ctx->ps_serial) { note8(ctx, "SETPIXELSHADER: no such shader", ctx->ps_handle, 0); ctx->ps_serial = ~0ul; }
        }
        ctx->dirty |= D3DDIRTY_PSCONST;
        break;
    case D3DDP2OP_SETVERTEXSHADERCONST:
    case D3DDP2OP_SETPIXELSHADERCONST:
        for (i = 0; i < n; i++) {           /* each record followed by its constants */
            const D3DHAL_DP2SETVERTEXSHADERCONST *k = (const D3DHAL_DP2SETVERTEXSHADERCONST *)p;
            DWORD max = c->bCommand == D3DDP2OP_SETVERTEXSHADERCONST ? 256 : 8, r = k->dwRegister, m = k->dwCount;
            float (*dst)[4] = c->bCommand == D3DDP2OP_SETVERTEXSHADERCONST ? ctx->vs_const : ctx->ps_const;
            if (r < max) CopyMemory(dst[r], k + 1, (m < max - r ? m : max - r) * 16);
            if (r >= max || m > max - r) note8(ctx, "shader constants past the last register", r, m);
            p += sizeof *k + m * 16;
        }
        ctx->dirty |= c->bCommand == D3DDP2OP_SETVERTEXSHADERCONST ? D3DDIRTY_VSCONST : D3DDIRTY_PSCONST;
        break;
    case D3DDP2OP_CREATEPIXELSHADER:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2CREATEPIXELSHADER *v = (const D3DHAL_DP2CREATEPIXELSHADER *)p;
            if (!d3dsh_create(ctx->id, D3DSH_PS, v->dwHandle, NULL, 0, (const DWORD *)(v + 1), v->dwCodeSize / 4))
                note8(ctx, "CREATEPIXELSHADER: no room", v->dwHandle, v->dwCodeSize);
            else if (n_psh_log++ < 32) {
                hal_log("DP2 ctx %lu: pixel shader %lx, %lu bytes, version %08lx", ctx->id, v->dwHandle, v->dwCodeSize,
                        v->dwCodeSize >= 4 ? *(const DWORD *)(v + 1) : 0);
                log_tokens("ps", (const DWORD *)(v + 1), v->dwCodeSize / 4);
            }
            p += sizeof *v + v->dwCodeSize;
        }
        break;
    case D3DDP2OP_DELETEPIXELSHADER:
        for (i = 0; i < n; i++) {
            DWORD h = ((const D3DHAL_DP2PIXELSHADER *)p)[i].dwHandle;
            d3dsh_delete(ctx->id, D3DSH_PS, h);
            /* the bound one: back to fixed function, as Wine's d3d8 */
            if (h == ctx->ps_handle) { ctx->ps_handle = ctx->ps_serial = 0; ctx->dirty |= D3DDIRTY_PSCONST; }
        }
        break;
    case D3DDP2OP_CREATEVERTEXSHADER:
        for (i = 0; i < n; i++) {           /* each record followed by its declaration and code */
            const D3DHAL_DP2CREATEVERTEXSHADER *v = (const D3DHAL_DP2CREATEVERTEXSHADER *)p;
            decl_create(ctx, v);
            p += sizeof *v + v->dwDeclSize + v->dwCodeSize;
        }
        break;
    case D3DDP2OP_DELETEVERTEXSHADER:
        for (i = 0; i < n; i++) {
            int k = decl_find(ctx->id, ((const D3DHAL_DP2VERTEXSHADER *)p)[i].dwHandle);
            if (k >= 0) decl8[k].ctx = 0;
            d3dsh_delete(ctx->id, D3DSH_VS, ((const D3DHAL_DP2VERTEXSHADER *)p)[i].dwHandle);
            if (((const D3DHAL_DP2VERTEXSHADER *)p)[i].dwHandle == ctx->vs_handle) {
                ctx->vs_serial = 0;
                ctx->lay8_ok = 0;
            }
        }
        break;
    case D3DDP2OP_DRAWRECTPATCH:
    case D3DDP2OP_DRAWTRIPATCH:
        note8(ctx, opname(c->bCommand), c->bCommand, n);
        break;
    default:                            /* ADDDIRTYRECT/BOX: nothing to do */
        break;
    }
}


static DWORD n_short;                /* DP2 calls whose draws reach past dwVertexLength, logged */

/* what D1 does with a token: targets and clears */
static void execute(const D3DHAL_DP2COMMAND *c, D3DCTX *ctx)
{
    const BYTE *p = (const BYTE *)(c + 1);
    switch (c->bCommand) {
    case D3DDP2OP_SETRENDERTARGET: {
        const D3DHAL_DP2SETRENDERTARGET *r = (const D3DHAL_DP2SETRENDERTARGET *)p + (c->wStateCount - 1);
        LPDDRAWI_DDRAWSURFACE_LCL rt, z;
        if (!c->wStateCount) break;
        d3d_draw_flush(ctx);            /* draws before the switch are the old target's (fences, shadow) */
        d3dtex_gpu_written();           /* the old target may be sampled next (render to texture) */
        rt = d3d_surface(ctx->ddlcl, r->hRenderTarget);
        z = r->hZBuffer ? d3d_surface(ctx->ddlcl, r->hZBuffer) : NULL;
        if (rt) {
            ctx->rt = rt;
            ctx->rt_handle = r->hRenderTarget;
        } else if (n_unknown_rt++ < 8)
            hal_log("SETRENDERTARGET: no surface for handle %lu (dd local %08lx): drawing stays on handle %lu",
                    r->hRenderTarget, (DWORD)ctx->ddlcl, ctx->rt_handle);
        if (r->hZBuffer && !z && n_unknown_rt++ < 8)
            hal_log("SETRENDERTARGET: no surface for Z handle %lu", r->hZBuffer);
        ctx->z = z;
        ctx->z_handle = r->hZBuffer;
        break;
    }
    case D3DDP2OP_CLEAR: {
        const D3DHAL_DP2CLEAR *k = (const D3DHAL_DP2CLEAR *)p;
        d3d_draw_flush(ctx);            /* draws before the clear go first */
        d3dhw_clear(ctx, k->dwFlags, k->dwFillColor, k->dvFillDepth, k->dwFillStencil, k->Rects, c->wStateCount);
        break;
    }
    case D3DDP2OP_RENDERSTATE: {
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) {
            const D3DHAL_DP2RENDERSTATE *r = (const D3DHAL_DP2RENDERSTATE *)p + i;
            d3d_set_rs(ctx, (DWORD)r->RenderState, r->dwState);
        }
        break;
    }
    case D3DDP2OP_TEXTURESTAGESTATE: {
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) {
            const D3DHAL_DP2TEXTURESTAGESTATE *t = (const D3DHAL_DP2TEXTURESTAGESTATE *)p + i;
            d3d_set_tss(ctx, t->wStage, t->TSState, t->dwValue);
        }
        break;
    }
    case D3DDP2OP_TEXBLT: {
        DWORD i;
        d3d_draw_flush(ctx);            /* draws before it sample the old texels */
        PROF_PUSH(PC_CPUCOPY);
        for (i = 0; i < c->wStateCount; i++) d3dtex_blt(ctx, (const D3DHAL_DP2TEXBLT *)p + i);
        PROF_POP(PC_CPUCOPY);
        break;
    }
    case D3DDP2OP_VOLUMEBLT: {
        DWORD i;
        d3d_draw_flush(ctx);
        PROF_PUSH(PC_CPUCOPY);
        for (i = 0; i < c->wStateCount; i++) d3dtex_volume_blt(ctx, (const D3DHAL_DP2VOLUMEBLT *)p + i);
        PROF_POP(PC_CPUCOPY);
        break;
    }
    case D3DDP2OP_VIEWPORTINFO: {
        const D3DHAL_DP2VIEWPORTINFO *v = (const D3DHAL_DP2VIEWPORTINFO *)p + (c->wStateCount ? c->wStateCount - 1 : 0);
        ctx->vx = v->dwX;
        ctx->vy = v->dwY;
        ctx->vw = v->dwWidth;
        ctx->vh = v->dwHeight;
        ctx->dirty |= D3DDIRTY_VIEWPORT;
        break;
    }
    case D3DDP2OP_SETTRANSFORM: {
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) {
            const D3DHAL_DP2SETTRANSFORM *t = (const D3DHAL_DP2SETTRANSFORM *)p + i;
            tnl_set_transform(ctx, (DWORD)t->xfrmType, &t->matrix);
        }
        break;
    }
    case D3DDP2OP_CREATELIGHT: {
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) tnl_create_light(ctx, ((const D3DHAL_DP2CREATELIGHT *)p + i)->dwIndex);
        break;
    }
    case D3DDP2OP_SETLIGHT: {
        const BYTE *q = p;              /* the token's extent was checked (token_end) */
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) {
            const D3DHAL_DP2SETLIGHT *l = (const D3DHAL_DP2SETLIGHT *)q;
            q += sizeof *l;
            tnl_set_light(ctx, l->dwIndex, l->dwDataType,
                          l->dwDataType == D3DHAL_SETLIGHT_DATA ? (const D3DLIGHT7 *)q : NULL);
            if (l->dwDataType == D3DHAL_SETLIGHT_DATA) q += sizeof(D3DLIGHT7);
        }
        break;
    }
    case D3DDP2OP_SETCLIPPLANE: {
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) {
            const D3DHAL_DP2SETCLIPPLANE *cp = (const D3DHAL_DP2SETCLIPPLANE *)p + i;
            tnl_set_clip_plane(ctx, cp->dwIndex, cp->plane);
        }
        break;
    }
    case D3DDP2OP_SETMATERIAL:
        if (c->wStateCount) tnl_set_material(ctx, (const D3DMATERIAL7 *)p + (c->wStateCount - 1));
        break;
    case D3DDP2OP_WINFO: {
        const D3DHAL_DP2WINFO *w = (const D3DHAL_DP2WINFO *)p + (c->wStateCount ? c->wStateCount - 1 : 0);
        if (w->dvWNear != ctx->wnear || w->dvWFar != ctx->wfar)
            D3D_LOG("  ctx %lu: WINFO w %ld .. %ld (/1000)", ctx->id, (long)(w->dvWNear * 1000.0f),
                    (long)(w->dvWFar * 1000.0f));
        ctx->wnear = w->dvWNear;
        ctx->wfar = w->dvWFar;
        ctx->dirty |= D3DDIRTY_VSCONST;
        break;
    }
    case D3DDP2OP_SETPALETTE: {         /* P8 textures (pal.c) */
        DWORD i;
        for (i = 0; i < c->wStateCount; i++) d3dpal_set(ctx, (const D3DHAL_DP2SETPALETTE *)p + i);
        break;
    }
    case D3DDP2OP_UPDATEPALETTE:
        d3dpal_update(ctx, (const D3DHAL_DP2UPDATEPALETTE *)p);
        break;
    case D3DDP2OP_ZRANGE: {
        const D3DHAL_DP2ZRANGE *z = (const D3DHAL_DP2ZRANGE *)p + (c->wStateCount ? c->wStateCount - 1 : 0);
        ctx->zmin = z->dvMinZ;
        ctx->zmax = z->dvMaxZ;
        ctx->dirty |= D3DDIRTY_VIEWPORT;
        break;
    }
    default:
        if (is_draw(c->bCommand)) d3d_draw_token(ctx, c);
        else if (c->bCommand >= D3DDP2OP_CREATEVERTEXSHADER && c->bCommand <= D3DDP2OP_ADDDIRTYBOX) execute8(c, ctx);
        break;
    }
}

/* ------------------------------------------------ state blocks (STATESET) */

/* The runtime hands state blocks to the driver (STATESET; 2026-11-07:
 * OptimizedMesh sent 116446 in one context, CD3DFont's capture and two
 * applies per DrawText; ignored, the font's alpha test and blending
 * stayed on and the mesh, lit with material alpha 0, vanished). Between
 * BEGIN and END the state tokens are recorded, not executed (as vmhal9x);
 * a block keeps them as the raw DP2 tokens, EXECUTE replays them through
 * execute(), CAPTURE rewrites their values from the context's current
 * state. CREATE (pure devices only) is not supported yet: logged, the
 * block stays empty. The blocks live in one arena in the shared data
 * (d3d/sb.h, compacted when full). Each context records into its own
 * block (ctx->sb_rec), any number at once: a block that is not at the
 * arena top when it grows moves there (item 11 step 7; until 2026-11-14
 * one recording at a time across every process, and a second context's
 * BEGIN was refused, its tokens executed instead). */
#define SB_ARENA (1ul << 20)
static BYTE sb_mem[SB_ARENA];
static struct sb_arena sba = { .mem = sb_mem, .size = SB_ARENA };
static DWORD n_sb_log;

static void sb_log(D3DCTX *ctx, const char *what, DWORD a, DWORD b)
{
    if (n_sb_log++ < 24) hal_log("DP2 ctx %lu: state block: %s (%lu, %lu)", ctx->id, what, a, b);
}

static void sb_forget(DWORD ctx_id)
{
    sb_forget_ctx(&sba, ctx_id);
}

void d3d_decl_count(DWORD ctx_id, DWORD *decls, DWORD *sbs)
{
    DWORD i;
    for (i = 0; i < MAX_DECL8; i++)
        if (decl8[i].ctx == ctx_id) (*decls)++;
    for (i = 0; i < SB_MAX; i++)
        if (sba.e[i].live && sba.e[i].ctx == ctx_id) (*sbs)++;
}

/* Item 12: a DrawPrimitives2 of the context faulted while it recorded:
 * the block's last token may be half appended, and the END was in the
 * faulted batch (the D3D8 runtime sends a block whole,
 * docs/ddi/runtime.md section 5): the block is broken (EXECUTE and CAPTURE skip nothing, it is just
 * incomplete; sb.h) and the recording ends. */
void d3d_sb_fault(D3DCTX *ctx)
{
    int i = (int)ctx->sb_rec - 1;
    if (!ctx->sb_rec) return;
    if (i >= 0 && i < SB_MAX) sba.e[i].broken = 1;
    hal_log("FAULT: context %lu: the recording of state block %lu marked broken and ended", ctx->id,
            i >= 0 && i < SB_MAX ? sba.e[i].handle : 0);
    ctx->sb_rec = 0;
}

/* the context's block of that handle goes (its recording ends with it) */
static void sb_drop(D3DCTX *ctx, DWORD handle)
{
    int i = sb_find(&sba, ctx->id, handle);
    if (i < 0) return;
    if (ctx->sb_rec && (int)ctx->sb_rec - 1 == i) ctx->sb_rec = 0;
    sb_delete(&sba, i);
}

/* The tokens a recording takes. Not MULTIPLYTRANSFORM: D3D8 does not
 * record IDirect3DDevice8::MultiplyTransform, it changes the device's
 * transform at once even between BeginStateBlock and EndStateBlock (Wine
 * d3d8 tests/device.c test_multiply_transform, written against Windows:
 * after Capture, SetTransform and Apply the transform is the one set; the
 * card 2026-11-10: a block of MultiplyTransform(WORLD) moved the next
 * draw at once and applying it changed nothing). The DX8.1 runtime sends
 * it outside the recording anyway; should one arrive inside, it executes.
 * (Recorded as a multiply until 2026-11-10, then for a day as its
 * product: both wrong.) */
static BOOL sb_records(DWORD op)
{
    switch (op) {
    case D3DDP2OP_RENDERSTATE: case D3DDP2OP_TEXTURESTAGESTATE: case D3DDP2OP_VIEWPORTINFO: case D3DDP2OP_WINFO:
    case D3DDP2OP_ZRANGE: case D3DDP2OP_SETMATERIAL: case D3DDP2OP_SETLIGHT: case D3DDP2OP_CREATELIGHT:
    case D3DDP2OP_SETTRANSFORM: case D3DDP2OP_SETCLIPPLANE:
    case D3DDP2OP_SETVERTEXSHADER: case D3DDP2OP_SETPIXELSHADER: case D3DDP2OP_SETVERTEXSHADERCONST:
    case D3DDP2OP_SETPIXELSHADERCONST: case D3DDP2OP_SETSTREAMSOURCE: case D3DDP2OP_SETINDICES:
        return TRUE;
    }
    return FALSE;
}

/* a token [c, end) while ctx records: into the block; TRUE if taken */
static BOOL sb_record(D3DCTX *ctx, const D3DHAL_DP2COMMAND *c, const BYTE *end)
{
    int i = (int)ctx->sb_rec - 1;
    DWORD n = (DWORD)(end - (const BYTE *)c);
    if (!sb_records(c->bCommand)) return FALSE;
    if (c->bCommand == D3DDP2OP_CREATELIGHT) execute(c, ctx);     /* making a light is not state */
    if (i < 0 || i >= SB_MAX || !sba.e[i].live || sba.e[i].ctx != ctx->id || sba.e[i].broken) return TRUE;
    if (!sb_append(&sba, i, c, n)) sb_log(ctx, "arena full, block incomplete", sba.e[i].handle, sba.e[i].len);
    return TRUE;
}

/* the block's recorded values replaced by the context's current ones */
static void sb_capture(D3DCTX *ctx, int b)
{
    BYTE *p = sba.mem + sba.e[b].off, *end = p + sba.e[b].len;
    while (p + sizeof(D3DHAL_DP2COMMAND) <= end) {
        D3DHAL_DP2COMMAND *c = (D3DHAL_DP2COMMAND *)p;
        BYTE *q = (BYTE *)(c + 1), *next = (BYTE *)token_end(c, end, 0);
        DWORD i, n = c->wStateCount;
        if (!next || next > end) break;
        switch (c->bCommand) {
        case D3DDP2OP_RENDERSTATE:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2RENDERSTATE *r = (D3DHAL_DP2RENDERSTATE *)q + i;
                if ((DWORD)r->RenderState < 256) r->dwState = ctx->rs[r->RenderState];
            }
            break;
        case D3DDP2OP_TEXTURESTAGESTATE:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2TEXTURESTAGESTATE *t = (D3DHAL_DP2TEXTURESTAGESTATE *)q + i;
                if (t->wStage >= FF_MAX_STAGES || t->TSState >= 32) continue;
                t->dwValue = t->TSState == D3DTSS_TEXTUREMAP ? ctx->tex_handle[t->wStage]
                           : t->TSState == D3DTSS_ADDRESS ? ctx->ts_raw[t->wStage][D3DTSS_ADDRESSU]  /* DX7's U+V */
                           : ctx->ts_raw[t->wStage][t->TSState];
            }
            break;
        case D3DDP2OP_VIEWPORTINFO:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2VIEWPORTINFO *v = (D3DHAL_DP2VIEWPORTINFO *)q + i;
                v->dwX = ctx->vx; v->dwY = ctx->vy; v->dwWidth = ctx->vw; v->dwHeight = ctx->vh;
            }
            break;
        case D3DDP2OP_ZRANGE:
            for (i = 0; i < n; i++) {
                ((D3DHAL_DP2ZRANGE *)q + i)->dvMinZ = ctx->zmin;
                ((D3DHAL_DP2ZRANGE *)q + i)->dvMaxZ = ctx->zmax;
            }
            break;
        case D3DDP2OP_SETMATERIAL:
            for (i = 0; i < n; i++) *((D3DMATERIAL7 *)q + i) = ctx->mat;
            break;
        case D3DDP2OP_SETTRANSFORM:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2SETTRANSFORM *t = (D3DHAL_DP2SETTRANSFORM *)q + i;
                const D3DMATRIX *m = tnl_transform(ctx, (DWORD)t->xfrmType);
                if (m) t->matrix = *m;
            }
            break;
        case D3DDP2OP_SETLIGHT:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2SETLIGHT *l = (D3DHAL_DP2SETLIGHT *)q;
                BYTE on;
                D3DLIGHT7 data;
                BOOL known = tnl_light_get(ctx, l->dwIndex, &on, &data);
                q += sizeof *l;
                if (l->dwDataType == D3DHAL_SETLIGHT_DATA) {
                    if (known) *(D3DLIGHT7 *)q = data;
                    q += sizeof(D3DLIGHT7);
                } else if (known)
                    l->dwDataType = on ? D3DHAL_SETLIGHT_ENABLE : D3DHAL_SETLIGHT_DISABLE;
            }
            break;
        case D3DDP2OP_SETCLIPPLANE:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2SETCLIPPLANE *cp = (D3DHAL_DP2SETCLIPPLANE *)q + i;
                if (cp->dwIndex < 8) CopyMemory(cp->plane, ctx->clipplane[cp->dwIndex], sizeof cp->plane);
            }
            break;
        case D3DDP2OP_SETVERTEXSHADER:
            for (i = 0; i < n; i++) ((D3DHAL_DP2VERTEXSHADER *)q + i)->dwHandle = ctx->vs_handle;
            break;
        case D3DDP2OP_SETSTREAMSOURCE:
            for (i = 0; i < n; i++) {
                D3DHAL_DP2SETSTREAMSOURCE *s = (D3DHAL_DP2SETSTREAMSOURCE *)q + i;
                /* a stream now on user memory has no handle to capture */
                if (s->dwStream < D3D_MAX_STREAMS && !(ctx->strm_um & (1u << s->dwStream))) {
                    s->dwVBHandle = ctx->strm_handle[s->dwStream];
                    s->dwStride = ctx->strm_stride[s->dwStream];
                }
            }
            break;
        case D3DDP2OP_SETINDICES:
            for (i = 0; i < n; i++) {
                ((D3DHAL_DP2SETINDICES *)q + i)->dwVBHandle = ctx->ib_handle;
                ((D3DHAL_DP2SETINDICES *)q + i)->dwStride = ctx->ib_stride;
            }
            break;
        case D3DDP2OP_SETPIXELSHADER:
            for (i = 0; i < n; i++) ((D3DHAL_DP2PIXELSHADER *)q + i)->dwHandle = ctx->ps_handle;
            break;
        case D3DDP2OP_SETVERTEXSHADERCONST:
        case D3DDP2OP_SETPIXELSHADERCONST: {
            BYTE *r = (BYTE *)q;
            DWORD max = c->bCommand == D3DDP2OP_SETVERTEXSHADERCONST ? 256 : 8;
            float (*src)[4] = c->bCommand == D3DDP2OP_SETVERTEXSHADERCONST ? ctx->vs_const : ctx->ps_const;
            for (i = 0; i < n && r + sizeof(D3DHAL_DP2SETVERTEXSHADERCONST) <= next; i++) {
                D3DHAL_DP2SETVERTEXSHADERCONST *k = (D3DHAL_DP2SETVERTEXSHADERCONST *)r;
                if (k->dwRegister < max && k->dwCount <= max - k->dwRegister &&
                    r + sizeof *k + k->dwCount * 16 <= next)
                    CopyMemory(k + 1, src[k->dwRegister], k->dwCount * 16);
                r += sizeof *k + k->dwCount * 16;
            }
            break;
        }
        case D3DDP2OP_WINFO:
            for (i = 0; i < n; i++) {
                ((D3DHAL_DP2WINFO *)q + i)->dvWNear = ctx->wnear;
                ((D3DHAL_DP2WINFO *)q + i)->dvWFar = ctx->wfar;
            }
            break;
        default:
            break;
        }
        p = next;
    }
}

static void sb_execute(D3DCTX *ctx, int b)
{
    const BYTE *p = sba.mem + sba.e[b].off, *end = p + sba.e[b].len;
    while (p + sizeof(D3DHAL_DP2COMMAND) <= end) {
        const D3DHAL_DP2COMMAND *c = (const D3DHAL_DP2COMMAND *)p;
        const BYTE *next = token_end(c, end, 0);
        if (!next || next > end) break;
        execute(c, ctx);
        p = next;
    }
}

static void stateset(D3DCTX *ctx, const D3DHAL_DP2COMMAND *c)
{
    const D3DHAL_DP2STATESET *s = (const D3DHAL_DP2STATESET *)(c + 1);
    DWORD k;
    for (k = 0; k < c->wStateCount; k++, s++) {
        int i;
        switch (s->dwOperation) {
        case D3DHAL_STATESETBEGIN:
            sb_drop(ctx, s->dwParam);
            if (ctx->sb_rec) {
                sb_log(ctx, "BEGIN while recording; ignored", s->dwParam, sba.e[ctx->sb_rec - 1].handle);
                break;
            }
            if ((i = sb_begin(&sba, ctx->id, s->dwParam)) < 0) { sb_log(ctx, "no free entry", s->dwParam, SB_MAX); break; }
            ctx->sb_rec = (DWORD)i + 1;
            break;
        case D3DHAL_STATESETEND:
            if (ctx->sb_rec) sb_log(ctx, "recorded (handle, bytes)", sba.e[ctx->sb_rec - 1].handle, sba.e[ctx->sb_rec - 1].len);
            ctx->sb_rec = 0;
            break;
        case D3DHAL_STATESETDELETE:
            sb_drop(ctx, s->dwParam);
            break;
        case D3DHAL_STATESETEXECUTE:
            if ((i = sb_find(&sba, ctx->id, s->dwParam)) >= 0) sb_execute(ctx, i);
            else sb_log(ctx, "EXECUTE of an unknown block", s->dwParam, 0);
            break;
        case D3DHAL_STATESETCAPTURE:
            if ((i = sb_find(&sba, ctx->id, s->dwParam)) >= 0) sb_capture(ctx, i);
            else sb_log(ctx, "CAPTURE of an unknown block", s->dwParam, 0);
            break;
        default:                        /* CREATE (pure device) */
            sb_log(ctx, "operation not supported (CREATE: pure device)", s->dwOperation, s->dwParam);
            break;
        }
    }
}

static DWORD DrawPrimitives2_32_body(LPD3DHAL_DRAWPRIMITIVES2DATA d);
HAL_ENTRY(, DrawPrimitives2_32, LPD3DHAL_DRAWPRIMITIVES2DATA, "DrawPrimitives2", 25, HAL_FAULT_DP2)
static DWORD DrawPrimitives2_32_in(LPD3DHAL_DRAWPRIMITIVES2DATA d, DWORD *save)
{
    DWORD r;
    hal_enter("DrawPrimitives2", save);
    PROF_ENTRY(PE_DP2);
    PROF_COUNT(PK_DP2, 1);
    r = DrawPrimitives2_32_body(d);
    hal_leave(save);
    return r;
}

static DWORD n_unparsed;               /* unparsed tokens logged */

static DWORD DrawPrimitives2_32_body(LPD3DHAL_DRAWPRIMITIVES2DATA d)
{
    D3DCTX *ctx = ctx_of(d->dwhContext);
    const BYTE *cmd, *base, *start, *end, *next;
    DWORD stride;
    if (!ctx) {
        d->ddrval = D3DHAL_CONTEXT_BAD;
        d->dwErrorOffset = 0;
        return DDHAL_DRIVER_HANDLED;
    }
    stride = d->dwVertexSize;
    if (!d->lpDDCommands || !d->lpDDCommands->lpGbl->fpVidMem) {
        d->ddrval = DDERR_INVALIDPARAMS;
        d->dwErrorOffset = 0;
        return DDHAL_DRIVER_HANDLED;
    }
    base = (const BYTE *)d->lpDDCommands->lpGbl->fpVidMem;
    start = base + d->dwCommandOffset;
    end = start + d->dwCommandLength;
    ctx->dp2_calls++;
    {
        /* the vertices the call's primitive tokens index */
        const BYTE *vb = (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? (const BYTE *)d->lpVertices
                         : d->lpDDVertex ? (const BYTE *)d->lpDDVertex->lpGbl->fpVidMem : NULL;
        DWORD count = d->dwVertexLength, lo, need, avail = count;
        BOOL all;
        need = vertices_used(start, end, stride, &lo, &all);
        if (need > count) {
            /* a vertex buffer surface: as far as it goes (the GPU of a
             * driver that binds the whole buffer reads them too); user
             * memory: only what the runtime said, reading on could fault */
            if (!(d->dwFlags & D3DHALDP2_USERMEMVERTICES) && d->lpDDVertex && stride) {
                DWORD whole = d->lpDDVertex->lpGbl->dwLinearSize / stride;
                avail = whole > d->dwVertexOffset ? whole - d->dwVertexOffset : 0;
                if (avail < count) avail = count;
            }
            if (n_short++ < 16)
                hal_log("DP2 ctx %lu call %lu: draws reference %lu vertices, the call gives %lu (%s; %lu used)",
                        ctx->id, ctx->dp2_calls, need, count,
                        (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? "user memory" : "vertex buffer",
                        need < avail ? need : avail);
            count = need < avail ? need : avail;
        } else if (all) {
            /* only the vertices the tokens use, from the lowest to the
             * highest: the DX6 runtime hands over its whole vertex buffer
             * (32768 vertices) with every call while the tokens draw a
             * few hundred of them, and copying all of it held Uplink
             * near 27 frames a second (hal32/design.md 16, "The vertex
             * ring") */
            if (count) count = need ? need : 1;   /* IMM tokens only: one vertex for the layout */
        }
        if (!all || lo >= count) lo = 0;
        d3d_vertices(ctx, vb ? vb + d->dwVertexOffset : NULL, stride, d->dwVertexType, lo, count);
        /* D7: SETSTREAMSOURCEUM's vertices are this call's user memory */
        call_um = (d->dwFlags & D3DHALDP2_USERMEMVERTICES) && d->lpVertices ? (const BYTE *)d->lpVertices + d->dwVertexOffset
                                                                          : NULL;
        call_um_len = d->dwVertexLength;
    }
    if (ctx->dp2_calls <= 8 || (ctx->dp2_calls & 1023) == 0)
        D3D_LOG("DP2 ctx %lu call %lu: flags %lx, FVF %lx, vertex size %lu, commands %lu bytes at %lu, vertices %lu..+%lu (%s)",
                ctx->id, ctx->dp2_calls, d->dwFlags, d->dwVertexType, stride, d->dwCommandLength, d->dwCommandOffset, d->dwVertexOffset,
                d->dwVertexLength, (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? "user memory" : "surface");
    for (cmd = start; cmd + sizeof(D3DHAL_DP2COMMAND) <= end; cmd = next) {
        const D3DHAL_DP2COMMAND *c = (const D3DHAL_DP2COMMAND *)cmd;
        if (c->bCommand == D3DOP_EXIT) {
            /* an execute buffer's end (IDirect3DDevice, design.md section
             * 24): the runtime hands its instructions over as they are and
             * its parser refuses EXIT; what follows is not drawn */
            if (first(seen_op, D3DOP_EXIT, 128))
                D3D_LOG("  ctx %lu: EXIT (11) at %lu of %lu: the execute buffer ends (flags %lx)", ctx->id,
                        (DWORD)(cmd - start), d->dwCommandLength, d->dwFlags);
            break;
        }
        next = token_end(c, end, stride);
        if (!next) {
            PFND3DPARSEUNKNOWNCOMMAND fn = d3d_parse_unknown();
            LPVOID resume = NULL;
            HRESULT hr;
            if (first(seen_op, c->bCommand, 128)) D3D_LOG("  ctx %lu: token %u to the runtime's parser", ctx->id, c->bCommand);
            hr = fn ? fn((LPVOID)cmd, &resume) : D3DERR_COMMAND_UNPARSED;
            if (hr != DD_OK || !resume) {
                /* the offset from the surface's start, dwCommandOffset
                 * included: the runtime's execute path does the
                 * instruction there and calls again after it (design.md
                 * section 24) */
                if (n_unparsed++ < 64)
                    hal_log("DP2 ctx %lu: token %u at %lu of %lu (+%lu) unparsed (%08lx)%s", ctx->id, c->bCommand,
                            (DWORD)(cmd - start), d->dwCommandLength, d->dwCommandOffset, (DWORD)hr,
                            (d->dwFlags & D3DHALDP2_EXECUTEBUFFER) ? ": an execute buffer's, back to the runtime" : "");
                d3d_draw_flush(ctx);
                d->ddrval = hr != DD_OK ? hr : D3DERR_COMMAND_UNPARSED;
                d->dwErrorOffset = (DWORD)(cmd - base);
                return DDHAL_DRIVER_HANDLED;
            }
            next = (const BYTE *)resume;
            continue;
        }
        if (next > end) {
            hal_log("DP2 ctx %lu: token %s (%u) count %u overruns the buffer by %lu", ctx->id, opname(c->bCommand),
                    c->bCommand, c->wPrimitiveCount, (DWORD)(next - end));
            d3d_draw_flush(ctx);
            d->ddrval = D3DERR_COMMAND_UNPARSED;
            d->dwErrorOffset = (DWORD)(cmd - base);
            return DDHAL_DRIVER_HANDLED;
        }
        if (is_draw(c->bCommand) || is_draw8(c->bCommand)) ctx->draws++;
        log_token(c, ctx);
        if (c->bCommand == D3DDP2OP_STATESET) stateset(ctx, c);
        else if (!ctx->sb_rec || !sb_record(ctx, c, next)) execute(c, ctx);
        if (c->bCommand == D3DDP2OP_RENDERSTATE && (d->dwFlags & D3DHALDP2_EXECUTEBUFFER) && d->lpdwRStates) {
            /* an execute buffer's states: the runtime's array follows them
             * (the DDK: lpdwRStates, with D3DHALDP2_EXECUTEBUFFER only) */
            const D3DHAL_DP2RENDERSTATE *r = (const D3DHAL_DP2RENDERSTATE *)(c + 1);
            DWORD i;
            for (i = 0; i < c->wStateCount; i++)
                if ((DWORD)r[i].RenderState < 256) d->lpdwRStates[r[i].RenderState] = r[i].dwState;
        }
    }
    d3d_draw_flush(ctx);
    d->ddrval = DD_OK;
    d->dwErrorOffset = 0;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD Clear2_32_body(LPD3DHAL_CLEAR2DATA d);
HAL_ENTRY(, Clear2_32, LPD3DHAL_CLEAR2DATA, "Clear2", 23, HAL_FAULT_D3D)
static DWORD Clear2_32_in(LPD3DHAL_CLEAR2DATA d, DWORD *save)
{
    DWORD r;
    hal_enter("Clear2", save);
    PROF_ENTRY(PE_CLEAR);
    r = Clear2_32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Clear2_32_body(LPD3DHAL_CLEAR2DATA d)
{
    D3DCTX *ctx = ctx_of(d->dwhContext);
    D3D_LOG("Clear2 ctx %lu: flags %lx colour %08lx depth %d/1000 stencil %lu, %lu rects", (DWORD)d->dwhContext,
            d->dwFlags, d->dwFillColor, (int)(d->dvFillDepth * 1000.0f), d->dwFillStencil, d->dwNumRects);
    if (ctx) d3dhw_clear(ctx, d->dwFlags, d->dwFillColor, d->dvFillDepth, d->dwFillStencil, (const RECT *)d->lpRects,
                         d->dwNumRects);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD ValidateTextureStageState32_body(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d);
HAL_ENTRY(, ValidateTextureStageState32, LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA, "ValidateTextureStageState", 24, HAL_FAULT_D3D)
static DWORD ValidateTextureStageState32_in(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("ValidateTextureStageState", save);
    r = ValidateTextureStageState32_body(d);
    hal_leave(save);
    return r;
}

static DWORD ValidateTextureStageState32_body(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d)
{
    D3D_LOG("ValidateTextureStageState ctx %lu", (DWORD)d->dwhContext);
    d->dwNumPasses = 1;
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD SetRenderTarget32_body(LPD3DHAL_SETRENDERTARGETDATA d);
HAL_ENTRY(, SetRenderTarget32, LPD3DHAL_SETRENDERTARGETDATA, "SetRenderTarget", 21, HAL_FAULT_D3D)
static DWORD SetRenderTarget32_in(LPD3DHAL_SETRENDERTARGETDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("SetRenderTarget", save);
    r = SetRenderTarget32_body(d);
    hal_leave(save);
    return r;
}

static DWORD SetRenderTarget32_body(LPD3DHAL_SETRENDERTARGETDATA d)
{
    d3dtex_gpu_written();
    hal_log("SetRenderTarget (DX5 path) ctx %lu", (DWORD)d->dwhContext);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD Clear32_body(LPD3DHAL_CLEARDATA d);
HAL_ENTRY(, Clear32, LPD3DHAL_CLEARDATA, "Clear", 22, HAL_FAULT_D3D)
static DWORD Clear32_in(LPD3DHAL_CLEARDATA d, DWORD *save)
{
    DWORD r;
    hal_enter("Clear", save);
    r = Clear32_body(d);
    hal_leave(save);
    return r;
}

static DWORD Clear32_body(LPD3DHAL_CLEARDATA d)
{
    D3D_LOG("Clear (DX5 path) ctx %lu: flags %lx, %lu rects", (DWORD)d->dwhContext, d->dwFlags, d->dwNumRects);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}
