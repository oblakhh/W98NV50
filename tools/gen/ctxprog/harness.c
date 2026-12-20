/*
 * harness.c - run nouveau's NV50-family PGRAPH context program generator
 * (nvkm/engine/gr/ctxnv50.c, copied verbatim into ./nouveau/) on the host
 * and print or emit what it produces.
 *
 * nouveau calls the generator twice:
 *   nv50_grctx_init(device, &size)   PROG mode: builds the ctxprog and
 *       uploads it with nvkm_wr32(); returns the context size in bytes.
 *       Called from nv50_gr_init() (gr/nv50.c).
 *   nv50_grctx_fill(device, gpuobj)  VALS mode: writes the initial context
 *       values into a freshly allocated, zero-filled context object with
 *       nvkm_wo32(). Called from nv50_gr_chan_bind() (gr/nv50.c), which
 *       allocates the object with nvkm_gpuobj_new(.., gr->size, .., true, ..)
 *       (zero = true).
 *
 * The harness does exactly that against a fake device. Every hardware
 * input the generator consumes is an explicit parameter:
 *   chipset          device->chipset
 *   units            value returned for nvkm_rd32(0x1540)
 *   ram type         device->fb->ram->type
 * Any other register read aborts the run, so an unmodelled input cannot
 * slip in silently. The uploaded program is taken from the nvkm_wr32()
 * log, i.e. it is what nouveau would put on the bus, not an internal
 * buffer.
 *
 * Usage: harness [--chipset N] [--units N] [--ram NAME]
 *                [--name NAME [--origin TEXT] [--verified TEXT]] MODE
 *   MODE: --summary | --words | --vals | --writes | --progbin | --imagebin |
 *         --emit OUTDIR | --emit-common OUTDIR
 * --progbin and --imagebin write the program and the whole default image
 * as 32-bit little-endian words to stdout, for the golden digests of
 * extract-ctxprog.sh --digests (sha256sum over them).
 * --emit writes one reference program, gr_ctxprog_nvXX_NAME.c/.h with
 * nvXX_NAME_ names: NAME says what sets its unit mask apart on that chipset
 * (tpc8, tpc7: the TPC count; docs/hw/ctxprog.md "Confirmed masks"). --origin says where the 0x1540 value was read. --verified
 * names the hardware check the program passed; without it the header says
 * "UNVERIFIED ON HARDWARE". --emit-common writes gr_ctxprog.h, what every
 * program shares: struct nv50_ctxval, the registers, the code RAM's size.
 *
 * MIT, see LICENSE at the repository root. ctxnv50.c and ctxnv40.h are
 * MIT, Copyright 2009 Marcin Koscielnicki (see their headers).
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shim/core/gpuobj.h"
#include "shim/subdev/fb.h"
#include "shim/nv50.h"
#include "hw/nv50_regs.h"   /* core/hw, generated from rnndb; -I core */

#define CTXPROG_MAX   512        /* nv50_grctx_init: kmalloc(512 * 4), .ctxprog_max = 512 */
#define REG_UNITS     0x001540   /* PBUS HWUNITS_0 (envytools rnndb/bus/pbus.xml) */
#define REG_UPLOAD_IDX  0x400324 /* nv50_grctx_init: nvkm_wr32(device, 0x400324, 0) */
#define REG_UPLOAD_DATA 0x400328 /* nv50_grctx_init: nvkm_wr32(device, 0x400328, ctxprog[i]) */
#define MAX_WRITES    (CTXPROG_MAX + 16)

/* The emitted common header gr_ctxprog.h names these registers by their generated rnndb
 * names; the addresses nouveau's code uses must be the same ones. */
_Static_assert(REG_UNITS == NV_PBUS_HWUNITS_0, "0x1540 is not PBUS.HWUNITS_0 in core/hw/nv50_regs.h");
_Static_assert(REG_UPLOAD_IDX == NV_PGRAPH_CTXCTL_INDEX, "0x400324 is not PGRAPH.CTXCTL_INDEX in core/hw/nv50_regs.h");
_Static_assert(REG_UPLOAD_DATA == NV_PGRAPH_CTXCTL_DATA, "0x400328 is not PGRAPH.CTXCTL_DATA in core/hw/nv50_regs.h");

/*
 * Default parameters: the GeForce GTS 250 (G92b, full chip).
 * HWUNITS_0 (0x1540) layout, envytools rnndb/bus/pbus.xml, variant G80:GF100:
 *   bits 0-15 TPC_MASK, bits 16-23 PART_MASK (memory partitions),
 *   bits 24-27 MP_MASK (MPs inside each TPC), bit 28 UNK28, 30 VDEC, ...
 * ctxnv50.c reads it the same way for chipset < 0xa0: TP i = bit i (it loops
 * i < 10), "ROP group" i = bit 16+i, MP j of every TP = bit 24+j (j < 2).
 * envytools docs/hw/gpu.rst gives G92: 8 TPCs, 2 MPs/TPC, 4 PARTs, so a
 * full G92 has TPC 0xff, PART 0x0f, MP 0x3 -> 0x030f00ff in the bits the
 * generator reads. Bits 28-31 are not read by the generator (the harness
 * proves it with units_sensitivity()), so they are left 0 here although
 * the real register has more set: the GTS 250 reads f30f00ff
 * (docs/hw/ctxprog.md "Verified on the card").
 */
