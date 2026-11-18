/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- plain char is UNSIGNED in Open Watcom (signed in x86 GCC); use s8/u8 */
typedef char check_char_unsigned[((char)-1 > 0) ? 1 : -1];
