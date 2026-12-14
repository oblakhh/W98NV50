/* SPDX-License-Identifier: MIT */
/*
 * link.c - I/O layout of NV50 programs, the per-program 3D class state
 * (struct sh_nv50_info), vertex/fragment linkage and the constant upload
 * contract. Modelled on Mesa:
 *
 *   ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_program.c
 *     nv50_vertprog_assign_slots, nv50_fragprog_assign_slots,
 *     nv50_program_translate (FP_CONTROL flags, max_gpr)
 *   ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_shader_state.c
 *     nv50_vec4_map, nv50_fp_linkage_validate
 *
 * Method and field names: nv50_3d.xml.h (rnndb) in the same Mesa tree.
 * Verified on the GTS 250 by `make hw-test` (shader/tests/gpu, phase 4
 * gate, 2026-11-03). design.md in this directory states the resulting
 * contract for the HAL.
 */
#include "backend/nv50/nv50.h"
#include <stdlib.h>
#include <string.h>

/* nv50_3d.xml.h */
#define FP_INTERPOLANT_CTRL_COUNT__SHIFT          0
#define FP_INTERPOLANT_CTRL_OFFSET__SHIFT         8
#define FP_INTERPOLANT_CTRL_COUNT_NONFLAT__SHIFT  16
#define FP_INTERPOLANT_CTRL_UMASK_W               0x08000000u
#define FP_CONTROL_MULTIPLE_RESULTS               0x00000001u
#define FP_CONTROL_EXPORTS_Z                      0x00000100u
#define FP_CONTROL_USES_KIL                       0x00100000u
#define SEMANTIC_COLOR_FFC0_ID__SHIFT             0
#define SEMANTIC_COLOR_COLR_NR__SHIFT             16

static u32 bitcount4(u32 v)
{
    return (v & 1) + ((v >> 1) & 1) + ((v >> 2) & 1) + ((v >> 3) & 1);
}

static void varying_init(struct sh_nv50_varying *v, const struct ir_io *io, u32 ir_slot)
{
    memset(v, 0, sizeof *v);
    v->sem = io->usage;
    v->sem_index = io->usage_index;
    v->ir_slot = (u8)ir_slot;
    v->hw = SH_NV50_SLOT_NONE;
    memset(v->slot, SH_NV50_SLOT_NONE, sizeof v->slot);
}

static int assign_vp(const struct sh_ir_module *m, struct sh_nv50_info *info,
                     struct nv50_io_layout *lay, struct sh_diag *diag)
{
    u32 k, c, n = 0;
    s32 pos;

    /* inputs: attribute k = IR input slot k, enabled components packed in
     * a[] in attribute order (nv50_vertprog_assign_slots: attrs[(4 * i) / 32]
     * |= mask << ((4 * i) % 32); slot[c] = n++; address = slot * 4). */
    if (m->ninput > 16)
        return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: %u vertex inputs, the hardware has 16 attributes", (unsigned)m->ninput);
    for (k = 0; k < m->ninput; k++) {
        struct sh_nv50_varying *v = &info->in[k];
        u32 mask = m->inputs[k].mask & 15u;
        varying_init(v, &m->inputs[k], k);
        v->hw = (u8)k;
        v->mask = (u8)mask;
        info->vp_attr_en[(4 * k) / 32] |= mask << ((4 * k) % 32);
        for (c = 0; c < 4; c++) {
            if (!(mask & (1u << c))) continue;
            v->slot[c] = (u8)n;
            lay->in_addr[k][c] = (u16)(n * 4);
            n++;
        }
    }
    info->ninput = m->ninput;
    /* "Corner case: VP has no inputs ... HW will shout at us and won't draw
     * anything if we don't enable any input" (nv50_vertprog_assign_slots) */
    if (!info->vp_attr_en[0] && !info->vp_attr_en[1]) info->vp_attr_en[0] = 0xf;

