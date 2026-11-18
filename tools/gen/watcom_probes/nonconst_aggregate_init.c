/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- E1054: automatic aggregates take constant initialisers only */
struct s { int a, b; };
int f(int x) { struct s v = { x, x + 1 }; return v.b; }
