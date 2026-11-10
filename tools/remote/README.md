# tools/remote — driving a bare-metal Win98 PC over the LAN

`nvagent.exe` (guest, `tools/win98/nvagent/`) and `nvremote.py` (host,
here) let the host drive a real Windows 98 machine (the Core i3 540
bench) the way `tools/vm/vmctl.py` drives the VM, without a KVM switch or
any extra hardware: run and kill programs, copy files both ways, inject
keyboard and mouse input, take screenshots, reboot.

    tools/remote/nvremote.py --host 192.168.1.50 ping
    tools/remote/nvremote.py --host 192.168.1.50 put build/win98/ddtest/ddtest.exe 'C:\BENCH\'
    tools/remote/nvremote.py --host 192.168.1.50 run --wait --timeout 120 'C:\BENCH\ddtest.exe desktop'
    tools/remote/nvremote.py --host 192.168.1.50 keys ctrl-esc   # same names as vmctl.py
    tools/remote/nvremote.py --host 192.168.1.50 click 512 384
    tools/remote/nvremote.py --host 192.168.1.50 shot /tmp/desk.png

`nvremote.py --help` lists every verb. `keys`, `type` and `click X Y
[move]` take `vmctl.py`'s syntax (QEMU sendkey names, `\n` for Enter,
desktop pixels), so a test script can switch between the VM and the PC
by swapping the command. Settings by environment: `NVAGENT_HOST`,
`NVAGENT_PORT`, `NVAGENT_KEY_FILE` (default
`~/.config/nvlegacy/nvagent.key`) or `NVAGENT_KEY` (the token itself).

Exit codes: 0 ok, 1 the agent reported a failure, 2 usage, 3 agent not
reachable, 4 wrong token; `run --wait` and `wait` return the program's
exit code (mod 256) and 124 when the timeout hit (the program keeps
running; `kill` it).

## Installing on the guest

1. Make the token, once, on the host, and keep it out of the repository:

        mkdir -p ~/.config/nvlegacy
        python3 -c 'import secrets; print(secrets.token_urlsafe(24))' > ~/.config/nvlegacy/nvagent.key
        chmod 600 ~/.config/nvlegacy/nvagent.key

2. Copy that one line to the guest as `C:\NVAGENT.KEY` (8 to 64
   characters; white space around it is ignored) and `nvagent.exe`
   (`make win98` puts it in `build/win98/nvagent/` and `install/out/bench/`)
   anywhere on the guest: floppy, USB stick on a Win98 USB driver, a CD,
   or an SMB share.
3. On the guest: `nvagent /install` (Start > Run, or a DOS box). It copies
   itself to `C:\NVAGENT\NVAGENT.EXE`, writes
   `HKLM\Software\Microsoft\Windows\CurrentVersion\RunServices\nvagent`
   and starts that copy. Options given with `/install` are stored in the
   entry: `nvagent /install /allow 192.168.1.10` takes connections only
   from the host's address (recommended). A running agent is stopped and
   replaced, so `/install` is also the hands-on way to upgrade.
4. From the host: `nvremote.py --host <guest IP> ping`. The guest's IP:
   `winipcfg` on the guest, or the router's lease table. A fixed address
   (Network > TCP/IP > Properties > IP Address) saves looking it up again.

Other ways to start it with Windows (pick one):

- `nvagent.reg` (next to the exe in `install/out/bench/`): the same
  RunServices entry as `/install`, for `C:\NVAGENT\NVAGENT.EXE`. Edit the
  path or add options before merging it. `nvagent-remove.reg` takes it
  (and a Run entry) out.
- `HKLM\Software\Microsoft\Windows\CurrentVersion\Run`, value `nvagent` =
  `C:\NVAGENT\NVAGENT.EXE [options]`: starts after the user logs on
  (Explorer runs it), not at the logon dialog.
