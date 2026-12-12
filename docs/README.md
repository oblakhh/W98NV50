# Documentation map

Here you find your way around W98NV50's documents: what to read first,
what each document is for, where a given kind of fact lives, what to do
when a document and the code disagree, how we write and check the
documents, and a glossary of the terms you meet in them. If you want
to use the driver, the root `README.md` and `RELEASE-NOTES.md` are the
better start. If you work on the code, start here, then read
`design.md` and `architecture.md`.

## First hour

What to read and run first, by what is on the desk:

| Setup | Path |
| --- | --- |
| No card | `make && make test`, then [build.md](build.md) for what was built and [testing.md](testing.md) section 1 for what the tests cover. `design.md` and `architecture.md` explain the driver, the code folder table below leads to each component's design |
| The card in a Linux host | [environment.md](environment.md) "Checklist for a new setup" up to the card on vfio-pci (sections 2 to 4), then [testing.md](testing.md) section 2 and `make hw-test` |
| The Windows 98 VM with the card passed through | [environment.md](environment.md) section 5 (the VM, the dev loop in 5.10), `make win98 && make deploy`, then [testing.md](testing.md) section 3 for the guest test programs |
| A PC with the card | `make baremetal` or a released kit, then the kit's guide, [INSTALL.md](../INSTALL.md) (`INSTALL.TXT` in the kit), and [testing.md](testing.md) section 7 |

## Three roles

Every code folder has a `README.md`. Folders with enough material also
have a `design.md` and, where useful, a `history.md`. `docs/` itself
follows the same split, so you know where to look before you open a
file.

| File | Role | Holds | Does not hold |
| --- | --- | --- | --- |
| `README.md` | what the folder is and how to use it | the current state, a file table, how to build, use and test | dates, narrative, open lists |
| `design.md` | the technical reference | contracts, invariants, data layouts, sequences, measured facts with their evidence | step ids, superseded results |
| `history.md` | how it evolved | the timeline, decisions with date and reason, overturned ideas | anything the code relies on today |

## The documents in `docs/`

**Start here**

| File | What it is |
| --- | --- |
| `design.md` | The design: goals and scope, the parts and why they are so, the phases and gates, the implementation directions (cited by number), risks. |
| `architecture.md` | The driver as built: binaries, GPU core, ioctl API, the display driver, the HALs, the shader compiler, the display engine, the tab, the OpenGL driver in summary, logging, testing hooks, repository layout. Sections are cited by number. |
| `roadmap.md` | What comes next: three items, each with its goal, what "done" means and what is not planned. |
| `open-points.md` | Everything known to be open, by part of the system: each entry says what happens, what is known and what would settle it. |
| `history.md` | The timeline up to 0.10.0, the decision log, what was overturned or parked. |
| `gates.md` | The passed phase gates with their evidence in short. |

**Building, environment, testing, tools**

| File | What it is |
| --- | --- |
| `build.md` | Build targets, what each needs, the version source. |
| `toolchain.md` | What is proven about Open Watcom and MinGW for Windows 98 (the evidence behind rule 2). |
| `environment.md` | How to set up a development environment: a Linux host with the card on vfio-pci, the Windows 98 VM, optionally a capture device and a bare-metal PC. |
| `reference-setup.md` | The machines this project runs on (the reference host, the reference VM, the test PC, card A and card B) and their quirks. |
| `testing.md` | `make test`, `make hw-test`, the VM test programs, benchmarks, what counts as evidence. |
| `tools.md` | The tool families and what each is for. The inventory is `tools/README.md`. |

**Knowledge bases** (topic files, cited by name and heading)

| Directory or file | What it holds |
| --- | --- |
| `hw/` | What is known about the GTS 250, measured on the card: the card, the core bring-up, the 2D and 3D engines, the display, the context program, the registers. `hw/history.md` is the dated hardware log (append-only), which code comments cite by date. |
| `ddi/` | What the Windows 9x DirectX runtime, GDI, the VDD and OPENGL32.DLL really do, as observed, the DDI headers and their provenance, and the settled DDI questions. |
| `compat.md` | Games, benchmarks and SDK samples: what each does, what it needs, how it runs. |
| `display-policy.md` | The display policy: ports, screens, clone mode, scaling. |

**Plans and the archive**

