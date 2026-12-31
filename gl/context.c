/* SPDX-License-Identifier: MIT */
/*
 * context.c - the process's screen, contexts, drawables, the current
 * context, kicks and fences, the vertex ring, the read-back buffer
 * (docs/history/plans/opengl-plan.md 4.3, 4.7; gl/design.md 3).
 *
 * The fixed buffers are sized and initialised as the HAL does
 * (hal32/d3d/hw.c d3dhw_ready: pushbuf/g3d.h sizes, g3d_init with the four
 * constant buffers bound once); the vertex ring is hw.c's scheme (four
 * segments, each guarded by the fence of its last use, a segment taken
 * while the batch not yet kicked uses it kicks first).
 */
#include "gl_int.h"
#include "dxtc.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"

struct gl_screen gl_scr;
struct gl_context *gl_cur;

/* vertices a ring segment holds (segments are whole vertices) */
#define SEG_VTX (GL_RING_SIZE / GL_RING_SEGS / GL_VTX_BYTES)

static int bo(struct gl_bo *b, u64 size, u32 flags, const char *what)
{
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, size, 0, flags, b) || ((flags & GL_BO_CPU) && !b->cpu)) {
        gl_log("%s (%u KiB): no buffer", what, (u32)(size >> 10));
        memset(b, 0, sizeof *b);
        return 1;
    }
    return 0;
}

static void bo_drop(struct gl_bo *b)
{
    if (b->handle) gl_scr.os.bo_free(gl_scr.os.ctx, b);
    memset(b, 0, sizeof *b);
}

static void screen_free(void)
{
    bo_drop(&gl_scr.code);
    bo_drop(&gl_scr.tls);
    bo_drop(&gl_scr.stack);
    bo_drop(&gl_scr.txc);
    bo_drop(&gl_scr.cb);
    bo_drop(&gl_scr.ring);
    bo_drop(&gl_scr.staging);
    if (gl_scr.lost && gl_scr.rback.handle) {
        /* a hung copy may still be queued on it, and Windows hands freed
         * pages out again: the VxD frees it with the process, once the GPU
         * is idle (vxd/process.c) */
        gl_log("read-back buffer kept: the channel is lost");
        memset(&gl_scr.rback, 0, sizeof gl_scr.rback);
    }
    bo_drop(&gl_scr.rback);
    gl_free(gl_scr.progs);
    gl_scr.progs = NULL;
    gl_tex_close();                     /* every buffer still waiting for its fence (the GPU is idle or lost) */
    if (gl_scr.pb) gl_scr.os.chan_close(gl_scr.os.ctx);
    gl_scr.pb = NULL;
}

