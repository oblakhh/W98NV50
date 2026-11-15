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
    tools/remote/nvremote.py --host 192.168.1.50 keys --vxd esc  # below USER: DirectInput games see it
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
anything), `/key FILE`, `/log FILE`, `/vxdinput` (keys and mouse go through
nvinput.vxd unless a request says otherwise; below), `/quiet` (no message
boxes for `/install` and `/uninstall`). `/install` also copies
`NVINPUT.VXD` from next to the exe (or its `BENCH\` folder, the bare-metal
kit's layout) to `C:\NVAGENT\`. Without `C:\NVAGENT.KEY` the agent refuses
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

## Driver updates on a PC

`tools/remote/winupdate.sh HOST KEYFILE` puts the current `make win98`
build's nv50.drv, nv50core.vxd, nv50hal.dll and nv50cpl.dll on a PC that
runs the agent: the files are in use while Windows runs, so each one that
differs goes to `C:\NVUPD\` and into `C:\WINDOWS\WININIT.INI`'s
`[rename]` section, which Windows carries out at the next boot before
anything loads them; then `reboot`, a wait of up to five minutes for the
agent, and a byte comparison of the four files. No hidden console program
may run at the restart (the script refuses while NVLOG runs; "Console
programs and shutdowns" below). Used on the i3 since 2026-11-15.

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
transfer disk (docs/environment.md "Dev loop") and run `nvagent /install`, or start
it by hand (`D:\BENCH\NVAGENT.EXE /allow 10.0.2.2`, which logs to
`C:\NVAGENT.LOG` all the same). On the VM `vmctl.py shot` and the agent's
`shot` should show the same desktop; with the GTS 250 passed through only
the agent's screenshot (or the capture card) sees it.

## Protocol (version 2)

Version 2 (nvagent 1.1, 2026-11-13) only adds: bits in fields a version-1
client sends as 0 (KEY event flags, TYPE flags, MOUSE op, RUN flags), an
optional tail of KILL's request, the INPUT command, and reply payloads a
version-1 client ignores (KEY's, KILL's) or gets only when it asks for
them (TYPE's and MOUSE's path, with the REPORT bit). A version-1 nvremote
works unchanged against a version-2 agent; `ping` shows the agent's
`proto`. A version-1 agent answers the new bits with status 6 (bad
argument) and INPUT with 3 (unknown command); a version-2 nvremote
therefore sets path and report bits only when a path is asked for
(`--vxd`, `--user`, `--input`), and works against an old agent otherwise.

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
| 0x02 | RUN | u32 flags (1 wait, 2 hidden window, 4 through `%COMSPEC% /C`, 8 no focus: `SW_SHOWNOACTIVATE`, and once the program is idle the window that had the foreground gets it back), u32 timeout ms (0 = no limit), cmdline, cwd ("" = the agent's) | u32 pid, u32 state (1 exited, 0 running), u32 exit code |
| 0x03 | KILL | u32 pid, u32 exit code[, u32 flags (1 hard: no WM_CLOSE first, 2 keep the display mode), u32 grace ms (default 5000)] | text: what happened (closed by WM_CLOSE / terminated, the display mode) |
| 0x04 | WAIT | u32 pid, u32 timeout ms (0xFFFFFFFF = no limit) | u32 state, u32 exit code |
| 0x05 | PS | — | text lines `pid<TAB>parent<TAB>threads<TAB>exe` |
| 0x10 | PUT | u32 offset, u32 flags (1 create/truncate), u16 pathlen, path, data… | u32 file size after the write |
| 0x11 | GET | u32 offset, u32 max bytes, path | u32 file size, data (from offset, at most max) |
| 0x12 | LS | path of a directory or a pattern (`C:\BENCH\*.EXE`) | text lines `d\|f<TAB>size<TAB>mtime<TAB>rhsa<TAB>name` |
| 0x13 | RM | u32 flags (1 recursive, 2 clear read-only), path | text: what was removed |
| 0x14 | MKDIR | path (parents too) | — |
| 0x15 | MOVE | u32 flags (1 replace an existing file), src, dst | — |
| 0x20 | KEY | n × 8-byte events: u8 action (1 down, 2 up, 3 tap), u8 VK, u8 scan code (set 1), u8 flags (1 extended/E0, 2 through nvinput.vxd, 4 through keybd_event), u16 delay ms after it, u16 0 | u32 paths used (1 keybd_event, 2 nvinput.vxd) |
| 0x21 | TYPE | u16 delay ms per character, u16 flags (1 through nvinput.vxd, 2 through keybd_event, 4 report the path), text | u32 typed, u32 skipped (no key for them in the guest's layout)[, u32 path with flag 4] |
| 0x22 | INPUT | u32 op (0 status, 1 load nvinput.vxd, 2 unload it) | text: nvinput.vxd's state |
| 0x30 | MOUSE | u32 op (low byte; bits 0x100 through nvinput.vxd, 0x200 through mouse_event, 0x400 report the path), i32 x, i32 y, u32 arg | i32 cursor x, y after it[, u32 path with bit 0x400] |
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
positive away from the user; Win98 has `MOUSEEVENTF_WHEEL`; always
through mouse_event: VMOUSE's packets have no wheel). 7 (nvinput.vxd only)
one raw VMOUSE packet: x, y as given (relative mickeys, or 0..65535 with
arg bit 8), arg bits 0-7 = the AL byte exactly as given (`nvremote vxdraw`,
for finding VMOUSE's button bits).

Input paths. Without a path bit a KEY, TYPE or MOUSE request goes through
`keybd_event`/`mouse_event`, or through nvinput.vxd when the agent runs
with `/vxdinput`; the "through keybd_event" bits win over `/vxdinput`.
When the VxD path is asked for but nvinput.vxd is missing, does not load,
or lacks the service (its load report says which), the agent uses the
USER path, logs why and says so in the reply's path; `nvremote` prints a
line on stderr then. Through the VxD, KEY sends the event's scan code
(an `E0` byte first for an extended key, `| 80h` for the break; a scan
code from the VK when only that was given; refused when there is none),
TYPE sends per character the modifiers' and the key's make codes, waits
10 ms and sends the breaks in reverse, MOUSE sends VMOUSE packets with the
button state the VxD path holds (move, button down/up, click = down, 40
ms, up; absolute positions normalised as for mouse_event, and corrected
with `SetCursorPos` when arg bit 0 asks and the cursor did not land on the
pixel).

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
  through DirectInput does not see them. Seen 2026-11-12: Motorhead
  ignores nvagent's keybd_event keys while QEMU's `sendkey` (a key at the
  emulated keyboard controller) reaches it. (On NT the injected events go
  into the raw input stream DirectInput reads, which is why the same
  tricks work on XP.) Mouse look in DirectInput games likewise ignores
  `move` and `rmove`. Games that use window messages or
  `GetAsyncKeyState` (most menus, most pre-1998 games) work. The fix is
  the VxD path, `--vxd` (below); `tools/win98/inputtest` shows what
  DirectInput receives.
- **Ctrl+Alt+Del** is handled by VKD itself on Win9x, below USER, so
  `keys ctrl-alt-delete` through keybd_event is not expected to open the
  Close Program dialog; through the VxD (`keys --vxd ctrl-alt-delete`) it
  should (VM test 3 below).
- **Killing a full-screen DirectDraw program.** Win9x runs no
  `DLL_PROCESS_DETACH` for a terminated process, so DirectDraw cannot
  restore the desktop's display mode or let go of its exclusive mode; after
  a plain `TerminateProcess` of a game the desktop stayed in the game's
  mode and the next start of it hung (2026-11-13). `kill` therefore first
  posts `WM_CLOSE` to the program's windows and waits (5 s, `--grace S`),
  and only then terminates it and puts the desktop's display mode back
  (`ChangeDisplaySettings(NULL, 0)` when the mode differs from the
  registry's), saying what it did. A hung or exclusive program may still
  leave DirectDraw's state behind; a reboot clears it.
- **Console programs and shutdowns.** A Win32 console program's console
  is a WINOLDAP window; `WM_CLOSE` to it (a `kill` of such a program)
  and the end of a session (`reboot`, `shutdown` without `--force`) make
  WINOLDAP ask "Windows cannot shut down this program automatically ...
  terminate?", a question nobody sees when the program runs `--hidden`:
  the shutdown then waits for good (2026-11-15, an `NVLOG /follow` on the
  i3; docs/environment.md). Kill such programs with `kill --hard`, or
  give them their own way out (nvlog's `/follow` has one since then).
- **Focus.** A program started by the agent (a background process) may
  open behind the active window: Win98 refuses `SetForegroundWindow` to a
  process that is not in the foreground and flashes the taskbar button.
  `focus TITLE` attaches to the foreground thread's input to get around
  that; a click on the window always works. The other way round, a
  program started while a full-screen game runs can take the game's focus
  (regedit did, 2026-11-13): `run --nofocus` starts it with
  `SW_SHOWNOACTIVATE` and, once it is idle (`WaitForInputIdle`, up to 3
  s), gives the foreground back to the window that had it if it moved
  anyway. A program that takes the foreground later than that still
  wins; `focus` repairs it.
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

## Input through nvinput.vxd

To reach DirectInput (and DOS boxes, and the Ctrl+Alt+Del handler) input
has to enter where the hardware's does, in the virtual devices.
`nvinput.vxd` (`tools/win98/nvinput/`) does that: VKD's `Force_Keys` for
scan codes, VMOUSE's `Post_Pointer_Message` and
`Post_Absolute_Pointer_Message` for mouse packets.

**Owner's decision 2026-11-10: not in the graphics driver.** It is a
separate, small dynamic VxD, built with the same toolchain as
nv50core.vxd (`vxd/vmm9x.h` for the DDB and DIOCParams, Open Watcom, the
win_vxd link and `tools/gen/w9xfix.py`), shipped only with the test tools
(`install/out/bench/`, the bare-metal kit's `BENCH\`), never installed
with the driver. nv50core.vxd and `core/include/nv50core/api.h` know
nothing of it; its interface is `tools/win98/nvinput/nvinput.h`
(DeviceIoControl codes `0x4E49000x`: INFO, KEYS, MOUSE, LOG).

**Loading.** nvagent loads it on the first request that wants the VxD
path: `CreateFile("\\\\.\\<dir>\\NVINPUT.VXD", 0, 0, NULL, OPEN_EXISTING,
FILE_FLAG_DELETE_ON_CLOSE, NULL)` with `<dir>` the agent's own directory,
else `C:\NVAGENT\` (where `/install` copies it). Its DDB has
`Undefined_Device_ID`: a device id serves other VxDs that call its
services and the INT 2Fh AX=1684h API entry, neither of which exists
here, and a made-up id could collide with a third-party VxD's and make
VMM refuse one of the two. The handle stays open across connections and
is closed (VXDLDR unloads the VxD) after 10 minutes without use (but not
once a mouse packet went through), on `nvremote input unload`, and when
the agent exits. Not after every request, and not by itself after mouse
packets: VMOUSE may keep the `MOUSE_INSTANCE` pointer it was handed (it
points into the VxD), and an unload under it would be a page fault in
ring 0 later (VM test 8 checks; until then an unattended unload would
crash at a random later moment). Keys and buttons still held through the
VxD are released through it before it is closed; a key is released the
way it was pressed, whatever path the release asks for.

**Logging.** Every service call is logged twice by the VxD: before the
call to port 0xE9 only (when QEMU's debugcon answers there, the test
nv50core.vxd's log.c makes: on a PC the port reads 0xFF and nothing is
written), so that if the call crashes the VM the last line on the host
(`$VM_DIR/debugcon.log`) names it with its registers; after the call, with
what came back, to port 0xE9 and into a 4 KB ring that nvagent empties
with LOG after every request into `C:\NVAGENT.LOG` (lines `nvinput:
[ms] ...`). Nothing goes to COM1, which is nv50core.vxd's (and on a PC
Windows' serial driver's); `Out_Debug_String` does nothing in the retail
VMM. The load writes its probe results the same way.

### The conventions assumed, and how each is guarded

Sources: `tools/win98/nvinput/SOURCES.md` (RBIL for numbers, the Windows
3.1 and 95 DDK references for registers). None was seen working before
the VM tests below. Common to all calls: the wrapper saves every register
(`pushad`/`popad`), so a service that changes more than documented
cannot corrupt the VxD's; it loads every register either convention
names and zeroes the rest; it reads back only the carry flag (and ECX for
Force_Keys); requests are validated before anything is called; the
buffers handed to the services are the VxD's static ones, not the
caller's.

| Service | Assumed | Guard | VM test |
| --- | --- | --- | --- |
| service 0 (Get_Version) of VKD (000Dh) and VMD (000Ch) | carry when the device is not loaded, else EAX = version | only called at load; carry disables that device's requests (ERROR_NOT_SUPPORTED) | 1 |
| VMM 013Fh `VMM_GetDDBList` | EAX = first DDB, list linked through DDB_Next, 0 at the end | the head must be VMM's own DDB (id 1, name "VMM", at C0000000 or above), else no walk and every request refused; every link at C0000000 or above, at most 1024 steps, interrupts off during the walk; a device not found disables its requests | 1 |
| a device's service count (DDB +34h) | the number of services in its table | a service is only called when its number is below the count: no "invalid VxD service" crash on a Windows without it (Post_Absolute_Pointer_Message is "the last service for Windows 95 SP1") | 1 |
| VKD 0007h `VKD_Force_Keys` | ESI = set-1 scan codes, ECX = count; carry = buffer full, ECX = codes not taken; keys go to the focus VM. EBX = system VM handle is passed too (the earlier recollection had it) | 1..16 bytes, no 00/FF, no prefix as the last byte; on carry the agent resends the rest 20 ms later (up to 2 s); an ECX above the count is treated as "none taken" | 2, 3, 4 |
| VMD 0003h `VMD_Post_Pointer_Message` | ESI = dx, EDI = dy (mickeys), AL = buttons, EDX = MOUSE_INSTANCE (Win95 DDK) | dx, dy within ±4096; EDX points at a zeroed 64-byte block of the VxD (the documented structure is 40 bytes), so whatever VMOUSE reads is in bounds and says "no flags, no callbacks" | 5, 6, 8 |
| AL button bits | bit 5 left (button 1), bit 3 right (button 2), bit 4 middle (button 3) (Win95 DDK, two pages agree) | `nvremote vxdraw rel 0 0 AL` sends any byte as it is, to find the right bits without a rebuild | 6 |
| VMD 000Bh `VMD_Post_Absolute_Pointer_Message` | ESI = x, EDI = y on 0..65535 like Mouse_Event's SF_ABSOLUTE, AL = buttons, only from the system VM (an ioctl runs there). KB Q139292: Win95's did not call USER's Mouse_Event correctly | x, y within 0..65535; EDX = the same zeroed block; the agent checks where the cursor landed and logs (and with `click`/`move` corrects with SetCursorPos) | 5 |

The calls are made from the W32_DEVICEIOCONTROL context (the agent's
thread, ring 0, system VM, interrupts enabled), not from an interrupt
handler as the hardware's are. If a service turns out to need interrupt
time, the VM shows it (tests 2 and 5); the next step would then be a flag
that calls it with interrupts off.

### Verbs

`keys`, `keydown`, `keyup`, `type`, `click`, `move`, `rmove`, `down`, `up`
take `--vxd` (through nvinput.vxd) or `--user` (through
keybd_event/mouse_event) anywhere among their arguments; `--input vxd` (or
`$NVAGENT_INPUT=vxd`) before the verb makes the VxD the default for one
command line, and the agent's `/vxdinput` for every client.
`input [status|load|unload]` shows, loads or unloads the VxD; `vxdraw
rel|abs X Y AL` sends one raw VMOUSE packet. `wheel` always uses
mouse_event.

### VM test plan (in this order)

Setup: `make win98 && make deploy`; VM with `VM_AGENT_PORT=9898
tools/vm/run-win98.sh std`; in the guest `D:\BENCH\NVAGENT.EXE /allow
10.0.2.2` (NVINPUT.VXD and INPUTTEST.EXE are in `D:\BENCH` next to it).
`R="tools/remote/nvremote.py --host 127.0.0.1"`; the agent's log is `$R
log 60`, the VxD's pre-call lines are in `$VM_DIR/debugcon.log` (`grep
nvinput:`). If the VM dies: the last `nvinput:` line in debugcon.log is
the call that killed it.

1. **Load and unload.** `$R input status`: `nvinput.vxd: not loaded; file
   D:\BENCH\NVINPUT.VXD`. `$R input load`: `services: keys yes, mouse
   relative yes, absolute yes`, VKD and VMD versions and service counts
   (expected: VKD at least 8 services, VMD at least 12). Agent log:
   `nvinput: loading \\.\D:\BENCH\NVINPUT.VXD`, then the VxD's lines
   `nvinput.vxd 1.0: dynamic load, interface 1, sys VM ...`, `VKD
   Get_Version: EAX ...`, `VMD Get_Version: EAX ...`, `VMM_GetDDBList:
   first DDB c...`, `DDB list: N device(s)`, `VKD: DDB at c..., name
   "VKD", ...`, `VMD: DDB at ..., name "..."`, `ready: keys yes, mouse
   relative yes, mouse absolute yes`, and `nvinput: loaded: ...`. `$R input
   unload`: `not loaded`; debugcon.log: `unloading after 0 service
   call(s)`. Load again: the same lines (a dynamic reload works). A `NO`
   in `ready:` with `no DDB with that id` or `carry (not loaded)` means
   that convention is wrong; the VxD is still safe to use for the rest.
2. **Notepad through the VxD.** `$R run notepad.exe; $R focus Notepad;
   $R type --vxd 'Hello, World! 123\n'`: the text appears exactly
   (capitals through Shift's 2A/AA). Agent log per character two lines
   like `#5 VKD_Force_Keys 2a 23 -> CF 0, ECX 0` and `#6 VKD_Force_Keys a3
   aa -> CF 0, ECX 0`; debugcon.log has the matching `#5 VKD_Force_Keys
   ESI=c... ECX=2: 2a 23` before each. `CF 1` lines are the buffer
   filling (the agent resends; the text must still be complete).
3. **Ctrl+Alt+Del below USER.** `$R keys --user ctrl-alt-delete`: no
   dialog (expected). `$R keys --vxd ctrl-alt-delete`: the Close Program
   dialog appears (`$R shot /tmp/cad.png`, or `tools/vm/vmctl.py shot`);
   `$R keys --vxd esc` closes it. This proves the scan codes enter at VKD.
4. **What DirectInput sees.** `$R run 'D:\BENCH\INPUTTEST.EXE 90'; $R
   focus inputtest`, then `$R keys --user a`, `$R keys --vxd b`, `$R keys
   --vxd up`, `$R rmove --user 40 0`, `$R rmove --vxd 40 0`, `$R click
   --vxd 100 100`; then `$R get 'C:\INPUTTEST.LOG' /tmp/inputtest.log`
   (the lines are also in debugcon.log). Expected: `dinput keyboard:
   acquired`, `dinput mouse: acquired`; for `a` (keybd_event) no `dinput
   key` line (a `WM_KEYDOWN vk 41 scan 1e` may appear); for `b` `dinput
   key 30 down` and `dinput key 30 up`; for `up` `dinput key c8 down (scan
   e0 48 ...)`; for the user rmove no `dinput mouse` line; for the VxD
   rmove `dinput mouse dx N dy 0` (N about 40, Windows' speed setting
   does not apply to DirectInput); for the click `dinput mouse button 0
   down` / `up`. The summary line counts them.
5. **Mouse landing.** `$R run 'D:\BENCH\INPUTTEST.EXE 60 /mouse nonex'`
   (the cursor stays visible) or the bare desktop: `$R move --vxd 100
   100` prints `100 100`, and the agent log has no `landed at` line;
   repeat for the four corners of the screen (`screensize` gives the size:
   0 0, W-1 0, 0 H-1, W-1 H-1). A `landed at X,Y; SetCursorPos` line means
   VMOUSE scales absolute positions differently (note the pairs) or Q139292
   still applies; `$R rmove --vxd 20 0` moves right by 20 or more
   (acceleration), and `$R rmove --vxd 0 20` must move *down* like
   `rmove --user 0 20` (the Y sign of VMOUSE's mickeys is not documented
   in what we have; inverted means nvinput.c negates EDI).
6. **Buttons.** `$R click --vxd X Y` on the Start button opens the Start
   menu; `click --vxd X Y right` on the desktop opens its context menu.
   If not: `$R vxdraw rel 0 0 0x20` then `$R vxdraw rel 0 0 0` (and the
   same with 0x01, 0x02, 0x04, 0x08, 0x10, 0x40) with inputtest running
   shows which bit is which button (`dinput mouse button N down`); the
   table above and `VMD_B1..3` in nvinput.c are then corrected.
7. **A DirectInput game.** Start Motorhead (`$R run --nofocus ...` from
   its directory), wait for the menu, check with the capture card
   (`tools/vm/capshot.py`): `$R keys --user down` does not move the menu
   selection, `$R keys --vxd down` does, `$R keys --vxd ret` selects.
   Then `$R run --nofocus regedit.exe`: the game keeps the foreground
   (`$R windows` shows `*` on the game's window; the agent log may say
   `--nofocus: ... took the foreground; back to ...`). `$R kill PID`
   (`$R ps` for the pid): `closed: WM_CLOSE to 1 window(s), exited with
   0`, or `terminated ...` with `display: was 640x480 16 bpp; the
   desktop's 1024x768 32 bpp restored (... ok)`; then the game starts
   again without hanging.
8. **Unload after mouse use.** After tests 5 to 7: `$R input unload`, then
   move the VM's own mouse (the host's, through QEMU) over the desktop and
   type on the VM keyboard for half a minute: no crash, no stuck keys or
   buttons. (A crash here means VMOUSE kept the MOUSE_INSTANCE pointer:
   keep the VxD loaded, never unload it while Windows runs.)

Only then on the bench PC. Fill the VM column of `SOURCES.md` from the
log lines, with the date.

Security: on Win9x any ring-3 program can already call keybd_event, and
any one can load a VxD; nvinput.vxd gives a local program nothing it
could not do, and the agent's token guards the network side as before.
It does make the agent's input reach DOS boxes and full-screen games.