    /* outputs: o[] words packed per written component; POSITION first and
     * complete (nv50_fp_linkage_validate maps all four HPOS components
     * from vp->out[0]). */
    n = 0;
    info->noutput = 0;
    pos = ir_find_output(m, IR_SEM_POSITION, 0);
    if (pos >= 0) {
        struct sh_nv50_varying *v = &info->out[info->noutput++];
        varying_init(v, &m->outputs[pos], (u32)pos);
        v->mask = 15;
        v->hw = 0;
        for (c = 0; c < 4; c++) { v->slot[c] = (u8)c; lay->out_addr[pos][c] = (u16)(c * 4); }
        n = 4;
    }
    info->vp_psize_slot = SH_NV50_SLOT_NONE;
    info->vp_clip_mask = 0;
    for (k = 0; k < m->noutput; k++) {
        struct sh_nv50_varying *v;
        u32 mask = m->outputs[k].mask & 15u;
        if ((s32)k == pos) continue;
        if (m->outputs[k].flags & IR_IOF_SCALAR) mask &= 1u;
        v = &info->out[info->noutput++];
        varying_init(v, &m->outputs[k], k);
        v->mask = (u8)mask;
        for (c = 0; c < 4; c++) {
            if (!(mask & (1u << c))) continue;
            if (v->hw == SH_NV50_SLOT_NONE) v->hw = (u8)n;
            v->slot[c] = (u8)n;
            lay->out_addr[k][c] = (u16)(n * 4);
            n++;
        }
        if (m->outputs[k].usage == IR_SEM_PSIZE && m->outputs[k].usage_index == 0 && (mask & 1))
            info->vp_psize_slot = v->slot[0];
        if (m->outputs[k].usage == IR_SEM_CLIPDIST && m->outputs[k].usage_index < 8 && (mask & 1)) {
            info->vp_clip_mask |= 1u << m->outputs[k].usage_index;
            info->vp_clip_slot[m->outputs[k].usage_index] = v->slot[0];
        }
    }
    if (n > 64)
        return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: %u vertex output components (max 64)", (unsigned)n);
    info->vp_result_count = n ? n : 1;     /* "if (!prog->max_out) prog->max_out = 1" */
    return SH_OK;
}

static int assign_fp(const struct sh_ir_module *m, struct sh_nv50_info *info,
                     struct nv50_io_layout *lay, struct sh_diag *diag)
{
    u32 k, c, pass, nintp = 0, nflat = 0, nres = 0, ncolor = 0, umask;
    u32 order = 0;
    s32 pos;

    for (k = 0; k < m->ninput; k++) {
        u32 u = m->inputs[k].usage;
        if (u == IR_SEM_VPOS || u == IR_SEM_VFACE || (u == IR_SEM_POSITION && m->inputs[k].usage_index != 0))
            return sh_diag_set(diag, SH_ERR_UNSUPPORTED, ~0u, "nv50: fragment input %s not translated yet", ir_semantic_name(u));
    }
    /* Position (nv50_fragprog_assign_slots): the components the program
     * reads (IR_SEM_POSITION input: window x y z, 1 / w) come first, in
     * x y z w order, one interpolant each, FP_INTERPOLANT_CTRL.UMASK says
     * which; w is always there for perspective interpolation: "if
     * (!(prog->fp.interp & (8 << 24))) { ++nintp; prog->fp.interp |= 8 <<
     * 24; }" (TargetNV50::parseDriverInfo: sysvalLocation[SV_POSITION] =
     * 0, wposMask; the lowering reads them with linear interp). */
    pos = ir_find_input(m, IR_SEM_POSITION, 0);
    umask = (pos >= 0 ? (m->inputs[pos].mask & 15u) : 0u) | 8u;
    info->fp_interp = umask << 24;
    if (pos >= 0) {
        struct sh_nv50_varying *v = &info->in[order++];
        varying_init(v, &m->inputs[pos], (u32)pos);
        v->mask = (u8)umask;
        v->linear = 1;
        v->hw = 0;
        for (c = 0; c < 4; c++) {
            if (!(umask & (1u << c))) continue;
            v->slot[c] = (u8)nintp;
            lay->in_addr[pos][c] = (u16)(nintp * 4);
            if (c == 3) lay->posw_addr = (u16)(nintp * 4);
            nintp++;
        }
    } else {
        lay->posw_addr = 0;
        nintp = 1;
    }