#define G92_CHIPSET        0x92
#define G92_UNITS_EXPECTED 0x030f00ffu
#define MAX_READ_ADDRS 8
#define ALIGN_4K(x)   (((x) + 0xfffu) & ~0xfffu)   /* nvkm_ram_get: ALIGN(size, 1 << page), page 12 */

static const char *const ram_names[] = {
	"unknown", "stolen", "sgram", "sdram", "ddr1", "ddr2", "ddr3",
	"gddr2", "gddr3", "gddr4", "gddr5", "gddr5x", "gddr6", "hbm2",
};
#define NUM_RAM_TYPES ((int)(sizeof(ram_names) / sizeof(ram_names[0])))

/* ------------------------------------------------------------ shim state */

struct params {
	u32 chipset;
	u32 units;
	int ram_type;
};

struct reg_write { u32 addr, data; };
struct reg_read  { u32 addr, value, count; };

static struct params cur;
static struct nvkm_ram fake_ram;
static struct nvkm_fb fake_fb = { &fake_ram };
static struct reg_write writes[MAX_WRITES];
static unsigned nwrites;
static struct reg_read reads[MAX_READ_ADDRS];
static unsigned nreads;
static u32 wo32_count, wo32_max_off;
static int live_allocs;
static int probing;        /* set while probing other unit masks: generator failures are recoverable */
static jmp_buf *bug_jmp;   /* run()'s recovery point, valid only while probing */

static void die(const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "ctxprog harness: ");
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(2);
}

void shim_bug(const char *cond, const char *file, int line)
{
	if (bug_jmp)
		longjmp(*bug_jmp, 1);
	die("BUG_ON(%s) at %s:%d (chipset 0x%02x units 0x%08x)", cond, file, line,
	    cur.chipset, cur.units);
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
	u32 v;
	unsigned i;

	(void)device;
	if (addr != REG_UNITS)
		die("generator read unmodelled register 0x%06x: add it as a parameter", addr);
	v = cur.units;
	for (i = 0; i < nreads; i++)
		if (reads[i].addr == addr)
			break;
	if (i == nreads) {
		if (nreads == MAX_READ_ADDRS)
			die("too many distinct register reads");
		reads[nreads].addr = addr;
		reads[nreads].value = v;
		reads[nreads].count = 0;
		nreads++;
	}
	reads[i].count++;
	return v;
}

void nvkm_wr32(struct nvkm_device *device, u32 addr, u32 data)
{
	(void)device;
	if (nwrites == MAX_WRITES)
		die("too many register writes");
	writes[nwrites].addr = addr;
	writes[nwrites].data = data;
	nwrites++;
}

void nvkm_wo32(struct nvkm_gpuobj *obj, u32 offset, u32 data)
{
	if ((offset & 3) || offset >= obj->size) {
		if (bug_jmp)
			longjmp(*bug_jmp, 1);
		die("nvkm_wo32 offset 0x%x outside context object of 0x%x bytes", offset, obj->size);
	}
	obj->map[offset / 4] = data;
	wo32_count++;
	if (offset > wo32_max_off)
		wo32_max_off = offset;
}

/* ------------------------------------------------------------ one run */

struct result {
	u32 prog[CTXPROG_MAX];
	u32 prog_len;
	u32 size;                 /* bytes, from nv50_grctx_init(&size) */
	u32 *image;               /* size bytes, zero-filled then nv50_grctx_fill() */
	struct reg_write upload[MAX_WRITES];
	unsigned nupload;
	struct reg_read rd[MAX_READ_ADDRS];
	unsigned nrd;
	u32 wo32_count;
	u32 wo32_max_off;
};

static void reset_logs(void)
{
	nwrites = 0;
	nreads = 0;
	wo32_count = 0;
	wo32_max_off = 0;
	live_allocs = 0;
}

/* Returns 0 on success, -1 if the generator hit BUG_ON or an out-of-range
 * write while `probing` is set (only used when probing other unit masks). */
