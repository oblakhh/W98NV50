/* test_ir.c - IR module growth and basic emission. Real compiler tests arrive with phase 4. */
#include "ir/ir.h"
#include <stdio.h>

int main(void)
{
    struct sh_ir_module m;
    u32 i;
    if (ir_module_init(&m, 0)) return 1;
    for (i = 0; i < 300; i++) {
        struct ir_inst *in = ir_emit(&m, IR_OP_MOV);
        if (!in) return 1;
        in->dst.file = IR_FILE_TEMP;
        in->dst.index = (s16)i;
    }
    if (m.ninst != 300 || m.insts[299].dst.index != 299 || m.insts[0].op != IR_OP_MOV) return 1;
    ir_module_fini(&m);
    printf("ok\n");
    return 0;
}
