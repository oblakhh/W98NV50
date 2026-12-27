# W98NV50 settings

Here you find every setting of the driver: what it does, which values
it takes and where you change it. You have two ways to change most of
them, the GeForce tab in Display Properties and the command-line
program `NVSET.EXE`. A few switches for special cases are small
registry files in `C:\W98NV50`.

## The GeForce tab

Right-click the desktop > Properties > Settings > Advanced... >
**GeForce**.

![The GeForce tab](docs/images/geforce-tab.png)

Nothing changes until you press Apply or OK. The tab has four groups:

- **Display**: the primary screen, the second screen, the scaling of
  each port and "Identify ports".
- **Direct3D and DirectDraw (full screen)**: vsync, the frame limit,
  anisotropic filtering, antialiasing and transparency antialiasing.
  Antialiasing, transparency antialiasing and anisotropic filtering
  apply to OpenGL games too.
- **Fan**: the fan mode, with the card's temperature and fan speed.
- **About**: the driver's version, the card, its memory and the
  display mode. Please copy these lines into a report.

## NVSET

`C:\W98NV50\NVSET.EXE` sets the same from an MS-DOS Prompt window.
`NVSET` alone shows every setting. Several settings fit on one line,
for example `NVSET vsync off fps 120`.

```
NVSET                             shows every setting
NVSET vsync app|on|off            vsync
NVSET fps none|15..200            the frame limit
NVSET aniso app|2|4|8|16          anisotropic filtering
NVSET fsaa app|2|4|8              antialiasing (FSAA)
NVSET taa on|off                  transparency antialiasing
NVSET primary 1|2|3               the primary screen's port
NVSET secondary on|off            the same picture on screen two
NVSET scale1 centre|full|aspect   port 1's scaling
NVSET scale2 centre|full|aspect   port 2's scaling
NVSET scale3 centre|full|aspect   port 3's scaling
NVSET fan auto|fixed N|vbios      the fan mode
NVSET fan                         shows the temperature and the fan
NVSET mode                        shows the desktop's mode
NVSET mode 800x600x16             sets the desktop's mode and keeps it
NVSET ports                       shows the ports and their screens
NVSET rescan                      looks at the ports again
NVSET reset                       every setting back to its default
```

`NVSET mode` also takes a refresh rate, as in `NVSET mode
1024x768x32@85`. It prints the mode it replaces, so you can put that
one back with the same command.

## What each setting does

### Vsync

Whether a full-screen game waits for the screen's refresh before it
shows a new picture.

- **Application** (the default): the game decides.
- **Always on**: every picture waits for the refresh. No tearing, and
  the frame rate does not exceed the refresh rate.
- **Always off**: no picture waits. The highest frame rate, with
  tearing. Use it for benchmarks.

It applies to the next full-screen game and within a quarter of a
second to a game that runs.

### Frame limit

At most this many pictures a second in full-screen games: none (the
default) or 15 to 200 in steps of 5. With vsync off it caps what the
game draws, which keeps the card cool and old games at a sane speed.
With vsync on, a limit that divides the refresh rate shows every 2nd
or 3rd refresh (30 at 60 Hz).

### Anisotropic filtering

Sharper textures on surfaces seen at a flat angle, such as floors and
roads. "Application's choice" (the default) leaves it to the game. 2x,
4x, 8x or 16x force it for every texture a game filters. It applies
within a quarter of a second.

### Antialiasing (FSAA)

Smooth polygon edges. "Application's choice" (the default) gives
DirectX 8 and OpenGL games what they ask for. 2x, 4x or 8x force it on
every Direct3D and OpenGL game. The tab shows how much video memory a
level costs at the desktop's mode. It applies to the next full-screen
game, not to one that runs. A game's own choice wins over the forced
level.

### Transparency antialiasing

FSAA smooths the edges of polygons and leaves the cutouts inside
textures jagged: leaves, fences, palm fronds, wire. This switch
smooths them too, in Direct3D and in OpenGL. It needs 4x or 8x FSAA,
forced here or chosen by the game, and it is off by default. It works
on cutouts a game draws with an alpha test. Cutouts a game blends stay
as they are.

### Paletted textures

Some games of the late 1990s use textures of 256 colours with a
palette. The driver converts them for the card. To turn this off, add
the DWORD value `PalTextures` = 0 with Regedit (see
"Where the settings are kept") and restart Windows.

### Primary screen

Which of the card's ports shows the Windows desktop when more than one
screen is connected: port 1 (the default), port 2 or, on a card with
three sockets, port 3. The tab names the screen it found on each port.
If the chosen port has no screen, the lowest port with one shows the
desktop. If the chosen screen cannot show the desktop's mode, the
change applies at the next start of Windows.

### Second screen

"Same picture" shows the desktop on the second screen too (clone
mode). "Off" (the default) leaves it dark. The tab tells you when the
second screen stays off because it cannot show the mode. A full-screen
DOS box shows on both screens either way. The card shows two screens
at a time. With three connected, the tab says which one stays dark.

### Scaling

How a digital flat panel shows a mode smaller than its own resolution,
for each port:

- **Centred** (the default): the picture in the middle, unscaled, with
  black borders.
- **Full screen**: stretched to the whole panel.
- **Keep aspect**: stretched as far as it goes without distortion.

An analog screen gets the mode's own timing and needs no scaling.

### Identify ports

Shows a big 1 or 2 on each screen for 3 seconds, so you know which
port is which.

### Fan

