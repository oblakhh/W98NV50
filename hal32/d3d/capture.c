/*
 * capture.c - PsDebug 0x100000: the inputs of the ps 1.4 draws into the
 * log, for the offline gap analysis (tools/gapcheck, docs/hw/STATUS.md
 * 2026-11-09 "APS water: 1-pixel gaps").
 *
 * 3DMark2001 SE's Advanced Pixel Shader water leaves rows of uncovered
 * pixels, one pixel high, near the horizon in some frames. Whether the
 * geometry as drawn has the gaps (indices, vertices, the vertex shader and
 * its constants, the viewport) or the hardware loses pixels of geometry
 * without gaps can be told offline from what the draw got. So, for every
 * DX8 draw with an application ps 1.4 bound (the water: one per frame):
 *
 *  - the first one after CapSkip (registry, default 0) of them, and
 *    whenever the indices or the vertices it reads change (FNV-1a sums), a
 *    full dump: the draw token and its parameters, the render target and
 *    viewport, the render states that shape coverage, the vertex
 *    declaration and layout, the vertex and pixel shader tokens, c0..c95,
 *    every index the draw reads and every vertex byte it reads, raw;
 *  - for each later one a frame record: the draw parameters, and what
 *    differs from what the log says so far (constants, viewport, states);
 *  - at the Flip after it, the picture's runs of the render target's last
 *    colour clear (with PsDebug 0x20000: magenta), which no draw covered:
 *    the gaps as they came out, by frame record.
 *
 * Lines are "cap <what> ..." (hal_log adds "nv50hal: "), hex for every
 * bit pattern; tools/gapcheck/gapcheck.c reads them back. The dumps are
 * small for the water (4339 vertices of 28 bytes, 25662 indices: about
 * 350 KB of hex); a draw of more than CAP_DATA_MAX bytes is described
 * but not dumped. Nothing here changes what is drawn.
 */
#include "d3d/d3d.h"
#include "d3d/capfmt.h"
#include <emmintrin.h>

#define CAP_C          96u              /* vs 1.1: c0..c95 */
#define CAP_HEX_BYTES  240u             /* raw bytes per "cap ib" / "cap vb" line: 480 digits */
#define CAP_TOK_LINE   48u              /* shader tokens per line */
#define CAP_FULL_MAX   8u               /* full dumps */
#define CAP_FRAMES_MAX 50000u           /* frame records (then the capture stops, logged) */
#define CAP_DATA_MAX   (8ul << 20)      /* raw index and vertex bytes of one dump */
#define CAP_RUNS_LINE  48u              /* uncovered runs per "cap hr" line */
#define CAP_RUNS_MAX   2000u            /* uncovered runs logged per picture */

/* the render states the log follows (coverage, depth, culling, clipping) */
static const WORD cap_rs_id[] = {
    D3DRS_CULLMODE, D3DRS_FILLMODE, D3DRS_ZENABLE, D3DRS_ZFUNC, D3DRS_ZWRITEENABLE, D3DRS_CLIPPLANEENABLE,
    D3DRS_CLIPPING, D3DRS_SHADEMODE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHAFUNC, D3DRS_ALPHAREF, D3DRS_ALPHABLENDENABLE,
    D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_MULTISAMPLEANTIALIAS,
    D3DRS_LASTPIXEL, D3DRS_FOGENABLE
};
#define CAP_NRS (sizeof cap_rs_id / sizeof cap_rs_id[0])

static struct {
    DWORD seen;                         /* ps 1.4 draws seen while capturing */
    DWORD rec;                          /* records written (full dumps and frame records) */
    DWORD full;                         /* full dumps */
    DWORD water;                        /* the record of a ps 1.4 draw since the last Flip, 0: none */
    BOOL  stopped;
    DWORD sum_ib, sum_vb[D3D_MAX_STREAMS];
    DWORD c[CAP_C][4];                  /* the constants as the log has them */
    DWORD view[8];                      /* render target size, viewport, depth range as the log has them */
    DWORD rs[CAP_NRS];
    SURFREC *clear_rt;                  /* the last colour clear: its target and colour (A8R8G8B8) */
    DWORD clear_color;
} cap;

DWORD d3d_cap_skip;                     /* registry CapSkip: ps 1.4 draws to pass before the first dump */

void d3dcap_reset(void)
{
    ZeroMemory(&cap, sizeof cap);
}

static char *hex32(char *o, DWORD v)
{
    static const char dig[] = "0123456789abcdef";
    int k;
    for (k = 28; k >= 0; k -= 4) *o++ = dig[(v >> k) & 15];
    return o;
}

