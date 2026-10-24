/* expect: vxd=ok drv16=ok -- without -bt a Linux-hosted wcc386 predefines __LINUX__; the check flags pass -bt=windows */
#if defined(__LINUX__) || defined(__UNIX__) || defined(_WIN32)
#error host macro leaked into a Windows target build
#endif
int x;