- A shortcut to `C:\NVAGENT\NVAGENT.EXE` in `C:\WINDOWS\Start
  Menu\Programs\StartUp`: also after logon, per user, visible and easy to
  undo by hand.

RunServices starts it before the logon dialog, and the agent registers
itself as a Win9x service process (`RegisterServiceProcess`), so it
survives a logoff and is not listed in Ctrl+Alt+Del's Close Program
dialog. Stop it with `nvagent /stop` (or `nvremote.py quit`); remove it
with `nvagent /uninstall` (entries and the running agent; the files stay).

Options: `/port N` (default 9898), `/bind IP` (listen on one interface
only), `/allow IP` (up to 8; others are disconnected before they can send
anything), `/key FILE`, `/log FILE`, `/quiet` (no message boxes for
`/install` and `/uninstall`). Without `C:\NVAGENT.KEY` the agent refuses
to start and says so in a message box and in the log.

Updating from the host: `nvremote.py update build/win98/nvagent/nvagent.exe`
puts the new exe at `C:\NVAGENT\NVAGENT-NEW.EXE` and hands over to it; it
waits for the old agent to exit, copies itself over the old exe and starts
it again with the same options. If the copy fails it keeps running from
`NVAGENT-NEW.EXE` (the log says so); the RunServices entry still names
the old exe, which is intact.

The agent logs what it does (connections, every command, errors; not the
token and not typed text) to `C:\NVAGENT.LOG`, rotated to `C:\NVAGENT.OLD`
at 1 MiB. `nvremote.py log 50` shows the end of it.

## Testing in the QEMU VM

The VM uses QEMU's user network (slirp), which the host cannot reach
directly. `tools/vm/run-win98.sh` forwards a host port to the agent when
`VM_AGENT_PORT` is set:

    VM_AGENT_PORT=9898 tools/vm/run-win98.sh std        # adds hostfwd=tcp:127.0.0.1:9898-:9898
    tools/remote/nvremote.py --host 127.0.0.1 --port 9898 ping

The forward listens on 127.0.0.1 only. Inside the guest connections come
from 10.0.2.2, so `/allow 10.0.2.2` there. The guest needs TCP/IP bound
to its network card (it has it when the SMB share `\\10.0.2.4\qemu`
works). Copy `nvagent.exe` and the key in through the share or the
transfer disk (SETUP.md "Dev loop") and run `nvagent /install`, or start
it by hand (`D:\BENCH\NVAGENT.EXE /allow 10.0.2.2`, which logs to
`C:\NVAGENT.LOG` all the same). On the VM `vmctl.py shot` and the agent's
`shot` should show the same desktop; with the GTS 250 passed through only
the agent's screenshot (or the capture card) sees it.

## Protocol (version 1)

TCP, one client at a time (others wait in the listen backlog until the
first disconnects; a connected client is dropped after 120 s of silence,
10 s before its first request; a request's header and token must arrive
within 10 s of its first byte, its payload at 30 s per 64 KiB), any
number of requests per connection.
All integers little-endian; strings are in the guest's ANSI code page
(cp1252 on a Western install) and end at a NUL or at the end of the
payload.

Request:

    u32 magic "NVA1"   u16 cmd   u16 keylen   u32 len
    key[keylen]        payload[len]

Reply:

    u32 magic "NVR1"   u32 status   u32 len
    payload[len]

`status` 0 is success. Errors: 1 wrong token (the agent waits 2 s, replies
and hangs up), 2 malformed request (it hangs up), 3 unknown command, 4 the
operation failed (payload: a message with the Win32 error text and
number), 5 timeout (RUN with wait and WAIT: the payload is the normal
one, the process still runs), 6 bad argument. Payloads are at most 64 KiB
except PUT's (streamed to disk) and the replies of GET and SHOT.

