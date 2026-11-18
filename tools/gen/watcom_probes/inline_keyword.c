/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- inline, __inline and _inline are all keywords */
static inline int f(int a) { return a + 1; }
static __inline int g(int a) { return a + 2; }
int h(int a) { return f(a) + g(a); }