    /* The colour inputs (COLOR0, then COLOR1) first, right after the
     * position: SEMANTIC_COLOR names them by their interpolant (FFC0_ID,
     * the first after HPOS and the clip distances, COLR_NR components), and
     * SHADE_MODEL FLAT flattens those interpolants, whatever the program
     * calls them. Mesa has them there by its varying order (COL0, COL1
     * before TEX0; "put front/back colors right after HPOS"); a program
     * that read a texture coordinate before its colour had the
     * coordinate at FFC0_ID, and D3DSHADE_FLAT flattened the texture
     * coordinates instead of the colours (Sega Bass Fishing's menu and
     * sky, docs/history/hardware-2026-12-13.md 2026-11-13). Then the other non-flat inputs, then
     * the flat ones last ("nv50 wants flat FP inputs last"), of them the
     * colours first and in their order: a two-sided linkage names them as
     * one run (sh_nv50_link). */
    for (pass = 0; pass < 6; pass++) {
        for (k = 0; k < m->ninput; k++) {
            struct sh_nv50_varying *v;
            u32 flat = (m->inputs[k].flags & IR_IOF_FLAT) ? 1u : 0u;
            u32 mask = m->inputs[k].mask & 15u;
            u32 anycol = m->inputs[k].usage == IR_SEM_COLOR && m->inputs[k].usage_index < 2;
            u32 colour = !flat && anycol;
            u32 want = anycol ? m->inputs[k].usage_index + 3u * flat : 2u + 3u * flat;
            if ((s32)k == pos) continue;
            if (want != pass) continue;
            v = &info->in[order++];
            varying_init(v, &m->inputs[k], k);
            v->mask = (u8)mask;
            v->flat = (u8)flat;
            v->hw = (u8)nintp;
            for (c = 0; c < 4; c++) {
                if (!(mask & (1u << c))) continue;
                v->slot[c] = (u8)nintp;
                lay->in_addr[k][c] = (u16)(nintp * 4);
                nintp++;
                if (flat) nflat++;
            }
            if (nintp > 64)
                return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: too many interpolants");
            /* SEMANTIC_COLOR COLR_NR counts the components of the colour
             * inputs (nv50_fragprog_assign_slots: prog->fp.colors +=
             * bitcount4(prog->in[prog->vp.bfc[i]].mask) << 16); a flat
             * colour input (IR_IOF_FLAT: the front ends' flat shading) is
             * not among them: it lies with the flat inputs at the end, and
             * the interpolants at FFC0_ID are then other inputs, which
             * SHADE_MODEL FLAT must not hold */
            if (colour) ncolor += bitcount4(mask);
        }
    }
    info->ninput = order;
    nintp -= bitcount4(umask);                    /* "subtract position inputs" */
    info->fp_interp |= (nintp - nflat) << FP_INTERPOLANT_CTRL_COUNT_NONFLAT__SHIFT;
    info->fp_interp |= nintp << FP_INTERPOLANT_CTRL_COUNT__SHIFT;
    info->fp_semantic_color = (4u << SEMANTIC_COLOR_FFC0_ID__SHIFT) + (ncolor << SEMANTIC_COLOR_COLR_NR__SHIFT);

