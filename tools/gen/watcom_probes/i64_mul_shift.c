/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- ext: vxd=__U8M,__U8LS,__U8RS -- 64-bit multiply and shifts call clib helpers */
unsigned long long m(unsigned long long a, unsigned long long b) { return a * b; }
unsigned long long l(unsigned long long a, int n) { return a << n; }
unsigned long long r(unsigned long long a, int n) { return a >> n; }