static int run(const struct params *p, struct result *r)
{
	struct nvkm_device dev;
	struct nvkm_gpuobj obj;
	jmp_buf jb;
	unsigned i;
	int ret;

	memset(r, 0, sizeof(*r));
	cur = *p;
	fake_ram.type = (enum nvkm_ram_type)p->ram_type;
	dev.chipset = p->chipset;
	dev.fb = &fake_fb;
	reset_logs();

	bug_jmp = NULL;
	if (probing) {
		if (setjmp(jb)) {
			bug_jmp = NULL;
			free(r->image);
			r->image = NULL;
			return -1;
		}
		bug_jmp = &jb;
	}

	/* PROG mode, exactly as nv50_gr_init() calls it */
	ret = nv50_grctx_init(&dev, &r->size);
	if (ret)
		die("nv50_grctx_init returned %d", ret);
	if (live_allocs)
		die("nv50_grctx_init leaked %d allocations", live_allocs);
	if (nwrites < 1 || writes[0].addr != REG_UPLOAD_IDX || writes[0].data != 0)
		die("unexpected upload sequence: first write is 0x%06x <- 0x%08x",
		    nwrites ? writes[0].addr : 0, nwrites ? writes[0].data : 0);
	for (i = 1; i < nwrites; i++) {
		if (writes[i].addr != REG_UPLOAD_DATA)
			die("unexpected upload write #%u to 0x%06x", i, writes[i].addr);
		r->prog[i - 1] = writes[i].data;
	}
	r->prog_len = nwrites - 1;
	memcpy(r->upload, writes, nwrites * sizeof(writes[0]));
	r->nupload = nwrites;

	/* VALS mode, as nv50_gr_chan_bind(): zeroed object of gr->size bytes */
	if (r->size == 0 || (r->size & 3))
		die("bad context size %u", r->size);
	r->image = calloc(r->size / 4, 4);
	if (!r->image)
		die("out of memory");
	obj.map = r->image;
	obj.size = r->size;
	nwrites = 0;
	nv50_grctx_fill(&dev, &obj);
	if (nwrites)
		die("nv50_grctx_fill wrote %u registers", nwrites);

	memcpy(r->rd, reads, nreads * sizeof(reads[0]));
	r->nrd = nreads;
	r->wo32_count = wo32_count;
	r->wo32_max_off = wo32_max_off;
	bug_jmp = NULL;
	return 0;
}

static void free_result(struct result *r)
{
	free(r->image);
	r->image = NULL;
}

static int same_output(const struct result *a, const struct result *b)
{
	return a->prog_len == b->prog_len && a->size == b->size &&
	       !memcmp(a->prog, b->prog, a->prog_len * 4) &&
	       !memcmp(a->image, b->image, a->size);
}

/* Bits of the 0x1540 value whose flip changes the program, the size or the
 * image (or makes the generator fail) for this chipset. */
static u32 units_sensitivity(const struct params *p, const struct result *base)
{
	static struct result alt;
	struct params q;
	u32 mask = 0;
	int b;

	for (b = 0; b < 32; b++) {
		q = *p;
		q.units ^= 1u << b;
		probing = 1;
		if (run(&q, &alt) != 0 || !same_output(base, &alt))
			mask |= 1u << b;
		probing = 0;
		free_result(&alt);
	}
	return mask;
}

/* Returns 1 if any RAM type gives a different output from p->ram_type. */
static int ram_type_matters(const struct params *p, const struct result *base)
{
	static struct result alt;
	struct params q;
	int t, differs = 0;

	for (t = 0; t < NUM_RAM_TYPES; t++) {
		q = *p;
		q.ram_type = t;
		run(&q, &alt);
		if (!same_output(base, &alt))
			differs = 1;
		free_result(&alt);
	}
	return differs;
}

static u32 count_nonzero(const struct result *r)
{
	u32 i, n = 0;
	for (i = 0; i < r->size / 4; i++)
		if (r->image[i])
			n++;
	return n;
}

/* ------------------------------------------------------------ output */

/* Both come from tools/gen/ctxprog/nouveau/SOURCE, the single record of
 * where the verbatim copies came from; extract-ctxprog.sh parses it and
 * passes them with -D. */
#if !defined(NOUVEAU_COMMIT) || !defined(NOUVEAU_REPO)
#error "build with -DNOUVEAU_REPO=... -DNOUVEAU_COMMIT=... (see tools/gen/extract-ctxprog.sh)"
#endif

struct info {
	struct params p;
	struct result *r;
	const char *name;      /* the program's name after the chipset: gr_ctxprog_nvXX_NAME.[ch] */
	const char *origin;    /* where the 0x1540 value comes from, or NULL */
	const char *verified;  /* the hardware test it passed, or NULL */
	u32 sens_mask;
	int ram_matters;
	u32 nonzero;
	u32 runs;          /* runs of consecutive non-zero words */
};

static u32 count_runs(const struct result *r)
{
	u32 i, n = 0;
	int in = 0;
	for (i = 0; i < r->size / 4; i++) {
		if (r->image[i] && !in)
			n++;
		in = r->image[i] != 0;
	}
	return n;
}

static void print_summary(FILE *f, const struct info *in, const char *pfx)
{
	const struct result *r = in->r;
	unsigned i;

	fprintf(f, "%sgenerator      nouveau nvkm/engine/gr/ctxnv50.c (%s @ %.12s)\n", pfx, NOUVEAU_REPO, NOUVEAU_COMMIT);
	fprintf(f, "%schipset        0x%02x (device->chipset)\n", pfx, in->p.chipset);
	fprintf(f, "%shardware inputs read by the generator:\n", pfx);
	fprintf(f, "%s  input                      value        reads  bits that change output\n", pfx);
	for (i = 0; i < r->nrd; i++)
		fprintf(f, "%s  nvkm_rd32(0x%06x)         0x%08x   %5u  0x%08x\n", pfx,
			r->rd[i].addr, r->rd[i].value, r->rd[i].count, in->sens_mask);
	fprintf(f, "%s  device->fb->ram->type      %-10s       -  %s\n", pfx,
		ram_names[in->p.ram_type],
		in->ram_matters ? "AFFECTS OUTPUT for this chipset"
				: "none (same output for every RAM type)");
	fprintf(f, "%sctxprog        %u words (limit %u)\n", pfx, r->prog_len, CTXPROG_MAX);
	fprintf(f, "%scontext size   %u bytes (0x%x), %u words\n", pfx, r->size, r->size, r->size / 4);
	fprintf(f, "%sctxvals        %u nvkm_wo32 calls, highest offset 0x%x\n", pfx, r->wo32_count, r->wo32_max_off);
	fprintf(f, "%s               %u non-zero words in %u runs\n", pfx, in->nonzero, in->runs);
}

