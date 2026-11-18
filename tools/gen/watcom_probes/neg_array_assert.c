/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- the portable compile-time assertion */
typedef char check_long[(sizeof(long) == 4) ? 1 : -1];