| cmd | name | request payload | reply payload |
| --- | --- | --- | --- |
| 0x01 | PING | — | text: agent version, Windows version, host, uptime, exe |
| 0x02 | RUN | u32 flags (1 wait, 2 hidden window, 4 through `%COMSPEC% /C`), u32 timeout ms (0 = no limit), cmdline, cwd ("" = the agent's) | u32 pid, u32 state (1 exited, 0 running), u32 exit code |
| 0x03 | KILL | u32 pid, u32 exit code | — |
| 0x04 | WAIT | u32 pid, u32 timeout ms (0xFFFFFFFF = no limit) | u32 state, u32 exit code |
| 0x05 | PS | — | text lines `pid<TAB>parent<TAB>threads<TAB>exe` |
| 0x10 | PUT | u32 offset, u32 flags (1 create/truncate), u16 pathlen, path, data… | u32 file size after the write |
| 0x11 | GET | u32 offset, u32 max bytes, path | u32 file size, data (from offset, at most max) |
| 0x12 | LS | path of a directory or a pattern (`C:\BENCH\*.EXE`) | text lines `d\|f<TAB>size<TAB>mtime<TAB>rhsa<TAB>name` |
| 0x13 | RM | u32 flags (1 recursive, 2 clear read-only), path | text: what was removed |
| 0x14 | MKDIR | path (parents too) | — |
| 0x15 | MOVE | u32 flags (1 replace an existing file), src, dst | — |
| 0x20 | KEY | n × 8-byte events: u8 action (1 down, 2 up, 3 tap), u8 VK, u8 scan code (set 1), u8 flags (1 extended/E0), u16 delay ms after it, u16 0 | — |
| 0x21 | TYPE | u16 delay ms per character, u16 0, text | u32 typed, u32 skipped (no key for them in the guest's layout) |
| 0x30 | MOUSE | u32 op, i32 x, i32 y, u32 arg | i32 cursor x, y after it |
| 0x31 | SCREEN | — | 11 × i32: width, height, bpp, refresh (0 if the driver does not say), virtual desktop x, y, width, height, monitors, cursor x, y |
| 0x32 | SHOT | — | a BMP file (24 bpp, bottom-up) of the primary desktop |
| 0x33 | WINLIST | — | text lines `*\|-<TAB>hwnd<TAB>pid<TAB>x,y,w,h<TAB>class<TAB>title` of the visible top-level windows (`*` = foreground) |
| 0x34 | FOCUS | u32 hwnd (0: find by title), title substring (case-insensitive) | u32 hwnd, u32 1 if it is now the foreground window |
| 0x40 | POWER | u32 mode (0 logoff, 1 shutdown, 2 reboot, 3 power off), u32 force | — (sent before ExitWindowsEx runs) |
| 0x41 | QUIT | — | — (then the agent exits) |
| 0x42 | UPDATE | path of a new nvagent.exe on the guest | — (then it hands over) |

MOUSE ops: 1 absolute move to desktop pixel (x, y) through `mouse_event`
with `MOUSEEVENTF_ABSOLUTE` (normalised to 0..65535 so that USER maps it
back to exactly that pixel); arg bit 0 = if the cursor did not land there,
put it there with `SetCursorPos` (nvremote always sets it). 2 relative
move by (x, y) mickeys, subject to Windows' pointer speed and
acceleration (as a real mouse). 3 button down, 4 button up, 5 click (arg
1 left, 2 right, 3 middle). 6 wheel, arg = signed delta (120 per notch,
positive away from the user; Win98 has `MOUSEEVENTF_WHEEL`).

KEY: a zero scan code is filled in from the VK (`MapVirtualKey`), a zero
VK from the scan code. nvremote sends both from its own table, so a
program that reads scan codes from `WM_KEYDOWN`'s lParam sees the right
ones. TYPE goes through the guest's keyboard layout (`VkKeyScan`, with
Shift/Ctrl/Alt as the layout needs them), so it types what was asked on a
German layout too; vmctl's `type` assumes US. Dead keys (`^`, `` ` ``,
`´`, `~` on German or French layouts) behave as on the real keyboard:
they combine with the next character; type a space after them to get
the accent alone. Keys or mouse buttons a
client leaves pressed are released when it disconnects.