| Directory | What it holds |
| --- | --- |
| `plans/` | Plans not yet executed: the GeForce 8800 GT (`8800gt.md`), and the shadow framebuffer (`shadowfb-plan.md`). Once a plan is executed, its facts are folded into the design documents and the plan moves to `history/plans/`. |
| `history/` | The project archive, append-only (existing files stay as they are): the design and the roadmap as they stood in 2026-11 (`DESIGN-2026-11.md`, `roadmap-2026-11.md`), the full gate log with the runs that did not pass (`gate-log-2026-11.md`), the record of the runtime's DP2 responses (`dp2-responses.md`), the scores by build of the benchmarks (`benchmarks-2026-11.md`), the OpenGL programs' runs level by level (`opengl-runs-2026-11.md`), and the executed plans (`plans/`, text unchanged so that section citations still resolve). |

The code folders' own documents (`architecture.md` section 14 has the
tree):

| Folder | Documents |
| --- | --- |
| `core/` (with `core/hw/`, `core/bios/`) | `README.md` each, `core/design.md` (the device, bring-up, memory, buffer objects, channels and their teardown, fences, interrupts, the checks without the card) |
| `core/disp/` | `README.md`, `design.md` (the display engine, the recovery ladder) |
| `vxd/` | `README.md`, `design.md` (the VxD, the mini-VDD, the registry switches) |
| `drv16/` | `README.md`, `design.md`, `FORKED.md` (the files that started as copies of another driver's, and their notices) |
| `hal32/ddi/`, `drv16/ddi16/`, `vxd/` | `SOURCES.md` each: where every interface header's facts come from (provenance) |
| `hal32/` | `README.md`, `design.md` (sections numbered and cited), `history.md` |
| `shader/` | `README.md` (the compiler's overview). `ir/`, `frontend/` and `backend/nv50/` each a `README.md` and a `design.md` (sections numbered and cited). `tests/fixtures/README.md` (the fixture format) and `tests/gpu/README.md` (the shader tests on the card) |
| `gl/` | `README.md`, `design.md` (the OpenGL driver) |
| `gl32/`, `tab32/`, `pushbuf/` | `README.md` each |
| `tools/` | `README.md` (the tool index) and a `README.md` per tool folder |
| `tests/` | `README.md`, `games.md`, `sdk/README.md` |
| `install/` | `README.md` (the kit's script, batch and registry files). The kit's install guide is the root `INSTALL.md` |

## Where does a fact live

A fact is written once, in the place below, and everything else links to
it. Two copies of a fact drift apart, and then a reader cannot tell which
one holds.

| Kind of fact | Place |
| --- | --- |
| A register, a method, a measured behaviour of the card | `docs/hw/` topic file, with "(method, date)" |
| What Windows, the DirectX runtime, the VDD or OPENGL32.DLL does | `docs/ddi/` topic file |
| How a game, benchmark or sample behaves on the driver | `docs/compat.md` |
| A toolchain fact (Open Watcom, MinGW, Win98 binaries) | `docs/toolchain.md` |
| A code contract, invariant or sequence | the code folder's `design.md` (or `README.md` where there is no design.md) |
| An ioctl's arguments | `core/include/nv50core/api.h` |
| Why the project is shaped as it is | `docs/design.md`. The decision and its date are in `docs/history.md` |
| Something known to be open | `docs/open-points.md`, and nowhere else |
| A passed gate | `docs/gates.md` |
| A test suite's or test program's result (check count, failures, duration) | `docs/testing.md` section 8, once per suite |
| A game's or benchmark's score | `docs/compat.md`, in the title's section |
| A bug in another project | `issues/`, gitignored, one file per bug (`CONTRIBUTING.md`). The finding itself goes into its reference document like any other |
| A tool's purpose and use | `tools/README.md` and the tool folder's README |
| How to set up a machine | `docs/environment.md`. The reference machines' specifics are in `docs/reference-setup.md` |
| What users get today: the settings, symptoms and what to do about them, the known limits | the root `README.md`, above its kit-end marker |
| How to install, update and remove the driver, step by step | the root `INSTALL.md`, the kit's `INSTALL.TXT` |
| What a release brought, what it was tested with, its known issues | `RELEASE-NOTES.md` (root), one section per release |
| Private matters (troubles of a contributor's own machines that are not the driver's, purchases) | `journal.md` at the root, gitignored, not in tracked files |

## When a document and the code disagree

Code can be wrong, or work by luck while still being off, and documents
can be wrong too. Which side changes depends on the kind of document
(`history.md` "Decision log" 2026-12-08):

- **Reference from outside**: NVIDIA's and Microsoft's documents, the
  DDK, envytools, nouveau's register dumps in `ref/`. These are read-only
  facts. When working code contradicts one, record the contradiction as
  an erratum next to where we use the fact, with the evidence, and leave
  the reference as it is.
- **Evidence records**: our own measurements and experiments, mostly in
  `hw/`. They are the best evidence we have today. When newer evidence
  arrives, change the record, with the method and the date.
- **Our own design and contract documents**: `design.md`,
  `architecture.md`, the folders' `design.md` files,
  `core/include/nv50core/api.h`. Here it is case by
  case. If the document is stale, fix the document. If the code has a
  bug, fix the code. If the code does something undocumented that works,
  examine it first, then write it down as a finding.

## Rules for writing

### How the documents sound

We want the documents to read as if a person explained things to you.

- **Talk to the reader.** Say "you", in short, plain sentences. Start
  each document with a friendly sentence or two about what you find
  there. A sentence about the document itself or its audience ("It is
  for whoever ...", "This document describes ...") can go. The checker
  counts openings that do not talk to you.
- **Give the reason, not the rule.** Instead of "never" or "must", say
  what happens: "Files you add to the transfer disk while the VM runs
  stay invisible to the guest, since Windows keeps D:'s directory
  cached." A reason comes only from what is on record (a design
  section, the decision log, a measurement). Where none is, state the
  fact plainly and add no reason. Keep a strong word where it really is
  the clearest one, mostly in a statement of what the code or the card
  does ("The supervisor never runs in the interrupt handler",
  `core/disp/design.md`). The checker counts the strong words.
- **One bold warning per section at most**, right where it applies.
- **Say what was tested** ("tested with ...") instead of making a
  blanket claim, and let each claim point at its run or its test.
- **The user documents** (the root `README.md` down to its kit-end
  marker, the install guide and `RELEASE-NOTES.md`) are read as plain
  text in the kit, in Notepad or EDIT. Use plain words and Windows 98
  paths, keep repository jargon below the README's marker, keep lines
  near 72 characters with lists rather than wide tables, and keep to
  ASCII characters, which every DOS code page shows alike.

### The rules that keep the documents in order

- **Present tense.** Write how things are. A fact may carry one
  evidence parenthesis, "(method, date)", which tells which board and
  build a number came from. No times of day, no step ids as headings, no
  "first results".
- **Closing an open item**: the fact goes into its reference document
  and the item is deleted from `open-points.md`, in the same commit. The
  list then holds only what is open, and the fact is not lost.
- **A code change updates its folder's `README.md` or `design.md`** in
  the same commit, so the documents describe the code as it is.
- **Citations.** Code comments cite documents by path, section number
  and heading, so grep for citations before you rename a file or a
  heading, and fix them in the same commit. Numbered sections, the
  design's directions and numbered questions keep their numbers, and new
  ones are appended.
- **Generic text names no machine**, so that a newcomer with other
  machines can follow it. The project's own machines are "the reference
  host", "the reference VM", "the test PC", "card A" and "card B"
  (`reference-setup.md`).
- **Openings.** Every document opens with an introduction that talks
  to you.
- **The archive grows only.** `docs/history/` and `docs/hw/history.md`
  are append-only, since code cites their entries by date and heading.
  `ref/` holds the outside references as `tools/gen/fetch-refs.sh`
  fetched them and stays as it is.
- Wording: "license" in the American spelling. No semicolons in prose:
  two sentences, a colon or a comma. Present facts only: no `now`, `so far`,
  `no longer` or `as before`, no former names of tools or files, no
  commit hashes, no branch, merge, push or release progress. Decisions
  are stated as decisions with a link to their line in the decision log
  (`history.md`), not as what a person said.
- No other project is named except as a credit, as the source of a
  fact, as something a setup needs, and RCAGENT. Such a mention states
  the fact without an opinion.
- A table cell holds at most about 60 words. More becomes a list or a
  subsection below the table.
- A check count, a duration or a score is stated once, in its results
  home ("Where does a fact live"). Other places link to it.
- A limit of what is known is a fact and stays where it belongs, in
  plain words ("not measured"). Work that someone should do is an open
  item and goes to `open-points.md`, with a link from the fact.

## Checking the documents

`make doc-check` (`tools/gen/doccheck.py`, part of `make test`) reads
every tracked file outside `ref/` and the archive. It fails on a
relative link or anchor that does not exist, and on a citation of a
`.md` file, in a code comment or a document, whose file, section
number, quoted heading or dated entry does not resolve. It prints the
wording counts of the live documents and warns when one rises above
`tools/gen/doccheck-baseline.json`. Among them are the strong words
("never", "must", "always") and the openings that do not talk to you
(`tools/gen/README.md` has how each is counted). `doccheck.py --stats`
shows the counts per file, and `doccheck.py --hits FILE` lists a file's
strong words with their lines. A commit that lowers a count updates the
baseline with `doccheck.py --update-baseline`.

Before you commit a change that moves or removes text, run `doccheck.py
--census HEAD`. It lists the numbers, dates and code spans that left a
document and stand nowhere else in the tree, so that no fact gets lost
on the way.

## Who reads what

Each reader has a place to start, and the documents for them sound a
little different:

| Reader | Who that is | Starts at | Goes on to | How the documents sound |
| --- | --- | --- | --- | --- |
| **User** | someone who installs the kit and plays | the root `README.md` (the kit's `README.TXT`) | the install guide (the root `INSTALL.md`, the kit's `INSTALL.TXT`), `RELEASE-NOTES.md`, the Overview of `compat.md` for a game, `roadmap.md` | plain words, Windows 98 paths, "tested with", no repository jargon above the README's kit-end marker |
| **PC builder** | someone who puts the card into a PC and sets up its BIOS, or builds a development host and VM | the install guide's sections 2 and 10 | `environment.md`, `reference-setup.md`, `testing.md` section 7 | steps, and what happens if you skip one. No machine named outside `reference-setup.md` |
| **Developer** | someone who builds, tests or changes the code | the root `README.md`'s developer part, `CONTRIBUTING.md`, this map | `build.md`, `testing.md`, `tools.md`, `toolchain.md`, `open-points.md`, `roadmap.md`, `gates.md`, the plans, the folder READMEs | "you", commands, the reason behind each rule |
| **Reference reader** | a developer who needs a contract or a measured fact | `design.md`, `architecture.md` | the folders' `design.md`, `hw/`, `ddi/`, `display-policy.md`, `compat.md`, `tests/games.md`, the `SOURCES.md` files and `drv16/FORKED.md` | technical by nature, a plain lead before the numbers, each number with its method |
| **Agents** | coding agents | the root `CLAUDE.md` (build and test commands, the rules that are not negotiable, where to look) | this map | instructions |
| **History** | anyone who wants to know why | `history.md` | `hal32/history.md`, the archive | narrative by nature |

## Glossary

Here are the terms you meet in the design and reference documents, each
in a sentence or two, with the place that tells you more. A term that
only one document uses is explained there.

- **BAR0, BAR1, BAR3**: the card's memory windows on the PCI bus. BAR0
  holds the registers (16 MB of MMIO), BAR1 is the CPU's 256 MB window
  into VRAM, and BAR3 the 32 MB window onto instance memory, with the
  VBE framebuffer's alias in its upper half
  ([core/design.md section 3](../core/design.md#3-memory),
  [hw/card.md "Identity"](hw/card.md#identity)).
- **Channel**: one stream of GPU work with its own pushbuffer, IB ring,
  graphics context and fence counter. nv50.drv has one, DirectDraw and
  Direct3D share one, and every OpenGL process has its own
  ([core/design.md section 5](../core/design.md#5-channels)).
- **ctxprog**: the context program, a small microcode program PGRAPH
  runs to switch between the channels' graphics states. The driver
  uploads the one nouveau's generator makes for the NV92
  ([hw/ctxprog.md "What it is"](hw/ctxprog.md#what-it-is)).
- **DAC**: the digital-to-analog converter that drives an analog (VGA)
  screen. Each of the card's two DVI-I ports has a DAC and a SOR
  ([hw/display.md "Outputs and connectors"](hw/display.md#outputs-and-connectors)).
- **DCB**: the Device Control Block, as NVIDIA names it: the VBIOS's
  table of the card's outputs, their connectors and their I2C buses
  ([hw/card.md "Tables (DCB, I2C, display scripts, PLL limits)"](hw/card.md#tables-dcb-i2c-display-scripts-pll-limits)).
- **DDI**: the device driver interface, the calls and structures through
  which GDI, the DirectX runtime and OPENGL32.DLL talk to a display
  driver ([ddi/README.md](ddi/README.md)).
- **DIB engine** (DIBENG): Windows 9x's software renderer for display
  drivers. nv50.drv is a DIB-engine minidriver: the DIB engine draws
  everything in software, and the driver puts on the GPU what is worth
  it ([architecture.md section 4](architecture.md#4-the-16-bit-display-driver-nv50drv)).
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
  the picture. A game asks for it, or the GeForce page forces it
  ([hal32/design.md section 15](../hal32/design.md#15-multisampling),
  [hw/3d.md "Multisampling"](hw/3d.md#multisampling)).
- **G92, NV92, Tesla**: the GTS 250's chip is a G92b. nouveau calls the
  chipset NV92, a member of its NV50 family, and NVIDIA calls the
  generation Tesla ([hw/card.md "Identity"](hw/card.md#identity),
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
  ([architecture.md section 7](architecture.md#7-how-a-frame-flows),
  [hw/bringup.md "PFIFO"](hw/bringup.md#pfifo)).
- **PGRAPH**: the graphics engine, which runs the 2D, 3D and M2MF
  classes' methods
  ([hw/bringup.md "PGRAPH and context switching"](hw/bringup.md#pgraph-and-context-switching)).
- **POST**: the power-on self-test. At boot the firmware runs the
  card's VBIOS, which brings up its memory, clocks and display
  ([hw/card.md "POST and reset behaviour"](hw/card.md#post-and-reset-behaviour)).
- **Pushbuffer**: memory into which a client writes the GPU's methods,
  its commands and their data. The GPU fetches it through IB entries
  ([pushbuf/README.md](../pushbuf/README.md)).
- **Ring 0, ring 3**: the x86 privilege levels. The VxD runs in ring 0
  beside Windows' kernel, the driver's other parts and the games run in
  ring 3 ([architecture.md section 1](architecture.md#1-the-binaries)).
- **rnndb**: envytools' register database, an XML description of
  NVIDIA's registers and methods. The headers in `core/hw/` are
  generated from it ([core/hw/README.md](../core/hw/README.md)).
- **S3TC** (DXT): S3's texture compression, DXT1 to DXT5 in Direct3D and
  `GL_EXT_texture_compression_s3tc` in OpenGL
  ([hal32/design.md section 18](../hal32/design.md#18-textures),
  [compat.md "S3TC in the OpenGL programs"](compat.md#s3tc-in-the-opengl-programs)).
- **SOR**: the part of the display engine that drives a digital (TMDS)
  screen. Each DVI-I port has one beside its DAC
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
  cutouts. With the GeForce page's switch on and a 4x or 8x FSAA, the
  driver turns the alpha test of such a draw (GREATER or GEQUAL against
  a reference of 64 to 191, blending off) into alpha to coverage
  ([hal32/design.md section 15](../hal32/design.md#15-multisampling),
  [compat.md "Transparency antialiasing"](compat.md#transparency-antialiasing)).
- **VBE**: the VESA BIOS Extensions, the VBIOS's interface for graphics
  modes. DOS games use it, and nv50.drv falls back to it when the VxD
  has no native path, refuses or fails, or when `NativeDisplay=0` is
  set. The card's BIOS offers VBE 3.0
  ([hw/display.md "The VBE path (the VBIOS drives the display)"](hw/display.md#the-vbe-path-the-vbios-drives-the-display)).
- **VBIOS**: the card's video BIOS. It brings the card up at power-on,
  holds the tables the driver reads (the DCB, the display scripts, the
  PLL limits) and serves INT 10h
  ([hw/card.md "The VBIOS"](hw/card.md#the-vbios)).
- **VFIO**: the Linux framework that hands a PCI device to a user-space
  program or a virtual machine. `nv50tool` owns the card through it,
  and the VM gets the card passed through by it
  ([environment.md section 4](environment.md#4-the-card-on-the-host-vfio-pci-and-nouveau)).
- **VxD**: a Windows 9x virtual device driver, a 32-bit module that runs
  in ring 0. nv50core.vxd owns the card ([vxd/design.md](../vxd/design.md)).
- **Write-combining**: a CPU memory type that gathers writes to a range
  into bursts, which makes the CPU's writes to VRAM through a BAR much
  faster ([hw/card.md "BAR1 write-combining"](hw/card.md#bar1-write-combining)).