static int parse_ram(const char *s)
{
	int t;
	for (t = 0; t < NUM_RAM_TYPES; t++)
		if (!strcmp(s, ram_names[t]))
			return t;
	die("unknown RAM type '%s'", s);
	return -1;
}

static u32 parse_u32(const char *s)
{
	char *end;
	unsigned long v = strtoul(s, &end, 0);
	if (!*s || *end || v > 0xffffffffUL)
		die("bad number '%s'", s);
	return (u32)v;
}

static FILE *open_out(const char *dir, const char *name)
{
	char path[4096];
	FILE *f;
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "w");
	if (!f)
		die("cannot write %s", path);
	return f;
}

static void emit_header_comment(FILE *f, const struct info *in, const char *what)
{
	fprintf(f, "/*\n");
	fprintf(f, " * %s\n", what);
	fprintf(f, " *\n");
	fprintf(f, " * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`\n");
	if (in->verified)
		fprintf(f, " * (tools/gen/extract-ctxprog.sh). Verified on hardware: %s.\n", in->verified);
	else
		fprintf(f, " * (tools/gen/extract-ctxprog.sh). UNVERIFIED ON HARDWARE.\n");
	fprintf(f, " *\n");
	fprintf(f, " * Output of nouveau's NV50-family PGRAPH context program generator,\n");
	fprintf(f, " * nvkm/engine/gr/ctxnv50.c + ctxnv40.h from %s @ %s,\n", NOUVEAU_REPO, NOUVEAU_COMMIT);
	fprintf(f, " * run on the host by tools/gen/ctxprog/harness.c from the verbatim copy in\n");
	fprintf(f, " * tools/gen/ctxprog/nouveau/ (MIT, Copyright 2009 Marcin Koscielnicki).\n");
	fprintf(f, " *\n");
	print_summary(f, in, " * ");
	fprintf(f, " *\n");
	if (in->origin) {
		fprintf(f, " * The 0x%04x value 0x%08x was read from %s.\n", REG_UNITS, in->p.units, in->origin);
	} else if (in->p.chipset == G92_CHIPSET && in->p.units == G92_UNITS_EXPECTED) {
		fprintf(f, " * The 0x%04x value 0x%08x is the EXPECTED full-G92 unit mask derived from\n", REG_UNITS, in->p.units);
		fprintf(f, " * source (envytools rnndb/bus/pbus.xml HWUNITS_0 bit layout; envytools\n");
		fprintf(f, " * docs/hw/gpu.rst: G92 = 8 TPCs x 2 MPs/TPC, 4 partitions), NOT read from a\n");
		fprintf(f, " * card. See docs/hw/ctxprog.md.\n");
	} else {
		fprintf(f, " * The 0x%04x value 0x%08x was given on the harness command line.\n", REG_UNITS, in->p.units);
	}
	fprintf(f, " */\n");
}

