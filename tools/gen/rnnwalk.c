/* SPDX-License-Identifier: MIT */
/*
 * rnnwalk - independent oracle for core/hw/gen/gen_regs.py.
 *
 * Parses rnndb root files with envytools' own librnn (rnn.c: parsing,
 * variant preparation; rnndec.c: rnndec_varmatch for the selected
 * variants) and prints every macro the generator should emit, in the
 * generator's namespace, one per line:
 *     NAME value
 *     NAME(i0, i1) (0x... + 0x...*(i0) + 0x...*(i1))
 * tools/gen/check_headers.py (make gen-check) builds it against
 * ref/envytools/build/rnn/librnn.a and compares the full set with the
 * committed headers. Based on the reviewer's rnnwalk.c (2026-10-24).
 *
 * usage: rnnwalk [-p PREFIX] [-v VARSET VARIANT]... [-K NAME ENUM VALUE]...
 *                [-d DOMAIN | -b BITSET | -e ENUM]... [-s PATTERN]...
 *                root.xml...
 *   -p   macro prefix for domain contents (default NV)
 *   -v   select a variant (rnndec_varadd)
 *   -K   print <PREFIX>_<NAME> = value of VALUE in ENUM (class/chipset ids)
 *   -d   walk a domain; -b / -e print one shared bitset / enum under NV_
 *   -s   only emit domain elements whose rnndb path (names joined by '.')
 *        matches PATTERN or lies below it; fnmatch per path component,
 *        the same rule as gen_regs.py MMIO_SELECT
 * Shared (non-inline) enums and bitsets an emitted element names with
 * type= are printed once under NV_<name>, as gen_regs.py puts them in
 * nv50_defs.h. Exit status 1 on rnndb errors or unknown names; any
 * rnndec warning on stderr is treated as a failure by the caller.
 *
 * One deliberate difference from envytools headergen is reproduced here
 * on purpose: rnn.c copytypeinfo() copies min/max/align/radix of a
 * bitfield taken from an inline bitset but not the *valid flags, so
 * headergen drops __MIN/__MAX/__ALIGN/__RADIX for such fields; gen_regs.py
 * keeps them, and this oracle reads the flags from the bitset definition.
 */
#include "rnn.h"
#include "rnndec.h"
#include <fnmatch.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXPAT 64
#define MAXDEPTH 32

static struct rnndb *db;
static struct rnndeccontext *ctx;
static const char *P = "NV";
static const char *pats[MAXPAT];
static int npats;
static uint64_t strides[MAXDEPTH];
static int nstrides;
static const char *path[MAXDEPTH];
static int depth;
static char **seen;
static int nseen;

static char *cat(const char *a, const char *b)
{
	char *r;
	if (!a)
		return strdup(b);
	r = malloc(strlen(a) + strlen(b) + 2);
	sprintf(r, "%s_%s", a, b);
	return r;
}

static void def(const char *pfx, const char *name, const char *suf, uint64_t v, int dec)
{
	if (suf)
		printf("%s_%s__%s ", pfx, name, suf);
	else
		printf("%s_%s ", pfx, name);
	if (dec)
		printf("%" PRIu64 "\n", v);
	else if (v > 0xffffffffull)
		printf("0x%016" PRIx64 "ULL\n", v);
	else
		printf("0x%08" PRIx64 "\n", v);
}

static void printref(struct rnntypeinfo *ti);

/* the definition a copied inline-bitset field came from, for its *valid flags */
static struct rnnbitfield *source_field(struct rnnbitset *src, struct rnnbitfield *bf)
{
	int i;
	if (!src)
		return NULL;
	for (i = 0; i < src->bitfieldsnum; i++)
		if (!strcmp(src->bitfields[i]->name, bf->name) &&
		    src->bitfields[i]->low == bf->low && src->bitfields[i]->high == bf->high)
			return src->bitfields[i];
	return NULL;
}

static void printbitfield(const char *pfx, struct rnnbitfield *bf, const char *prefix, int shift,
			  struct rnnbitset *src);

