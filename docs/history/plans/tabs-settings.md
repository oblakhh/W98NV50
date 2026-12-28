# Plan: three tabs, and settings per game

The driver's one "GeForce" tab becomes three: **Output**, **Games** and
**GeForce**. The Games tab then learns settings for a single game. Both
steps are fit for release by themselves.

## 1. Why

- The tab is 312 dialog units high. On an 800x600 desktop OK and Apply
  lie below the screen's edge.
- A setting that one game needs applies to all of them today. Incoming
  wants a frame limit, Driver wants V-sync on, and the rest neither.
- The shadow framebuffer can only be switched with a `.REG` file.

## 2. What the user sees

Every page is 256 dialog units wide, as today, and at most 218 high.
All positions are fixed in the dialog templates. Windows scales them with
the font, the sheet cannot be resized, and no code of ours lays anything
out. Windows shows five tabs of its own, so ours stand in a second row.

**Output**

| Group | Controls |
| --- | --- |
| Desktop | "Show the desktop on:", a radio button per socket ("1 DVI: name (digital)"). Beside each a list under "Digital display scaling:" |
| Second screen | the checkbox "Same picture on a second screen", and a line that names its socket and the one that stays dark |
| Current setup | the desktop's mode, the timing of the screen, "Identify" |

The driver chooses the second screen, as today: the lowest socket with a
screen besides the desktop's.

**Games**

| Part | Controls |
| --- | --- |
| "Settings for:" | a list with "All games" and the games added, "Add game...", "Remove". Below it the chosen game's full path |
| Frame rate (Direct3D and DirectDraw, full screen) | lists for V-sync and the frame limit ("30 frames per second") |
| Picture quality (Direct3D and OpenGL) | lists for antialiasing (FSAA), transparency antialiasing and anisotropic filtering |

"Application-controlled" replaces "Application" and "Application's
choice". For a single game each list starts with "Default (...)", which
names in brackets what "All games" has.

"Add game..." asks for the EXE, then for a name. The name is filled in:
the product name from the EXE's version block, else the folder's name.

**GeForce**

| Group | Controls |
| --- | --- |
| Fan | automatic, "At least: N %", do not control, the temperature and the speed |
| DOS games | the checkbox "Faster VESA graphics (shadow framebuffer)", with a line that says when to turn it off |
| About | version, card, memory, desktop and display path, one per line, and "Copy", which puts these lines on the clipboard |

## 3. How it works

### 3.1 The pages

One handler adds three pages (`AddPages` calls the sheet's callback once
for each). Each page has its own `PSN_APPLY` and sends only the controls
the user changed on it, over the VxD's current copy, as the one page
does today. So the pages cannot undo each other. Only Output sends the
settings escape. The rescan runs while Output is shown, the temperature
is read while GeForce is shown.

When Apply fails on a page that is not shown, the page answers
`PSNRET_INVALID`, and the sheet turns to it with its message. The pages
after it keep their changes until the next OK.

The frame limit's list has every value of today: none, and 15 to 200 in
steps of 5. `struct nv50_settings`, its registry values, `NVSET` and
`NV50CORE_API_VERSION` do not change.

ADVAPI32 joins the tab's imports. comdlg32 (the choice of the EXE) and
version.dll (the product name) are bound at run time, as comctl32 is.

### 3.2 The checkbox for DOS games

It writes `ShadowLfb`, and creates the key when it is not there. The VxD
reads the value at `Init_Complete` and at a MODE_SET, and entering a DOS
box brings none. So the page then sends SETTINGS_SET with nothing
changed, and the VxD's handler reads the mini-VDD's switches again
(`vxd_minivdd_switches`, task time). That works on the VESA fallback too.

The tab reads the value as the VxD does: absent is on, a DWORD or a
decimal string. The checkbox is grey, with the reason, while `MiniVDD` or
`DosFlip` is 0.

### 3.3 Where a game's settings are kept

`HKLM\Software\W98NV50\nv50\Games\NNNN`, one key a game, at most 64:

| Value | Meaning |
| --- | --- |
| `Path` | the EXE's full path in the long form |
| `Name` | the name in the list |
| `vsync`, `fps_max`, `aniso`, `fsaa`, `taa` | only those that differ from "All games". Absent means Default. `taa` is 0 or 1, the bit `NV50_FLAG_TAA` |

The tab writes these keys and the two drivers read them. The VxD has no
part in it. `REMOVE.REG` deletes them with the rest. With 64 games "Add
game..." is grey.

### 3.4 How a game is recognised

By its full path, since many games are called `GAME.EXE`. Windows reports
a program's path in the long form, however it was started
(`docs/ddi/runtime.md` section 10). The tab stores that form. A driver
compares the two, capitals or not. It never touches the disk for that: a
CD that has stopped would hold up every program that draws.

A program without an entry of its own takes the settings of the program
that started it, or of the one that started that, and so on. The nearest
entry counts, as a whole: two entries are never mixed. So adding a game's
launcher is enough. One that has ended before the game draws has no path
any more. Then the entry counts whose EXE is in the game's folder or in
one above it: the nearest, and none if two are equally near. A drive's
root does not count.

Both drivers take the paths and the parents from one process snapshot of
Toolhelp (`hal32/games.h`), nv50gl.dll in its `DllMain`, nv50hal.dll at
the program's first entry that needs the settings. Inside a HAL entry
`GetModuleFileNameA` can wait for a thread that waits for the Win16 lock,
and Windows then stops.

