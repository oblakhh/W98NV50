# Documentation map

Here you find your way around W98NV50's documents. They sit on three
shelves: a few pages for people who use the driver, a few for people
who work on it, and the reference underneath for when you want to dig
deeper.

## For users

These are in the repository's root and ship in the install kit as plain
text.

| Document | What you find there |
| --- | --- |
| [README.md](../README.md) | what the driver is, what it needs, the supported cards, the short install |
| [INSTALL.md](../INSTALL.md) | the install step by step, the BIOS settings, updating |
| [GAMES.md](../GAMES.md) | the tested games with their results, and how to report a game |
| [SETTINGS.md](../SETTINGS.md) | every setting: the GeForce tab, `NVSET`, the switch files |
| [TROUBLESHOOTING.md](../TROUBLESHOOTING.md) | the log, what to try when something fails, the known limits, removing the driver |
| [RELEASE-NOTES.md](../RELEASE-NOTES.md) | what each release brought |

## For developers

| Document | What you find there |
| --- | --- |
| [CONTRIBUTING.md](../CONTRIBUTING.md) | how you can help: testing games, fixing bugs, adding a card, and the few rules |
| [build.md](build.md) | the build targets, what each needs, the version, releases |
| [hardware.md](hardware.md) | what hardware a setup needs and which firmware settings matter |
| [environment.md](environment.md) | setting up the Linux host, the Windows 98 VM and a test PC |
| [testing.md](testing.md) | the tests on Linux, on the card and in Windows 98, and their results |
| [tools.md](tools.md) | the tools and scripts by purpose. The inventory is `tools/README.md` |
| [roadmap.md](roadmap.md), [open-points.md](open-points.md) | what comes next, and everything known to be open |

With no card you can still build and run most tests: `make && make
test`. With the card in a Linux PC, follow `environment.md`.

## Reference

| Document | What you find there |
| --- | --- |
| [architecture.md](architecture.md) | what the driver is made of, why, and how a frame flows. Start here |
| [hw/](hw/README.md) | the graphics cards: what all share (`basics.md`), one file per card, the engines, the display |
| [ddi/](ddi/README.md) | what Windows 98, the DirectX runtime and OPENGL32.DLL really do |
| [software.md](software.md) | what single games and programs do and need |
| [display-policy.md](display-policy.md) | which screen gets which mode: ports, clone mode, scaling |
| [toolchain.md](toolchain.md) | Open Watcom and MinGW for Windows 98: the recipes and the pitfalls |
| [history.md](history.md), [history/](history/) | the timeline and the decision log, and the archive: older designs, executed plans, the gate log |
| [plans/](plans/) | plans for larger work: the ones not done yet, and a finished one until it moves to the archive |
| [plans/tesla.md](plans/tesla.md) | more Tesla cards without having them: the card-information package, the effort per chip |
| [plans/container-build.md](plans/container-build.md) | test what we ship: every kit from the build image, a release checked by checksum |
| [plans/paletted.md](plans/paletted.md) | 8-bit paletted textures: P8 in Direct3D, the paletted texture extensions in OpenGL, a converted copy made again when the palette changes. Done with 0.13.0 |
| [plans/z24.md](plans/z24.md) | a 24-bit depth buffer for 16-bit depth requests: the probe, the comparison and the verdict. Done with 0.13.0 |
| [plans/third-connector.md](plans/third-connector.md) | the native display path on a card's third socket (the GeForce 9800 GT's HDMI): the probe, three ports, the interface's version 10 |

Every code folder has a `README.md` (what it is, its files, how to
build and test it). The larger ones have a `design.md` with their
contracts and sequences:

