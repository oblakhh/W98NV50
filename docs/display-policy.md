# Display policy

What the driver shows on which screen: the card's ports, the primary and
the second screen, which timings a screen may receive, scaling, and the
driver's Output tab. It is the user-facing rule set the native
modesetting (`core/disp/`, API 10) implements; the code's contracts are in
`core/disp/design.md` and what the card does when the policy runs is in
`docs/hw/display.md` "The display policy, as verified on the card". The
policy replaced the tab's earlier "Automatic / Digital / Analog / Both"
choice and the `output` setting (2026-11-08).

A single-screen driver that can mirror to a second screen safely.

## Ports and screens

- A **port** is one of the card's sockets: **port 1** is the DCB's
  connector 0, **port 2** connector 1, **port 3** connector 2. A DVI-I
  socket carries an analog and a digital signal, a VGA or an HDMI socket
  one of them. The GTS 250 and the 8800 GT have ports 1 and 2, both
  DVI-I, the 9800 GT has all three (`docs/hw/9800gt.md` "Outputs"). A
  port the board does not have is not shown anywhere. On each port the
  driver detects the
  screen (EDID over DDC; else DAC load detection for analog) and its
  signal type by itself; there is no analog/digital choice.
- **Primary screen**: with one screen connected, that screen, whichever
  port it is on. With more, the port the tab names (setting `primary` = 1
  | 2 | 3, default 1) when it has a screen, else the lowest port with
  one.
- **Secondary screen**: off by default (setting `secondary` = off | on),
  e.g. for multi-boot machines whose other OS handles two screens. When
  on, it shows the same picture as the primary on the **second display
  controller with its own timing**: a CRT may run at 85 Hz while a
  capture device on the other port runs at 60. It stays off when no
  timing inside its declared capabilities fits (below). It is the lowest
  port with a screen other than the primary's.
- **A third screen stays dark**: the card has two display controllers.
  The tab says which port that is.
- Settings are stored **per port**, not per screen; the screen limits
  below are checked at every boot and mode set, so a port's history can
  never reach a screen that cannot take it.
- **Detection**: one EDID read per port (the connector's two DCB entries
  share the DDC lines); the signal type from the EDID's input byte;
  without an EDID an analog screen when the DAC load detect sees one. No
  screen at all: the port the VBIOS drives at that moment is driven
  blind, else port 1, with every signal it has at the no-EDID cap. A
  screen that answers no DDC so keeps the socket on which it showed the
  start-up screens. Detection happens at boot (the first MODE_LIST).
- **The socket's name** (DVI, VGA, HDMI) stands beside the port number in
  the tab and in `NVSET ports` when the VBIOS's connector table names
  each kind at most once. A card with two DVI-I sockets gets no names.
- **Screens plugged in or pulled later** are seen when the Output tab is
  shown, and every 4 s while it is (`DISP_RESCAN`), on every port but the
  primary's: such a screen can become the second screen at once (the tab
  sends nv50.drv the settings escape when the second screen is on,
  and the mode is set again), never the primary by itself. Head 0 stays
  on the port the session started with until the tab names another
  primary; the primary rule proper applies again at the next start. The
  tab shows the setting's port chosen and names it as the next start's
  in "Current setup".
  Hot-plug interrupts are not used.
- A primary chosen in the tab that cannot take the desktop mode applies
  at the next start (then 640x480 at 60 Hz if it must) instead of being
  refused.

## What a screen may receive

- **EDID present**: only timings inside its declared capabilities: for
  digital screens the modes it lists; for analog screens the range-limit
  descriptor (horizontal and vertical frequency, maximum pixel clock)
  and the listed modes.
- **Digital screens are always driven at their native (preferred)
  timing**; the desktop is placed into it by the GPU scaler (below). The
  preferred timing is used when one TMDS link carries it (165 MHz; dual
  link is not used), else the largest listed detailed timing that
  one link carries.
- **Analog screens** get the desktop mode's own timing at the refresh
  the user picked in Windows (within range): VESA DMT (normal blanking)
  at the refresh asked, GTF only for a screen that declares GTF. An
  analog screen with range limits also takes the detailed timings it
  lists; without range limits only listed modes. The DAC's 400 MHz is
  the analog ceiling whatever the EDID says (one tested monitor states
  2000 MHz).
