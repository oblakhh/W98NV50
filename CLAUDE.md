# nvlegacy — native Windows 98 driver for the GeForce GTS 250 (G92b)

Read `docs/README.md` for the map of the documentation, then
`docs/architecture.md` (how the driver is built) and `docs/roadmap.md`
(where it stands). `docs/DESIGN.md` is the spec; if it disagrees with
code, the code is wrong until a human says otherwise. The repository is
the source of truth for every document; the live design doc on claude.ai
is a snapshot of `docs/DESIGN.md`.

## Current phase

**OpenGL (phase 8)**, started 2026-11-15 by the owner's decision:
`docs/plans/opengl-plan.md` (an ICD, `nv50gl.dll`, with a native
fixed-function GL 1.1 subset for Quake 2, Quake III Arena, Return to
Castle Wolfenstein and the owner's added games; not Mesa), steps G0-G22,
gates 8.0-8.9. **Done for the first release** (the owner, 2026-11-18;
gates 8.0-8.5, 8.7 and 8.9 passed; the fresh install from the kit
passed); the release work is next: the user documents and the owner's
items of `docs/public-release.md` (`docs/roadmap.md`).
Stabilisation before it is done (the HAL lock, SEH crash
protection, the DOS box, the display recovery ladder, the smaller open
points the owner approved on 2026-11-15); the PDISPLAY-reset measurement
M1/M2 ran on 2026-11-18 (M1 yes, M2 no: rung 3 stays off). Direct3D ended at the full DX8.1 level (phase 6, passed
2026-11-07); native modesetting and the driver tab are done and in use. Bare-metal testing is unblocked:
card A sits in the i3 540 PC since 2026-11-14 (`docs/hw/card.md`).

Phase gates and exit criteria are in `docs/roadmap.md`; the gate log with
evidence is `docs/hw/STATUS.md`. Do not start a phase's work before the
previous gate is recorded as passed there.

## Build and test

    make            # Linux side: core library, shader compiler, nv50tool, tests
    make test       # runs core/tests, shader/tests, tools tests (no hardware needed)
    make hw-test    # tests that need the card bound to vfio-pci (docs/testing.md)
    make win98      # Open Watcom + MinGW: drv16, vxd, hal32, tab32 → install/out/
    make deploy     # copies install/out/ to the VM share (tools/vm/)
    make baremetal  # the kit for a real PC (install/BAREMETAL.md)
    make clean

    make gen-check / shader-hw-check / ddi-check / drv16-check   # cross-checks that need ref/ (tools/gen/fetch-refs.sh)

Linux builds need gcc, make, python3. Win98 builds need `WATCOM` set
(Open Watcom 2 in /opt/watcom) and `i686-w64-mingw32-gcc` on PATH.
Details: `docs/build.md`, `docs/environment.md`, `docs/testing.md`.
`make hw-test` runs only on a card nothing has used since the host
booted, or after the recovery `docs/environment.md` describes; never
while the VM runs.

The capture card is read only by the `nvlegacy-capd` user service
(`tools/vm/capd.py`), which keeps its stream open so the card always has
its EDID: take frames with `tools/vm/capshot.py` (it reads capd's
`latest.jpg`), watch with `tools/vm/capview.sh` (a client window); never
open `/dev/video0` with a second reader (docs/environment.md).

## Rules that are not negotiable

1. **Caps follow passing tests.** Never advertise a shader version, texture
   format, or multisample type in `hal32/d3d/init.c` without a passing
   conformance test in `shader/tests` or `tests/sdk`; likewise no OpenGL
   extension, pixel format or `GL_MAX_*` value in `gl/caps.c` without a
   passing `gl-gpu` scene and `gltest` case (docs/plans/opengl-plan.md
   section 6).
2. **core/ and shader/ compile with both GCC and Open Watcom.** C99 subset:
   no VLAs, no compound literals, no `_Static_assert`, no non-constant
   initialisers for local structs/arrays, fixed-width types from
   `core/include/nv50core/types.h`. Evidence and the full list:
   `docs/toolchain.md`; `make watcom-check` enforces it.
3. **`core/include/nv50core/api.h` is an ABI.** Bump `NV50CORE_API_VERSION`
   on any incompatible change; every client checks it in `GET_INFO`.
4. **Generated files are committed** together with the generator and its
   input snapshot (`core/hw/gen/`). A build never needs `ref/`.
5. **Diff first, write second.** Hardware init code is checked against the
   nouveau register dumps in `ref/dumps/` before it is trusted.
6. **Never touch VRAM the VBIOS owns**: the first 256 KB and the last 1 MB.
7. **Hangs must be loud.** Every fence wait has a timeout that logs PGRAPH
   and PFIFO status before anything else happens.

## Where to look

| Question | Place |
| --- | --- |
| How the driver is built, how a frame flows | `docs/architecture.md` |
| What does ioctl X take | `core/include/nv50core/api.h` |
| What is next, what is open | `docs/roadmap.md`, `docs/open-points.md` |
| What is known about this card | `docs/hw/` (index in `docs/hw/README.md`) |
| What the Win9x runtime and DDI really do | `docs/ddi/`, then the DDK docs (not in repo) |
| What a game or benchmark does | `docs/compat.md`, `tests/games.md` |
| How nouveau does it | `ref/linux/drivers/gpu/drm/nouveau/nvkm/` (`tools/gen/fetch-refs.sh`, pinned) |
| Register and method names | `core/hw/*.h`, generated from envytools rnndb |
| Pushbuffer encoding | `pushbuf/pb.h` |
| Tools, scripts and test programs | `docs/tools.md` |
| Host, VM and card handling | `docs/environment.md` |
| Toolchain facts (Watcom, MinGW) | `docs/toolchain.md` |

## Conventions

- **Private matters stay out of the repository** (the owner, 2026-11-18):
  the owner's machines' own troubles (not the driver's), other projects,
  purchases and personal matters go into `journal.md` at the root
  (gitignored), dated; driver-relevant facts stay in `docs/`, phrased
  neutrally ("the test PC"). The public name is **nv50-legacy**;
  internal names (files, registry keys, this folder) stay `nvlegacy`.
- Portable C lives in `core/` and `shader/`; OS-specific code only under
  `core/os/`, `vxd/`, `drv16/`, `hal32/`, `tab32/`.
- Log through `os_log()`; it goes to stderr on Linux, to COM1 and the log
  ring in the VxD.
- Every hardware finding, however small, goes into the topic document in
  `docs/hw/` with the date and how it was verified; runtime and DDI
  findings into `docs/ddi/`; application findings into `docs/compat.md`.
  Open questions go into `docs/open-points.md`. Write facts in the present
  tense; the date is evidence, not narrative.
- Commits are small and name the phase or track: `p1: fifo: create IB-mode
  channel`, `docs: ...`.
- Bugs found in other projects (vmdisp9x, QuickInstall, distro packages...)
  go into `issues/` (gitignored), one Markdown file per issue: title, link to
  the affected repository or tracker, status (ready / draft), description,
  reproduction, evidence. The owner files them; do not ask, just write the
  file and keep working. The finding itself still goes into our docs like
  any other.
