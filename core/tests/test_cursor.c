/* SPDX-License-Identifier: MIT */
/*
 * test_cursor.c - the hardware cursor (core/disp/curs.c, modesetting M8)
 * over the fake OS layer: the conversion of USER's CURSORSHAPE into the
 * engine's image (the AND/XOR model in the XOR composition the card showed,
 * docs/history/hardware-2026-12-13.md 2026-11-08 M8: opaque, transparent, inverting and colour-XOR
 * pixels, the 64x64 layout with 256-byte rows, mono and 8/16/32 bpp colour
 * cursors, the verdicts for shapes the hardware cannot take), the cursor
 * PIO channel's init/fini register sequence, the position writes with
 * negative coordinates, and the head's cursor methods and their checks. No
 * hardware.
 */
#include "testcore.h"
#include "disp/disp.h"

static struct nv50_core core;

static u32 bar1_32(u64 off)
{
    u8 *b = fake_bar1(NULL);
    u32 v;
    memcpy(&v, b + off, 4);
    return v;
}

static void setbit(u8 *m, u32 pitch, u32 x, u32 y, int v)
{
    if (v) m[y * pitch + x / 8] |= (u8)(0x80 >> (x & 7));
    else   m[y * pitch + x / 8] &= (u8)~(0x80 >> (x & 7));
}

/* a 32x32 mono shape: AND all 1 (transparent), XOR all 0 */
static void mono_shape(struct nv50_cursor_set_in *in, u8 *bits, u32 w, u32 h)
{
    memset(in, 0, sizeof *in);
    in->width = w;
    in->height = h;
    in->and_pitch = (w + 7) / 8;
    in->xor_bpp = 1;
    in->bits_size = in->and_pitch * h * 2;
    memset(bits, 0xff, in->and_pitch * h);
    memset(bits + in->and_pitch * h, 0x00, in->and_pitch * h);
}

