/* SPDX-License-Identifier: MIT */
/*
 * biosinfo.c - BIOS.TXT: the VBIOS image analysed on the PC that read it
 * (report.h ci_bios_txt, tools/cardinfo/README.md "BIOS.TXT"). The image
 * itself stays on that PC: the package carries what tools/cardinfo/check
 * needs of it. The sections, in this order:
 *
 *   [image]    the source (PROM, the copy at C0000h), size, SHA-256 and
 *              checksum, the image chain, the PCIR, the version, the date
 *              and the strings of BIT 'S'
 *   [bit]      the BIT header and each entry
 *   [tables]   the tables decoded, as ci_vbios_tables prints them (nv50tool
 *              dcb --rom prints the same for an image file): on a board
 *              whose DCB nouveau repairs the repaired entries, then the
 *              ROM's
 *   [hex]      each table's own bytes, header and entries, at their offset:
 *              the board's configuration data, never x86 code or an init
 *              script's byte. The selfcheck line says whether the tables
 *              decode the same from these bytes alone. On the runtime
 *              copy at C0000h the performance, thermal and fan tables are
 *              "not-judged runtime-copy" blocks without bytes: the POST
 *              reuses or cuts them off (docs/hw/basics.md "Image")
 *   [scripts]  the init scripts walked by the core's own interpreter
 *              (core/bios/init.c) in a dry run that touches nothing: the
 *              init table's scripts, the one at init table + 14, every
 *              script of the display script table, and every SUB_DIRECT and
 *              SUB target met. Per script its opcodes walked and its census,
 *              then every opcode met, every opcode the core has not ported
 *              (script and offset), the conditions and straps the scripts
 *              branch on, the I2C writes. Not on the runtime copy at C0000h
 *   [writes]   what the scripts write to 0x1540, PTHERM, the GPIO and PWM
 *              registers and config 0x50 (PCI mirror 0x88050): register,
 *              the bits written, the value or where it comes from, the
 *              condition in force
 *   [patterns] the cases the driver special-cases: the THERM_EVENT_DETECT
 *              input of PTHERM (core/therm.c), the fan, a fan chip's script
 *   [summary]  the counts check judges by
 *
 * Every line is "key value ...". The walk is bounded by the interpreter's
 * budget (840 opcodes a script, 16 levels) and by BI_SCRIPTS scripts.
 * Portable C in the Open Watcom subset (CLAUDE.md rule 2); NV50INFO.EXE
 * links core/bios/init.c, devinit.c and core/disp/i2c.c for the
 * interpreter, whose dry run calls none of their card accesses.
 */
#include "report.h"
#include "pkg.h"
#include "nv50core/core.h"
#include "nv50core/version.h"
#include "bios/bios.h"
#include <stdlib.h>
#include <string.h>

#define BI_SCRIPTS      128u        /* scripts walked at most */
#define BI_UNPORTED     64u
#define BI_CONDS        96u
#define BI_WRITES       128u
#define BI_I2C          16u
#define BI_BLOCKS       192u
#define BI_BLOCK_MAX    0x1000u     /* bytes of one table in [hex] */
#define BI_HEX_MAX      0x8000u     /* bytes in [hex] in all */
#define BI_OCLK_MAX     16u         /* entries of one clock-compare list */

/* ---------------------------------------------------------------- state */

struct bi_script {
    u32 at;                     /* the script's offset */
    char what[24];              /* post-0, post-unknown, sub-6, subdirect, disp-0-1, oclk-0-0-1 */
    u32 ops;                    /* opcodes the interpreter walked (a REPEAT's body once a round) */
    int err;                    /* 0: it ended at its DONE; else NV50_ERR_* */
    u32 stop_at;
    u8 stop_op;
    u16 count[256];
};

/* a condition or strap the scripts branch on */
enum { BC_COND, BC_CTIME, BC_IOCOND, BC_IOFLAG, BC_RAMCFG, BC_IOSTRAP, BC_XLAT };
struct bi_cond {
    u32 kind, index;
    u32 a, b, c, d, e;
    u32 uses, script;
};

struct bi_write {
    u32 script, at, reg, mask;
    u8 op;
    char val[84];
    char cond[28];
};

struct bi_i2c { u32 script, at; u8 index, addr, count; };

struct bi_block {
    const char *name;
    u32 at, len;                /* raw offsets in the image */
    char info[72];              /* version, header and entry fields, "parsed yes" ... */
};

struct bi {
    const struct nv50_bios *b;
    nv_bool runtime;            /* the copy at C0000h: its thermal and performance tables not judged */
    u32 init_tab, init_len;     /* BIT 'I' */
    u32 cond_tab, iocond_tab, ioflag_tab, macro_tab, xlat_tab;
    struct bi_script *scr;
    u32 nscr;
    nv_bool scr_full;
    u32 count[256];             /* every script */
    struct { u32 script, at; u8 op; } unp[BI_UNPORTED];
    u32 nunp, unp_more;
    struct bi_cond cond[BI_CONDS];
    u32 ncond;
    struct bi_write wr[BI_WRITES];
    u32 nwr, wr_more;
    struct bi_i2c i2c[BI_I2C];
    u32 ni2c;
    struct bi_block blk[BI_BLOCKS];
    u32 nblk, hex_total;
    nv_bool hex_cut;
    /* the walk in progress */
    u32 cur;
    char cond_now[28];
};

static u32 rd08(const struct bi *x, u32 a) { return nv50_bios_rd08(x->b, a); }
static u32 rd16(const struct bi *x, u32 a) { return nv50_bios_rd16(x->b, a); }
static u32 rd32(const struct bi *x, u32 a) { return nv50_bios_rd32(x->b, a); }

/* bios/base.c nvbios_addr: a pointer past image 0 is relative to the 0xe0 image */
static u32 raw(const struct nv50_bios *b, u32 a)
{
    if (a >= b->image0_size && b->imaged_addr) return a - b->image0_size + b->imaged_addr;
    return a;
}

/* ---------------------------------------------------------------- [hex]: the tables' own bytes */

/* raw bytes of the image chain, bounded (the chain is read untranslated) */
static u32 raw16(const struct nv50_bios *b, u32 a)
{
    return a + 1u < b->size ? (u32)b->data[a] | (u32)b->data[a + 1u] << 8 : 0;
}

/* a table's bytes at `at` (a pointer as the parsers read it), cut to the
 * image and to the limits */
static struct bi_block *block(struct bi *x, const char *name, u32 at, u32 len)
{
    struct bi_block *k;
    u32 a = raw(x->b, at);
    if (x->nblk == BI_BLOCKS) { x->hex_cut = NV_TRUE; return NULL; }
    k = &x->blk[x->nblk++];
    k->name = name;
    k->at = a;
    k->info[0] = 0;
    if (a >= x->b->size) len = 0;
    else if (len > x->b->size - a) len = x->b->size - a;
    if (len > BI_BLOCK_MAX) { len = BI_BLOCK_MAX; x->hex_cut = NV_TRUE; }
    if (x->hex_total + len > BI_HEX_MAX) { len = 0; x->hex_cut = NV_TRUE; }
    k->len = len;
    x->hex_total += len;
    return k;
}

/* a table of the runtime copy that the POST reuses or cuts off: no bytes */
static void not_judged(struct bi *x, const char *name, u32 at)
{
    struct bi_block *k = block(x, name, at, 0);
    if (k) strcpy(k->info, "not-judged runtime-copy");
}

/* a table the image does not have */
static struct bi_block *absent(struct bi *x, const char *name, nv_bool needed)
{
    struct bi_block *k = block(x, name, 0, 0);
    if (k) {
        k->at = 0;
        strcpy(k->info, needed ? "absent needed yes" : "absent needed no");
    }
    return k;
}

static void info(struct bi_block *k, const char *fmt, ...)
{
    struct ci_buf t;
    va_list ap;
    if (!k) return;
    ci_buf_init(&t);
    va_start(ap, fmt);
    ci_vprintf(&t, fmt, ap);
    va_end(ap);
    if (!t.oom && t.len) {
        u32 n = t.len < sizeof k->info - 1u ? t.len : (u32)sizeof k->info - 1u;
        memcpy(k->info, t.p, n);
        k->info[n] = 0;
    }
    ci_buf_free(&t);
}

/* a table with the common header: version, header length, entries, entry length */
static u32 table4(struct bi *x, const char *name, u32 at, u32 v, u32 h, u32 c, u32 l, nv_bool parsed, nv_bool needed)
{
    struct bi_block *k;
    if (!at) {
        absent(x, name, needed);
        return 0;
    }
    k = block(x, name, at, h + c * l);
    info(k, "version %02x header %u count %u length %u parsed %s needed %s", v, h, c, l, parsed ? "yes" : "no",
         needed ? "yes" : "no");
    return at;
}

