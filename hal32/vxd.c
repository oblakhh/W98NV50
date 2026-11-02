/*
 * vxd.c - nv50hal.dll's access to nv50core.vxd (DeviceIoControl).
 *
 * A DeviceIoControl handle belongs to the process that opened it, and the
 * HAL is shared by all of them: one handle per process, kept in a table
 * keyed by process id, opened on first use (with the API version check
 * every client does) and closed in DLL_PROCESS_DETACH. Buffer objects and
 * channels are global in the VxD, so any process's handle may free or use
 * what another process's handle made.
 *
 * DirectDraw does not load the HAL into the application's process, so
 * DLL_PROCESS_DETACH does not come when an application exits, and Win98
 * reuses process ids (they are process database addresses): an entry can
 * outlive its process, and the next process with that id would use a
 * handle that is not its own (seen: ERROR_INVALID_HANDLE from
 * SCANOUT_BASE when the DDEx samples ran one after the other; in another
 * process the same value may name some other device). So the process that
 * opens a handle also adds a local atom: the local atom table belongs to
 * the process, is not inherited and goes with it. An entry counts only if
 * the calling process has the atom; a full table gives back the slots of
 * processes that have exited.
 */
#include "hal.h"

#define MAX_PROCESSES 64
static struct { DWORD pid; HANDLE h; } procs[MAX_PROCESSES];
u64 fb_gpu;

static const char vxd_mark[] = "nv50hal.dll VxD handle";

/* Slots of processes that have exited (OpenProcess fails or the process
 * has an exit code). Their handles went with them: nothing to close. */
static int reclaim(void)
{
    int i, slot = -1, n = 0;
    for (i = 0; i < MAX_PROCESSES; i++) {
        HANDLE p;
        DWORD code = 0;
        if (!procs[i].pid) continue;
        p = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, procs[i].pid);
        if (p) {
            if (!GetExitCodeProcess(p, &code)) code = 0;
            CloseHandle(p);
            if (code == STILL_ACTIVE) continue;
        }
        procs[i].pid = 0;
        procs[i].h = NULL;
        n++;
        if (slot < 0) slot = i;
    }
    hal_log("VxD handles: %d slots of exited processes given back", n);
    return slot;
}

static HANDLE vxd(void)
{
    DWORD pid = GetCurrentProcessId(), got;
    struct nv50_info info;
    HANDLE h;
    int i, slot = -1;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (procs[i].pid == pid) {
            if (FindAtomA(vxd_mark)) return procs[i].h;
            /* an exited process with the same id: its handle is not ours */
            hal_log("VxD handle %08lx of an exited process %08lx dropped", (DWORD)procs[i].h, pid);
            procs[i].pid = 0;
            procs[i].h = NULL;
        }
        if (!procs[i].pid && slot < 0) slot = i;
    }
    if (slot < 0 && (slot = reclaim()) < 0) {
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
    if (!AddAtomA(vxd_mark)) {
        hal_log("AddAtom failed (error %lu)", GetLastError());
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
    ATOM a = FindAtomA(vxd_mark);
    if (!a) return;                     /* not opened by this process */
    for (i = 0; i < MAX_PROCESSES; i++)
        if (procs[i].pid == pid) {
            CloseHandle(procs[i].h);
            procs[i].pid = 0;
            procs[i].h = NULL;
        }
    DeleteAtom(a);
}

DWORD vxd_call(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    HANDLE h = vxd();
    DWORD got;
    if (!h) return ERROR_DEV_NOT_EXIST;
    if (!DeviceIoControl(h, code, in, in_size, out, out_size, &got, NULL)) return GetLastError();
    return 0;
}
