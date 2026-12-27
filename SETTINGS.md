# W98NV50 settings

Here you find every setting of the driver: what it does, which values
it takes and where you change it. You have two ways to change most of
them, the driver's tabs in Display Properties and the command-line
program `NVSET.EXE`. A few switches for special cases are small
registry files in `C:\W98NV50`.

## The tabs

Right-click the desktop > Properties > Settings > Advanced... The
driver has three tabs there, in the second row:

- **Output**: the screen that shows the desktop, the scaling of digital
  screens, the second screen, and what the driver sends now.
- **Games**: vsync, the frame limit, anisotropic filtering,
  antialiasing and transparency antialiasing, for all games or for one
  ("Settings for one game" below). They apply to Direct3D and OpenGL
  games.
- **GeForce**: the fan mode, with the card's temperature and fan
  speed, a switch for DOS games, and "About" with the driver's
  version, the card, its memory and the display mode. "Copy" puts these
  lines on the clipboard. Please paste them into a report.

![The Output tab](docs/images/output-tab.png)

![The GeForce tab](docs/images/geforce-tab.png)

Nothing changes until you press Apply or OK. They apply what you
changed on all three tabs.

## Settings for one game

At the top of the Games tab, "Settings for:" says whose settings you
see. "All games" holds the general ones, for every game that has no
settings of its own.

![The Games tab](docs/images/games-tab.png)

To give a game its own settings:

1. Press "Add game..." and pick the game's EXE file.
2. Check the name for the list and press OK.
3. Choose the settings that this game needs. The others stay at
   "Default". In brackets you see what that is now, the setting for all
   games.
4. Press Apply, then start the game.

![Adding a game](docs/images/add-game.png)

"Remove" takes the game out of the list. It uses the settings for all
games again. The list has room for 64 games.

A game's own settings apply when it starts. If it runs already, start
it again. They belong to the EXE file in its folder: after you move or
rename the folder, add the game again.

**Launchers.** Many games start from a small program that then starts
another EXE, and the second one draws. Add either of them. A program
without an entry of its own takes the settings of the program that
started it, or of the one that started that. The nearest one in the
list counts, and its settings are not mixed with another's.

Some launchers close before the game shows its first picture. The driver
then takes the entry whose EXE is in the game's folder or in a folder
above it. If there are two in the same folder, it takes neither.

If a game still gets the settings for all games, add the EXE that
draws. To find it, run `NVLOG` after the
game ran, open `C:\NVLOG.TXT` (see `TROUBLESHOOTING.md`) and look for a
line like this:

    settings: C:\GAMES\QUAKE2\QUAKE2.EXE: the general settings

It names the EXE that draws. A Direct3D or DirectDraw game's line has
"pid" and a number before the path. With settings from the list the
line ends with the name there and what you set. "Started by" or "by the
folder of" names the launcher if they are its settings.

`NVSET` shows and changes the settings for all games only. `NVSET reset`
leaves the games' own ones alone.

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

Whether a game waits for the screen's refresh before it shows a new
picture. Vsync and the frame limit apply to Direct3D and DirectDraw
games in full screen, and to OpenGL games in full screen and in a
window.

- **Application-controlled** (the default): the game decides.
- **Always on**: every picture waits for the refresh. No tearing, and
  the frame rate does not exceed the refresh rate. This holds for
  full-screen games that copy their pictures to the screen too, such as
  Half-Life in Direct3D.
- **Always off**: no picture waits. The highest frame rate, with
  tearing. Use it for benchmarks.

It applies to the next game and within a quarter of a second to a game
that runs.

### Frame limit

At most this many pictures a second: none (the default) or 15 to 200
in steps of 5. With vsync off it caps what the game draws, which keeps
the card cool and old games at a sane speed. With vsync on, a limit
that divides the refresh rate shows every 2nd or 3rd refresh (30 at
60 Hz). Direct3D and DirectDraw games that copy their pictures to the
screen follow the limit only with vsync "Always on".

### Anisotropic filtering

Sharper textures on surfaces seen at a flat angle, such as floors and
roads. "Application-controlled" (the default) leaves it to the game.
2x, 4x, 8x or 16x force it for every texture a game filters. It applies
within a quarter of a second.

### Antialiasing (FSAA)

