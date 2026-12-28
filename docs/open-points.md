# Open points

Here is what we know to be wrong or untested in W98NV50. A point belongs
on this list when it is a defect a user can meet, a risk for the PC or
the picture, or a check that a release needs. An idea, or a rare case
without a known game, does not. If you'd like to help, start here.

Open items live here and nowhere else. When you settle one, move its
fact into the reference document and delete the entry, in the same
commit. Limits we chose are in `TROUBLESHOOTING.md` "Known limits",
hardware behaviour we cannot explain is under "Not understood" in the
documents of `docs/hw/`, and the larger work is in
[roadmap.md](roadmap.md).

## Defects

- **Duke Nukem 3D can freeze after a switch to the desktop.** On the test
  PC at 800x600 it hangs on the return after the Windows key, with and
  without the shadow framebuffer and sound. Closing the DOS box helps. The
  VM does not show it, so the driver's part is not known. It is settled
  when the test PC has run it with `MiniVDD` 0.
- **The program cache starts again as a whole** when its 160 places are
  full (`hal32/design.md` 22). In a match of the UT2003 demo that happens
  about every 30 seconds, and one frame then most likely takes 27 to 41
  ms instead of about 10. It is settled when the cache holds more
  programs or drops only unused ones, and the botmatch shows no such
  frame.
- **An HDMI screen can stay dark in a full-screen DOS box** when a second
  screen is on. The capture device shows a picture only as the primary
  beside a DVI screen (`docs/hw/9800gt.md` "Outputs"). The VBIOS sets the
  sync polarities for one output only, which may be the cause. It is
  settled when the second output gets polarities the device takes, or
  when that is ruled out.
- **OpenGL after a DOS box on the VESA fallback.** With `NativeDisplay=0`
  a new OpenGL context can fail: the log shows `CACHE_ERROR - ch 127`, and
  the first fence does not pass (the VM, 2026-12-03). The log lines also
  come without a DOS box. The native path is fine. It is settled when
  `gltest swap` and `tools/vm/gl-dosbox.sh` pass there.
- **The Unreal Special Edition demo's fault at exit through Glide.** It
  ends in "illegal operation" after the game has closed, and the driver's
  log is clean. It is settled when the same exit has run in the VM or on
  another driver.

## Checks

- **To verify: the shadow framebuffer beyond the Build engine.** It is on
  by default (`vxd/design.md` section 11). Missing on the test PC:
  `VBEPACE 10 vmrdx` and its phases `a b 2 k`, a game that draws without
  flips, one that flips through INT 10h 4F07h, one in a high-colour mode,
  and a DirectDraw program in the background while a DOS game starts,
  whose video memory from 256 KB to 8 MB is zeroed.
- **The fan's trip mode has not been seen to raise the fan.** The GeForce
  9800 GT's fan should get faster from 70 C on (`docs/hw/9800gt.md` "Fan
  and temperature"), and no test has made the card that hot. It is
  settled when the log's `therm:` lines show it rise and fall.
- **Tearing of the OpenGL swap** has not been looked at. `gldemo` draws a
  bar that crosses the picture once a second. It is settled when someone
  has watched it on the test PC with V-sync on and off, and the result is
  in `gl/design.md` 6.
