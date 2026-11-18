# Display policy (owner-approved 2026-11-08)

A single-screen driver that can mirror to a second screen safely. Replaces
the tab's "Automatic / Digital / Analog / Both" and the `output` setting.

## Ports and screens

- The card's two DVI-I connectors are **port 1** (DCB connector 0) and
  **port 2** (DCB connector 1). On each port the driver detects the
  screen (EDID over DDC; else DAC load detection for analog) and its
  signal type by itself; there is no analog/digital choice.
- **Primary screen**: with one screen connected, that screen, whichever
  port it is on. With two, port 1, unless the tab declares port 2
  primary (setting `primary` = 1 | 2, default 1).
- **Secondary screen**: off by default (setting `secondary` = off | on),
  e.g. for multi-boot machines whose other OS handles two screens. When
  on, it shows the same picture as the primary on the **second display
  controller with its own timing**: a CRT may run at 85 Hz while a
  capture card on the other port runs at 60. It stays off when no timing
  inside its declared capabilities fits (below).
- Settings are stored **per port**, not per screen; the screen limits
  below are checked at every boot and mode set, so a port's history can
  never reach a screen that cannot take it.

## What a screen may receive

- **EDID present**: only timings inside its declared capabilities: for
  digital screens the modes it lists; for analog screens the range-limit
  descriptor (horizontal and vertical frequency, maximum pixel clock)
  and the listed modes.
- **Digital screens are always driven at their native (preferred)
  timing**; the desktop is placed into it by the GPU scaler (below).
- **Analog screens** get the desktop mode's own timing at the refresh
  the user picked in Windows (within range).
- **The refresh nobody picked** (the secondary screen; "Optimal" in
  Windows for the primary; owner 2026-11-09): the refresh of the screen's
  EDID preferred timing when that size is used, else the highest rate
  inside its range at or below the preferred timing's rate, clamped to
  the range. An analog LCD wants 60 (the EV2436W on VGA, preferred
  1920x1200 at 60, got 75 at 1024x768 as the secondary before this); a
  CRT whose preferred timing is 85 gets 85.
- **Unidentifiable screen** (no EDID): the user may go up to 1024x768 at
  60 Hz, never more; the first and the fallback mode is 640x480 at 60 Hz.
- **Fallback**: whenever the primary screen cannot take the stored
  desktop mode (another monitor, the other port), the driver starts in
  **640x480 at 60 Hz** and the user picks again.

## Windows' Display Properties

The resolution and refresh chosen there count. The driver refuses modes
and refresh rates the primary screen cannot take (`ValidateMode` and the
refresh query), so the lists only offer what fits; the INF still lists
every mode the card can do.

## Scaling (per port, applies to digital screens only)

- **Centered**: 1:1, black border (default).
- **Full**: stretched to the native timing.
- **Aspect**: largest size with the desktop's aspect ratio (1600x1200 on
  1920x1200: 1:1 with bars).
