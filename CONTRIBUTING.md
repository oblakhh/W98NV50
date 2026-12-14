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

### Sending your change

Open a pull request against `main` once you have code to share. Small
pull requests with one topic are reviewed fastest. Its template asks
what you changed, which card you tested on and which documents you
updated.

- Run `make test` before you push. If you changed the core or anything
  that writes to the card, run `make hw-test` too, and say in the pull
  request which card and which games you tried.
- Name the part in the commit subject: `fifo: create IB-mode channel`,
  `hal32: ...`, `docs: ...`.
- Keep the documents current in the same pull request ("The
  documents" below).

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
Older and newer cards work differently and are out of scope.

The GeForce GTS 250 and the 8800 GT work today. The other cards with
a G92 chip (GeForce 8800 GTS 512, 9800 GT, 9800 GTX) are the closest
to them.

**If you own such a card**, you need to build nothing:

1. Take `NV50INFO-<version>.zip` from the release page (the kit has
   the same files in `CARDINFO\`) and follow its `README.TXT`: run
   `NV50INFO` in plain DOS on the PC with the card. It reads the card
   and writes `NV50INFO.ZIP`. It keeps your card's BIOS out of the
   ZIP, in `NV50INFO\FIRMWARE`.
2. Open an issue with the template "New graphics card" and attach
   `NV50INFO.ZIP`. Keep the `FIRMWARE` folder: if the report shows
   something unexpected, we ask you for it in the issue.

**We check the package** with `tools/cardinfo/check` and answer in the
issue with its verdict:

- *supported as is*: the driver knows the card already. Install the
  kit.
- *needs its PCI ID*: the driver knows the chip, only the card's ID is
  missing. We add it, and you get a test build. The driver makes the
  card's context program itself from nouveau's generator, also for a
  set of shader units our cards do not have
  ([docs/hw/ctxprog.md](docs/hw/ctxprog.md)). `check` says whether a
  card of ours has run that set: your run confirms it.
- *needs porting*: the chip or the board differs in more places, and
  the verdict lists them. That is work on the card itself, with the
  steps below.
- *out of scope*: not a Tesla card, a mobile or integrated chip, or a
  board with two chips.

What the package holds and how `check` works:
[tools/cardinfo/README.md](tools/cardinfo/README.md). The plan behind it
is [docs/plans/tesla.md](docs/plans/tesla.md).

**If you want to do the work on a card yourself**, a new card needs:

1. Its PCI ID in the INF (`drv16/nv50.inf`) and in the core
   (`core/include/nv50core/api.h`).
2. Its unit mask confirmed: the core generates the context program,
   and the mask joins the confirmed masks with its reference program
   after a run on the card ([docs/hw/ctxprog.md](docs/hw/ctxprog.md)
   "Confirmed masks").
3. A look at its BIOS tables, outputs, clocks and fan, compared with
   nouveau on the same card.
4. `make hw-test`, the stress test and the guest test programs passing
   on it, and a few games.
5. A file `docs/hw/<card>.md` with what is special about the card, and
   its row in the README's table.

[docs/hw/8800gt.md](docs/hw/8800gt.md) shows what the second card took,
and [docs/hw/basics.md](docs/hw/basics.md) what all cards share.

## The documents

Good documents are part of a change. The rules are few:

- **Update the document in the same change** as the code it describes.
- **Write a fact once**, in the place where a reader looks for it, and
  link to it from elsewhere.
- **Write what is true today**, in plain, short sentences. How
  something was found belongs into the commit message.
- **A new game result** goes into [GAMES.md](GAMES.md), and what a
  developer needs to know about the game into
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