Files: PUT and GET move at most 1 MiB per request (nvremote's chunking);
the first PUT carries flag 1 and creates or truncates the file, the later
ones write at their offset. Paths with a DOS device name as a component
(`CON`, `NUL`, `AUX`, `PRN`, `COM1`-`9`, `LPT1`-`9`, also with an
extension) are refused: `C:\CON\CON` crashes Win9x and a write to `LPT1`
blocks without a printer. A recursive `rm` refuses drive roots, relative
paths, `.`/`..` components and the Windows and system directories and
everything above them (compared in long and short form); a `mv -f` sets
the old target aside and puts it back if the move fails. A file that was being written when the
connection broke is left as far as it got. FAT32 limits files to 4 GiB −
1, as do the u32 offsets.

## Security

Be clear about what this is: a remote administration backdoor on a test
machine, meant for a home LAN with a test PC that holds nothing of value.

- **Anyone who has the token controls the machine completely**: they can
  run any program, read and overwrite any file (Windows 98 has no file
  permissions and no user separation), type and click as the user, and
  reboot it. There is nothing the agent forbids beyond a recursive delete
  of a drive root or the Windows directory.
- **The token travels in clear text** in every request, as does
  everything else (files, typed text, screenshots). Anyone who can see the
  traffic (same Wi-Fi without client isolation, a port mirror, a
  compromised router or another machine on a hub) can read the token and
  then do all of the above, or hijack or alter a session in flight. There
  is no encryption and no integrity protection; Win98 has nothing to build
  them on without a lot of code.
- Without `/allow`, anyone on the LAN who learns or guesses the token
  gets in. A wrong token costs 2 s per connection (one client at a time),
  so guessing a 24-byte random token is hopeless; a short, guessable one
  is not. Use a random token of 20+ characters and `/allow <host IP>`.
  `/allow` checks the source address only, which someone on the same LAN
  can spoof for a blind connection, but they would still need the token.
- Port 9898 must not be reachable from the Internet: no port forward on
  the router, no UPnP. The agent listens on every interface by default;
  `/bind` pins it to the LAN card.
- Anyone on the LAN can connect and keep the single client slot busy for
  up to 20 s per connection without the token, and reconnect (a nuisance,
  not a breach; `/allow` drops them at once).
- The key file `C:\NVAGENT.KEY` is readable by every program on the guest
  (no permissions on Win98), so anything that runs there can find it.
- Win98 itself has unfixed remote holes in its network stack and SMB; the
  agent does not make a machine that is already on the LAN much worse, but
  it is one more open door. Unplug or `nvagent /stop` it when not testing.

## Limits

- **Only while Windows runs.** No BIOS setup, no boot menu, no F8 /
  safe-mode keys, no DOS-mode (`Restart in MS-DOS mode`) sessions, no
  Windows setup, nothing before RunServices starts the agent. A hang of
  Windows (or of our driver at ring 0) takes the agent with it: there is
  no recovery from a hang, only a hand on the reset button or a
  network-controlled power socket. Plan test runs so that a reboot is
  automatic (`reboot --force`) or watched (capture card / webcam).
- **Screenshots see what GDI sees.** `shot` is a `BitBlt` from the screen
  DC. An exclusive full-screen DirectDraw/Direct3D application flips its
  own surfaces, which GDI does not see: the screenshot shows the desktop
  as GDI last drew it, black, or garbage, depending on the driver. For
  games and the D3D tests use the capture card (`tools/vm/capshot.py`)
  or the webcam. Overlays and the hardware cursor are not in the picture
  either.
- **keybd_event and DirectInput.** `keybd_event`/`mouse_event` inject
  input at USER's level, above the virtual device drivers. On Windows 9x
  DirectInput's keyboard and mouse devices do not read from USER: DINPUT
  gets the data from the VxD layer (its VxD hooks the keyboard and mouse
  virtual devices, VKD and VMOUSE, where the hardware interrupts are
  turned into scan codes and mouse packets). Keys injected with
  keybd_event never pass through VKD, so a game that reads the keyboard
  through DirectInput in exclusive or even non-exclusive mode may not see
  them at all, or see them only in menus that use window messages. (On NT
  the injected events go into the raw input stream DirectInput reads,
  which is why the same tricks work on XP.) Mouse look in DirectInput games
  will likewise ignore `move` and `rmove`. Games that use window messages
  or `GetAsyncKeyState` (most menus, most pre-1998 games) work. See
  "Later" below for the VxD-level fix.
- **Ctrl+Alt+Del** is handled by VKD itself on Win9x, below USER, so
  `keys ctrl-alt-delete` through keybd_event is not expected to open the
  Close Program dialog (unverified).
- **Focus.** A program started by the agent (a background process) may
  open behind the active window: Win98 refuses `SetForegroundWindow` to a
  process that is not in the foreground and flashes the taskbar button.
  `focus TITLE` attaches to the foreground thread's input to get around
  that; a click on the window always works.
- `run --capture` runs the command through `COMMAND.COM /C ... >
  C:\NVAGENT.OUT` and prints the file: stdout only (Win9x COMMAND.COM has
  no `2>`), and COMMAND.COM's own exit code is usually 0 whatever the
  program returned. A Win32 GUI program's exit code is exact with plain
  `run --wait`.
- One client at a time; requests run one after another (a long `run
  --wait` blocks the others; Ctrl+C on the host ends the wait, the program
  keeps running).
- `screensize` and `shot` cover the primary display; with our driver's
  clone mode both screens show the same picture anyway.

## Later: injection at the VxD level

To reach DirectInput (and DOS boxes, and the Ctrl+Alt+Del handler) input
has to enter where the hardware's does, in the virtual devices. Windows
9x has the services for it:

- **VKD** (device id 000Dh), service 0007h **VKD_Force_Keys** (RBIL
  `ref/rbil/INTERRUP.F` table 01276: "force keys"): puts scan codes into a
  VM's keyboard input as if typed. Registers as recalled from the DDK
  documentation (unverified): EBX = VM handle, ESI = pointer to the scan
  codes, ECX = their count; carry set if the buffer is full. Set-1 scan codes, break = make | 80h, E0 prefixes as
  separate bytes.
- **VMD/VMOUSE** (device id 000Ch), service 0003h
  **VMOUSE_Post_Pointer_Message** (relative motion and buttons) and
  000Bh **VMD_Post_Absolute_Pointer_Message** (RBIL table 01275; "last
  service for Windows95 SP1", so present on Win98), the path pointing
  devices that are not a PS/2 or serial mouse take. Registers as recalled
  from the DDK documentation, less certain than VKD's: ESI = x (delta, or
  0..65535 absolute), EDI = y, AL = button state (bit 0 left, bit 1
  right, bit 2 middle).

What the repository has for it today: nothing yet. `vxd/vmm9x.h` declares
the VMM, VPICD and MTRR services nv50core.vxd uses, each checked against
RBIL and vmdisp9x's `vmm.h` (`vxd/SOURCES.md`); `ref/vmdisp9x/vmm.h` has
`VKD_DEVICE_ID 0x0000D` and nothing for VKD's or VMD's services. RBIL
gives the service numbers and names but **not the register conventions**;
those above are from the DDK documentation (not in the repository, and no
proprietary header is to be added), so they are the first thing to verify.
That, and the ring-0 crash a wrong register means, is why this is a design
and not code yet.

**Owner's decision 2026-11-10: not in the graphics driver.** The
injection lives in a separate, small dynamic VxD (`nvinput.vxd`, built
with the same toolchain as nv50core.vxd, shipped only with the test
tools in `BENCH\`, not installed with the driver). nvagent loads it on
demand with `CreateFile("\\\\.\\NVINPUT.VXD")` and it unloads when the last
handle closes; nv50core.vxd and api.h stay untouched. The design below
was written for nv50core.vxd; read "nv50core.vxd" as "nvinput.vxd" and
the ioctl as nvinput's own (its own small header in tools/, no API
bump), with step 3's "does not depend on the GPU" now true by
construction.

Original design (one new call through nv50core.vxd, API 10; superseded
by the paragraph above):

1. `vxd/vmm9x.h`: `VXD_ID_VKD 0x000Du`, `VKD_Force_Keys 0x0007`,
   `VXD_ID_VMD 0x000Cu`, `VMD_Post_Pointer_Message 0x0003`,
   `VMD_Post_Absolute_Pointer_Message 0x000B`, with `vxd/SOURCES.md`
   rows (RBIL tables 01275/01276; "VM" column filled in once seen
   working). Register-convention wrappers in `vmm9x.c` like the VPICD
   ones: `#pragma aux` with the registers above, returning the carry.
2. `core/include/nv50core/api.h`: `NV50_IOCTL_INPUT_INJECT = 0x0060`,
   `NV50CORE_API_VERSION` 10 (new call only, like 8), and

        struct nv50_input_in {          /* 40 bytes, fixed-width, no padding */
            u32 kind;                   /* 1 scan codes, 2 mouse relative, 3 mouse absolute */
            u32 count;                  /* kind 1: bytes used in scan[] (1..16) */
            u8  scan[16];               /* set-1 scan codes, E0 prefixes included */
            i32 x, y;                   /* kind 2: deltas; kind 3: 0..65535 */
            u32 buttons;                /* kinds 2, 3: bit 0 left, 1 right, 2 middle */
        };
        struct nv50_input_out { u32 status; u32 reserved; };   /* NV50_OK, or BUSY when VKD's buffer is full */

   added to `vxd_ioctl_sizes` and the ABI layout table (`make
   watcom-check`).
3. `vxd/ioctl.c`: the handler calls the service with the system VM handle
   (`Get_Sys_VM_Handle`) from the DeviceIoControl context (ring 0, the
   caller's thread, interrupts enabled), validates `kind` and `count`, and
   does not depend on the GPU: it must work while `ready` is false, so the
   bench can drive a machine whose display init failed. No timing in the
   VxD: one call per key transition or mouse packet, the agent sleeps in
   ring 3 between them (no global time-out to unwind on unload).
4. `nvagent.c`: at start, `CreateFile("\\\\.\\NV50CORE")` and GET_INFO;
   if API ≥ 10, KEY events with a new flag bit 1 ("vxd") and MOUSE ops
   with arg bit 1 go through INPUT_INJECT (scan codes built from the
   event's scan/extended fields, break codes for "up"); otherwise
   keybd_event as now, and the reply says which path was taken.
   nvremote gets `--vxd` on keys/type/click/move.
5. Verification, in order: in the VM first (QEMU, `std` display, the VxD
   loaded): Notepad receives Force_Keys text; `keys ctrl-alt-delete`
   through the VxD opens Close Program (proves the path is below USER);
   then a DirectInput keyboard test (a small dinput test app in
   tools/win98 that logs what its keyboard device reports, run once with
   keybd_event and once with the VxD path) sees the keys keybd_event's
   did not; it also settles the DirectInput claim in "Limits", which is
   from the Win9x architecture and not yet observed here. Mouse: relative
   packets move the cursor with acceleration, absolute ones land on the
   pixel; a DirectInput mouse-look game turns. Only then on the bench PC.

Security note for that step: on Win9x any ring-3 program can already call
keybd_event, so the ioctl does not give a local program anything it could
not do; it does make the agent's input reach DOS boxes and full-screen
games.