Analog screens never scale (they get the mode's timing).

## The GeForce tab, Display group

- Primary screen: Port 1 / Port 2 (each with the detected screen's EDID
  name and signal type; greyed with one screen).
- Second screen: show the same picture / off; a note when it stays off
  because nothing fits.
- Scaling for port 1 and port 2 (digital screens only).
- **Identify ports**: shows a large "1" / "2" on each port's screen for
  3 s (per-head, so a mirrored desktop still shows different numbers).

## Order of work

1. EDID capability parsing (range limits, listed modes), the clamp, the
   no-EDID limit, the 640x480 fallback; `ValidateMode` and the refresh
   filter in nv50.drv. The safety part, first.
2. Port model: primary/secondary settings (replacing `output`), primary
   selection rules, the per-port scaling (Centered/Full/Aspect).
3. Clone on two display controllers: head 1 drives the secondary with its
   own timing and scaler from the same framebuffer; flips update both
   heads; vsync, GetScanLine and the frame limit follow the primary.
4. The tab's Display group as above, with "Identify ports".

## Status (2026-11-08, API 9)

All four steps are in (commits `disp: policy:` and `tab:`), checked on the
card from Linux at register level and on the capture card
(docs/hw/STATUS.md "the display policy on the card"); not yet run in the
VM. Where the code had to decide something the text above leaves open:

1. **Limits** (core/disp/edid.c `nv50_edid_caps_parse`,
   `nv50_edid_check`). A range descriptor's integers are inside within
   half a unit below the minimum and a fifth of one above the maximum
   (59.94 Hz against "60"; DMT 1600x1200@65's 81.25 kHz is not inside
   "81"). An analog screen with range limits also takes the detailed
   timings it lists; without range limits only listed modes. Its timing
   for a desktop mode is VESA DMT (normal blanking) at the refresh asked,
   GTF only for a screen that declares GTF (the EV2436W does not). The
   no-EDID cap allows rates at or below 60 Hz (800x600 at 56 Hz too). A
   digital screen gets its preferred timing when one TMDS link carries it
   (165 MHz; dual link is untested), else its largest listed DTD that
   does. The DAC's 400 MHz is the analog ceiling whatever the EDID says
   (the EV2436W states 2000 MHz).
2. **Screens**: one EDID read per port (the connector's two DCB entries
   share the DDC lines); the signal type from the EDID's input byte;
   without an EDID an analog screen when the DAC load detect sees one.
   No screen at all: port 1 is driven blind, both signals at the no-EDID
   cap. Detection happens at boot (the first MODE_LIST). A screen plugged
   in or pulled later is seen when the GeForce tab is shown (and every
   4 s while it is; `DISP_RESCAN`, 2026-11-18), on every port but the
   primary's: it can become the second screen at once (the tab sends
   nv50.drv the settings escape when "show the same picture" is on, and
   the mode is set again), never the primary by itself. Head 0 stays on
   the port the session started with until the tab names another
   primary; the primary rule proper applies again at the next start.
   Hot-plug interrupts are not used. The primary rule and the
   fallback as above; a primary chosen in the tab that cannot take the
   desktop mode applies at the next start (then 640x480 at 60 Hz if it
   must) instead of being refused. `ValidateMode` keeps out what the
   primary cannot take; the refresh lists Display Properties offers are
   written by the VxD into the display class key's `MODES\bpp\w,h`
   default values ("60,72,75"), the Win9x DDK's format as remembered:
   **to verify in the VM** (the driver clamps the rate to what the
   screen takes whatever the list says).
3. **Clone**: head 1 drives the secondary with its own timing, scaler, OR
   and cursor channel (chid 8); both heads in one UPDATE. Such an UPDATE
   completes after the later of the two heads' vertical blanks (measured);
   flips with the second screen on may be paced by it: **to check in the
   VM**. Head 1 is turned off before the engine goes to the VBIOS (DOS
   box, shutdown) and comes back with the next mode set; on a PC the
   VBIOS has the engine before the driver hears of a DOS box, head 1 is
   then left as it is, and whether the second screen shows the DOS box
   depends on which port is the primary (2026-11-18,
   `docs/hw/display.md` "Release and DOS boxes"; open).
4. **The tab**: "Identify ports" points each head at its own picture of
   its port's number (white on dark grey) for 3 s; a flip or a mode set
   ends it early.
5. **The refresh nobody picked** (2026-11-09; core/disp/native.c
   `optimal_hz`, tested in core/tests/test_native.c `test_optimal` with
   both screens' EDIDs from ref/dumps and a synthetic CRT): the highest
   rate of the refresh list (56-120 Hz) the screen takes for the size
   that is at or below its preferred timing's rate, which at the
   preferred size is that rate itself (DMT timings at the list's rates;
   a preferred rate off the list, e.g. 59.94, rounds first); the lowest
   it takes when its preferred rate is under all of them; the highest
   when it has no preferred timing (no EDID: the 60 Hz cap). Used for
   the secondary always and for the primary's "Optimal"
   (NV50_REFRESH_OPTIMAL); the default (refresh 0) stays 60 Hz when it
   fits. Not yet run in the VM.
