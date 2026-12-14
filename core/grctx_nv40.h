/* SPDX-License-Identifier: MIT */
/*
 * grctx_nv40.h - the context program generator's state and its cp_*
 * helpers, for grctx_nv50.c only.
 *
 * Port of nouveau nvkm/engine/gr/ctxnv40.h (torvalds/linux @ 5b0764a53235,
 * all of it; the file carries no copyright line, its notice is the SPDX
 * MIT line, core/LICENSE.nouveau). The helpers are nouveau's line for line
 * but for these changes (docs/hw/ctxprog.md "The generator in the core"):
 *  - struct nvkm_grctx holds the parameters (device), the caller's image
 *    (data, data_size) for nvkm_gpuobj, and an error code and an overflow
 *    count, ours.
 *  - cp_out's BUG_ON is NV50_GRCTX_ERR_PROG: the word is counted in
 *    ctxprog_over, not written, and the generator runs on to its end.
 *  - gr_def writes through grctx_wo32, ours, which checks the bound.
 *  - grctx_ctor, ours, stands for nouveau's designated initialisers.
 */
#ifndef NV50CORE_GRCTX_NV40_H
#define NV50CORE_GRCTX_NV40_H
#include "grctx.h"

struct nvkm_grctx {
	const struct nv50_grctx_dev *device;

	enum {
		NVKM_GRCTX_PROG,
		NVKM_GRCTX_VALS
	} mode;
	u32 *ucode;
	u32 *data;		/* ours: the image, data_size bytes (nouveau: struct nvkm_gpuobj *) */
	u32 data_size;

	u32 ctxprog_max;
	u32 ctxprog_len;
	u32 ctxprog_reg;
	int ctxprog_label[32];
	u32 ctxvals_pos;
	u32 ctxvals_base;

	u32 ctxprog_over;	/* ours: words past ctxprog_max */
	int error;		/* ours: NV50_GRCTX_OK or the first NV50_GRCTX_ERR_* */
};

/* Ours: nv50_grctx_init's designated initialiser and nv50_grctx_fill's
 * compound literal, member by member (every other member zero). */
static inline void
grctx_ctor(struct nvkm_grctx *ctx, const struct nv50_grctx_dev *device, int vals)
{
	int i;

	ctx->device = device;
	ctx->mode = vals ? NVKM_GRCTX_VALS : NVKM_GRCTX_PROG;
	ctx->ucode = 0;
	ctx->data = 0;
	ctx->data_size = 0;
	ctx->ctxprog_max = 0;
	ctx->ctxprog_len = 0;
	ctx->ctxprog_reg = 0;
	for (i = 0; i < 32; i++)
		ctx->ctxprog_label[i] = 0;
	ctx->ctxvals_pos = 0;
	ctx->ctxvals_base = 0;
	ctx->ctxprog_over = 0;
	ctx->error = NV50_GRCTX_OK;
}

/* Ours, for nvkm_wo32(ctx->data, offset, data): a word of the image, and an
 * error instead of a write outside it. */
static inline void
grctx_wo32(struct nvkm_grctx *ctx, u32 offset, u32 data)
{
	if ((offset & 3) || offset >= ctx->data_size) {
		if (ctx->error == NV50_GRCTX_OK)
			ctx->error = NV50_GRCTX_ERR_VALS;
		return;
	}
	ctx->data[offset / 4] = data;
}

static inline void
cp_out(struct nvkm_grctx *ctx, u32 inst)
{
	u32 *ctxprog = ctx->ucode;

	if (ctx->mode != NVKM_GRCTX_PROG)
		return;

	/* BUG_ON(ctx->ctxprog_len == ctx->ctxprog_max); */
	if (ctx->ctxprog_len == ctx->ctxprog_max) {
		if (ctx->error == NV50_GRCTX_OK)
			ctx->error = NV50_GRCTX_ERR_PROG;
		ctx->ctxprog_over++;
		return;
	}
	ctxprog[ctx->ctxprog_len++] = inst;
}

