/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- local aggregates may use designators, casts, sizeof and &static: all constant */
struct reg { unsigned long offset, value; };
struct s { int a; };
static struct s g_s;
int f(void)
{
    struct reg r = { .offset = 4, .value = 0 };
    unsigned long a[2] = { (unsigned long)1, 0 };
    unsigned long b[2] = { sizeof(struct reg), 0 };
    struct s *p[1] = { &g_s };
    return (int)(r.offset + a[0] + b[0]) + p[0]->a;
}
