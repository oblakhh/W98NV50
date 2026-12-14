/*
 * crosscheck.c - the core's context program generator (core/grctx_nv50.c)
 * against nouveau's own (nvkm/engine/gr/ctxnv50.c, built from the file
 * given at build time: ref/linux for make ctxprog-check) over a sweep of
 * chipsets, unit masks and RAM types, in one process. For each input both
 * run their two calls as nouveau makes them (docs/hw/ctxprog.md "How the
 * harness reproduces nouveau"), and the program, the context size and the
 * whole default image must be equal, or both must refuse (nouveau's BUG_ON
 * against the core's NV50_GRCTX_ERR_PROG). Any difference fails the run.
 *
 * nouveau's file is compiled with -Dnv50_grctx_init=nouveau_grctx_init
 * -Dnv50_grctx_fill=nouveau_grctx_fill and the shims of ./shim, as the
 * harness compiles it; this file is its fake device, as harness.c is.
 *
 * Usage: crosscheck [--quick]
 *   Per chipset ctxnv50.c knows: the bits of 0x1540 and the RAM types that
 *   change nouveau's output, measured by flipping each from a base, and
 *   checked against nv50_grctx_units_mask(); then the sweep:
 *   - chipset 0x92: every value of the bits that change its output (TPCs
 *     9:0, partitions 23:16, MPs 25:24: 2^20 masks), then 20000 random
 *     32-bit values;
 *   - every other chipset: every TPC pattern (bits 9:0) times the
 *     partition patterns 0x01, 0x03, ... 0xff and 0x55, 0xaa, 0x0e times
 *     every MP pattern, for each RAM type class that changes the output,
 *     then 20000 random 32-bit values.
 *   --quick takes every 16th TPC pattern and 2000 random values.
 * MIT, see LICENSE at the repository root.
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "shim/core/gpuobj.h"
#include "shim/subdev/fb.h"
#include "grctx.h"          /* core/, -I core */

int  nouveau_grctx_init(struct nvkm_device *, u32 *size);
void nouveau_grctx_fill(struct nvkm_device *, struct nvkm_gpuobj *);

#define PROG_MAX     512u
#define IMAGE_MAX    (4u << 20)     /* bytes: far above any context (NV50_GRCTX_SIZE_MAX) */
#define REG_UNITS    0x001540u
#define REG_UP_IDX   0x400324u
#define REG_UP_DATA  0x400328u

static void die(const char *fmt, u32 a, u32 b)
{
	fprintf(stderr, "crosscheck: ");
	fprintf(stderr, fmt, a, b);
	fputc('\n', stderr);
	exit(2);
}

/* ------------------------------------------------ nouveau's fake device */

static u32 cur_units;
static struct nvkm_ram fake_ram;
static struct nvkm_fb fake_fb = { &fake_ram };
static u32 writes_addr[PROG_MAX + 2], writes_data[PROG_MAX + 2];
static unsigned nwrites;
static int live_allocs;
static jmp_buf bug_jmp;

void shim_bug(const char *cond, const char *file, int line)
{
	(void)cond; (void)file; (void)line;
	longjmp(bug_jmp, 1);
}

void *shim_kmalloc(size_t size)
{
	void *p = malloc(size);
	if (p)
		live_allocs++;
	return p;
}

void shim_kfree(const void *p)
{
	if (p)
		live_allocs--;
	free((void *)p);
}

u32 nvkm_rd32(struct nvkm_device *device, u32 addr)
{
	(void)device;
	if (addr != REG_UNITS)
		die("nouveau's generator read register 0x%06x (units %08x): not modelled", addr, cur_units);
	return cur_units;
}

void nvkm_wr32(struct nvkm_device *device, u32 addr, u32 data)
{
	(void)device;
	if (nwrites == PROG_MAX + 2)
		die("more than %u register writes (units %08x)", PROG_MAX + 2, cur_units);
	writes_addr[nwrites] = addr;
	writes_data[nwrites] = data;
	nwrites++;
}

void nvkm_wo32(struct nvkm_gpuobj *obj, u32 offset, u32 data)
{
	if ((offset & 3) || offset >= obj->size)
		longjmp(bug_jmp, 2);
	obj->map[offset / 4] = data;
}

