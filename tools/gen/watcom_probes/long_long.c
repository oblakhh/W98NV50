/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- long long and __int64 exist in both; arithmetic needs helpers, see i64_* */
unsigned long long a = 0xffffffffffull;
unsigned __int64 b = 1;
long long g(long long x) { return x + 1; }