static char *hexbytes(char *o, const BYTE *p, DWORD n)
{
    static const char dig[] = "0123456789abcdef";
    DWORD i;
    for (i = 0; i < n; i++) {
        *o++ = dig[p[i] >> 4];
        *o++ = dig[p[i] & 15];
    }
    return o;
}

static DWORD fnv(DWORD h, const BYTE *p, DWORD n)
{
    DWORD i;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 16777619ul;
    return h;
}

static DWORD fbits(float f)
{
    union { float f; DWORD u; } x;
    x.f = f;
    return x.u;
}

/* tokens, CAP_TOK_LINE to a line: "cap <tag> <offset> <hex> ..." */
static void log_tokens(const char *tag, const DWORD *t, DWORD n)
{
    char line[16 + CAP_TOK_LINE * 9 + 1], *o;
    DWORD i, k;
    for (i = 0; i < n; i += CAP_TOK_LINE) {
        o = line;
        for (k = i; k < n && k < i + CAP_TOK_LINE; k++) {
            o = hex32(o, t[k]);
            *o++ = ' ';
        }
        *o = 0;
        hal_log(CAPF_TOKENS, tag, i, line);
    }
}

/* raw bytes, CAP_HEX_BYTES to a line: "cap <tag> <offset> <hex>" */
static void log_bytes(const char *tag, const BYTE *p, DWORD n)
{
    char line[2 * CAP_HEX_BYTES + 1];
    DWORD i, k;
    for (i = 0; i < n; i += CAP_HEX_BYTES) {
        k = n - i < CAP_HEX_BYTES ? n - i : CAP_HEX_BYTES;
        *hexbytes(line, p + i, k) = 0;
        hal_log(CAPF_BYTES, tag, i, line);
    }
}

static DWORD row[4096];                 /* d3dcap_flip: one row of the picture */

static void log_const(DWORD i, const DWORD *v)
{
    hal_log(CAPF_CONST, i, v[0], v[1], v[2], v[3]);
}

static BOOL ps14_bound(const D3DCTX *c)
{
    const DWORD *t;
    DWORD n;
    if (!c->ps_serial || c->ps_serial == ~0ul || !d3dsh_live(c->ps_idx, c->ps_serial)) return FALSE;
    t = d3dsh_code(c->ps_idx, &n);
    return n && t[0] == 0xFFFF0104ul;
}

/* the draw's own line, in every record */
static void log_draw(DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims, DWORD ni, DWORD istride,
                     DWORD lo, DWORD hi, DWORD nv)
{
    char words[8 * 9 + 1], *o = words;
    DWORD k;
    for (k = 0; k < recsize / 4 && k < 8; k++) {
        o = hex32(o, ((const DWORD *)rec)[k]);
        *o++ = ' ';
    }
    *o = 0;
    hal_log(CAPF_DRAW, cap.rec, op, pt,
            nprims, ni, istride, lo, hi, nv, words);
}

/* render target, viewport, depth range; and the render states: logged
 * when they differ from what the log has (always in a full dump) */
static void log_view(const D3DCTX *c, BOOL all)
{
    const SURFREC *rt = c->rt ? surf_of(c->rt->lpGbl) : NULL;
    DWORD v[8], i;
    char line[CAP_NRS * 16 + 1], *o = line;
    BOOL rs_diff = all;
    v[0] = rt ? rt->width : 0;
    v[1] = rt ? rt->height : 0;
    v[2] = c->vx;
    v[3] = c->vy;
    v[4] = c->vw;
    v[5] = c->vh;
    v[6] = fbits(c->zmin);
    v[7] = fbits(c->zmax);
    if (all || memcmp(v, cap.view, sizeof v)) {
        CopyMemory(cap.view, v, sizeof v);
        hal_log(CAPF_VIEW, cap.rec, v[0], v[1], v[2], v[3], v[4], v[5],
                v[6], v[7]);
    }
    for (i = 0; i < CAP_NRS; i++)
        if (cap.rs[i] != c->rs[cap_rs_id[i]]) rs_diff = TRUE;
    if (!rs_diff) return;
    for (i = 0; i < CAP_NRS; i++) {
        cap.rs[i] = c->rs[cap_rs_id[i]];
        o += wsprintfA(o, " %u=%lx", cap_rs_id[i], cap.rs[i]);
    }
    *o = 0;
    hal_log(CAPF_RS, cap.rec, line);
}