/* ------------------------------------------------ one input, both generators */

struct out {
	int err;            /* 0, or the reason it refused: 1 program too long, 2 value outside */
	u32 len, size;
	u32 prog[PROG_MAX];
	u32 *image;
};

static struct out nv, co;

static void run_nouveau(u32 chipset, u32 units, int ram, struct out *o)
{
	static struct nvkm_gpuobj obj;
	struct nvkm_device dev;
	volatile unsigned i;
	int j;

	o->err = 0;
	o->len = o->size = 0;
	cur_units = units;
	fake_ram.type = (enum nvkm_ram_type)ram;
	dev.chipset = chipset;
	dev.fb = &fake_fb;
	nwrites = 0;
	live_allocs = 0;
	if ((j = setjmp(bug_jmp)) != 0) {
		o->err = j;
		live_allocs = 0;    /* the BUG left nv50_grctx_init's kmalloc behind: free()d by no one */
		return;
	}
	if (nouveau_grctx_init(&dev, &o->size))
		die("nouveau_grctx_init failed (chipset %02x, units %08x)", chipset, units);
	if (live_allocs)
		die("nouveau_grctx_init leaked (chipset %02x, units %08x)", chipset, units);
	if (nwrites < 1 || writes_addr[0] != REG_UP_IDX || writes_data[0] != 0)
		die("unexpected upload start (chipset %02x, units %08x)", chipset, units);
	for (i = 1; i < nwrites; i++) {
		if (writes_addr[i] != REG_UP_DATA)
			die("unexpected upload write (chipset %02x, units %08x)", chipset, units);
		o->prog[i - 1] = writes_data[i];
	}
	o->len = nwrites - 1;
	if (o->size > IMAGE_MAX || (o->size & 3))
		die("context size 0x%x (units %08x)", o->size, units);
	memset(o->image, 0, o->size);   /* nvkm_gpuobj_new(.., zero = true, ..) */
	obj.map = o->image;
	obj.size = o->size;
	nwrites = 0;
	nouveau_grctx_fill(&dev, &obj);
	if (nwrites)
		die("nouveau_grctx_fill wrote %u registers (units %08x)", nwrites, units);
}

static void run_core(u32 chipset, u32 units, int ram, struct out *o)
{
	struct nv50_grctx_dev dev;
	int r;

	dev.chipset = chipset;
	dev.units = units;
	dev.ram_type = (u32)ram;
	o->err = 0;
	o->len = o->size = 0;
	r = nv50_grctx_init(&dev, o->prog, PROG_MAX, &o->len, &o->size);
	if (r == NV50_GRCTX_ERR_PROG) {
		if (o->len <= PROG_MAX)
			die("NV50_GRCTX_ERR_PROG with a length of %u (units %08x)", o->len, units);
		o->err = 1;
		return;
	}
	if (r != NV50_GRCTX_OK)
		die("nv50_grctx_init returned %u (units %08x)", (u32)r, units);
	if (o->size > IMAGE_MAX || (o->size & 3))
		die("context size 0x%x (units %08x)", o->size, units);
	/* the core zeroes the image itself: leave nouveau's last one in it */
	r = nv50_grctx_fill(&dev, o->image, o->size);
	if (r == NV50_GRCTX_ERR_VALS) {
		o->err = 2;
		return;
	}
	if (r != NV50_GRCTX_OK)
		die("nv50_grctx_fill returned %u (units %08x)", (u32)r, units);
}

/* ------------------------------------------------ the sweep */

struct tally {
	unsigned long runs, ok, refused, differ;
	u32 min_len, max_len, min_size, max_size;
};

static int verbose_left = 20;

static int same(const struct out *a, const struct out *b)
{
	if (a->err || b->err)
		return a->err == b->err;
	return a->len == b->len && a->size == b->size && !memcmp(a->prog, b->prog, a->len * 4) &&
	       !memcmp(a->image, b->image, a->size);
}