int gl_drv_open(const struct gl_os *os)
{
    struct g3d_bufs b;
    if (gl_scr.open) return 0;
    memset(&gl_scr, 0, sizeof gl_scr);
    gl_scr.os = *os;
    gl_scr.options = os->options;
    if (gl_tex_open()) {
        gl_log("no memory for the texture tables");
        return 1;
    }
    if (os->chan_open(os->ctx, &gl_scr.pb) || !gl_scr.pb) {
        gl_log("no channel");
        gl_scr.pb = NULL;
        gl_tex_close();
        return 1;
    }
    gl_scr.kick_cur = gl_scr.pb->cur;   /* the statistics' words count from here (gl_kick) */
    gl_scr.kick_ib = gl_scr.pb->ib_put;
    if (bo(&gl_scr.code, G3D_CODE_SIZE, GL_BO_CPU, "code") || bo(&gl_scr.tls, G3D_TLS_SIZE, 0, "local memory") ||
        bo(&gl_scr.stack, G3D_STACK_SIZE, 0, "stack") || bo(&gl_scr.txc, G3D_TXC_SIZE, GL_BO_CPU, "TIC/TSC") ||
        bo(&gl_scr.cb, 4 * G3D_CB_MAX, 0, "constants") || bo(&gl_scr.ring, GL_RING_SIZE, GL_BO_CPU, "vertex ring") ||
        bo(&gl_scr.staging, GL_STAGING_SIZE, GL_BO_CPU, "staging") ||
        !(gl_scr.progs = (struct gl_prog *)gl_alloc(PCACHE_PLACES * sizeof(struct gl_prog)))) {
        screen_free();
        return 1;
    }
    /* the read-back buffer: the CPU reads VRAM through BAR1 one bus read
     * at a time, about 0.8 us each (docs/hw/basics.md "MMIO quirks"),
     * system memory at the memory's speed; M2MF writes it at 2.9 GB/s
     * (docs/hw/3d.md "Bandwidth"). Without one (no contiguous pages) the
     * read-backs read the staging buffer */
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, GL_STAGING_SIZE, 0, GL_BO_CPU | GL_BO_SYSMEM, &gl_scr.rback) ||
        !gl_scr.rback.cpu) {
        if (gl_scr.rback.handle) gl_scr.os.bo_free(gl_scr.os.ctx, &gl_scr.rback);
        memset(&gl_scr.rback, 0, sizeof gl_scr.rback);
        gl_log("read-back buffer (%u KiB of system memory): none; read-backs read VRAM through BAR1",
               GL_STAGING_SIZE >> 10);
    }
    b.code = gl_scr.code.gpu;
    b.tls = gl_scr.tls.gpu;
    b.stack = gl_scr.stack.gpu;
    b.txc = gl_scr.txc.gpu;
    b.cb = gl_scr.cb.gpu;               /* the four constant buffers, defined and bound once (g3d.h) */
    g3d_init(gl_scr.pb, &b);
    gl_hw_emit(NULL, 0);                /* GL's conventions over g3d_init's D3D ones (hwstate.c) */
    gl_scr.cb_words[G3D_CB_VS_USER] = G3D_CB_VS_USER_SIZE / 4;   /* new memory: zero it whole once */
    gl_scr.cb_words[G3D_CB_FS_USER] = G3D_CB_FS_USER_SIZE / 4;
    gl_scr.cb_words[G3D_CB_FS_AUX] = gl_scr.cb_words[G3D_CB_VS_AUX] = G3D_CB_AUX_SIZE / 4;
    gl_dxt_init();                      /* the S3TC encoder's tables, before the first image (dxtc.h) */
    gl_scr.open = 1;
    if (gl_idle()) {
        gl_log("3D init: no fence");
        gl_scr.open = 0;
        screen_free();
        return 1;
    }
    gl_log("context buffers at code %x, ring %x: ready", (u32)gl_scr.code.gpu, (u32)gl_scr.ring.gpu);
    return 0;
}

void gl_drv_close(void)
{
    if (!gl_scr.open) return;
    if (!gl_scr.lost) gl_idle();
    screen_free();
    memset(&gl_scr, 0, sizeof gl_scr);
    gl_cur = NULL;
}

int gl_drv_lost(void)
{
    return gl_scr.lost;
}

/* ------------------------------------------------------------ fences */

/* The command words written since the last kick: from where it left the
 * pushbuffer to `cur`, or, when pb_space went round the ring since (it
 * closed a segment and handed over what it had; or, with nothing written
 * since the kick, closed none and only went back to word 0), to the ring's
 * end and from its start (the unused words at the end count too: below
 * one pb_space request, at most 2048 words a round of 256 K) */
static u32 words_since_kick(const struct pb *p, u32 closed)
{
    if (closed || p->cur < gl_scr.kick_cur) return p->size_words - gl_scr.kick_cur + p->cur;
    return p->cur - gl_scr.kick_cur;
}