static void emit(const char *dir, const struct info *in)
{
	const struct result *r = in->r;
	char pfx[40], PFX[40], base[64], guard[96], file[80], what[160];
	FILE *h, *c;
	u32 i, n;

	/* one program: gr_ctxprog_nvXX_NAME.[ch], nvXX_NAME_ */
	snprintf(pfx, sizeof(pfx), "nv%02x_%s", in->p.chipset, in->name);
	snprintf(base, sizeof(base), "gr_ctxprog_%s", pfx);
	for (i = 0; pfx[i]; i++)
		PFX[i] = (pfx[i] >= 'a' && pfx[i] <= 'z') ? (char)(pfx[i] - 'a' + 'A') : pfx[i];
	PFX[i] = 0;
	snprintf(guard, sizeof(guard), "NV50CORE_%s_H", base);
	for (i = 0; guard[i]; i++)
		if (guard[i] >= 'a' && guard[i] <= 'z')
			guard[i] = (char)(guard[i] - 'a' + 'A');

	/* ---- header */
	snprintf(file, sizeof(file), "%s.h", base);
	snprintf(what, sizeof(what), "%s - PGRAPH context program and initial context values", file);
	h = open_out(dir, file);
	emit_header_comment(h, in, what);
	fprintf(h, "#ifndef %s\n#define %s\n\n", guard, guard);
	fprintf(h, "#include \"gr_ctxprog.h\"   /* struct nv50_ctxval, the registers and the code RAM's size */\n");
	fprintf(h, "\n");
	fprintf(h, "/* Inputs the program was generated for. */\n");
	fprintf(h, "#define %s_CTXPROG_CHIPSET      0x%02xu\n", PFX, in->p.chipset);
	fprintf(h, "#define %s_CTXPROG_UNITS_1540   0x%08xu   /* %s */\n", PFX, in->p.units,
		in->origin ? "read from the card, see above"
		: (in->p.chipset == G92_CHIPSET && in->p.units == G92_UNITS_EXPECTED)
		? "expected full G92, unverified on hardware" : "from the command line");
	fprintf(h, "#define %s_CTXPROG_UNITS_MASK   0x%08xu   /* bits of 0x1540 that change the output */\n", PFX, in->sens_mask);
	fprintf(h, "\n/* Program. */\n");
	fprintf(h, "#define %s_CTXPROG_LEN          %uu\n", PFX, r->prog_len);
	fprintf(h, "\n/* Initial context image (ctxvals). */\n");
	fprintf(h, "#define %s_CTXVALS_SIZE         0x%xu      /* bytes, nv50_grctx_init *size = ctxvals_pos * 4 */\n", PFX, r->size);
	fprintf(h, "#define %s_CTXVALS_ALLOC_SIZE   0x%xu      /* bytes nouveau actually allocates: ALIGN(size, 4 KiB), see %s.c */\n", PFX, ALIGN_4K(r->size), base);
	fprintf(h, "#define %s_CTXVALS_COUNT        %uu        /* non-zero words = entries in %s_ctxvals[] */\n", PFX, in->nonzero, pfx);
	fprintf(h, "\n");
	fprintf(h, "/* The initial context image (struct nv50_ctxval, gr_ctxprog.h): zero\n");
	fprintf(h, " * %s_CTXVALS_SIZE bytes, then write each pair of %s_ctxvals[]. */\n\n", PFX, pfx);
	fprintf(h, "extern const u32 %s_ctxprog_chipset;\n", pfx);
	fprintf(h, "extern const u32 %s_ctxprog_units_1540;\n", pfx);
	fprintf(h, "extern const u32 %s_ctxprog_units_mask;\n", pfx);
	fprintf(h, "extern const u32 %s_ctxprog[];\n", pfx);
	fprintf(h, "extern const u32 %s_ctxprog_len;\n", pfx);
	fprintf(h, "extern const u32 %s_ctxvals_size;\n", pfx);
	fprintf(h, "extern const struct nv50_ctxval %s_ctxvals[];\n", pfx);
	fprintf(h, "extern const u32 %s_ctxvals_count;\n", pfx);
	fprintf(h, "\n/* NV_TRUE if a live 0x1540 value matches the one this program was generated\n");
	fprintf(h, " * for in every bit the generator looks at. Refuse to load it otherwise. */\n");
	fprintf(h, "nv_bool %s_ctxprog_units_ok(u32 live_1540);\n\n", pfx);
	fprintf(h, "/* The initial context word at byte offset off (0 for unlisted offsets). */\n");
	fprintf(h, "u32 %s_ctxvals_word(u32 off);\n\n", pfx);
	fprintf(h, "#endif /* %s */\n", guard);
	fclose(h);

	/* ---- source */
	snprintf(file, sizeof(file), "%s.c", base);
	snprintf(what, sizeof(what), "%s - PGRAPH context program and initial context values", file);
	c = open_out(dir, file);
	emit_header_comment(c, in, what);
	fprintf(c, "/*\n");
	fprintf(c, " * How nouveau uses this (citations against %s @ %.12s):\n", NOUVEAU_REPO, NOUVEAU_COMMIT);
	fprintf(c, " *\n");
	fprintf(c, " * 1. Upload, once, in nv50_gr_init() (gr/nv50.c) -> nv50_grctx_init()\n");
	fprintf(c, " *    (gr/ctxnv50.c). After the trap/interrupt enables and\n");
	fprintf(c, " *    nvkm_wr32(0x400500, 0x00010001), the generator issues exactly these\n");
	fprintf(c, " *    %u writes (captured from its nvkm_wr32 calls by the harness):\n", r->nupload);
	fprintf(c, " *\n");
	fprintf(c, " *        wr32(0x%06x, 0x%08x)            code upload index = 0\n", r->upload[0].addr, r->upload[0].data);
	fprintf(c, " *        for i in 0 .. %u:\n", r->prog_len - 1);
	fprintf(c, " *            wr32(0x%06x, %s_ctxprog[i])   code word, index auto-increments\n", REG_UPLOAD_DATA, pfx);
	fprintf(c, " *\n");
	fprintf(c, " *    then gr->size = %s_CTXVALS_SIZE, and nv50_gr_init() continues with\n", PFX);
	fprintf(c, " *    wr32 0x400824, 0x400828, 0x40082c, 0x400830, 0x40032c, 0x400330 = 0\n");
	fprintf(c, " *    (ctxctl flags, current and next channel) and the zcull setup.\n");
	fprintf(c, " *    NB: the index register is 0x400324 and the data register 0x400328;\n");
	fprintf(c, " *    0x400320 is the ctxctl CMD register (envytools envydis/ctx.c), not\n");
	fprintf(c, " *    the upload index.\n");
	fprintf(c, " *\n");
	fprintf(c, " * 2. Per channel, the context object. The chain for NV92 (device/base.c\n");
	fprintf(c, " *    nv92_chipset: fifo = g84_fifo_new, gr = g84_gr_new -> nv50_gr_chan):\n");
	fprintf(c, " *    - fifo/cgrp.c nvkm_cgrp_vctx_get: g84_engn has .bind and no .ctor2,\n");
	fprintf(c, " *      so nvkm_object_bind(vctx->ectx->object, NULL, 0, &vctx->inst):\n");
	fprintf(c, " *      no parent, align 0.\n");
	fprintf(c, " *    - gr/nv50.c nv50_gr_chan_bind: nvkm_gpuobj_new(device, gr->size, 0,\n");
	fprintf(c, " *      zero = true, NULL, ..), then nv50_grctx_fill() writes the values\n");
	fprintf(c, " *      with nvkm_wo32(), skipping zeros.\n");
	fprintf(c, " *    - core/gpuobj.c nvkm_gpuobj_ctor, no parent: nvkm_memory_new(device,\n");
	fprintf(c, " *      NVKM_MEM_TARGET_INST, size, abs(0), zero, ..); gpuobj->addr/size\n");
	fprintf(c, " *      are nvkm_memory_addr()/nvkm_memory_size() of the result.\n");
	fprintf(c, " *    - instmem/nv50.c nv50_instobj_new: page = max(order_base_2(0), 12) =\n");
	fprintf(c, " *      12; nvkm_ram_get(device, 0, 1, 12, size, contig = true,\n");
	fprintf(c, " *      back = true): fb/ram.c allocates ALIGN(size, 0x1000) bytes, one\n");
	fprintf(c, " *      contiguous 4 KiB-aligned VRAM block, with nvkm_mm_tail (from the\n");
	fprintf(c, " *      top of the VRAM heap). nvkm_vram_size() returns the ROUNDED size:\n");
	fprintf(c, " *      %s_CTXVALS_ALLOC_SIZE = 0x%x.\n", PFX, ALIGN_4K(r->size));
	fprintf(c, " *    - instmem/base.c nvkm_instobj_new: nv50_instmem has .zero = false,\n");
	fprintf(c, " *      so it zeroes the requested size (%s_CTXVALS_SIZE = 0x%x bytes)\n", PFX, r->size);
	fprintf(c, " *      itself; the 0x%x-byte tail of the block is not written.\n", ALIGN_4K(r->size) - r->size);
	fprintf(c, " *    - fifo/g84.c g84_ectx_bind (GR: ptr0 = 0x20) publishes it in the\n");
	fprintf(c, " *      channel's engine block chan->eng:\n");
	fprintf(c, " *        eng + 0x20 = 0x00190000                      flags\n");
	fprintf(c, " *        eng + 0x24 = lower_32_bits(limit)\n");
	fprintf(c, " *        eng + 0x28 = lower_32_bits(start)\n");
	fprintf(c, " *        eng + 0x2c = upper_32_bits(limit) << 24 | lower_32_bits(start)\n");
	fprintf(c, " *        eng + 0x30 = 0, eng + 0x34 = 0\n");
	fprintf(c, " *      with start = vctx->inst->addr (VRAM address of the block) and\n");
	fprintf(c, " *      limit = start + vctx->inst->size - 1, using the ROUNDED size.\n");
	fprintf(c, " *      (+0x2c ORs in lower_32_bits(start), not upper_32_bits; that is\n");
	fprintf(c, " *      what g84.c and nv50.c both write. Check against a dump.)\n");
	fprintf(c, " *    Equivalent here: allocate %s_CTXVALS_ALLOC_SIZE bytes, 4 KiB aligned\n", PFX);
	fprintf(c, " *    and contiguous, in instance memory; zero at least the first\n");
	fprintf(c, " *    %s_CTXVALS_SIZE bytes; for each entry e of %s_ctxvals[] write e.val\n", PFX, pfx);
	fprintf(c, " *    at byte offset e.off; then fill the engine block as above.\n");
	fprintf(c, " *\n");
	fprintf(c, " * The program and the image are for the unit mask above: %s_ctxprog_units_ok()\n", pfx);
	fprintf(c, " * says whether a live 0x1540 has it in every bit the generator reads.\n");
	fprintf(c, " */\n");
	fprintf(c, "#include \"%s.h\"\n\n", base);
	fprintf(c, "/* compile-time check: the program fits the %u-word code RAM */\n", CTXPROG_MAX);
	fprintf(c, "typedef char %s_ctxprog_fits[(%s_CTXPROG_LEN <= NV50_CTXPROG_MAX) ? 1 : -1];\n\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxprog_chipset = %s_CTXPROG_CHIPSET;\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxprog_units_1540 = %s_CTXPROG_UNITS_1540;\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxprog_units_mask = %s_CTXPROG_UNITS_MASK;\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxprog_len = %s_CTXPROG_LEN;\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxvals_size = %s_CTXVALS_SIZE;\n", pfx, PFX);
	fprintf(c, "const u32 %s_ctxvals_count = %s_CTXVALS_COUNT;\n\n", pfx, PFX);

	fprintf(c, "const u32 %s_ctxprog[%s_CTXPROG_LEN] = {\n", pfx, PFX);
	for (i = 0; i < r->prog_len; i++)
		fprintf(c, "%s0x%08x,%s", (i % 6) ? " " : "    ", r->prog[i],
			(i % 6 == 5 || i == r->prog_len - 1) ? "\n" : "");
	fprintf(c, "};\n\n");

	fprintf(c, "const struct nv50_ctxval %s_ctxvals[%s_CTXVALS_COUNT] = {\n", pfx, PFX);
	n = 0;
	for (i = 0; i < r->size / 4; i++) {
		if (!r->image[i])
			continue;
		fprintf(c, "%s{ 0x%05x, 0x%08x },%s", (n % 3) ? " " : "    ", i * 4, r->image[i],
			(n % 3 == 2 || n == in->nonzero - 1) ? "\n" : "");
		n++;
	}
	fprintf(c, "};\n\n");

	fprintf(c, "nv_bool %s_ctxprog_units_ok(u32 live_1540)\n{\n", pfx);
	fprintf(c, "    return ((live_1540 ^ %s_CTXPROG_UNITS_1540) & %s_CTXPROG_UNITS_MASK) == 0;\n}\n\n", PFX, PFX);
	fprintf(c, "u32 %s_ctxvals_word(u32 off)\n{\n", pfx);
	fprintf(c, "    u32 lo = 0, hi = %s_CTXVALS_COUNT;\n", PFX);
	fprintf(c, "    while (lo < hi) {   /* binary search, entries sorted by off */\n");
	fprintf(c, "        u32 mid = lo + (hi - lo) / 2;\n");
	fprintf(c, "        if (%s_ctxvals[mid].off == off)\n            return %s_ctxvals[mid].val;\n", pfx, pfx);
	fprintf(c, "        if (%s_ctxvals[mid].off < off)\n            lo = mid + 1;\n        else\n            hi = mid;\n    }\n", pfx);
	fprintf(c, "    return 0;\n}\n");
	fclose(c);
}

