/*
 * interp.c - CPU interpreter for the vec4 IR: the test oracle (DESIGN.md,
 * "Testing hook"; CLAUDE.md phase 4 starts here, before the NV50 backend).
 * Executes IR exactly per D3D semantics: ps1 clamping, modifiers,
 * structured control flow, texture lookups against a software sampler
 * with point and bilinear filtering.
 */
#include "shader.h"
#include "ir/ir.h"

int sh_interp_run(const struct sh_ir_module *m, const float *inputs, const float *consts, float *outputs)
{
    (void)m; (void)inputs; (void)consts; (void)outputs;
    return -1;   /* phase 4 */
}
