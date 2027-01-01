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

- **An HDMI screen can stay dark in a full-screen DOS box** when a second
  screen is on. The capture device shows a picture only as the primary
  beside a DVI screen (`docs/hw/9800gt.md` "Outputs"). The VBIOS sets the
  sync polarities for one output only, which may be the cause. It is
  settled when the second output gets polarities the device takes, or
  when that is ruled out.
- **Part of a DXT texture with mip levels can keep old texels** after a
  game rewrites a piece of it. The driver copies the locked box in every
  level. Where the box halved for a level does not start on the edge of a
  4x4 block, the copy takes one column or row of blocks too few, and the
  old texels show at a distance. It is the same for 2D and for volume
  textures (`d3dtex_blt` and `d3dtex_volume_blt` in
  `hal32/d3d/texture.c`). A lock of the whole level is right. It is
  settled when both round the box outwards to whole blocks, with a DXT
  case in `hal32/tests/test_volume.c`.
- **Glows brighten their dark edges in 16-bit games.** A layer a game adds
  to the picture (ONE, ONE) should change nothing where it is black. With
  the dither on it lifts the brighter background by one level, 20 to 30
  of 31 in red and blue and 48 to 62 of 63 in green, so the layer's
  rectangle can show faintly (`docs/hw/3d.md` "ROP: writing colour"). No
  game has been looked at for it. It is settled when the additive blends
  have a form of the dither of their own, as SRCALPHA, INVSRCALPHA has
  (`hal32/d3d/dblend.h`), and the line "a dithered black layer with ONE,
  ONE" of `d3dtest dither` shows zeros alone.
- **A picture that a game draws once can stay hidden with V-sync off.**
  The last picture before a game stands still then waits for the game's
  next call, and the old one stays on the screen. It is the likely reason why
  3DMark2000 misses some titles of its later tests. A loading screen or
  a menu can do the same. V-sync on avoids it. The
  flip only notes its start when the display has not taken the one
  before, and nothing but the HAL's next call writes it
  (`hal32/design.md` section 7, "latest wins"). It is settled when a
  waiting start reaches the screen by itself, for example by a time-out
  in the VxD.
- **Halo shows no bullet marks.** The game greys out its "Decals" setting.
  It offers it only with the caps of DirectX 9's depth bias, and d3d9.dll
  takes those away from a driver of DirectX 8 level (`docs/ddi/runtime.md`
  section 8). It is settled when the driver answers D3DCAPS9 and serves
  what the runtime then asks of it.

## Checks

- **The fan's trip mode has not been seen to raise the fan.** The GeForce
  9800 GT's fan should get faster from 70 C on (`docs/hw/9800gt.md` "Fan
  and temperature"), and no test has made the card that hot. It is
  settled when the log's `therm:` lines show it rise and fall.
