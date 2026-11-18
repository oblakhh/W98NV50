/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- C++ comments are accepted even in the 16-bit C89 mode */
int f(void) { return 1; } // trailing comment
