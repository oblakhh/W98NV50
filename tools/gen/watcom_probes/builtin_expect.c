/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- GCC builtins are unknown: only W131 (no prototype), then a link error; fails here through -we */
int f(int a) { return __builtin_expect(a, 1); }
