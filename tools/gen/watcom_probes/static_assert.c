/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- _Static_assert is not a keyword (parsed as a K&R function) */
_Static_assert(sizeof(int) >= 2, "int");
