/*
 * gr.c - PGRAPH init and class binding.
 *
 * Phase 1. Port of nvkm/engine/gr/nv50.c (nv50_gr_init) and the context
 * program from ctxnv50.c, generated for NV92 into gr_ctxprog.c by
 * tools/gen/extract-ctxprog.sh (it runs nouveau's generator offline).
 * Rule 2 in CLAUDE.md: use the init sequence in order, no tidying.
 * Classes to bind per channel (through RAMHT): NV50_2D 0x502d, NV84_3D
 * 0x8297 (G92 is G84-class 3D; verify the exact class the ctxprog expects:
 * nouveau binds 0x8297 for g84/g86/g92/g94/g96/g98 in gr/nv50.c sclass),
 * NV50_M2MF 0x5039, NV50_COMPUTE 0x50c0 (unused).
 */
#include "nv50core/core.h"

int nv50_gr_init(struct nv50_core *c) { (void)c; return NV50_ERR_UNSUPP; }
int nv50_gr_bind_classes(struct nv50_core *c, struct nv50_chan *ch) { (void)c; (void)ch; return NV50_ERR_UNSUPP; }