u32 gl_kick(void)
{
    struct pb *p = gl_scr.pb;
    u32 seq, s, words, closed;
    if (!gl_scr.open || gl_scr.lost) return 0;
    seq = gl_scr.os.kick(gl_scr.os.ctx);
    if (!seq) {
        gl_scr.lost = 1;
        gl_log("kick failed: the channel is lost");
        return 0;
    }
    /* the kick closes one segment (its fence included); more: a wrap */
    closed = (p->ib_put + p->ib_entries - gl_scr.kick_ib) % p->ib_entries;
    words = words_since_kick(p, closed > 1);
    GL_STAT_ADD(gl_scr.st_words_k, gl_scr.st_words, words);
    gl_scr.kh[gl_scr.kh_next % GL_KH_N].seq = seq;
    gl_scr.kh[gl_scr.kh_next % GL_KH_N].words = words;
    gl_scr.kh_next++;
    gl_scr.kick_cur = p->cur;
    gl_scr.kick_ib = p->ib_put;
    for (s = 0; s < GL_RING_SEGS; s++)
        if (gl_scr.ring_used & (1u << s)) gl_scr.ring_seq[s] = seq;
    gl_scr.ring_used = 0;
    if (gl_scr.fb) gl_scr.fb->last_seq = seq;
    gl_scr.last_seq = seq;
    gl_scr.st_kicks++;
    gl_tex_kicked(seq);
    return seq;
}

/* What glFinish finds (the statistics): the words not kicked yet, and the
 * kicked batches the GPU has not finished. Fences pass in order, so the
 * last kicks are searched by halves for the oldest one not passed: at
 * most 1 + log2(GL_KH_N) reads of the fence (about 1.3 us each in the VM),
 * one when the GPU has kept up. */
static void finish_stat(void)
{
    const struct pb *p = gl_scr.pb;
    u32 n = gl_scr.kh_next < GL_KH_N ? gl_scr.kh_next : GL_KH_N, lo = 0, hi, i, w = 0;
    u32 closed = (p->ib_put + p->ib_entries - gl_scr.kick_ib) % p->ib_entries;
#define KH(i) gl_scr.kh[(gl_scr.kh_next - n + (i)) % GL_KH_N]
    GL_STAT_ADD(gl_scr.st_fin_unk_k, gl_scr.st_fin_unk, words_since_kick(p, closed != 0));
    if (!n || gl_scr.os.passed(gl_scr.os.ctx, KH(n - 1).seq)) return;
    hi = n - 1;                         /* KH(hi) has not passed */
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (gl_scr.os.passed(gl_scr.os.ctx, KH(mid).seq)) lo = mid + 1;
        else hi = mid;
    }
    for (i = lo; i < n; i++) w += KH(i).words;
    gl_scr.st_fin_busy += n - lo;
    GL_STAT_ADD(gl_scr.st_fin_busy_k, gl_scr.st_fin_busy_w, w);
#undef KH
}

void gl_draw_done(void)
{
    const struct pb *p = gl_scr.pb;
    if (!p || gl_scr.lost) return;
    /* the words not yet in an IB entry (a wrap of the ring made one) */
    if (p->cur >= p->seg_start && p->cur - p->seg_start < GL_KICK_WORDS) return;
    gl_scr.st_draw_kicks++;
    gl_kick();
}

int gl_wait(u32 seq)
{
    u32 site = gl_scr.st_site < GL_WS_N ? gl_scr.st_site : GL_WS_OTHER;
    u64 t0 = 0;
    int r;
    if (!seq || gl_scr.lost) return gl_scr.lost;
    if (gl_scr.os.passed(gl_scr.os.ctx, seq)) return 0;
    gl_scr.st_wait[site]++;
    if (gl_scr.os.time_us) t0 = gl_scr.os.time_us(gl_scr.os.ctx);
    r = gl_scr.os.wait(gl_scr.os.ctx, seq);
    if (gl_scr.os.time_us) gl_scr.st_wait_us[site] += gl_scr.os.time_us(gl_scr.os.ctx) - t0;
    if (r) {
        gl_scr.lost = 1;
        gl_log("fence %u not reached: the channel is lost, every GL call returns at once from now on", seq);
        return 1;
    }
    return 0;
}

int gl_drv_wait(u32 seq)
{
    int r;
    if (!gl_scr.open) return 1;
    gl_scr.st_site = GL_WS_SWAP;
    r = gl_wait(seq);
    gl_scr.st_site = GL_WS_OTHER;
    return r;
}

int gl_idle(void)
{
    u32 seq = gl_kick();
    if (!seq) return 1;
    return gl_wait(seq);
}

/* ------------------------------------------------------------ read-backs */

