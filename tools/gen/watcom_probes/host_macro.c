/* SPDX-License-Identifier: MIT */
/* expect: vxd=ok drv16=ok -- without -bt a Linux-hosted wcc386 predefines __LINUX__; the VxD flags pass -bt=vxd (only __VXD__), drv16 -bt=windows */
#if defined(__LINUX__) || defined(__UNIX__) || defined(_WIN32) || defined(__WINDOWS_386__)
#error host macro leaked into a Windows target build
#endif
int x;