/* c0..c95: all of them, or those that differ from what the log has */
static void log_consts(const D3DCTX *c, BOOL all)
{
    DWORD i, k, v[4];
    for (i = 0; i < CAP_C; i++) {
        for (k = 0; k < 4; k++) v[k] = fbits(c->vs_const[i][k]);
        if (!all && !memcmp(v, cap.c[i], sizeof v)) continue;
        CopyMemory(cap.c[i], v, sizeof v);
        log_const(i, v);
    }
}

static void full_dump(const D3DCTX *c, DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims,
                      const BYTE *const *vb, const DWORD *avail, DWORD nv, const BYTE *ib, DWORD istride, DWORD ni,
                      DWORD lo, DWORD hi, const DWORD *bytes, DWORD data)
{
    const D3DVLAYOUT *L = &c->lay8;
    const DWORD *t;
    DWORD n, s, r;
    hal_log(CAPF_BEGIN, cap.rec, cap.seen, GetTickCount(), d3d_ps_debug,
            d3d_cap_skip, c->id);
    log_draw(op, rec, recsize, pt, nprims, ni, istride, lo, hi, nv);
    log_view(c, TRUE);
    hal_log(CAPF_SHADER, c->vs_handle, c->vs_serial, c->fvf8, c->ps_handle,
            c->ps_serial);
    hal_log("cap lay streams %x vregs %x decl %lx", L->streams, L->vreg_mask, L->decl);
    for (r = 0; r < 16; r++)
        if (L->vreg_mask & (1u << r))
            hal_log("cap el v%lu stream %u offset %u comps %u fmt %08lx", r, L->vreg[r].stream, L->vreg[r].offset,
                    L->vreg[r].comps, L->vreg[r].fmt);
    if (!L->vreg_mask && L->pos.present)
        hal_log("cap el pos stream %u offset %u comps %u fmt %08lx", L->pos.stream, L->pos.offset, L->pos.comps,
                L->pos.fmt);
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if (vb[s])
            hal_log(CAPF_STRM, s, c->strm_stride[s], bytes[s], avail[s],
                    c->strm_handle[s], (c->strm_um & (1u << s)) ? " um" : "");
    if (c->vs_serial && d3dsh_live(c->vs_idx, c->vs_serial)) {
        t = d3dsh_pre(c->vs_idx, &n);
        hal_log("cap decl %lu", n);
        log_tokens("declt", t, n);
        t = d3dsh_code(c->vs_idx, &n);
        hal_log("cap vs %lu", n);
        log_tokens("vst", t, n);
    }
    if (ps14_bound(c)) {
        t = d3dsh_code(c->ps_idx, &n);
        hal_log("cap ps %lu", n);
        log_tokens("pst", t, n);
    }
    log_consts(c, TRUE);
    if (data > CAP_DATA_MAX) {
        hal_log("cap nodata %lu bytes (more than %lu)", data, CAP_DATA_MAX);
    } else {
        if (ib) {
            hal_log("cap ib %lu bytes", ni * istride);
            log_bytes("ibx", ib, ni * istride);
        }
        for (s = 0; s < D3D_MAX_STREAMS; s++)
            if (vb[s]) {
                DWORD k = avail[s] < bytes[s] ? avail[s] : bytes[s];
                char tag[16];
                wsprintfA(tag, "vbx %lu", s);
                hal_log("cap vb %lu %lu bytes", s, k);
                log_bytes(tag, vb[s], k);
            }
    }
    {
        char line[D3D_MAX_STREAMS * 9 + 1], *o = line;
        for (s = 0; s < D3D_MAX_STREAMS; s++)
            if (vb[s]) {
                o = hex32(o, cap.sum_vb[s]);
                *o++ = ' ';
            }
        *o = 0;
        hal_log("cap sum ib %08lx vb %s", cap.sum_ib, line);
    }
    hal_log(CAPF_END, cap.rec);
}

/* A DX8 draw about to be emitted (dp2.c draw8): its inputs into the log if
 * a ps 1.4 is bound. vb[s] / avail[s]: each stream's first vertex the draw
 * reads and the bytes readable there; ib: its first index (ni of istride
 * bytes), NULL for a draw without indices; lo, hi: the index range. */
