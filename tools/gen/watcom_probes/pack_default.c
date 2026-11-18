/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=fail -- default packing: wcc386 -zp8 puts a u64 after a u32 at 8, wcc -zp2 at 4 */
struct s { unsigned long a; unsigned __int64 b; };
typedef char check_pack[(sizeof(struct s) == 16) ? 1 : -1];