static void one(struct tally *t, u32 chipset, u32 units, int ram)
{
	run_nouveau(chipset, units, ram, &nv);
	run_core(chipset, units, ram, &co);
	t->runs++;
	if (!same(&nv, &co)) {
		t->differ++;
		if (verbose_left-- > 0)
			printf("DIFFERENCE chipset %02x units %08x ram %d: nouveau err %d len %u size 0x%x, core err %d len %u size 0x%x\n",
			       chipset, units, ram, nv.err, nv.len, nv.size, co.err, co.len, co.size);
		return;
	}
	if (nv.err) {
		t->refused++;
		return;
	}
	t->ok++;
	if (nv.len < t->min_len) t->min_len = nv.len;
	if (nv.len > t->max_len) t->max_len = nv.len;
	if (nv.size < t->min_size) t->min_size = nv.size;
	if (nv.size > t->max_size) t->max_size = nv.size;
}

/* nouveau's output for one input, kept apart for the measurements */
struct keep {
	int err;
	u32 len, size;
	u32 prog[PROG_MAX];
	u32 *image;
};

static void keep_nouveau(struct keep *k, u32 chipset, u32 units, int ram)
{
	run_nouveau(chipset, units, ram, &nv);
	k->err = nv.err;
	k->len = nv.len;
	k->size = nv.size;
	memcpy(k->prog, nv.prog, sizeof k->prog);
	if (!nv.err)
		memcpy(k->image, nv.image, nv.size);
}

static int differs_from(const struct keep *k)
{
	if (k->err || nv.err)
		return k->err != nv.err;
	return k->len != nv.len || k->size != nv.size || memcmp(k->prog, nv.prog, k->len * 4) ||
	       memcmp(k->image, nv.image, k->size);
}

/* The bits of 0x1540 whose flip changes nouveau's output from `base` */
static u32 sensitivity(struct keep *k, u32 chipset, u32 base, int ram)
{
	u32 mask = 0;
	int b;
	keep_nouveau(k, chipset, base, ram);
	for (b = 0; b < 32; b++) {
		run_nouveau(chipset, base ^ (1u << b), ram, &nv);
		if (differs_from(k))
			mask |= 1u << b;
	}
	return mask;
}

/* xorshift32: the same random values on every run */
static u32 rnd_state = 0x1540u;
static u32 rnd(void)
{
	u32 x = rnd_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return rnd_state = x;
}

static const struct { u32 chipset; const char *name; u32 base; } chips[] = {
	/* bases: envytools docs/hw/gpu.rst's maximal units (docs/hw/ctxprog.md table) */
	{ 0x50, "G80",   0x033f00ffu }, { 0x84, "G84",   0x03030003u }, { 0x86, "G86",   0x03030001u },
	{ 0x92, "G92",   0x030f00ffu }, { 0x94, "G94",   0x030f000fu }, { 0x96, "G96",   0x03030003u },
	{ 0x98, "G98",   0x01010001u }, { 0xa0, "GT200", 0x07ff03ffu }, { 0xa3, "GT215", 0x0703000fu },
	{ 0xa5, "GT216", 0x07030003u }, { 0xa8, "GT218", 0x03010001u }, { 0xaa, "MCP77", 0x01010001u },
	{ 0xac, "MCP79", 0x03010001u }, { 0xaf, "MCP89", 0x07030003u },
};

