# The display: outputs, the VBE path and native modesetting

Here you find how the graphics card's display side behaves, as
measured on the GTS 250: the connectors and the sinks used on them, the
VBIOS's VBE modes (the fallback path and the DOS box's), and the EVO
display engine the native modesetting in `core/disp/` drives. You need
it when you change the display code or chase a display fault. The
code's contracts are in
`core/disp/design.md`, the user-facing rules in `docs/display-policy.md`,
and the dated working log behind these facts in `docs/history/hardware-2026-12-13.md`,
where a "(log DATE)" in the text points.

"The VM" and "the test PC" are named in `docs/hardware.md` section 1,
card A and card B are the two GTS 250 boards (`docs/hw/gts250.md` "The
two boards"). Measurements before 2026-11-14 in the VM are card A's,
later ones card B's, unless a line says otherwise.

Tools: on Linux (card on vfio-pci, VM off) `nv50tool disp-probe`,
`disp-state`, `disp-init`, `disp-set`, `native-set`, `disp-ports`,
`disp-reset`, `vbe-fb`, and `tools/vm/capshot.py` on the capture device.
In the VM `tools/win98/dispprobe`, `ddtest`, `gammatest`, the DOS
programs `LFBTEST`, `VGATEST` and `VBEPACE` (`tools/dos/`), the VxD's log,
QEMU's monitor (`xp` on BAR0) for register traces while Windows runs, and
`tools/vm/poststate.py` for the state across a VM start.

In this document: [Outputs and connectors](#outputs-and-connectors),
[The sinks](#the-sinks-used-for-the-measurements),
[The VBE path](#the-vbe-path-the-vbios-drives-the-display)
([mode list](#mode-list), [framebuffer address](#framebuffer-address),
[display start](#display-start-vga-crtc), [palette](#palette)),
[Native modesetting](#native-modesetting-evo)
([handover](#engine-init-and-the-vbios-handover),
[core channel](#the-core-channel), [supervisor](#the-supervisor),
[heads, ORs and clocks](#heads-ors-and-clocks), [scaling](#scaling),
[framebuffer placement](#framebuffer-placement),
[LUT](#the-lut-palette-and-gamma), [cursor](#hardware-cursor),
[release and DOS boxes](#release-and-dos-boxes),
[recovery](#recovering-a-wedged-engine),
[what survives the VM's POST](#what-survives-the-vms-post)),
[Flip pacing](#flip-pacing-measured),
[The display policy on the card](#the-display-policy-as-verified-on-the-card),
[Not understood](#not-understood).

## Outputs and connectors

| Port (display policy) | DCB connector | DCB entries | I2C (DDC) | nouveau's name |
| --- | --- | --- | --- | --- |
| port 1 | 0 | 0 ANALOG on DAC1 (`or` 2), 1 TMDS on SOR0 (`or` 1) | port 0, PNVIO 0xe138 | DVI-I-1 (`disp-probe`, 2026-11-08) |
| port 2 | 1 | 2 ANALOG on DAC2 (`or` 4), 3 TMDS on SOR1 (`or` 2) | port 1, PNVIO 0xe150 | DVI-I-2, presumably (not checked) |

That is the GTS 250 and the 8800 GT. The 9800 GT's three ports are in
[9800gt.md](9800gt.md) "Outputs".

Every entry may use either head. A connector's two entries share its DDC
lines, so one EDID read serves both (`disp-probe`, 2026-11-08). The G92
uses nouveau's g84 display class and g84 devinit
(`nvkm/engine/device/base.c`, read 2026-11-08).

**A board whose DCB is repaired.** The XFX GeForce GTS 250 with
subsystem 1682:2605 has a VGA, a DVI-I and an HDMI connector, and its
DCB pairs them wrongly: connector 0 holds the VGA connector's DAC1 (I2C
0) and the DVI-I connector's SOR0 (I2C 1), connector 1 the DVI-I
connector's DAC2 (I2C 1) and the HDMI connector's SOR1 (I2C 2), and the
connector table has no VGA entry (VBIOS 62.92.79.00.06, `nv50tool
bios-info`, 2026-12-14). nouveau replaces the four entries for that
board (`nouveau_bios.c` `apply_dcb_encoder_quirks`), and so does the
core when the card's configuration space names it
(`core/bios/README.md` "A DCB nouveau repairs"):

| DCB connector | Entries after the repair | I2C (DDC) | Driven by the native path |
| --- | --- | --- | --- |
| 0, DVI-I | 1 TMDS on SOR0 (link 3), 2 ANALOG on DAC2 | port 1 | as port 1 |
| 1, HDMI | 3 TMDS on SOR1 (link 1) | port 2 | as port 2, without infoframes |
| 2, VGA | 0 ANALOG on DAC1 | port 0 | as port 3 |

Only the connector fields move: the hashes that pick the display
scripts stay the same. The open logs `vbios: the XFX GeForce GTS 250
(subsystem 1682:2605), PCI 10de:0615: its DCB entries 0-3 replaced by
nouveau's`. The repair has run on no card: it is that image's table
with nouveau's values (`test_bios`, `nv50tool dcb --rom ... --subsys
1682:2605`, 2026-12-14). The connector table names DVI-I twice, so the
tab shows that board's three ports without their sockets' names.

- **Head-to-OR routing is a core-channel method**, `SOR_SET_CONTROL(or)`
  at 0x600 + or x 0x40 (`cl507d.h`): nouveau only reads the result back at
  0x610b70 and writes no routing register. Lighting TMDS also needs the
  supervisor's stages 2.0-3.0 (VPLL, the "on" scripts, RG clock divider
  and SOR clock, the 3.0 script): `nv50_sor_power` only powers the block,
  and nouveau's dump of the analog desktop shows both SORs powered and
  dark (nouveau source and `ref/dumps/2026-11-01-after-modeset.txt`,
  2026-11-08). No register outside EVO routes a SOR under the VBIOS's
  picture.
- **EDID over our bit-banged I2C works on both ports**: the capture
  device's EDID on port 0 (0xe138) reads identical to nouveau's, on the
  first try every run (~40 runs). The analog monitor's EDID on port 1
  (0xe150) reads on the first try, address 0x50 acknowledged
  (`disp-probe`, 2026-11-08). The I2C layer names the failing step
  (address NACK, data NACK, clock stuck).
- **DAC load detection** (nouveau's `nv50_dac_sense` with the VBIOS's
  BIT A test value, 497 on this ROM, where nouveau's default is 340) takes
  about 10 ms on an idle DAC, with or without the engine initialised.
  DAC2 with the analog monitor reads 0x61b00c = `b81001f1`: bit 31 done,
  bits 29:27 = 7, a load on R, G and B. DAC1 (the capture device's DVI-I)
  and DAC2 with nothing plugged in read `801001f1`: done, no load.
  Afterwards the DAC's "not attached" power state is all off (0x61b004 =
  `10550000`, what nouveau leaves too). A DAC driving a head reads
  0x61b004 = `00550000` (`disp-probe`, 2026-11-08).
- **Analog DDC on the DVI-I connectors**: under nouveau the analog
  monitor on connector 0 (DVI-I-1) answered DDC but sent no EDID,
  nouveau's load detection did not see it, and the output had to be
  forced on (`echo on > .../card1-DVI-I-1/status`, and nouveau picks the
  analog encoder for a forced DVI-I, `nouveau_connector.c:838`), after
  which nouveau set 1024x768 and the monitor synced. Through the VBIOS
  (VBE/DDC) Windows read its EDID the same day (2026-11-01). On connector
  1 our code sees both the EDID and the load (2026-11-08). On connector
  0 our code reads the analog monitor's EDID (i2c port 0) and DAC1 drives
  it at its preferred 1920x1200 with the right colours (`nv50tool
  disp-set --out 0 --keep`, card B, judged by eye at the monitor,
  2026-12-06). Card B's port 2 shows no analog green, a fault of that
  board (`docs/hw/gts250.md` "The two boards").
- **Hot-plug.** nouveau learns of a plug from the GPIO lines' interrupt
  (`subdev/gpio/nv50.c`: enable 0xe050, status 0xe054, the hot-plug lines
  named in the DCB's GPIO table) and then looks at the connector the way
  a probe does: DDC first (`nouveau_connector_detect`). The connector
  table gives port 1 hotplug function 0x07 on GPIO line 0 and port 2
  function 0x08 on line 1, both "plugged" when the line reads 1 (log1
  3), on both cards' ROMs (`nv50tool hpd-state --rom`, 2026-12-05). With
  the capture device on port 1 and nothing on port 2, line 0 reads 1
  ("plugged") and line 1 reads 0, and line 0 latches no edge through
  seventeen mode sets and six PDISPLAY resets (card B, Linux, `nv50tool
  hpd-state`, 2026-12-05). After the capture device's cable was plugged
  back into port 1 the next day line 0 read 0 ("not plugged") with the
  stream open (card B, `hpd-state`, 2026-12-06), so the capture device
  does not drive the line reliably. **The pin follows the DVI-I-to-VGA
  adapter, not the analog screen** (card B, `hpd-state --watch`, plugged
  by hand, 2026-12-06): on port 2 the adapter alone reads
  "plugged" at once, the VGA cable to the analog monitor (switched on)
  plugged into it and pulled again changes nothing, and the adapter
  pulled reads "not plugged". Each edge latches line 1 in 0xe054 (bits 1
  and 17). On port 1 the adapter pulled and put back reads "not
  plugged" and "plugged" the same way on line 0. So the pin cannot tell
  whether an analog screen is there: the EDID and the DAC load test
  decide that. The driver does not
  arm that interrupt: 0xe050 reads 0 under it, and 0xe054 reads
  `00900090`, events latched on lines 4 and 7 with nobody asking (test
  PC, 2026-11-18). Those are line 4, the fan's PWM (function 0x09), and
  line 7 (function 0x3d): both latch again within 40 ms of an ack (card
  B, 2026-12-05). The driver looks at the ports again on request instead
  (`DISP_RESCAN`, `core/disp/native.c` "the rescan"): the EDID read and,
  without an EDID, the DAC load test, on every port but the primary's.
  With a mode up the rescan of the empty port 2 answers "nothing" each
  time (the I2C address not acknowledged, DAC2's load test "no
  monitor") and the picture on port 1 is not disturbed. A screen made up
  for port 2 (`RescanTest`, `docs/testing.md`) comes up on head 1 through
  DAC2 at the next mode set and goes again, two DOS box round trips with
  it up included (VM, card B, 2026-11-18).
- **Real screens plugged and pulled on the test PC** (card A, a DVI
  screen on port 1 as the primary, the capture device on port 2 through
  a DVI-D-to-HDMI cable, plugged by hand, 2026-12-05). At one
  boot port 2's DDC gave no EDID and the load test found nothing. The
  rescan with the driver's tab shown found "HJW HD TO USB" on port 2 81
  s into that boot, and nv50.drv set the mode again with it as the
  second screen at 1920x1080. The boot after found it at once. Pulled
  with the page open: the first
  rescan found its DDC silent and kept it, the second, 4.2 s later,
  dropped it ("Port 2: nothing found"), and the next mode set turned
  head 1 off. Plugged in again: found at the next rescan, the mode set
  again with the second screen, the picture back on the capture
  device. Screens swapped between the ports and an analog screen at the
  test PC are not run (`docs/open-points.md`, "Hands-on tests").
- **A screen pulled from a DAC a head drives**: the load test cannot run
  on a driven DAC, so only the DDC lines can tell. A screen's DDC
  answers at address 0x50 (`disp-probe`, 2026-11-08), nothing answers
  there on an empty port: nouveau's one-byte probe gives port 1 with the
  capture device "acknowledged" and the empty port 2 "not acknowledged"
  with a mode up (`EdidTest`, the reference VM, card B, 2026-12-04). The
  rescan's rule for a screen with an EDID (gone after two rescans with
  its DDC silent) and the screen without EDID that stays listed:
  `core/disp/design.md` 14.

## The sinks used for the measurements

### The analog monitor

A 1920x1200 LCD, used analog through a DVI-I-to-VGA adapter ("the
analog monitor") and digital on DVI-D. EDID
`ref/dumps/2026-11-08-ev2436w-edid.bin` (`disp-probe --save`): EDID 1.3,
128 bytes, no extension, "ENC" 2386 "EV2436W". Input analog (byte 20 =
0x68), feature byte 0xea (no default GTF). Range limits 55-76 Hz /
31-81 kHz with a maximum pixel clock byte of 0xc8 (2000 MHz, meaningless:
the card's 400 MHz DAC limit applies). Established 640x480@60/72/75,
800x600@56/60/72/75, 1024x768@60/70/75, 1280x1024@75. Standard
1600x1200, 1280x1024, 1280x960, 1680x1050, 1280x720 at 60. Preferred
DTD = DMT 1920x1200@60 exactly (193.25 MHz, total 2592x1245, sync -+,
59.88 Hz). An LCD on VGA: it wants 60 Hz. On DVI-D its EDID range is
59-61 Hz and the driver runs it at 2080x1235, 154000 kHz (2026-11-15).

### The capture device

On a DVI-I port through a DVI-to-HDMI cable. A convenience, not a
reference sink:

- **It can stop answering on the DDC lines** with its stream open and the
  hotplug pin on "plugged". It still shows the picture it is sent.
  Pulling its USB plug brings the EDID back (2026-12-26).
- **It presents an EDID only while its video stream is open.** With the
  dongle idle nouveau saw both DVI-I connectors disconnected and no
  EDID. With a reader on its video device, DVI-I-1 connected with a
  256-byte EDID (`ref/dumps/2026-11-08-ms2130-edid.bin`: "HD TO USB",
  HJW 2130, preferred CEA 1920x1080@60, two 2560x1440 DTDs (241.7,
  256.25 MHz) in its CEA block, standard timings "01 00" (unused, not
  "01 01")), modes from 1920x1080 (2026-11-08). The stream has to be open
  before the card's POST for the VBIOS to see the EDID.
- **It needs up to ~1 s after opening before it shows the input.** Until
  then it sends its own "no signal" picture, flat grey (7, 7, 7). Single
  frames taken 20-25 frames after opening read "no signal" on a running
  desktop, 35 frames later the desktop, sometimes at once (2026-11-06).
- **Colour decoding.** The dongle can decode the card's DVI RGB as YCbCr
  (DVI carries no AVI InfoFrame, and the dongle has no colour-space
  control: v4l2 offers brightness, contrast, saturation and hue only):
  black then arrives as RGB (0, 133, 0), YCbCr (0, 0, 0) converted, and
  the JPEG planes are the original channels, Y = G, Cb = B, Cr = R (R and
  B at half horizontal resolution, 4:2:2, and black comes out (1, 0, 1)).
  The channel order is confirmed on the Win98 boot logo and desktop
  (2026-11-06). With the stream open at POST the VBIOS treats the sink as
  HDMI and the colours are right without a swap. On the native path
  (driven as DVI, no infoframes) the raw frames have the right colours
  (black 0,0,0, white 255,255,255) (2026-11-08). Which setup makes the
  dongle decode YCbCr is not settled.
- Its chroma processing smears single-pixel columns (a 2-px I-beam stem
  read grey 6c instead of 61), so thin features cannot be checked pixel
  exact through it (2026-11-08).
- **It drops the picture for a pure black border of certain widths** on
  the native path ("Scaling").
- It delivers dark blue right: a 0x000060 border around black arrives
  as (0, 0, 117) through `capshot.py` and as (0, 0, 116) with `--raw`
  (`nv50tool disp-set --overscan 000060`, reference host, 2026-11-30).
  The false colours once seen on such frames (border 0x010101 as
  80/00/80, white as 80/ff/80, 2026-11-08, and Jedi Knight II's menu,
  2026-11-21) were `capshot.py`'s plane-swap test, not the device
  (`docs/environment.md` 5.14).
- **It does not always lock on the VBIOS's DOS-box raster** (800x525,
  25.18 MHz, at TMDS's 25 MHz minimum): 12 of 67 switches to a
  full-screen DOS box on the test PC stayed "no signal" for 30 s, with
  every build of the day (also the one before the display recovery
  code). `regpeek` from Windows during each full-screen phase read the
  one dark switch of 32 the same as all good ones: SOR0 powered
  (0x61c004 `00000001`), head 0 scanning (0x616340's count moving), the
  VBIOS's text raster armed (0x610af8 `020d0320`, 25.18 MHz), the VBIOS
  holding EVO (0x6194e8 `0x803`, 0x610200 `0d07001b`). The card sends
  the picture. The way back to the desktop worked every time (test PC,
  2026-11-15). The cause at 25 MHz is inferred. The start-up screens
  use the same raster and can stay dark the same way, on the 9800 GT's
  HDMI socket too.
- On the VBE path it changes the VBIOS's mode list and outputs ("Mode
  list").

## The VBE path (the VBIOS drives the display)

### Mode list

- **VBE 3.0, OEM software revision 98.146.** With the analog monitor
  attached (GRUB `videoinfo` in the VM, 2026-11-01,
  `ref/dumps/2026-11-01-vbe-modes.txt`): TotalMemory 14336 KiB, 30 modes.
  The 8 bpp paletted ones are 320x200 (0x130), 320x240 (0x134), 320x400
  (0x131), 640x400, 640x480, 800x600, 1024x768, 1280x1024, 1600x1200.
  The 4 bpp planar ones are 800x600, 1024x768, 1280x1024. Both 16 bpp
  5:6:5 and 32 bpp 8:8:8:8 exist at 320x200, 320x240, 320x400, 640x400,
  640x480, 800x600, 1024x768, 1280x1024, 1600x1200. No 512x384, no 15 bpp
  (5:5:5), no 24 bpp packed, nothing above 1600x1200. 320x240 exists at
  8/16/32 bpp (0x134-0x136).
- 27 of them have a linear framebuffer (8/16/32 bpp, 320x200 to
  1600x1200), as vmdisp9x's VBE driver and our DPMI path (`drv16/vbe.c`,
  `tools/win98/vbetest`) both find. LinBytesPerScanLine = width x bytes
  per pixel everywhere (640x480x32: 2560 ... 1600x1200x32: 6400)
  (2026-11-01).
- Mode numbers seen: 0x101 640x480x8, 0x105 1024x768x8, 0x112 640x480x32,
  0x114 800x600x16, 0x117 1024x768x16, 0x118 1024x768x32, 0x14A
  1600x1200x32.
- **The list depends on the attached display, read over DDC at POST and at
  each 4F02**:

  | Display at the time | Modes | TotalMemory | Evidence |
  | --- | --- | --- | --- |
  | the analog monitor | 27 LFB (30 in all) | 14336 KiB | 2026-11-01 |
  | the capture device attached at boot, its DDC unreliable | 18: 1024x768, 1280x1024 and 1600x1200 gone, 800x600 the largest | 1920 KB | 2026-11-04 (list not logged) |
  | the capture device streaming at POST (TMDS lit) | 28 | 5120 KB | 2026-11-06, 2026-11-08 |
  | the capture device not streaming (DAC only) | 27 | 7552 KB | 2026-11-06, 2026-11-07 |
  | the capture device on card B's port 1 | 30 LFB, 1280x720x32, 1280x800 and 1440x900 among them | 14336 KiB | `vbetest`, VM, 2026-12-03 |

  After a 3DMark2000 run the VBIOS refused 4F02 for 1024x768 (0117,
  0118: AX 014F) while 800x600 (0114) still set. A fresh POST set
  1024x768 again (VM, 2026-11-06). nv50.drv falls back to the largest
  offered mode inside the requested one (`FallbackMode`).
- With the capture device not streaming, both SORs are powered off (bit 0
  of 0x61c004/0x61c804 clear, the bit nouveau's `g94.c` sets to power one
  up) and head 0 drives the DAC at 1024x768@60 (1344x806, 65 MHz): no
  picture on the capture device (2026-11-06). With it streaming the VBIOS
  lights TMDS and the desktop is on the capture device, 1024x768x32
  scaled to 1080 lines (2026-11-08).

### Mode sets

- 4F02 with bit 15 (keep memory): nv50.drv sets it because otherwise the
  VBIOS clears the framebuffer with `rep stosw` through the banked 64 KB
  VGA window (C000:4535), and under passthrough QEMU traps every one of
  those writes: a 1600x1200x32 set takes about a minute (VM, 2026-11-01).
- The VBIOS seems to clear the picture, not all video memory: in the VM
  4F02h for 800x600x8 takes 6.0 s with the clear and 0.3 s without, where
  the VDD needs 56 s to write 14 MB through the same window. This is
  inferred from the times (2026-12-26), the memory behind the picture was
  not read.
- 4F06 (logical scanline): at 800x600x8 the VBIOS gives 832 bytes when
  asked for an aligned pitch (2026-11-02). The 2D engine needs 64-byte
  pitches.
- A VBE mode set leaves the BAR VM registers alone (`docs/hw/basics.md`).
- The VBIOS's own modes work as a fallback modesetter for a
  vmdisp9x-style driver: vmdisp9x's VBE driver ran 640x480x32 (VBE
  0x112, pitch 2560) and 1024x768x32 (0x118, pitch 4096) without a
  restart (VM, 2026-11-01).
- On the VBE path the way back from a full-screen DOS box fails in the
  VM: the return's 4F02h 0118h answers 014F ("RestoreDesktopMode: SET
  FAILED") and the desktop stays dark, with the VM's ROM guard running,
  with and without an OpenGL program (VM, 2026-11-16, and all five
  returns of three sessions on 2026-12-03). After the VBIOS's own text
  mode set its VBE list holds 18 LFB modes, none above 800x600, where it
  held 30 before the DOS box (`vbetest` before and after one return, the
  second with the ROM image restored, VM, 2026-12-03): the same 18 as
  with the capture device's DDC unreliable at boot ("Mode list"). The
  ROM image is intact at the call: polled every 0.25 s by `romguard.py`
  it still matched the POST's image 0.7 s after the 014F, and the VDD's
  blank fill came after that (host-stamped logs, 2026-12-03). The same
  answer met the third mode set of a session (0112h after the boot's
  0118h worked, 0117h and 0118h after it did not, `gltest swap:mode`).
- **The list shrinks at the VBIOS's second mode set after the boot, and
  the DDC lines are not why** (the reference VM, card B, the capture
  device on port 1, 2026-12-03, `vbetest` and the core's EDID read
  `EdidTest` around each step). On the VBE path the boot's 4F02h left
  30 LFB modes whichever mode it set (0118h for a 1024x768x32 desktop,
  0115h for 800x600x32), and every VBIOS mode set after it left 18,
  none above 800x600: a live 4F02h (0115h after 0118h, 0112h after
  0115h) or a DOS box's text mode set. On the native path nv50.drv sets
  no VBE mode and the list held 30 until the first DOS box, 18 after it.
  The DDC answered the capture device's whole EDID before and after
  each step (the VBIOS's 4F15h and the core's own read alike), and
  TotalMemory stayed 14336 KiB. So a desktop of 800x600 or less keeps
  working on the VBE path: at 800x600x32 a DOS box came back (the
  return's 0115h worked) and `gltest swap:mode` changed to 0112h, 0114h
  and back to 0115h with 15 checks passed, while at 1024x768x32 the
  live change back to 0118h after 0115h answered 014F.
- **What the refused 4F02h touches** (QEMU's trace of the card's
  trapped accesses, `tools/vm/vbetrace.py`, VM, 2026-12-03). Under
  Windows the VBIOS runs in V86 mode and reaches the card only through
  the I/O window (BAR5) and the VGA ranges, so the trace holds all its
  accesses. Every INT 10h mode call starts the same way: CR3F unlocked
  (57), BAR5's window enabled, 0x61940c read, then the VGA stack
  (envytools' "VGA stack": its CONFIG 0x619e48, SP 0x619e4c, VAL as
  CRA2) loaded with 70 bytes twice with CR80, CR82 (the mode: 0x12 for
  the text mode, 0x15 for 0115h, 0x1c for 0118h), CR83 and a serial
  pattern of 64 writes to CRA0. The refused 0118h then writes CR80 0,
  the stack's SP 0 and CR3F 0 and returns 014F 16 ms after the call. The
  working 0115h on the same engine went through the same writes and
  reads (nothing it read differed) and then on for 1.07 s, as the text
  mode set does, programming heads, SORs and VPLLs through the window.
  No 4F02h and no text mode set read the DDC lines (the VBIOS's own DDC
  goes through CR94, CRCA, CRCB and CRA8, seen in its 4F15h only). So
  the refusal is decided from the VBIOS's own data and the mode asked,
  not from a register the driver could put back.
- **A live mode change the VBIOS refuses** (`NVSET mode 1024x768x32`
  after 800x600x32 on the VBE path): what Windows does then is in
  `docs/ddi/runtime.md` 12 (the old mode back, `DISP_CHANGE_FAILED`).
- **The return to a mode the VBIOS still offers works** (nv50.drv's
  partial desktop of `drv16/design.md` 4, the reference VM, card B,
  `NativeDisplay=0`, a 1024x768x32 desktop, 2026-12-03). At each of the
  five returns of `dosbox-rt.sh 5` 4F02h 0118h answered 014F, the list
  read again held 18 modes, 0115h (800x600x32) with GDI's pitch of 4096
  bytes answered 004F, and the capture device showed the desktop's
  top-left 800x600: five of five.
- **The test PC's VBIOS shrinks its list the same way** (card A,
  `NativeDisplay=0`, a 1024x768x32 desktop, a DVI screen on port 1, judged
  by eye, 2026-12-05). `vbetest` found 33 LFB modes at the
  boot, the screen's EDID read whole through 4F15h, and 18 after the
  first DOS box's return. At each of six returns 4F02h 0118h answered
  014F and 0115h set the partial desktop: the full-screen DOS prompt
  worked, the desktop came back cut to its top-left 800x600, responsive,
  never dark. So the shrink is the VBIOS's own on a PC with a real
  screen too.

### Framebuffer address

BAR1 shows the same memory as the VBE modes' window in a full-screen DOS
box, after the driver's release and the VBIOS's mode set: 4 KB written
by the program at 0, 1 MB, 2.6 MB, 8 MB and in the last page of the 14 MB
read back equal through BAR1, and what the driver writes through BAR1
(all but the first of these) is what the program reads (`VBEPACE` phase
`s`, VM, 9800 GT). `rep movsd` through BAR1 writes a 4 KB page in 1.4 us
in the VM and reads one in 680 us (2026-12-26). An `INVLPG` with the read
that follows costs 68 ns.

In a VBE mode the pitch in 8-byte units is in CR13 (64h for 800 bytes),
its upper bits in CR3B (4F06h with 2560 and 5120 bytes: 40h and 1, 80h
and 2).
The bank of the A0000h window is in CR1C to CR1F, in units of 32 KB: 4F05h
and the protected-mode interface write CR1C, CR1D, CR1E and CR1F with the
low and high byte of twice the bank for both the read and the write
window.

- **Every VBE mode's PhysBasePtr is BAR3 + 16 MiB**, not BAR1: 0xFB000000
  in the VM (BAR3 at 0xFA000000, 32 MiB, QEMU `info mtree`: "BAR 3
  mmaps[0]", 2026-11-01), `f7000000` on the test PC (`LFBTEST`,
  2026-11-15). Our drivers use BAR1 (GET_INFO `bar1_lin`).
- **With the BARs linear (the VBIOS's state, 0x1708 = 0x170c = 0), BAR3 +
  16 MiB + x is VRAM x**: a VBE driver drawing through 0xFB000000 and
  nvblit through the GPU at VRAM 0 / BAR1 offset 0 both show on the
  monitor (VM, 2026-11-01), and 4096 of 4096 words equal BAR1 + x at 0,
  0x20000, 1 MiB, 2 MiB, 8 MiB and 0xfe0000 (`nv50tool vbe-fb`, card B,
  2026-11-15).
- **The VBIOS's linear mode set itself needs that alias**, not only the
  program's drawing. With BAR3 in VM mode mapped linearly onto the
  instance-memory carve-out (a 32 MiB carve-out at VRAM `3df00000` with
  the VBE window its upper half, the driver's layout until 2026-11-15)
  BAR3 + 16 MiB + x is instance memory + 16 MiB + x (4096 of 4096 words
  equal the PRAMIN window's at every offset, 0 to 8 of 4096 equal
  BAR1's, `nv50tool vbe-fb`, card B, 2026-11-15. In the VM 0 of 1024
  words at +1 MiB and +8 MiB equal BAR1's on the native desktop, 1024 of
  1024 after a POST with the BARs linear, `poststate.py`), and `LFBTEST`'s
  modes 101h (640x480x8) and 112h (640x480x32) give **no signal at all**
  for the whole hold while `VGATEST`'s banked 101h on the same boot shows
  its bars (test PC, card A, 2026-11-15).
- **The driver keeps the alias in VM mode**: `nv50_bar_init` maps BAR3
  [16 MiB, 32 MiB) onto VRAM [0, 16 MiB) (`NV50_BAR3_VBE_OFFSET`,
  `core/bar.c`), and the carve-out gets BAR3's lower 16 MiB: 16 MiB at
  VRAM `3ef00000`, the same top, so every object keeps its address.
  Objects are allocated from the top: 2180 KiB in use after `nv50tool
  init`, and the largest Windows session seen had its lowest object at
  `3fb29000`, 3.8 MiB below the top. VRAM from 0, because the VBE modes
  scan out from 0. The core itself writes only the PTEs, in the
  carve-out. The 14336 KiB the VBIOS reports and the largest LFB mode
  (1600x1200x32, 7.3 MiB) fit in the alias. Measured: after init BAR3 +
  16 MiB + x equals BAR1 + x in 4096 of 4096 words at all six offsets
  (`nv50tool vbe-fb`, card B, 2026-11-15). With `LFBTEST` in a
  full-screen DOS box: 101h and 112h set (4F02h answers 004F), the 15
  palette bars and the eight colour bars in their white frame on the
  capture device for the hold, the desktop back (test PC, card A,
  2026-11-15). Mode 118h has attribute bit 0 clear. Mode 115h
  (800x600x32) gave no signal before the alias and was not tried after. Checked without the card:
  `core/tests/test_bar3.c` decodes every BAR3 page from the BAR3 VM's
  page table (BAR3 + 16 MiB + x = VRAM x for each x < 16 MiB, and a full
  carve-out fails its allocation with no access past BAR3 + 16 MiB), and
  the simgpu phase of `core/tests/sim/test_sim_bringup.c` reads and
  writes the alias through the model's page-table walk.
- Banked modes (the 0xA0000 window, `VGATEST`'s 0101h) do not go through
  BAR3.
- **The BAR modes outlive a session that ends without a fini**: QEMU's
  bus reset and the POST keep 0x1708/0x170c (`docs/environment.md` 4.4),
  so in real-mode DOS after such a session 0xFB000000 goes through the
  dead session's page tables, and an access there is the trigger of the
  interrupt storm in "What survives the VM's POST". A Windows shutdown or
  restart puts both back to 0 ("What survives the VM's POST").
- The VBE linear framebuffer is uncached unless the driver makes it
  write-combining ("Release and DOS boxes", "The VBE framebuffer's
  caching").

### Display start (VGA CRTC)

`tools/win98/dispprobe` (nv50.drv's escape 0x4E39 calls VBE 4F07, the
probe diffs registers read through the VxD and reads the VGA CRTC through
ports 3D4/3D5), 2026-11-02:

- 4F07 moves the picture (photographed: start 384 lines down). It keeps
  the start in the VGA CRTC registers **in 4-byte units: CR0D bits 7:0,
  CR0C bits 15:8, CR35 bits 23:16**, at 8 bpp too (y = 410 / 512 / 819 /
  1600 at pitch 640: CR35 1 / 1 / 1 / 3). envytools' nv_vga.xml calls
  CR0C/CR0D CURSOR_ADDR, and CR35 read 0 through the ports even after
  writing 0x57 to CR1F.
- **The display engine mirrors the CRTC registers byte by byte at
  0x619400 + index** (rnndb PDISPLAY.VGA.CR): starts of 0 / 1 / 3 / 64 /
  65 / 767 lines and 7 pixels at 1024x768x32 read 0x61940c = 00 / 04 /
  0c / 00 / 04 / fc and 0x0700, 0x619434 (CR35 in bits 15:8) = 0 / 0 / 0
  / 0x100 / 0x100 / 0xb00. Nothing else in 0x600000-0x61ffff or
  0x640000-0x64ffff follows the start (blocks reading 0xffffff04,
  0x00000004 or 0x0000003f change between reads: unclaimed addresses).
  The display's own copy of the start it took cannot be read.
- **A byte write to the mirror clobbers the dword's other three
  registers.** Writing CR35 as a byte (0x619435) left CR34 at 0x38, then
  0x07, where 4F07 to the same start kept CR34 at 0. At 8 bpp that junk
  showed as noise after DDEx1's first flip (at 32 bpp nothing visible).
  Three byte writes CR35, CR0C, CR0D in a row read back with CR0C at an
  older value in 2 of 20 starts (0x138000 read 0x100000, 0x133000 read
  0x139000), which a read after each write cured. The VxD writes every
  CRTC register as its dword, read-modify-write. The fake BAR0 in
  `core/tests` puts junk into the other bytes of a byte write there
  (2026-11-02).
- **The display takes a new start when the line counter reaches the
  picture's height**, 33 lines before the blank: the display fetches a
  frame from counter 0 on and shows it 33 lines later, taking the next
  start once the fetch is done, so a flip cannot tear. `ddtest latch`
  (a white buffer at line L1, black again at L2, then 8 black frames,
  6 s per case, webcam at 30 fps with 33 ms exposure, where a white frame
  shows as mean luma 222 against 45-67):
  - 640x480 (counter 0 = sync, total 525, picture 33..512 by the timing
    registers): white at 100 then black at 300 of the same frame was
    never seen (the start is latched, not taken at once). White at 100,
    350, 420, 450, 465 or 475 with black at line 5 of the next frame was
    seen. White at 480, 485, 495, 505 or 520 with black at 5 or 40 of the
    next frame was not.
  - 1024x768 (total 806, picture 33..800): white at 700..766 seen, at
    770, 776, 790 or 803 not.
  - `ddtest band` (palette entry 0 white from line x1 to x2) shows on
    screen rows ≈ x - 33..36, as the timing registers say.

  SCANOUT_STATUS reports this point as `take_line` (API 3). It is
  measured for unscaled rasters only. Where a scaled raster (the DOS
  box's 800x600 in 640x480) takes the start is not ("Not understood").
- **What one 4F07h writes** (card B, VBIOS 62.92.af.00.0b, VBE mode 0103h
  in a full-screen DOS box, the VM, 2026-11-19, with the data writes to
  port 3D5h as the mini-VDD's trap saw them, `vxd/minivdd.c`): CR3F = 57h,
  **CR0C, CR0D, CR35**, CR34 = 0, CR80 = 1, CR3F = 0, CR3F = 57h, CR0F =
  55h, CR0F = 0, CRA2 four times, CR82, CR83, CR80 twice: 19 data writes
  a call, each after its index write. The start's three bytes come in
  that order (page 3 of 800x600x8: `0c=7e 0d=40 35=05`). Card A's VBIOS
  62.92.89.00.07 writes the low sixteen bits before CR35 too. Its
  protected-mode interface's Set Display Start is eight writes: CR3F =
  57h, CR0C, CR0D, CR35, CR34 = 0, CR80 = 0, CR3F = 99h, CR80 = 0 (test
  PC, 2026-11-19). The mirror at 0x61940c / 0x619434 follows them.
- 4F07 with BL = 0x80 (set during vertical retrace) takes 32 ms a call in
  the VM. The VxD's register path takes microseconds (a REG_PEEK is
  1.35 us) (2026-11-02).

### Line counter and timing

- **The head's line counter 0x616340** runs 0..805 at 1024x768@60
  (vertical blank lines 801..32, sync 0..4), and nouveau's timing
  registers 0x610ae8.. agree. VGA input status bit 3 (3DA) is set 0.7 %
  of the time (the 5 sync lines). Idle, the counter wraps 60 times per QPC
  second (2026-11-02).
- **On a digital output the VBIOS scales and the head registers lie**:
  ddtest's flip cases at 640x480 saw GetScanLine 0..1079 with the
  capture device on DVI, because the VBIOS runs a native 1080-line
  timing and stretches the picture to 16:9 (a Mac's 4:3 output keeps its
  aspect on the same capture device). The head's timing registers
  meanwhile read 800x525 at 25.18 MHz, VBLANK 34..514 (a 640x480 VGA
  timing) while the screen was at 1024x768 (`xp` on 0x610ad0..0x610b00,
  head 1 placeholders), so scaling the counter by them does nothing.
  Flips still pace at 60 a second (2026-11-06). Nothing can convert this
  on the VBE path. The native path reports the desktop's rows.
- The VBE raster's retrace bit (port 3DAh bit 3) is the VGA CRTC's, not
  the head's sync: "Release and DOS boxes", "The VBE raster's retrace
  bit".

### Palette

- In VBE's 8 bpp modes the palette works through the VGA DAC ports
  (640x480x8, VBE 0x101: colours right) (2026-11-01). Whether DAC port
  writes change the LUT in the direct-colour VBE modes is not measured.
- **The display engine mirrors the DAC at 0x619800**, and writing it is
  the DAC the display uses: a 256-entry SetEntries through the ports
  takes 8.4 ms (768 trapped OUTs in the system VM), through the VxD's
  PALETTE_SET into the mirror 0.45 ms, about 19x faster. All 256 entries
  and a 64-entry update read back right through the ports (`ddtest` at
  640x480x8, VM, 2026-11-02).

### The VBIOS's EVO state under a VBE desktop

Read with QEMU `xp` on BAR0 while Windows ran VBE mode 0x118
(1024x768x32) with the capture device driven by the VBIOS (2026-11-08):

| Register | Value | Meaning |
| --- | --- | --- |
| 0x610024 | `0x00000100` | INTR_1 bit 8: the VBIOS's handover request. On a native init nouveau's "steal from VBIOS" branch of `nv50_disp_init` runs |
| 0x6194e8 | `0x00000803` | |
| 0x610200 | `0x48070008` | core channel off, so the picture is not an EVO channel's |
| 0x610010 | `0x00000001` | the VBIOS's EVO instance block at VRAM 0 |
| 0x610030 / 28 / 2c | 0 / 0 / 0 | |
| 0x610b70, 0x610b74 | `0x101`, `0x101` | both SORs attached (assembly and armed) |
| 0x610ad0 (head 0) | `0x02824414` | 148500 kHz |
| 0x610af8 (head 0) | `0x04650898` | total 2200x1125: the VBIOS runs CEA 1080p60 and scales the 1024x768 desktop itself |
| 0x61c004 / 0x61c804 | `0x00000001` / `0x10000000` | |

For comparison: nouveau driving the analog monitor (2026-11-01 dump)
leaves 0x610200 = `2d0b001b`, 0x610204 = `01085633`, 0x610010 =
`003fbb09`, 0x61c004/0x61c804 = `10000001` (SORs powered) with
0x610b70/74 = 0 (no SOR attached) and head 0 at 65000 kHz (0x0080fde8).
Driving TMDS (2026-11-08) it leaves 0x610b70/74 = 0x101, head 0
2200x1125, 0x61c004 = 1, 0x61c804 = `10000001`. A VM-POSTed card handed
to Linux shows EVO idle: 0x610010 = 1, 0x610200 = `48000008`, head 0 at a
placeholder 8x5 timing, 0x6194e8 = 0, 0x610024 bit 8 clear (2026-11-08).
On the VBE path the VBIOS holds EVO all the time (0x6194e8 `803` on the
desktop, VM, 2026-11-16).

## Native modesetting (EVO)

### Engine init and the VBIOS handover

- `disp-init` (2026-11-08): the caps copies, 0x610010 = inst >> 8 | 9,
  0x61002c = 0x370. The core channel comes up (0x610200 = `c909001b`,
  then `490e001b` idle). SET_CONTEXT_DMA_NOTIFIER, SET_NOTIFIER_CONTROL
  and UPDATE complete (notifier `0bef0001` with a timestamp).
  GET_CAPABILITIES reads back `0x00345575` in notifier word 1. **An
  UPDATE without a head change raises no supervisor interrupt.**
- **The handover runs on the first native init in the VM** (INTR_1 bit 8
  set under VBE, above). The handshake is nouveau's, unchanged, and takes
  3 us (VM, 2026-11-08). The hardware clears 0x6194e8 bit 1 3 us after
  bit 0 is cleared. The init also runs the handshake on 0x6194e8 bit 1
  alone (INTR_1 bit 8 may have been acked long before).
- The VxD never POSTs: it relies on the VBIOS having initialised the
  display. A native set after only the init-script POST completes dark
  ("Recovering a wedged engine").

### The core channel

- **The EVO ctxdmas need nouveau's access bits**: flags0 `0x0019003d`
  (ACCESS_RW 0x80000 | PRIV_US | VRAM | 0x3d, where dispnv50 asks
  `NV_DMA_V0_ACCESS_RDWR` and usernv50.c:149-150 adds 0x00080000). With
  `0x0011003d` (ACCESSRW USEVM) the engine answers ERROR 4 INVALID_ARG
  code 84 on SET_CONTEXT_DMA_NOTIFIER (2026-11-08). The LUT and cursor
  buffers use the same words.
- The push buffer is a 4 KiB VRAM buffer object (0x610204 target 01,
  while nouveau uses host memory, target 03).
- **A core channel left running must be deactivated (0x610200 bits 4 and
  1:0 off, as `nv50_disp_core_fini`) before its push address is
  rewritten**, else the first method after the re-init gives ERROR 1
  PUSHBUFFER_ERR code 02 (2026-11-08).
- **Deactivating the core channel blanks the display**: after nouveau's
  core-fini sequence on our running mode the method mirror reads the
  placeholder state in both copies (HEAD 0 0814 = `00050008` armed and
  assembly, SOR 0600 = 0, 0860 = 0) and the capture device shows "no
  signal". The "channel off, scanout on" state the VBIOS leaves after a
  VBE set is not reachable by deactivating a channel that owns the heads:
  the VBIOS drives its picture outside EVO. The VxD never deactivates the
  engine while the desktop is on it, and `nv50tool --keep` leaves the
  channel running at exit (2026-11-08).
- The deactivation's state wait (0x001e0000 clear) passes in 32 ms on an
  idle channel (`0x49000008`, both at the takeover of a channel left
  running by a previous run and at a normal fini) and **times out
  whenever a supervisor request is outstanding** (`0xcb0d0008` with a
  stage-2 request stalled, `0x8f0d0008` later, also `0x490e0008`)
  (2026-11-08). The channel the VBIOS leaves after a DOS box reads
  `0x0d02001b`, and `0x0d020008` after the deactivation: nouveau's
  "unstick" state `(ctrl & 0x009f0000) == 0x00020000`, which the wait
  treats as finished (a foreign channel is capped at 100 ms).
- **Unsticking the channel the VBIOS leaves takes up to a frame, and bit
  31 is not a steady flag while it runs** (VM, card B, 2026-11-14, the
  VxD logging 0x610200 on every change for 20 ms after each step of the
  re-init after a full-screen DOS box, 8 re-inits). After the handshake
  the channel reads `0x0d02001b`, deactivated `0x0d020008`, and stays so
  (20 ms watched). nouveau's unstick write (bit 23, for state `0x02`)
  makes it `0x8d0f0008` within a microsecond and it stays so while the
  channel is inactive (20 ms watched). After the init write
  (`0x01000013`) it reads `0x8d0f001b` for 2.7 to 12.8 ms (to the next
  vertical blank of the 800x525 raster the VBIOS armed, by the spread),
  then `0x890f001b` for 2.6 ms, then `0x490a001b`, idle. The register
  0x610030 reads `0x2b0` meanwhile and `0x2a0` at the end, 0x6194e8
  `0x15000000`, and no supervisor interrupt is raised. During that time
  single reads of bit 31 come back clear: with the wait asking for 500 us
  of idle on end, 10 of 13 inits logged one to four idle reads that did
  not last. nouveau's wait (`nv50_disp_core_init`, one read with bit 31
  clear) therefore passes early about every second time: the channel was taken as up at
  `0x8d0f001b` (`0x8f0f001b` with bit 25, "Release and DOS boxes") in 10
  of 19 re-takes, and the mode set pushed into it died with ERROR 5
  INVALID_STATE code 08 on the UPDATE (method 0x0080) or with no
  completion and no supervisor (4 s timeout). The channel then reads
  `0x490a001b`, idle, with every method of the set in the assembly copy
  and the armed copy at the placeholder raster. With the wait for 500 us
  of idle: 12 re-takes, 12 channels up at `0x490a001b`, 12 mode sets with
  their three supervisor stages. The first init of a boot shows the same
  flag: `0xc909001b` for 2.5 ms, then `0x490a001b`. Under Linux the init
  reads idle and busy again 1-4 times before it settles at `490a001b`
  after 525 us (11 in 24 inits). After a full-screen DOS box (the VM quit
  inside it, then `native-set` on Linux) the settling took 19097 us once
  (card B, 2026-11-15). On the 8800 GT in the test PC every return from
  a full-screen DOS box logs it as a `[W] disp: core init` line: idle
  and busy again 2 to 5 times, settled at `490a001b` after 19.5 to 32.9
  ms, and the mode set after it answers 0 (11 returns, `NVLOG`,
  2026-12-12).
- A mode set stays up after nv50tool exits (vfio's release does not
  reset PDISPLAY), and a second `disp-set` over the live mode works
  (channel deactivated and re-initialised, OffInt1/OffInt2 of the armed
  SOR run, three stages again) (2026-11-08).

### The supervisor

- A head change raises three supervisor interrupts (0x610024 bits 4, 5,
  6) with 0x610030 = `2a0` / `2b0` / `2b0`. **Stage 1 arrives within the
  same millisecond as the UPDATE, stages 2 and 3 a few ms apart**
  (2026-11-08). The stages run nouveau's sequence: 1.0 (OffInt1 of the
  armed OR), 2.0, 2.1 (the VPLL), 2.2 (the OnInt2 script of each OR plus
  the RG clock divider and the OR clock), 3.0 (the clock-compare script,
  none for this ROM's TMDS output).
- **0x610030 has no "request pending" indicator** (rnndb names bit 31
  PENDING): it reads `0x2a0` idle and with a stage-1 request stalled
  alike, `0x2b0` at stages 2 and 3. **An outstanding request shows as
  0x610200 bit 31** (channel busy): `0xcb0d001b` while a request waited,
  `0x2d0b001b` with the mode complete. A channel is also busy briefly on
  every UPDATE. A by-hand ack (0x610030 = 0x80000000) with the stage-1
  request stalled moves the engine on (INTR_1 raw 0x20, stage 2,
  0x610030 = 0x2b0) (2026-11-08).
- **An ack written while no request is outstanding latches 0x610030
  bit 31** (`0x800002b0`) and does not clear by itself (writing 0 clears
  it, and the next ack latches again). That bit is rnndb's PENDING: the
  ack, not the request. The code never acks twice and never acks a
  request the ISR has not recorded (2026-11-08).
- **A stage 2 run with stale state leaves the engine busy for good**:
  with stage 1 dropped by a test hook, stage 2.2 looked up the "on"
  script with link 3 ("missing IEDT RS for 01:01") and the SOR was not
  configured. Stage 3 never came (3 s of polling), 0x610200 stayed
  `0x8f0d001b`, the deactivation left `0x8f0d0008` busy, a re-init timed
  out on the busy bit (ours and nouveau's: "disp: core fini: 8f0d0008",
  "core827d allocation failed: -16", probe failed), and acks only latched
  (2026-11-08). The supervisor therefore never skips a stage, and a
  failed set is not retried before 0x610200 bit 31 is clear. Recovery:
  "Recovering a wedged engine".
- A request lost at stage 2 or 3 (the stage's interrupt dropped by a test
  hook) is recoverable by one ack: the wait times out after 4000 ms with
  0x610200 `8f0d001b` (stage 3 dropped) or `cb0d001b` (stage 2 dropped),
  0x610030 `2b0`, nothing recorded. One ack without a stage leaves the
  channel idle (`2d0b001b`). With stage 2 dropped, stage 3 arrives 4002
  ms after the push and runs during the drain (card B, Linux,
  2026-11-15). A stage-1 request lost and then acked becomes busy for
  good (above).
- Our supervisor runs the scripts and clocks of **every** OR attached to
  a head (`super_ior_next`), where nouveau's `nv50_disp_super_ior_asy`
  takes the first only (DRM never gives a CRTC two encoders). That is
  what makes a one-head clone (DAC and SOR) work.

### Heads, ORs and clocks

**TMDS at 1080p60** (`disp-set`, head 0 -> DCB 1, SOR0, link 3, from a
VRAM BO at 0x1010000, A8R8G8B8, pitch 7680, 2026-11-08):

- stage 2.1 VPLL0 = `10000611` / `00020014` / `200a0016` = 148500 kHz
  (the values nouveau left). Stage 2.2 OnInt2 script 0xb661 (31 opcodes,
  19 writes, incl. 0x61c00c/10/14/18 and the 0x61c0e8/ec INIT_XLAT pairs
  from 0x21048), RG clock 0x614200 div 0, SOR clock
  0x614300 & 0x707 = 0. Stage 3.0 no script (the TMDS ocfg's clkcmp[1] =
  0, "missing IEDT RSS 1", nouveau's OUTP_DBG case).
- Armed: head 0 total 2200x1125, blank 2111-191 / 1120-40, sync end
  43/4, 148500 kHz, 0x610b70 = 0x101, 0x610200 = `2d0b001b` (nouveau's
  value exactly), 0x61c004 = 1, 0x61c030 = `38800`.
- The test pattern (8 bars, 1-pixel white border, 1-pixel black line,
  grey ramp) is on the capture device pixel for pixel: border at rows
  0/1079 and columns 0/1919, bars 240 px wide, no cropping or scaling.
- **Dump diff against nouveau's TMDS state** (PDISPLAY
  0x610000-0x61ffff after `disp-set` against
  `ref/dumps/2026-11-08-nouveau-tmds.txt`): every head 0 method mirror
  word we push matches (0x610ad0 824414, 0x610ae8 2800bf, 0x610af0
  460083f, 0x610af8 4650898, 0x610b00 4002b, 0x610b08 1, 0x610b10 27d,
  0x610b18/40/48/50 4380780, 0x610b20 101e00, 0x610ac8 cf00, 0x610a38
  f0000001, 0x610a18 301, 0x610ab8 100, 0x610a70 2, 0x610ae0 40000,
  0x610b70 101, 0x610b9c f0000000, 0x610bb8 0), as do VPLL0,
  0x614200/0x614300, 0x61c004/008/00c/010/018/01c/030 and 0x610200.
  Explained differences: 0x610010 (our instance block at 0x3fef0000),
  0x610204 (push buffer in VRAM), 0x610028 (nouveau enables the error
  interrupt of all 9 channels), 0x610210-0x610280 and the base/overlay
  mirrors 0x610858-0x610918 / 0x617858-0x617918 (nouveau's base, overlay
  and cursor channels: we have the core only, so HEAD_SET_OFFSET
  0x610a84 carries the surface, 0x10100, where nouveau's is 0), 0x6165xx
  and 0x61733c (nouveau drives the sink as HDMI with infoframes, while
  we send DVI), 0x614a80 (DAC1 clock: nouveau's `nv50_dac_clock` ran
  once), 0x618xxx / 0x619xxx (legacy VGA CRTC and palette state),
  0x616340/44 (raster position), 0x61c090-9c (scrambler values),
  0x610018 and 0x610080 (a counter and the last error record). The rest
  is unexplained and harmless in every run on record ("Not understood").

**DAC** (`disp-set --out 2`, the analog monitor on port 2, 2026-11-08):

- DAC alone arms every timing asked: the EDID's 1920x1200 at 193250 kHz
  (head 2592x1245, DAC polarity 1: hsync negative) and DMT 1024x768@60
  (65000 kHz, 1344x806, polarity 3, VPLL N1 34 M1 2 N2 17 M2 15 P 3).
  Colour bars show on the monitor (watched), four times in a row, also
  after a release and `disp-probe`.
- Against nouveau driving DAC2 from head 1 at 1920x1200
  (`ref/dumps/2026-11-08-nouveau-dac-clone.txt`): the DAC block
  0x61b000-6c identical except 0x61b064 (apparently a counter), the clock
  registers 0x614104/108 equal nouveau's head-1 0x614904/908, and
  0x615280 differs only in bits 14/15, which follow the owning head.
- **Head register 0x61630c** (undocumented in rnndb) reads `50000000`
  with a SOR only (ours and nouveau's) and `41020000` whenever a DAC is
  on the head, clone included: a status that follows the attached OR,
  not a fault.
- The very first DAC-alone run (1024x768, right after the monitor was
  plugged in) showed no signal and could not be reproduced: most likely
  the monitor's input scan or deep standby after plugging ("Not
  understood").

**One head, two ORs (clone)** (`disp-set --out 1,2`, 2026-11-08):
DAC_SET_CONTROL(2) = 1 (OWNER HEAD0, RGB_CRT) + DAC_SET_POLARITY(2) = 0,
SOR_SET_CONTROL(0) = 0x101, one UPDATE. The three stages run, stage 2.2
runs the OnInt2 script of each OR (dcb 2's 0x11bb, dcb 1's 0xb661) and
sets both OR clocks (0x615280, 0x614300). Armed DAC2 owner 1 proto 0,
SOR0 owner 1 proto 1, 0 errors, DAC2 power `00550000`. The analog
monitor accepts CEA 1080p60 (148.5 MHz) over VGA. The capture device
shows the pattern pixel for pixel, as without the DAC. In the VM the
1024x768 desktop pillarboxed on both screens through one head, with the
hardware cursor, and the analog monitor alone at its 1920x1200 with the
1600x1200 desktop centred (SYSTEM.INI `Outputs=3` and `Outputs=2`, the
one-head output setting before the display policy, 2026-11-08).

**Two heads** (display policy, `disp-set --out 1 --out2 2 --src
1024x768`, 2026-11-08): head 0 SOR0 at 1080p60, head 1 DAC2 at the
analog monitor's 1920x1200 (2592x1245, 193.25 MHz, sync -+, picture
1600x1200 aspect), one UPDATE, three stages (SUPERVISOR 0x7e0/0x7f0:
both heads), dcb 2's OnInt2 script for head 1, 0 errors. Head 0 is
unchanged on the capture device. Against nouveau's DAC clone dump: VPLL1
0x614900-908, 0x614a00, 0x615280, the DAC2 block 0x61b000-0c,
0x610b68/6c and head 1's raster/clock mirror (0x611010-0x611040)
identical. Different: head 1's surface, viewport and cursor words
(another source size, our cursor on), 0x611000/04 (`00401004` ours, 0
nouveau's), 0x611154/60/6c (0 ours, 1 nouveau's), 0x6111c8/cc, 0x61b010
(`30000601` ours, `00000601` nouveau's, bits 28-29 unexplained) and
0x61b064 (a counter).

- **One UPDATE carrying both heads' HEAD_SET_OFFSET completes after the
  later of the two heads' vertical blanks** (`--flip-test`, notifier
  UPDATEs, 2026-11-08): head 1 at 75 Hz (1312x800) against head 0 at 60
  (1125 lines): pushed at lines 944/241, done 9.3 ms later at head 1's
  blank start (798) with head 0 long past its own (1121). Pushed at
  803/715, done at head 0's 1119 with head 1 past its blank. **Head 0
  alone completes at its line 1119-1121**, the active end, which is the
  `take_line` the native SCANOUT_STATUS reports. The OFFSET method
  mirrors (0x610a84/88 + h x 0x540) change 30 us after the push, before
  any blank, so whether head 0 latches at its own blank while the UPDATE
  waits for head 1 is not visible in any register found.
- One UPDATE also swaps the primary: DAC2 from head 1 to head 0 and SOR0
  from head 0 to head 1 (nouveau commits the detach first, then the
  attach), three stages, 0 errors (`native-set --primary 1 --secondary
  on --then-primary 2`, 2026-11-08).
- Both cursor channels come up as nouveau's chid 7 + head: 0x610270 and
  0x610280 read `00010005`, the user pages at BAR0 0x647000 and 0x648000,
  FREE 4.
- A release turns head 1 off first (OffInt1/OffInt2 scripts of dcb 1 on
  head 1, SOR0 detached), then the cursors and the engine, 0 errors.
- A digital screen is driven on one TMDS link (165 MHz). Dual link is
  not tested.

### Scaling

`disp-set --src WxH --scale m` (VIEWPORT_SIZE_IN = source,
VIEWPORT_SIZE_OUT = nouveau's `nv50_head_atomic_check_view` result,
scaler TAPS_1) on the capture device's 1080p60, measured with capshot
and PIL (columns/rows above luminance 60: the pattern's 1-pixel white
border makes the edges exact), 2026-11-08:

| Source, mode | Picture on 1920x1080 |
| --- | --- |
| 640x480 aspect | 1440x1080 at columns 240-1679 (240 black a side) |
| 640x480 full | 1920x1080 |
| 640x480 none | 640x480 at columns 640-1279, rows 300-779 |
| 800x600 centre | 800x600 at 560-1359, rows 240-839 |
| 1024x768 aspect | 1440x1080 at 240-1679 |
| 1280x1024 aspect | 1350x1080 at 285-1634 |
| 1920x1200 aspect | 1728x1080 at 96-1823 |

- **The hardware centres the out viewport**: there is no POINT_OUT
  method on 507d and no offset of ours. Odd sizes scan out too (1351
  wide: 285 left, 284 right. 1920x1079: rows 1-1079).
- nouveau's centre mode clamps each side on its own when the desktop is
  larger than the screen (1920x1200 on 1080p comes out 1920x1080,
  squashed). Ours keeps the proportions in that case (1728x1080, columns
  96-1823).
- **The core surface's pitch must be a multiple of 256 bytes** (the
  STORAGE pitch field): disp-set pads it (1350 wide -> 5632), and a bad
  pitch fails loudly.
- **A pure black border of certain widths makes the capture device drop
  the picture.** With OVERSCAN_COLOR 0 (nouveau's value) these
  out-viewport widths on the 1920 raster left the capture device on its
  no-signal picture, every time (1350: 8 of 8 runs, with bars, flat grey
  or flat white pictures): 1328, 1336, 1341, 1343, 1346, 1349, 1350,
  1353, 1354, 1356, 1620, 1904. Fine: 640, 1337-1340, 1342, 1344, 1345,
  1347, 1348, 1351, 1352, 1355, 1360, 1376, 1440, 1616, 1728, 1913,
  1920. No alignment rule fits (1328 and 1904 are multiples of 16, 1351
  is odd and fine). The PDISPLAY dumps of 1350 and 1348 differ only in the
  viewport words, the derived raster window 0x616348/4c (= hblanke + 1 +
  x, + width) and counters, no error bit. A red border (ff0000) fails the
  same way. Any border with no zero channel works: 808080, 101010,
  010101, 000010 tested at 1350, 1349, 1328, 1620, 1904. Black *picture*
  content of the same run lengths is fine, so it is the border region the
  sink sees differently from picture black. `nv50_disp_overscan_color`
  defaults to `0x010101` (visually black), and with it the whole set
  above passes in one run (2026-11-08).
- A scaling change sets the mode again in full (head, view, outputs,
  three supervisor stages). A view-only UPDATE is not implemented
  (`NV50_MODE_SETF_VIEW_ONLY` is reserved, `core/disp/design.md`).

### Framebuffer placement

- The native framebuffer starts at **VRAM 1 MiB**
  (`NV50_NATIVE_FB_OFFSET`, API 5): a desktop at VRAM 0 overwrites the
  VBIOS's VGA planes, font and EVO instance block in the first 256 KiB
  (CLAUDE.md rule 6, seen as a "comb" on the return from a DOS box). It
  lies inside the BAR1 scanout window, pitch = width x bytes rounded up
  to 256 (also a 64-multiple for the 2D engine). With it: d3d8test
  195/0, d3dtest and ddtest 0 failures, Dink Smallwood 640x480x8 and
  back, and a shutdown with the quiet release powers the VM off (VM,
  2026-11-08).
- The native mode table: 640x480, 800x600, 1024x768, 1280x1024,
  1600x1200, 1920x1080, 1920x1200 at 8/16/32 bpp (21 modes). 1920x1080
  and 1920x1200 desktops look and work as they should (VM, watched,
  2026-11-08).
- **The scanout window is 32 MiB** (`NV50_BAR1_IDENT_DEFAULT`, BAR1's
  identity map and `fb_gpu`, 2026-11-15). A flip chain
  (`hal32/surface.c` `chain_alloc`) puts its buffers one frame (pitch x
  height in 64 KiB steps) apart from the framebuffer's base, so the
  window from 1 MiB decides how many buffers a mode gets:

  | Mode (native pitch) | frame | buffers in 31 MiB (32 MiB window) | (16 MiB window, the VBE path) |
  | --- | --- | --- | --- |
  | 1280x1024x32 (5120) | 5120 KiB | 6 | 3 |
  | 1600x1200x32 (6400) | 7552 KiB | 4 | 2 |
  | 1920x1080x32 (7680) | 8128 KiB | 3 | 1 |
  | 1920x1200x32 (7680) | 9024 KiB | 3 | 1 |

  Three buffers of 1920x1200x32 end at VRAM 0x1b70000 (27.44 MiB), and
  `core/tests/test_native.c test_window` checks every mode of the table
  and SCANOUT_BASE's acceptance of the third buffer. On the card: the
  boot logs `BAR1 VM with 32768 KiB identity window` and nv50.drv's
  `32768 KB window`. The cases `ddtest flipat 1920 1080 32 1` and `... 2`
  pass (display starts 8f0000, 10e0000, 100000, each once, and every back
  buffer's GPU fill read back through BAR1 right), and the HOLD shows the
  third buffer at VRAM 10e0000, above 16 MiB, on the capture device: top
  half red (GPU), bottom half green (CPU through BAR1) (test PC, card A,
  2026-11-15). With the monitor on card B's DVI-D `flipat` 1920x1200x32
  with 1 and 2 back buffers, 1920x1080x32 and 1600x1200x32 with 2 pass
  (the third buffer at VRAM 12a0000) and the 60 s HOLD has the head
  scanning the buffer at 12a0000 (VM, 2026-11-15).
- On the VBE path nv50.drv hands the HAL only the first 16 MiB
  (`drv16/dd.c dd_fb_changed`): there a flip moves the VGA CRTC start,
  which nothing has driven past 0x400000 units. `NativeDisplay=0` on the
  test PC logs `dd: framebuffer at VRAM 00000000 ... window 16384 KB (VBE
  path)`, the HAL's budgets 240 / 686 MB. The cases
  `flipat 1600 1200 32 1` and `1024 768 32 2` pass. The case
  `1600 1200 32 2` (22 MB) is refused by the HAL as the cap intends, and
  DirectDraw then builds the chain itself in system memory (the front at
  7ffc5000), whose flips never move the display start (test PC,
  2026-11-15). Then `ddtest` says "emulated" and skips that chain's
  display-start checks.

### Flips on the native path

- SCANOUT_BASE pushes HEAD_SET_OFFSET + UPDATE with no notifier
  (256-byte aligned offsets). The head takes it at the vertical blank
  (above).
- SCANOUT_STATUS reads the head's raster (the sink's timing: 1125 lines
  at 1080p) with `take_line` = active end, and names the desktop's rows
  (`pic_first/pic_lines/src_lines`), so the HAL's GetScanLine reports
  the desktop's line under scaling, and ddtest's GetScanLine check passes
  on the digital output (VM, 2026-11-08).
- **The blank a copy has**: with 1024x768 scaled to 1600x1200 on the
  analog monitor's 1920x1200 timing the picture covers lines 31 to 1230
  of 1235 (`SCANOUT_STATUS` pic_first 31, pic_lines 1200), which leaves
  35 lines, 0.47 ms at 59.95 Hz, in which a copy into the desktop does
  not race the raster (the OpenGL swap's vsync, 2026-11-16).
- One start is pending at a time. The depth of the EVO UPDATE queue is
  not measured.

### The LUT: palette and gamma

- 8 bpp: format I8 through the head's LUT, LORES. The table is
  double-buffered (two tables 4 KiB apart in one 8 KiB BO, 257 x (R, G,
  B, pad) u16, value << 6, entry 256 = entry 255, head507d_olut_load's
  layout), switched with an UPDATE. Dink Smallwood's 640x480x8 palette is
  right on the native LUT, on the capture device and in clone on the
  analog monitor (2026-11-08).
- **Gamma at 16/32 bpp**: the LUT armed HIRES (BASE_LUT_LO bit 30,
  LUT_LO `c0000000`), 257 entries of the ramp as 11 bits << 3 (each entry
  `drm_color_lut_extract(v, 11) << 3`), read back through the method
  mirror (GAMMA_LUT): 0 wrong. At 8 bpp LORES with the palette through
  the ramp. The identity turns the LUT off again at 16/32 bpp
  (`gammatest`, VM, 2026-11-10).
- On the capture device at each hold: the "half" ramp puts the brightest
  of 16 grey bands at 135,135,135 (8,8,8 the darkest), and "channels" at
  255,126,0 (R full, G half, B none: the channel order is right). Both
  are the same at 8, 16 and 32 bpp and through GDI, DirectDraw and
  Direct3D 8 (2026-11-10). GDI's SetDeviceGammaRamp,
  IDirectDrawGammaControl and D3D8's SetGammaRamp all end in the display
  driver's gamma DDI.
- **The hardware cursor is outside the LUT** (it stays white under any
  ramp, and an inverted 8 bpp palette leaves its white pixels ffffff).
- Resets: releasing the DirectDraw primary with the "half" ramp set,
  DirectDraw puts the identity back itself (VM, 2026-11-10). What the
  runtimes send and when the driver keeps a ramp across a mode set:
  `docs/ddi/runtime.md` section 11, `core/disp/design.md` section 10.

### Hardware cursor

`core/disp/curs.c`, `nv50tool disp-set --cursor`, captures of the
1024x768 desktop aspect-scaled onto 1080p (columns 240-1679, scale
1.40625), pixel values sampled, 2026-11-08:

- **The cursor PIO channel (chid 7) comes up as nouveau's `pioc_init`
  says**: 0x610270 reads `0x00000004` before, `0x00010005` after (state
  1, enabled). FREE (0x647008) reads 4 at every write (685 positions in
  one walk, none waited). Deactivated, 0x610270 reads `0x00000004`
  again. The head's cursor methods (0x880/0x884/0x89c, mirror
  0x610a58/0x610a9c/0x610c68) go with an UPDATE. No error interrupt in
  any run.
- **COMPOSITION_XOR is GDI's AND/XOR cursor model, pixel for pixel** (a
  64x64 test image over a yellow 0xffff00 bar): alpha 0xff white and
  black show opaque (ffffff, 000000), alpha 0x00 white shows the screen
  XOR the colour (0000e8 = blue), and alpha 0x80 red XORs too (15ff00 =
  green). So 0x00000000 is transparent, 0x00ffffff inverts, 0x00rrggbb is
  screen ^ colour and 0xffrrggbb opaque: every Windows cursor, inverting
  pixels included (the I-beam over the grey ramp: 9e -> 6c, and the arrow
  with an inverting shadow), is a hardware cursor. ALPHA_BLEND is a
  straight blend (alpha 0 transparent, 0x80 red over yellow = ff7e00).
  PREMULT_ALPHA_BLEND XORs an alpha-0 pixel as well and blends the rest.
  rnndb names these three modes and nothing else, and nouveau uses
  ALPHA_BLEND only.
- **A W32_H32 cursor reads 256-byte rows**: a packed 32x32 image
  (128-byte rows) came out squashed to half its height (every other row)
  over the previous run's 64x64 image still in that VRAM. nouveau never
  shows a 32x32 cursor (DRM's cursor is 64x64). Every image is laid out
  64x64, the shape at the top-left, the rest transparent.
- **Composed before the scaler**: the 64x64 cursor at desktop (100,100)
  appears at capture (379,140) as a 91x91 square (100 x 1.40625 + 240,
  64 x 1.40625). Positions are desktop pixels in every scaling mode, and
  the cursor scales with the picture. **Composed after the LUT** (above).
- **Signed positions and clipping**: the point register takes the
  image's top-left as signed 16 bits (hot spot 0 in CONTROL_CURSOR): the
  arrow at (-6,-6) shows its lower-right part in the corner (10x12 px),
  the colour arrow at (1010,750) is clipped at the picture's bottom edge,
  and a cursor entirely off-screen shows nothing and raises nothing.
- In the VM (2026-11-08): every USER shape (arrow, I-beam, hourglass)
  goes to the hardware (xor, 64 x 64), 0 software fallbacks. The arrow
  is on the screen and not in VRAM (capture against a memsave of the
  framebuffer). The I-beam over Notepad inverts the letters while text is
  typed under it, and the framebuffer has no hole afterwards. Dragged
  windows and selection rectangles leave no traces. "0 waited for the
  cursor" in the accel log, "0 waited for FREE, 0 lost" after 935 moves.
  The cursor is back after every test program's mode sets.

### Release and DOS boxes

A full-screen DOS box, a VBE program and Windows' shutdown hand the
display to the VBIOS's INT 10h code. The way back is a native mode set.
The driver side (release policies, the mini-VDD's calls, the switches
`DosSecond`, `DosFlip`, `DosRetrace`, `LfbWC`, `MiniVDD`) is in
`core/disp/design.md` and `vxd/design.md`, the VDD's calls and their
order in `docs/ddi/runtime.md` section 13. What the hardware and the
VBIOS do:

#### The VBIOS takes a running core channel

- **The VBIOS takes a running core channel by itself.** Register trace
  through QEMU's monitor (`xp` every ~2.6 ms) during Alt+Enter on the
  native desktop: 0.75 s after the key the VBIOS takes the core channel
  (0x6194e8 `0x15000000` -> `0x15000003`, 0x610200 `0x2d0b001b` ->
  `0x0d07001b`), runs its mode set through EVO (0x610200 bit 31,
  supervisor 0x610030 `0x2a0` -> `0x2b0` -> 0, 0x6194e8 bits
  0x40/0x200/0x400 its stage handshake), and leaves 0x6194e8 = `0x803`
  and head 0 at 800x525 (25.18 MHz) on SOR0: the DOS prompt is on the
  capture device. It does not wait for the driver's release (which came
  from `SwitchToBgnd` ~3 s later), and it even uses our instance memory
  (0x610010 stays ours) (VM, 2026-11-08).
- **Timing of the takeover** (registers polled through QEMU's monitor
  about once a millisecond beside the logs, an OpenGL program drawing,
  VM, card B, 2026-11-15/16). Native path, an MS-DOS Prompt opening full
  screen: 0x6194e8 `0` -> `3` and 0x610200 `2d0b001b` -> `0d07001b` at
  19975 ms, head 0's armed raster 0x610af8 `04d30820` -> `020d0320` at
  20080 ms, the VBIOS done (0x6194e8 `803`) at 20339 ms, `SwitchToBgnd`
  at 20385 ms: 0.41 s. VBE path (`NativeDisplay=0`), Alt+Enter in a
  windowed prompt: 0x610af8 `04d30820` -> `020d0320` and 0x6194e8 `803`
  -> `2803` at 2567 ms, the stages to 2731 ms (`803` again),
  `SwitchToBgnd` and the `screen: ... not Windows'` line at 2827 ms:
  0.26 s after the first write, 0.1 s after the last. The text screen
  reads back whole each time (B800:0 through the monitor). What the
  OpenGL ICD does in that time: `docs/ddi/runtime.md` 15a.
- On the test PC INTR_1 bit 8 comes about 100 ms before nv50.drv's
  MODE_RELEASE (1501.048 the interrupt, 1501.157 the ioctl), with the
  VBIOS holding EVO by then (0x6194e8 `0x803`, 0x610200 `0x0d07001b`)
  (card A, VBIOS 62.92.89.00.07, 2026-11-15).
- **What the VBIOS's INT 10h mode set needs is a running core channel.**
  The INT 10h mode sets on record, by the core channel's state when the
  VBIOS's set starts:

  | Channel when the VBIOS's set starts | Result | Evidence |
  | --- | --- | --- |
  | the VBIOS's own parked state, `0x48070008` (after its POST and x86 display init) | works | every VBE boot, "The VBIOS's EVO state under a VBE desktop" |
  | ours, running, idle (`0x2d0b001b`), 0x610010 ours, 0x6194e8 bit 0 clear | works: the VBIOS sets bit 0 itself, the channel goes to `0x0d07001b`, it runs the set through EVO with its own stage handshake | 12 DOS-box round trips and the shutdowns after them (VM, 2026-11-14), five on the test PC (2026-11-15) |
  | ours, deactivated (`0x49000008` / `0x490e0008`), 0x610010 = 1, bit 0 set by us | 4F02 = 014F. Mode 3 at shutdown lights nothing (raster 8x5, SOR detached), the VM does not power off | VM, 2026-11-08 and 2026-11-14 (intact ROM image) |
  | the VBIOS's, deactivated by our fini under it (`0x0d070008`) | 4F02 = 014F. The return's native set failed and the DOS box crashed | VM, 2026-11-08 |
  | ours, initialised again without a mode (running, `490a001b`, 0x6194e8 0, head 0 at the placeholder `00050008`, SOR 0), or deactivated (`49070008`, `0x803`, INTR_1 bit 8) | 4F02h = 014F, no signal. Windows runs on and restarts | test PC, card A, 2026-11-15 ("Recovering a wedged engine") |

  So the VBIOS takes over a live channel with a mode up and pushes
  through it. It starts a channel from nothing only in the x86 display
  init of its POST. Restoring the registers it set itself (0x610010,
  0x6194e8 bit 0) does not help. No register trace of a failing 4F02h
  exists, and the ROM's code is not read. The VBIOS refusing a mode after
  its own EDID read ("Mode list") is a second possible cause of 014F that
  is not excluded.
- The driver therefore releases by quieting the engine and keeping
  channel and memory (an UPDATE in flight drained for 100 ms, 0x61002c =
  0x610028 = 0, nothing pending, no stage run and no ack afterwards). The
  next mode set sees the takeover (0x6194e8 bit 1 / INTR_1 bit 8),
  finishes the stale engine state without touching the channel and
  re-inits with the handshake. With it a full-screen DOS box comes back
  ("mode 1024x768x32 up (set 2)") and a plain shutdown powers the VM off
  (VM, 2026-11-08).
- **An UPDATE of ours pushed after the VBIOS's mode set leaves 0x610200
  bit 25 set**: `0x0d07001b` before, `0x0f07001b` after, and
  `0x0f02001b` after the handshake. Without the push the values are
  `0x0d07001b`, `0x0d02001b`. The VBIOS's text mode shows no cursor of
  ours either way. Bit 25 is not what makes re-takes fail: the busy
  re-init came as often without it (6 of 12) as with it (4 of 7) (VM,
  card B, 2026-11-14). The release therefore parks the cursor and turns
  head 1 off only while the engine is still the driver's (0x6194e8 bit 1
  clear, no INTR_1 bit 8 seen). Otherwise it pushes nothing and only the
  cursor PIO channels go down.

#### The round trip

- **In the VM** (card B, nv50.drv at 1024x768x32 on the capture device,
  2026-11-14): Alt+Enter in a windowed MS-DOS Prompt shows the text
  screen on the capture device (80x25, the VBIOS's 800x525 raster on
  SOR0), text typed there is in the window after the next Alt+Enter, and
  the desktop is back each time: 12 round trips in a row, then full
  screen, windowed, full screen and `exit` from full screen, 0 failed and
  0 retried mode sets. The windowed box shows what the full-screen
  session wrote, no stale text. Two properties of the VM have to be right
  first: the reference host's iGPU must not claim 0xA0000-0xAFFFF (text
  made of sparse dots otherwise: the font never reaches the card), and
  the video ROM shadow must survive the VDD's blank fill
  (`docs/environment.md` 5.7, `docs/ddi/runtime.md`). Without the second
  the VBIOS image in the VM is blanks up to 0xC7FFF after the first
  return from a full-screen DOS box, and every INT 10h after it runs into
  them (the second Alt+Enter: "fatal exception 0D at C000:FFFF", the
  shutdown's mode set never returns, the VBE fallback's 4F02 answers
  014F, 2026-11-08): not a property of the card or of the driver.
- **A PIF set to full screen works**: Doom II from such a PIF starts full
  screen and quits through its own keys (the test PC, a GTS 250,
  2026-12-05).
- **On bare metal the round trip works without those aids** (the test
  PC, card A with VBIOS 62.92.89.00.07, 1024x768x32 centred on the
  capture device, 2026-11-15, five round trips): the text screen readable
  each time, the typed lines in the window afterwards, the desktop back
  after `exit`, every MODE_SET 0 at the first attempt. At the return the
  handover takes 4 us and the core init sees the channel busy once more
  (`c909001b`) before it settles at `490a001b` after 34 ms.

#### The release before the VBIOS's mode set

- The VDD's PRE_HIRES_TO_VGA (the mini-VDD, `vxd/minivdd.c`) comes with
  the engine still the driver's (0x6194e8 `0`, 0x610200 `2d0b001b`). The
  release from it (cursor channels down, interrupts off, nothing pending)
  takes 25 ms in the VM with the log on the serial port, the VBIOS's mode
  set follows and is done 150 to 170 ms after the call (0x6194e8 `803`,
  0x610200 `0d07001b`), and nv50.drv's MODE_RELEASE from `SwitchToBgnd`
  then answers "released already". The way back is unchanged (every
  MODE_SET 0 at the first attempt in more than ten round trips, the core
  init's busy re-read once or twice in most) (VM, card B, no screen
  connected, 2026-11-19).
- **A VBE program brought back from the background**: nv50.drv's
  `SwitchToBgnd` release comes before the mini-VDD's call there
  (`docs/ddi/runtime.md` section 13) and before the VBIOS, so the release
  itself prepares the second screen (reason SWITCH).

#### A second screen in a DOS box

- **The VBIOS moves only its own screen's output to head 0**: its mode
  set programs head 0 (the 800x525 raster) and attaches the output it lit
  at POST (SOR0, port 1) to it. It does not touch head 1 or another
  output's owner (test PC, VBIOS 62.92.89.00.07, both screens digital,
  the capture device on port 1 lit at POST, 2026-11-18, the takeover
  lines of 21 returns and `regpeek` during the DOS box). Released late,
  with nothing pushed:
  - port 1 primary (head 0 on SOR0, head 1 on SOR1): in the DOS box SOR1
    stays on head 1 (0x610b78 `00002102`), whose raster keeps running at
    the second screen's own timing (0x61103c `04d30820`, 154000 kHz, its
    line counter 0x616b40 moving) over the desktop's surface at VRAM
    1 MiB with nothing drawing the desktop there: the second screen does
    not show the DOS program (2 of 2 DOS boxes, the second screen seen
    with no picture).
  - port 2 primary (head 0 on SOR1, head 1 on SOR0): the VBIOS takes
    SOR0 to head 0 and SOR1 is on head 0 already, so both outputs carry
    the VBIOS's raster and both screens show the DOS program (0x610b70
    `00003101` and 0x610b78 `00002101` in 19 of 19 DOS boxes, the DOS
    picture on the capture device in each and the desktop after every
    return).
- **With the second screen's output put on head 0 before the VBIOS's
  mode set, the VBIOS keeps a connected screen's output there.** The
  driver's release in PRE_HIRES_TO_VGA (`nv50_native_dos_prepare`,
  `DosSecond`) sets head 0 again with both screens' outputs and head 1
  off, one UPDATE (the driver's clone case: nouveau drives one output
  resource a head, so there is no dump to compare). On the test PC (card
  A, port 2 the primary: head 0 on SOR1 at 1920x1200, head 1 on SOR0 at
  1080p. Duke Nukem 3D started from the desktop, 2026-11-19) the call
  found 0x610b70 `00000102`, 0x610b78 `00002101`. The fold (SOR0 onto
  head 0, head 1 off) took 41 ms, the whole call 43 ms. POST_HIRES_TO_VGA
  came 151 ms after the release with 0x610b70 `00003101`, 0x610b78
  `00002101`, head 0 at the VBIOS's 800x525 raster and head 1 stopped:
  both screens showed the game, and 7.7 minutes later the way back set
  both heads at the first attempt. The VDD's table is at 0xC0083570
  there, 62 entries. With port 1 the primary both screens show the DOS
  program too (test PC, the build of 2026-11-19).
- **An output with nothing connected is detached by the VBIOS.** In the
  VM (`RescanTest` 1: a made-up analog screen on port 2, head 1 on DAC2,
  port 1 driven blind on DAC1): before the call 0x610b60 `1`, 0x610b68
  `2` (DAC1 head 0, DAC2 head 1). After the fold both DACs are on head 0
  (`DAC1 owner 1`, `DAC2 owner 1`, three supervisor stages, 42 ms, the
  whole call 90 to 105 ms with the serial log). After the VBIOS's mode
  set 0x610b68 reads 0: the VBIOS detached DAC2, to which nothing is
  connected, and kept DAC1 (its 720x400 text raster, 0x610af8
  `01c10384`, 28.3 MHz). Head 1 is stopped (line counter 0). On the way
  back head 1 comes up on DAC2 again (seven round trips, every MODE_SET
  0) (VM, card B, 2026-11-19). So the VBIOS decides at its mode set which
  outputs of head 0 it keeps.
- A digital second screen is not folded onto a head 0 running above
  165 MHz (head 1 goes off instead). With `DosSecond` 0 head 1 is turned
  off.
- The release with a second screen takes 43 to 49 ms on the test PC (the
  set that puts its output on head 0, polled in ring 0). With the
  VBIOS's mode sets and the game's start it makes VMM's time-outs up to
  87 ms late in the minute of the DOS box's start (`therm: tick: up to
  87 ms late`), nothing over 12 ms afterwards: once a switch, nothing
  during play (2026-11-19).

#### The DOS box's raster

- **The DOS box's raster is 640x480 at 59.8 Hz whatever the DOS program
  sets** (the test PC, 2026-11-18): with Duke Nukem 3D and `VBEPACE` in
  VBE mode 0103h (800x600x8) head 0 stays at the 800x525 total, 25.18 MHz
  (0x610af8 `020d0320`, 0x610ad0 `0280625c`), its line counter below
  525, viewport out 640x480 (0x610b48 `01e00280`). The whole 800x600
  picture shows on the capture device (the VBIOS scales it down into the
  raster, and the capture device's own 1920x1080 frame stretches it
  again). Port 3DAh's retrace bit comes every 16.73 ms (297 periods, none
  over 16.83 ms) and stays set 105 us. After a POST without a driver the
  same VBIOS runs the screen's native timing and scales up ("Line counter
  and timing"). Why it picks the VGA raster after taking the engine from
  a driver is not known ("Not understood"). 4F00h reports 14336 KB there,
  the list of the analog row of "Mode list".

#### DOS programs in graphics modes

- `VGATEST 5` started windowed (the test PC, 2026-11-15): the box goes
  full screen at the mode 13h set, the bars show (320x200 in the capture
  device's frame), VBE 3.0's 4F02h 0101h answers 004F and 640x480x256
  drawn through 4F05h's 64 KB window shows, the return to mode 3 brings
  the box back into its window and the desktop back (MODE_SET 0 at the
  first try, no [E] line), and the program's log is complete.
- VBE linear-framebuffer modes: "Framebuffer address".

#### Set Display Start in a DOS box, timed

`VBEPACE` on the test PC, full-screen DOS box, mode 0103h, a ring of 7
pages, 2026-11-18:

| Call | Time a call | Flips a second |
| --- | --- | --- |
| INT 10h 4F07h BL=80h (during retrace) | 33.4 ms, every call (two frames) | 30 |
| the protected-mode interface (4F0Ah), BL=80h | 16.77 ms (one frame), 12 of 5966 took 33.5 ms | 59.6 |
| INT 10h 4F07h BL=00h after the program's own wait for 3DAh bit 3 | 0.13 ms, 10 of 5968 flips came a frame late | 59.6 |
| INT 10h 4F07h BL=00h, no wait | 0.13 ms | 7666 |

The protected-mode table is at C000:B8A0 (384 bytes, Set Display Start
at +63h, ports 3B4h-3DAh, no memory list). A flip that waits for the
retrace misses it about once in 500 frames under Windows: the bit is set
for 105 us, and the DOS VM is away for 100 to 250 us about 70 times a
second ("The driver does not hold a DOS program up"), so now and then the
whole pulse falls into such a stretch and the wait takes the next one (a
frame shown twice).

#### A display start caught between its registers

The start is three byte registers (CR0C, CR0D, CR35, "Display start
(VGA CRTC)") and the display takes whatever they hold when its line
counter reaches the picture's height. The VBIOS writes the low bytes
first and CR35 last, a few microseconds later. With flips that wait for
the retrace no frame was wrong (5881 captured frames, 196 s. The capture
device sees every second frame). With 7666 unsynchronised flips a second
10 of 300 captured frames started at a mixed address: the one looked at
had page 4's low sixteen bits with page 3's CR35 (0x55300 for 0x75300),
which is 55 lines before page 3's start: page 2's white band at the top
of the screen, page 3 under it. About one flip in 4000 lands on the
instant (2.6e-4: 10 such frames in every second frame of 76669 flips).
The VBIOS and the display engine do this alone. With a ring of pages the
wrap from the last page to the first gives the largest jump (page 6 to
page 0 at 800x600x8: a start 276 lines into page 5) (`VBEPACE` and
`tools/capture/capwatch.py` on the test PC, 2026-11-18).

#### The display start written as one

The driver traps ports 3D4h/3D5h of a DOS VM that has set a VBE mode,
holds the writes to CR0C and CR0D and commits all three registers when
CR35 comes (`DosFlip`, `vxd/minivdd.c`, and the rules for held bytes are
in `vxd/design.md`). The hardware facts behind it:

- **The commit goes through the engine's mirror**: 0x61940c holds CR0C
  and CR0D, 0x619434 CR35. Two dword stores one after the other, read
  back, leave well under a microsecond between the halves wherever the
  line is. Six port writes (index and data for each register) take
  several microseconds, and with them a whole wrong picture for one frame
  still showed now and then on the test PC (the whole screen, the status
  bar in the middle or another scene. Every start the game wrote was a
  page's, none written late. Nearly never with the longer retrace bit,
  which gathers the game's starts after line 480): a start half written
  when the display takes it is a start inside another page (test PC,
  2026-11-19).
- **With the mirror commit the wrong pictures are gone** (the test PC,
  card A, Duke Nukem 3D, the build of 2026-11-19): 2953 starts
  through the mirror, the seven pages 421 or 422 times each, none
  repeated, none out of order, none through the ports, CR35 at most
  102 us after the low bytes. Before it, with the port commit: 20806
  starts written as one, 0 late, all pages.
- **The VM can lose the CPU between the VBIOS routine's writes**: 4.6 s
  after the mode set, while Duke Nukem 3D loaded (VMM's time-outs up to
  89 ms late in that minute), CR0C/CR0D were held with no CR35 for more
  than 2 ms (test PC, 2026-11-19). In the VM `VBEPACE`'s phase `c`
  (CR0C/CR0D through the ports, once a retrace, no CR35) and the longest
  CR35 after the low bytes, 0.2 to 1.4 ms, are the cases the held-byte
  rules cover.
- Cost of the trap, in the VM (`VBEPACE` in mode 0103h, `DosFlip` 1
  against 0, card B, 2026-11-19): a 3D4h write and 3D5h read pair 21.4 to
  21.7 us against 20.6 us (the trap itself about 0.5 us an access), an
  unsynchronised 4F07h 1.64 to 1.67 ms against 1.12 ms (600 against 894
  flips a second), 4F07h after the program's wait 1.69 to 1.77 ms against
  1.16 ms, the protected-mode interface with BL=80h 16.8 to 17.0 ms
  against 16.7 ms, and the flips that wait for the retrace keep 59 a
  second. The VM pays 10 us for every VGA port access (an exit to QEMU)
  and the trap adds one index write per data write, so most of the
  0.5 ms a call is the VM's. The starts read back as whole pages
  (0x61940c / 0x619434 sampled through the monitor: the seven page
  addresses), 0 flips refused.
- Cost on the test PC: a trapped 3D4h write and 3D5h read 3.17 us, a
  3DAh read 1.28 us (`VBEPACE` `vm`, the build of 2026-11-19).
- How Duke Nukem 3D flips: through the protected-mode interface, eight
  CRTC writes a flip (card A's routine, "Display start (VGA CRTC)"),
  192356 trapped writes in 464 s, 52 flips a second. No 4F07h reached
  the VDD in 7.7 minutes (test PC, 2026-11-19, `docs/software.md`).

#### The VBE raster's retrace bit

- **Port 3DAh's bit 3 is the VGA CRTC's, not the head's sync.** It reads
  set with head 0's line counter at 599 to 605 of 628 in the VM's 800x600
  raster (picture lines 25 to 624, the head's sync at 0 to 3) and at 491
  to 496 of 525 in the test PC's 640x480 one (picture 34 to 513, sync 0
  to 1, 34000 reads with the bit set, none elsewhere, 2026-11-19): the
  VESA timings' sync lines counted from the picture's first line.
- **It follows CR10 and CR11**: with CR11's low four bits (the retrace's
  end) changed from `d` to `8` under CR10 = `59` the bit's length went
  from 106 us to 396 us (15 lines) in the VM, while head 0's armed raster
  stayed as it was (0x610b04 `0003007f`): the head's sync does not
  change, only the bit (VM, 2026-11-19). Whether a screen's sync on a PC
  changes with it is not looked at.
- A program that waits for the bit and then writes the start writes
  after the line the display takes it on (480 for an unscaled raster,
  "Display start (VGA CRTC)"), so its start is shown from the frame after
  the next.

#### A longer retrace bit for DOS programs

When a DOS VM has set a VBE mode the driver sets CR11's end 15 lines
after CR10's start and puts the VM's value back at the end (`DosRetrace`,
nothing is trapped for it):

- VM, `VBEPACE 30 vnp`: 29 late flips of 3586 with the bit 396 us long,
  against 54 and 54 of about 3590 with the card's own bit (2026-11-19).
- Test PC (`VBEPACE` `vm`, the build of 2026-11-19): the bit
  399 us long with CR11 (105 us before), 297 retraces in 5 s, none
  missed.
- Answering port 3DAh's reads from a trap instead costs a game that
  polls it a lot: Duke Nukem 3D reads the port 82000 times a second
  (39.5 million trapped reads in 483 s on the test PC), and with such a
  trap its sound fell 200 ms behind (test PC, 2026-11-19). A trapped
  read costs the VM 1.5 us (11.9 against 10.4 us a read).

#### The VBE framebuffer's caching

- **The VBE modes' linear framebuffer is uncached** unless the driver
  changes it: it is BAR3 + 16 MiB ("Framebuffer address"), and the
  write-combining the driver sets up for its own use is BAR1's
  (`docs/hw/basics.md` "BAR1 write-combining"). `VBEPACE`'s phase `m` in
  the VM: an 800x600 page filled one byte at a time takes 19.4 ms in
  columns and 20.3 ms in rows, 40 ns a byte: more than a frame for
  touching every pixel once (2026-11-19).
- **MTRR.VXD refuses a range over BAR3** in the VM and on the test PC.
  The MTRRs of both are in `docs/hw/basics.md` "BAR1 write-combining".
- **PAT write-combining works on it** (`LfbWC`, the mechanism is
  `vxd/design.md` section 12):
  - VM: an 800x600 page in rows in 0.38 ms (0.8 ns a byte) where it took
    20.3 ms. **In columns 19.2 ms, unchanged** (39 ns a byte): every byte
    goes to another cache line, and a write-combining buffer that is
    evicted after one byte costs what an uncached write costs
    (2026-11-19).
  - Test PC (`VBEPACE` `vm`, the build of 2026-11-19): rows
    1 ns a byte (an 800x600 page in 500 us), columns 96 ns a byte (46 ms
    a page). In the VM a row write was 42 ns a byte uncached on that
    build (`VBEPACE 10 vm`).
- What this does to a game that draws in columns (Duke Nukem 3D,
  `docs/software.md`): uncached, 29 % of its starts came two frames after
  the one before (5946 of 20806, 13227 after one, and about the same with
  a 3DAh trap off, 474 of 1287), and with the mirror commit 1622 one
  frame after the one before and 1147 two (test PC, 2026-11-19). With PAT
  write-combining 82 % of its frames in one frame and 14 % in two,
  against 65 % and 28 % uncached (test PC, the build of
  2026-11-19). Columns are fast only in ordinary memory, which is what
  the shadow framebuffer gives a program (`vxd/design.md` section 11):
  a page in columns takes 0.86 ms instead of 18 to 22 in the VM, and Duke
  Nukem 3D has 97 % of its frames in one (test PC, 2026-12-27).

#### The driver does not hold a DOS program up

The test PC, 2026-11-18, `VBEPACE` in a full-screen DOS box, the second
screen on:

- A loop reading the time-stamp counter lost the CPU for 1.7 % of the
  time in stretches of 20 to 250 us (about 180 a second with its 120 Hz
  timer running, the longest of 5 minutes 245 us), and all 28807 ticks
  of a 120 Hz timer (the PIT reprogrammed, INT 8 hooked) arrived, none
  more than 8.5 ms after the one before, none made up.
- While a DOS box is full screen the VxD runs the fan tick (every
  500 ms: a temperature read with interrupts off for the few register
  accesses, a duty write when it changes, a log line a minute into the
  ring) and nothing else: the supervisor tick is stopped, no interrupt of
  the card arrives ("0 interrupt(s) while released" in every return), the
  cursor channels are down, COM1 is not written on a PC.
- The fan tick's time stamps drift 16 to 26 ms a minute in a DOS box
  against 3 on the desktop: the global time-out is served 0.13 to 0.2 ms
  late on average. What the system VM gets meanwhile is little: a
  request to the remote agent took 2 s while the loop ran.

### Recovering a wedged engine

The engine states below are what the registers show (C = 0x610200, H =
0x6194e8, S = 0x610030). The driver's recovery ladder that acts on them
(rungs, give-ups, `DispTest`, `DispFallback`) is in `core/disp/design.md`.

| State | Signature | Meaning | What clears it (measured) |
| --- | --- | --- | --- |
| E0 | C `0x48000008` or `0x48070008`, 0x610010 = 1. H `0x803` and INTR_1 bit 8 under VBE | the VBIOS's, parked | init with the handshake (every boot) |
| E1 | C bits 0x13 set, bit 31 clear, H bit 1 clear | a channel left running (ours, `--keep`, a run that never finished) | deactivation (100 ms cap), init (2026-11-08) |
| E2 | H bit 1 set or INTR_1 bit 8. C `0x0d07001b` / `0x0f07001b` | the VBIOS took it (DOS box, shutdown) | handshake, deactivate (`0x0d020008`), unstick, init, idle for 500 us (12 of 12, 2026-11-14) |
| E3 | C bit 31, a supervisor request recorded or in INTR_1 | an UPDATE in flight | the stages run (every mode set) |
| E4 | C bit 31, nothing recorded, INTR_1 0x70 clear, S bit 31 clear | a request whose interrupt was lost | one ack without a stage (2026-11-08, 2026-11-15) |
| E5 | C bit 31 with S bit 31 latched (`0x800002b0`), or still busy 2 s after E4's ack: `0x8f0d001b`, deactivated `0x8f0d0008` | busy for good | the PDISPLAY reset followed by the VBIOS's display scripts (below), the POST's script 0. Not nouveau's unstick writes |
| E6 | an ERROR interrupt, C idle | a method refused (ERROR 5 code 08 on the UPDATE) | fini, init, set again (8 of 8, 2026-11-14) |
| E7 | notifier never done, no supervisor, C idle (`0x490a001b`), methods in the assembly copy only | the set went into a channel not ready | fini, init, set again (8 of 8, 2026-11-14) |
| E8 | H bit 1 still set 2 s after bit 0 was cleared | the handover not answered | never seen |
| E9 | C not idle for 500 us within 2 s after the init write | E4 or E5 at init | Linux, 2026-11-08 (`0x8d0f001b`, before the idle wait) |

E4 and E5 differ only by what one ack does: E5 is known only after it.

- **The PDISPLAY reset (nouveau's 0x3c3 sequence, PMC_ENABLE bit 30,
  `nv50tool disp-reset`) frees a core channel busy for good, and a mode
  set after it fails until the VBIOS's display scripts run** (card B from
  Linux, 2026-11-18, the monitor watched). A `disp-set --skip-super 1`
  left the engine in E5 (0x610200 `8f0d0008`, 0x610030 `800002b0`). `disp-reset` cleared it: 0x610200
  `48000008`, 0x610030 0, 0x6194e8 0, 0x610010 1, INTR_1 0. The next
  `disp-set` brought the core channel up (`c909001b` for 2844 us, then
  `490a001b`) and it errored at once: ERROR 3 RESERVED_METHOD on method
  0x0080 (UPDATE), 154 error interrupts, no supervisor, no picture. The
  reset puts 351 registers of 0x610000-0x61ffff at values other than a
  good state's (heads, SORs, VPLLs 0x614100/0x614900, 0x619xxx,
  0x61cxxx). Writing back the groups of the busy-for-good comparison
  below (0x610080, 0x610600-0x61063c, 0x610740-0x6107f4, 0x610ac0/c4,
  0x61c704-0x61c7fc, 0x61cf04-0x61cffc: 191 registers) moved the error to
  method 0x0780, and writing back all 340 differing registers from
  0x610300 up did the same. `nv50tool --force post` (the VBIOS's init
  tables and display scripts, 437 opcodes) recovered it: the next set ran
  its three stages and the picture came back. The driver does not use
  the reset.
- **After the PDISPLAY reset the VBIOS's display scripts alone bring the
  picture back** (card B from Linux, the capture device on port 1, E5
  made as below, `nv50tool post --part`, 2026-12-05). Two scripts are
  needed, 34 register writes in all, every one inside PDISPLAY, no memory
  or clock init (the same run under `--regs 610000-61ffff` skips
  nothing):

  | Run after `disp-reset` | What `disp-set` then does |
  | --- | --- |
  | nothing (the control) | ERROR 3 RESERVED_METHOD on 0x0080, no picture |
  | `--part dcb`: script 0 of every DCB output (SOR0 and SOR1 0x61c040-0x61c07c, 32 writes) | the same |
  | `--part unknown`: the script nouveau runs after the init tables (0x61000c, 2 writes) | three stages, no error, no picture |
  | `--part unknown,dcb` | three stages and the picture, the frame identical to a set before the wedge: 2 of 2 (after the runs above, and from a fresh E5) |

  The reset clears what these scripts write: 0x61000c reads `80000110`
  before it and `80000000` after (0x610000, `827d0110`, keeps its value),
  and SOR0's 0x61c040-0x61c07c read `01008000` each instead of the
  script's values (`1f000000`, `1e000000`, `0000a000`, ...). The
  "unknown" script copies 0x610000's low half into 0x61000c, sets bit 30
  and waits for the engine to clear it ("Not understood"). 0x61000c lies
  below the registers the write-back of 2026-11-18 covered (from 0x610300
  up).
- **nouveau's unstick writes do not free E5** (card B from Linux, the
  capture device on port 1, 2026-12-05). From E5 (`8f0d0008`, 0x610030
  `800002b0`) 0x610200 bit 23 (`nv50_disp_core_init`'s first mask),
  then bits 21-22 (its second), then both in its order, each written as
  nvkm_mask writes it outside its condition: the bits read back set and
  the channel stays busy. The `disp-set` after each writes the core
  channel's init (0x01000013), which clears them, and the channel stays
  busy at `8f0d001b` for the 2 s wait: init fails, no picture.
- **From the busy-for-good wedge** (stale stage 2, "The supervisor"):
  `nv50tool --force post` (script 0 resets every engine with 0x200 = 0)
  brings it back to the VBIOS's idle state (0x610200 = `0x48000008`,
  0x610030 = 0, 0x610010 = 1). A native set then completes (3 stages,
  SOR0 attached, 2200x1125 armed) **but the capture device stays dark**:
  the PLL and SOR control words match the good state. The differences are
  the head blocks 0x610600-0x61063c and 0x610740-0x6107f4 (head 0 and 1
  look swapped), 0x610080, 0x610ac0/c4, and 0x61c704-0x61c7fc /
  0x61cf04-0x61cffc (1 in the good state, 0 after the POST). The good
  state followed the VBIOS's x86 display init (INT 10h, VBE) in the VM,
  which the init scripts do not contain. On Linux: `post --force`, then a
  VM start (2026-11-08, dump kept outside the repository).
- **Of such a register diff only the control words are state**: offsets
  nothing implements (0x61c704-0x61c7fc, 0x61cf04-0x61cffc, 0x611210 on,
  most of 0x616000-0x619fff) read back a value left on the bus, the same
  one across a whole dump (`00000004`, `0000003f`, `ffffff04`, `00001469`
  in four dumps of 2026-11-15), and 0x610600-0x61063c is a ring of the
  last eight (data, method) pairs the core channel took (the same 16
  words rotated by eight between two POSTs: `05000000 880`, `00000000
  884`, `00000000 89c`, `00002101 600`, `80000000 084`, ...). A register
  diff of two engine states leaves both out.
- **From the state a FULL release (channel deactivated, 0x6194e8 bit 0
  set) leaves on Linux**: a later `native-set` found 0x6194e8 = 0x803,
  INTR_1 bit 8, the core channel active (`0x0d07001b`) and head 0 at
  800x525. The handover ran, our core channel came up busy (`0x8d0f001b`)
  and the mode set's UPDATE never raised a supervisor (timeout, released
  FULL, which set 0x6194e8 bit 0 again and the hardware raised INTR_1
  bit 8 again: the same state). One `nv50tool disp-init` (handover with
  the channel already inactive, `0x49070008`) left the engine idle
  (0x610200 `49000008`, 0x6194e8 0) and every set after it worked: a
  Linux-side hazard only (in the VM the VBIOS answers the handover).
  Recover with `disp-init`, not `post --force` (2026-11-08). With the
  500 us idle wait the same sequence passes: a FULL release leaves
  `49070008`, 0x6194e8 `803`, INTR_1 `104`, and the next init takes the
  handover in 5 us and sets the mode (five times, 2026-11-15).
- **From a mode set that died in a channel taken as up too early** (the
  re-take after a DOS box, "The core channel"): the channel is idle
  afterwards (`0x490a001b`). Our fini (`0x49000008`) and a second init
  without a handover (0x6194e8 = 0) bring the channel up (`0xc909001b` /
  `0x490a001b`) and the same mode set completes with its three stages: 8
  of 8 (VM, card B, 2026-11-14).
- **After two failed native sets no release lets the VBIOS set a VBE
  mode** (the test PC, card A, VBIOS 62.92.89.00.07, 2026-11-15, with a
  forced failure at the re-take after a DOS box, then nv50.drv's VBE
  fallback for mode 0118h): with the engine initialised again without a
  mode and released LEAVE (0x610200 `490a001b`, 0x6194e8 0, SOR 0, head
  0 at the placeholder `00050008`), released LEAVE as it was (the same
  registers), and released FULL (0x610200 `49070008`, 0x6194e8 `0x803`,
  INTR_1 bit 8) the VBIOS's 4F02h answers 014F every time, the capture device shows no
  signal, Windows runs on, and a restart comes back in under a minute in
  all three (the VM's hung shutdown after FULL does not happen there).
  The VBIOS refuses the mode set from our engine without a mode whether
  the channel is running or deactivated. It takes our engine with a mode
  up (every DOS box). In the VM 4F02 answered 014F after the FULL release
  too, and the shutdown after it did not power the VM off (2026-11-08,
  and 2026-11-14 with an intact VBIOS image).
- **On the engine give-up B leaves the VBIOS's text mode set works and a
  native set comes up again** (the reference VM, card B, the capture
  device on port 1, 2026-12-03, `DispTest` 0x0102 armed before
  `dosbox-rt.sh 3`). At the first return both sets failed (E7 twice) and
  give-up B left 0x610200 `490a001b`, 0x6194e8 0, SOR 0 and head 0 at the
  placeholder `00050008`. nv50.drv's 4F02h 0118h answered 014F and the
  capture device had no signal. The DOS box before had shrunk the
  VBIOS's list to 18 modes without 0118h ("Mode sets"), so in the VM
  this refusal is not told apart from the list's. At the next switch to
  full screen the VBIOS's text mode set put the prompt on the capture
  device, and the native set at the return after it came up at the first
  attempt, as did every set after it. The text mode set's accesses (the
  trace of "Mode sets") were the same on that engine as on one with a
  mode up, apart from a polled counter. With three sets failing
  (`DispTest` 0x0103: rung 0, rung 1 and the safe set) the same give-up B
  was followed by 0118h's 014F and then by 0115h, which the shrunk list
  held: it answered 004F and the desktop's top-left part showed. So in
  the VM the VBIOS sets a mode it still lists on the engine give-up B
  leaves.
- **The safe set brings the desktop up where two sets failed** (the
  reference VM, card B, the capture device on port 1, 2026-12-03,
  `DispTest` 0x0102: rung 0 and rung 1 fail before they push). At a DOS
  box's return with a 1024x768x32 and with a 1920x1080x32 desktop, and
  at the start (the value written before a restart), the safe set (head
  0 alone, no cursor channels, no second screen) came up at its first
  attempt, MODE_SET answered 0 and the capture device showed the
  desktop, at the start with Windows on nv50.drv. The software cursor
  served until the next DOS box's return, whose re-init brought the
  cursor channels and the hardware cursor back. After the start's safe
  set `dosbox-rt.sh 5` set every return's mode at the first attempt with
  a picture, and `gates.sh` passed. Two of the three DOS boxes that
  followed a safe set (and the first DOS box of two sessions without
  one) stayed "no signal" on the capture device for 30 s while the
  VBIOS's text raster ran on SOR0 as always: the device's known miss of
  that raster ("The capture device"). On the test PC (card A, a DVI
  screen on port 1, 2026-12-05) `DispTest` 0x0102 gave the same: at a
  DOS box's return and at the start rung 0 and rung 1 failed and the
  safe set brought 1024x768x32 up on head 0 alone (MODE_SET 0 at the
  third attempt), the desktop back as normal by eye, at the
  start on nv50.drv with the desktop 9.6 s into the boot and the start
  recorded good.
- **The recovery on the card under Linux** (card B, the monitor on DVI-D,
  2026-11-15, `nv50tool native-set` 1024x768x32 on 1920x1200, judged by
  the log and the registers). Each run ends with the mode up (three
  stages, head 0 armed 2080x1235 at 154000 kHz, SOR0 `00002101`,
  0x610200 `2d0b001b`) and the fini's `49000008`:

  | Run | What happens | Sets |
  | --- | --- | --- |
  | `--fail-set 1` | the set fails, E7 (`490a001b`, 0x610030 `2a0`), fini and init again | 2 attempts |
  | `--fail-init 1`, `2`, `3` with `--fail-init-count 1` | the init fails, the channel idle (`49000008`), fini and init again | 2 attempts each |
  | `--fail-init 3` alone (every init of the run fails) | every init fails. MODE_SET answers 6, the engine is left idle (`49000008`, 0x6194e8 0) | none |
  | `--skip-super-at 3` (stage 3's request dropped) | the wait times out after 4000 ms with 0x610200 `8f0d001b`, 0x610030 `2b0`, nothing recorded: E4. One ack, the channel idle (`2d0b001b`), fini and init again | 3 attempts |
  | `--skip-super-at 2` (stage 2's request dropped) | timeout at `cb0d001b`, E4, the ack. Stage 3 arrives (+4002 ms) and runs during the drain, idle (`2d0b001b`), fini and init again | 3 attempts |
  | `--early-take` from the state a VM shutdown leaves (E2: `0d07001b`, 0x6194e8 `803`, INTR_1 `104`, head 0 800x525) once after a fini (`49000008`) and three times from a FULL release (`49070008`, `803`, `104`) | the first idle read (`4909001b` or `490a001b`) is taken as up and the set completes all the same | 1 attempt, 5 of 5 |

  The early take does not kill a set under Linux. In the VM it kills
  about every second one after a DOS box ("The core channel"). Without
  the hooks: `disp-init`, `native-set` with `--release leave`, `fini` and
  `full`, `disp-set --cycles 20` (20 sets of three stages, fini 32-33 ms
  each): no error line, no retry.
- **A dropped stage-1 request in the VM is E4, and rung 2 recovers it**
  (`DispTest` 0x0401 as a session's last test, the mode set to
  1024x768x16 for `gltest bpp=16 getproc`, the reference VM, card B,
  2026-12-03, judged by the log and the capture device). The set's first
  supervisor request was dropped. The wait timed out after 4000 ms with
  0x610200 `8f0d001b`, 0x610030 `20`, INTR_1 `4`, nothing recorded, and
  its ack without a stage left 0x610030 at `30`. Rung 0 failed (E4),
  rung 2's drain ran the two stages still to come and left the channel
  idle (`2d0b001b`), and rung 1's fini and init (the channel idle, busy
  once more, then `490a001b` after 526 us) set the mode: up at the third
  attempt, MODE_SET answered 0, gltest's 24 checks passed, and the set
  back to 1024x768x32 at its end came up at the first try. Give-up C was
  not reached. Under Linux the same drop (`disp-set --skip-super 1`) is
  E4 too when the set starts on an engine without a mode: one ack,
  stages 2 and 3 run, the channel idle (`2d0b001b`), twice, and with
  stages 1 and 2 dropped (`--skip-super 2`) stage 3 still comes. It is E5 when a mode is up before the set
  (`disp-set --keep` first): stage 2 runs with the old output's state
  ("missing IEDT RS for 01:01"), stage 3 never comes, and the engine
  stays at `8f0d0008` with 0x610030 `800002b0`, 2 of 2 (card B, Linux,
  2026-12-05). Give-up C has run on the fake card only
  (`core/tests/test_native.c`).
  With `DispTest` deleted the next VM start came up with no `[E]` or
  `[W]` line.

### What survives the VM's POST

Measured on card B, 2026-11-15, with `tools/vm/poststate.py` (the
registers through QEMU's monitor before the guest's first instruction,
again when SeaBIOS has locked the ROM shadow 2.9-3.7 s later, again on
the desktop, and the host's count of the card's interrupt line every
second). The states a Linux tool or a VM session leaves, and what the
next VM start makes of them:

| State | Before the start: 0x610200, 0x6194e8, INTR_1, 0x61002c, PMC_INTR_EN, 0x1708/0x170c | Boot |
| --- | --- | --- |
| L0, a VM session shut down from the desktop, then a Linux tool opened the card | `0d07001b`, `803`, `104`, 0, 1, linear | desktop after 29 s, 0 `[E]` |
| L0 without a Linux tool between (the everyday restart) | the same, BARs in VM mode (`80000422`/`80000420`) | desktop after 29 s, 0 `[E]` |
| L1, `native-set --release full` | `49070008`, `803`, `104`, 0, 0, linear | desktop after 29-31 s (twice) |
| L2, `disp-set --keep` (a channel left running with a mode) | `2d0b001b`, `15000000`, `004`, 0, 0, linear | desktop after 29 s |
| L3, `native-set --hold 60` killed with SIGKILL in the hold | `2d0b001b`, `15000000`, `004`, `370` (0x610028 `01810000`, the cursor channel `00010005`), 1, linear | desktop after 29 s |
| L4, a VM quit inside a full-screen DOS box (`0d07001b`, `803`, head 0 800x525), then `native-set` on Linux (set completes at the first try) | `49000008`, `15000000`, `004`, 0, 0, linear | desktop after 32 s |

(L0's PMC_INTR_EN 1 and BARs in VM mode are what a session left before
the quiesce at shutdown, below.)

- **The POST makes the same display engine out of all of them**:
  0x610200 `48070008`, 0x610010 1, 0x6194e8 `803`, INTR_1 `100`,
  0x610028, 0x61002c and 0x610030 0, PMC_ENABLE `c0110111`, the PRAMIN
  window at `3ff0`, head 0 at the monitor's preferred 2080x1235 with SOR0
  attached (`00002101`). Between the six, the dumps after the POST differ
  only in counters (0x1094, 0x610018, 0x616110, 0x616310, 0x616340/44,
  0x61c090-9c, 0x61c890-9c), the method ring's position
  (0x610600-0x61063c), 0x610cb4, the bus echo of unimplemented offsets,
  and in what the POST does not touch at all: **PMC_INTR_EN (0x140) and
  the BAR modes (0x1708, 0x170c) come through the bus reset and the POST
  as the last owner left them.** The engine's own interrupt enables
  (L3's `370`) do not survive it.
- **Every state boots**: the handover in 1-2 us, the mode up at the
  first try, no `[E]` line, no storm guard, no attempt or rung line, the
  card's interrupt line 6 interrupts further after 36 s. The engine state
  Linux leaves does not reach Windows.
- **A pending interrupt with nobody to take it hangs the next boot.** A
  session that leaves PMC_INTR_EN = 1 and BAR1/BAR3 in VM mode: after the
  next POST a read through BAR1 or BAR3 (here QEMU's monitor, 1024 words
  each at BAR3 + 17 MiB, BAR3 + 24 MiB, BAR1 + 1 MiB, BAR1 + 8 MiB, with
  the guest stopped) returns zeros and latches a fault: 0x100c90
  `80000000` (0x100c94 `00001866`: engine 6, BAR), PFIFO INTR (0x2100)
  bit 4 with 0x2140 `04000050`, PMC_INTR `00000100`. With PMC_INTR_EN
  still 1 the card asserts its line from then on. Windows runs for 11 s,
  then the host counts 53000 interrupts a second on the line for good:
  the VxD's load lines are on COM1 up to its first thermal tick (it has
  put the BARs back to linear, and it hooks the line only at the first
  client request), nv50.drv never starts (debugcon empty), nothing else
  is logged, the guest's IRQ 11 is pending and masked in turns. Windows is
  not dead but crawling: the interrupts are reflected into the System
  VM's real-mode handler (the CPU alternates between the VMM and V86
  0070:0390), and the VxD's load, 15 s into a normal boot, comes after
  about 180 s. The driver's storm guard cannot see it: the VxD is not
  the one taking the interrupts. `hmp quit` leaves the card asserting the
  line with no handler and the host's kernel answers `irq 16: nobody
  cared`, `Disabling IRQ #16` (three times, and the next VM start's vfio
  handler enables it again) (2026-11-15). That is the cause of the
  frozen boots of 2026-11-07 and 2026-11-09 (`docs/environment.md` 4.5:
  frozen after the VxD's init on every boot, `irq 16: nobody cared`,
  until the host rebooted or one `nv50tool disp-init` ran), when the
  Linux tools read VRAM through the dead VM's page tables after every VM
  session. Which access latched the bit on those days is not on record.
- **The pending bit survives the next start too.** With 0x100 `100`,
  0x140 1, 0x2100 `10` left as above, the next VM start stormed from
  second 12 again and not even the VxD's first line came. The
  POST clears 0x100c90 but neither PFIFO's bit nor PMC_INTR_EN, and it
  left the display half done (head 0 at 900x449, no SOR attached). One
  `nv50tool disp-init` clears it: 0x100, 0x140 and 0x2100 read 0 after
  it (0x2140 still `04000050`), and the VM then boots to the desktop in
  29 s (2026-11-15).
- **Every owner unarms**: `nv50_core_open` writes
  PMC_INTR_EN = 0 before anything else (nouveau's
  `nvkm_device_preinit`) and warns when it was armed. Every fini unarms
  whether it armed or not. The VxD quiesces the card when Windows
  goes down (`nv50_core_quiesce` at System_Exit for a shut down, at
  Device_Reboot_Notify for a restart, which sends no System_Exit): 0x140
  = 0, 0x1708 and 0x170c = 0, nothing of the display written. Measured in
  the VM with `poststate.py` (2026-11-15):

  | Case | Without the unarm and quiesce | With them |
  | --- | --- | --- |
  | the state as `nv50tool storm-state` makes it (a BAR fault pending, 0x140 = 1, BARs in VM mode, no fini), then a VM start | storm from second 12.5, 4.36 million interrupts in 96 s, no desktop. The VxD's first lines about 180 s after the start, the storm goes on | storm from second 13.5 until the VxD's open 263 s after the POST (12.9 million interrupts), its warning "PMC_INTR_EN 00000001 left armed by a previous owner (PMC_INTR 00000100 pending): unarmed", then 8 interrupts in 22 s. Desktop after 278 s, agent answers, 0 `[E]` |
  | what a shut down leaves, read before the next option ROM | 0x140 1, 0x1708/0x170c `80000422`/`80000420` | 0x140 0, both BARs 0, with 0x610200 `0d07001b`, 0x6194e8 `803`, head 0 800x525 unchanged |
  | a normal start after a shut down | desktop after 29 s | desktop after 29 s, 6 interrupts. The shut down powers off in 23 s |
  | a restart through the remote agent | (the next load finds the enable armed and the BARs in VM mode) | quiesced at message 17, desktop back after 54 s, no warning |
  | Start > Shut Down > "Restart in MS-DOS mode", then `exit` at the prompt (2026-12-04) | | messages 04 and 05 as at a shut down, quiesced at 05 (0x140 0, BARs 0 read at the prompt through QEMU's monitor), Windows and nv50.drv back 41 s after `exit`, no warning |

  A session that ends normally does not leave the trap set, and a read
  through BAR1/BAR3 after the next POST finds them linear (1024 of 1024
  words equal, no fault). An owner that dies without a fini (QEMU killed,
  a tool killed) with a source pending still makes the next boot spend
  four minutes in the storm before the VxD loads and ends it, because
  Windows starts taking the line (VPICD) long before it loads a display's
  VxD. On Linux any `nv50tool` command unarms at its open (`nv50tool
  info` after `storm-state`: 0x140 0, the source still pending and
  harmless).
- **On a PC the reset ends it.** The test PC reset by its button while
  `gldemo` drew at about 2000 frames a second started normally: no
  "left armed by a previous owner" warning, no storm guard, no `[E]`
  line, the desktop on both screens 9.4 s into the boot, the start
  recorded good (card A, 2026-12-05). The storm is the VM's, whose bus
  reset and POST keep PMC_INTR_EN
  ([decision log](../history.md#2026-12-05-p3-vm-only)).
- **"Restart in MS-DOS mode" shows its prompt on a PC.** On the test PC
  the prompt after Start > Shut Down > "Restart in MS-DOS mode" shows
  on the primary screen and works, and `win` brings Windows back on
  nv50.drv (card A, 2026-12-05). In the reference VM the capture device
  saw no signal at that prompt in four captures over a minute while DOS
  ran, and `exit` brought Windows back. Through QEMU's monitor head 0's
  timing read 800x525 on SOR0 (0x610afc `020d0320`, 0x610b70
  `00003101`) and the core channel the VBIOS's (0x610200 `0d07001b`,
  0x6194e8 `803`), as after a shut down (2026-12-04): the VBIOS's text
  raster, which the capture device does not always lock on ("The
  capture device"). A full-screen DOS box's prompt shows on the same
  device.
- The VBIOS POSTs differently over a card whose PMC_ENABLE is still the
  POST's `c0110111` at the start (no full init since, twice): 2.9 s
  instead of 3.6 s, head 0 at 900x449 (720x400 text) and no SOR attached
  at the moment SeaBIOS locks the shadow, against 2080x1235 on SOR0 after
  a driver's session. Both boot (2026-11-15).

## Flip pacing measured

| Measurement | Result | Evidence |
| --- | --- | --- |
| DirectDraw flips, VBE CRTC start, 640x480 at 60 Hz | 120 flips with DDFLIP_WAIT in 2005 ms (59.9 a second), 60 WaitForVerticalBlank(BLOCKBEGIN) in 1000 ms, GetScanLine 0..479 and DDERR_VERTICALBLANKINPROGRESS 7-9 % of the time (the blank's share) | ddtest, VM, 2026-11-02 |
| flips paced by the display | 59.8 a second by the host's clock. Donuts 600 flips in 10.04 s by the host's clock, all seen taken on the counter | VM, 2026-11-02 |
| Direct3D full screen at 640x480x16 | 59.76 fps flip-paced (Boids, EnvCube) | VM, 2026-11-03 |
| `ddtest vsync` in a 640x480 75 Hz mode | vsync on with a 120 fps limit: 75.4 a second (the refresh). Vsync off with a 120 fps limit: 119.9. NOVSYNC flips limited to 90: 89.9. Application vsync limited to 45: 45.2 (by time), to 25: 25.1 (every 3rd refresh, counted) | VM, 2026-11-10 |
| the analog monitor at 75 Hz | 60 vertical-blank waits in 800 ms (799 expected) | VM, 2026-11-09 |
| 3DMark2001 (native, vsync off, latest wins) | a start written every 14-17 ms (one per refresh), the take seen within ~1 ms of the take line on the counter, the GPU wait at the write ~2.5 ms | flip trace, VM, 2026-11-10 |

The guest's clocks (QPC, timeGetTime) run slow against the host under
load (3.8 % during Donuts: the HAL's 600-flip lines arrived 10.04 s
apart by the host's clock, 9.66 s by the guest's), so flip completion is
decided by the line counter, with time only as a fallback that keeps a
frame of margin (2026-11-02). That is a VM property.

## The display policy, as verified on the card

`docs/display-policy.md` (API 9). From Linux, both screens attached (the
capture device on port 1, the analog monitor on port 2), 2026-11-08:

- The probe finds port 1 digital "HJW HD TO USB" (DAC1 load: none) and
  port 2 analog "ENC EV2436W" (DAC2 load: seen).
- With the analog monitor primary the mode list offers 640x480 60/72/75,
  800x600 56/60/72/75, 1024x768 60/70/75, 1280x1024 60/75, 1600x1200,
  1920x1080 and 1920x1200 at 60 (DMT only: GTF would have added
  640x480@65/70 and others, which the monitor does not declare). Mode
  sets: 1024x768 at 85 asked -> 75 set (head 0 1312x800, 78.75 MHz, DAC2
  polarity ++), 1280x1024 "optimal" -> 75 (1688x1066, 135 MHz), 3
  supervisor stages, 0 errors each. With the capture device primary every
  size is offered at 60 only and set at its 1080p, centred by default
  (1024x768 1:1 at columns 448-1471).
- Primary port 2 (the analog monitor, 1024x768@75 on head 0, DAC2) with
  the capture device as secondary on head 1 (SOR0 SOR_SET_CONTROL 0x102,
  1080p, aspect): the capture shows the 1440x1080 pillarbox, and 8 bpp
  with the LUT on both heads right.
- DISP_IDENTIFY shows each port's number on its own screen ("1" on the
  capture device whether it is head 0 or head 1).
- Watched on the screens: `native-set --primary 2 --src 1024x768
  --refresh 60` shows colour bars and the monitor reports 1024x768 at
  60 Hz, and `--primary 1 --secondary on --identify` shows "1" on the
  capture device (head 0, 1080p) and "2" on the monitor (head 1,
  1024x768 at 75 Hz).
- In the VM with the analog monitor primary and Windows asking 85 Hz the
  VxD logs `85 Hz asked, port 2's screen takes 75 Hz` and sets 75
  (2026-11-09).
- Display Properties' refresh box follows what the VxD writes into the
  class key's `MODES` (`docs/ddi/runtime.md`): with the monitor on DVI-D
  (EDID range 59-61 Hz) it offers "Adapter default", "Optimal" and
  "60 Hz". With an analog screen without EDID the box is not there (VM,
  2026-11-15).

## Not understood

Hardware behaviour seen and not explained. The work items that would
settle them, where any, are in `docs/open-points.md` (section Display).

- **0x610200 bit 25**: set by an UPDATE pushed into the channel after the
  VBIOS's mode set ("Release and DOS boxes"), and what the engine does
  between the unstick and idle (0x610030 `0x2b0`, no interrupt, "The core
  channel").
- **What the VBIOS's 4F02h checks** before it answers 014F, and why its
  mode list loses every mode above 800x600 at its second mode set after
  the boot, in the VM and on the test PC, so that the return from a DOS box answers 014F
  for a larger desktop ("Mode sets"). The trace of a refused call shows no register read that
  differs from a working call and no DDC read: the decision rests on the
  VBIOS's own data, which the trace does not show. The test PC's VBIOS
  shrinks its list on the VBE path too ("Mode sets"), and there a
  4F02h after give-up B was refused for a mode the list held
  ("Recovering a wedged engine").
- **What the VBIOS's handshake on 0x61000c means**: its "unknown"
  script copies 0x610000's low half (`0110`) into 0x61000c and sets bit
  30 until the engine clears it. Without it, after the PDISPLAY reset,
  the core channel refuses UPDATE with RESERVED_METHOD ("Recovering a
  wedged engine"). nouveau runs the script after the init tables and
  notes that NVIDIA's driver runs it later.
- **Why the VBIOS drives 640x480 in a DOS box** after taking the engine
  from the driver, where after a POST it scales to the screen's native
  timing ("The DOS box's raster").
- **Where a scaled raster takes the display start** (the DOS box's
  800x600 in 640x480): measured for unscaled rasters only ("Display start
  (VGA CRTC)"). The `DosFlipTest` hook (`docs/testing.md`) finds the line
  on a screen.
- **What USEVM means to the display engine's ctxdmas** (why `0x0011003d`
  fails, "The core channel").
- **The unexplained bits of the TMDS diff**: 0x61c0e4 bit 13 (`80002300`
  vs `80000100`), 0x610090/98/a0 (0x82c/80c vs 0x80), 0x610c00-08 (5 vs
  2004), 0x610c38 (11 vs 9), 0x616110 bit 7, 0x616310 bit 1, 0x616404,
  0x616470: candidates for nouveau's HDMI/audio enable or its other
  channels. Also unexplained: 0x61b010 bits 28-29 in the two-head diff
  ("Heads, ORs and clocks").
- **Whether head 0 latches its own start at its blank while a two-head
  UPDATE waits for head 1** ("Heads, ORs and clocks"), and the depth of
  the EVO UPDATE queue (a second pending start).
- **How the head indexes the HIRES LUT** (8-bit components with
  interpolation towards the next entry, hence the 257th, and how R5G6B5
  is widened). The 16 and 32 bpp results agree on the capture device.
- **Whether VGA DAC port writes change the LUT in the direct-colour VBE
  modes** ("Palette"), moot on the native path.
- **Why the page tables of the last session's BAR VMs are dead after the
  POST** (a read through them faults), and what PFIFO INTR bit 4 is
  beyond "set with a BAR fault" (nouveau acks it without a name,
  `nv04_fifo_intr`) ("What survives the VM's POST").
- **Why the early take of a core channel does not kill a set under
  Linux** while it kills about every second one after a DOS box in the VM
  ("Recovering a wedged engine").
- **The capture device**: which setup makes it decode YCbCr, and whether
  other sinks mind a black border of the widths in "Scaling".
- **The first dark DAC-alone run** (right after plugging the monitor in,
  not reproduced, "Heads, ORs and clocks").
