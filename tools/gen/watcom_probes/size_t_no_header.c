/* SPDX-License-Identifier: MIT */
/* expect: vxd=fail drv16=fail -- size_t is not predeclared; types.h does not include <stddef.h> for Watcom */
unsigned f(void) { return (unsigned)sizeof(size_t); }