static void bit_data(struct bi *x, const char *name, u8 id)
{
    struct nv50_bit_entry e;
    if (nv50_bit_entry(x->b, id, &e) && e.offset && e.length) {
        struct bi_block *k = block(x, name, e.offset, e.length);
        info(k, "version %u", (u32)e.version);
    }
}

static void blocks(struct bi *x)
{
    const struct nv50_bios *b = x->b;
    struct nv50_bios_image im;
    struct nv50_bit_entry e;
    u8 ver, hdr, cnt, len, snr, ssz, sub;
    u32 t, i;
    int idx;

    /* the image chain: the signature and size, the PCIR pointer, the PCIR
     * and NPDE structures (bytes 3-0x17, the x86 entry, stay out). The
     * chain is read untranslated, as nv50_bios_image does */
    for (idx = 0; idx < 8 && nv50_bios_image(b, idx, &im); idx++) {
        u32 p = im.base + raw16(b, im.base + 0x18u), pl, n;
        struct bi_block *k = block(x, "header", 0, 0);
        if (k) {
            k->at = im.base;
            k->len = im.base + 3u <= b->size ? 3u : 0;
            x->hex_total += k->len;
        }
        k = block(x, "pcir-pointer", 0, 0);
        if (k) {
            k->at = im.base + 0x18u;
            k->len = im.base + 0x1au <= b->size ? 2u : 0;
            x->hex_total += k->len;
        }
        if (p + 0x18u <= b->size) {
            pl = raw16(b, p + 0x0au);
            if (pl < 0x18u || pl > 0x40u) pl = 0x18u;
            k = block(x, "pcir", 0, 0);
            if (k) {
                k->at = p;
                k->len = p + pl <= b->size ? pl : 0x18u;
                x->hex_total += k->len;
            }
            n = (p + pl + 0x0fu) & ~0x0fu;
            if (n + 16u <= b->size && !memcmp(&b->data[n], "NPDE", 4) && (k = block(x, "npde", 0, 0)) != NULL) {
                k->at = n;
                k->len = 16;
                x->hex_total += 16;
            }
        }
        if (im.last) break;
    }
    block(x, "dcb-pointer", 0x36, 2);
    /* BIT: its header and entries */
    if (b->bit_offset) {
        u32 hl = rd08(x, b->bit_offset + 8), rl = rd08(x, b->bit_offset + 9), n = rd08(x, b->bit_offset + 10);
        if (hl < 12u) hl = 12u;
        block(x, "bit", b->bit_offset, hl + n * rl);
    }
    bit_data(x, "bit-i", 'i');
    bit_data(x, "bit-A", 'A');
    bit_data(x, "bit-C", 'C');
    bit_data(x, "bit-M", 'M');
    bit_data(x, "bit-P", 'P');
    bit_data(x, "bit-U", 'U');
    /* BIT 'A': the DAC load value table (nv50_bios_dactestval) */
    if (nv50_bit_entry(b, 'A', &e) && e.length == 3 && (t = rd16(x, e.offset)) != 0)
        info(block(x, "dacload", t, 8), "version %02x", rd08(x, t));
    /* DCB and the tables it points to */
    t = rd16(x, 0x36);
    if (t) {
        u32 v = rd08(x, t), h = rd08(x, t + 1), c = rd08(x, t + 2), l = rd08(x, t + 3);
        nv_bool ok = nv50_dcb_table(b, &ver, &hdr, &cnt, &len) != 0;
        if (v < 0x30) { h = 8; l = 8; c = 0; }
        table4(x, "dcb", t, v, h, c, l, ok, NV_TRUE);
        if (ok && ver >= 0x30) {
            u32 p;
            p = rd16(x, t + 4);
            table4(x, "i2c", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 2), rd08(x, p + 3),
                   p && rd08(x, p) >= 0x30 && rd08(x, p) < 0x42, NV_TRUE);
            p = hdr >= 0x0c ? rd16(x, t + 0x0a) : 0;
            table4(x, "gpio", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 2), rd08(x, p + 3),
                   p && rd08(x, p) >= 0x30 && rd08(x, p) <= 0x41, NV_TRUE);
            p = hdr >= 0x16 ? rd16(x, t + 0x14) : 0;
            table4(x, "conn", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 2), rd08(x, p + 3),
                   p && (rd08(x, p) == 0x30 || rd08(x, p) == 0x40), NV_TRUE);
            p = ver == 0x30 || ver == 0x40 || ver == 0x41 ? rd16(x, t + 18) : 0;
            table4(x, "extdev", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 2), rd08(x, p + 3), p != 0, NV_FALSE);
        }
    } else {
        absent(x, "dcb", NV_TRUE);
    }
    /* BIT 'P': the performance table, the thermal table, the fan table.
     * The runtime copy keeps none of them (docs/hw/basics.md "Image") */
    if (nv50_bit_entry(b, 'P', &e) && x->runtime) {
        not_judged(x, "perf", e.version <= 2 ? rd32(x, e.offset) : 0);
        not_judged(x, "therm", e.version == 1 ? rd32(x, e.offset + 12u) : e.version == 2 ? rd32(x, e.offset + 16u) : 0);
        if (e.version == 2 && e.length >= 0x5cu && rd32(x, e.offset + 0x58u)) not_judged(x, "fan", rd32(x, e.offset + 0x58u));
    } else if (nv50_bit_entry(b, 'P', &e)) {
        u32 p = e.version <= 2 ? rd32(x, e.offset) : 0;
        if (p) {
            u32 v = rd08(x, p), h = rd08(x, p + 1), c, l, sn = 0, ss = 0;
            nv_bool ok;
            if (v >= 0x40) { c = rd08(x, p + 5); l = rd08(x, p + 2); sn = rd08(x, p + 4); ss = rd08(x, p + 3); }
            else { c = rd08(x, p + 2); l = rd08(x, p + 3); sn = rd08(x, p + 4); ss = rd08(x, p + 5); }
            if (v < 0x20 || v > 0x40) { c = 0; l = 0; sn = 0; }
            ok = nv50_bios_perf_table(b, &ver, &hdr, &cnt, &len, &snr, &ssz) != 0;
            if (ok && cnt) {
                struct nv50_bios_perf pe;
                ok = nv50_bios_perf_parse(b, 0, &ver, &pe) != 0;
            }
            info(block(x, "perf", p, h + c * (l + sn * ss)), "version %02x header %u count %u length %u sub %ux%u parsed %s needed no",
                 v, h, c, l, sn, ss, ok ? "yes" : "no");
        } else {
            absent(x, "perf", NV_FALSE);
        }
        /* bios/therm.c therm_table, as core/therm.c and the report read it */
        p = e.version == 1 ? rd32(x, e.offset + 12u) : e.version == 2 ? rd32(x, e.offset + 16u) : 0;
        if (p)
            info(block(x, "therm", p, rd08(x, p + 1) + rd08(x, p + 3) * rd08(x, p + 2)),
                 "version %02x header %u count %u length %u parsed %s needed no", rd08(x, p), rd08(x, p + 1),
                 rd08(x, p + 3), rd08(x, p + 2), rd08(x, p + 2) >= 3u ? "yes" : "no");
        else
            absent(x, "therm", NV_FALSE);
        /* bios/fan.c nvbios_fan_table: BIT 'P' version 2 at 0x58 (the GT21x tables; the core reads the thermal table's) */
        p = e.version == 2 && e.length >= 0x5cu ? rd32(x, e.offset + 0x58u) : 0;
        if (p) table4(x, "fan", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 2), rd08(x, p + 3), NV_FALSE, NV_FALSE);
    }
    /* BIT 'C': the PLL limits and, from version 0x30, each entry's limits */
    if (nv50_bit_entry(b, 'C', &e)) {
        u32 p = e.version == 1 && e.length >= 10u ? rd16(x, e.offset + 8u) : e.version == 2 && e.length >= 4u ? rd32(x, e.offset) : 0;
        if (p) {
            u32 v = rd08(x, p), h = rd08(x, p + 1), l = rd08(x, p + 2), c = rd08(x, p + 3);
            info(block(x, "pll", p, h + c * l), "version %02x header %u count %u length %u parsed %s needed yes", v, h, c, l,
                 v == 0x20 || v == 0x21 || v == 0x30 || v == 0x40 ? "yes" : "no");
            if (v == 0x30 || v == 0x40)
                for (i = 0; i < c && i < 32u; i++) {
                    u32 s = rd16(x, p + h + i * l + 1u);
                    if (s) block(x, "pll-limits", s, v == 0x30 ? 32u : 14u);
                }
        } else {
            absent(x, "pll", NV_TRUE);
        }
    }
    /* BIT 'M': the RAM configuration strap's translation */
    if (nv50_bit_entry(b, 'M', &e)) {
        u32 p = e.version == 1 && e.length >= 5u ? rd16(x, e.offset + 3u) : e.version == 2 && e.length >= 3u ? rd16(x, e.offset + 1u) : 0;
        if (p) info(block(x, "ramcfg", p, 16), "groups %u", (u32)nv50_bios_ramcfg_count(b));
    }
    /* BIT 'U': the display script table, its subtables and their clock-compare lists (the scripts stay out) */
    t = nv50_bios_disp_table(b, &ver, &hdr, &cnt, &len, &sub);
    if (t) {
        info(block(x, "disp", t, hdr + cnt * len), "version %02x header %u count %u length %u sub %u parsed yes needed yes",
             ver, hdr, cnt, len, sub);
        for (i = 0; i < cnt; i++) {
            struct nv50_bios_outp o;
            u8 ov, oh, oc, ol;
            u32 d = nv50_bios_outp_parse(b, (u8)i, &ov, &oh, &oc, &ol, &o), j;
            if (!d) continue;
            block(x, "disp-outp", d, oh + oc * ol);
            for (j = 0; j < oc; j++) {
                struct nv50_bios_ocfg c;
                u32 m;
                if (!nv50_bios_ocfg_parse(b, d, (u8)j, &ov, &oh, &oc, &ol, &c)) continue;
                for (m = 0; m < 2u; m++) {
                    u32 n = 0, at = c.clkcmp[m];
                    if (!at) continue;
                    while (n < BI_OCLK_MAX && rd16(x, at + n * 4u)) n++;
                    block(x, "disp-oclk", at, (n < BI_OCLK_MAX ? n + 1u : n) * 4u);
                }
            }
        }
    } else {
        u32 p = 0;
        if (nv50_bit_entry(b, 'U', &e) && e.version == 1) p = rd16(x, e.offset);
        if (p) table4(x, "disp", p, rd08(x, p), rd08(x, p + 1), rd08(x, p + 3), rd08(x, p + 2), NV_FALSE, NV_TRUE);
        else absent(x, "disp", NV_TRUE);
    }
}