gpu_addr gl_rb_gpu(void)
{
    return gl_scr.rback.handle ? gl_scr.rback.gpu : gl_scr.staging.gpu;
}

u8 *gl_rb_cpu(void)
{
    return (u8 *)(gl_scr.rback.handle ? gl_scr.rback.cpu : gl_scr.staging.cpu);
}

u8 *gl_rb_wait(u32 bytes)
{
    u64 t0 = gl_scr.os.time_us ? gl_scr.os.time_us(gl_scr.os.ctx) : 0;
    int r = gl_idle();
    gl_scr.st_rb++;
    GL_STAT_ADD(gl_scr.st_rb_kb, gl_scr.st_rb_b, bytes);
    if (gl_scr.os.time_us) gl_scr.st_rb_us += gl_scr.os.time_us(gl_scr.os.ctx) - t0;
    return r ? NULL : gl_rb_cpu();
}

const u8 *gl_staging_fetch(u32 bytes)
{
    struct pb *p = gl_scr.pb;
    if (gl_scr.rback.handle && bytes) {
        /* a linear copy of whole 4 KiB lines (the two buffers are the same
         * size); the 2D engine's writes land first */
        u32 lines = (bytes + 4095u) >> 12;
        pb_space(p, 2 + PB_NV50_M2MF_RECT_WORDS);
        pb_method1(p, NV50_SUBCH_3D, NV50_3D_GRAPH_SERIALIZE, 0);
        pb_nv50_m2mf_rect(p, gl_scr.rback.gpu, 4096u, 0, gl_scr.staging.gpu, 4096u, 0, 4096u, lines, 1);
    }
    return gl_rb_wait(bytes);
}

/* ------------------------------------------------------------ the vertex ring */

static int seg_take(u32 seg)
{
    if (gl_scr.ring_used & (1u << seg)) {
        /* the batch not yet kicked reads this segment (the ring went round
         * inside one batch): kick it first, or the CPU overwrites vertices
         * the GPU has not fetched (hw.c seg_take) */
        gl_scr.st_seg_kick++;
        if (!gl_kick()) return 1;
    }
    gl_scr.st_seg++;
    gl_scr.ring_gen[seg]++;             /* what it held goes (arrays.c: locked copies) */
    {
        int r;
        gl_scr.st_site = GL_WS_RING;
        r = gl_wait(gl_scr.ring_seq[seg]);
        gl_scr.st_site = GL_WS_OTHER;
        return r;
    }
}

u32 gl_ring_seg(gpu_addr a)
{
    u32 s = (u32)((a - gl_scr.ring.gpu) / ((u64)SEG_VTX * GL_VTX_BYTES));
    return s < GL_RING_SEGS ? s : GL_RING_SEGS - 1;
}

void gl_ring_use(u32 seg)
{
    gl_scr.ring_used |= 1u << seg;
}

u32 gl_ring_alloc(u32 n, void **cpu)
{
    u32 pos = gl_scr.ring_next, seg;
    if (gl_scr.lost || n == 0 || n > SEG_VTX) return ~0u;
    seg = pos / SEG_VTX;
    if (pos % SEG_VTX + n > SEG_VTX) {
        seg = (seg + 1) % GL_RING_SEGS;
        pos = seg * SEG_VTX;
        if (seg_take(seg)) return ~0u;
    } else if (pos % SEG_VTX == 0) {
        if (seg_take(seg)) return ~0u;
    }
    gl_scr.ring_next = pos + n;
    if (gl_scr.ring_next >= GL_RING_SEGS * SEG_VTX) gl_scr.ring_next = 0;
    gl_scr.ring_used |= 1u << seg;
    GL_STAT_ADD(gl_scr.st_ring_kb, gl_scr.st_ring_b, n * GL_VTX_BYTES);
    *cpu = (u8 *)gl_scr.ring.cpu + (u64)pos * GL_VTX_BYTES;
    return pos;
}