static void test_convert_mono(void)
{
    struct nv50_cursor_set_in in;
    struct nv50_cursor_conv cv;
    u8 bits[64 * 8 * 2];
    u32 *img = malloc(NV50_CURS_IMAGE_BYTES);
    u8 *and_, *xor_;
    u32 x, y;

    /* an arrow-like block: rows 0..9, columns 0..9: the outline black (AND 0
     * XOR 0), the inside white (AND 0 XOR 1), pixel (12, 0) inverting (AND 1
     * XOR 1), the rest transparent */
    mono_shape(&in, bits, 32, 32);
    in.hot_x = 1; in.hot_y = 2;
    and_ = bits; xor_ = bits + 128;
    for (y = 0; y < 10; y++)
        for (x = 0; x < 10; x++) {
            setbit(and_, 4, x, y, 0);
            setbit(xor_, 4, x, y, !(x == 0 || y == 0 || x == 9 || y == 9));
        }
    setbit(xor_, 4, 12, 0, 1);
    memset(img, 0xaa, NV50_CURS_IMAGE_BYTES);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(cv.mode, NV50_CURSOR_HW);
    CHECK_EQ(cv.comp, NV50_CURSOR_COMP_XOR);
    CHECK_EQ(cv.size, 64);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_NONE);
    CHECK_EQ(cv.n_opaque, 100);
    CHECK_EQ(cv.n_invert, 1);
    CHECK_EQ(cv.n_clear, 32 * 32 - 101);
    /* the 64x64 layout: row y at y * 64 words */
    CHECK_EQ(img[0 * 64 + 0], 0xff000000u);              /* outline: opaque black */
    CHECK_EQ(img[9 * 64 + 9], 0xff000000u);
    CHECK_EQ(img[1 * 64 + 1], 0xffffffffu);              /* inside: opaque white */
    CHECK_EQ(img[5 * 64 + 8], 0xffffffffu);
    CHECK_EQ(img[0 * 64 + 12], 0x00ffffffu);             /* inverting: alpha 0, colour all ones */
    CHECK_EQ(img[0 * 64 + 11], 0);                       /* transparent */
    CHECK_EQ(img[10 * 64 + 0], 0);
    CHECK_EQ(img[31 * 64 + 31], 0);
    CHECK_EQ(img[32 * 64 + 0], 0);                       /* beyond the shape: cleared, not the 0xaa fill */
    CHECK_EQ(img[63 * 64 + 63], 0);
    CHECK_EQ(img[0 * 64 + 32], 0);
    /* the I-beam: inverting pixels only */
    mono_shape(&in, bits, 32, 32);
    for (y = 0; y < 32; y++) { setbit(xor_, 4, 7, y, 1); setbit(xor_, 4, 8, y, 1); }
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(cv.n_opaque, 0); CHECK_EQ(cv.n_invert, 64); CHECK_EQ(cv.comp, NV50_CURSOR_COMP_XOR);
    CHECK_EQ(img[15 * 64 + 7], 0x00ffffffu);
    CHECK_EQ(img[15 * 64 + 6], 0);
    /* an empty shape (SetCursor with nothing visible): OFF */
    mono_shape(&in, bits, 32, 32);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_OFF);
    CHECK_EQ(cv.n_clear, 1024);
    /* sizes: 64x64 is the largest, 65 is the DIB engine's; 1x1 works; an
     * odd width with a wider AND pitch (cbWidth 4 for 20 pixels) */
    mono_shape(&in, bits, 64, 64);
    setbit(bits, 8, 63, 63, 0);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(img[63 * 64 + 63], 0xff000000u);
    mono_shape(&in, bits, 65, 10);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_SIZE);
    mono_shape(&in, bits, 10, 65);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_SIZE);
    mono_shape(&in, bits, 0, 10);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    mono_shape(&in, bits, 20, 20);
    in.and_pitch = 4;
    in.bits_size = 4 * 20 * 2;
    memset(bits, 0xff, 80); memset(bits + 80, 0, 80);
    setbit(bits, 4, 19, 19, 0);
    setbit(bits + 80, 4, 19, 19, 1);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(cv.n_opaque, 1);
    CHECK_EQ(img[19 * 64 + 19], 0xffffffffu);
    /* too few bytes, a pitch too small, a depth the converter does not take */
    in.bits_size = 4 * 20 * 2 - 1;
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_FORMAT);
    in.bits_size = 4 * 20 * 2; in.and_pitch = 2;
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_FORMAT);
    in.and_pitch = 4; in.xor_bpp = 24; in.bits_size = 80 + 20 * 20 * 3;
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_SOFT);
    CHECK_EQ(cv.reason, NV50_CURSOR_WHY_FORMAT);
    free(img);
}