static inline void
cp_lsr(struct nvkm_grctx *ctx, u32 val)
{
	cp_out(ctx, CP_LOAD_SR | val);
}

static inline void
cp_ctx(struct nvkm_grctx *ctx, u32 reg, u32 length)
{
	ctx->ctxprog_reg = (reg - 0x00400000) >> 2;

	ctx->ctxvals_base = ctx->ctxvals_pos;
	ctx->ctxvals_pos = ctx->ctxvals_base + length;

	if (length > (CP_CTX_COUNT >> CP_CTX_COUNT_SHIFT)) {
		cp_lsr(ctx, length);
		length = 0;
	}

	cp_out(ctx, CP_CTX | (length << CP_CTX_COUNT_SHIFT) | ctx->ctxprog_reg);
}

static inline void
cp_name(struct nvkm_grctx *ctx, int name)
{
	u32 *ctxprog = ctx->ucode;
	int i;

	if (ctx->mode != NVKM_GRCTX_PROG)
		return;

	ctx->ctxprog_label[name] = ctx->ctxprog_len;
	for (i = 0; i < ctx->ctxprog_len; i++) {
		if ((ctxprog[i] & 0xfff00000) != 0xff400000)
			continue;
		if ((ctxprog[i] & CP_BRA_IP) != ((name) << CP_BRA_IP_SHIFT))
			continue;
		ctxprog[i] = (ctxprog[i] & 0x00ff00ff) |
			     (ctx->ctxprog_len << CP_BRA_IP_SHIFT);
	}
}

static inline void
_cp_bra(struct nvkm_grctx *ctx, u32 mod, int flag, int state, int name)
{
	int ip = 0;

	if (mod != 2) {
		ip = ctx->ctxprog_label[name] << CP_BRA_IP_SHIFT;
		if (ip == 0)
			ip = 0xff000000 | (name << CP_BRA_IP_SHIFT);
	}

	cp_out(ctx, CP_BRA | (mod << 18) | ip | flag |
		    (state ? 0 : CP_BRA_IF_CLEAR));
}
#define cp_bra(c, f, s, n) _cp_bra((c), 0, CP_FLAG_##f, CP_FLAG_##f##_##s, n)
#define cp_cal(c, f, s, n) _cp_bra((c), 1, CP_FLAG_##f, CP_FLAG_##f##_##s, n)
#define cp_ret(c, f, s) _cp_bra((c), 2, CP_FLAG_##f, CP_FLAG_##f##_##s, 0)

static inline void
_cp_wait(struct nvkm_grctx *ctx, int flag, int state)
{
	cp_out(ctx, CP_WAIT | flag | (state ? CP_WAIT_SET : 0));
}
#define cp_wait(c, f, s) _cp_wait((c), CP_FLAG_##f, CP_FLAG_##f##_##s)

static inline void
_cp_set(struct nvkm_grctx *ctx, int flag, int state)
{
	cp_out(ctx, CP_SET | flag | (state ? CP_SET_1 : 0));
}
#define cp_set(c, f, s) _cp_set((c), CP_FLAG_##f, CP_FLAG_##f##_##s)

static inline void
cp_pos(struct nvkm_grctx *ctx, int offset)
{
	ctx->ctxvals_pos = offset;
	ctx->ctxvals_base = ctx->ctxvals_pos;

	cp_lsr(ctx, ctx->ctxvals_pos);
	cp_out(ctx, CP_SET_CONTEXT_POINTER);
}

static inline void
gr_def(struct nvkm_grctx *ctx, u32 reg, u32 val)
{
	if (ctx->mode != NVKM_GRCTX_VALS)
		return;

	reg = (reg - 0x00400000) / 4;
	reg = (reg - ctx->ctxprog_reg) + ctx->ctxvals_base;

	grctx_wo32(ctx, reg * 4, val);
}
#endif
