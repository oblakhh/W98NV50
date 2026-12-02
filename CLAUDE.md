# nv50-legacy (internally nvlegacy): native Windows 98 driver for the GeForce GTS 250 (G92b)

Read `docs/README.md` for the map of the documentation, then
`docs/design.md` (what the driver is and why), `docs/architecture.md`
(how it is built) and `docs/roadmap.md` (where it goes). `docs/design.md`
is the spec; if it disagrees with code, the code is wrong until a human
says otherwise. The repository is the source of truth for every document.

## State

Version 0.9.0, the first public release: desktop and native modesetting,
DirectDraw and Direct3D up to the DirectX 8.1 level, an OpenGL 1.1 subset
ICD, full-screen DOS boxes with the mini-VDD, the GeForce tab. Since
then: OpenGL 1.4.0 with S3TC and multisample pixel formats,
transparency antialiasing. Passed
gates: `docs/gates.md`. Next: `docs/roadmap.md` (stabilisation and
compatibility, the rest of the OpenGL item, the GeForce 8800 GT, the shadow
framebuffer for DOS games); the work list is `docs/open-points.md`.
Larger work starts from a plan in `docs/plans/` with exit criteria; do not
start an item's implementation before its plan is agreed.

## Build and test

    make            # Linux side: core library, shader compiler, OpenGL core, nv50tool, tests
    make test       # runs core/tests, shader/tests, gl tests, tools tests (no hardware needed)
    make hw-test    # tests that need the card bound to vfio-pci (docs/testing.md)
    make win98      # Open Watcom + MinGW: drv16, vxd, hal32, gl32, tab32 → install/out/
    make deploy     # copies install/out/ to the VM share (tools/vm/)
    make baremetal  # the install kit: install/out/nv50-legacy-<version>.zip
    make clean

    make gen-check / shader-hw-check / ddi-check / drv16-check   # cross-checks that need ref/ (tools/gen/fetch-refs.sh)

Linux builds need gcc, make, python3. Win98 builds need `WATCOM` set
(Open Watcom 2) and `i686-w64-mingw32-gcc` on PATH. Details:
`docs/build.md`, `docs/environment.md` (a generic setup guide),
`docs/testing.md`. `make hw-test` runs only on a card nothing has used
since the host booted, or after the recovery `docs/environment.md`
describes; never while the VM runs. The remote-control agent for test
PCs (rcagent, rcinput, the rcremote client; formerly nvagent) lives in
its own repository next to this one (`../rcagent`;
`tools/remote/rcremote.py` is a shim).

On the reference host (`docs/reference-setup.md`) the capture device is
read only by the `nvlegacy-capd` user service (`tools/vm/capd.py`),
which keeps its stream open so the card always has its EDID: take frames
with `tools/vm/capshot.py`, watch with `tools/vm/capview.sh`; never open
`/dev/video0` with a second reader.

## Rules that are not negotiable

1. **Caps follow passing tests.** Never advertise a shader version, texture
   format, or multisample type in `hal32/d3d/init.c` without a passing
   conformance test in `shader/tests` or `tests/sdk`; likewise no OpenGL
   extension, pixel format or `GL_MAX_*` value in `gl/caps.c` without a
   passing `gl-gpu` scene and `gltest` case (`gl/README.md`).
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

## Documentation

The docs are part of the code: they are kept current in the same commit
as the change, and they must stay readable for a newcomer with their own
machines.

1. **Three roles per folder.** `README.md`: what the folder is, current
   state, a file table, how to build, use and test it (no dates, no
   narrative, no open lists). `design.md`: the technical reference for
   that code (contracts, invariants, sequences, measured facts).
   `history.md`: how it evolved and the decisions, only where useful. A
   new top-level code folder gets a README; a subfolder gets one when it
   is built or used on its own, otherwise its parent's README describes
   it in its file table.