Smooth polygon edges. "Application-controlled" (the default) gives
DirectX 8 and OpenGL games what they ask for. 2x, 4x or 8x force it on
every Direct3D and OpenGL game. A level that does not fit the video
memory falls back to the next lower one. It applies to the next
full-screen game, not to one that runs. A game's own choice wins over
the forced level.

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

### The desktop's screen

"Show the desktop on:" says which of the card's ports shows the
Windows desktop, the primary screen, when more than one is connected:
port 1 (the default), port 2 or, on a card with three sockets, port 3.
The Output tab names the screen it found on each port. If the chosen
port has no screen, the lowest port with one shows the desktop. A
screen you plug into the chosen port later gets the desktop at the next
start of Windows, and "Current setup" says so. If the
chosen screen cannot show the desktop's mode, the change applies at
the next start of Windows.

### Second screen

"Same picture on a second screen" shows the desktop there too (clone
mode). Without the tick (the default) it stays dark. The tab tells you
when the second screen stays off because it cannot show the mode. A
full-screen DOS box shows on both screens either way. The card shows
two screens at a time. With three connected, the tab says which one
stays dark.

### Scaling

"Digital display scaling" says how a digital flat panel shows a mode
smaller than its own resolution, for each port:

- **Centred** (the default): the picture in the middle, unscaled, with
  black borders.
- **Full screen**: stretched to the whole panel.
- **Keep aspect ratio**: stretched as far as it goes without distortion.

An analog screen gets the mode's own timing and needs no scaling.

### Identify

Shows a big 1, 2 or 3 on each screen for 3 seconds, so you know which
port is which.

### Fan

- **Automatic** (the default): the driver follows the temperature
  curve or steps of the card's BIOS.
- **At least**: a minimum speed in percent. The fan still speeds up when
  the card gets hot, and the driver does not go below the minimum the
  card's BIOS names (27 % on the tested GTS 250, 35 % on the tested
  9800 GT).
- **Do not control**: the driver leaves the fan at the speed the card
  starts with (73 % on the tested GTS 250).

A change applies at once. On the GeForce 8800 GT a chip on the board
runs the fan by itself. The driver leaves it alone, and the GeForce
tab shows the group greyed with the temperature.

### Faster VESA graphics (DOS games)

A VESA game with a linear framebuffer draws into ordinary memory, the
shadow framebuffer, and the driver copies what changed to the card. This
helps most where a game reads its picture back or draws in columns. A
game that draws into the picture on show may tear. It is on by default.
If a VESA game shows a wrong picture, untick it on the GeForce tab. That
applies to the next DOS game, without a restart. The box is grey while
`MINIVDD0.REG` or `DOSFLIP0.REG` is in force.

### Rescan

A screen you plug in while Windows runs is found when you open the
Output tab, and every few seconds while it stays open. `NVSET rescan`
does the same. With "Same picture on a second screen" ticked it shows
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
- **The shadow framebuffer**, which has its switch on the GeForce tab
  ("Faster VESA graphics" above). `MINIVDD0.REG` and `DOSFLIP0.REG`
  turn it off too.

## The VESA fallback

If the driver's own mode setting fails on your screen, add this line
under `[display]` in `C:\WINDOWS\SYSTEM.INI` and restart:

    NativeDisplay=0

The driver then leaves the display modes to the card's BIOS (VESA
modes). Most of the acceleration stays. You lose the flat-panel
scaling choice and gamma. Remove the line to go back.

## Where the settings are kept

The driver keeps its settings in the registry under
`HKEY_LOCAL_MACHINE\Software\W98NV50\nv50`. Change them with the tabs
or `NVSET`, which also make them apply at once. A value that is absent
means the default.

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

Each game with settings of its own has a key under `Games` there, with
its `Path` and `Name` and those of the values `vsync`, `fps_max`,
`aniso`, `fsaa` and `taa` (0 off, 1 on) that you set for it.

The switch files set these values in the same key, each 1 by default:
`MiniVDD`, `DosFlip`, `DosRetrace` and `LfbWC`. "Faster VESA graphics"
is `ShadowLfb` there, 0 off, 1 on, 1 by default. `LogTo` is
0 by default (0 automatic, 7 with COM1).
`PalTextures` (0 off, 1 on, 1 by default) is the one value you set
yourself, with Regedit. Developers find the test switches in
`vxd/design.md` "Registry switches" in the source.
