/* SPDX-License-Identifier: MIT */
/* iniset.exe - set one key in an INI file from the guest (test tool).
 *
 *   INISET file section key value     write key=value (value "-" deletes the key)
 *   INISET file section key           print the current value
 *
 * Through WritePrivateProfileStringA, so an existing [section] is updated
 * in place (a second section appended by hand would be ignored by
 * GetPrivateProfileInt, which reads the first). Used to set nv50.drv's
 * SYSTEM.INI [display] keys (Outputs, ScalingMode, DisplayRelease) for a
 * test boot; they are read when the driver loads, so restart Windows after.
 * CRT-free like nvinfo (kernel32 and user32 for wsprintfA). Prints the
 * resulting value; the exit code is 0 when it was written. */
#include <windows.h>

static void out(const char *s)
{
    DWORD n;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h != INVALID_HANDLE_VALUE && h != NULL) WriteFile(h, s, (DWORD)lstrlenA(s), &n, NULL);
}

/* Split the command line in place; quotes group words. Returns argc. */
static int split(char *p, char **argv, int max)
{
    int argc = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc == max) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    return argc;
}

void __stdcall start(void)
{
    static char line[1024], buf[512], msg[1200];
    char *argv[6];
    int argc;
    UINT rc = 0;

    lstrcpynA(line, GetCommandLineA(), sizeof line);
    argc = split(line, argv, 6);            /* argv[0] = the program */
    if (argc == 4) {
        GetPrivateProfileStringA(argv[2], argv[3], "", buf, sizeof buf, argv[1]);
        wsprintfA(msg, "[%s] %s=%s\r\n", argv[2], argv[3], buf);
        out(msg);
    } else if (argc == 5) {
        const char *val = lstrcmpA(argv[4], "-") == 0 ? NULL : argv[4];
        if (WritePrivateProfileStringA(argv[2], argv[3], val, argv[1])) {
            GetPrivateProfileStringA(argv[2], argv[3], "", buf, sizeof buf, argv[1]);
            wsprintfA(msg, "%s: [%s] %s=%s\r\n", argv[1], argv[2], argv[3], buf);
        } else {
            wsprintfA(msg, "%s: writing [%s] %s failed (%lu)\r\n", argv[1], argv[2], argv[3], GetLastError());
            rc = 1;
        }
        out(msg);
    } else {
        out("usage: INISET file section key [value|-]\r\n");
        rc = 2;
    }
    ExitProcess(rc);
}
