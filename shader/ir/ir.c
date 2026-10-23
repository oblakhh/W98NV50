/* ir.c - module construction. Lowering and optimisation live in lower.c / opt.c (phase 4). */
#include "ir/ir.h"
#include <stdlib.h>
#include <string.h>

int ir_module_init(struct sh_ir_module *m, u32 stage)
{
    memset(m, 0, sizeof *m);
    m->stage = stage;
    m->cap = 64;
    m->insts = (struct ir_inst *)calloc(m->cap, sizeof *m->insts);
    return m->insts ? 0 : -1;
}

void ir_module_fini(struct sh_ir_module *m)
{
    free(m->insts);
    memset(m, 0, sizeof *m);
}

struct ir_inst *ir_emit(struct sh_ir_module *m, u16 op)
{
    struct ir_inst *i;
    if (m->ninst == m->cap) {
        u32 ncap = m->cap * 2;
        struct ir_inst *n = (struct ir_inst *)realloc(m->insts, ncap * sizeof *n);
        if (!n) return NULL;
        memset(n + m->cap, 0, (ncap - m->cap) * sizeof *n);
        m->insts = n;
        m->cap = ncap;
    }
    i = &m->insts[m->ninst++];
    i->op = op;
    return i;
}