void *gl_ring_bytes(u32 bytes, gpu_addr *gpu)
{
    void *cpu;
    gpu_addr a;
    u32 pos, pad;
    if ((pos = gl_ring_alloc((bytes + 255u + GL_VTX_BYTES - 1u) / GL_VTX_BYTES, &cpu)) == ~0u) return NULL;
    a = gl_scr.ring.gpu + (u64)pos * GL_VTX_BYTES;
    pad = (u32)((256u - (u32)(a & 255u)) & 255u);
    *gpu = a + pad;
    return (u8 *)cpu + pad;
}

/* ------------------------------------------------------------ contexts */

struct gl_context *gl_drv_context_create(void)
{
    struct gl_context *c;
    if (!gl_scr.open) return NULL;
    if (!(c = (struct gl_context *)gl_alloc(sizeof *c))) return NULL;
    c->vcap = 1024;
    if (!(c->vbuf = gl_alloc(c->vcap * GL_VTXW_BYTES)) || gl_tex_context_init(c, NULL)) {
        gl_free(c->vbuf);
        gl_free(c);
        return NULL;
    }
    gl_state_init(c);
    gl_matrix_init(c);
    gl_arrays_init(c);
    c->color[0] = c->color[1] = c->color[2] = c->color[3] = 1.0f;
    c->color_ub[0] = c->color_ub[1] = c->color_ub[2] = c->color_ub[3] = 255;
    {
        u32 u;
        for (u = 0; u < GL_TEX_UNITS; u++) c->tc[u][3] = 1.0f;   /* table 6.5: (0, 0, 0, 1) */
    }
    c->normal[2] = 1.0f;
    /* the GL 1.1 completion's state (gl_int.h; tables 6.5, 6.17, 6.18, 5.2) */
    c->index = 1.0f;
    c->edge = GL_TRUE;
    c->rpos.win[3] = 1.0f;
    c->rpos.color[0] = c->rpos.color[1] = c->rpos.color[2] = c->rpos.color[3] = 1.0f;
    c->rpos.index = 1.0f;
    {
        u32 u, k;
        for (u = 0; u < GL_TEX_UNITS; u++) c->rpos.tc[u][3] = 1.0f;
        for (k = 0; k < GL_PIXEL_MAPS; k++) c->pmap.size[k] = 1;    /* one entry of 0 */
        for (k = 0; k < GL_MAPS; k++) {
            c->map1[k].order = 1;
            c->map1[k].u2 = 1.0f;
            c->map2[k].uorder = c->map2[k].vorder = 1;
            c->map2[k].u2 = c->map2[k].v2 = 1.0f;
        }
    }
    c->rpos.valid = GL_TRUE;
    /* GL 1.4 (gl_int.h; table 6.5): the current secondary colour (0, 0, 0, 1)
     * and fog coordinate 0, the raster secondary colour (0, 0, 0, 1) */
    c->scolor[3] = 1.0f;
    c->scolor_ub[3] = 255;
    c->rpos.scolor[3] = 1.0f;
    c->pack.alignment = c->unpack.alignment = 4;
    c->render_mode = GL_RENDER;
    c->sel.fb_type = GL_2D;
    if (gl_list_context_init(c)) {      /* the packages' own (skeletons until they are built) */
        gl_tex_context_fini(c);
        gl_free(c->vbuf);
        gl_free(c);
        return NULL;
    }
    c->dirty = GL_D_ALL;
    gl_scr.nctx++;
    return c;
}