| Folder | Documents |
| --- | --- |
| `core/`, `core/disp/` | the GPU core and the display engine: `README.md`, `design.md` |
| `vxd/` | `nv50core.vxd`, the mini-VDD, the registry switches: `README.md`, `design.md` |
| `drv16/` | `nv50.drv`: `README.md`, `design.md`, `FORKED.md` |
| `hal32/` | DirectDraw and Direct3D: `README.md`, `design.md` |
| `shader/` | the shader compiler: `README.md`, and a `design.md` in `ir/`, `frontend/` and `backend/nv50/` |
| `gl/`, `gl32/` | OpenGL: `README.md`, `gl/design.md` |
| `tab32/`, `pushbuf/`, `install/` | `README.md` each |
| `tools/`, `tests/` | [tools/README.md](../tools/README.md), [tests/README.md](../tests/README.md), `tests/games.md` (how to handle each game in a test run) |

`core/include/nv50core/api.h` is the contract between the VxD and its
clients. The `SOURCES.md` files (`hal32/ddi/`, `drv16/ddi16/`, `vxd/`)
say where each interface header's facts come from.

## Writing documents

`CONTRIBUTING.md` "The documents" has the few rules. `make doc-check`
(part of `make test`) checks every link, and every citation of a
document in a code comment: the file, a section number, a quoted
heading. So before you rename a file or a heading, grep for it.
`docs/history/` is the archive: what is no longer current. Prune it
when it no longer helps a reader.

## Glossary

Here are the terms you meet in the design and reference documents, each
in a sentence or two, with the place that tells you more. A term that
only one document uses is explained there.

