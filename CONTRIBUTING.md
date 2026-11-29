# Contributing

How work on nv50-legacy (internally nvlegacy) is done. The rules in the first section bind
everyone, people and coding agents alike (`CLAUDE.md` repeats them).

## Rules that are not negotiable

1. **Caps follow passing tests.** Never advertise a shader version, texture
   format or multisample type without a passing conformance test
   (`shader/tests`, `tests/sdk`, the VM test programs), and no OpenGL
   extension, pixel format or `GL_MAX_*` value in `gl/caps.c` without a
   passing `gl-gpu` scene and `gltest` case. Games pick code paths from
   caps and fail in confusing ways otherwise.
2. **`core/` and `shader/` compile with both GCC and Open Watcom** in the
   C99 subset `docs/toolchain.md` describes; `make watcom-check` enforces
   it.
3. **`core/include/nv50core/api.h` is an ABI.** Bump `NV50CORE_API_VERSION`
   on any incompatible change; every client checks it in `GET_INFO`.
4. **Generated files are committed** with the generator and its input
   snapshot. A build never needs `ref/`.
5. **Diff first, write second.** Hardware init code is checked against the
   nouveau register dumps in `ref/dumps/` before it is trusted.
6. **Never touch VRAM the VBIOS owns**: the first 256 KB and the last 1 MB.
7. **Hangs must be loud.** Every wait has a timeout that logs PGRAPH and
   PFIFO (or PDISPLAY) state before anything else happens.

## Working on the card

- One command at a time, read the output, then decide. Nothing that writes
  to the card runs unattended until it is the stress test being run.
- The host display stays on the iGPU; the card is either on nouveau
  (reference dumps) or on vfio-pci (`nv50tool`, the VM). The G92 has no
  function-level reset: a wedged card may need a host reboot, so save work
  first. `docs/environment.md` has the procedures.
- Every hardware claim carries its source (nouveau file and line, an
  envytools document, a Mesa function) or "from source, unverified on
  hardware". A change to the core's register sequence: `make gen-traces`,
  review the trace diff, commit the traces with the change.
- Findings go to the knowledge base, not into commit messages alone (see
  "Documentation" below).
- Independent review found real bugs in every round of the pre-hardware
  work (channel teardown, init order, TLB flushes, fixed-function maths);
  keep an independent review for anything that writes to the card.

## Who does what

The project is driven by one person with coding agents. The person does
what needs hands or root: hardware, cabling, BIOS settings, the OS
install and Secure Boot; one-off `sudo` (kernel arguments, packages,
`tools/vm/host-setup.sh`, `setfacl` for the evdev devices); the
interactive Windows 98 install steps when needed; watching the screens and
playing games with real input; signing off gates; installing the kit on a
bare-metal PC and reporting. The agents write and maintain the code, the
scripts and the docs, drive the headless installs, prepare ISOs and
disks, run the card tests, VM test runs, captures and benchmarks, build
the kit and drive a test PC over the LAN.

## Documentation

The docs are kept current in the same commit as the code and must work
for a newcomer with their own machines. In short (the full rules are in
`CLAUDE.md` "Documentation" and the map in `docs/README.md`):

- Each code folder: `README.md` (current state, contents, how to use it),
  `design.md` (the technical reference), `history.md` where useful.
- Facts live once: hardware in `docs/hw/`, the Windows runtime in
  `docs/ddi/`, applications in `docs/compat.md`, toolchain facts in
  `docs/toolchain.md`, decisions in `docs/history.md`.
- Present tense; a date only as evidence with the method. Open items only
  in `docs/open-points.md`; closing one moves its fact to the reference
  doc in the same commit.
- Code comments cite docs by path, section and heading: grep before
  renaming, never renumber. `docs/history/` and `docs/hw/history.md` are
  append-only.
- Generic text names no machine; the project's own machines are
  `docs/reference-setup.md`.

## Tests before a commit

`make test` before every commit; `make gen-check`, `make shader-hw-check`,
`make ddi-check` when the generator, the backend or `hal32/ddi` change;
`make hw-test` when the core or the backend's hardware contract change
(card on vfio-pci, VM off). VM test programs and their expected check
counts: `docs/testing.md`.

## Commits and branches

Commits are small and name the part or track: `fifo: create IB-mode
channel`, `disp: policy: ...`, `docs: ...`. Work happens on `main`;
larger restructurings on a short-lived branch merged back. Push only when
the maintainer asks.

## Bugs in other projects

Bugs found in vmdisp9x, QuickInstall, distro packages, envytools and the
like go into `issues/` (gitignored), one Markdown file per issue: title,
link to the affected repository or tracker, status (ready / draft),
description, reproduction, evidence. The maintainer files them. The finding
itself still goes into our docs like any other.

## Private matters

Problems of a contributor's own PCs that are not
about the driver (a test PC's restart hang, its USB drivers, BIOS resets,
reinstalls), other devices and projects, purchases and
personal plans go into `journal.md` at the repository root (gitignored),
dated and with the file they concern. A tracked document keeps only what
the driver needs, in neutral words ("the test PC", "an external USB
keyboard and mouse"): the BIOS settings that matter for the driver, gate
evidence, findings about the driver on that PC.

## Licensing and provenance

The project is MIT. Code carried over from nouveau, Mesa, envytools or
vmdisp9x keeps its notices (`drv16/FORKED.md`, `core/hw/nv50_defs.h`).
Headers that describe Microsoft interfaces are written from interface facts
and checked mechanically against open references; no DDK text is copied
(`hal32/ddi/SOURCES.md`, `drv16/ddi16/SOURCES.md`, `vxd/SOURCES.md`;
the input VxD's `rcinput/SOURCES.md` is in the rcagent repository, where
the remote-control tools live). Keep it that way: no NVIDIA firmware,
no DDK headers, no Microsoft sample code in the repository.
