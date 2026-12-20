/* SPDX-License-Identifier: MIT */
/*
 * nvinfo.c - first client of nv50core.vxd: load it, GET_INFO, a few
 * REG_PEEKs, print, unload.
 *
 * The VxD is loaded dynamically from this program's own directory
 * (CreateFile("\\\\.\\<dir>\\NV50CORE.VXD")); FILE_FLAG_DELETE_ON_CLOSE
 * makes VXDLDR unload it again when the handle closes, so a new build can
 * be tried without rebooting ("nvinfo /hold" keeps it loaded for 60 s,
 * for 16-bit tests; no dialog, so keystrokes sent to the VM go elsewhere). Output goes to the console and to NVINFO.TXT
 * next to the program (the transfer disk: read it on the host with mtools).
 *
 * CRT-free like tools/win98/hello/loader.c: KERNEL32 and USER32 only.
 */
#include <windows.h>
#include "nv50core/api.h"
#include "board.h"

static HANDLE out, con;
static char dir[MAX_PATH];

static void say(const char *s)
{
    DWORD n;
    if (out != INVALID_HANDLE_VALUE) WriteFile(out, s, (DWORD)lstrlenA(s), &n, NULL);
    if (con != INVALID_HANDLE_VALUE) WriteFile(con, s, (DWORD)lstrlenA(s), &n, NULL);
}

static DWORD peek(HANDLE h, DWORD off, DWORD *val)
{
    struct nv50_reg_in in;
    struct nv50_reg_out o;
    DWORD got = 0;
    in.offset = off;
    in.value = 0;
    if (!DeviceIoControl(h, NV50_IOCTL_REG_PEEK, &in, sizeof in, &o, sizeof o, &got, NULL)) return GetLastError();
    *val = o.value;
    return got == sizeof o ? 0 : ERROR_INVALID_DATA;
}

static const struct { DWORD off; const char *what; } regs[] = {
    { 0x000000, "PMC_BOOT_0" },
    { 0x000200, "PMC_ENABLE" },
    { 0x001540, "PBUS 0x1540 (units)" },
    { 0x00100c, "PFB 0x100c" },
    { 0x10020c, "PFB_MEM_AMOUNT" },
    { 0x001700, "PBUS_BAR0_PRAMIN (0x1700 window)" },
    { 0x001708, "PBUS_HOST_MEM_BAR1" },
    { 0x00170c, "PBUS_HOST_MEM_BAR3" },
};

void __stdcall start(void)
{
    char buf[512], path[MAX_PATH + 8];
    struct nv50_info info;
    HANDLE h;
    DWORD got = 0, i, n;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    n = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (n && dir[n - 1] != '\\') n--;
    dir[n] = 0;
    wsprintfA(path, "%sNVINFO.TXT", dir);
    out = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    wsprintfA(path, "\\\\.\\%sNV50CORE.VXD", dir);
    wsprintfA(buf, "nvinfo: api %lu, opening %s\r\n", (DWORD)NV50CORE_API_VERSION, path);
    say(buf);
    SetLastError(0);
    h = CreateFileA(path, 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        wsprintfA(buf, "nvinfo: CreateFile failed, GetLastError %lu\r\n", GetLastError());
        say(buf);
        goto done;
    }
    if (!DeviceIoControl(h, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) || got != sizeof info) {
        wsprintfA(buf, "nvinfo: GET_INFO failed, GetLastError %lu, %lu bytes\r\n", GetLastError(), got);
        say(buf);
    } else {
        wsprintfA(buf, "GET_INFO: api %lu%s, flags %08lx, chipset NV%lx, boot0 %08lx\r\n", info.api_version,
                  info.api_version == NV50CORE_API_VERSION ? "" : " (MISMATCH)", info.core_flags, info.chipset, info.boot0);
        say(buf);
        {
            char nb[40];
            const struct nv50_board *b = nv50_board_find(info.pci_id);
            wsprintfA(buf, "GET_INFO: PCI %04lx:%04lx, %s%s\r\n", info.pci_id & 0xFFFFu,
                      (DWORD)NV50_PCI_DEVICE(info.pci_id), nv50_board_name(info.pci_id, info.chipset, nb, sizeof nb),
                      b && b->confirmed ? "" : " (not confirmed)");
        }
        say(buf);
        wsprintfA(buf, "GET_INFO: VRAM %lu MB, usable %lu MB, BAR1 %lu MB at linear %08lx\r\n",
                  (DWORD)(info.vram_size >> 20), (DWORD)(info.vram_usable >> 20), info.bar1_size >> 20, info.bar1_lin);
        say(buf);
        wsprintfA(buf, "GET_INFO: fb offset %08lx pitch %lu %lux%lux%lu\r\n", info.fb_offset, info.fb_pitch,
                  info.fb_width, info.fb_height, info.fb_bpp);
        say(buf);
    }
    for (i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        DWORD v = 0, e = peek(h, regs[i].off, &v);
        if (e) wsprintfA(buf, "REG_PEEK %06lx %s: error %lu\r\n", regs[i].off, regs[i].what, e);
        else wsprintfA(buf, "REG_PEEK %06lx %s = %08lx\r\n", regs[i].off, regs[i].what, v);
        say(buf);
    }
    if (lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "/hold") == 0) {
        say("nvinfo: /hold: the VxD stays loaded for 60 s\r\n");
        Sleep(60000);
    }
    wsprintfA(buf, "nvinfo: CloseHandle %s\r\n", CloseHandle(h) ? "ok" : "FAILED");
    say(buf);
done:
    say("nvinfo: done\r\n");
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    ExitProcess(0);
}
