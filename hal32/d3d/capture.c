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
 * DX8 draw with an application ps 1.4 bound (the water: one per frame),
 * from the first one after CapSkip (registry, default 0) of them on:
 *
 *  - a record: the draw parameters, and what differs from what the log
 *    says so far (constants, viewport, render states), with the clears of
 *    its render target since the record before (flags, colour, depth, Z
 *    format); the FNV-1a sums of the indices and vertices it reads;
 *  - for the first record of each distinct (indices, vertices) a full
 *    record: also the render target and viewport, the render states that
 *    shape coverage, the vertex declaration and layout, the vertex and pixel
 *    shader tokens, c0..c95;
 *  - every later draw: the DX8 draws after it on its render target until
 *    the Flip (the objects, the blended draw, the full-screen fade: what
 *    may cover the cracks the water mesh leaves), each naming its data
 *    block by the sums of its indices and vertices, a vertex shader's
 *    declaration and tokens once per serial, WORLD / VIEW / PROJECTION for
 *    fixed function, its parameters and what changed of view, states and
 *    constants;
 *  - at the Flip after it, the picture's runs of the render target's last
 *    colour clear (with PsDebug 0x20000: magenta, also times a grey: the
 *    fade), which no draw covered: the gaps as they came out, by record.
 *
 * The indices and vertices themselves, the full record's and each block's,
 * every byte the draw reads, raw, are copied when first seen and go into
 * the log when the context goes (ContextDestroy, after the test) or, with
 * CapDataMs (registry) set, that many milliseconds after the first record
 * (1: at once, each as it is seen). Logging them while the test runs held
 * the frame for 7 to 11 s (about 1 MB of hex at the log's 55 KB/s), and
 * 3DMark2001's camera runs on the clock: the captures of 2026-11-09 lost
 * the frames with the gaps that way.
 *
 * Lines are "cap <what> ..." (hal_log adds "nv50hal: "), formats in
 * capfmt.h, hex for every bit pattern; tools/gapcheck/gapcheck.c reads
 * them back. The water is small (4339 vertices of 28 bytes, 25662
 * indices: about 350 KB of hex); a draw of more than CAP_DATA_MAX bytes is
 * described but not kept, and at most CAP_KEEP_MAX bytes are kept. Nothing
 * here changes what is drawn.
 */
#include "d3d/d3d.h"
#include "d3d/capfmt.h"
#include <emmintrin.h>

#define CAP_C          96u              /* vs 1.1: c0..c95 */
#define CAP_HEX_BYTES  240u             /* raw bytes per "cap ib" / "cap vb" line: 480 digits */
#define CAP_TOK_LINE   48u              /* shader tokens per line */
#define CAP_FULL_MAX   8u               /* full records (distinct water data) */
#define CAP_FRAMES_MAX 50000u           /* records (then the capture stops, logged) */
#define CAP_DATA_MAX   (8ul << 20)      /* raw index and vertex bytes of one draw */
#define CAP_KEEP_MAX   (3ul << 20)      /* raw bytes kept for the log at most */
#define CAP_RUNS_LINE  48u              /* uncovered runs per "cap hr" line */
#define CAP_RUNS_MAX   2000u            /* uncovered runs logged per picture */
#define CAP_BLK_MAX    512u             /* data blocks of later draws (distinct indices and vertices) */
#define CAP_VSH_MAX    64u              /* vertex shaders of later draws */
#define CAP_CLR_MAX    8u               /* render targets whose clears are followed */
#define CAP_PSH_MAX    64u              /* pixel shaders of later draws */
#define CAP_KTEX_MAX   64u              /* textures of later draws whose texels are kept */
#define CAP_TEX_MAX    (1ul << 20)      /* raw bytes of one texture's levels, at most */

/* the render states the log follows (coverage, depth, culling, clipping) */
static const WORD cap_rs_id[] = {
    D3DRS_CULLMODE, D3DRS_FILLMODE, D3DRS_ZENABLE, D3DRS_ZFUNC, D3DRS_ZWRITEENABLE, D3DRS_CLIPPLANEENABLE,
    D3DRS_CLIPPING, D3DRS_SHADEMODE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHAFUNC, D3DRS_ALPHAREF, D3DRS_ALPHABLENDENABLE,
    D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_MULTISAMPLEANTIALIAS,
    D3DRS_LASTPIXEL, D3DRS_FOGENABLE
};
#define CAP_NRS (sizeof cap_rs_id / sizeof cap_rs_id[0])

/* indices and vertices seen, not yet in the log: a copy in the heap of the
 * process that drew them (this DLL's data is shared; DDHELP and other
 * processes call in too, so only that process may read or free it) */
typedef struct capkeep {
    struct capkeep *next;
    DWORD rec;                          /* the full record's number, 0: a later draw's block or a texture level */
    DWORD sib, svb;                     /* a block's name; a texture level's handle and slot (tex) */
    BOOL  tex;                          /* a texture level: level, w, h, fmt; its rows in vb[0], row bytes in
                                         * stride[0], rows in istride */
    DWORD level, w, h;
    const char *fmt;
    BOOL  has_ib;
    DWORD nib, istride;
    DWORD nvb[D3D_MAX_STREAMS], stride[D3D_MAX_STREAMS];
    BYTE *ib, *vb[D3D_MAX_STREAMS];     /* in the same allocation, after the struct */
} CAPKEEP;

/* the clears of one render target: what the scan looks for, and the line
 * logged with the next record on it (one line, not one per clear:
 * 3DMark2001's Pixel Shader test clears 400 times a second) */
typedef struct {
    SURFREC *rt;
    DWORD flags;                        /* D3DCLEAR_* since the last record on it */
    DWORD color, z, zfmt;               /* the last colour (A8R8G8B8), depth (bits), Z format */
    BOOL  has_color;
    DWORD when;                         /* cap.nclear at the last clear */
} CAPCLR;

static struct {
    DWORD seen;                         /* ps 1.4 draws seen while capturing */
    DWORD rec;                          /* records written (full and frame records) */
    DWORD full;                         /* full records */
    DWORD water;                        /* the record of a ps 1.4 draw since the last Flip, 0: none */
    BOOL  stopped;
    DWORD t0;                           /* tick of the first record */
    BOOL  direct;                       /* data into the log as seen (CapDataMs passed) */
    DWORD dumped[CAP_FULL_MAX][1 + D3D_MAX_STREAMS];   /* the sums of the full records */
    DWORD c[CAP_C][4];                  /* the constants as the log has them */
    DWORD view[8];                      /* render target size, viewport, depth range as the log has them */
    DWORD rs[CAP_NRS];
    CAPCLR clr[CAP_CLR_MAX];
    DWORD nclr, nclear;
    /* the later draws (after a ps 1.4 draw, on its render target, until the Flip) */
    SURFREC *water_rt;
    DWORD later;                        /* later draws of this picture so far */
    DWORD nblk;                         /* data blocks kept or in the log, by their sums */
    struct { DWORD ib, vb; } blk[CAP_BLK_MAX];
    DWORD nvsh, vsh[CAP_VSH_MAX];       /* vertex shaders whose tokens are in the log, by serial */
    DWORD npsh, psh[CAP_PSH_MAX];       /* pixel shaders likewise */
    DWORD pc[8][4];                     /* pixel shader constants as the log has them */
    DWORD nktex;                        /* textures whose texels are kept or logged: handle, slot */
    struct { DWORD handle, slot; } ktex[CAP_KTEX_MAX];
    /* the copies not yet logged */
    CAPKEEP *keep, *keep_last;
    DWORD kept, nkept;                  /* their raw bytes, their number */
    DWORD keep_pid;                     /* the process whose heap holds them */
} cap;

DWORD d3d_cap_skip;                     /* registry CapSkip: ps 1.4 draws to pass before the first record */
DWORD d3d_cap_data_ms;                  /* registry CapDataMs: 0 the data at ContextDestroy, else this long after the
                                         * first record (1: at once) */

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

/* rows of row bytes, pitch apart, as one packed run of bytes (log_bytes' lines) */
static void log_rows(const char *tag, const BYTE *p, DWORD pitch, DWORD row, DWORD rows)
{
    BYTE buf[CAP_HEX_BYTES];
    char line[2 * CAP_HEX_BYTES + 1];
    DWORD i, k, n = row * rows;
    for (i = 0; i < n; i += CAP_HEX_BYTES) {
        DWORD m = n - i < CAP_HEX_BYTES ? n - i : CAP_HEX_BYTES;
        for (k = 0; k < m; k++) buf[k] = p[(i + k) / row * pitch + (i + k) % row];
        *hexbytes(line, buf, m) = 0;
        hal_log(CAPF_BYTES, tag, i, line);
    }
}

/* a full record's indices and vertices: "cap ib", "cap ibx", "cap vb", "cap vbx" */
static void log_wdata(const BYTE *ib, DWORD nib, const BYTE *const *vb, const DWORD *nvb)
{
    DWORD s;
    if (ib) {
        hal_log("cap ib %lu bytes", nib);
        log_bytes("ibx", ib, nib);
    }
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if (vb[s]) {
            char tag[16];
            wsprintfA(tag, "vbx %lu", s);
            hal_log("cap vb %lu %lu bytes", s, nvb[s]);
            log_bytes(tag, vb[s], nvb[s]);
        }
}

/* a later draw's block, by its name */
static void log_block(DWORD sib, DWORD svb, const BYTE *ib, DWORD nib, DWORD istride, const BYTE *const *vb,
                      const DWORD *nvb, const DWORD *stride)
{
    char tag[32];
    DWORD s;
    hal_log(CAPF_BLKIB, sib, svb, ib ? nib : 0, istride);
    if (ib) {
        wsprintfA(tag, "blkibx %08lx.%08lx", sib, svb);
        log_bytes(tag, ib, nib);
    }
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if (vb[s]) {
            hal_log(CAPF_BLKVB, sib, svb, s, stride[s], nvb[s]);
            wsprintfA(tag, "blkvbx %08lx.%08lx %lu", sib, svb, s);
            log_bytes(tag, vb[s], nvb[s]);
        }
}

/* a copy of indices and vertices for the log, if CAP_KEEP_MAX allows */
static BOOL keep(DWORD rec, DWORD sib, DWORD svb, const BYTE *ib, DWORD nib, DWORD istride, const BYTE *const *vb,
                 const DWORD *nvb, const DWORD *stride)
{
    DWORD total = ib ? nib : 0, s, pid = GetCurrentProcessId();
    CAPKEEP *k;
    BYTE *p;
    if (cap.keep && cap.keep_pid != pid) return FALSE;     /* another process's copies wait */
    for (s = 0; s < D3D_MAX_STREAMS; s++)
        if (vb[s]) total += nvb[s];
    if (total > CAP_KEEP_MAX - cap.kept) return FALSE;
    k = (CAPKEEP *)HeapAlloc(GetProcessHeap(), 0, sizeof *k + total);
    if (!k) return FALSE;
    ZeroMemory(k, sizeof *k);
    k->rec = rec;
    k->sib = sib;
    k->svb = svb;
    k->has_ib = ib != NULL;
    k->nib = ib ? nib : 0;
    k->istride = istride;
    p = (BYTE *)(k + 1);
    if (ib) {
        k->ib = p;
        CopyMemory(p, ib, k->nib);
        p += k->nib;
    }
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        k->stride[s] = stride[s];
        if (!vb[s]) continue;
        k->vb[s] = p;
        k->nvb[s] = nvb[s];
        CopyMemory(p, vb[s], nvb[s]);
        p += nvb[s];
    }
    if (cap.keep) cap.keep_last->next = k;
    else cap.keep = k;
    cap.keep_last = k;
    cap.keep_pid = pid;
    cap.kept += total;
    cap.nkept++;
    return TRUE;
}