- **BAR0, BAR1, BAR3**: the card's memory windows on the PCI bus. BAR0
  holds the registers (16 MB of MMIO), BAR1 is the CPU's 256 MB window
  into VRAM, and BAR3 the 32 MB window onto instance memory, with the
  VBE framebuffer's alias in its upper half
  ([core/design.md section 3](../core/design.md#3-memory),
  [hw/basics.md "Identity"](hw/basics.md#identity)).
- **Channel**: one stream of GPU work with its own pushbuffer, IB ring,
  graphics context and fence counter. nv50.drv has one, DirectDraw and
  Direct3D share one, and every OpenGL process has its own
  ([core/design.md section 5](../core/design.md#5-channels)).
- **ctxprog**: the context program, a small microcode program PGRAPH
  runs to switch between the channels' graphics states. The driver
  uploads the one its port of nouveau's generator makes for the card
  ([hw/ctxprog.md "What it is"](hw/ctxprog.md#what-it-is)).
- **DAC**: the digital-to-analog converter that drives an analog (VGA)
  screen. A DVI-I port has a DAC and a SOR, a VGA port only a DAC
  ([hw/display.md "Outputs and connectors"](hw/display.md#outputs-and-connectors)).
- **DCB**: the Device Control Block, as NVIDIA names it: the VBIOS's
  table of the card's outputs, their connectors and their I2C buses
  ([hw/gts250.md "Tables (DCB, I2C, display scripts, PLL limits)"](hw/gts250.md#tables-dcb-i2c-display-scripts-pll-limits)).
- **DDI**: the device driver interface, the calls and structures through
  which GDI, the DirectX runtime and OPENGL32.DLL talk to a display
  driver ([ddi/README.md](ddi/README.md)).
- **DIB engine** (DIBENG): Windows 9x's software renderer for display
  drivers. nv50.drv is a DIB-engine minidriver: the DIB engine draws
  everything in software, and the driver puts on the GPU what is worth
  it ([architecture.md section 4.1](architecture.md#41-the-display-driver-nv50drv)).
- **DP2** (DrawPrimitives2): the Direct3D DDI call through which the
  runtime hands the driver a buffer of tokens, the state changes, clears
  and draws of a stretch of the game's frame
  ([hal32/design.md section 16](../hal32/design.md#16-drawprimitives2-and-the-draw-path)).
- **EDID**: the description a screen sends of itself over its DDC lines:
  its name, the timings it takes and its preferred one
  ([display-policy.md "What a screen may receive"](display-policy.md#what-a-screen-may-receive)).
- **EVO**: nouveau's name for the NV50 display engine and its command
  channels. The driver sets modes, flips and the cursor by writing
  methods into the channels, and an UPDATE applies what was written
  ([core/disp/design.md section 4](../core/disp/design.md#4-the-core-channel)).
- **Fence**: a counter the GPU writes once the work before it is done,
  so the CPU can tell when a buffer is free or a frame is drawn
  ([core/design.md section 7](../core/design.md#7-fences)).
- **FSAA, MSAA**: full-scene antialiasing, done here by multisampling.
  Each pixel keeps 2, 4 or 8 samples, and a resolve averages them into
  the picture. A game asks for it, or the GeForce tab forces it
  ([hal32/design.md section 15](../hal32/design.md#15-multisampling),
  [hw/3d.md "Multisampling"](hw/3d.md#multisampling)).
- **G92, NV92, Tesla**: the 8800 GT and the 9800 GT carry a G92, the
  GTS 250 its shrink, the G92b. nouveau calls the chipset NV92, a member of its NV50 family, and NVIDIA calls the
  generation Tesla ([hw/basics.md "Identity"](hw/basics.md#identity),
  the opening of [architecture.md](architecture.md)).
- **HAL**: the hardware abstraction layer that DirectDraw and Direct3D
  call. Here it is nv50hal.dll
  ([hal32/design.md](../hal32/design.md)).
- **Head**: one of the display engine's two scanout pipelines. It reads
  a framebuffer and produces a screen's timing. Head 0 drives the
  primary screen and head 1 a second one
  ([core/disp/design.md section 6](../core/disp/design.md#6-heads-outputs-and-timings)).
- **IB entry**: an entry of a channel's indirect-buffer ring. It points
  the GPU at a segment of the pushbuffer, and writing the ring's put
  pointer starts the work
  ([hw/bringup.md "Channels and objects"](hw/bringup.md#channels-and-objects)).
- **ICD**: an installable client driver, the way Windows' own
  OPENGL32.DLL loads a vendor's OpenGL. W98NV50's is nv50gl.dll
  ([ddi/runtime.md section 15a](ddi/runtime.md#15a-opengl-opengl32dll-and-the-icd),
  [gl/design.md](../gl/design.md)).
- **M2MF**: the memory-to-memory-format class, the GPU's copy engine
  for data between VRAM and system memory
  ([hw/bringup.md "System memory, M2MF and notifiers"](hw/bringup.md#system-memory-m2mf-and-notifiers)).
- **Mini-VDD**: a VxD that Windows' virtual display driver (the VDD)
  calls around every switch between the desktop and a full-screen DOS
  box. nv50core.vxd is W98NV50's
  ([vxd/design.md section 11](../vxd/design.md#11-the-mini-vdd)).
- **MTRR, PAT**: two ways to make a range of memory write-combining for
  the CPU: the memory type range registers, set through Windows'
  MTRR.VXD, and the page attribute table, set on the VxD's own mapping
  ([vxd/design.md section 12](../vxd/design.md#12-write-combining)).
- **PDISPLAY**: the display engine's block of registers
  ([hw/display.md "Native modesetting (EVO)"](hw/display.md#native-modesetting-evo)).
- **PFIFO**: the GPU unit that reads the channels' pushbuffers and hands
  their methods to the engines
  ([architecture.md section 6](architecture.md#6-how-a-frame-flows),
  [hw/bringup.md "PFIFO"](hw/bringup.md#pfifo)).
- **PGRAPH**: the graphics engine, which runs the 2D, 3D and M2MF
  classes' methods
  ([hw/bringup.md "PGRAPH and context switching"](hw/bringup.md#pgraph-and-context-switching)).
- **POST**: the power-on self-test. At boot the firmware runs the
  card's VBIOS, which brings up its memory, clocks and display
  ([hw/basics.md "POST and reset behaviour"](hw/basics.md#post-and-reset-behaviour)).
- **Pushbuffer**: memory into which a client writes the GPU's methods,
  its commands and their data. The GPU fetches it through IB entries
  ([pushbuf/README.md](../pushbuf/README.md)).
- **Ring 0, ring 3**: the x86 privilege levels. The VxD runs in ring 0
  beside Windows' kernel, the driver's other parts and the games run in
  ring 3 ([architecture.md section 2](architecture.md#2-the-five-binaries)).
- **rnndb**: envytools' register database, an XML description of
  NVIDIA's registers and methods. The headers in `core/hw/` are
  generated from it ([core/hw/README.md](../core/hw/README.md)).
- **S3TC** (DXT): S3's texture compression, DXT1 to DXT5 in Direct3D and
  `GL_EXT_texture_compression_s3tc` in OpenGL
  ([hal32/design.md section 18](../hal32/design.md#18-textures),
  [software.md "S3TC in the OpenGL programs"](software.md#s3tc-in-the-opengl-programs)).
- **SOR**: the part of the display engine that drives a digital (TMDS)
  screen. A DVI-I port has one beside its DAC
  ([hw/display.md "Outputs and connectors"](hw/display.md#outputs-and-connectors),
  [hw/display.md "Heads, ORs and clocks"](hw/display.md#heads-ors-and-clocks)).
- **T&L**: transform and lighting, the per-vertex work of fixed-function
  Direct3D and OpenGL. The driver runs it on the GPU as generated
  vertex programs
  ([hal32/design.md section 19](../hal32/design.md#19-transform-and-lighting)).
- **TLB**: the GPU's translation lookaside buffers, which cache its page
  tables. The core flushes them when it changes a mapping
  ([hw/bringup.md "TLB flushes"](hw/bringup.md#tlb-flushes)).
- **TMDS**: the digital signal of a DVI port, which a SOR sends to a
  digital screen
  ([hw/display.md "Outputs and connectors"](hw/display.md#outputs-and-connectors)).
- **Transparency antialiasing**: antialiased edges for alpha-tested
  cutouts. With the GeForce tab's switch on and a 4x or 8x FSAA, the
  driver turns the alpha test of such a draw (GREATER or GEQUAL against
  a reference of 64 to 191, blending off) into alpha to coverage
  ([hal32/design.md section 15](../hal32/design.md#15-multisampling),
  [software.md "Transparency antialiasing"](software.md#transparency-antialiasing)).
- **VBE**: the VESA BIOS Extensions, the VBIOS's interface for graphics
  modes. DOS games use it, and nv50.drv falls back to it when the VxD
  has no native path, refuses or fails, or when `NativeDisplay=0` is
  set. The card's BIOS offers VBE 3.0
  ([hw/display.md "The VBE path (the VBIOS drives the display)"](hw/display.md#the-vbe-path-the-vbios-drives-the-display)).
- **VBIOS**: the card's video BIOS. It brings the card up at power-on,
  holds the tables the driver reads (the DCB, the display scripts, the
  PLL limits) and serves INT 10h
  ([hw/basics.md "The VBIOS"](hw/basics.md#the-vbios)).
- **VFIO**: the Linux framework that hands a PCI device to a user-space
  program or a virtual machine. `nv50tool` owns the card through it,
  and the VM gets the card passed through by it
  ([environment.md section 4](environment.md#4-the-card-on-the-host-vfio-pci-and-nouveau)).
- **VxD**: a Windows 9x virtual device driver, a 32-bit module that runs
  in ring 0. nv50core.vxd owns the card ([vxd/design.md](../vxd/design.md)).
- **Write-combining**: a CPU memory type that gathers writes to a range
  into bursts, which makes the CPU's writes to VRAM through a BAR much
  faster ([hw/basics.md "BAR1 write-combining"](hw/basics.md#bar1-write-combining)).