/* The tables as ci_vbios_tables decodes them, from the image and from the
 * [hex] bytes alone: 1 when equal */
static int selfcheck(struct bi *x, u32 chipset)
{
    struct nv50_bios s;
    struct ci_buf a, c;
    u8 *sp;
    u32 i;
    int same;
    sp = (u8 *)calloc(1, x->b->size);
    if (!sp) return -1;
    for (i = 0; i < x->nblk; i++)
        if (x->blk[i].len && x->blk[i].at + x->blk[i].len <= x->b->size)
            memcpy(sp + x->blk[i].at, x->b->data + x->blk[i].at, x->blk[i].len);
    ci_buf_init(&a);
    ci_buf_init(&c);
    ci_vbios_tables(x->b, &a, x->runtime);
    if (nv50_bios_parse(&s, sp, x->b->size, chipset) == NV50_OK) {
        s.crystal = x->b->crystal;
        s.pci_id = x->b->pci_id;        /* the board as the image's, no second log line */
        s.subsys = x->b->subsys;
        ci_vbios_tables(&s, &c, x->runtime);
    }
    same = !a.oom && !c.oom && a.len == c.len && !memcmp(a.p, c.p, a.len);
    ci_buf_free(&a);
    ci_buf_free(&c);
    free(sp);
    return same;
}

/* ---------------------------------------------------------------- [scripts]: the walk */

static void enqueue(struct bi *x, u32 at, const char *what)
{
    u32 i;
    if (!at || at >= x->b->size) return;
    for (i = 0; i < x->nscr; i++)
        if (x->scr[i].at == at) return;
    if (x->nscr == BI_SCRIPTS) { x->scr_full = NV_TRUE; return; }
    memset(&x->scr[x->nscr], 0, sizeof x->scr[0]);
    x->scr[x->nscr].at = at;
    strncpy(x->scr[x->nscr].what, what, sizeof x->scr[0].what - 1u);
    x->nscr++;
}

static void enqueue_n(struct bi *x, u32 at, const char *pre, u32 a, u32 b, u32 c, u32 parts)
{
    struct ci_buf t;
    ci_buf_init(&t);
    ci_puts(&t, pre);
    if (parts > 0) ci_printf(&t, "-%u", a);
    if (parts > 1) ci_printf(&t, "-%u", b);
    if (parts > 2) ci_printf(&t, "-%u", c);
    ci_put(&t, "", 1);
    if (!t.oom) enqueue(x, at, t.p);
    ci_buf_free(&t);
}

static struct bi_cond *cond_add(struct bi *x, u32 kind, u32 index, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    u32 i;
    for (i = 0; i < x->ncond; i++) {
        struct bi_cond *k = &x->cond[i];
        if (k->kind == kind && k->index == index && k->a == a && k->b == b && k->c == c && k->d == d && k->e == e) {
            k->uses++;
            return k;
        }
    }
    if (x->ncond == BI_CONDS) return NULL;
    x->cond[x->ncond].kind = kind;
    x->cond[x->ncond].index = index;
    x->cond[x->ncond].a = a;
    x->cond[x->ncond].b = b;
    x->cond[x->ncond].c = c;
    x->cond[x->ncond].d = d;
    x->cond[x->ncond].e = e;
    x->cond[x->ncond].uses = 1;
    x->cond[x->ncond].script = x->scr[x->cur].at;
    return &x->cond[x->ncond++];
}

/* 0x1540, PTHERM, the GPIO and PWM registers with their interrupts and
 * PTHERM_INPUT, config 0x50 through the PCI mirror */
static nv_bool watched(u32 r)
{
    return r == 0x001540u || (r >= 0x020000u && r < 0x021000u) || (r >= 0x00e050u && r <= 0x00e074u) ||
           (r >= 0x00e100u && r <= 0x00e120u) || r == 0x00e1f4u || (r >= 0x00e280u && r <= 0x00e28cu) ||
           r == 0x088050u;
}

static void wr_add(struct bi *x, u32 at, u8 op, u32 reg, u32 mask, const char *fmt, ...)
{
    struct bi_write *w;
    struct ci_buf t;
    va_list ap;
    u32 i;
    if (reg & 0xe0000000u) return;          /* head, OR or link relative: a display register */
    reg &= 0x00fffffcu;
    if (!watched(reg)) return;
    for (i = 0; i < x->nwr; i++)
        if (x->wr[i].at == at && x->wr[i].reg == reg) return;      /* a REPEAT's next round */
    if (x->nwr == BI_WRITES) { x->wr_more++; return; }
    w = &x->wr[x->nwr++];
    w->script = x->scr[x->cur].at;
    w->at = at;
    w->op = op;
    w->reg = reg;
    w->mask = mask;
    strcpy(w->cond, x->cond_now);
    ci_buf_init(&t);
    va_start(ap, fmt);
    ci_vprintf(&t, fmt, ap);
    va_end(ap);
    w->val[0] = 0;
    if (!t.oom && t.len) {
        u32 n = t.len < sizeof w->val - 1u ? t.len : (u32)sizeof w->val - 1u;
        memcpy(w->val, t.p, n);
        w->val[n] = 0;
    }
    ci_buf_free(&t);
}

static void set_cond(struct bi *x, const char *what, u32 index)
{
    struct ci_buf t;
    ci_buf_init(&t);
    ci_printf(&t, "%s %02x", what, index);
    ci_put(&t, "", 1);
    if (!t.oom && t.len < sizeof x->cond_now) strcpy(x->cond_now, t.p);
    ci_buf_free(&t);
}

/* values chosen by a strap or a VGA register, as one field */
static void list_values(struct bi *x, struct ci_buf *t, u32 at, u32 n, u32 step)
{
    u32 i;
    for (i = 0; i < n && i < 8u; i++) ci_printf(t, "%s%08x", i ? "," : "", rd32(x, at + i * step));
    if (n > 8u) ci_puts(t, ",...");
}

