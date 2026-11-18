/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=ok -- E1176: wcc386 stdint uint32_t is unsigned int, types.h u32 is unsigned long */
#include <stdint.h>
typedef unsigned long u32;
void g(uint32_t *p);
void f(u32 *q) { g(q); }
