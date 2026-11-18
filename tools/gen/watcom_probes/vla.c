/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- E1054: no variable-length arrays */
int f(int n) { int a[n]; a[0] = 1; return a[0]; }
