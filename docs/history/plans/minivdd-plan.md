# The mini-VDD: the second screen and the page flips of a full-screen DOS box

Written 2026-11-19 (the owner's decision of that day). It replaces the
unbuilt plan in `modeset-plan.md` ("DOS boxes on bare metal: the mini-VDD
plan", 2026-11-08). Facts found on the way are in `docs/ddi/runtime.md`
section 13 and `docs/hw/display.md` "Release and DOS boxes"; this file
keeps the design, the steps and their status.

## 1. The two defects

Both were found on the test PC on 2026-11-18 (`docs/hw/display.md`
"Release and DOS boxes", `docs/compat.md` "Duke Nukem 3D").

- **(a) The second screen.** In a full-screen DOS box the VBIOS's mode
  set programs head 0 and attaches the output it lit at POST (port 1's)
  to it. The second screen's output stays where the driver had it. With
  port 1 the primary that is head 1, which keeps scanning the desktop's
  surface: the second screen does not show the DOS program. The driver's
  release came 0.1 to 0.4 s after the VBIOS had taken the engine and
  could push nothing.
- **(b) A frame from a wrong display start.** The VBIOS writes the
  display start as three byte registers (CR0C, CR0D, then CR35); the
  display takes whatever they hold when its line counter reaches the
  picture's height. About one unsynchronised flip in 4000 shows a frame
  from a mixed address.

## 2. What a mini-VDD is here

Windows' VDD (VxD 000Ah) loads the VxD the display's registry key names
(`HKR,DEFAULT,minivdd`, `drv16/nv50.inf`) with `Sys_Dynamic_Device_Init`
while Windows starts, and offers it a table of entry points
(`VDD_Get_Mini_Dispatch_Table`, service 0Eh: EDI = the table, ECX = its
entries, 62 in Windows 98 SE). The VDD calls an entry that is not 0
around what it does to the display, with EBX = the VM and EBP = its
client registers. nv50core.vxd has been loaded this way since phase 2
and registered nothing. No second binary is needed and the INF does not
change: the mini-VDD is `vxd/minivdd.c` in nv50core.vxd.

The interface is not in the repository (the DDK is not). Function
numbers are taken as interface facts from vmdisp9x's `vxd_vdd.h`
(reference only, `vxd/SOURCES.md`), service numbers from RBIL; what each
call means is taken from what the VDD does in the VM, logged by the
functions themselves (section 5).

## 3. Design

### 3.1 Registration and the switches

- At `Init_Complete` (control message 02, which only a boot load gets):
  `VDD_Get_Version`, `VDD_Get_Mini_Dispatch_Table`, the entries served
  written into the table. A VxD loaded by a tool beside another display
  driver gets no `Init_Complete` and registers nothing.
- **The switches**, DWORDs under `HKLM\Software\nvlegacy\nv50`:
  - `MiniVDD`: 1 (default) the functions are registered; 0 nothing is
    registered and nothing below runs: the driver as it was before. Read
    at `Init_Complete` (a restart applies it).
  - `DosSecond`: a second screen in a full-screen DOS box: 1 (default)
    its output onto head 0 before the VBIOS's mode set, 0 head 1 off.
  - `DosFlip`: 1 (default) the display start of a DOS program in a VBE
    mode is written as one (3.3), 0 not.
  - `DosRetrace`: 1 (default) the retrace bit lasts 15 lines in such a
    program (3.4), 0 as the VBIOS set it. Needs `DosFlip`.
  `DosSecond`, `DosFlip` and `DosRetrace` are read again at every
  MODE_SET (a DOS box round trip or a settings change applies them).
  The kit has `MINIVDD0.REG`,
  `MINIVDD1.REG` (the defaults), `DOSFLIP0.REG` and `DOSRETR0.REG`; the
  VM `tools/vm/nvreg.sh`.
- **Fallback**: nv50.drv's `SwitchToBgnd` release stays. When the VxD
  has released already it answers at once ("released already"); when the
  mini-VDD is off or its call did not come it does what it always did.

### 3.2 (a) PRE_HIRES_TO_VGA

The VDD calls function 4 before it lets the DOS VM's INT 10h set the
mode (section 5). The call, when the native display is up and no request
of the driver is being served:

1. `nv50_screen_lost`: OpenGL's swaps stop before the VBIOS draws.
2. `nv50_mode_release(SWITCH, LEAVE)`. A release for a DOS box that
   comes while the engine is still the driver's prepares the second
   screen first (`nv50_native_dos_prepare`, `nv50_core.dos_second` =
   `DosSecond`): one `nv50_disp_set_heads` with head 0 as it is plus the
   second screen's outputs and head 1 off. The VBIOS then finds what it
   finds with port 2 the primary, where both screens showed the DOS
   box: the output is on head 0 already. Not done, and head 1 turned
   off instead, when the second screen is digital and head 0's pixel
   clock is above a single TMDS link's 165 MHz, when the fold fails, or
   with `DosSecond` 0. Then the cursor is parked and the engine made
   quiet and marked released.
3. The supervisor tick is stopped.

The preparation is in the release, not in the call, because the VDD's
order differs when a VBE program comes back from the background:
nv50.drv's `SwitchToBgnd` release comes first there (section 5).

The way back needs nothing: PRE_VGA_TO_HIRES, nv50.drv's
`RestoreDesktopMode` (the re-take with both heads), POST_VGA_TO_HIRES.

nouveau never drives two output resources from one head
(`possible_clones` 0), so there is no dump to diff the fold against; the
method stream is the driver's own clone case of `nv50_disp_set_heads`
(the blind port drives DAC and SOR of one connector from head 0), and
the supervisor's per-OR handling is nouveau's.

### 3.3 (b) The display start written as one

The VBIOS's code runs in the DOS VM (INT 10h 4F07h in V86 mode, or the
protected-mode interface's copy of it in the program), so the only way
in is the I/O trap of ports 3D4h/3D5h.

- The VDD owns those ports' trap handler and calls the mini-VDD's
  VIRTUALIZE_CRTC_OUT (17) for every trapped write to 3D5h (AL = the
  data, ECX = the index; carry back = done) and VIRTUALIZE_CRTC_IN (16)
  for the reads it would answer from its copy (`docs/ddi/runtime.md`
  section 13). `VDD_Takeover_VGA_Port` is not used: it hands out the
  VDD's internal routines, whose inputs are flags and EDI.
- The VDD does not trap a full-screen VM's CRTC ports. The trap is
  switched on (`Enable_Local_Trapping`, 3D4h and 3D5h) for a VM when
  VESA_CALL_POST_PROCESSING (47) reports a successful 4F02h with a mode
  from 100h while that VM owns the CRTC, and off again at its next
  AH=00h mode set (PRE_INT_10_MODE_SET, 48). VGA and text programs are
  never trapped by this. The traps are switched on again whenever the
  VDD announces it set them (ENABLE_TRAPS, DISABLE_TRAPS,
  RESTORE_REGISTERS, POST_HIRES_SAVE_RESTORE).
- In that VM, while it owns the CRTC: a write to CR0C or CR0D is held;
  the write to CR35 writes all three with interrupts off through the
  engine's mirror of the CRTC (two dword stores, 0x61940c and 0x619434,
  read back), after a look at head 0's line counter (not on the two
  lines before the picture's height or the blank's first line: where the
  display takes the start is measured for unscaled rasters only, so the
  stores must be close together everywhere); every other CRTC register is
  written at once, and read from the hardware. Held bytes wait for CR35
  however long the VM is off the CPU: only when the VM has run 30 ms of
  its own time (`Get_VM_Exec_Time`) without writing CR35 does a time-out
  write them, and after three of those in a row with no CR35 between
  the VM's low bytes are written at once; CR35 after the low bytes three
  times in a row takes it back. (The first rule, one 2 ms time-out by
  the clock, switched the protection off for a whole session of Duke
  Nukem 3D on the test PC: section 5b.)

### 3.4 A longer retrace bit (`DosRetrace`)

A program that waits for the retrace polls bit 3 of port 3DAh, 105 us
long in the VBIOS's raster; Windows takes the DOS VM off the CPU for 100
to 250 us about 70 times a second, so about one wait in 500 misses the
bit and the frame is shown twice. The bit is the VGA CRTC's: it starts
on CR10's line and ends when the line counter's low four bits equal
CR11's; the head's raster does not follow those registers. When a DOS VM
has set a VBE mode the driver sets CR11's end 15 lines after the start
and puts the VM's value back when the trap of 3.3 ends. Nothing is
trapped for it. (The first version answered port 3DAh's reads from a
trap: section 5c.)

Serving INT 10h 4F07h in the driver was the other idea (the BIOS's own
wait takes two frames a call). Not built: Duke Nukem 3D, the program
the pacing was seen in, does not call it (section 5b), a hook of the
interrupt does not reach the protected-mode interface's copy of the
routine, and a wait for the display inside ring 0 would hold up the
game's timer interrupts.

## 4. Steps

| Step | What | Status |
| --- | --- | --- |
| 1 | Register, log every call with the engine's state | done 2026-11-19 (VM) |
| 2 | PRE_HIRES_TO_VGA: screen lost, the second screen, the release; the switches | done 2026-11-19 (VM; `make test` `test_dos_prepare`) |
| 3 | VM: round trips with and without a second screen (`RescanTest`), a VBE program to the background and back, `MiniVDD` 0, the gates | done 2026-11-19 |
| 4 | The port trap: the VBIOS's write order, the cost with `VBEPACE` | done 2026-11-19 (VM) |
| 5 | The decision on (b) | built, on by default (section 5a) |
| 6 | Docs, the kit, the owner's tests on the test PC | first run 2026-11-19 (section 5b); the next steps are `docs/open-points.md` section 1 |
| 7 | The give-up rule by the VM's own time; the flips' figures in the log | done 2026-11-19 (VM, `VBEPACE` phase `c`) |
| 8 | The longer retrace bit (`DosRetrace`): a trap of port 3DAh, then CR11 | done 2026-11-19 (VM) |
| 9 | The commit through the CRTC's mirror; `DosFlipTest`; the starts by value in the log | done 2026-11-19 (VM) |
| 10 | `LfbWC`: write-combining for the VBE modes' framebuffer | MTRR.VXD (refused in the VM and on the test PC), then PAT: done 2026-11-19 (VM, `VBEPACE` phase `m`) |

## 5. What the VDD does (VM, card B, no screen connected, 2026-11-19)

Windows 98 SE's VDD (version 4.00) returns a table of 62 entries, all
0. The calls in their order for each kind of switch, the VDD's CRTC
port routines and what a trap costs are in `docs/ddi/runtime.md`
section 13. What decided the design:

- PRE_HIRES_TO_VGA comes with the engine still the driver's (0x6194e8
  `0`, 0x610200 `2d0b001b`), the VBIOS's mode set is done 150 to 170 ms
  later (POST_HIRES_TO_VGA: `803`, `0d07001b`), nv50.drv's MODE_RELEASE
  about 30 ms after that. It was never seen without a switch of the
  display following (a windowed prompt's mode sets bring
  PRE_INT_10_MODE_SET only).