    /* outputs: colour i in result registers 4i..4i+3, depth after the
     * colours (nv50_fragprog_assign_slots: hw = si * 4; fragDepth slot[2]
     * = max_out++) */
    info->noutput = 0;
    info->fp_depth_reg = SH_NV50_SLOT_NONE;
    for (k = 0; k < m->noutput; k++) {
        struct sh_nv50_varying *v;
        if (m->outputs[k].usage != IR_SEM_COLOR) continue;
        if (m->outputs[k].usage_index >= 8)
            return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: colour output %u", (unsigned)m->outputs[k].usage_index);
        v = &info->out[info->noutput++];
        varying_init(v, &m->outputs[k], k);
        v->mask = m->outputs[k].mask & 15u;
        v->hw = (u8)(m->outputs[k].usage_index * 4);
        for (c = 0; c < 4; c++) {
            v->slot[c] = (u8)(v->hw + c);
            lay->out_addr[k][c] = (u16)(v->hw + c);
        }
        if (v->hw + 4u > nres) nres = v->hw + 4u;
    }
    if (info->noutput > 1) info->fp_control |= FP_CONTROL_MULTIPLE_RESULTS;
    if (!nres) nres = 4;                          /* "if (!prog->max_out) prog->max_out = 4" */
    for (k = 0; k < m->noutput; k++) {
        struct sh_nv50_varying *v;
        u32 u = m->outputs[k].usage;
        if (u == IR_SEM_COLOR) continue;
        if (u != IR_SEM_DEPTH)
            return sh_diag_set(diag, SH_ERR_UNSUPPORTED, ~0u, "nv50: fragment output %s", ir_semantic_name(u));
        v = &info->out[info->noutput++];
        varying_init(v, &m->outputs[k], k);
        v->mask = 1;
        v->hw = (u8)nres;
        v->slot[0] = (u8)nres;
        lay->out_addr[k][0] = (u16)nres;
        info->fp_depth_reg = nres;
        nres++;
        /* nv50_program_translate: writesDepth -> FP_CONTROL_EXPORTS_Z,
         * fp.flags[1] = 0x11 (FP_CTRL_UNK196C) */
        info->fp_control |= FP_CONTROL_EXPORTS_Z;
        info->fp_ctrl_196c = 0x11;
    }
    if (m->flags & IR_MODF_KILL) info->fp_control |= FP_CONTROL_USES_KIL;
    info->fp_result_count = nres;
    return SH_OK;
}

int nv50_assign_io(const struct sh_ir_module *m, struct sh_nv50_info *info,
                   struct nv50_io_layout *lay, struct sh_diag *diag)
{
    u32 k, maxdef = 0;
    int r;
    memset(lay, 0xff, sizeof *lay);
    info->version = SH_NV50_INFO_VERSION;
    info->cb_user = SH_NV50_CB_USER;
    info->cb_aux = SH_NV50_CB_AUX;
    info->const_count = m->const_count;
    info->const_rel = (m->flags & IR_MODF_CONST_REL) ? 1u : 0u;
    info->const_clamp = m->const_clamp;
    info->bumpenv_mask = m->bumpenv_mask;
    info->aux_count = m->aux_count;
    info->sampler_mask = m->sampler_mask;
    for (k = 0; k < 16; k++) info->sampler_target[k] = m->sampler_target[k];
    for (k = 0; k < m->nfdef; k++) if (m->fdefs[k].index + 1 > maxdef) maxdef = m->fdefs[k].index + 1;
    /* relative reads: the range the front end declares (FF palette), else
     * D3D's 256; never less than the absolute reads and the defs */
    info->user_cb_vec4 = info->const_rel ? (m->const_rel_range ? m->const_rel_range : 256u) : 0u;
    if (m->const_count > info->user_cb_vec4) info->user_cb_vec4 = m->const_count;
    if (maxdef > info->user_cb_vec4) info->user_cb_vec4 = maxdef;
    if (info->user_cb_vec4 > 4096)
        return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "nv50: constant c%u beyond the 64 KiB c-space", (unsigned)info->user_cb_vec4);
    if (m->nfdef) {
        info->defs = (struct sh_nv50_def *)malloc(m->nfdef * sizeof *info->defs);
        if (!info->defs) return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "nv50: out of memory");
        for (k = 0; k < m->nfdef; k++) {
            info->defs[k].index = m->fdefs[k].index;
            memcpy(info->defs[k].v, m->fdefs[k].v, sizeof info->defs[k].v);
        }
        info->ndef = m->nfdef;
    }
    if (m->stage == SH_STAGE_VERTEX) r = assign_vp(m, info, lay, diag);
    else r = assign_fp(m, info, lay, diag);
    return r;
}

/* ------------------------------------------------------------- linkage */

