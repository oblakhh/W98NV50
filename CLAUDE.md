# nvlegacy — native Windows 98 driver for the GeForce GTS 250 (G92b)

Starting on the hardware: read `docs/HANDOVER.md` first (state of the code,
host setup, ordered first steps on the card, decisions still open).
Read `docs/DESIGN.md` before changing anything substantial; it is the spec.
`docs/SETUP.md` is the environment runbook. Both are exports of a living doc;
if they disagree with code, the code is wrong until a human says otherwise.

## Current phase

**Phase 5: Direct3D, DX9 DDI, fixed function** (`hal32/d3d/`, on the
shader compiler's fixed-function generators and NV50 backend). Exit
criterion: the DX7 SDK Direct3D samples and 3DMark2000 run on the card.
**Gate passed 2026-11-07** (owner's sign-off, `docs/hw/STATUS.md`). Order
set by the owner 2026-11-07 (DESIGN.md "Scope decision"): D7 (the DX8
runtime path, OPENPOINTS.md §2), phase 6 (vs 1.1, ps 1.1-1.4: the full
DX8.1 feature level, where Direct3D ends; no sm 2/3), then native
modesetting with scaling and clone mode, the driver tab, stabilisation,
OpenGL (OPENPOINTS.md §6).
Phase 4 passed 2026-11-03 (`docs/hw/STATUS.md`): every shader test runs on
the GTS 250 and matches the CPU interpreter (`make hw-test`, card on
vfio-pci, VM off). Start from HANDOVER.md §0 and the Direct3D part of
DESIGN.md. Native modesetting (1920x1200, hardware cursor, gamma) stays
the parallel Linux-side track.

Phase gates and exit criteria are in the "Phased plan" section of DESIGN.md.
Do not start a phase's work before the previous gate is recorded as passed in
`docs/hw/STATUS.md`.

## Build and test

    make            # Linux side: core library, shader compiler, nv50tool, tests
    make test       # runs core/tests, shader/tests, tools tests (no hardware needed)
    make hw-test    # tests that need the card bound to vfio-pci (see SETUP.md)
    make win98      # Open Watcom + MinGW: drv16, vxd, hal32 → install/
    make deploy     # copies install/ to the VM's SMB share (tools/vm/)
    make clean

    make gen-check / shader-hw-check / ddi-check / drv16-check   # cross-checks that need ref/ (tools/gen/fetch-refs.sh)

Linux builds need gcc, make, python3. Win98 builds need `WATCOM` set
(Open Watcom 2 in /opt/watcom) and `i686-w64-mingw32-gcc` on PATH.

## Rules that are not negotiable

1. **Caps follow passing tests.** Never advertise a shader version, texture
   format, or multisample type in `hal32/d3d/caps9.c` without a passing
   conformance test in `shader/tests` or `tests/sdk`.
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
| What does ioctl X take | `core/include/nv50core/api.h` |
| What to do next on the card | `docs/HANDOVER.md` |
| How does nouveau do it | `ref/linux/drivers/gpu/drm/nouveau/nvkm/` (`tools/gen/fetch-refs.sh`, pinned) |
| Register and method names | `core/hw/*.h`, generated from envytools rnndb |
| Pushbuffer encoding | `pushbuf/pb.h` |
| What is known about this card | `docs/hw/` |
| What the Win9x DDI really does | `docs/ddi/`, then the DDK docs (not in repo) |
| Test status per phase | `docs/hw/STATUS.md`, `tests/games.md` |
| What is still open, all phases | `OPENPOINTS.md` |

## Conventions

- Portable C lives in `core/` and `shader/`; OS-specific code only under
  `core/os/`, `vxd/`, `drv16/`, `hal32/`.
- Log through `os_log()`; it goes to stderr on Linux and COM1 in the VxD.
- Every hardware finding, however small, gets a line in `docs/hw/` with the
  date and how it was verified.
- Commits are small and name the phase: `p1: fifo: create IB-mode channel`.
- Bugs found in other projects (vmdisp9x, QuickInstall, distro packages...)
  go into `issues/` (gitignored), one Markdown file per issue: title, link to
  the affected repository or tracker, status (ready / draft), description,
  reproduction, evidence. The owner files them; do not ask, just write the
  file and keep working. The finding itself still goes into our docs
  (docs/hw/, docs/toolchain.md, SETUP.md) like any other.