- **Automatic** (the default): the driver follows the temperature
  curve or steps of the card's BIOS.
- **Fixed**: a minimum speed in percent. The fan still speeds up when
  the card gets hot, and the driver does not go below the minimum the
  card's BIOS names (27 % on the tested GTS 250, 35 % on the tested
  9800 GT).
- **Do not control**: the driver leaves the fan at the speed the card
  starts with (73 % on the tested GTS 250).

A change applies at once. On the GeForce 8800 GT a chip on the board
runs the fan by itself. The driver leaves it alone, and the tab shows
the group greyed with the temperature.

### Rescan

A screen you plug in while Windows runs is found when you open the
GeForce tab, and every few seconds while it stays open. `NVSET rescan`
does the same. With the second screen set to "Same picture" it shows
the desktop at once. The desktop itself stays on the screen Windows
started on.

### The desktop's mode

Resolution, colours and refresh rate are Windows' own settings, in
Display Properties > Settings (the refresh rate under Advanced... >
Adapter). `NVSET mode` sets the same from the command line and stores
it, for games that take the desktop's colour depth.

## The switch files

Double-click one of these files in `C:\W98NV50`, answer Yes, and
restart Windows for it to take effect.

| File           | What it does                                       |
| -------------- | -------------------------------------------------- |
| `MINIVDD0.REG` | all of the driver's help for DOS boxes off         |
| `MINIVDD1.REG` | every DOS-box switch back to its default           |
| `DOSFLIP0.REG` | only the help for page-flipping DOS games off      |
| `DOSRETR0.REG` | only the longer retrace signal off                 |
| `LFBWC0.REG`   | the fast video memory for VESA DOS games off       |
| `LFBWC1.REG`   | the fast video memory on again                     |
| `SHADOW0.REG`  | the shadow framebuffer for VESA DOS games off      |
| `SHADOW1.REG`  | the shadow framebuffer on again                    |
| `LOGCOM1.REG`  | the driver's log on COM1 too (a null-modem cable)  |
| `LOGAUTO.REG`  | the log back to normal                             |
| `VGAMODE.REG`  | Windows starts on its plain VGA driver next time   |
| `NV50MODE.REG` | Windows starts on W98NV50 again next time          |
| `REMOVE.REG`   | removes the driver's registry entries              |

What the driver does for full-screen DOS boxes, and what each switch
turns off:

- **A clean switch and return.** The driver parks its display engine
  before the card's BIOS takes the screen and takes it back afterwards.
- **Both screens show the game**, whichever port is the primary.
- **Page flips in one step** (`DOSFLIP0.REG` turns it off). The card's
  BIOS changes a page-flipping game's display position in three steps,
  and the display can catch it half-written. The driver writes it in
  one step.
- **A longer retrace signal** (`DOSRETR0.REG`). Under Windows a game
  can miss the short vertical retrace signal and show a frame twice.
  The driver makes the signal last about 0.4 ms instead of 0.1 ms.
- **Fast video memory in VESA modes** (`LFBWC0.REG`). The driver makes
  the memory a VESA game draws into write-combined, so a row of pixels
  is written in a fraction of the time.
- **The shadow framebuffer** (`SHADOW0.REG` turns it off). A VESA game
  with a linear framebuffer draws into ordinary memory, and the driver
  copies what changed to the card. This helps most where a game reads
  its picture back or draws in columns. A game that draws into the
  picture on show may tear. If a VESA game shows a wrong picture, try it
  with this switch off.

## The VESA fallback

If the driver's own mode setting fails on your screen, add this line
under `[display]` in `C:\WINDOWS\SYSTEM.INI` and restart:

    NativeDisplay=0

The driver then leaves the display modes to the card's BIOS (VESA
modes). Most of the acceleration stays. You lose the flat-panel
scaling choice and gamma. Remove the line to go back.

## Where the settings are kept

The driver keeps its settings in the registry under
`HKEY_LOCAL_MACHINE\Software\W98NV50\nv50`. Only the driver writes
them, so change them with the tab or `NVSET`, which also make them
apply at once. A value that is absent means the default.

| Value       | Setting                   | Values                        |
| ----------- | ------------------------- | ----------------------------- |
| `vsync`     | vsync                     | 0 application, 1 on, 2 off    |
| `fps_max`   | frame limit               | 0 none, 15 to 200             |
| `aniso`     | anisotropic filtering     | 0 application, 2, 4, 8, 16    |
| `fsaa`      | antialiasing              | 0 application, 2, 4, 8        |
| `flags`     | transparency antialiasing | bit 0: 1 on                   |
| `primary`   | primary screen            | 1, 2 or 3 (the port)          |
| `secondary` | second screen             | 0 off, 1 same picture         |
| `scale1`    | port 1's scaling          | 1 centred, 2 full, 3 aspect   |
| `scale2`    | port 2's scaling          | the same                      |
| `scale3`    | port 3's scaling          | the same                      |
| `fan_mode`  | fan mode                  | 0 auto, 1 fixed, 2 left alone |
| `fan_fixed` | the fixed fan minimum     | percent, 0 to 100             |

The switch files set these values in the same key, each 1 by default:
`MiniVDD`, `DosFlip`, `DosRetrace`, `LfbWC` and `ShadowLfb`. `LogTo` is
0 by default (0 automatic, 7 with COM1).
`PalTextures` (0 off, 1 on, 1 by default) is the one value you set
yourself, with Regedit. Developers find the test switches in
`vxd/design.md` "Registry switches" in the source.