/* the interpreter's hook: called once per opcode before it runs, known or not */
static void on_op(void *ctx, const struct nv50_bios_init *init, u8 op, const char *name)
{
    struct bi *x = (struct bi *)ctx;
    struct bi_script *s = &x->scr[x->cur];
    u32 o = init->offset, i;
    (void)name;
    if (s->count[op] < 0xffffu) s->count[op]++;
    x->count[op]++;
    if (!nv50_bios_opcode_ported(op)) {
        if (!s->stop_at) { s->stop_at = o; s->stop_op = op; }
        for (i = 0; i < x->nunp; i++) if (x->unp[i].at == o) break;
        if (i == x->nunp) {
            if (x->nunp < BI_UNPORTED) {
                x->unp[x->nunp].script = s->at;
                x->unp[x->nunp].at = o;
                x->unp[x->nunp].op = op;
                x->nunp++;
            } else {
                x->unp_more++;
            }
        }
        return;
    }
    switch (op) {
    case 0x5b:                                  /* SUB_DIRECT: the dry run does not enter it, the census does */
        enqueue(x, rd16(x, o + 1), "subdirect");
        break;
    case 0x6b:                                  /* SUB: an init table script by index */
        enqueue_n(x, nv50_bios_script(x->b, (int)rd08(x, o + 1)), "sub", rd08(x, o + 1), 0, 0, 1);
        break;
    case 0x75:                                  /* CONDITION */
    case 0x56: {                                /* CONDITION_TIME */
        u32 c = rd08(x, o + 1), t = x->cond_tab;
        cond_add(x, op == 0x75 ? BC_COND : BC_CTIME, c, t ? rd32(x, t + c * 12u) : 0, t ? rd32(x, t + c * 12u + 4u) : 0,
                 t ? rd32(x, t + c * 12u + 8u) : 0, op == 0x56 ? rd08(x, o + 2) : 0, t != 0);
        set_cond(x, op == 0x75 ? "condition" : "condition_time", c);
        break;
    }
    case 0x76: {                                /* IO_CONDITION */
        u32 c = rd08(x, o + 1), t = x->iocond_tab;
        cond_add(x, BC_IOCOND, c, t ? rd16(x, t + c * 5u) : 0, t ? rd08(x, t + c * 5u + 2u) : 0,
                 t ? rd08(x, t + c * 5u + 3u) : 0, t ? rd08(x, t + c * 5u + 4u) : 0, t != 0);
        set_cond(x, "io_condition", c);
        break;
    }
    case 0x39: {                                /* IO_FLAG_CONDITION */
        u32 c = rd08(x, o + 1), t = x->ioflag_tab;
        cond_add(x, BC_IOFLAG, c, t ? rd16(x, t + c * 9u) : 0, t ? rd08(x, t + c * 9u + 2u) : 0,
                 t ? rd08(x, t + c * 9u + 3u) : 0, t ? rd08(x, t + c * 9u + 4u) : 0, t ? rd08(x, t + c * 9u + 8u) : 0);
        set_cond(x, "io_flag_condition", c);
        break;
    }
    case 0x38:                                  /* NOT */
        if (x->cond_now[0] && strncmp(x->cond_now, "not ", 4) && strlen(x->cond_now) + 5u < sizeof x->cond_now) {
            memmove(x->cond_now + 4, x->cond_now, strlen(x->cond_now) + 1u);
            memcpy(x->cond_now, "not ", 4);
        } else if (!strncmp(x->cond_now, "not ", 4)) {
            memmove(x->cond_now, x->cond_now + 4, strlen(x->cond_now + 4) + 1u);
        }
        break;
    case 0x72:                                  /* RESUME */
    case 0x71:                                  /* DONE */
        x->cond_now[0] = 0;
        break;
    case 0x87:                                  /* RAM_RESTRICT_PLL: a strap */
        cond_add(x, BC_RAMCFG, 0, nv50_bios_ramcfg_count(x->b), 0, 0, 0, 0);
        break;
    case 0x32:                                  /* IO_RESTRICT_PROG */
    case 0x4a: {                                /* IO_RESTRICT_PLL2 */
        cond_add(x, BC_IOSTRAP, 0, rd16(x, o + 1), rd08(x, o + 3), rd08(x, o + 4), rd08(x, o + 5), 0);
        if (op == 0x32) {
            struct ci_buf t;
            ci_buf_init(&t);
            ci_printf(&t, "by %04x[%02x]&%02x>>%u: ", rd16(x, o + 1), rd08(x, o + 3), rd08(x, o + 4), rd08(x, o + 5));
            list_values(x, &t, o + 11u, rd08(x, o + 6), 4);
            ci_put(&t, "", 1);
            if (!t.oom) wr_add(x, o, op, rd32(x, o + 7), 0xffffffffu, "%s", t.p);
            ci_buf_free(&t);
        }
        break;
    }
    case 0x7a:                                  /* ZM_REG */
        wr_add(x, o, op, rd32(x, o + 1), 0xffffffffu, "%08x", rd32(x, o + 5));
        break;
    case 0x6e:                                  /* NV_REG: (R & mask) | data, so ~mask | data may change */
        wr_add(x, o, op, rd32(x, o + 1), ~rd32(x, o + 5) | rd32(x, o + 9), "%08x", rd32(x, o + 9));
        break;
    case 0x58: {                                /* ZM_REG_SEQUENCE */
        u32 base = rd32(x, o + 1), n = rd08(x, o + 5);
        for (i = 0; i < n; i++) wr_add(x, o, op, base + i * 4u, 0xffffffffu, "%08x", rd32(x, o + 6u + i * 4u));
        break;
    }
    case 0x6f: {                                /* MACRO */
        u32 t = x->macro_tab, m = rd08(x, o + 1);
        if (t) wr_add(x, o, op, rd32(x, t + m * 8u), 0xffffffffu, "%08x", rd32(x, t + m * 8u + 4u));
        break;
    }
    case 0x5f:                                  /* COPY_NV_REG */
        wr_add(x, o, op, rd32(x, o + 14), ~rd32(x, o + 18), "copy R[%06x]", rd32(x, o + 1));
        break;
    case 0x90:                                  /* COPY_ZM_REG */
        wr_add(x, o, op, rd32(x, o + 5), 0xffffffffu, "copy R[%06x]", rd32(x, o + 1));
        break;
    case 0x96:                                  /* INIT_XLAT */
        cond_add(x, BC_XLAT, rd08(x, o + 7), rd32(x, o + 1), rd08(x, o + 5), rd08(x, o + 6), 0, 0);
        wr_add(x, o, op, rd32(x, o + 8), ~rd32(x, o + 12), "xlat %02x of R[%06x] shifted %02x masked %02x, shifted %02x",
               rd08(x, o + 7), rd32(x, o + 1), rd08(x, o + 5), rd08(x, o + 6), rd08(x, o + 16));
        break;
    case 0x8f: {                                /* RAM_RESTRICT_ZM_REG_GROUP */
        u32 addr = rd32(x, o + 1), incr = rd08(x, o + 5), num = rd08(x, o + 6), cnt = nv50_bios_ramcfg_count(x->b);
        cond_add(x, BC_RAMCFG, 0, cnt, 0, 0, 0, 0);
        for (i = 0; i < num; i++) {
            struct ci_buf t;
            ci_buf_init(&t);
            ci_puts(&t, "by ramcfg: ");
            list_values(x, &t, o + 7u + i * cnt * 4u, cnt, 4);
            ci_put(&t, "", 1);
            if (!t.oom) wr_add(x, o, op, addr + i * incr, 0xffffffffu, "%s", t.p);
            ci_buf_free(&t);
        }
        break;
    }
    case 0x8e:                                  /* GPIO: every entry of the GPIO table set to its default */
        wr_add(x, o, op, 0x00e100u, 0, "gpio-table");
        break;
    case 0x4d: {                                /* ZM_I2C_BYTE */
        for (i = 0; i < x->ni2c; i++) if (x->i2c[i].at == o) break;
        if (i == x->ni2c && x->ni2c < BI_I2C) {
            x->i2c[x->ni2c].script = s->at;
            x->i2c[x->ni2c].at = o;
            x->i2c[x->ni2c].index = (u8)rd08(x, o + 1);
            x->i2c[x->ni2c].addr = (u8)rd08(x, o + 2);
            x->i2c[x->ni2c].count = (u8)rd08(x, o + 3);
            x->ni2c++;
        }
        break;
    }
    default:
        break;
    }
}

static void walk(struct bi *x, u32 i)
{
    struct nv50_bios_init init;
    struct bi_script *s = &x->scr[i];
    int r;
    x->cur = i;
    x->cond_now[0] = 0;
    nv50_bios_init_setup(&init, x->b, NULL, s->at, NV_FALSE);
    init.on_op = on_op;
    init.on_op_ctx = x;
    r = nv50_bios_exec(&init);
    s->ops = init.ops;
    s->err = r ? r : init.error;
    if (s->err && !s->stop_at) {
        s->stop_at = init.offset;
        s->stop_op = (u8)rd08(x, init.offset);
    }
}

