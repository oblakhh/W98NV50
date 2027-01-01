# tools/dos: DOS programs for the card

Here you find small DOS programs, built with Open Watcom, that look at the PCI bus and
at what DOS programs and games meet on the card: in plain DOS before
Windows, and in a full-screen DOS box under the driver. They are in the
bare-metal kit's `BENCH\` (INSTALL.md sections 2 and 9, `PCISET` is built but not in the kit) and
write their answers to the screen, to a log file on C: and, step by
step, to port 0xE9 (QEMU's debugcon in the VM, so the last step before a
crash is on the host). `NV50INFO`, the card-information program for the
owner of a card we do not have, is in the kit's `CARDINFO\` and writes
its package instead of a log. How they are used:
[docs/tools.md](../../docs/tools.md).

Each directory's `build.sh` writes into `build/dos/<name>/` (Open Watcom
at `/opt/watcom` or `$WATCOM`). `make baremetal` runs them.

| Program | What | Kind |
| --- | --- | --- |
| `pcidump/` (`PCIDUMP.EXE`, `PCISET.EXE`) | `PCIDUMP`: every PCI function's IDs, BARs, IRQ line and pin, the bridges' bus numbers and I/O/memory windows, 256 bytes of the LPC bridge, every bridge and every card, the LPC PIRQ routing, the `$PIR` table with its checksum and INT 1Ah B10Eh. Writes nothing. `PCISET BB:DD.F REG.W VALUE`: single register writes with read-back. The address map changes with the cards in the slots, so ranges for `PCISET` come from a dump of the same configuration | 16-bit DOS |
| `vgatest/` (`VGATEST.EXE`) | `VGATEST [seconds] [13]`: colour bars in mode 13h, then in VBE 0101h (640x480x256, banked through 4F05h), then the starting mode again. The INT 10h answers to the screen and `C:\VGATEST.LOG`. The drawing builds its far pointers per row: one build through Open Watcom's `-ox` trashed the DOS box's memory (2026-11-15, the compiler finding is written up in `issues/`) | 16-bit DOS |
| `lfbtest/` (`LFBTEST.EXE`, `DOS32A.TXT`, `selftest.sh`) | `LFBTEST [seconds] [mode]`: VBE 4F00h/4F01h for a 640x480 mode with the linear framebuffer (32, else 24, else 8 bpp, or the hex `mode` given, which may be 15 or 16 bpp too), the card's BAR1/BAR3 from the PCI BIOS (PhysBasePtr lies at BAR3 + 16 MiB on the GTS 250), 4F02h with bit 14, DPMI 0800h on PhysBasePtr, colour bars in a white frame through that mapping (8 bars: red, green, blue, yellow, cyan, magenta, grey, black, at 8 bpp VGATEST's 15), read back, held `seconds` (default 5), mode 3 again. The rest is below the table | 32-bit DOS, DOS/32A bound in |
| `vbepace/` (`VBEPACE.EXE`, `DOS32A.TXT`, `selftest.sh`) | `VBEPACE [seconds] [phases] [mode]`: what a DOS game's timing and page flips meet, measured inside the DOS program with the time-stamp counter. The rest is below the table | 32-bit DOS, DOS/32A bound in |
| `nv50info/` (`NV50INFO.EXE`, `DOS32A.TXT`, `selftest.sh`) | `NV50INFO [/DEV bb:dd.f] [/Q] [/WIN] [switches]`: the card-information package of [tools/cardinfo/README.md](../cardinfo/README.md) in plain DOS, the DOS backend of its report code. The rest is below the table | 32-bit DOS, DOS/32A bound in |

**The rows in detail** (the rows above that say so):

- **`lfbtest/` (`LFBTEST.EXE`, `DOS32A.TXT`, `selftest.sh`)**:
  `C:\LFBTEST.LOG` (appended before the way back too). The check of BAR3's
  VBE alias (`docs/hw/display.md` "Framebuffer address"): with the alias
  the bars show in a full-screen DOS box under the driver, without it the
  screen stays black
- **`mirrormap/mirrormap.py`** writes a level for Duke Nukem 3D with a
  mirror in front of the player, as wide as you ask. It runs on the host.