/* a copy of a texture level's rows (row bytes each) for the log */
static BOOL keep_tex(DWORD handle, DWORD slot, DWORD level, DWORD w, DWORD h, const char *fmt, const BYTE *src,
                     DWORD pitch, DWORD row, DWORD rows)
{
    DWORD total = row * rows, y, pid = GetCurrentProcessId();
    CAPKEEP *k;
    if (cap.keep && cap.keep_pid != pid) return FALSE;
    if (total > CAP_KEEP_MAX - cap.kept) return FALSE;
    k = (CAPKEEP *)HeapAlloc(GetProcessHeap(), 0, sizeof *k + total);
    if (!k) return FALSE;
    ZeroMemory(k, sizeof *k);
    k->tex = TRUE;
    k->sib = handle;
    k->svb = slot;
    k->level = level;
    k->w = w;
    k->h = h;
    k->fmt = fmt;
    k->vb[0] = (BYTE *)(k + 1);
    k->nvb[0] = total;
    k->stride[0] = row;
    k->istride = rows;
    for (y = 0; y < rows; y++) CopyMemory(k->vb[0] + y * row, src + y * pitch, row);
    if (cap.keep) cap.keep_last->next = k;
    else cap.keep = k;
    cap.keep_last = k;
    cap.keep_pid = pid;
    cap.kept += total;
    cap.nkept++;
    return TRUE;
}

