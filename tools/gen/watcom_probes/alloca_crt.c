/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- ext: vxd=__GRO,stackavail -- alloca is a CRT feature, not a builtin */
#include <malloc.h>
int f(int n) { char *p = (char *)alloca(n); p[0] = 1; return p[0]; }