static void printtypeinfo(const char *pfx, struct rnntypeinfo *ti, struct rnntypeinfo *flags,
			  const char *prefix, int shift)
{
	struct rnnbitset *src = NULL;
	int i;
	if (ti->shr)
		def(pfx, prefix, "SHR", ti->shr, 1);
	if (flags->minvalid)
		def(pfx, prefix, "MIN", ti->min, 0);
	if (flags->maxvalid)
		def(pfx, prefix, "MAX", ti->max, 0);
	if (flags->alignvalid)
		def(pfx, prefix, "ALIGN", ti->align, 0);
	if (flags->radixvalid)
		def(pfx, prefix, "RADIX", ti->radix, 0);
	for (i = 0; i < ti->valsnum; i++) {
		struct rnnvalue *v = ti->vals[i];
		char *n;
		if (!rnndec_varmatch(ctx, &v->varinfo) || !v->valvalid)
			continue;
		n = cat(prefix, v->name);
		def(pfx, n, NULL, v->value << shift, 0);
		free(n);
	}
	if (ti->type == RNN_TTYPE_INLINE_BITSET && ti->name)
		src = rnn_findbitset(db, ti->name);
	for (i = 0; i < ti->bitfieldsnum; i++)
		printbitfield(pfx, ti->bitfields[i], prefix, shift, src);
	printref(ti);
}

static void printbitfield(const char *pfx, struct rnnbitfield *bf, const char *prefix, int shift,
			  struct rnnbitset *src)
{
	struct rnnbitfield *orig = source_field(src, bf);
	char *n;
	if (!rnndec_varmatch(ctx, &bf->varinfo))
		return;
	n = cat(prefix, bf->name);
	if (bf->typeinfo.type == RNN_TTYPE_BOOLEAN) {
		def(pfx, n, NULL, bf->mask << shift, 0);
	} else {
		def(pfx, n, "MASK", bf->mask << shift, 0);
		def(pfx, n, "SHIFT", bf->low + shift, 1);
	}
	printtypeinfo(pfx, &bf->typeinfo, orig ? &orig->typeinfo : &bf->typeinfo, n, bf->low + shift);
	free(n);
}

static int mark(const char *name)
{
	int i;
	for (i = 0; i < nseen; i++)
		if (!strcmp(seen[i], name))
			return 0;
	seen = realloc(seen, sizeof *seen * (nseen + 1));
	seen[nseen++] = strdup(name);
	return 1;
}

static int printenum(struct rnnenum *en)
{
	int i;
	if (!mark(en->name))
		return 0;
	if (!rnndec_varmatch(ctx, &en->varinfo)) {
		fprintf(stderr, "rnnwalk: enum %s is dead for the selected variants\n", en->name);
		return 1;
	}
	for (i = 0; i < en->valsnum; i++) {
		struct rnnvalue *v = en->vals[i];
		char *n;
		if (!rnndec_varmatch(ctx, &v->varinfo) || !v->valvalid)
			continue;
		n = cat(en->bare ? NULL : en->name, v->name);
		def("NV", n, NULL, v->value, 0);
		free(n);
	}
	return 0;
}

static int printbitset(struct rnnbitset *bs)
{
	int i;
	if (!mark(bs->name))
		return 0;
	if (!rnndec_varmatch(ctx, &bs->varinfo)) {
		fprintf(stderr, "rnnwalk: bitset %s is dead for the selected variants\n", bs->name);
		return 1;
	}
	for (i = 0; i < bs->bitfieldsnum; i++)
		printbitfield("NV", bs->bitfields[i], bs->bare ? NULL : bs->name, 0, NULL);
	return 0;
}

static void printref(struct rnntypeinfo *ti)
{
	if (ti->type == RNN_TTYPE_ENUM && strcmp(ti->eenum->name, "chipset") &&
	    strcmp(ti->eenum->name, "obj-class"))
		printenum(ti->eenum);
	if (ti->type == RNN_TTYPE_BITSET)
		printbitset(ti->ebitset);
}

/* 2: the current path is selected; 1: a pattern may still match below; 0: neither */
static int selstate(void)
{
	int i, k, best = 0;
	if (!npats)
		return 2;
	for (i = 0; i < npats; i++) {
		char buf[256], *comp[MAXDEPTH], *save;
		int n = 0, ok = 1;
		snprintf(buf, sizeof buf, "%s", pats[i]);
		for (comp[n] = strtok_r(buf, ".", &save); comp[n] && n < MAXDEPTH - 1; comp[++n] = strtok_r(NULL, ".", &save))
			;
		for (k = 0; k < depth && k < n; k++)
			if (fnmatch(comp[k], path[k], 0))
				ok = 0;
		if (!ok)
			continue;
		if (depth >= n)
			return 2;
		best = 1;
	}
	return best;
}

