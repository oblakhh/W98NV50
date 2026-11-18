/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=fail -- declarations after statements need -zastd=c99; the vmdisp9x 16-bit flags do not pass it */
int f(int a) { a++; int b = a * 2; return b; }
