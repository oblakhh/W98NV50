/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=fail -- restrict needs -zastd=c99 */
void f(int *restrict a, const int *restrict b) { *a = *b; }
