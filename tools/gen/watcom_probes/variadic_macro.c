/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- __VA_ARGS__ works in both modes (os.h os_err etc.) */
void lg(int l, const char *f, ...);
#define ERR(...) lg(0, __VA_ARGS__)
void h(void) { ERR("x %d", 1); }