static void scripts(struct bi *x)
{
    u8 ver, hdr, cnt, len, sub;
    u32 i;
    int k;
    for (k = 0; k < 64; k++) {
        u32 at = nv50_bios_script(x->b, k);
        if (!at) break;
        enqueue_n(x, at, "post", (u32)k, 0, 0, 1);
    }
    enqueue(x, nv50_bios_unknown_script(x->b), "post-unknown");
    if (nv50_bios_disp_table(x->b, &ver, &hdr, &cnt, &len, &sub)) {
        for (i = 0; i < cnt; i++) {
            struct nv50_bios_outp o;
            u8 ov, oh, oc, ol;
            u32 d = nv50_bios_outp_parse(x->b, (u8)i, &ov, &oh, &oc, &ol, &o), j, m, n;
            if (!d) continue;
            for (j = 0; j < 3u; j++) enqueue_n(x, o.script[j], "disp", i, j, 0, 2);
            for (j = 0; j < oc; j++) {
                struct nv50_bios_ocfg c;
                if (!nv50_bios_ocfg_parse(x->b, d, (u8)j, &ov, &oh, &oc, &ol, &c)) continue;
                for (m = 0; m < 2u; m++)
                    for (n = 0; c.clkcmp[m] && n < BI_OCLK_MAX; n++) {
                        u32 f = rd16(x, c.clkcmp[m] + n * 4u);
                        enqueue_n(x, rd16(x, c.clkcmp[m] + n * 4u + 2u), "oclk", i, j, m, 3);
                        if (!f) break;
                    }
            }
        }
    }
    for (i = 0; i < x->nscr; i++) walk(x, i);     /* the walk appends the SUB and SUB_DIRECT targets */
}

/* ---------------------------------------------------------------- the text */

static const char *const string_names[] = { "signon", "version", "copyright", "oem", "vendor", "product", "revision" };