/* the copies into the log, and away. Only the process whose heap holds
 * them can read them; for any other they are lost (said so). */
void d3dcap_flush(void)
{
    CAPKEEP *k, *n;
    DWORD t;
    if (!cap.keep) return;
    if (cap.keep_pid != GetCurrentProcessId()) {
        hal_log("cap data lost: %lu copies, %lu bytes in process %lx's heap (now %lx)", cap.nkept, cap.kept,
                cap.keep_pid, GetCurrentProcessId());
    } else {
        t = GetTickCount();
        hal_log(CAPF_FLUSH, cap.nkept, cap.kept);
        for (k = cap.keep; k; k = n) {
            n = k->next;
            if (k->tex) {
                char tag[40];
                hal_log(CAPF_TEXL, k->sib, k->svb, k->level, k->w, k->h, k->fmt, k->stride[0], k->istride);
                wsprintfA(tag, "texx %lu.%lu %lu", k->sib, k->svb, k->level);
                log_bytes(tag, k->vb[0], k->nvb[0]);
            } else if (k->rec) {
                hal_log(CAPF_DATA, k->rec);
                log_wdata(k->has_ib ? k->ib : NULL, k->nib, (const BYTE *const *)k->vb, k->nvb);
                hal_log(CAPF_DEND, k->rec);
            } else
                log_block(k->sib, k->svb, k->has_ib ? k->ib : NULL, k->nib, k->istride, (const BYTE *const *)k->vb,
                          k->nvb, k->stride);
            HeapFree(GetProcessHeap(), 0, k);
        }
        hal_log(CAPF_FLEND, GetTickCount() - t);
    }
    cap.keep = cap.keep_last = NULL;
    cap.kept = cap.nkept = 0;
}

