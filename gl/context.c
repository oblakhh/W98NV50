/*
 * context.c - the process's screen, contexts, drawables, the current
 * context, kicks and fences, the vertex ring (docs/plans/opengl-plan.md
 * 4.3, 4.7).
 *
 * The fixed buffers are sized and initialised as the HAL does
 * (hal32/d3d/hw.c d3dhw_ready: pushbuf/g3d.h sizes, g3d_init with the four
 * constant buffers bound once); the vertex ring is hw.c's scheme (four
 * segments, each guarded by the fence of its last use, a segment taken
 * while the batch not yet kicked uses it kicks first).
 */
#include "gl_int.h"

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
    if (bo(&gl_scr.code, G3D_CODE_SIZE, GL_BO_CPU, "code") || bo(&gl_scr.tls, G3D_TLS_SIZE, 0, "local memory") ||
        bo(&gl_scr.stack, G3D_STACK_SIZE, 0, "stack") || bo(&gl_scr.txc, G3D_TXC_SIZE, GL_BO_CPU, "TIC/TSC") ||
        bo(&gl_scr.cb, 4 * G3D_CB_MAX, 0, "constants") || bo(&gl_scr.ring, GL_RING_SIZE, GL_BO_CPU, "vertex ring") ||
        bo(&gl_scr.staging, GL_STAGING_SIZE, GL_BO_CPU, "staging") ||
        !(gl_scr.progs = (struct gl_prog *)gl_alloc(GL_MAX_PROGS * sizeof(struct gl_prog)))) {
        screen_free();
        return 1;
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

u32 gl_kick(void)
{
    u32 seq, s;
    if (!gl_scr.open || gl_scr.lost) return 0;
    seq = gl_scr.os.kick(gl_scr.os.ctx);
    if (!seq) {
        gl_scr.lost = 1;
        gl_log("kick failed: the channel is lost");
        return 0;
    }
    for (s = 0; s < GL_RING_SEGS; s++)
        if (gl_scr.ring_used & (1u << s)) gl_scr.ring_seq[s] = seq;
    gl_scr.ring_used = 0;
    if (gl_scr.fb) gl_scr.fb->last_seq = seq;
    gl_scr.last_seq = seq;
    gl_scr.st_kicks++;
    gl_tex_kicked(seq);
    return seq;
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
    if (!seq || gl_scr.lost) return gl_scr.lost;
    if (gl_scr.os.passed(gl_scr.os.ctx, seq)) return 0;
    if (gl_scr.st_site == 1) gl_scr.st_wait_ring++;
    else if (gl_scr.st_site == 2) gl_scr.st_wait_swap++;
    else if (gl_scr.st_site == 3) gl_scr.st_wait_finish++;
    else gl_scr.st_wait_other++;
    if (gl_scr.os.wait(gl_scr.os.ctx, seq)) {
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
    gl_scr.st_site = 2;
    r = gl_wait(seq);
    gl_scr.st_site = 0;
    return r;
}

int gl_idle(void)
{
    u32 seq = gl_kick();
    if (!seq) return 1;
    return gl_wait(seq);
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
        gl_scr.st_site = 1;
        r = gl_wait(gl_scr.ring_seq[seg]);
        gl_scr.st_site = 0;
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
    c->dirty = GL_D_ALL;
    gl_scr.nctx++;
    return c;
}

void gl_drv_context_destroy(struct gl_context *c)
{
    if (!c) return;
    if (gl_cur == c) gl_cur = NULL;
    if (gl_scr.owner == c) gl_scr.owner = NULL;
    /* what it drew: the cost of a program's frames in one line (the array
     * draws copy their vertices into the ring, arrays.c) */
    if (c->stat.arr || c->stat.imm || c->stat.expanded)
        gl_log("context drew: %u array draws (%u K vertices in their ranges, %u KiB copied at most, %u K indices; "
               "%u more vertex by vertex), %u glBegin draws (%u K vertices); %u program changes, constants sent %u times "
               "(vertex), %u (pixel)",
               c->stat.arr, c->stat.arr_kv, c->stat.arr_kb, c->stat.arr_ki, c->stat.expanded, c->stat.imm, c->stat.imm_kv,
               c->stat.progs, c->stat.vsconst, c->stat.psconst);
    if (c->stat.arr || c->stat.imm || c->stat.expanded)
        gl_log("the process so far: %u kicks (%u after a draw, at %u words of commands); %u ring segments taken, %u after a kick of their own batch; fences waited "
               "for: %u by the ring, %u by the swap's lead, %u by glFinish (%u calls), %u by others",
               gl_scr.st_kicks, gl_scr.st_draw_kicks, GL_KICK_WORDS, gl_scr.st_seg, gl_scr.st_seg_kick, gl_scr.st_wait_ring, gl_scr.st_wait_swap,
               gl_scr.st_wait_finish, gl_scr.st_finish, gl_scr.st_wait_other);
    gl_tex_context_fini(c);
    gl_free(c->vbuf);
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
    gl_scr.st_site = 3;
    if (gl_fb_front(c)) gl_wait(gl_scr.last_seq);
    else gl_idle();
    gl_scr.st_site = 0;
}

void gli_Flush(struct gl_context *c)
{
    GL_OUTSIDE(c);
    if (!gl_fb_front(c)) gl_kick();
}