/* printable ASCII up to a NUL, CR and LF as one space, at most 80 characters */
static void put_string(struct ci_buf *o, const struct nv50_bios *b, u32 at, u32 len)
{
    char s[84];
    u32 i, n = 0;
    nv_bool sp = NV_FALSE;
    for (i = 0; i < len && n < 80u; i++) {
        u32 ch = nv50_bios_rd08(b, at + i);
        if (!ch) break;
        if (ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') { sp = n != 0; continue; }
        if (sp && n < 79u) s[n++] = ' ';
        sp = NV_FALSE;
        s[n++] = ch >= 0x20u && ch < 0x7fu ? (char)ch : '?';
    }
    s[n] = 0;
    ci_puts(o, s);
}

static void sec_image(struct bi *x, const struct ci_bios_src *src, const char *source, struct ci_buf *o)
{
    const struct nv50_bios *b = x->b;
    struct nv50_bios_image im;
    struct nv50_bit_entry e;
    char hex[65];
    int idx;
    ci_puts(o, "[image]\n");
    ci_printf(o, "source %s\n", source);
    ci_printf(o, "chipset %02x\n", b->chipset);
    ci_printf(o, "size %u\n", b->size);
    ci_sha256_hex(b->data, b->size, hex);
    ci_printf(o, "sha256 %s\n", hex);
    for (idx = 0; idx < 8 && nv50_bios_image(b, idx, &im); idx++) {
        u32 p = im.base + raw16(b, im.base + 0x18u), sum = 0, k;
        for (k = im.base; k < im.base + im.size && k < b->size; k++) sum += b->data[k];
        ci_printf(o, "image %u %05x %u type %02x%s checksum %02x %s", (u32)idx, im.base, im.size, (u32)im.type,
                  im.last ? " last" : "", sum & 0xffu, (sum & 0xffu) ? "bad" : "ok");
        if (p + 0x18u <= b->size && !memcmp(&b->data[p], "PCIR", 4))
            ci_printf(o, " pcir %04x:%04x class %02x%02x%02x", raw16(b, p + 4u), raw16(b, p + 6u),
                      (u32)b->data[p + 0x0fu], (u32)b->data[p + 0x0eu], (u32)b->data[p + 0x0du]);
        ci_puts(o, "\n");
        if (im.last) break;
    }
    ci_printf(o, "version %02x.%02x.%02x.%02x.%02x\n", (u32)b->ver_major, (u32)b->ver_chip, (u32)b->ver_minor,
              (u32)b->ver_micro, (u32)b->ver_patch);
    if (nv50_bit_entry(b, 'i', &e) && e.length >= 0x17u) {
        ci_puts(o, "date ");
        put_string(o, b, e.offset + 0x0fu, 8);
        ci_puts(o, "\n");
    }
    if (nv50_bit_entry(b, 'S', &e)) {
        u32 k;
        for (k = 0; k < 7u && (k + 1u) * 3u <= e.length; k++) {
            u32 p = nv50_bios_rd16(b, e.offset + k * 3u), l = nv50_bios_rd08(b, e.offset + k * 3u + 2u);
            if (!p) continue;
            ci_printf(o, "string %s ", string_names[k]);
            put_string(o, b, p, l);
            ci_puts(o, "\n");
        }
    }
    (void)src;
}

static void sec_bit(struct bi *x, struct ci_buf *o)
{
    const struct nv50_bios *b = x->b;
    u32 n, i, at, step;
    static const u8 bmp_sig[5] = { 0xff, 0x7f, 'N', 'V', 0 };
    ci_puts(o, "[bit]\n");
    n = nv50_bios_rd08(b, b->bit_offset + 10);
    step = nv50_bios_rd08(b, b->bit_offset + 9);
    ci_printf(o, "bit %04x version %04x header %u entry %u count %u\n", b->bit_offset, (u32)nv50_bios_rd16(b, b->bit_offset + 6),
              (u32)nv50_bios_rd08(b, b->bit_offset + 8), step, n);
    for (i = 0, at = b->bit_offset + 12u; i < n && i < 64u; i++, at += step) {
        u32 id = nv50_bios_rd08(b, at);
        ci_printf(o, "entry %c %u %u %04x\n", id >= 0x21u && id < 0x7fu ? (int)id : '?', (u32)nv50_bios_rd08(b, at + 1),
                  (u32)nv50_bios_rd16(b, at + 2), (u32)nv50_bios_rd16(b, at + 4));
    }
    for (i = 0; i + 5u <= b->size; i++)
        if (!memcmp(&b->data[i], bmp_sig, 5)) break;
    if (i + 5u <= b->size) ci_printf(o, "bmp %05x (the core uses the BIT tables only)\n", i);
    else ci_puts(o, "bmp none\n");
}

static void sec_hex(struct bi *x, int same, struct ci_buf *o)
{
    u32 i, k;
    ci_puts(o, "[hex]\n");
    for (i = 0; i < x->nblk; i++) {
        const struct bi_block *b = &x->blk[i];
        ci_printf(o, "block %s %05x %u%s%s\n", b->name, b->at, b->len, b->info[0] ? " " : "", b->info);
        for (k = 0; k < b->len; k++) {
            if (!(k & 31u)) ci_printf(o, "hex %05x", b->at + k);
            ci_printf(o, " %02x", (u32)x->b->data[b->at + k]);
            if ((k & 31u) == 31u || k + 1u == b->len) ci_puts(o, "\n");
        }
    }
    if (x->hex_cut) ci_printf(o, "cut: more than %u tables or %u bytes\n", BI_BLOCKS, BI_HEX_MAX);
    ci_printf(o, "selfcheck %s\n", same > 0 ? "same" : same < 0 ? "not-run" : "differ");
}

static const char *cond_kind(u32 k)
{
    switch (k) {
    case BC_COND: return "condition";
    case BC_CTIME: return "condition_time";
    case BC_IOCOND: return "io_condition";
    case BC_IOFLAG: return "io_flag_condition";
    case BC_RAMCFG: return "strap ramcfg";
    case BC_IOSTRAP: return "strap io";
    default: return "strap xlat";
    }
}

static void sec_scripts(struct bi *x, struct ci_buf *o, u32 *distinct, u32 *stopped, u32 *ops)
{
    u32 i, k;
    *distinct = *stopped = *ops = 0;
    for (i = 0; i < x->nscr; i++) {
        const struct bi_script *s = &x->scr[i];
        *ops += s->ops;
        ci_printf(o, "script %04x %s ops %u ", s->at, s->what, s->ops);
        if (!s->err) {
            ci_puts(o, "done\n");
        } else {
            const char *nm = nv50_bios_opcode_name(s->stop_op);
            (*stopped)++;
            ci_printf(o, "stopped %04x %02x %s %s\n", s->stop_at, (u32)s->stop_op, nm ? nm : "UNKNOWN",
                      s->err == NV50_ERR_UNSUPP ? "unported" : s->err == NV50_ERR_HW ? "budget" : "invalid");
        }
        ci_printf(o, "census %04x", s->at);
        for (k = 0; k < 256u; k++)
            if (s->count[k]) ci_printf(o, " %02x:%u", k, (u32)s->count[k]);
        ci_puts(o, "\n");
    }
    if (x->scr_full) ci_printf(o, "cut: more than %u scripts\n", BI_SCRIPTS);
    for (k = 0; k < 256u; k++)
        if (x->count[k]) {
            const char *nm = nv50_bios_opcode_name((u8)k);
            (*distinct)++;
            ci_printf(o, "opcode %02x %s %u %s\n", k, nm ? nm : "UNKNOWN", x->count[k],
                      nv50_bios_opcode_ported((u8)k) ? "ported" : nm ? "unported" : "unknown");
        }
    for (i = 0; i < x->nunp; i++) {
        const char *nm = nv50_bios_opcode_name(x->unp[i].op);
        ci_printf(o, "unported %04x %04x %02x %s\n", x->unp[i].script, x->unp[i].at, (u32)x->unp[i].op, nm ? nm : "UNKNOWN");
    }
    if (x->unp_more) ci_printf(o, "unported-more %u\n", x->unp_more);
    for (i = 0; i < x->ncond; i++) {
        const struct bi_cond *c = &x->cond[i];
        ci_printf(o, "%s", cond_kind(c->kind));
        switch (c->kind) {
        case BC_COND:
        case BC_CTIME:
            ci_printf(o, " %02x R[%06x] & %08x == %08x", c->index, c->a, c->b, c->c);
            if (c->kind == BC_CTIME) ci_printf(o, " retry %u", c->d);
            if (!c->e) ci_puts(o, " no-table");
            break;
        case BC_IOCOND:
            ci_printf(o, " %02x %04x[%02x] & %02x == %02x", c->index, c->a, c->b, c->c, c->d);
            if (!c->e) ci_puts(o, " no-table");
            break;
        case BC_IOFLAG:
            ci_printf(o, " %02x %04x[%02x] & %02x >> %u value %02x", c->index, c->a, c->b, c->c, c->d, c->e);
            break;
        case BC_RAMCFG:
            ci_printf(o, " R[101000] bits 5:2 groups %u", c->a);
            break;
        case BC_IOSTRAP:
            ci_printf(o, " %04x[%02x] & %02x >> %u", c->a, c->b, c->c, c->d);
            break;
        default:
            ci_printf(o, " %02x R[%06x] shifted %02x masked %02x", c->index, c->a, c->b, c->c);
            break;
        }
        ci_printf(o, " uses %u first %04x\n", c->uses, c->script);
    }
    for (i = 0; i < x->ni2c; i++)
        ci_printf(o, "i2c %04x %04x port %02x addr %02x count %u\n", x->i2c[i].script, x->i2c[i].at, (u32)x->i2c[i].index,
                  (u32)x->i2c[i].addr >> 1, (u32)x->i2c[i].count);
}

static void sec_writes(struct bi *x, struct ci_buf *o)
{
    u32 i;
    ci_puts(o, "[writes]\n");
    for (i = 0; i < x->nwr; i++) {
        const struct bi_write *w = &x->wr[i];
        const char *nm = nv50_bios_opcode_name(w->op);
        ci_printf(o, "write %04x %04x %s %06x %08x %s%s%s\n", w->script, w->at, nm ? nm : "?", w->reg, w->mask, w->val,
                  w->cond[0] ? " if " : "", w->cond);
    }
    if (x->wr_more) ci_printf(o, "writes-more %u\n", x->wr_more);
}

/* the first write's script and offset to `reg` with any of `bits` set in
 * both its mask and its value, 0 for none */
static const struct bi_write *wr_find(const struct bi *x, u32 reg, u32 bits)
{
    u32 i;
    for (i = 0; i < x->nwr; i++) {
        const struct bi_write *w = &x->wr[i];
        u32 v = 0, k;
        nv_bool num = NV_TRUE;
        if (w->reg != reg || !(w->mask & bits)) continue;
        for (k = 0; k < 8u; k++) {
            char ch = w->val[k];
            if (ch >= '0' && ch <= '9') v = v << 4 | (u32)(ch - '0');
            else if (ch >= 'a' && ch <= 'f') v = v << 4 | (u32)(ch - 'a' + 10);
            else { num = NV_FALSE; break; }
        }
        if (!num || w->val[8] || (v & bits)) return w;
    }
    return NULL;
}

static u8 img_rd8(void *ctx, u32 off)
{
    const struct nv50_bios *b = (const struct nv50_bios *)ctx;
    return off < b->size ? b->data[off] : 0;
}

/* returns 1 when the thermal input is a case the driver does not know */
static int sec_patterns(struct bi *x, nv_bool analysed, struct ci_buf *o, struct ci_buf *rep)
{
    struct nv50_rom rom;
    struct nv50_therm t;
    struct nv50_bios_extdev d;
    struct nv50_dcb_gpio g;
    const struct bi_write *en = NULL, *neg = NULL, *div = NULL;
    u8 ver, len;
    u32 line = 0, l0 = 0, l1 = 0, i;
    int ev, fr, odd = 0;
    ci_puts(o, "[patterns]\n");
    rom.rd8 = img_rd8;
    rom.ctx = (void *)x->b;
    rom.size = x->b->size;
    ev = nv50_therm_event_parse(&rom, &line, &l0, &l1);
    if (analysed) {
        en = wr_find(x, 0x020004u, 0x2u);           /* PTHERM CTRL_1 ENABLE_INPUT_1 */
        neg = wr_find(x, 0x00e1f4u, 0x10u);         /* PTHERM_INPUT NEG_1 */
        div = wr_find(x, 0x020074u, 0x000f0000u);   /* FSRM_CFG_5 INPUT_1_DIV */
    }
    if (ev) ci_printf(o, "therm_event line %u log %u/%u\n", line, l0, l1);
    else ci_puts(o, "therm_event none\n");
    if (analysed) {
        if (en) ci_printf(o, "input1 enabled-by %04x %04x\n", en->script, en->at);
        else ci_puts(o, "input1 not-enabled\n");
        if (div) ci_printf(o, "input1_div set-by %04x %04x %s\n", div->script, div->at, div->val);
        else ci_puts(o, "input1_div not-set\n");
        if (neg) ci_printf(o, "neg1 set-by %04x %04x\n", neg->script, neg->at);
        else ci_puts(o, "neg1 not-set\n");
    }
    /* core/therm.c therm_event_set_polarity: an active-low THERM_EVENT_DETECT
     * input (log 3/2) on GPIO 9, PTHERM's input 1 on G84-G92 */
    if (ev && line == 9u && l0 == 3u && l1 == 2u && x->b->chipset >= 0x84 && x->b->chipset < 0x94) {
        ci_puts(o, "thermal_input known: the 8800 GT's case, core/therm.c sets NEG_1 at init while the divider acts\n");
        ci_puts(rep, "Thermal input: THERM_EVENT_DETECT on GPIO 9, active low: the 8800 GT's case, which the driver handles\n");
    } else if (ev) {
        ci_printf(o, "thermal_input unexpected: THERM_EVENT_DETECT on GPIO %u log %u/%u, core/therm.c leaves PTHERM alone\n",
                  line, l0, l1);
        ci_printf(rep, "Thermal input: THERM_EVENT_DETECT on GPIO %u, log %u/%u: NOT A CASE THE DRIVER KNOWS\n", line, l0, l1);
        odd = 1;
    } else if (en) {
        ci_printf(o, "thermal_input unexpected: the scripts enable PTHERM's input 1 (%04x) without a THERM_EVENT_DETECT entry\n",
                  en->at);
        ci_puts(rep, "Thermal input: the scripts enable PTHERM's input 1 without a THERM_EVENT_DETECT entry: "
                     "NOT A CASE THE DRIVER KNOWS\n");
        odd = 1;
    } else {
        ci_puts(o, "thermal_input none\n");
    }
    fr = x->runtime ? 0 : nv50_therm_parse(&rom, &t);
    if (x->runtime)
        ci_puts(o, "fan " CI_NOT_JUDGED "\n");
    else if (fr == NV50_OK && t.trip_mode) {
        /* the points as the driver runs them: temperature/duty/hysteresis */
        ci_printf(o, "fan pwm-trip line %u duty %u-%u points", t.line, (u32)t.min_duty, (u32)t.max_duty);
        for (i = 0; i < t.ntrip; i++)
            ci_printf(o, " %u/%u/%u", (u32)t.trip[i].temp, (u32)t.trip[i].duty, (u32)t.trip[i].hyst);
        ci_puts(o, t.trip_fixed ? " normalised\n" : "\n");
    } else if (fr == NV50_OK)
        ci_printf(o, "fan pwm-linear line %u duty %u-%u temp %u-%u\n", t.line, (u32)t.min_duty, (u32)t.max_duty, (u32)t.t_lo,
                  (u32)t.t_hi);
    else if (nv50_dcb_gpio_match(x->b, NV50_DCB_GPIO_FAN, 0xff, &ver, &len, &g))
        ci_printf(o, "fan gpio-other line %u %s: the driver leaves it at its POST duty%s%s\n", (u32)g.line,
                  g.param ? "pwm" : "toggle", t.trip_refused ? ", trip points refused: " : "",
                  t.trip_refused ? t.trip_refused : "");
    else
        ci_puts(o, "fan none\n");
    if (!nv50_bios_extdev_find(x->b, NV50_EXTDEV_ADT7473, &d)) {
        /* nv50tool fanctl: the SUB_DIRECT target that starts with a
         * ZM_I2C_BYTE to the chip's address */
        const struct bi_i2c *s = NULL;
        for (i = 0; i < x->ni2c; i++)
            if (x->i2c[i].addr == d.addr && x->i2c[i].at == x->i2c[i].script) { s = &x->i2c[i]; break; }
        ci_printf(o, "i2c_chip ADT7473 %02x", (u32)d.addr >> 1);
        if (s) ci_printf(o, " script %04x count %u\n", s->script, (u32)s->count);
        else ci_puts(o, analysed ? " script none\n" : " script not-analysed\n");
    } else {
        ci_puts(o, "i2c_chip none\n");
    }
    return odd;
}

/* ---------------------------------------------------------------- BIOS.TXT */

int ci_bios_txt(const struct ci_bios_src *src, struct ci_buf *o, struct ci_buf *rep, struct ci_bios_sum *sum)
{
    struct nv50_bios b;
    struct nv50_bit_entry I;
    struct bi *x;
    const u8 *img = NULL;
    u32 img_len = 0, i, distinct = 0, stopped = 0, ops = 0;
    const char *source = "none", *why = NULL;
    nv_bool runtime = NV_FALSE;
    int same = -1, odd;
    char hex[65];
    struct ci_buf therm;            /* REPORT.TXT's line on the thermal input, after the scripts' */

    memset(sum, 0, sizeof *sum);
    sum->source = "none";
    ci_printf(o, "# NV50INFO BIOS format %u\n", CI_FORMAT);
    ci_printf(o, "# tool %s, %s %s\n", src->tool ? src->tool : "?", W98NV50_NAME_STR, W98NV50_VERSION_STR);
    if (src->prom && src->prom_len > 4u) {
        img = src->prom; img_len = src->prom_len; source = src->prom_name ? src->prom_name : "PROM";
    } else if (src->c0 && src->c0_len) {
        img = src->c0; img_len = src->c0_len; source = "C0000h"; runtime = NV_TRUE;
    }
    /* the images read, analysed or not */
    ci_puts(o, "[read]\n");
    if (src->prom && src->prom_len > 4u) {
        ci_sha256_hex(src->prom, src->prom_len, hex);
        ci_printf(o, "prom %u %s\n", src->prom_len, hex);
    } else {
        ci_printf(o, "prom none %s\n", src->prom_why ? src->prom_why : "not read");
    }
    if (src->c0 && src->c0_len) {
        ci_sha256_hex(src->c0, src->c0_len, hex);
        ci_printf(o, "c0000 %u %s\n", src->c0_len, hex);
    } else {
        ci_printf(o, "c0000 none %s\n", src->c0_why ? src->c0_why : "not read");
    }
    if (src->prom && src->prom_len > 4u && src->c0 && src->c0_len) {
        u32 n = src->prom_len < src->c0_len ? src->prom_len : src->c0_len, diff = 0, first = 0;
        for (i = 0; i < n; i++) if (src->prom[i] != src->c0[i]) { if (!diff) first = i; diff++; }
        ci_printf(o, "differ %u of %u first %05x\n", diff, n, first);
    }
    if (!img) why = "no image was read";
    else if (nv50_bios_parse(&b, img, img_len, src->chipset) != NV50_OK) why = "the image does not parse (no 55 aa or no BIT table)";
    if (why) {
        ci_printf(o, "[image]\nsource none %s\n[summary]\nimage none\nend\n", why);
        ci_printf(rep, "BIOS.TXT: no image analysed: %s\n", why);
        return o->oom || rep->oom ? -1 : 0;
    }
    b.crystal = 0;                  /* BIOS.TXT: the image's own facts, not the strap's */
    b.pci_id = src->pci_id;         /* the board: a DCB fixup by subsystem shows in [tables] */
    b.subsys = src->subsys;
    sum->decoded = NV_TRUE;
    sum->source = runtime ? "C0000h" : source;
    x = (struct bi *)calloc(1, sizeof *x);
    if (x) x->scr = (struct bi_script *)calloc(BI_SCRIPTS, sizeof x->scr[0]);
    if (!x || !x->scr) {
        if (x) free(x);
        return -1;
    }
    x->b = &b;
    x->runtime = runtime;
    if (nv50_bit_entry(&b, 'I', &I)) {
        x->init_tab = I.offset;
        x->init_len = I.length;
        if (I.length >= 0x06u) x->macro_tab = nv50_bios_rd16(&b, I.offset + 0x04u);
        if (I.length >= 0x08u) x->cond_tab = nv50_bios_rd16(&b, I.offset + 0x06u);
        if (I.length >= 0x0au) x->iocond_tab = nv50_bios_rd16(&b, I.offset + 0x08u);
        if (I.length >= 0x0cu) x->ioflag_tab = nv50_bios_rd16(&b, I.offset + 0x0au);
        if (I.length >= 0x12u) x->xlat_tab = nv50_bios_rd16(&b, I.offset + 0x10u);
    }

    sec_image(x, src, runtime ? "C0000h" : source, o);
    sec_bit(x, o);
    ci_puts(o, "[tables]\n");
    ci_vbios_tables(&b, o, runtime);
    blocks(x);
    same = selfcheck(x, src->chipset);
    sec_hex(x, same, o);
    sum->hex_same = same > 0;

    ci_puts(o, "[scripts]\n");
    if (runtime) {
        ci_puts(o, "analysed no runtime copy: the init scripts of the copy at C0000h are not the image's\n");
    } else {
        ci_puts(o, "analysed yes\n");
        if (x->init_tab)
            ci_printf(o, "init %04x length %u scripts %04x conditions %04x io %04x ioflag %04x macros %04x xlat %04x unknown %04x\n",
                      x->init_tab, x->init_len, nv50_bios_rd16(&b, x->init_tab), x->cond_tab, x->iocond_tab, x->ioflag_tab,
                      x->macro_tab, x->xlat_tab, nv50_bios_unknown_script(&b));
        else
            ci_puts(o, "init none\n");
        scripts(x);
        sec_scripts(x, o, &distinct, &stopped, &ops);
    }
    sec_writes(x, o);
    ci_buf_init(&therm);
    odd = sec_patterns(x, !runtime, o, &therm);

    ci_puts(o, "[summary]\n");
    ci_printf(o, "image %s %u\n", runtime ? "C0000h" : source, b.size);
    if (runtime) {
        ci_puts(o, "scripts not-analysed\n");
    } else {
        ci_printf(o, "scripts %u ops %u distinct %u unported %u stopped %u\n", x->nscr, ops, distinct,
                  x->nunp + x->unp_more, stopped);
    }
    ci_printf(o, "selfcheck %s\n", same > 0 ? "same" : same < 0 ? "not-run" : "differ");
    ci_printf(o, "thermal %s\n", odd ? "unexpected" : "ok");
    ci_puts(o, "end\n");

    /* REPORT.TXT's lines */
    ci_sha256_hex(b.data, b.size, hex);
    ci_printf(rep, "Analysed: %s, %u bytes, SHA-256 %s (BIOS.TXT)\n", runtime ? "the copy at C0000h" : source, b.size, hex);
    if (nv50_bit_entry(&b, 'S', &I)) {
        u32 k, n = 0;
        ci_puts(rep, "Strings:");
        for (k = 0; k < 7u && (k + 1u) * 3u <= I.length; k++) {
            u32 p = nv50_bios_rd16(&b, I.offset + k * 3u);
            if (!p || k == 2u) continue;        /* the copyright line says nothing about the board */
            ci_puts(rep, n++ ? " | " : " ");
            put_string(rep, &b, p, nv50_bios_rd08(&b, I.offset + k * 3u + 2u));
        }
        ci_puts(rep, "\n");
    }
    if (runtime) {
        ci_puts(rep, "Init scripts: not analysed: the copy at C0000h is the runtime image, its scripts are not the image's\n");
    } else {
        ci_printf(rep, "Init scripts (the driver's interpreter, a dry run): %u scripts, %u opcodes, %u distinct, ", x->nscr, ops,
                  distinct);
        if (!x->nunp) ci_puts(rep, "all ported, ");
        else ci_printf(rep, "%u NOT PORTED, ", x->nunp + x->unp_more);
        if (!stopped) ci_puts(rep, "every walk ends at its DONE\n");
        else ci_printf(rep, "%u WALKS STOP\n", stopped);
        for (i = 0; i < x->nunp; i++) {
            const char *nm = nv50_bios_opcode_name(x->unp[i].op);
            ci_printf(rep, "  opcode %02x %s at %04x (script %04x) is not ported\n", (u32)x->unp[i].op, nm ? nm : "UNKNOWN",
                      x->unp[i].at, x->unp[i].script);
        }
        ci_printf(rep, "Conditions and straps the scripts branch on: %u (BIOS.TXT)\n", x->ncond);
        for (i = 0; i < x->nwr; i++) {
            const struct bi_write *w = &x->wr[i];
            ci_printf(rep, "Script %04x at %04x writes 0x%06x (bits %08x): %s%s%s\n", w->script, w->at, w->reg, w->mask, w->val,
                      w->cond[0] ? " if " : "", w->cond);
        }
    }
    if (therm.len) ci_put(rep, therm.p, therm.len);
    if (therm.oom) rep->oom = 1;
    ci_buf_free(&therm);
    ci_printf(rep, "Tables from BIOS.TXT's hex alone: %s\n", same > 0 ? "decode the same" : same < 0 ? "not checked" :
              "DECODE DIFFERENTLY");
    sum->analysed = !runtime;
    sum->scripts = x->nscr;
    sum->ops = ops;
    sum->distinct = distinct;
    sum->unported = x->nunp + x->unp_more;
    sum->stopped = stopped;
    free(x->scr);
    free(x);
    return o->oom || rep->oom ? -1 : 0;
}

/* ---------------------------------------------------------------- the tables ci_vbios_tables adds */

void ci_vbios_more(const struct nv50_bios *b, struct ci_buf *r, nv_bool runtime)
{
    struct nv50_bit_entry e;
    u8 ver, hdr, cnt, len, snr, ssz, sub;
    u32 t, i;
    /* performance levels (bios/perf.c), not on the runtime copy, which reuses the table */
    if (runtime) {
        ci_puts(r, "Performance table: " CI_NOT_JUDGED "\n");
    } else if ((t = nv50_bios_perf_table(b, &ver, &hdr, &cnt, &len, &snr, &ssz)) != 0) {
        ci_printf(r, "Performance table at %04x, version %02x, %u entries of %u bytes:\n", t, (u32)ver, (u32)cnt, (u32)len);
        for (i = 0; i < cnt; i++) {
            struct nv50_bios_perf p;
            if (!nv50_bios_perf_parse(b, (int)i, &ver, &p)) { ci_printf(r, "  %u: version %02x not parsed\n", i, (u32)ver); break; }
            if (p.pstate == 0xff) { ci_printf(r, "  %u: unused\n", i); continue; }
            ci_printf(r, "  %u: pstate %02x  core %u  shader %u  memory %u  vdec %u  disp %u MHz  fan %u %%  voltage id %02x\n",
                      i, (u32)p.pstate, p.core / 1000u, p.shader / 1000u, p.memory / 1000u, p.vdec / 1000u, p.disp / 1000u,
                      (u32)p.fanspeed, (u32)p.voltage);
        }
    } else {
        ci_puts(r, "Performance table: none the core reads\n");
    }
    /* PLL limits (bios/pll.c), every register the table names */
    if (nv50_bit_entry(b, 'C', &e)) {
        u32 p = e.version == 1 && e.length >= 10u ? nv50_bios_rd16(b, e.offset + 8u) :
                e.version == 2 && e.length >= 4u ? nv50_bios_rd32(b, e.offset) : 0;
        if (p) {
            u32 v = nv50_bios_rd08(b, p), h = nv50_bios_rd08(b, p + 1), l = nv50_bios_rd08(b, p + 2), c = nv50_bios_rd08(b, p + 3);
            ci_printf(r, "PLL limits at %04x, version %02x, %u entries of %u bytes:\n", p, v, c, l);
            for (i = 0; i < c && i < 32u; i++) {
                u32 at = p + h + i * l, reg = v >= 0x30 ? nv50_bios_rd32(b, at + 3u) : nv50_bios_rd32(b, at);
                struct nv50_pll_limits pl;
                if (!reg) continue;
                if (v >= 0x50 || nv50_bios_pll_parse(b, reg, &pl) != NV50_OK) {
                    ci_printf(r, "  %06x: not parsed\n", reg);
                    continue;
                }
                ci_printf(r, "  %06x type %02x: VCO1 %u-%u kHz, input %u-%u, N %u-%u, M %u-%u", reg, pl.type, pl.vco1.min_freq,
                          pl.vco1.max_freq, pl.vco1.min_inputfreq, pl.vco1.max_inputfreq, (u32)pl.vco1.min_n,
                          (u32)pl.vco1.max_n, (u32)pl.vco1.min_m, (u32)pl.vco1.max_m);
                if (pl.vco2.max_freq)
                    ci_printf(r, "; VCO2 %u-%u kHz, input %u-%u, N %u-%u, M %u-%u", pl.vco2.min_freq, pl.vco2.max_freq,
                              pl.vco2.min_inputfreq, pl.vco2.max_inputfreq, (u32)pl.vco2.min_n, (u32)pl.vco2.max_n,
                              (u32)pl.vco2.min_m, (u32)pl.vco2.max_m);
                ci_printf(r, "; P %u-%u\n", (u32)pl.min_p, (u32)pl.max_p);
            }
        } else {
            ci_puts(r, "PLL limits: none\n");
        }
    }
    /* the display script table (bios/disp.c): what the supervisor runs */
    if ((t = nv50_bios_disp_table(b, &ver, &hdr, &cnt, &len, &sub)) != 0) {
        ci_printf(r, "Display scripts at %04x, version %02x, %u outputs:\n", t, (u32)ver, (u32)cnt);
        for (i = 0; i < cnt; i++) {
            struct nv50_bios_outp o;
            u8 ov, oh, oc, ol;
            u32 d = nv50_bios_outp_parse(b, (u8)i, &ov, &oh, &oc, &ol, &o), j;
            if (!d && len >= 2u && !nv50_bios_rd16(b, t + hdr + i * len)) { ci_printf(r, "  %u: unused\n", i); continue; }
            if (!d) { ci_printf(r, "  %u: not parsed\n", i); continue; }
            ci_printf(r, "  %u: type %04x mask %08x scripts %04x %04x %04x, %u configurations:", i, (u32)o.type, o.mask,
                      (u32)o.script[0], (u32)o.script[1], (u32)o.script[2], (u32)oc);
            for (j = 0; j < oc && j < 16u; j++) {
                struct nv50_bios_ocfg c;
                if (!nv50_bios_ocfg_parse(b, d, (u8)j, &ov, &oh, &oc, &ol, &c)) continue;
                ci_printf(r, " %02x/%02x %04x %04x", (u32)c.proto, (u32)c.flags, (u32)c.clkcmp[0], (u32)c.clkcmp[1]);
            }
            ci_puts(r, "\n");
        }
    } else {
        ci_puts(r, "Display scripts: no table the core reads\n");
    }
    /* RAM configurations (bios/ramcfg.c) */
    if (nv50_bit_entry(b, 'M', &e)) {
        u32 x = e.version == 1 && e.length >= 5u ? nv50_bios_rd16(b, e.offset + 3u) :
                e.version == 2 && e.length >= 3u ? nv50_bios_rd16(b, e.offset + 1u) : 0;
        ci_printf(r, "RAM configurations (BIT 'M' version %u): %u groups", (u32)e.version, (u32)nv50_bios_ramcfg_count(b));
        if (x) {
            ci_puts(r, ", strap 0x101000 bits 5:2 to group:");
            for (i = 0; i < 16u; i++) ci_printf(r, " %u", (u32)nv50_bios_rd08(b, x + i));
        }
        ci_puts(r, "\n");
    }
}
