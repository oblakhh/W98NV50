/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- the constant form is fine, and needs no memset */
struct s { int a[64]; };
void f(struct s *d) { struct s z = { 0 }; *d = z; }