/* What every program shares: gr_ctxprog.h. */
static void emit_common(const char *dir)
{
	FILE *h = open_out(dir, "gr_ctxprog.h");

	fprintf(h, "/*\n");
	fprintf(h, " * gr_ctxprog.h - what the generated PGRAPH context programs share\n");
	fprintf(h, " *\n");
	fprintf(h, " * GENERATED FILE - DO NOT EDIT. Regenerate with `make gen-ctxprog`\n");
	fprintf(h, " * (tools/gen/extract-ctxprog.sh, tools/gen/ctxprog/harness.c --emit-common).\n");
	fprintf(h, " *\n");
	fprintf(h, " * The reference programs, nouveau's for the unit masks confirmed on a card,\n");
	fprintf(h, " * live beside this file as gr_ctxprog_nvXX_NAME.c/.h with nvXX_NAME_ names:\n");
	fprintf(h, " * NAME says what sets the mask apart on that chipset (tpc8, tpc7: the TPC\n");
	fprintf(h, " * count). The core generates its own (core/grctx_nv50.c), and\n");
	fprintf(h, " * core/tests/test_ctxprog.c holds it to these byte for byte\n");
	fprintf(h, " * (docs/hw/ctxprog.md \"Cross-checks done (offline)\").\n");
	fprintf(h, " */\n");
	fprintf(h, "#ifndef NV50CORE_GR_CTXPROG_H\n#define NV50CORE_GR_CTXPROG_H\n\n");
	fprintf(h, "#include \"nv50core/types.h\"\n");
	fprintf(h, "#include \"hw/nv50_regs.h\"\n\n");
	fprintf(h, "/* The generator's hardware input: the unit mask. */\n");
	fprintf(h, "#define NV50_CTXPROG_UNITS_REG    NV_PBUS_HWUNITS_0        /* 0x%06x, nvkm_rd32(device, 0x1540) */\n\n", REG_UNITS);
	fprintf(h, "/* The upload. */\n");
	fprintf(h, "#define NV50_CTXPROG_MAX          %uu         /* PGRAPH ctxprog code RAM, nv50_grctx_init .ctxprog_max */\n", CTXPROG_MAX);
	fprintf(h, "#define NV50_CTXPROG_UPLOAD_INDEX NV_PGRAPH_CTXCTL_INDEX   /* 0x%06x: write 0 first, code upload index */\n", REG_UPLOAD_IDX);
	fprintf(h, "#define NV50_CTXPROG_UPLOAD_DATA  NV_PGRAPH_CTXCTL_DATA    /* 0x%06x: then each word, index auto-increments */\n", REG_UPLOAD_DATA);
	fprintf(h, "\n");
	fprintf(h, "/*\n");
	fprintf(h, " * One non-zero word of an initial context image: byte offset from the\n");
	fprintf(h, " * start of the context object, and value. Sorted by offset, offsets unique.\n");
	fprintf(h, " * Every word not listed is zero, so the image is: zero the program's\n");
	fprintf(h, " * CTXVALS_SIZE bytes, then write each pair.\n");
	fprintf(h, " */\n");
	fprintf(h, "struct nv50_ctxval {\n    u32 off;\n    u32 val;\n};\n\n");
	fprintf(h, "#endif /* NV50CORE_GR_CTXPROG_H */\n");
	fclose(h);
}

