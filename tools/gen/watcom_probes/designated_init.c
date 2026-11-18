/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- OW2 accepts C99 designators, also out of order, nested and [index] */
struct s { unsigned long a, b, c; };
struct n { struct s in; unsigned long z; };
struct s x = { .c = 3, .a = 1 };
unsigned long arr[4] = { [2] = 5, [0] = 4 };
struct n y = { .z = 9, .in.b = 2 };
