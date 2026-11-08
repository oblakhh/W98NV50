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