void d3dcap_reset(void)
{
    d3dcap_flush();                     /* a context that never went: its copies into its session */
    ZeroMemory(&cap, sizeof cap);
}

/* CapDataMs after the first record: the copies into the log, and from then
 * on the data as seen */
static void check_direct(void)
{
    if (cap.direct || !d3d_cap_data_ms) return;
    if (d3d_cap_data_ms != 1 && GetTickCount() - cap.t0 < d3d_cap_data_ms) return;
    d3dcap_flush();
    cap.direct = TRUE;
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
 * when they differ from what the log has (always in a full record) */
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

/* the first record of a distinct (indices, vertices): everything about the
 * draw; its data in the log now (cap.direct) or kept for later */
static void full_record(const D3DCTX *c, DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims,
                        const BYTE *const *vb, const DWORD *avail, DWORD nv, const BYTE *ib, DWORD istride, DWORD ni,
                        DWORD lo, DWORD hi, const DWORD *bytes, const DWORD *nvb, DWORD data, DWORD sum_ib,
                        const char *sums)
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
    if (data > CAP_DATA_MAX)
        hal_log("cap nodata %lu bytes (more than %lu)", data, CAP_DATA_MAX);
    else if (cap.direct)
        log_wdata(ib, ni * istride, vb, nvb);
    else if (keep(cap.rec, 0, 0, ib, ni * istride, istride, vb, nvb, c->strm_stride))
        hal_log(CAPF_KEPT, data);
    else
        hal_log("cap nodata %lu bytes (not kept: %lu of %lu bytes kept already)", data, cap.kept, CAP_KEEP_MAX);
    hal_log("cap sum ib %08lx vb %s", sum_ib, sums);
    hal_log(CAPF_END, cap.rec);
}

static SURFREC *rt_of(const D3DCTX *c)
{
    return c->rt ? surf_of(c->rt->lpGbl) : NULL;
}

static CAPCLR *clr_of(const SURFREC *rt)
{
    DWORD i;
    for (i = 0; i < cap.nclr; i++)
        if (cap.clr[i].rt == rt) return &cap.clr[i];
    return NULL;
}

/* the stages a ps 1.x pixel shader samples (tex, texbem, texreg2*,
 * texm3x*tex, texdp3tex: the destination register's number; ps 1.4's
 * texld names its stage the same way) */
static DWORD ps_stages(const DWORD *t, DWORD n)
{
    DWORD i = 1, mask = 0;
    while (i < n && t[i] != 0x0000FFFFul) {
        DWORD op = t[i] & 0xFFFF, len = 0;
        if (op == 0xFFFE) {             /* a comment: its length in bits 16-30 */
            i += 1 + ((t[i] >> 16) & 0x7FFF);
            continue;
        }
        if (op == 81) len = 5;          /* def: the register and four raw floats */
        else
            while (i + 1 + len < n && (t[i + 1 + len] & 0x80000000ul)) len++;
        if (len && (op == 66 || op == 67 || op == 68 || op == 69 || op == 70 || op == 72 || op == 74 || op == 76 ||
                    op == 77 || op == 82 || op == 83))
            mask |= 1u << (t[i + 1] & 0x7FF);
        i += 1 + len;
    }
    return mask & 0xFF;
}