void d3dcap_draw8(D3DCTX *c, DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims, const BYTE *const *vb,
                  const DWORD *avail, DWORD nv, const BYTE *ib, DWORD istride, DWORD ni, DWORD lo, DWORD hi)
{
    DWORD bytes[D3D_MAX_STREAMS], sum_ib, sum_vb[D3D_MAX_STREAMS], s, data = 0;
    BOOL same;
    if (cap.stopped || !ps14_bound(c)) return;
    if (++cap.seen <= d3d_cap_skip) return;
    if (cap.rec >= CAP_FRAMES_MAX) {
        cap.stopped = TRUE;
        hal_log("cap stop after %lu records", cap.rec);
        return;
    }
    sum_ib = ib ? fnv(2166136261ul, ib, ni * istride) : 0;
    if (ib) data += ni * istride;
    same = cap.rec != 0 && sum_ib == cap.sum_ib;
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        bytes[s] = sum_vb[s] = 0;
        if (!vb[s]) continue;
        bytes[s] = (nv - 1) * c->strm_stride[s] + c->lay8.vsize[s];
        sum_vb[s] = fnv(2166136261ul, vb[s], avail[s] < bytes[s] ? avail[s] : bytes[s]);
        data += avail[s] < bytes[s] ? avail[s] : bytes[s];
        if (sum_vb[s] != cap.sum_vb[s]) same = FALSE;
    }
    cap.rec++;
    cap.water = cap.rec;
    if (!same && cap.full < CAP_FULL_MAX) {
        cap.full++;
        cap.sum_ib = sum_ib;
        CopyMemory(cap.sum_vb, sum_vb, sizeof sum_vb);
        full_dump(c, op, rec, recsize, pt, nprims, vb, avail, nv, ib, istride, ni, lo, hi, bytes, data);
        return;
    }
    hal_log(CAPF_FRAME, cap.rec, cap.seen, GetTickCount(),
            same ? "same" : "changed (not dumped: the full dumps are used up)");
    log_draw(op, rec, recsize, pt, nprims, ni, istride, lo, hi, nv);
    log_view(c, FALSE);
    log_consts(c, FALSE);
    hal_log(CAPF_FEND, cap.rec);
}

/* d3dhw_clear: a colour clear of rt with colour (A8R8G8B8, as cleared) */
void d3dcap_clear(SURFREC *rt, DWORD color)
{
    cap.clear_rt = rt;
    cap.clear_color = color;
}

/* Flip, after the target's shadow went to its linear surface: if a ps 1.4
 * draw went into this picture, its runs of the last clear colour (pixels no
 * draw wrote) into the log, by row */
void d3dcap_flip(SURFREC *targ)
{
    char line[CAP_RUNS_LINE * 24 + 1], *o = line;
    DWORD y, x, runs = 0, px = 0, nline = 0, key, rec = cap.water;
    if (!(d3d_ps_debug & D3D_PSDBG_CAPTURE) || !rec || !targ) return;
    cap.water = 0;
    if (targ != cap.clear_rt || targ->bpp != 32 || !targ->cpu || targ->width > 4096) {
        hal_log("cap holes %lu not scanned (target %08lx %lu bpp, last clear on %08lx)", rec, targ->cpu, targ->bpp,
                cap.clear_rt ? cap.clear_rt->cpu : 0);
        return;
    }
    chan_wait(targ->last_seq, PW_LOCK);         /* the copy from the shadow has landed */
    key = cap.clear_color & 0xFFFFFFul;
    for (y = 0; y < targ->height; y++) {
        const BYTE *src = (const BYTE *)targ->cpu + y * targ->pitch;
        x = 0;
        for (; x + 4 <= targ->width; x += 4)    /* 16-byte reads: a quarter of the uncached reads */
            _mm_storeu_si128((__m128i *)&row[x], _mm_loadu_si128((const __m128i *)(src + 4 * x)));
        for (; x < targ->width; x++) row[x] = ((const volatile DWORD *)src)[x];
        for (x = 0; x < targ->width;) {
            DWORD x0;
            if ((row[x] & 0xFFFFFFul) != key) { x++; continue; }
            for (x0 = x; x < targ->width && (row[x] & 0xFFFFFFul) == key; x++) {}
            px += x - x0;
            if (runs++ >= CAP_RUNS_MAX) continue;
            o += wsprintfA(o, " %lu:%lu+%lu", y, x0, x - x0);
            if (++nline == CAP_RUNS_LINE) {
                *o = 0;
                hal_log(CAPF_HR, rec, line);
                o = line;
                nline = 0;
            }
        }
    }
    *o = 0;
    if (nline) hal_log(CAPF_HR, rec, line);
    hal_log(CAPF_HOLES, rec, key, runs, px, runs > CAP_RUNS_MAX ? " (runs cut)" : "");
}