/* ------------------------------------------------------------ main */

static void usage(void)
{
	fprintf(stderr,
		"usage: harness [--chipset N] [--units N] [--ram TYPE] [--name NAME [--origin TEXT] [--verified TEXT]] MODE\n"
		"  defaults: --chipset 0x92 --units 0x030f00ff --ram gddr3\n"
		"  --name NAME     the program's name after the chipset (tpc8, tpc7), needed by --emit\n"
		"  --origin TEXT   where the 0x1540 value was read, for the emitted header\n"
		"  --verified TEXT the hardware check the program passed, for the emitted header\n"
		"  MODE: --summary         parameters, register-read table, sizes\n"
		"        --words           ctxprog words, one per line (for envydis -w)\n"
		"        --vals            non-zero context words: byte offset, value\n"
		"        --progbin         the program, 32-bit little-endian words (for sha256sum)\n"
		"        --imagebin        the whole default image, 32-bit little-endian words\n"
		"        --writes          the nvkm_wr32 upload sequence\n"
		"        --emit OUTDIR     write OUTDIR/gr_ctxprog_nvXX_NAME.c and .h\n"
		"        --emit-common OUTDIR  write OUTDIR/gr_ctxprog.h, what every program shares\n");
	exit(2);
}

int main(int argc, char **argv)
{
	static struct result res;
	struct info in;
	const char *mode = NULL, *outdir = NULL;
	int i;
	u32 k;

	memset(&in, 0, sizeof(in));
	in.p.chipset = G92_CHIPSET;
	in.p.units = G92_UNITS_EXPECTED;
	in.p.ram_type = NVKM_RAM_TYPE_GDDR3;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--chipset") && i + 1 < argc)
			in.p.chipset = parse_u32(argv[++i]);
		else if (!strcmp(argv[i], "--units") && i + 1 < argc)
			in.p.units = parse_u32(argv[++i]);
		else if (!strcmp(argv[i], "--ram") && i + 1 < argc)
			in.p.ram_type = parse_ram(argv[++i]);
		else if (!strcmp(argv[i], "--name") && i + 1 < argc)
			in.name = argv[++i];
		else if (!strcmp(argv[i], "--origin") && i + 1 < argc)
			in.origin = argv[++i];
		else if (!strcmp(argv[i], "--verified") && i + 1 < argc)
			in.verified = argv[++i];
		else if (!strcmp(argv[i], "--emit") && i + 1 < argc) {
			mode = "emit";
			outdir = argv[++i];
		} else if (!strcmp(argv[i], "--emit-common") && i + 1 < argc) {
			mode = "emit-common";
			outdir = argv[++i];
		} else if (!strcmp(argv[i], "--summary") || !strcmp(argv[i], "--words") ||
			   !strcmp(argv[i], "--vals") || !strcmp(argv[i], "--writes") ||
			   !strcmp(argv[i], "--progbin") || !strcmp(argv[i], "--imagebin"))
			mode = argv[i] + 2;
		else
			usage();
	}
	if (!mode)
		usage();
	if (!strcmp(mode, "emit-common")) {
		emit_common(outdir);
		return 0;
	}
	if (!strcmp(mode, "emit") && !in.name)
		die("--emit needs --name NAME (the program's name after the chipset, e.g. tpc8)");
	if (in.name) {
		const char *q;
		if (!*in.name || strlen(in.name) > 24)
			die("bad program name '%s'", in.name);
		for (q = in.name; *q; q++)
			if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9')))
				die("program name '%s': lower-case letters and digits only", in.name);
	}

	run(&in.p, &res);
	in.r = &res;
	in.nonzero = count_nonzero(&res);
	in.runs = count_runs(&res);

	if (!strcmp(mode, "words")) {
		for (k = 0; k < res.prog_len; k++)
			printf("0x%08x\n", res.prog[k]);
		return 0;
	}
	if (!strcmp(mode, "progbin") || !strcmp(mode, "imagebin")) {
		const u32 *w = !strcmp(mode, "progbin") ? res.prog : res.image;
		u32 n = !strcmp(mode, "progbin") ? res.prog_len : res.size / 4;
		for (k = 0; k < n; k++) {
			putchar((int)(w[k] & 0xff));
			putchar((int)((w[k] >> 8) & 0xff));
			putchar((int)((w[k] >> 16) & 0xff));
			putchar((int)(w[k] >> 24));
		}
		return 0;
	}
	if (!strcmp(mode, "vals")) {
		for (k = 0; k < res.size / 4; k++)
			if (res.image[k])
				printf("0x%05x 0x%08x\n", k * 4, res.image[k]);
		return 0;
	}
	if (!strcmp(mode, "writes")) {
		for (k = 0; k < res.nupload; k++)
			printf("0x%06x 0x%08x\n", res.upload[k].addr, res.upload[k].data);
		return 0;
	}

	in.sens_mask = units_sensitivity(&in.p, &res);
	in.ram_matters = ram_type_matters(&in.p, &res);
	/* the probes above reused the shim state; regenerate the base run */
	free_result(&res);
	run(&in.p, &res);

	if (res.prog_len > CTXPROG_MAX)
		die("program of %u words exceeds the %u-word limit", res.prog_len, CTXPROG_MAX);

	if (!strcmp(mode, "summary"))
		print_summary(stdout, &in, "");
	else
		emit(outdir, &in);
	free_result(&res);
	return 0;
}