- When a VBE program comes back from the background nv50.drv's
  `SwitchToBgnd` comes before PRE_HIRES_TO_VGA.
- Every VBE call of any VM ends in VESA_CALL_POST_PROCESSING with the
  function and, for 4F02h, the mode.
- The VBIOS writes CR0C, CR0D, then CR35, among 19 register writes a
  call (`docs/hw/display.md` "Display start (VGA CRTC)").

## 5a. The port trap's cost and the decision

Measured with `VBEPACE` in the VM's full-screen DOS box (mode 0103h,
card B), `DosFlip` 1 against 0:

| | `DosFlip` 0 | `DosFlip` 1 |
| --- | --- | --- |
| a 3D4h write and a 3D5h read (phase v) | 20.6 us | 21.4 to 21.7 us |
| 4F07h BL=00h, unsynchronised (phase f) | 1.12 ms, 894 a second | 1.64 to 1.67 ms, 600 a second |
| 4F07h BL=00h after the program's wait (phase n) | 1.16 ms, 59 a second | 1.69 to 1.77 ms, 59 a second |
| the protected-mode interface, BL=80h (phase p) | 16.7 ms, 59 a second | 16.8 to 17.0 ms, 59 a second |

In the VM every VGA port access is an exit to QEMU (10 us), and the
trap turns the VBIOS's 19 register writes a call into 19 more port
writes (the index again before each data byte): the 0.5 ms a call are
those. The trap itself is the first row: 0.5 us an access. On a PC a
port write takes about a microsecond, a call has about 60 trapped
accesses: 30 to 60 us on the 130 us measured there on 2026-11-18. A game
that flips 60 times a second pays under 0.5 % of the CPU; one that does
not wait for the retrace still flips thousands of times a second. The
flips that wait for the retrace keep their rate.

