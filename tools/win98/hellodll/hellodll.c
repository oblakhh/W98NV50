/* SPDX-License-Identifier: MIT */
/*
 * hellodll.c - toolchain probe, not the HAL: the smallest DLL built the way
 * nv50hal.dll will be (docs/architecture.md direction 17, docs/toolchain.md), so its
 * imports can be audited with tools/gen/check_imports.py.
 *
 * It deliberately uses what the HAL will use: the api.h ABI over
 * DeviceIoControl, msvcrt's heap and string functions, a 64-bit division
 * (libgcc's __udivdi3, linked statically), x87 floating point and a struct
 * copy large enough for GCC to emit a memcpy call.
 */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "nv50core/api.h"

struct big { u32 w[64]; };

static struct nv50_info g_info;

/* Exported undecorated through hellodll.def, as the HAL's DriverInit will be. */
DWORD __stdcall HelloInfo(DWORD *api_version);
DWORD __stdcall HelloMath(DWORD a, DWORD b);
DWORD __stdcall HelloHeap(DWORD n);

/* What a client does first (api.h): GET_INFO and an ABI version check. */
DWORD __stdcall HelloInfo(DWORD *api_version)
{
    DWORD got = 0;
    HANDLE h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError();
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &g_info, sizeof g_info, &got, NULL))
        got = 0;
    CloseHandle(h);
    *api_version = got == sizeof g_info ? g_info.api_version : 0;
    return *api_version == NV50CORE_API_VERSION ? 0 : ERROR_REVISION_MISMATCH;
}

DWORD __stdcall HelloMath(DWORD a, DWORD b)
{
    u64 x = (u64)a * 1000003u + GetTickCount();
    float f = (float)a * 0.5f + (float)b;
    return (DWORD)(x / (b | 1u)) + (DWORD)f;     /* 64-bit divide: libgcc __udivdi3 */
}

DWORD __stdcall HelloHeap(DWORD n)
{
    struct big *p = (struct big *)malloc(sizeof *p * 2);
    DWORD r;
    if (!p) return 0;
    memset(&p[0], (int)n, sizeof p[0]);
    p[1] = p[0];                                   /* 256-byte copy: GCC emits memcpy */
    r = p[1].w[n & 63] + (DWORD)strlen("nv50");
    free(p);
    OutputDebugStringA("hellodll: heap ok\n");
    return r;
}

#ifdef HELLO_TLS
/* Probe for docs/toolchain.md "Load tests on Windows 98 SE": a TLS directory whose
 * callback list is empty (what an MSVC-built DLL with __declspec(thread)
 * data and no TLS callbacks carries). GNU ld fills the PE TLS data
 * directory from the symbol __tls_used (C name _tls_used on i386). */
unsigned long _tls_index = 0;
char _tls_start __attribute__((section(".tls"))) = 0;
char _tls_end __attribute__((section(".tls$ZZZ"))) = 0;
static const PIMAGE_TLS_CALLBACK hello_tls_callbacks[1] __attribute__((section(".rdata"))) = { 0 };
const IMAGE_TLS_DIRECTORY _tls_used = {
    (DWORD)&_tls_start, (DWORD)&_tls_end, (DWORD)&_tls_index, (DWORD)hello_tls_callbacks, 0, 0
};
#endif

/* Entry point when linked with -nostartfiles: no MinGW CRT startup, so no
 * TLS directory, no pseudo-relocation code and no atexit table. */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(inst);
    return TRUE;
}