/* A later draw with the alpha test on: what decides its alpha. Its pixel
 * shader once per serial, c0..c7 where they changed, and per stage it
 * samples the texture, the levels taken, the TIC and TSC words, the
 * stage's states as sent; the texture's levels kept for the log once. */
static void later_alpha(D3DCTX *c, DWORD k)
{
    static const BYTE ts_ids[] = { 1, 2, 3, 4, 5, 6, 11, 13, 14, 15, 16, 17, 18, 19, 20, 21, 24, 25 };
    DWORD i, s, mask = 0, dbg = (d3d_ps_debug & 0x1000000) ? D3D_PSDBG_LOD0 : 0;
    D3DTEXCAP ti;
    if (c->ps_serial && c->ps_serial != ~0ul && d3dsh_live(c->ps_idx, c->ps_serial)) {
        DWORD n;
        const DWORD *t = d3dsh_code(c->ps_idx, &n);
        mask = ps_stages(t, n);
        for (i = 0; i < cap.npsh && cap.psh[i] != c->ps_serial; i++) {}
        if (i == cap.npsh && cap.npsh < CAP_PSH_MAX) {
            char tag[24];
            cap.psh[cap.npsh++] = c->ps_serial;
            hal_log(CAPF_PSH, c->ps_serial, n);
            wsprintfA(tag, "pshc %lu", c->ps_serial);
            log_tokens(tag, t, n);
        }
        for (i = 0; i < 8; i++) {
            DWORD v[4], j;
            for (j = 0; j < 4; j++) v[j] = fbits(c->ps_const[i][j]);
            if (!memcmp(v, cap.pc[i], sizeof v)) continue;
            CopyMemory(cap.pc[i], v, sizeof v);
            hal_log(CAPF_PC, cap.water, k, i, v[0], v[1], v[2], v[3]);
        }
    } else                              /* fixed function: the stages up to the first disabled one */
        for (s = 0; s < 4 && s < FF_MAX_STAGES && c->ts_raw[s][1] != 1; s++) mask |= 1u << s;
    for (s = 0; s < 4 && s < FF_MAX_STAGES; s++) {
        char line[16 * 9 + 1], *o = line;
        DWORD bytes = 0;
        if (!(mask & (1u << s))) continue;
        if (!d3dtex_capinfo(c, s, dbg, &ti)) {  /* sampled, but no texture set: the sampler keeps its last binding */
            hal_log(CAPF_LTEX, cap.water, k, s, 0ul, 0ul, "none", 0ul, 0ul, 0ul, 0ul, 0ul);
            continue;
        }
        hal_log(CAPF_LTEX, cap.water, k, s, ti.handle, ti.slot, ti.fmt ? ti.fmt : "none", ti.w, ti.h, ti.nlvl, ti.chain,
                ti.sys);
        if (!ti.fmt) continue;
        if (ti.chain > ti.nlvl)
            hal_log(CAPF_LSTOP, cap.water, k, s, ti.stop_level, ti.stop_w, ti.stop_h, ti.stop_why);
        for (i = 0; i < 8; i++) { o = hex32(o, ti.tic[i]); *o++ = ' '; }
        for (i = 0; i < 8; i++) { o = hex32(o, ti.tsc[i]); *o++ = ' '; }
        *o = 0;
        hal_log(CAPF_LTIC, cap.water, k, s, line);
        o = line;
        for (i = 0; i < sizeof ts_ids; i++) o += wsprintfA(o, " %u=%lx", ts_ids[i], c->ts_raw[s][ts_ids[i]]);
        *o = 0;
        hal_log(CAPF_LTS, cap.water, k, s, line);
        /* its levels, once per texture */
        for (i = 0; i < cap.nktex && (cap.ktex[i].handle != ti.handle || cap.ktex[i].slot != ti.slot); i++) {}
        if (i < cap.nktex || cap.nktex == CAP_KTEX_MAX) continue;
        cap.ktex[cap.nktex].handle = ti.handle;
        cap.ktex[cap.nktex].slot = ti.slot;
        cap.nktex++;
        for (i = 0; i < ti.chain && i < D3DTEXCAP_LEVELS; i++) bytes += ti.lv[i].row * ti.lv[i].rows;
        if (bytes > CAP_TEX_MAX || ti.nface != 1) {
            hal_log(CAPF_TEXNODATA, ti.handle, ti.slot, bytes);
            continue;
        }
        for (i = 0; i < ti.chain && i < D3DTEXCAP_LEVELS; i++) {     /* the whole chain: D3D samples it all */
            BOOL ok;
            if (!ti.lv[i].cpu) break;
            if (cap.direct) {
                char tag[40];
                hal_log(CAPF_TEXL, ti.handle, ti.slot, i, ti.lv[i].w, ti.lv[i].h, ti.fmt, ti.lv[i].row, ti.lv[i].rows);
                wsprintfA(tag, "texx %lu.%lu %lu", ti.handle, ti.slot, i);
                log_rows(tag, ti.lv[i].cpu, ti.lv[i].pitch, ti.lv[i].row, ti.lv[i].rows);
                continue;
            }
            ok = keep_tex(ti.handle, ti.slot, i, ti.lv[i].w, ti.lv[i].h, ti.fmt, ti.lv[i].cpu, ti.lv[i].pitch,
                          ti.lv[i].row, ti.lv[i].rows);
            if (!ok) {
                hal_log(CAPF_TEXNODATA, ti.handle, ti.slot, ti.lv[i].row * ti.lv[i].rows);
                break;
            }
        }
    }
}