**Decision**: built and on by default. The cost is small against what a
DOS game does in a frame, it is confined to DOS programs in VBE modes,
and `DosFlip` 0 removes it. What the VM cannot show is the screen: the
count of frames from a wrong start with it on and off, and the cost on
a PC, are the owner's steps on the test PC (`docs/open-points.md`
section 1).

## 5b. The test PC, 2026-11-19, and what followed

The build of d6fa1bf with port 2 the primary, Duke Nukem 3D for 7.7
minutes, the owner at the screens (`docs/hw/display.md` "Release and
DOS boxes" has the figures):

- (a) the game on both screens; the fold and the VBIOS's mode set left
  both SORs on head 0; the way back set both heads. Port 1 the primary
  (the arrangement that failed before) is still to run.
- (b) one time-out 4.6 s into the game, while it loaded, and the trap
  passed every later write through: the wrong frames as before. Fixed
  as in 3.3.
- The game flips through the protected-mode interface (no 4F07h call in
  the VDD's count; eight writes a flip, 52 flips a second). The owner
  found the pacing "very noticeable"; VMM's time-outs were punctual all
  through the play.
- In the VM the card's retrace bit was then found on the take line
  (lines 599 to 605 of 628), and 3.4 built: late flips 54 and 54
  without, 22 and 17 with, of about 3590 (`VBEPACE 30 vnp`).

The log lines added for the next run say what the game does: where in
the raster each start is written, the time from one start to the next,
INT 10h 4F07h calls by BL, the longest wait for CR35, the lines of the
card's own retrace bit.

## 5c. The test PC's second run, and what followed

The build of c485aee, Duke Nukem 3D with `DosRetrace` 1 and 0, either
port the primary (`docs/hw/display.md` "Release and DOS boxes",
`docs/compat.md`):

- (a) works with port 1 the primary too.
- The starts: 20806 written as one, 0 late; all pages. A whole wrong
  picture still flashed now and then. The commit was six port writes
  with a guard at a line that is not established for this raster; it is
  two stores into the mirror now, and `DosFlipTest` finds the line.
- The trap of port 3DAh took 82000 reads a second and made the sound
  late: replaced by CR11.
- 29 % of the game's frames took two. The VBE modes' linear framebuffer
  is BAR3's upper half and uncached (40 ns a byte in the VM): `LfbWC`
  asks MTRR.VXD for write-combining over it at the load
  (`core/os/win9x_vxd.c`), with the CPU's MTRRs logged. Not the
  mini-VDD's, and not switched by `MiniVDD`.

None of the three is seen on a screen yet; the steps are in
`docs/open-points.md` section 1.

## 5d. The test PC's third run, and what followed

The build of a9ba788: no wrong picture any more (the mirror commit), the
pace much improved (the owner), the retrace bit by CR11 without a trap.
MTRR.VXD refused the framebuffer's range (the firmware's uncached range
lies over it), so the frames' split stayed. `LfbWC` now falls back to
PAT on the VxD's mapping of BAR3's upper half, which is the DOS
program's mapping too; in the VM rows are fifty times faster, columns
are not (`docs/hw/display.md`). What is left for a game that draws in
columns is a framebuffer in ordinary memory, copied at the flip
(`docs/open-points.md` section 2): a design of its own.

## 6. Risks

- **The hook runs a mode set in ring 0 at the VDD's call.** Its waits
  are the mode set's own (each with its limit and its log lines, rule
  7); a fold that fails falls back to head 1 off, and a release that
  fails leaves what the VBIOS found before this plan.
