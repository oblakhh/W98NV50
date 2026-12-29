# Plan: a third connector

The native display path drives two sockets of a card. The GeForce
9800 GT has three, and its HDMI socket is the one left out
(`docs/hw/9800gt.md` "Outputs"). With this plan every socket of a
supported card can show the desktop. At most two screens are on at a
time, as today: the card has two display controllers.

## 1. What a user sees today

With HDMI as the only screen the start-up screens show. The picture
goes when the driver sets its mode: it finds no screen on its two
ports, drives port 1 blind and detaches the output the VBIOS used
(section 2). A screen plugged into HDMI while Windows runs stays dark.

## 2. The probe (step S0, done)

Read on the 9800 GT in the reference host, the capture device on its
HDMI socket, 2026-12-22:

| Question | Answer |
| --- | --- |
| Does the VBIOS drive HDMI? | Yes, after a restart of the guest: text screens and the VBE desktop, on SOR1, head 0, protocol 1 (0x610b78 = `00000101`), single-link TMDS. At the first start after the host's boot HDMI had no signal for the first minute, not explained |
| What does the driver do with it? | `SOR1 drives dcb 3 ... at takeover`, then `port 1 is driven blind`, then `detaching SOR1`: the signal ends there |
| Does our DDC read the socket? | Yes: I2C 2 (port 0xe180) answers, 256 bytes, preferred 1920x1080 at 148.5 MHz (`nv50tool disp-probe`) |
| Does our mode setting drive it? | Yes: `nv50tool disp-set --out 3` shows the test bars at 1920x1080 on the capture device, the eight colours right, 3 supervisor stages, 0 errors |

So `core/disp`'s mode set, its VBIOS scripts and its DDC code need no
change. What is missing is the third port in the policy above them.

## 3. Design

- **Three ports.** `NV50_NATIVE_PORTS` becomes 3. A port is a DCB
  connector, 0 to 2, as before: port 3 is connector 2. Ports a board
  does not have stay empty and are not shown.
- **The primary.** With one screen, that screen. With more, the port
  the setting names if it has a screen, else the lowest port with one.
  For two ports this is today's rule.
- **The second screen** is the lowest other port with a screen.
  `prim ^ 1` in `native.c` goes. Three screens connected: the third
  stays dark, and the GeForce tab says so.
- **No screen found.** The port the VBIOS drives at takeover is driven
  blind, else port 1. Today it is always port 1. A screen that answers
  no DDC then keeps the socket on which it showed the start-up screens.
- **The rescan** looks at every port but the primary's, as today.
- **The interface.** `disp_ports_out.port[3]`, `mode_set_in.scale3`,
  `nv50_settings.scale3`, `primary` 1 to 3. The structures grow, so
  `NV50CORE_API_VERSION` becomes 10 (CLAUDE.md rule 3).
- **The settings.** The registry gets `scale3`. A stored `primary`,
  `scale1` and `scale2` keep their meaning: an update changes nothing
  on a card with two sockets.
- **The names.** The tab and `NVSET ports` name a socket by the
  VBIOS's connector table when it has one entry per kind (DVI, VGA,
  HDMI), beside the port number. On the 9800 GT the table's entries 0
  and 1 are the other way round from the DCB's, so a name is shown only
  where the DCB's outputs fit it: an entry with a TMDS output is not
  called VGA.

**Out of scope.** Three screens at once. Sound over HDMI and
InfoFrames (the signal stays DVI's). Dual-link TMDS. Hot-plug
interrupts.

## 4. Steps

| Step | What | Check |
| --- | --- | --- |
| S0 | the probe | section 2 |
| S1 | `core/disp`: three ports, the primary and second-screen rules, the blind rule, API 10 | `test_native` on the 9800 GT's DCB (one, two and three screens on every port), on the GTS 250's, the 8800 GT's and the XFX GTS 250's. The present cases unchanged |
| S2 | the clients: `nv50.drv`, the VxD's settings, `nv50tool native-set --primary 3 --scale3`, `NVSET` | `make test`, `make win98`, settings written by 0.13.0 read back alike |
| S3 | the GeForce tab: the third port, its scaling, the socket's name, "a third screen stays dark" | pictures of the tab with two and with three ports |
| S4 | the 9800 GT in the VM: HDMI alone from the start on, mode changes, a full-screen DOS box and back, the scaling modes, a restart | the capture device, `gates.sh`, `make hw-test` |
| S5 | no regression: the GTS 250 and the 8800 GT | `gates.sh`, `make hw-test`, both ports of the GTS 250 |
| S6 | hands-on: two screens on the 9800 GT (DVI and HDMI, VGA and HDMI), the second screen on and off, HDMI plugged in while the tab is shown | the owner of the card, at the PC |
| S7 | the documents: `docs/display-policy.md`, `docs/hw/9800gt.md`, the user documents, the known limit and the open point go | `make doc-check` |

`tools/vm/capshot.py` takes the test bars for a DVI frame and swaps
their colours. S4 gets a switch that says what the frame is.

## 5. Exit criteria

1. The 9800 GT with HDMI alone shows the desktop from the start on, at
   the screen's own mode, and again after a DOS box.
2. Every pair of its three sockets shows the desktop on both screens.
3. The GTS 250 and the 8800 GT behave as before: the same log lines for
   ports, primary and modes, the gates and `make hw-test` pass.
4. A PC updated from 0.13.0 keeps its primary, second screen and
   scaling.

## 6. Risks

- **A wrong blind port** on a card whose VBIOS lights a socket nobody
  watches. It is what the user saw during the start, so it is never
  worse than today's fixed port 1.
- **An old client with a new core**, or the other way round, after a
  half-done update. The version check refuses it loudly, as with every
  API change.
- **The tab's page is full.** A third scaling row needs space, or one
  scaling control for the port chosen.

## 7. Results of S1 to S4 (2026-12-23)

HDMI alone shows the desktop from the start on, in every mode and
scaling tried, through mode changes, DOS boxes and restarts. The gates,
the paletted and fill tests, `gltest` and `make hw-test` pass on the
9800 GT, but for one pixel of `d3d8test video` in some runs, as with
0.13.0: that card's memory, not the driver. A second and a third screen were made up with `RescanTest`.

For two sockets nothing changes: the core of 0.13.0 and this one, given
the same requests on the ROMs of the GTS 250 and the 8800 GT, answer
alike and log the same but for the wording of the blind rule and two
more registers in the probe's line. The tab with two ports is the same
picture.

Where the work differs from sections 2 and 3:

- **The names** follow from a port's DCB entries, not from the
  connector table's order. By order the 9800 GT's DVI and VGA sockets
  would have had no names.
- **`disp_ports_out.blind`** is the number of the blind port.
- **`NVSET ports`** did not exist and is new.
- **The dark first start** is most likely the capture device: it does
  not always lock on the 25 MHz raster of the text screens. A later
  start and some DOS boxes were dark there too, with the card's
  registers as in the good ones. The desktop always showed.