static void test_convert_colour(void)
{
    struct nv50_cursor_set_in in;
    struct nv50_cursor_conv cv;
    u8 *bits = calloc(1, 64 * 8 + 64 * 64 * 4);
    u32 *img = malloc(NV50_CURS_IMAGE_BYTES);
    u32 pal[256], i, c;
    u8 *px;

    /* 32 bpp, 32x32: xRGB rows of 128 bytes after the 128-byte AND mask;
     * AND 0 opaque colour, AND 1 with a colour: screen ^ colour, AND 1
     * with 0: transparent */
    memset(&in, 0, sizeof in);
    in.width = in.height = 32; in.and_pitch = 4; in.xor_bpp = 32;
    in.bits_size = 128 + 32 * 32 * 4;
    memset(bits, 0xff, 128);
    px = bits + 128;
    c = 0x00ff8000; memcpy(px + (3 * 32 + 5) * 4, &c, 4); setbit(bits, 4, 5, 3, 0);
    c = 0xff000000; memcpy(px + (3 * 32 + 6) * 4, &c, 4); setbit(bits, 4, 6, 3, 0);   /* the x byte is ignored */
    c = 0x000000ff; memcpy(px + (4 * 32 + 5) * 4, &c, 4);                             /* AND 1: screen ^ blue */
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(cv.n_opaque, 2); CHECK_EQ(cv.n_invert, 1); CHECK_EQ(cv.n_clear, 1021);
    CHECK_EQ(img[3 * 64 + 5], 0xffff8000u);
    CHECK_EQ(img[3 * 64 + 6], 0xff000000u);
    CHECK_EQ(img[4 * 64 + 5], 0x000000ffu);
    CHECK_EQ(img[4 * 64 + 6], 0);
    /* 16 bpp (R5G6B5), rows of 64 bytes: the fields expanded by replication */
    in.xor_bpp = 16; in.bits_size = 128 + 32 * 32 * 2;
    memset(px, 0, 32 * 32 * 4);
    px[(0 * 32 + 0) * 2] = 0x00; px[(0 * 32 + 0) * 2 + 1] = 0xf8;  setbit(bits, 4, 0, 0, 0);   /* 0xf800 red */
    px[(0 * 32 + 1) * 2] = 0xe0; px[(0 * 32 + 1) * 2 + 1] = 0x07;  setbit(bits, 4, 1, 0, 0);   /* 0x07e0 green */
    px[(0 * 32 + 2) * 2] = 0x1f; px[(0 * 32 + 2) * 2 + 1] = 0x00;  setbit(bits, 4, 2, 0, 0);   /* 0x001f blue */
    px[(0 * 32 + 3) * 2] = 0x41; px[(0 * 32 + 3) * 2 + 1] = 0x08;  setbit(bits, 4, 3, 0, 0);   /* 0x0841: 1, 2, 1 */
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(img[0], 0xffff0000u);
    CHECK_EQ(img[1], 0xff00ff00u);
    CHECK_EQ(img[2], 0xff0000ffu);
    CHECK_EQ(img[3], 0xff080808u);
    CHECK_EQ(cv.n_opaque, 6);                            /* (5,3) and (6,3) are still AND 0 */
    /* 8 bpp: palette indices, through the palette given, or a grey ramp */
    for (i = 0; i < 256; i++) pal[i] = 0x00123400u | i;
    in.xor_bpp = 8; in.bits_size = 128 + 32 * 32;
    memset(px, 0, 32 * 32 * 4);
    px[0 * 32 + 0] = 7;
    px[0 * 32 + 1] = 200;
    px[9 * 32 + 9] = 3;                                  /* AND 1: screen ^ palette[3] */
    CHECK_EQ(nv50_cursor_convert(&in, bits, pal, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(img[0], 0xff123407u);
    CHECK_EQ(img[1], 0xff1234c8u);
    CHECK_EQ(img[9 * 64 + 9], 0x00123403u);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(img[0], 0xff070707u);
    CHECK_EQ(img[1], 0xffc8c8c8u);
    /* a colour cursor with a packed pitch for an odd width: 20 px at 32 bpp
     * is 80 bytes a row (vmdisp9x's rule), the AND mask 3 bytes */
    memset(&in, 0, sizeof in);
    in.width = in.height = 20; in.and_pitch = 3; in.xor_bpp = 32;
    in.bits_size = 60 + 80 * 20;
    memset(bits, 0xff, 60);
    px = bits + 60;
    memset(px, 0, 80 * 20);
    c = 0x00a0b0c0; memcpy(px + 19 * 80 + 19 * 4, &c, 4); setbit(bits, 3, 19, 19, 0);
    CHECK_EQ(nv50_cursor_convert(&in, bits, NULL, img, &cv), NV50_CURSOR_HW);
    CHECK_EQ(img[19 * 64 + 19], 0xffa0b0c0u);
    CHECK_EQ(cv.n_opaque, 1);
    free(bits);
    free(img);
}

/* the cursor channel on the fake card: nv50_disp_init brings it up after
 * the core channel (the pioc_init sequence and its error interrupt), the
 * position writes, the head methods, the fini order */
static void test_channel(void)
{
    struct nv50_disp *d;
    struct nv50_disp_cursor cur;
    u64 push, off;
    u32 p, seq_init;

    CHECK(test_bringup(&core, NULL, 1) == NV50_OK);
    fake_set_reg(0x101000, 0x00400000);
    nv50_disp_hooks.fake_update_done = 1;
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
    d = core.disp;
    CHECK(d != NULL);
    if (!d) return;
    CHECK(d->curs.init);
    CHECK_EQ(fake_reg(0x610270), 0x00010001);           /* nv50_disp_pioc_init: 0x2000, then 1; the fake raises state 1 */
    CHECK_EQ(fake_reg_writes(0x610270), 2);
    CHECK_EQ(fake_reg(0x610028), 0x01810000);           /* error interrupts: core (16), the cursors of head 0 (23) and head 1 (24) */
    CHECK(fake_reg_write_seq(0x610270) > fake_reg_write_seq(0x610200));  /* after the core channel */
    seq_init = fake_reg_write_seq(0x610270);

    /* positions: x in 15:0, y in 31:16, signed; UPDATE after each */
    CHECK_EQ(nv50_curs_point(&core, 100, 200), NV50_OK);
    CHECK_EQ(fake_reg(0x647084), 0x00c80064);
    CHECK_EQ(fake_reg(0x647080), 0);
    CHECK_EQ(fake_reg_writes(0x647080), 1);
    CHECK(fake_reg_write_seq(0x647084) < fake_reg_write_seq(0x647080));
    CHECK_EQ(nv50_curs_point(&core, -6, -20), NV50_OK);
    CHECK_EQ(fake_reg(0x647084), 0xffecfffau);
    CHECK_EQ(fake_reg_writes(0x647080), 2);
    CHECK_EQ(d->curs.points, 2);
    CHECK_EQ(d->curs.free_waits, 0);
    /* no room: FREE below 4 for good -> timeout, logged once, counted */
    fake_set_reg(0x647008, 2);
    CHECK_EQ(nv50_curs_point(&core, 1, 1), NV50_ERR_TIMEOUT);
    CHECK_EQ(fake_reg_writes(0x647080), 2);
    CHECK_EQ(d->curs.free_waits, 1); CHECK_EQ(d->curs.free_timeouts, 1);
    fake_set_reg(0x647008, 4);

    /* the head's methods: CONTROL_CURSOR ENABLE | A8R8G8B8 | W64_H64 | XOR,
     * OFFSET_CURSOR origin >> 8, CONTEXT_DMA_CURSOR the VRAM handle, UPDATE */
    push = d->core.push->vram_offset;
    off = core.vram_rsvd_head + 0x100000;
    memset(&cur, 0, sizeof cur);
    cur.enable = NV_TRUE; cur.size = 64; cur.comp = NV50_CURSOR_COMP_XOR; cur.vram_offset = off;
    p = d->core.cur;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 0) * 4), nv50_evo_hdr(0x0880, 1)); CHECK_EQ(bar1_32(push + (p + 1) * 4), 0xa5000000u);
    CHECK_EQ(bar1_32(push + (p + 2) * 4), nv50_evo_hdr(0x0884, 1)); CHECK_EQ(bar1_32(push + (p + 3) * 4), (u32)(off >> 8));
    CHECK_EQ(bar1_32(push + (p + 4) * 4), nv50_evo_hdr(0x089c, 1)); CHECK_EQ(bar1_32(push + (p + 5) * 4), NV50_DISP_HANDLE_VRAM);
    CHECK_EQ(bar1_32(push + (p + 6) * 4), nv50_evo_hdr(0x0080, 2)); CHECK_EQ(bar1_32(push + (p + 7) * 4), 0);
    CHECK_EQ(d->core.cur, p + 9);
    CHECK_EQ(fake_reg(0x640000), (p + 9) << 2);
    /* 32x32 and alpha composition encode as nouveau's head507d_curs_set */
    cur.size = 32; cur.comp = NV50_CURSOR_COMP_ALPHA;
    p = d->core.cur;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x81000000u);
    /* off: head827d_curs_clr's words */
    p = d->core.cur;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, NULL), NV50_OK);
    CHECK_EQ(bar1_32(push + (p + 1) * 4), 0x05000000u);
    CHECK_EQ(bar1_32(push + (p + 3) * 4), 0);
    CHECK_EQ(bar1_32(push + (p + 5) * 4), 0);
    /* refused before anything is pushed: an unaligned image, one in the
     * VBIOS's VRAM (rule 6), a bad size or composition, a bad head */
    p = d->core.cur;
    cur.size = 64; cur.comp = NV50_CURSOR_COMP_XOR;
    cur.vram_offset = off + 0x80;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_ERR_INVAL);
    cur.vram_offset = 0x1000;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_ERR_INVAL);
    cur.vram_offset = core.vram_size - core.vram_rsvd_tail - 0x1000;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_ERR_INVAL);
    cur.vram_offset = off; cur.size = 48;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_ERR_INVAL);
    cur.size = 64; cur.comp = 3;
    CHECK_EQ(nv50_disp_set_cursor(&core, 0, &cur), NV50_ERR_INVAL);
    cur.comp = 0;
    CHECK_EQ(nv50_disp_set_cursor(&core, 2, &cur), NV50_ERR_HW);
    CHECK_EQ(d->core.cur, p);

    /* an ERROR interrupt naming chid 7 (INTR_0 bit 23, rnndb
     * FIFO_ERR_CURSOR_0) is acked and recorded on the cursor channel, not
     * the core's; the record words are read, the undocumented per-channel
     * ack is not written (disp.c intr_error) */
    fake_set_reg(0x610020, 0x00800000);
    fake_set_reg(0x6100b8, 0x00004084);
    fake_set_reg(0x6100bc, 0x12345678);
    nv50_disp_intr(&core);
    CHECK_EQ(d->curs.errored, 1);
    CHECK_EQ(d->curs.err_addr, 0x00004084);
    CHECK_EQ(d->curs.err_data, 0x12345678);
    CHECK_EQ(d->core.errored, 0);
    CHECK_EQ(fake_reg(0x6100b8), 0x00004084);
    CHECK_EQ(fake_reg(0x610020), 0);                    /* the status bit acked */
    CHECK_EQ(d->errors, 1);
    CHECK_EQ(d->intr0_unknown_n, 0);
    nv50_disp_log_isr(&core);

    /* the fini: the cursor channel deactivated (bit 0 off, its interrupt
     * off) before the core channel */
    nv50_disp_fini(&core);
    CHECK_EQ(fake_reg(0x610270) & 0x00030001, 0);
    CHECK_EQ(fake_reg(0x610028), 0);
    CHECK(fake_reg_write_seq(0x610270) > seq_init);
    CHECK(fake_reg_write_seq(0x610270) < fake_reg_write_seq(0x610200));
    CHECK_EQ(nv50_curs_point(&core, 1, 1), NV50_ERR_HW);

    /* the test hook: an engine without the cursor channel */
    nv50_disp_hooks.no_curs = 1;
    CHECK_EQ(nv50_disp_init(&core, NULL), NV50_OK);
    CHECK(core.disp && !core.disp->curs.init);
    CHECK_EQ(fake_reg(0x610028), 0x00010000);
    CHECK_EQ(nv50_curs_point(&core, 1, 1), NV50_ERR_HW);
    nv50_disp_fini(&core);
    nv50_disp_hooks.no_curs = 0;
}

int main(void)
{
    test_convert_mono();
    test_convert_colour();
    test_channel();
    nv50_core_fini(&core);
    if (fails) { fprintf(stderr, "test_cursor: %d failure(s)\n", fails); return 1; }
    printf("test_cursor: ok\n");
    return 0;
}