/* nv50_vec4_map: one FP input against the matching VP output */
static u32 vec4_map(u8 *map, u32 mid, u32 *lin, const struct sh_nv50_varying *in,
                    const struct sh_nv50_varying *out)
{
    u32 c;
    for (c = 0; c < 4; c++) {
        if (!(in->mask & (1u << c))) continue;
        if (mid >= 64) return mid;
        if (in->linear) lin[mid / 32] |= 1u << (mid % 32);
        if (out && (out->mask & (1u << c))) map[mid] = out->slot[c];
        else if (c == 3) map[mid] |= 1;             /* undefined w reads 1 */
        mid++;
    }
    return mid;
}

int sh_nv50_link(const struct sh_program *vp, const struct sh_program *fp,
                 struct sh_nv50_linkage *out, struct sh_diag *diag)
{
    const struct sh_nv50_info *v, *f;
    u8 map[64];
    u32 lin[4], m = 0, i, n, c;
    const struct sh_nv50_varying *hpos = NULL, *bfc[2];
    u32 bfc_id, ffc_id = 0, ncol = 0, two = 0;
    if (!vp || !fp || !out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "sh_nv50_link: NULL argument");
    v = &vp->nv50;
    f = &fp->nv50;
    if (vp->stage != SH_STAGE_VERTEX || fp->stage != SH_STAGE_PIXEL)
        return sh_diag_set(diag, SH_ERR_ARG, ~0u, "sh_nv50_link: needs a vertex and a pixel program");
    memset(out, 0, sizeof *out);
    memset(lin, 0, sizeof lin);
    memset(map, 0x40, sizeof map);                  /* VP: undefined = 0x40 (Mesa map_undef) */
    for (i = 0; i < v->noutput; i++)
        if (v->out[i].sem == IR_SEM_POSITION && v->out[i].sem_index == 0) hpos = &v->out[i];
    for (c = 0; c < 4; c++) {                        /* HPOS: all four components */
        if (hpos) map[m] = hpos->slot[c];
        m++;
    }
    /* clip distances right after HPOS, planes 0 .. the last written one
     * (nv50_fp_linkage_validate: map[m++] = clpd[c]; SEMANTIC_CLIP
     * (clpd_nr << 8) | 4); unwritten planes in between stay undefined
     * and are not enabled */
    out->clip_enable = v->vp_clip_mask & 0xffu;
    n = 0;
    for (c = 0; c < 8; c++) if (out->clip_enable & (1u << c)) n = c + 1;
    for (c = 0; c < n; c++) {
        if (out->clip_enable & (1u << c)) map[m] = v->vp_clip_slot[c];
        m++;
    }
    out->semantic_clip = (n << 8) | 4;
    /* Two-sided colours (nv50_fp_linkage_validate, light_twoside): a vertex
     * program that writes back colours (IR_SEM_BCOLOR) and a pixel program
     * that reads a colour. The back colours come right after the clip
     * distances, before the pixel program's inputs, each with the
     * components the pixel program reads of the front one; SEMANTIC_COLOR
     * names them (BFC0_ID), the front ones among the inputs (FFC0_ID) and
     * their components (COLR_NR), and with VERTEX_TWO_SIDE_ENABLE a
     * back-facing polygon's colour interpolants take the back colours'
     * map entries. A back colour the vertex program does not write reads
     * (0, 0, 0, 1). Without them BFC0_ID = FFC0_ID ("if light_twoside is
     * active, FFC0_ID == BFC0_ID is invalid") */
    bfc[0] = bfc[1] = NULL;
    for (i = 0; i < v->noutput; i++)
        if (v->out[i].sem == IR_SEM_BCOLOR && v->out[i].sem_index < 2) { bfc[v->out[i].sem_index] = &v->out[i]; two = 1; }
    bfc_id = m;
    if (two) {
        two = 0;
        for (c = 0; c < 2; c++)
            for (i = 0; i < f->ninput; i++) {
                if (f->in[i].sem != IR_SEM_COLOR || f->in[i].sem_index != c) continue;
                m = vec4_map(map, m, lin, &f->in[i], bfc[c]);
                two = 1;
            }
    }
    out->two_side = two;
    out->semantic_color = f->fp_semantic_color | (bfc_id << 8);
    out->semantic_color += m - 4;                   /* the colour inputs are the first ones */
    out->fp_interp = f->fp_interp | (m << FP_INTERPOLANT_CTRL_OFFSET__SHIFT);
    for (i = 0; i < f->ninput; i++) {
        const struct sh_nv50_varying *src = NULL;
        if (f->in[i].sem == IR_SEM_POSITION) continue;  /* the fragment position: interpolated from HPOS, not mapped */
        if (f->in[i].sem == IR_SEM_COLOR && f->in[i].sem_index < 2) {
            u32 nc = 0;
            for (c = 0; c < 4; c++) nc += (f->in[i].mask >> c) & 1u;
            if (!ncol) ffc_id = m;
            ncol += nc;
        }
        for (n = 0; n < v->noutput; n++)
            if (v->out[n].sem == f->in[i].sem && v->out[n].sem_index == f->in[i].sem_index) { src = &v->out[n]; break; }
        if (f->in[i].sem == IR_SEM_TEXCOORD) {      /* the sprite coordinate, should sprites be on */
            u32 e = m;
            for (c = 0; c < 4; c++) {
                if (!(f->in[i].mask & (1u << c)) || e >= 64) continue;
                out->point_coord_map[e / 8] |= (c + 1) << ((e % 8) * 4);
                e++;
            }
        }
        m = vec4_map(map, m, lin, &f->in[i], src);
    }
    if (v->vp_psize_slot != SH_NV50_SLOT_NONE && m < 64) {
        out->semantic_ptsz = (m << 4) | 1;
        map[m++] = (u8)v->vp_psize_slot;
    }
    if (m > 64) return sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "sh_nv50_link: result map too large");
    /* two-sided: the front colours where they are, flat ones too (a flat
     * colour input lies with the flat inputs at the end and is not in the
     * pixel program's COLR_NR: assign_fp) */
    if (two) out->semantic_color = ffc_id | (bfc_id << 8) | (ncol << SEMANTIC_COLOR_COLR_NR__SHIFT);
    out->result_map_size = m;
    out->result_map_words = (m + 3) / 4;
    for (i = 0; i < out->result_map_words; i++)
        out->result_map[i] = (u32)map[4 * i] | ((u32)map[4 * i + 1] << 8) |
                             ((u32)map[4 * i + 2] << 16) | ((u32)map[4 * i + 3] << 24);
    memcpy(out->noperspective, lin, sizeof lin);
    return SH_OK;
}

