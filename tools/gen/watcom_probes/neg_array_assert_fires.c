/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- ...and it does fire */
typedef char check_long[(sizeof(long) == 8) ? 1 : -1];
