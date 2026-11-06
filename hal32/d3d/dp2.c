/*
 * dp2.c - DrawPrimitives2 and the other per-context calls (hal32/README.md
 * D0: walk and log the token stream, draw nothing).
 *
 * The walk is the parser later steps build on: every token's payload size
 * from the DDK layouts (hal32/ddi/d3dhal9x.h). Primitive tokens carry
 * wPrimitiveCount, state tokens wStateCount records; the IMM tokens' inline
 * vertices start at the next DWORD boundary (the command header is 4 bytes,
 * but the previous payload may end on a WORD). Tokens we do not know go to
 * the runtime's parser (GUID_D3DParseUnknownCommandCallback), which hands
 * back where to resume.
 */
#include "d3d/d3d.h"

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
    }
    return "?";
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
    case D3DDP2OP_UPDATEPALETTE:
        for (i = 0; i < n && p + sizeof(D3DHAL_DP2UPDATEPALETTE) <= end; i++)
            p += sizeof(D3DHAL_DP2UPDATEPALETTE) + ((const D3DHAL_DP2UPDATEPALETTE *)p)->wNumEntries * sizeof(DWORD);
        return p;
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
    }
    return NULL;
}

/* One past the highest vertex the call's draw tokens reference, relative
 * to dwVertexOffset. The HAL copies and binds the call's vertices by
 * count, and the GPU reads past the array limit as zeros: a position
 * (0, 0, 0, 0) has w = 0 after the transform, so its triangles reach to
 * the edge of the screen. dwVertexLength is what the runtime says the
 * call uses; this is what its tokens use. */
static DWORD vertices_used(const BYTE *start, const BYTE *end, DWORD stride)
{
    const BYTE *cmd, *next;
    DWORD need = 0;
    for (cmd = start; cmd + sizeof(D3DHAL_DP2COMMAND) <= end; cmd = next) {
        const D3DHAL_DP2COMMAND *c = (const D3DHAL_DP2COMMAND *)cmd;
        const BYTE *p = (const BYTE *)(c + 1);
        const WORD *idx = NULL;
        DWORD n = c->wPrimitiveCount, i, top = 0, base = 0, cnt = 0, per = 1, step = 1;
        next = token_end(c, end, stride);
        if (!next || next > end) break;     /* the runtime's parser's tokens: the main loop's business */
        switch (c->bCommand) {
        case D3DDP2OP_POINTS:
            for (i = 0; i < n; i++) {
                const D3DHAL_DP2POINTS *q = (const D3DHAL_DP2POINTS *)p + i;
                if ((DWORD)q->wVStart + q->wCount > top) top = (DWORD)q->wVStart + q->wCount;
            }
            break;
        case D3DDP2OP_LINELIST: top = *(const WORD *)p + 2 * n; break;
        case D3DDP2OP_LINESTRIP: top = *(const WORD *)p + n + 1; break;
        case D3DDP2OP_TRIANGLELIST: top = *(const WORD *)p + 3 * n; break;
        case D3DDP2OP_TRIANGLESTRIP:
        case D3DDP2OP_TRIANGLEFAN: top = *(const WORD *)p + n + 2; break;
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
        for (i = 0; idx && i < cnt; i++) {
            DWORD v = base + idx[(i / per) * step + i % per] + 1;
            if (v > top) top = v;
        }
        if (top > need) need = top;
    }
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
        for (i = 0; i < c->wStateCount; i++) d3dtex_blt(ctx, (const D3DHAL_DP2TEXBLT *)p + i);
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
    case D3DDP2OP_ZRANGE: {
        const D3DHAL_DP2ZRANGE *z = (const D3DHAL_DP2ZRANGE *)p + (c->wStateCount ? c->wStateCount - 1 : 0);
        ctx->zmin = z->dvMinZ;
        ctx->zmax = z->dvMaxZ;
        ctx->dirty |= D3DDIRTY_VIEWPORT;
        break;
    }
    default:
        if (is_draw(c->bCommand)) d3d_draw_token(ctx, c);
        break;
    }
}

static DWORD DrawPrimitives2_32_body(LPD3DHAL_DRAWPRIMITIVES2DATA d);
DWORD WINAPI DrawPrimitives2_32(LPD3DHAL_DRAWPRIMITIVES2DATA d)
{
    DWORD save[2], r;
    hal_enter("DrawPrimitives2", save);
    r = DrawPrimitives2_32_body(d);
    hal_leave(save);
    return r;
}

