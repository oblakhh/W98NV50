/*
 * vxd.c - nv50hal.dll's access to nv50core.vxd (DeviceIoControl).
 *
 * A DeviceIoControl handle belongs to the process that opened it, and the
 * HAL is shared by all of them: one handle per process, kept in a table
 * keyed by process id, opened on first use (with the API version check
 * every client does) and closed in DLL_PROCESS_DETACH. Buffer objects and
 * channels are global in the VxD, so any process's handle may free or use
 * what another process's handle made.
 */
#include "hal.h"

#define MAX_PROCESSES 64
static struct { DWORD pid; HANDLE h; } procs[MAX_PROCESSES];
u64 fb_gpu;

static HANDLE vxd(void)
{
    DWORD pid = GetCurrentProcessId(), got;
    struct nv50_info info;
    HANDLE h;
    int i, slot = -1;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (procs[i].pid == pid) return procs[i].h;
        if (!procs[i].pid && slot < 0) slot = i;
    }
    if (slot < 0) {
        hal_log("more than %d processes use DirectDraw", MAX_PROCESSES);
        return NULL;
    }
    h = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        hal_log("cannot open %s (error %lu)", NV50CORE_DEVICE_NAME, GetLastError());
        return NULL;
    }
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
        info.api_version != NV50CORE_API_VERSION) {
        hal_log("nv50core.vxd: GET_INFO failed or API %lu, want %u", (DWORD)info.api_version, NV50CORE_API_VERSION);
        CloseHandle(h);
        return NULL;
    }
    fb_gpu = info.fb_gpu;
    procs[slot].pid = pid;
    procs[slot].h = h;
    return h;
}

void vxd_close(void)
{
    DWORD pid = GetCurrentProcessId();
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (procs[i].pid == pid) {
            CloseHandle(procs[i].h);
            procs[i].pid = 0;
            procs[i].h = NULL;
        }
}

DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    HANDLE h = vxd();
    DWORD got;
    if (!h) return ERROR_DEV_NOT_EXIST;
    if (!DeviceIoControl(h, code, in, in_size, out, out_size, &got, NULL)) return GetLastError();
    return 0;
}
