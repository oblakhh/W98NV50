/*
 * e9test.c - is port 0xE9 (QEMU debugcon, tools/vm/vm.conf DEBUGCON) a
 * usable log channel for ring-3 16-bit code in the System VM, i.e. for
 * nv50.drv? Writes one line to the port with OUT instructions, then shows a
 * message box. Built with Open Watcom as a Win16 app (tools/win98/Makefile
 * e9test); run D:\E9TEST.EXE in the VM and look for the line in
 * ~/win98/debugcon.log.
 *
 * Result 2026-11-01, Win98 SE, GTS 250 passthrough: the line arrives
 * (docs/toolchain.md "16-bit driver logging").
 */
#include <windows.h>
#include <conio.h>

static void say(const char *s)
{
    while (*s)
        outp(0xE9, *s++);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)cmd; (void)show;
    say("e9test: win16 ring-3 port 0xE9 works\n");
    MessageBox(NULL, "wrote to port 0xE9", "e9test", MB_OK);
    return 0;
}