void gl_drv_context_destroy(struct gl_context *c)
{
    if (!c) return;
    if (gl_cur == c) gl_cur = NULL;
    if (gl_scr.owner == c) gl_scr.owner = NULL;
    /* what it drew: the cost of a program's frames in a few lines (the
     * array draws copy their vertices into the ring, arrays.c) */
    if (c->stat.arr || c->stat.imm || c->stat.expanded) {
        const u64 *us = gl_scr.st_wait_us;
        gl_log("context drew: %u array draws (%u K vertices in their ranges, %u K indices; %u more vertex by vertex), "
               "%u glBegin draws (%u K vertices); %u program changes, constants sent %u times (vertex), %u (pixel)",
               c->stat.arr, c->stat.arr_kv, c->stat.arr_ki, c->stat.expanded, c->stat.imm, c->stat.imm_kv,
               c->stat.progs, c->stat.vsconst, c->stat.psconst);
        gl_log("context copied into the vertex ring: %u KiB raw, %u KiB converted, %u KiB of locked arrays (%u inputs "
               "drawn from a lock's earlier copy), %u KiB of immediate vertices",
               c->stat.raw_kb, c->stat.conv_kb, c->stat.lock_kb, c->stat.lock_reuse, c->stat.imm_kb);
        gl_log("the process so far: %u kicks (%u after a draw, at %u words of commands) of %u K command words; %u ring "
               "segments taken, %u after a kick of their own batch; %u KiB of the ring handed out",
               gl_scr.st_kicks, gl_scr.st_draw_kicks, GL_KICK_WORDS, gl_scr.st_words_k, gl_scr.st_seg, gl_scr.st_seg_kick,
               gl_scr.st_ring_kb);
        gl_log("fences waited for: by the ring %u times (%u ms), by the swap's lead %u (%u ms), by glFinish %u of %u calls "
               "(%u ms), by others %u (%u ms)",
               gl_scr.st_wait[GL_WS_RING], (u32)(us[GL_WS_RING] / 1000u), gl_scr.st_wait[GL_WS_SWAP],
               (u32)(us[GL_WS_SWAP] / 1000u), gl_scr.st_wait[GL_WS_FINISH], gl_scr.st_finish,
               (u32)(us[GL_WS_FINISH] / 1000u), gl_scr.st_wait[GL_WS_OTHER], (u32)(us[GL_WS_OTHER] / 1000u));
        gl_log("glFinish found %u K words not kicked yet, and %u kicked batches of %u K words not done", gl_scr.st_fin_unk_k,
               gl_scr.st_fin_busy, gl_scr.st_fin_busy_k);
        if (gl_scr.st_rb)
            gl_log("read back so far: %u bands of %u KiB %s, %u ms from their waits to their data", gl_scr.st_rb,
                   gl_scr.st_rb_kb, gl_scr.rback.handle ? "into system memory" : "read through BAR1",
                   (u32)(gl_scr.st_rb_us / 1000u));
    }
    if (c->stat.tc_kt || c->stat.tc_t)  /* images given uncompressed into S3TC levels (texcomp.c) */
        gl_log("context encoded %u K texels into S3TC blocks in %u ms (with their upload)", c->stat.tc_kt,
               (u32)(c->stat.tc_us / 1000u));
    if (c->stat.gm_gpu || c->stat.gm_cpu)   /* GL 1.4's mipmap generation (genmip.c) */
        gl_log("context generated %u mipmap chains: %u by the 2D engine, %u on the CPU in %u ms (%u after a "
               "read-back, %u over a sub-image's footprint only)", c->stat.gm_gpu + c->stat.gm_cpu, c->stat.gm_gpu,
               c->stat.gm_cpu, (u32)(c->stat.gm_cpu_us / 1000u), c->stat.gm_rb, c->stat.gm_fp);
    if (c->stat.pal_conv)               /* GL_EXT_paletted_texture's conversions at draws (pal.c) */
        gl_log("context converted %u colour index chains through their tables at draws (%u K texels in all)",
               c->stat.pal_conv, c->stat.pal_kt);
    gl_eval_context_fini(c);            /* the packages' own, before the textures go */
    gl_attrib_context_fini(c);
    gl_pixel_context_fini(c);
    gl_list_context_fini(c);
    gl_pal_context_fini(c);             /* the proxies' tables and the shared one (pal.c) */
    gl_tex_context_fini(c);
    gl_free(c->vbuf);
    gl_free(c->ebuf);                   /* imm.c's edge flags (WP5) */
    gl_free(c);
    gl_scr.nctx--;
}