/* A later draw: one drawn after the ps 1.4 draw of this picture on the same
 * render target (what may cover the cracks the water leaves). Its data,
 * once per distinct (indices, vertices), as a block named by their sums:
 * into the log now (cap.direct) or kept for later; a vertex shader's
 * declaration and tokens once per serial; fixed-function draws carry
 * WORLD, VIEW and PROJECTION. Then the draw line, and the view, render
 * states and constants where they differ from what the log has. */
static void later_draw(D3DCTX *c, DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims, const BYTE *const *vb,
                       const DWORD *avail, DWORD nv, const BYTE *ib, DWORD istride, DWORD ni, DWORD lo, DWORD hi)
{
    DWORD k = ++cap.later, s, b, sib, svb = 2166136261ul, bytes[D3D_MAX_STREAMS], data = 0, i;
    char words[8 * 9 + 1], *o = words;
    sib = ib ? fnv(2166136261ul, ib, ni * istride) : 0;
    if (ib) data += ni * istride;
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        bytes[s] = 0;
        if (!vb[s]) continue;
        bytes[s] = (nv - 1) * c->strm_stride[s] + c->lay8.vsize[s];
        if (bytes[s] > avail[s]) bytes[s] = avail[s];
        svb = fnv(svb ^ s, vb[s], bytes[s]);
        data += bytes[s];
    }
    for (b = 0; b < cap.nblk && (cap.blk[b].ib != sib || cap.blk[b].vb != svb); b++) {}
    if (b == cap.nblk) {
        BOOL ok = FALSE;
        if (cap.nblk < CAP_BLK_MAX && data <= CAP_DATA_MAX) {
            if (cap.direct) {
                log_block(sib, svb, ib, ni * istride, istride, vb, bytes, c->strm_stride);
                ok = TRUE;
            } else
                ok = keep(0, sib, svb, ib, ni * istride, istride, vb, bytes, c->strm_stride);
        }
        if (ok) {
            cap.blk[b].ib = sib;
            cap.blk[b].vb = svb;
            cap.nblk++;
        } else
            hal_log(CAPF_BLKNODATA, sib, svb, data);
    }
    if (c->vs_serial && d3dsh_live(c->vs_idx, c->vs_serial)) {
        for (i = 0; i < cap.nvsh && cap.vsh[i] != c->vs_serial; i++) {}
        if (i == cap.nvsh && cap.nvsh < CAP_VSH_MAX) {
            const DWORD *t;
            DWORD n, nd;
            char tag[24];
            cap.vsh[cap.nvsh++] = c->vs_serial;
            t = d3dsh_pre(c->vs_idx, &nd);
            d3dsh_code(c->vs_idx, &n);
            hal_log(CAPF_VSH, c->vs_serial, nd, n);
            wsprintfA(tag, "vshd %lu", c->vs_serial);
            log_tokens(tag, t, nd);
            t = d3dsh_code(c->vs_idx, &n);
            wsprintfA(tag, "vshc %lu", c->vs_serial);
            log_tokens(tag, t, n);
        }
    }
    for (i = 0; i < recsize / 4 && i < 8; i++) {
        o = hex32(o, ((const DWORD *)rec)[i]);
        *o++ = ' ';
    }
    *o = 0;
    hal_log(CAPF_LATER, cap.water, k, c->vs_serial, c->fvf8, c->ps_serial, sib, svb);
    hal_log(CAPF_LDRAW, cap.water, k, op, pt, nprims, ni, istride, lo, hi, nv, words);
    log_view(c, FALSE);
    log_consts(c, FALSE);
    if (!c->vs_serial) {                /* fixed function: what transforms an XYZ position */
        const DWORD *m[3];
        char line[3 * 16 * 9 + 1];
        o = line;
        m[0] = (const DWORD *)&c->world[0];
        m[1] = (const DWORD *)&c->view;
        m[2] = (const DWORD *)&c->proj;
        for (s = 0; s < 3; s++)
            for (i = 0; i < 16; i++) {
                o = hex32(o, m[s][i]);
                *o++ = ' ';
            }
        *o = 0;
        hal_log(CAPF_FFM, cap.water, k, line);
    }
    if (c->rs[D3DRS_ALPHATESTENABLE]) later_alpha(c, k);
    hal_log(CAPF_LEND, cap.water, k);
}

