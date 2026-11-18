/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- ext: vxd=__CHP -- float to integer conversion calls __CHP (and the FPU in ring 0 needs state saving) */
unsigned long f(float a) { return (unsigned long)a; }