`core/profile.c` holds what needs no Windows: comparing two paths (ASCII
letters folded, no USER32), finding a program and its parent in the list
of processes, and laying a game's values over the general
ones, clamped as every setting. It is tested on the host and builds with
both compilers.

A game that is moved has to be added again. The same file reached by
another drive letter or a network name is another game.

### 3.5 The drivers

**nv50gl.dll** has its data per process. It looks its game up once, when
it is loaded, and `glv_settings` lays the values over each copy it reads.

**nv50hal.dll** is loaded by DDHELP alone and shares its data between all
processes. A game brings no attach and no detach (`hal32/design.md`,
`docs/ddi/runtime.md`). So:

- The lookup runs at the first `hal_settings` of a process, inside a HAL
  entry and under the HAL's lock, never in `vxd()` or DllMain. It runs
  once. When the snapshot does not name the process, the general
  settings hold for it.
- The result stands beside the process's slot in `procs[]` and counts only
  while its cookie is the slot's (`hal_process_key`). Windows gives a new
  process the ID of one that has just ended, so the ID alone would hand
  one game's settings to the next program.
- `hs` stays the general copy. A process with a game has its own merged
  copy, made again only when the general `gen` changes, and
  `hal_settings` returns a pointer to it.
- `hal_settings` runs on every draw. The process is resolved once per
  outermost entry, not on each call.
- DDHELP, which cleans up after dead programs, gets the general
  settings.

A change to a game's settings applies the next time it starts. A change
to "All games" reaches a running game as fast as today, where the game
does not have its own value. Each driver logs the path it saw, the
program whose entry it uses when that is another one, the game's name and
the values that differ.

## 4. Steps

One commit a step at least. Each builds, is fit for release and brings
its documents: a page that moves a control changes every document that
sends the reader to it.

| Step | What | Check |
| --- | --- | --- |
| T0 | measure the sheet with three pages: do all three `add` calls succeed, the rows, the height, at small and large fonts, on 640x480 and 800x600. The facts go into `docs/ddi/runtime.md` section 12 | pictures from the VM. OK is on the screen at 800x600 |
| T1 | three pages with today's controls and logic | every setting set in a tab reads alike in `NVSET`, and back. A change on two pages at once stores both. A display set that fails (`DispTest` 0x0103) with changes on all pages: nothing is lost, the next OK stores them |
| T2 | the new words and lists, "Current setup", "Copy" | pictures with one, two and three screens (`RescanTest`) |
| T3 | the checkbox for DOS games. `SHADOW0.REG` and `SHADOW1.REG` leave the kit and every document | `VBEPACE` in the first DOS box after the checkbox, on and off, without a restart, also with `NativeDisplay` 0, and with a VESA program in the background while it is switched off |
| T4 | a probe: which locks `GetModuleFileNameA` and Toolhelp's process snapshot wait for (disassembled and measured), and what they say inside a HAL entry for a program started by its long, short and mixed path, from a CD and from a SUBST drive. The facts go into `docs/ddi/runtime.md` section 10 | the log. nv50hal.dll takes the one that waits for neither the Win16 lock nor the process's loader lock: the snapshot |
| T5 | `core/profile.c` and its tests | `make test`, `make watcom-check` |
| T6 | the two drivers read the games' keys | below |
| T7 | the list, "Add game...", the name, "Remove" | the keys after each action. Cancel leaves none |
| T8 | hands-on on the test PC: Incoming with a frame limit and Driver with V-sync on, one after the other, without a restart | the owner |

**T6 is checked with two copies of one test program** in two folders, one
of them added as a game:

- `ddtest vsync` with a limit of 30: 30 flips a second in the one, the
  general rate in the other. The same with `gltest`.
- Two windowed programs at the same time: the log shows each with its
  own anisotropy and transparency antialiasing.
- `haltest kill` on the added copy, then another program, and a run in
  which the log shows a process ID used again: general settings both
  times.
- More than 64 DirectDraw programs in a row.
- A program that starts others and loads DLLs in one thread while another
  makes its first HAL entries, over and over: no hang, the right settings.
- `gates.sh`, and a 3DMark game test before and after, back to back on a
  quiet host.

## 5. Exit criteria

1. OK, Cancel and Apply are on the screen at 800x600.
2. The margins left and right are equal on all three pages.
3. Every setting of today is reachable and stores the same value.
   Settings of the release before read back alike.
4. No text is cut or overlaps with one, two and three screens, on a card
   with two and with three sockets, at small and large fonts.
5. The checkbox for DOS games holds for the next DOS game, on and off.
6. Two games with different settings get their own. No other program ever
   gets them, not after a kill and not with a process ID used again.
7. The 3DMark score is within 1 % of the build before.
8. Every control is reached by the Tab key, and no access key is used
   twice on a page.

## 6. Risks

- **A launcher starts the game.** The settings belong to the program that
  draws, which may be another EXE than the one in the shortcut. The
  driver's log names it, and `SETTINGS.md` says so.
- **Work inside a DirectDraw callback.** The lookup reads the registry
  there, as the HAL's switches do today. It runs once a process and
  opens no file.
- **Three pages were never measured** in this sheet. T0 comes first, and
  one page with sections is the way back.

## 7. Not in this plan

- **A shorter OpenGL extension list for one game.** The list is kept to
  the length every tested game takes (`gl/design.md` section 7), and no
  game is known that needs less.
- Choosing the second screen when three are connected.
- Ready-made settings for known games.
- Settings per game for DOS programs, the screens or the fan.