/* ------------------------------------------------------ constant upload */

void sh_nv50_build_user_cb(const struct sh_program *p, const float (*app)[4], u32 napp,
                           float (*cb)[4], u32 ncb)
{
    u32 i, k;
    float cl = p->nv50.const_clamp;
    for (i = 0; i < ncb; i++) {
        for (k = 0; k < 4; k++) cb[i][k] = (app && i < napp) ? app[i][k] : 0.0f;
    }
    for (i = 0; i < p->nv50.ndef; i++) {
        u32 idx = p->nv50.defs[i].index;
        if (idx < ncb) for (k = 0; k < 4; k++) cb[idx][k] = p->nv50.defs[i].v[k];
    }
    if (cl > 0.0f) {
        for (i = 0; i < ncb; i++)
            for (k = 0; k < 4; k++) {
                if (cb[i][k] > cl) cb[i][k] = cl;
                else if (cb[i][k] < -cl) cb[i][k] = -cl;
            }
    }
}

void sh_nv50_build_aux_cb(const struct sh_program *p, const float (*bumpenv)[4],
                          float (*cb)[4], u32 ncb)
{
    u32 i, k;
    (void)p;
    for (i = 0; i < ncb; i++)
        for (k = 0; k < 4; k++) cb[i][k] = (bumpenv && i < IR_MAX_AUX) ? bumpenv[i][k] : 0.0f;
}