static void printdelem(struct rnndelem *e, uint64_t offset, const char *prefix, int selected)
{
	char *n = NULL;
	int i, sel = selected;
	if (!rnndec_varmatch(ctx, &e->varinfo))
		return;
	if (e->name) {
		path[depth++] = e->name;
		sel = selected == 2 ? 2 : selstate();
		if (!sel) {
			depth--;
			return;
		}
	}
	if (e->length != 1)
		strides[nstrides++] = e->stride;
	if (e->name) {
		n = cat(prefix, e->name);
		if (sel == 2) {
			if (nstrides) {
				printf("%s_%s(", P, n);
				for (i = 0; i < nstrides; i++)
					printf("%si%d", i ? ", " : "", i);
				printf(") (0x%08" PRIx64, offset + e->offset);
				for (i = 0; i < nstrides; i++)
					printf(" + 0x%" PRIx64 "*(i%d)", strides[i], i);
				printf(")\n");
			} else {
				def(P, n, NULL, offset + e->offset, 0);
			}
			if (e->stride)
				def(P, n, "ESIZE", e->stride, 0);
			if (e->length != 1)
				def(P, n, "LEN", e->length, 0);
			printtypeinfo(P, &e->typeinfo, &e->typeinfo, n, 0);
		}
	}
	for (i = 0; i < e->subelemsnum; i++)
		printdelem(e->subelems[i], offset + e->offset, n ? n : prefix, sel);
	if (e->length != 1)
		nstrides--;
	if (e->name)
		depth--;
	free(n);
}

static int walkdomain(const char *name)
{
	struct rnndomain *dom = rnn_finddomain(db, name);
	int i;
	if (!dom) {
		fprintf(stderr, "rnnwalk: no domain %s\n", name);
		return 1;
	}
	if (!rnndec_varmatch(ctx, &dom->varinfo)) {
		fprintf(stderr, "rnnwalk: domain %s is dead\n", name);
		return 1;
	}
	if (!dom->bare && dom->size)
		def(P, dom->name, "SIZE", dom->size, 0);
	for (i = 0; i < dom->subelemsnum; i++)
		printdelem(dom->subelems[i], 0, dom->bare ? NULL : dom->name, npats ? 1 : 2);
	return 0;
}

static int printconst(const char *name, const char *enumname, const char *value)
{
	struct rnnenum *en = rnn_findenum(db, enumname);
	int i;
	if (en)
		for (i = 0; i < en->valsnum; i++)
			if (!strcmp(en->vals[i]->name, value) && en->vals[i]->valvalid) {
				def(P, name, NULL, en->vals[i]->value, 0);
				return 0;
			}
	fprintf(stderr, "rnnwalk: no value %s in enum %s\n", value, enumname);
	return 1;
}

int main(int argc, char **argv)
{
	int i, ret = 0;
	rnn_init();
	db = rnn_newdb();
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-v") || !strcmp(a, "-K")) {
			i += !strcmp(a, "-v") ? 2 : 3;
		} else if (!strcmp(a, "-p") || !strcmp(a, "-d") || !strcmp(a, "-b") || !strcmp(a, "-e")) {
			i++;
		} else if (!strcmp(a, "-s")) {
			if (npats == MAXPAT)
				return 1;
			pats[npats++] = argv[++i];
		} else {
			rnn_parsefile(db, argv[i]);
		}
		if (i >= argc) {
			fprintf(stderr, "rnnwalk: %s needs arguments\n", a);
			return 1;
		}
	}
	rnn_prepdb(db);
	if (db->estatus) {
		fprintf(stderr, "rnnwalk: rnndb errors\n");
		return 1;
	}
	ctx = rnndec_newcontext(db);
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-v")) {
			if (!rnndec_varadd(ctx, argv[i + 1], argv[i + 2])) {
				fprintf(stderr, "rnnwalk: bad variant %s %s\n", argv[i + 1], argv[i + 2]);
				return 1;
			}
			i += 2;
		}
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-p")) {
			P = argv[++i];
		} else if (!strcmp(a, "-v")) {
			i += 2;
		} else if (!strcmp(a, "-K")) {
			ret |= printconst(argv[i + 1], argv[i + 2], argv[i + 3]);
			i += 3;
		} else if (!strcmp(a, "-d")) {
			ret |= walkdomain(argv[++i]);
		} else if (!strcmp(a, "-b")) {
			struct rnnbitset *bs = rnn_findbitset(db, argv[++i]);
			if (!bs) {
				fprintf(stderr, "rnnwalk: no bitset %s\n", argv[i]);
				ret = 1;
			} else {
				ret |= printbitset(bs);
			}
		} else if (!strcmp(a, "-e")) {
			struct rnnenum *en = rnn_findenum(db, argv[++i]);
			if (!en) {
				fprintf(stderr, "rnnwalk: no enum %s\n", argv[i]);
				ret = 1;
			} else {
				ret |= printenum(en);
			}
		} else if (!strcmp(a, "-s")) {
			i++;
		}
	}
	return ret;
}
