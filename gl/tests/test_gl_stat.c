/* SPDX-License-Identifier: MIT */
/* test_gl_stat.c - the statistics a context's last log lines give
 * (docs/history/plans/gl-perf-plan.md GP0): the bytes really copied into the
 * vertex ring (raw, converted, locked, immediate) against what each draw
 * has to copy, the command words kicked against the words the fake
 * channel was given (exactly, and within the unused end of the ring when
 * the pushbuffer goes round), the microseconds each wait site spends in
 * gl_os.wait, and what glFinish finds: the words not kicked yet and the
 * kicked batches the GPU has not finished (a GPU that lags, searched over
 * the last GL_KH_N kicks). */
#include "gltest.h"

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

static u32 kib(u32 k, u32 b) { return k * 1024u + b; }
static u32 words_kicked(void) { return kib(gl_scr.st_words_k, gl_scr.st_words); }

static float vb[64][4];                 /* x, y, z, colour bytes: interleaved, stride 16 */
static GLshort sv[64][3];
static float fv[64][3];

static void fill(void)
{
    u32 i;
    for (i = 0; i < 64; i++) {
        u8 col[4] = { (u8)i, (u8)(255 - i), 7, 255 };
        vb[i][0] = (float)i;
        vb[i][1] = (float)(i % 5);
        vb[i][2] = 0.0f;
        memcpy(&vb[i][3], col, 4);
        sv[i][0] = (GLshort)i;
        sv[i][1] = (GLshort)(i % 3);
        sv[i][2] = 0;
        fv[i][0] = (float)i;
        fv[i][1] = 1.0f;
        fv[i][2] = 0.0f;
    }
}

/* each kind of copy counts the bytes it writes, nothing else */
static void copies(void)
{
    u32 raw0, conv0, lock0, imm0, reuse0;
    G(VertexPointer)(3, GL_FLOAT, 16, vb);
    G(ColorPointer)(4, GL_UNSIGNED_BYTE, 16, &vb[0][3]);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(EnableClientState)(GL_COLOR_ARRAY);
    raw0 = kib(C->stat.raw_kb, C->stat.raw_b);
    conv0 = kib(C->stat.conv_kb, C->stat.conv_b);
    /* interleaved: one block, from the first position to the last colour's end */
    G(DrawArrays)(GL_TRIANGLES, 0, 9);
    CHECKF(kib(C->stat.raw_kb, C->stat.raw_b) - raw0 == 8 * 16 + 16, "raw %u",
           kib(C->stat.raw_kb, C->stat.raw_b) - raw0);
    CHECK(kib(C->stat.conv_kb, C->stat.conv_b) == conv0);
    /* short positions: converted to three floats each, the colours raw */
    G(VertexPointer)(3, GL_SHORT, 0, sv);
    raw0 = kib(C->stat.raw_kb, C->stat.raw_b);
    G(DrawArrays)(GL_TRIANGLES, 3, 6);
    CHECKF(kib(C->stat.conv_kb, C->stat.conv_b) - conv0 == 6 * 12, "converted %u",
           kib(C->stat.conv_kb, C->stat.conv_b) - conv0);
    CHECK(kib(C->stat.raw_kb, C->stat.raw_b) - raw0 == 5 * 16 + 4);
    G(DisableClientState)(GL_COLOR_ARRAY);
    /* locked: copied once for the locked range, reused by the next draw */
    G(VertexPointer)(3, GL_FLOAT, 0, fv);
    lock0 = kib(C->stat.lock_kb, C->stat.lock_b);
    reuse0 = C->stat.lock_reuse;
    raw0 = kib(C->stat.raw_kb, C->stat.raw_b);
    X(LockArraysEXT)(0, 8);
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 8);
    G(DrawArrays)(GL_TRIANGLE_STRIP, 2, 6);
    X(UnlockArraysEXT)();
    CHECKF(kib(C->stat.lock_kb, C->stat.lock_b) - lock0 == 7 * 12 + 12, "locked %u",
           kib(C->stat.lock_kb, C->stat.lock_b) - lock0);
    CHECK(C->stat.lock_reuse - reuse0 == 1);
    CHECK(kib(C->stat.raw_kb, C->stat.raw_b) == raw0);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    /* immediate: the compact layout's 36 bytes a vertex */
    imm0 = kib(C->stat.imm_kb, C->stat.imm_b);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(0, 0);
    G(Vertex2f)(1, 0);
    G(Vertex2f)(0, 1);
    G(End)();
    CHECK(kib(C->stat.imm_kb, C->stat.imm_b) - imm0 == 3 * GL_VTX_BYTES);
    G(Flush)();
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* the words kicked are the words the channel got; a wrap of the
 * pushbuffer counts its unused end too */
