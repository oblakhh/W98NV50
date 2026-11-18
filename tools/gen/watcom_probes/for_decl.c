/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=fail -- for-loop declarations need -zastd=c99 */
int f(int n) { int s = 0; for (int i = 0; i < n; i++) s += i; return s; }