/* A DX8 draw about to be emitted (dp2.c draw8): its inputs into the log if
 * a ps 1.4 is bound, or if it is a later draw (above). vb[s] / avail[s]:
 * each stream's first vertex the draw reads and the bytes readable there;
 * ib: its first index (ni of istride bytes), NULL for a draw without
 * indices; lo, hi: the index range. */
void d3dcap_draw8(D3DCTX *c, DWORD op, const BYTE *rec, DWORD recsize, DWORD pt, DWORD nprims, const BYTE *const *vb,
                  const DWORD *avail, DWORD nv, const BYTE *ib, DWORD istride, DWORD ni, DWORD lo, DWORD hi)
{
    DWORD bytes[D3D_MAX_STREAMS], nvb[D3D_MAX_STREAMS], sum_ib, sum_vb[D3D_MAX_STREAMS], s, data = 0, d;
    char sums[D3D_MAX_STREAMS * 9 + 1], *o = sums;
    SURFREC *rt = rt_of(c);
    CAPCLR *e;
    BOOL known = FALSE;
    if (cap.stopped) return;
    if (!ps14_bound(c)) {
        if (cap.water && rt == cap.water_rt)
            later_draw(c, op, rec, recsize, pt, nprims, vb, avail, nv, ib, istride, ni, lo, hi);
        return;
    }
    if (++cap.seen <= d3d_cap_skip) return;
    if (cap.rec >= CAP_FRAMES_MAX) {
        cap.stopped = TRUE;
        hal_log("cap stop after %lu records", cap.rec);
        return;
    }
    if (!cap.rec) cap.t0 = GetTickCount();
    check_direct();
    sum_ib = ib ? fnv(2166136261ul, ib, ni * istride) : 0;
    if (ib) data += ni * istride;
    for (s = 0; s < D3D_MAX_STREAMS; s++) {
        bytes[s] = sum_vb[s] = nvb[s] = 0;
        if (!vb[s]) continue;
        bytes[s] = (nv - 1) * c->strm_stride[s] + c->lay8.vsize[s];
        nvb[s] = avail[s] < bytes[s] ? avail[s] : bytes[s];
        sum_vb[s] = fnv(2166136261ul, vb[s], nvb[s]);
        data += nvb[s];
        o = hex32(o, sum_vb[s]);
        *o++ = ' ';
    }
    *o = 0;
    for (d = 0; d < cap.full && !known; d++) {
        known = cap.dumped[d][0] == sum_ib;
        for (s = 0; s < D3D_MAX_STREAMS && known; s++) known = cap.dumped[d][1 + s] == sum_vb[s];
    }
    cap.rec++;
    cap.water = cap.rec;
    cap.water_rt = rt;
    cap.later = 0;
    if ((e = clr_of(rt)) != NULL && e->flags) {     /* its target's clears since the record before */
        hal_log(CAPF_CLEAR, cap.rec, rt->width, rt->height, e->flags, e->color, e->z, e->zfmt);
        e->flags = 0;
    }
    if (!known && cap.full < CAP_FULL_MAX) {
        cap.dumped[cap.full][0] = sum_ib;
        for (s = 0; s < D3D_MAX_STREAMS; s++) cap.dumped[cap.full][1 + s] = sum_vb[s];
        cap.full++;
        full_record(c, op, rec, recsize, pt, nprims, vb, avail, nv, ib, istride, ni, lo, hi, bytes, nvb, data, sum_ib,
                    sums);
        return;
    }
    hal_log(CAPF_FRAMESUM, cap.rec, cap.seen, GetTickCount(), sum_ib, sums);
    log_draw(op, rec, recsize, pt, nprims, ni, istride, lo, hi, nv);
    log_view(c, FALSE);
    log_consts(c, FALSE);
    hal_log(CAPF_FEND, cap.rec);
}

