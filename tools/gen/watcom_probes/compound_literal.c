/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- E1063: compound literals are not implemented */
struct s { int a, b; };
int f(void) { struct s v; v = (struct s){ 1, 2 }; return v.b; }