- **Range limits are read with a tolerance**: a range descriptor's
  integers count as inside within half a unit below the minimum and a
  fifth of one above the maximum (59.94 Hz is inside "60"; DMT
  1600x1200@65's 81.25 kHz is not inside "81") (`core/disp/edid.c`
  `nv50_edid_caps_parse`, `nv50_edid_check`).
- **The refresh nobody picked** (the secondary screen always; "Optimal"
  in Windows for the primary, `NV50_REFRESH_OPTIMAL`): the highest rate
  of the refresh list (56-120 Hz) the screen takes for the size that is
  at or below its preferred timing's rate, which at the preferred size is
  that rate itself (DMT timings at the list's rates; a preferred rate off
  the list, e.g. 59.94, rounds first); the lowest it takes when its
  preferred rate is under all of them; the highest when it has no
  preferred timing (no EDID: the 60 Hz cap). An analog LCD so gets 60 (a
  1920x1200 LCD on VGA whose preferred timing is 60 Hz), a CRT whose
  preferred timing is 85 gets 85. The default (refresh 0) stays 60 Hz
  when it fits (`core/disp/native.c` `optimal_hz`, tested in
  `core/tests/test_native.c` `test_optimal` with two real EDIDs from
  `ref/dumps` and a synthetic CRT).
- **Unidentifiable screen** (no EDID): the user may go up to 1024x768 at
  60 Hz, never more (rates at or below 60 Hz, 800x600 at 56 Hz too); the
  first and the fallback mode is 640x480 at 60 Hz.
- **Fallback**: whenever the primary screen cannot take the stored
  desktop mode (another monitor, the other port), the driver starts in
  **640x480 at 60 Hz** and the user picks again.

## Windows' Display Properties

The resolution and refresh chosen there count. The driver refuses modes
and refresh rates the primary screen cannot take (`ValidateMode` and the
refresh query), so the lists only offer what fits; the INF still lists
every mode the card can do. The refresh lists Display Properties offers
are written by the VxD into the display class key's `MODES\bpp\w,h`
default values ("60,72,75") after each MODE_LIST whose verdicts changed
(`vxd/registry.c`; what Display Properties makes of them:
`docs/ddi/runtime.md`); the driver clamps the rate to what the screen
takes whatever the list says.

## Scaling (per port, applies to digital screens only)

- **Centered**: 1:1, black border (default).
- **Full**: stretched to the native timing.
- **Aspect**: largest size with the desktop's aspect ratio (1600x1200 on
  1920x1200: 1:1 with bars).

Analog screens never scale (they get the mode's timing).

## Clone on two display controllers

Head 0 drives the primary; head 1 drives the secondary with its own
timing, scaler, output and cursor channel (chid 8), from the same
framebuffer; both heads go in one UPDATE, so flips update both heads.
Vsync, GetScanLine and the frame limit follow the primary. Such an
UPDATE completes after the later of the two heads' vertical blanks
(`docs/hw/display.md` "Heads, ORs and clocks"), so flips with the second
screen on may be paced by it.

Head 1 is turned off before the engine goes to the VBIOS at shutdown.
For a full-screen DOS box the driver puts the second screen's output on
head 0 before the VBIOS's mode set (`DosSecond`, default on; off: head 1
is turned off), so the DOS program shows on both screens; the VBIOS
keeps a connected screen's output there (`docs/hw/display.md` "Release
and DOS boxes"). Head 1 comes back with the next mode set.

## The Output tab

- "Show the desktop on:": one line per port the card has (each with its
  socket where it has a name, the detected screen's EDID name and signal
  type; greyed with one screen, and a port without a screen always).
  Beside it the scaling of the port (digital screens only).
- "Same picture on a second screen", and a line that names its port and
  the port of a third screen, or says why it stays off.
- "Current setup": the desktop's mode and the timing of its screen.
- **Identify**: shows a large "1", "2" or "3" on each driven port's screen for
  3 s (per-head, so a mirrored desktop still shows different numbers):
  each head points at its own picture of its port's number (white on
  dark grey); a flip or a mode set ends it early.
