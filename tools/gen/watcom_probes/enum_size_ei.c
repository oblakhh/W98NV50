/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=fail -- enums are as small as the values allow unless -ei (the VxD flags pass -ei, drv16 flags do not) */
enum small { SMALL_A = 1 };
typedef char check_enum[(sizeof(enum small) == sizeof(int)) ? 1 : -1];
