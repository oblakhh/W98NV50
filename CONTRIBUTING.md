# Contributing to W98NV50

Thanks for wanting to help! There are three things the project needs
most, and the first one needs no tools at all:

1. [Test games](#1-test-games) and tell how they run.
2. [Fix bugs and improve game compatibility](#2-fix-bugs-and-improve-compatibility).
3. [Add more graphics cards](#3-add-a-graphics-card) of NVIDIA's Tesla
   generation (GeForce 8, 9, 100, 200 and 300 series).

## 1. Test games

You need a PC with a supported card, Windows 98 SE and the driver
installed ([README.md](README.md)), nothing else.

- Play a game and open an issue with the result, whether it works or
  not: https://github.com/oblakhh/W98NV50/issues/new/choose
- Provide the game and its version, the driver version, your card, CPU
  and DirectX version, and what you saw. For a problem, attach the
  driver's log: run `C:\W98NV50\NVLOG.EXE` before you restart and send
  `C:\NVLOG.TXT`. A photo of the screen helps a lot.
- [GAMES.md](GAMES.md) is the list of tested games. A result for a game
  that is already there is welcome too, from another PC or card.

## How code gets in

Two branches are permanent. Your change reaches them by pull request:

| Branch | What it holds | What a change to it does |
| --- | --- | --- |
| `main` | the released driver. What you read there is what you can download | publishes a [release](https://github.com/oblakhh/W98NV50/releases/latest) |
| `devel` | everything finished since then, for the next release. It builds and passes the tests that need no card | publishes a [snapshot](https://github.com/oblakhh/W98NV50/releases/tag/snapshot) for testers |

### Your change, step by step

1. For something larger, open an issue first, so that we can agree on
   the way before you put work into it. A small fix needs none.
2. Fork the repository and start a branch from the tip of `devel`:

   ```
   git remote add upstream https://github.com/oblakhh/W98NV50.git
   git fetch upstream
   git switch -c feature/my-change upstream/devel
   ```

   Name it `feature/...` for something new and `fix/...` for a bug.
3. Keep it to **one topic**: a whole working feature with its tests and
   documents, or one fix. Unrelated changes get a pull request of their
   own.
4. Commit in steps that each build, with the part in the subject:
   `fifo: create IB-mode channel`, `hal32: ...`, `docs: ...`.
5. Update the documents in the same branch ("The documents" below). If
   users notice the change, add a line to the next version's section at
   the top of [RELEASE-NOTES.md](RELEASE-NOTES.md).
6. Run `make test`. If you changed the core or anything that writes to
   the card, run `make hw-test` too. Without a card, say so in the pull
   request, and we test it for you.
7. Open the pull request **against `devel`**. GitHub suggests `main`, so
   change the base branch. Fill in the template: what changed, which
   card and which games you tried.

The pull request is built and tested when you open it and again at
every push to it. A new contributor's first build waits for a
maintainer's click.

A maintainer reads the change before it runs on a real card. When the
build is green and the questions are answered, it is merged into `devel`,
and the snapshot built from it is ready to try a little later. An issue
it closes ("Closes #12") stays open until the next release brings the
fix to `main`.

### How we merge

- **A pull request is squashed** into one commit on `devel`, or rebased
  onto it when each of its commits builds and says something of its own.
  `devel` has no merge commits, so its history is one line.
- **When `devel` has moved on**, rebase your branch on it. Do not merge
  `devel` into your branch.
- **The maintainer's own work** goes to `devel` from its `feature/` or
  `fix/` branch without a pull request, tidied into few commits and once
  the branch's build is green.
  `main` takes nothing without one.
- **The branch is deleted** after the merge. The next change starts
  from the new tip of `devel`.

### Releases and urgent fixes

A release is a decision of the maintainer: a pull request from `devel` to
`main`, tested on real cards and with games. Merging it builds the
driver, sets the tag and publishes the release.

One case does not wait for `devel`: a serious bug in the released driver.
Its fix starts from `main` as `hotfix/...`, goes back to `main` with a
version of its own, and from there into `devel`.

[docs/build.md](docs/build.md) "Releases" has both as a checklist.

## 2. Fix bugs and improve compatibility

### What you can do without a card

Most of the driver's logic builds and runs on Linux: the shader
compiler, the OpenGL implementation, the Direct3D state translation,
the pushbuffer encoder and the core's bookkeeping. With gcc, GNU make
and python3:

```
make && make test
```

[docs/build.md](docs/build.md) has every target, and
[docs/architecture.md](docs/architecture.md) explains how the driver is
built.

### The simplest setup with a card

To run the driver you need the real card: no emulator has this
hardware. The shortest way is one Linux PC that passes the card through
to a Windows 98 virtual machine:

- a PC with VT-d (or AMD-Vi) and its own display on integrated
  graphics,
- a supported card in a PCIe slot, with a monitor on it,
- QEMU/KVM, Open Watcom V2 and MinGW-w64.

The steps, each with its section in
[docs/environment.md](docs/environment.md):

1. Switch the IOMMU on and Secure Boot off, and install the packages.
2. Write the card's address into `tools/vm/vm.conf`, give the card to
   vfio-pci with `sudo driverctl set-override <card> vfio-pci` and
   `sudo tools/vm/host-setup.sh`, and reboot. Check it with
   `build/nv50tool info`, then `make hw-test`.
3. Install Windows 98 SE into the VM and start it with
   `tools/vm/run-win98.sh`.
4. Build and install the driver: `make win98 && make deploy`, then the
   INF once in the guest, and the dev-loop line in the guest's
   `AUTOEXEC.BAT`.
5. From then on one command builds, copies and restarts the guest:
   `make win98 && tools/vm/cycle.sh`.

"The short path" at the top of that guide has the exact commands and a
check for every step.

[docs/testing.md](docs/testing.md) has the test programs that run in
the guest and what they print when all is well.

### The extended setup: a VM and a real PC

A VM hides some things: real interrupts, the board's BIOS, a CPU-bound
single core. Before a release the driver also runs on a real PC:

- a second PC with a supported card and Windows 98 SE on its own disk,
- the install kit from `make baremetal`,
- optionally RCAGENT (https://github.com/oblakhh/RCAGENT) to copy
  files, start programs and take screenshots over the network, a USB
  capture device on the card's second port to see the screen from the
  Linux PC, and a null-modem cable for the log of a hang.

[docs/hardware.md](docs/hardware.md) says what hardware works and which
BIOS settings matter, and [docs/environment.md](docs/environment.md)
how to set it up.

### What the code relies on

A few rules keep the driver stable. Each has a reason:

1. **A capability is advertised only with a passing test.** Games pick
   their code paths from what the driver advertises (shader versions,
   texture formats, OpenGL extensions). A capability that does not work
   makes a game fail in confusing ways.
2. **`core/` and `shader/` compile with GCC and Open Watcom**, in the
   C subset [docs/toolchain.md](docs/toolchain.md) describes. `make
   watcom-check` checks it.
3. **`core/include/nv50core/api.h` is an ABI** between the VxD and its
   clients. Bump `NV50CORE_API_VERSION` with every incompatible change.
4. **Generated files are committed** with their generator and its
   input, so a build needs no downloads.
5. **Hardware init code is compared with nouveau's register dumps**
   before it is trusted.
6. **The video memory the card's BIOS owns stays untouched**: the first
   256 KB and the last 1 MB.
7. **Every wait for the card has a timeout that logs the card's state
   first.** A silent hang locks Windows 98 completely.

## 3. Add a graphics card

The driver can support the cards of NVIDIA's Tesla generation, which
nouveau calls the NV50 family: GeForce 8, 9, 100, 200 and 300 series.
Older and newer cards work differently and are out of scope. It is
confirmed on the GeForce GTS 250, the 8800 GT and the 9800 GT
(`10DE:0614`). The other cards with
a G92 chip are the closest to them.

**If you own such a card**, you need to build nothing:

1. Try the driver with your card: it might just work. The kit's second
   INF, `TRY\NV50TRY.INF`, offers it for the other G92 cards
   ([INSTALL.md](INSTALL.md) section 10).
2. In any case, if your card is not on the supported list, send us
   your results: an issue with the template "New graphics card", with
   `NV50INFO.ZIP` from the kit's `CARDINFO` folder (run in plain DOS),
   the driver's log and what worked.
3. If it all works, your card is confirmed and goes on the supported
   list, and your report may hold new facts for the hardware
   documents.
4. If something does not work yet, we look into it with you and may
   ask for your card's BIOS file, which NV50INFO keeps in
   `NV50INFO\FIRMWARE` and leaves out of the ZIP.

**What we do with an issue.** `tools/cardinfo/check NV50INFO.ZIP`
reads the package ([tools/cardinfo/README.md](tools/cardinfo/README.md))
and ends with a verdict:

- *supported as is*: the main INF installs on the card already.
- *needs its PCI ID*: the driver knows the chip and the board, only the
  card's ID is not in the main INF. For the cards `NV50TRY.INF` offers
  the tester's run decides. For another ID it goes into `core/board.c`
  as not confirmed, and the next kit offers it. The driver makes the
  card's context program itself, also for a set of shader units our
  cards do not have ([docs/hw/ctxprog.md](docs/hw/ctxprog.md)).
- *needs porting*: the chip or the board differs in more places, and
  the verdict lists them. That is work on the card itself, below.
- *out of scope*: not a Tesla card, a mobile or integrated chip, or a
  board with two chips.

A last line "ask for the firmware" says when BIOS.TXT shows something
unexpected. Then we ask for the BIOS file in the issue. The log shows
the rest: the line `card:` with the name, the line `gr:` with the unit
mask and whether a card has confirmed it, and any `[E]` line.

**What confirms a card.** One tester's run of the kit with the card,
on Windows 98 SE, through `NV50TRY.INF`:

1. `check` reads *needs its PCI ID* or *supported as is* on its
   `NV50INFO.ZIP`, with no porting item.
2. A clean log: the driver starts on the native path, the `card:` and
   `gr:` lines are there, and no line starts with `[E]`.
3. `D3DTEST`, `D3D8TEST` and `GLTEST` from the kit's `BENCH` finish with
   0 failures (their result lines are in the log).
4. Three games of [GAMES.md](GAMES.md) run as listed there: one
   Direct3D, one OpenGL, and one DOS game in a full-screen DOS box.
5. A picture on each output the tester uses.
6. The fan and the temperature are sane: the temperature levels off in
   a game, and the fan gets faster as the card warms up (or a chip on
   the board runs it, as on the 8800 GT).

**A confirmed card moves to the main INF**, in one pull request:

1. In `core/board.c` its entry's last field becomes 1. The kit's
   `NV50TRY.INF` drops it by itself.
2. Its two lines go into `drv16/nv50.inf`, `[Models]` and `[Strings]`,
   with the table's name: "NVIDIA <name> (W98NV50)".
3. Its row in the README's table "Supported cards", which the
   maintainer writes, and its PCI ID out of `INSTALL.md` section 10.
4. A file `docs/hw/<card>.md` with what is special about the card, and
   its unit mask among the confirmed masks with its reference program
   if it is a new one ([docs/hw/ctxprog.md](docs/hw/ctxprog.md)
   "Confirmed masks").

`make test` (`tools/gen/check_version.py`) says which of these is
missing.

**If you want to do the work on a card yourself**, with a card in your
own setup (section 2):

1. Its PCI ID in `core/board.c`, and `NV50INFO.ZIP` checked as above.
2. A look at its BIOS tables, outputs, clocks and fan, compared with
   nouveau on the same card.
3. `make hw-test`, the stress test and the guest test programs passing
   on it, and a few games.
4. Then it moves to the main INF as above.

[docs/hw/8800gt.md](docs/hw/8800gt.md) shows what the second card took,
[docs/hw/basics.md](docs/hw/basics.md) what all cards share, and
[docs/plans/tesla.md](docs/plans/tesla.md) the plan behind all of this.

## The documents

Good documents are part of a change. The rules are few:

- **Update the document in the same change** as the code it describes.
- **Write a fact once**, in the place where a reader looks for it, and
  link to it from elsewhere.
- **Write what is true today**, in plain, short sentences. How
  something was found belongs into the commit message.
- **A new game result** goes into [GAMES.md](GAMES.md). Say there what
  looks wrong: a new note gets the next free number, and the game's row
  names it. What a developer needs to know about the game goes into
  [docs/software.md](docs/software.md).
- `make doc-check` (part of `make test`) finds broken links and
  citations.

[docs/README.md](docs/README.md) is the map: a few pages for users, a
few for developers, and the reference underneath.

## License

W98NV50 is under the MIT license, and your contribution is too. Code
taken from nouveau, Mesa, envytools or vmdisp9x keeps its notices. The
repository holds no NVIDIA firmware, no Microsoft DDK headers and no
Microsoft sample code: interface headers are written from interface
facts (`hal32/ddi/SOURCES.md`, `drv16/ddi16/SOURCES.md`,
`vxd/SOURCES.md`).