static DWORD DrawPrimitives2_32_body(LPD3DHAL_DRAWPRIMITIVES2DATA d)
{
    D3DCTX *ctx = ctx_of(d->dwhContext);
    const BYTE *cmd, *start, *end, *next;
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
    start = (const BYTE *)d->lpDDCommands->lpGbl->fpVidMem + d->dwCommandOffset;
    end = start + d->dwCommandLength;
    ctx->dp2_calls++;
    {
        /* the vertices the call's primitive tokens index */
        const BYTE *vb = (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? (const BYTE *)d->lpVertices
                         : d->lpDDVertex ? (const BYTE *)d->lpDDVertex->lpGbl->fpVidMem : NULL;
        DWORD count = d->dwVertexLength, need = vertices_used(start, end, stride), avail = count;
        if (need > count) {
            /* a vertex buffer surface: as far as it goes (the GPU of a
             * driver that binds the whole buffer reads them too); user
             * memory: only what the runtime said, reading on could fault */
            if (!(d->dwFlags & D3DHALDP2_USERMEMVERTICES) && d->lpDDVertex && stride) {
                DWORD all = d->lpDDVertex->lpGbl->dwLinearSize / stride;
                avail = all > d->dwVertexOffset ? all - d->dwVertexOffset : 0;
                if (avail < count) avail = count;
            }
            if (n_short++ < 16)
                hal_log("DP2 ctx %lu call %lu: draws reference %lu vertices, the call gives %lu (%s; %lu used)",
                        ctx->id, ctx->dp2_calls, need, count,
                        (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? "user memory" : "vertex buffer",
                        need < avail ? need : avail);
            count = need < avail ? need : avail;
        }
        d3d_vertices(ctx, vb ? vb + d->dwVertexOffset : NULL, stride, d->dwVertexType, count);
    }
    if (ctx->dp2_calls <= 8 || (ctx->dp2_calls & 1023) == 0)
        D3D_LOG("DP2 ctx %lu call %lu: flags %lx, FVF %lx, vertex size %lu, commands %lu bytes, vertices %lu..+%lu (%s)",
                ctx->id, ctx->dp2_calls, d->dwFlags, d->dwVertexType, stride, d->dwCommandLength, d->dwVertexOffset,
                d->dwVertexLength, (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? "user memory" : "surface");
    for (cmd = start; cmd + sizeof(D3DHAL_DP2COMMAND) <= end; cmd = next) {
        const D3DHAL_DP2COMMAND *c = (const D3DHAL_DP2COMMAND *)cmd;
        next = token_end(c, end, stride);
        if (!next) {
            PFND3DPARSEUNKNOWNCOMMAND fn = d3d_parse_unknown();
            LPVOID resume = NULL;
            HRESULT hr;
            if (first(seen_op, c->bCommand, 128)) D3D_LOG("  ctx %lu: token %u to the runtime's parser", ctx->id, c->bCommand);
            hr = fn ? fn((LPVOID)cmd, &resume) : D3DERR_COMMAND_UNPARSED;
            if (hr != DD_OK || !resume) {
                hal_log("DP2 ctx %lu: token %u at %lu unparsed (%08lx)", ctx->id, c->bCommand, (DWORD)(cmd - start),
                        (DWORD)hr);
                d->ddrval = hr != DD_OK ? hr : D3DERR_COMMAND_UNPARSED;
                d->dwErrorOffset = (DWORD)(cmd - start);
                return DDHAL_DRIVER_HANDLED;
            }
            next = (const BYTE *)resume;
            continue;
        }
        if (next > end) {
            hal_log("DP2 ctx %lu: token %s (%u) count %u overruns the buffer by %lu", ctx->id, opname(c->bCommand),
                    c->bCommand, c->wPrimitiveCount, (DWORD)(next - end));
            d->ddrval = D3DERR_COMMAND_UNPARSED;
            d->dwErrorOffset = (DWORD)(cmd - start);
            return DDHAL_DRIVER_HANDLED;
        }
        if (is_draw(c->bCommand)) ctx->draws++;
        log_token(c, ctx);
        execute(c, ctx);
    }
    d3d_draw_flush(ctx);
    d->ddrval = DD_OK;
    d->dwErrorOffset = 0;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD Clear2_32_body(LPD3DHAL_CLEAR2DATA d);
DWORD WINAPI Clear2_32(LPD3DHAL_CLEAR2DATA d)
{
    DWORD save[2], r;
    hal_enter("Clear2", save);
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
DWORD WINAPI ValidateTextureStageState32(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d)
{
    DWORD save[2], r;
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
DWORD WINAPI SetRenderTarget32(LPD3DHAL_SETRENDERTARGETDATA d)
{
    DWORD save[2], r;
    hal_enter("SetRenderTarget", save);
    r = SetRenderTarget32_body(d);
    hal_leave(save);
    return r;
}

static DWORD SetRenderTarget32_body(LPD3DHAL_SETRENDERTARGETDATA d)
{
    hal_log("SetRenderTarget (DX5 path) ctx %lu", (DWORD)d->dwhContext);
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD Clear32_body(LPD3DHAL_CLEARDATA d);
DWORD WINAPI Clear32(LPD3DHAL_CLEARDATA d)
{
    DWORD save[2], r;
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
