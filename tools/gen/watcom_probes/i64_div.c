/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- ext: vxd=__U8D -- 64-bit divide and modulo call __U8D */
unsigned long long f(unsigned long long a, unsigned long long b) { return a / b + a % b; }
