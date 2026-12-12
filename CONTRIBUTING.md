# Contributing

Thanks for wanting to help! Here you find what the code relies on, how
to work on the card, what to test before a change goes in, how we write
the documents, and what stays out of the repository. It applies to
everyone the same way, people and coding agents alike. `CLAUDE.md`
gives the same rules to agents as instructions.

## What the code relies on

1. **Caps follow passing tests.** Games pick their code paths from what
   the driver advertises: shader versions, texture formats, multisample
   types, OpenGL extensions, pixel formats and `GL_MAX_*` values. A cap
   that does not work makes a game fail in confusing ways. So each one
   is offered only with a passing conformance test (`shader/tests`,
   `tests/sdk`, the VM test programs), and each OpenGL one with a passing
   `gl-gpu` scene and `gltest` case (`gl/README.md` "How caps follow
   tests").
2. **`core/` and `shader/` compile with both GCC and Open Watcom.** GCC
   builds the host tests and the Linux tools, and Open Watcom builds the
   VxD from `core/`. `shader/` goes only into the MinGW DLLs, and Open
   Watcom compiles it to hold it to the same C99 subset
   (`docs/toolchain.md` describes the subset). `make watcom-check`
   checks both.
3. **`core/include/nv50core/api.h` is an ABI** between the VxD and its
   clients. If you change it in an incompatible way, bump
   `NV50CORE_API_VERSION`. Every client checks it in `GET_INFO`, so an
   old client refuses a new core instead of misreading it.
4. **Generated files are committed** with the generator and its input
   snapshot, so a build needs nothing from `ref/`.
5. **Diff first, write second.** Hardware init code is checked against
   the nouveau register dumps in `ref/dumps/` before it is trusted
   (`docs/design.md` direction 1).
6. **The VRAM the VBIOS owns stays as it is**: the first 256 KB and the
   last 1 MB. The first holds the VGA planes, the font and the VBIOS's
   own display instance block, and a desktop placed there overwrote them
   (`docs/hw/card.md` "VRAM the VBIOS owns").
7. **Hangs are loud.** Every wait has a timeout that logs the PGRAPH and
   PFIFO (or PDISPLAY) state before anything else happens. A GPU hang
   can lock Windows 98 completely (`docs/design.md` "Risks"), and the
   state logged first is what tells you why.

## Working on the card

- Run one command at a time, read its output, then decide on the next.
  Something that writes to the card runs unattended only when it is the
  stress test being run.
- The host's display stays on the processor's graphics. The card is
  either on nouveau (for reference dumps) or on vfio-pci (`nv50tool`,
  the VM). The G92 has no function-level reset, so a wedged card may
  need a bus reset, and failing that a host reboot (`docs/environment.md`
  4.4). Save your work first. `docs/environment.md` has the procedures.
- Every hardware claim carries its source (a nouveau file and line, an
  envytools document, a Mesa function) or "from source, unverified on
  hardware". When you change the core's register sequence, run `make
  gen-traces`, review the trace diff and commit the traces with the
  change.
- Findings go into the knowledge base, not only into commit messages
  ("Documentation" below).
- Independent review found real bugs in every round of the work before
  the card was used (channel teardown, init order, TLB flushes,
  fixed-function maths). Keep an independent review for anything that
  writes to the card.

## Who does what

The project is driven by one person with coding agents. The person does
what needs hands or root: hardware, cabling, BIOS settings, the OS
install and Secure Boot. One-off `sudo` (kernel arguments, packages,
`tools/vm/host-setup.sh`, `setfacl` for the evdev devices). The
interactive Windows 98 install steps when needed. Watching the screens
and playing games with real input. Signing off gates. Installing the kit
on a bare-metal PC and reporting. The agents write and maintain the
code, the scripts and the docs, drive the headless installs, prepare
ISOs and disks, run the card tests, VM test runs, captures and
benchmarks, build the kit and drive a test PC over the LAN.

## Tests before a change

- Run `make test` before every commit.
- When the generator, the backend or `hal32/ddi` change, also run `make
  gen-check`, `make shader-hw-check` and `make ddi-check`.
- When the core or the backend's hardware contract change, run `make
  hw-test`, with the card on vfio-pci and the VM off.
- The VM test programs and the check counts they show when all is well
  are in `docs/testing.md`.

## Documentation

Update the docs in the same commit as the code. A newcomer with their
own machines should be able to follow them. The full rules are in
`docs/README.md` "Rules for writing", next to the map of the documents,
and `make doc-check` checks every link and citation.

### How the documents sound

- **Talk to the reader.** Say "you", in short, plain sentences, and
  start each document with a friendly sentence or two about what the
  reader finds there.
- **Give the reason, not the rule.** Say what happens, and keep a strong
  word only where it really is the clearest one.
- **One bold warning per section at most**, right where it applies.
- **Say what was tested** ("tested with ...") instead of making a
  blanket claim.
- **No semicolons in prose**, and "license" is our spelling. Code and
  command lines keep their own syntax, and third-party license texts
  stay exactly as they are.

### What goes where

- **Each code folder** has a `README.md` (the current state, its files,
  how to build, use and test it), a `design.md` where there is enough
  material (the technical reference) and a `history.md` where useful.
- **Facts live once**: hardware in `docs/hw/`, the Windows runtime in
  `docs/ddi/`, applications in `docs/compat.md`, toolchain facts in
  `docs/toolchain.md`, decisions in `docs/history.md`. User settings and
  symptoms are in the root `README.md`, install steps in the kit's
  install guide, each release in `RELEASE-NOTES.md`.
- **Present facts only**, in the present tense. A date appears only as
  evidence, with the method. Generic text names no machine: the
  project's own machines are in `docs/reference-setup.md`.
- **Open items live only in `docs/open-points.md`.** When you close one,
  move its fact into the reference document and delete the item, in the
  same commit.
- **Citations.** Code comments cite documents by path, section number
  and heading, so grep before you rename a file or a heading. Numbered
  sections keep their numbers. `docs/history/` and `docs/hw/history.md`
  are append-only.
- **When a document and the code disagree**, the kind of document
  decides. A reference from outside stays as it is, and working code
  that contradicts it gets an erratum where we use the fact. Our
  evidence records change when newer evidence arrives. For our own
  design and contract documents it is case by case: fix a stale
  document, fix a bug in the code, or examine something undocumented
  that works and write it down as a finding (`docs/README.md` "When a
  document and the code disagree").
- **Other projects are not discussed.** They are named as a credit, as
  the source of a fact or as something a setup needs, and RCAGENT, the
  remote-control tool the test sessions use.

## Commits and branches

Keep commits small and name the part or track in the subject: `fifo:
create IB-mode channel`, `disp: policy: ...`, `docs: ...`. Work happens
on `main`, and larger restructurings on a short-lived branch merged
back. Push only when the maintainer asks.

## What stays out of the repository

- **Bugs found in other projects' code or packages** go into `issues/`
  (gitignored), one Markdown file per issue: title, link to the affected
  repository or tracker, status (ready / draft), description,
  reproduction, evidence. The maintainer files them. The finding itself
  still goes into our docs like any other.
- **Private matters** go into `journal.md` at the repository root
  (gitignored), dated and with the file they concern: problems of a
  contributor's own PCs that are not about the driver (a test PC's
  restart hang, its USB drivers, BIOS resets, reinstalls), other devices
  and projects, purchases and personal plans. A tracked document keeps
  only what the driver needs, in neutral words ("the test PC", "an
  external USB keyboard and mouse"): the BIOS settings that matter for
  the driver, gate evidence, findings about the driver on that PC.

## Licensing and provenance

The project is under the MIT license. Code carried over from nouveau, Mesa, envytools or vmdisp9x
keeps its notices (`drv16/FORKED.md`, `core/hw/nv50_defs.h`,
`core/LICENSE.nouveau`). Headers
that describe Microsoft interfaces are written from interface facts and
checked mechanically against open references. No DDK text is copied
(`hal32/ddi/SOURCES.md`, `drv16/ddi16/SOURCES.md`, `vxd/SOURCES.md`).
The repository holds no NVIDIA firmware, no DDK headers and no Microsoft
sample code.