2. **Facts live once.** Hardware in `docs/hw/`, the Windows 9x runtime and
   DDI in `docs/ddi/`, applications in `docs/compat.md`, the toolchain in
   `docs/toolchain.md`, code contracts in the folder's `design.md`,
   project decisions in `docs/history.md` (decision log). Everything else
   links to them. `docs/README.md` has the "where does a fact live" table.
3. **Present tense; a date only as evidence**, with the method: "fact
   (measured with X on the test PC, 2026-11-19)". No step ids, session
   narrative or "first results" outside history files; replace a
   superseded result by the final fact and put an overturned decision into
   the history.
4. **Open items live only in `docs/open-points.md`**, in the section of
   their part. Closing one: the fact goes to its reference doc and the
   item is deleted, in the same commit.
5. **A code change updates its folder's README or design.md** in the same
   commit when it changes what they say.
6. **Before renaming a file or a heading**, grep for citations (code
   comments cite docs by path, section number and heading) and fix them.
   Never renumber numbered sections, directions or questions.
7. **Generic text names no machine.** The project's own machines are
   described once in `docs/reference-setup.md` (the reference host, the
   reference VM, the test PC, cards A and B) and named that way elsewhere.
   Private matters (the owner's machines' own troubles, other projects,
   purchases) go into `journal.md` at the root (gitignored), never into a
   tracked file. The public name is **nv50-legacy**; internal names
   (files, registry keys, this folder) stay `nvlegacy`.
8. **Every document opens with an introduction** (what it covers, for
   whom); files over about 200 lines get a contents list.
9. **The archive is append-only**: `docs/history/` and
   `docs/hw/history.md` are never edited, only added to. `ref/` is never
   touched.
10. **Plans**: new larger work gets a plan in `docs/plans/`; once
    executed, its surviving facts are folded into the design docs and the
    plan moves unchanged to `docs/history/plans/`.

## Where to look

| Question | Place |
| --- | --- |
| What the driver is and why, phases and gates | `docs/design.md`, `docs/gates.md` |
| How it is built, how a frame flows | `docs/architecture.md`, then the folder's `design.md` |
| What is next, what is open | `docs/roadmap.md`, `docs/open-points.md` |
| How it got here, which decisions were taken | `docs/history.md` |
| What does ioctl X take | `core/include/nv50core/api.h` |
| What is known about this card | `docs/hw/` (index in `docs/hw/README.md`) |
| What the Win9x runtime and DDI really do | `docs/ddi/`, then the DDK docs (not in repo) |
| What a game or benchmark does | `docs/compat.md`, `tests/games.md` |
| How nouveau does it | `ref/linux/drivers/gpu/drm/nouveau/nvkm/` (`tools/gen/fetch-refs.sh`, pinned) |
| Register and method names | `core/hw/*.h`, generated from envytools rnndb |
| Pushbuffer encoding | `pushbuf/pb.h`, `pushbuf/README.md` |
| Tools, scripts and test programs | `tools/README.md`, `docs/tools.md`, `docs/testing.md` |
| Setting up a host, VM and test PC | `docs/environment.md`; the project's own machines: `docs/reference-setup.md` |
| Toolchain facts (Watcom, MinGW) | `docs/toolchain.md` |

## Conventions

- Portable C lives in `core/`, `shader/`, `gl/` and `pushbuf/`;
  OS-specific code only under `core/os/`, `vxd/`, `drv16/`, `hal32/`,
  `gl32/`, `tab32/`.
- Log through `os_log()`; it goes to stderr on Linux, to COM1 and the log
  ring in the VxD.
- Commits are small and name the part or track: `fifo: create IB-mode
  channel`, `disp: policy: ...`, `docs: ...`. Work happens on `main`; push
  only when the owner asks.
- Bugs found in other projects (vmdisp9x, QuickInstall, distro packages...)
  go into `issues/` (gitignored), one Markdown file per issue: title, link to
  the affected repository or tracker, status (ready / draft), description,
  reproduction, evidence. The owner files them; do not ask, just write the
  file and keep working. The finding itself still goes into our docs like
  any other.
