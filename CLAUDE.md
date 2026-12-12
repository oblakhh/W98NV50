# W98NV50: native Windows 98 driver for the GeForce GTS 250 (G92b)

Read `docs/README.md` for the map of the documentation, then
`docs/design.md` (what the driver is and why), `docs/architecture.md`
(how it is built) and `docs/roadmap.md` (where it goes). The repository
is the source of truth for every document.

When code and a document disagree, the kind of document decides
(`docs/README.md` "When a document and the code disagree"):

- **Reference from outside** (NVIDIA's and Microsoft's documents, the
  DDK, envytools, nouveau's register dumps in `ref/`): read-only facts.
  If working code contradicts one, record an erratum next to where we
  use the fact, with the evidence. Do not edit the reference.
- **Evidence records** (our measurements and experiments, mostly
  `docs/hw/`): the best evidence today. Change them when newer evidence
  arrives, with the method and the date.
- **Our own design and contract documents** (`docs/design.md`, the
  folders' `design.md`, `api.h`): case by case. Fix a stale document,
  fix a bug in the code, or examine something undocumented that works
  and then document it as a finding. Do not fit either side to the other
  before you have examined which one is wrong.

## State

Version 0.10.0, the first public release: desktop and native
modesetting, DirectDraw and Direct3D up to the DirectX 8.1 level, an
OpenGL 1.4.0 ICD with S3TC and multisample pixel formats, transparency
antialiasing, full-screen DOS boxes with the mini-VDD, the GeForce tab.
Passed gates: `docs/gates.md`. Next: `docs/roadmap.md` (stabilisation and
compatibility, the GeForce 8800 GT, the shadow
framebuffer for DOS games); the work list is `docs/open-points.md`.
Larger work starts from a plan in `docs/plans/` with exit criteria; do not
start an item's implementation before its plan is agreed.

## Build and test

    make            # Linux side: core library, shader compiler, OpenGL core, nv50tool, tests
    make test       # runs core/tests, shader/tests, gl tests, tools tests (no hardware needed)
    make hw-test    # tests that need the card bound to vfio-pci (docs/testing.md)
    make win98      # Open Watcom + MinGW: drv16, vxd, hal32, gl32, tab32 → install/out/
    make deploy     # copies install/out/ to the VM share (tools/vm/)
    make baremetal  # the install kit: install/out/W98NV50-<version>.zip
    make clean

    make gen-check / shader-hw-check / ddi-check / drv16-check   # cross-checks that need ref/ (tools/gen/fetch-refs.sh)

Linux builds need gcc, make, python3. Win98 builds need `WATCOM` set
(Open Watcom 2) and `i686-w64-mingw32-gcc` on PATH. Details:
`docs/build.md`, `docs/environment.md` (a generic setup guide),
`docs/testing.md`. `make hw-test` runs only on a card nothing has used
since the host booted, or after the recovery `docs/environment.md`
describes; never while the VM runs. The remote-control agent for the VM
and test PCs is RCAGENT (rcagent, rcinput, the rcremote client), its own
repository (https://github.com/oblakhh/RCAGENT), cloned at
`$RCAGENT_DIR` (default `../rcagent`) and reached through the shim
`tools/remote/rcremote.py`. Document the tool itself there, not here:
this repository keeps only how the driver work uses it,
`docs/environment.md` 5.17.

On the reference host (`docs/reference-setup.md`) the capture device is
read only by the `w98nv50-capd` user service (`tools/vm/capd.py`),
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
   tracked file. The name is **W98NV50**, public and internal (registry
   keys, the kit's folder, the version strings), in lower case only in
   paths and identifiers (this folder `w98nv50`, the host's file, group
   and service names). The driver's file names keep `nv50`
   (`docs/history.md` 2026-12-05, 2026-12-08).
8. **Every document opens with an introduction that talks to the
   reader** ("Here you find ..."), with no sentence about the document
   itself or its audience.
9. **The archive is append-only**: `docs/history/` and
   `docs/hw/history.md` are never edited, only added to. `ref/` is never
   touched.
10. **Plans**: new larger work gets a plan in `docs/plans/`; once
    executed, its surviving facts are folded into the design docs and the
    plan moves unchanged to `docs/history/plans/`.
11. **Wording**: "license", no semicolons in prose, present facts only
    (no narrative, former names, commit hashes or branch and release
    progress), no other project named except as a credit, a source or a
    need of a setup, and RCAGENT. A table cell holds at most about 60
    words. A check count or score is stated once, in its results home.
    The full rule set is `docs/README.md` "Rules for writing", and
    `make doc-check` (part of `make test`) checks every link and
    citation.
12. **How the documents sound** (`docs/README.md` "Rules for writing",
    "How the documents sound"): talk to the reader with "you", in short,
    plain sentences. Give the reason instead of a bare rule, taken only
    from what is on record, and keep "never", "must" and "always" only
    where they are the clearest words (`make doc-check` counts them and
    the openings against the baseline). At most one bold warning per
    section. "Tested with ..." instead of a blanket claim. The user
    documents (`README.md` down to its kit-end marker, the install guide,
    `RELEASE-NOTES.md`) are plain ASCII text in the kit: plain words,
    Windows 98 paths, lines near 72 characters, lists rather than wide
    tables, no repository jargon above the marker. This file keeps its
    instruction voice.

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
| What to read first, how to write and check the docs | `docs/README.md` ("First hour", "Rules for writing", "Checking the documents") |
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