int gl_drv_make_current(struct gl_context *c, struct gl_drawable *dr)
{
    if (!c) {
        if (gl_cur && gl_cur->in_begin) gl_cur->in_begin = 0;   /* GL: undefined; drop the primitive */
        gl_cur = NULL;
        return 0;
    }
    if (!dr) return 1;
    if (c->dr != dr) c->dirty = GL_D_ALL;
    c->dr = dr;
    gl_scr.taa_batch = 0;               /* transparency antialiasing's switch asked again at the next draw (hwstate.c) */
    if (!c->was_current) {
        /* GL 1.1 2.10.1, 4.1.2: the viewport and scissor box start as the
         * window's size the first time the context is made current */
        c->st.vp_w = c->st.sc_w = (GLint)dr->d.width;
        c->st.vp_h = c->st.sc_h = (GLint)dr->d.height;
        c->was_current = 1;
    }
    gl_cur = c;
    return 0;
}

struct gl_context *gl_drv_current(void)
{
    return gl_cur;
}

/* DrvShareLists: the texture names (tex.c), then the display lists
 * (list.c); both or neither: a second context with lists of its own is
 * refused before its textures are joined */
int gl_drv_share(struct gl_context *a, struct gl_context *b)
{
    if (!a || !b) return 1;
    if (a->list.ns != b->list.ns && gl_list_count(b)) return gl_list_share(a, b);    /* refused, logged */
    if (gl_tex_share(a, b)) return 1;
    return gl_list_share(a, b);
}

/* ------------------------------------------------------------ drawables */

struct gl_drawable *gl_drv_drawable_create(const struct gl_drawable_desc *d)
{
    struct gl_drawable *dr;
    if (!gl_scr.open || !d || (d->color != GL_DRV_COLOR_BGRA8 && d->color != GL_DRV_COLOR_B5G6R5)) return NULL;
    if (!(dr = (struct gl_drawable *)gl_alloc(sizeof *dr))) return NULL;
    dr->d = *d;
    dr->swap_interval = 1;
    if (gl_fb_alloc(dr, d->width, d->height)) {
        gl_free(dr);
        return NULL;
    }
    gl_scr.ndr++;
    return dr;
}

int gl_drv_drawable_resize(struct gl_drawable *dr, u32 width, u32 height)
{
    if (!dr) return 1;
    if (dr->d.width == width && dr->d.height == height) return 0;
    if (gl_fb_alloc(dr, width, height)) return 1;   /* the old buffers stay on failure (fb.c) */
    if (gl_scr.fb == dr) gl_scr.fb = NULL;          /* bound again at the next draw */
    return 0;
}

void gl_drv_drawable_destroy(struct gl_drawable *dr)
{
    if (!dr) return;
    if (gl_scr.fb == dr) {
        gl_kick();                      /* its draws not yet kicked: last_seq covers them */
        gl_scr.fb = NULL;
    }
    gl_wait(dr->last_seq);
    gl_fb_free(dr);
    gl_free(dr);
    gl_scr.ndr--;
}

/* ------------------------------------------------------------ the table */

const gl_proc *gl_drv_table(u32 *count)
{
    if (count) *count = GL_E_COUNT;
    return gl_entry_table;
}

gl_proc gl_drv_get_proc(const char *name)
{
    return gl_caps_get_proc(name);
}

int gl_drv_core(void)
{
    return gl_caps_core(14) ? 14 : gl_caps_core(13) ? 13 : gl_caps_core(12) ? 12 : 11;
}

/* ------------------------------------------------------------ entries */

GLenum gli_GetError(struct gl_context *c)
{
    GLenum e;
    if (c->in_begin) return GL_INVALID_OPERATION;  /* 2.5: GetError between Begin and End is an error itself */
    e = c->error;
    c->error = GL_NO_ERROR;
    return e;
}

/* with the front buffer as the draw buffer both show the picture first
 * (fb.c gl_fb_front: there is no front buffer of our own, 4.5) */
void gli_Finish(struct gl_context *c)
{
    GL_OUTSIDE(c);
    gl_scr.st_finish++;
    if (gl_scr.open && !gl_scr.lost) finish_stat();
    gl_scr.st_site = GL_WS_FINISH;
    if (gl_fb_front(c)) gl_wait(gl_scr.last_seq);
    else gl_idle();
    gl_scr.st_site = GL_WS_OTHER;
}

void gli_Flush(struct gl_context *c)
{
    GL_OUTSIDE(c);
    if (!gl_fb_front(c)) gl_kick();
}