/* d3dhw_clear: a clear of rt (flags D3DCLEAR_*) with colour (A8R8G8B8, as
 * cleared) and depth z; zfmt: the Z buffer's format, 0 without one. Noted
 * per target, logged with the next record on it (d3dcap_draw8). */
void d3dcap_clear(SURFREC *rt, DWORD flags, DWORD color, float z, DWORD zfmt)
{
    CAPCLR *e;
    DWORD i, d;
    if (!rt) return;
    if ((e = clr_of(rt)) == NULL) {
        if (cap.nclr < CAP_CLR_MAX) i = cap.nclr++;
        else                            /* the target cleared longest ago makes room */
            for (i = 0, d = 1; d < CAP_CLR_MAX; d++)
                if (cap.clr[d].when < cap.clr[i].when) i = d;
        e = &cap.clr[i];
        ZeroMemory(e, sizeof *e);
        e->rt = rt;
    }
    e->when = ++cap.nclear;
    e->flags |= flags;
    if (flags & 1) {                    /* D3DCLEAR_TARGET */
        e->color = color;
        e->has_color = TRUE;
    }
    if (flags & 2) e->z = fbits(z);     /* D3DCLEAR_ZBUFFER */
    e->zfmt = zfmt;
}

/* a pixel the last colour clear left: its colour, or with the magenta clear
 * (PsDebug 0x20000) magenta times a grey (G 0, R = B, not near black):
 * 3DMark2001 fades its pictures in and out with a full-screen quad that
 * multiplies them by a grey (2026-11-09: the exact colour missed the
 * cracks then) */
static BOOL left_by_clear(DWORD p, DWORD key)
{
    DWORD r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
    if ((p & 0xFFFFFFul) == key) return TRUE;
    return key == 0xFF00FFul && g == 0 && r == b && r >= 16;
}

/* Flip, after the target's shadow went to its linear surface: if a ps 1.4
 * draw went into this picture, its runs of the last clear colour (pixels no
 * draw wrote) into the log, by row */
void d3dcap_flip(SURFREC *targ)
{
    char line[CAP_RUNS_LINE * 24 + 1], *o = line;
    DWORD y, x, runs = 0, px = 0, nline = 0, key, rec = cap.water, scaled = 0;
    char note[48];
    CAPCLR *e;
    if (!(d3d_ps_debug & D3D_PSDBG_CAPTURE) || !rec || !targ) return;
    cap.water = 0;
    e = clr_of(targ);
    if (!e || !e->has_color || targ->bpp != 32 || !targ->cpu || targ->width > 4096) {
        hal_log("cap holes %lu not scanned (target %08lx %lu bpp, %s)", rec, targ->cpu, targ->bpp,
                e && e->has_color ? "too wide" : "no colour clear of it seen");
        return;
    }
    chan_wait(targ->last_seq, PW_LOCK);         /* the copy from the shadow has landed */
    key = e->color & 0xFFFFFFul;
    for (y = 0; y < targ->height; y++) {
        const BYTE *src = (const BYTE *)targ->cpu + y * targ->pitch;
        x = 0;
        for (; x + 4 <= targ->width; x += 4)    /* 16-byte reads: a quarter of the uncached reads */
            _mm_storeu_si128((__m128i *)&row[x], _mm_loadu_si128((const __m128i *)(src + 4 * x)));
        for (; x < targ->width; x++) row[x] = ((const volatile DWORD *)src)[x];
        for (x = 0; x < targ->width;) {
            DWORD x0;
            if (!left_by_clear(row[x], key)) { x++; continue; }
            for (x0 = x; x < targ->width && left_by_clear(row[x], key); x++)
                if ((row[x] & 0xFFFFFFul) != key) scaled++;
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
    wsprintfA(note, "%s, %lu px scaled", runs > CAP_RUNS_MAX ? " (runs cut)" : "", scaled);
    hal_log(CAPF_HOLES, rec, key, runs, px, note);
}