int main(int argc, char **argv)
{
	static struct keep base;
	static const u32 parts[] = { 0x01, 0x03, 0x07, 0x0f, 0x1f, 0x3f, 0x7f, 0xff, 0x55, 0xaa, 0x0e };
	struct tally all;
	unsigned c, quick = argc > 1 && !strcmp(argv[1], "--quick");
	unsigned long total_runs = 0, total_differ = 0;
	time_t t0 = time(NULL);
	int bad = 0;

	if (argc > 2 || (argc == 2 && !quick)) {
		fprintf(stderr, "usage: crosscheck [--quick]\n");
		return 2;
	}
	nv.image = malloc(IMAGE_MAX);
	co.image = malloc(IMAGE_MAX);
	base.image = malloc(IMAGE_MAX);
	if (!nv.image || !co.image || !base.image)
		die("out of memory (%u + %u bytes)", IMAGE_MAX, 2 * IMAGE_MAX);
	memset(&all, 0, sizeof all);

	for (c = 0; c < sizeof chips / sizeof chips[0]; c++) {
		u32 cs = chips[c].chipset, sens, msk, tpc, mp, mps, p, step = quick ? 16 : 1;
		int ram, ram_matters = 0, rams[2], nrams = 1, r;
		unsigned long nrand = quick ? 2000 : 20000, k;
		struct tally t;
		time_t tc = time(NULL);

		memset(&t, 0, sizeof t);
		t.min_len = t.min_size = 0xffffffffu;
		if (!nv50_grctx_known(cs)) {
			printf("chipset %02x: nv50_grctx_known() says no\n", cs);
			bad = 1;
		}
		/* the bits and the RAM types that matter, from the base and from
		 * the base with a TPC, a partition and an MP less */
		sens = sensitivity(&base, cs, chips[c].base, NVKM_RAM_TYPE_GDDR3);
		sens |= sensitivity(&base, cs, chips[c].base & ~0x01010001u, NVKM_RAM_TYPE_GDDR3);
		msk = nv50_grctx_units_mask(cs);
		keep_nouveau(&base, cs, chips[c].base, NVKM_RAM_TYPE_GDDR3);
		for (ram = 0; ram <= NVKM_RAM_TYPE_HBM2; ram++) {
			run_nouveau(cs, chips[c].base, ram, &nv);
			if (differs_from(&base)) {
				ram_matters = 1;
				if (ram != NVKM_RAM_TYPE_GDDR5)
					printf("chipset %02x: RAM type %d changes the output\n", cs, ram);
			}
		}
		rams[0] = NVKM_RAM_TYPE_GDDR3;
		if (ram_matters) {
			rams[1] = NVKM_RAM_TYPE_GDDR5;
			nrams = 2;
		}
		printf("chipset %02x %-5s: bits that matter %08x (nv50_grctx_units_mask %08x%s), RAM type %s\n", cs,
		       chips[c].name, sens, msk, (sens & ~msk) ? ", MISSES SOME" : "",
		       ram_matters ? "matters (GDDR5 or not)" : "does not matter");
		if (sens & ~msk)
			bad = 1;
		mps = cs < 0xa0 ? 4 : 16;
		for (r = 0; r < nrams; r++) {
			if (cs == 0x92) {
				/* every value of the bits that matter */
				for (tpc = 0; tpc < 0x400; tpc += step)
					for (p = 0; p < 0x100; p++)
						for (mp = 0; mp < mps; mp++)
							one(&t, cs, tpc | p << 16 | mp << 24, rams[r]);
			} else {
				for (tpc = 0; tpc < 0x400; tpc += step)
					for (p = 0; p < sizeof parts / sizeof parts[0]; p++)
						for (mp = 0; mp < mps; mp++)
							one(&t, cs, tpc | parts[p] << 16 | mp << 24, rams[r]);
			}
			for (k = 0; k < nrand; k++)
				one(&t, cs, rnd(), rams[r]);
		}
		printf("chipset %02x %-5s: %lu inputs, %lu equal, %lu refused by both (program over 512 words), %lu DIFFER;"
		       " programs %u-%u words, contexts 0x%x-0x%x bytes (%lds)\n", cs, chips[c].name, t.runs, t.ok, t.refused,
		       t.differ, t.min_len, t.max_len, t.min_size, t.max_size, (long)(time(NULL) - tc));
		fflush(stdout);
		total_runs += t.runs;
		total_differ += t.differ;
		all.ok += t.ok;
		all.refused += t.refused;
	}
	printf("crosscheck: %lu inputs over %u chipsets, %lu equal, %lu refused by both, %lu differ (%lds)\n", total_runs,
	       (unsigned)(sizeof chips / sizeof chips[0]), all.ok, all.refused, total_differ, (long)(time(NULL) - t0));
	free(nv.image);
	free(co.image);
	free(base.image);
	if (total_differ || bad) {
		printf("crosscheck: FAILED\n");
		return 1;
	}
	printf("crosscheck: passed\n");
	return 0;
}