static void words(void)
{
    static GLushort idx[3000];
    u32 i, wraps0 = 0;
    u64 fw0;
    G(Flush)();
    CHECKF(words_kicked() == (u32)F.words, "kicked %u, the channel got %u", words_kicked(), (u32)F.words);
    for (i = 0; i < 3000; i++) idx[i] = (GLushort)(i % 9);
    G(VertexPointer)(3, GL_FLOAT, 16, vb);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    fw0 = F.words;
    wraps0 = (u32)(fw0 / (1u << 18));
    for (i = 0; i < 240; i++) G(DrawElements)(GL_TRIANGLES, 3000, GL_UNSIGNED_SHORT, idx);
    G(Flush)();
    G(DisableClientState)(GL_VERTEX_ARRAY);
    CHECK(F.words - fw0 > (1u << 18));  /* the pushbuffer (1 MiB) went round */
    CHECKF(words_kicked() >= (u32)F.words && words_kicked() - (u32)F.words <= 2048u * ((u32)(F.words >> 18) - wraps0 + 1),
           "kicked %u, the channel got %u", words_kicked(), (u32)F.words);
    /* a kick just before the ring's end, then a draw that does not fit:
     * pb_space goes back to word 0 without a segment to close (found in
     * the VM: the count went 4 G words up each time) */
    {
        struct pb *p = gl_scr.pb;
        u32 k0 = words_kicked(), f0 = (u32)F.words;
        while (p->cur < p->size_words - 4) {
            pb_space(p, 1);
            pb_push(p, 0);              /* a header of no words: nothing for the decoder */
        }
        G(Flush)();
        CHECK(p->cur > p->size_words - 40 && p->cur == p->seg_start);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(DrawElements)(GL_TRIANGLES, 300, GL_UNSIGNED_SHORT, idx);
        G(Flush)();
        G(DisableClientState)(GL_VERTEX_ARRAY);
        CHECKF(words_kicked() - k0 >= (u32)F.words - f0 && words_kicked() - k0 - ((u32)F.words - f0) < 40,
               "kicked %u, the channel got %u", words_kicked() - k0, (u32)F.words - f0);
    }
}

/* glFinish against a GPU that lags: the batches not done, the words not
 * kicked, the time in the wait */
static void finish(void)
{
    static const float v[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    u64 fw0 = 0, fw1;
    u32 seqs[6], i, busy0, busyw0, unk0, w0, us0;
    G(VertexPointer)(3, GL_FLOAT, 0, v);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(Finish)();                        /* everything done before */
    F.lag = 1;
    F.done_seq = F.seq;
    F.wait_us = 700;
    busy0 = gl_scr.st_fin_busy;
    busyw0 = kib(gl_scr.st_fin_busy_k, gl_scr.st_fin_busy_w);
    unk0 = kib(gl_scr.st_fin_unk_k, gl_scr.st_fin_unk);
    w0 = gl_scr.st_wait[GL_WS_FINISH];
    us0 = (u32)gl_scr.st_wait_us[GL_WS_FINISH];
    /* five batches; the GPU has done the first two */
    for (i = 0; i < 5; i++) {
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        G(Flush)();
        seqs[i] = F.seq;
        if (i == 1) fw0 = F.words;
    }
    F.done_seq = seqs[1];
    fw1 = F.words;
    G(DrawArrays)(GL_TRIANGLES, 0, 3);  /* not kicked yet */
    G(Finish)();
    seqs[5] = F.seq;
    CHECKF(gl_scr.st_fin_busy - busy0 == 3, "%u batches not done", gl_scr.st_fin_busy - busy0);
    CHECKF(kib(gl_scr.st_fin_busy_k, gl_scr.st_fin_busy_w) - busyw0 == (u32)(fw1 - fw0), "%u words not done, %u kicked",
           kib(gl_scr.st_fin_busy_k, gl_scr.st_fin_busy_w) - busyw0, (u32)(fw1 - fw0));
    /* glFinish's own kick: the draw's words and the fence's two */
    CHECKF(kib(gl_scr.st_fin_unk_k, gl_scr.st_fin_unk) - unk0 == (u32)(F.words - fw1) - 2, "%u words not kicked of %u",
           kib(gl_scr.st_fin_unk_k, gl_scr.st_fin_unk) - unk0, (u32)(F.words - fw1));
    CHECK(gl_scr.st_wait[GL_WS_FINISH] - w0 == 1 && (u32)gl_scr.st_wait_us[GL_WS_FINISH] - us0 == 700);
    CHECK(F.done_seq == seqs[5]);
    /* the GPU kept up: one look, nothing busy */
    busy0 = gl_scr.st_fin_busy;
    G(DrawArrays)(GL_TRIANGLES, 0, 3);
    G(Flush)();
    F.done_seq = F.seq;
    G(Finish)();
    CHECK(gl_scr.st_fin_busy == busy0 && gl_scr.st_wait[GL_WS_FINISH] - w0 == 2 &&
          (u32)gl_scr.st_wait_us[GL_WS_FINISH] - us0 == 1400);
    /* more batches behind than glFinish looks back over: GL_KH_N */
    for (i = 0; i < GL_KH_N + 6; i++) {
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        G(Flush)();
    }
    G(Finish)();
    CHECK(gl_scr.st_fin_busy - busy0 == GL_KH_N);
    /* the ring's wait has its own site */
    CHECK(gl_scr.st_wait[GL_WS_RING] == 0 && gl_scr.st_wait[GL_WS_SWAP] == 0);
    F.lag = 0;
    G(DisableClientState)(GL_VERTEX_ARRAY);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;       /* glLockArraysEXT before its caps row */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Disable)(GL_DITHER);
    fill();
    copies();
    words();
    finish();
    CHECK(F.bad_headers == 0);
    /* the context's lines: the last one is glFinish's */
    gl_drv_make_current(NULL, NULL);
    gl_drv_context_destroy(C);
    C = NULL;
    CHECKF(strstr(F.last_line, "glFinish found") && strstr(F.last_line, "kicked batches"), "[%s]", F.last_line);
    teardown();
    return done("test_gl_stat");
}