- **A PRE_HIRES_TO_VGA that no switch follows** would leave the desktop
  released. Not seen (section 5: it comes only with a real switch);
  nv50.drv sets the mode again at the next `SwitchToFgnd` or settings
  change.
- **The call arriving inside a request of ours** (a fault's blue screen
  while the VxD works): the hook does nothing then but say so.
- **What the VBIOS does with the folded output cannot be seen in the VM**
  (no sink): there it detaches an output nothing is connected to
  (`docs/hw/display.md` "Release and DOS boxes"). The test PC's two
  screens are the test (section 8).
- **The port trap** changes what a DOS program's I/O costs and depends
  on the VBIOS writing CR35 last (both cards' VBIOSes do); a program
  that writes the low registers alone is detected (its first three
  starts 30 ms late, then written at once).
- **The longer retrace bit** is a write to CR11 in a VBE mode; the head's
  raster did not change with it in the VM, the screen's sync on a PC is
  not looked at yet. A program that measures the retrace's length sees
  15 lines. `DosRetrace` 0 removes it.
- **Write-combining over the VBE framebuffer** is MTRR.VXD's doing where
  it accepts the range, else the PAT bit in 4096 PTEs of the VxD's BAR3
  mapping (each checked to map the expected page first); a DOS program that reads its framebuffer back
  reads as slowly as before. `LfbWC` 0 removes it.
- **The driver now runs in every DOS box switch.** `MiniVDD` 0 takes it
  out again.

## 7. Rollback

`MiniVDD` = 0 (the kit's `MINIVDD0.REG`, or `tools/vm/nvreg.sh MiniVDD
0`) and a restart: nothing is registered, and the release's second-screen
setting stays at its old "head 1 off". In the source:
`vxd_minivdd_register` is the only entry that changes what the VDD does.

## 8. Tests

- `make test`: `core/tests/test_native.c` `test_dos_prepare` (the fold,
  the dark setting, the release that does it itself, a release that
  finds the display released, the VBIOS there first).
- VM (2026-11-19): `DOSBOX_PICTURE=0 tools/vm/dosbox-rt.sh` with and
  without the made-up second screen (`RescanTest` 1), `VBEPACE` with
  `DosFlip` 1 and 0, a VBE program sent to the background and brought
  back, `MiniVDD` 0, the six gates.
- The test PC (two screens): `docs/open-points.md` section 1.

## 9. A fresh install

Nothing new: the INF named nv50core.vxd as the mini-VDD before, the
switches have defaults and no registry value is needed. The kit gains
three `.REG` files.