- **`vbepace/` (`VBEPACE.EXE`, `DOS32A.TXT`, `selftest.sh`)**: `h` a loop
  whose gaps are the stretches the program did not run, `t` the same under
  a 120 Hz timer (PIT and INT 8 as Build-engine games set them: the ticks'
  intervals, late and made-up ticks), `v` the VBE mode (800x600x8 with a
  linear framebuffer, or the hex `mode`) and port 3DAh's retrace period
  and length, then page flips through a ring of up to 7 pages with the
  timer running: `w` 4F07h BL=80h, `n` the program's own wait and BL=00h,
  `f` BL=00h unsynchronised, `p` the protected-mode interface (4F0Ah), `c`
  the VGA's CR0C/CR0D alone through the ports once a retrace (for the
  driver's trap of the display start), `m` the linear framebuffer's speed
  (a page filled a byte at a time in columns and rows: ns a byte), `d` a
  bar drawn into the page on show, `g` the same with 2560 bytes a line and `G` with 5120,
  `x` pages drawn whole in columns in one colour a frame, then shown (a
  picture with two colours is a wrong frame), each
  call's length and the flips' intervals as histograms. The pages carry a
  white band over their last tenth, so `tools/capture/capwatch.py` counts
  frames shown from a wrong start. The phases run in the order given
  (`vhtwnfp` runs the loops full screen). Report to the screen and
  `C:\VBEPACE.LOG`. Puts the PIT and INT 8 back
- **`nv50info/` (`NV50INFO.EXE`, `DOS32A.TXT`, `selftest.sh`)**: finds
  every NVIDIA display function through the PCI BIOS (or the one
  `/DEV` names), maps BAR0 with DPMI 0800h, asks the VBE BIOS (4F00h,
  4F01h on every mode, 4F03h) and writes `NV50INFO\` and `NV50INFO.ZIP`
  beside itself, a second card's as `NV50INF2`, after a check for 2 MiB
  free a card. Without a switch it reads the card and, as the POST
  leaves the ROM shadow on, clears it for the PROM read and puts it
  back (two configuration writes, read back after). It analyses the
  VBIOS image on the spot into `BIOS.TXT` and keeps the image out of
  the ZIP, in `NV50INFO\FIRMWARE\` (`tools/cardinfo/README.md` "What
  the package holds"). It refuses a Windows DOS box with a sentence on
  how to reach MS-DOS mode (exit 3). `/WIN` goes on there for our
  tests: no PROM read and no write, and the usage text does not show
  it. `/Q` never waits for a key, `/?` shows the usage. Exit codes: 0 the package is written, 2 a wrong argument,
  3 Windows, 4 no PCI BIOS or no card, 5 the disk, 6 DPMI or memory.
  `/ANY` with `/DEV` reads a display function of any maker: the
  self-test's QEMU VGA, whose BOOT0 stops the walk after one read.
  In the VM: start it with the startup menu's "Command prompt only"
  (`docs/testing.md` 3.2.18). After Windows' "Restart in MS-DOS mode"
  it hangs before its first line, in DOS/32A's FPU probe
  (`docs/ddi/runtime.md` section 13)

**The 32-bit programs bind the DOS/32 Advanced DOS Extender** into the
executable (`wcl386 -bt=dos -l=dos32a`: the extender is the stub, no
second file to ship), with its license next to them as `DOS32A.TXT` (its
acknowledgment is in the Licenses part of the root README, the kit's
`README.TXT`). With DOS/4GW a separate
`DOS4GW.EXE` would have to ship next to each program, and its DOS box
would need a fixed DPMI memory size on a PC with a lot of RAM
(`docs/software.md` "Duke Nukem 3D in a full-screen DOS box"). The bound
DOS/32A runs with the DOS box's defaults.

**Self-tests.** `lfbtest/selftest.sh`, `vbepace/selftest.sh` and
`nv50info/selftest.sh` run the program under FreeDOS in a throwaway
QEMU with QEMU's own VGA (no card, no Windows VM): they test the
program, not the numbers. LFBTEST's draws 0142h (640x480x32), 0101h and 0111h
(16 bpp), reads them back and refuses a bad mode. NV50INFO's ends
with the exit codes 0 4 2 0 4 for `/?`, no card, a wrong argument,
QEMU's VGA with `/ANY` and an empty `/DEV`, no image in its ZIP, the
C0000h copy and `README.TXT` in `NV50INFO\FIRMWARE\`, and `check`
reads its ZIP as "out of scope: not an NVIDIA card (vendor 1234)"
(2026-12-14).
