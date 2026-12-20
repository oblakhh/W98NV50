# W98NV50: native Windows 98 driver for Tesla-generation GeForce cards (G8x/G9x)

Read `docs/README.md` for the map of the documentation, then
`docs/architecture.md` (what the driver is, why, and how it is built)
and `docs/roadmap.md` (where it goes). `CONTRIBUTING.md` is the way in
for people, and it holds for agents too.

## State

Desktop and native modesetting, DirectDraw and Direct3D up to the DirectX 8.1 level, an
OpenGL 1.4.0 ICD with S3TC and multisample pixel formats, transparency
antialiasing, full-screen DOS boxes with the mini-VDD, the GeForce tab.
Cards: the GeForce GTS 250 and the GeForce 8800 GT (`README.md`
"Supported cards"). Next: `docs/roadmap.md` (stabilisation and
compatibility, more Tesla-generation cards, the shadow framebuffer for
DOS games, a faster depth buffer for older games, 8-bit paletted
textures, test what we ship); the work list is `docs/open-points.md`.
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
`docs/build.md`, `docs/environment.md` (the setup guide),
`docs/hardware.md` (what hardware a setup needs), `docs/testing.md`.
`make hw-test` runs only on a card nothing has used since the host
booted, or after the recovery `docs/environment.md` describes; never
while the VM runs. The remote-control agent for the VM
and test PCs is RCAGENT (rcagent, rcinput, the rcremote client), its own
repository (https://github.com/oblakhh/RCAGENT), cloned at
`$RCAGENT_DIR` (default `../rcagent`) and reached through the shim
`tools/remote/rcremote.py`. Document the tool itself there, not here:
this repository keeps only how the driver work uses it,
`docs/environment.md` 5.17.

Where a capture device is set up (`docs/environment.md` 5.14) it is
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

The documents are for people first. Keep them few, short and current:
an agent that follows documents a person can read needs no extra ones.

1. **Three shelves.** For users, in the root and shipped in the kit as
   plain text: `README.md`, `INSTALL.md`, `GAMES.md`, `SETTINGS.md`,
   `TROUBLESHOOTING.md`, `RELEASE-NOTES.md`. For developers:
   `CONTRIBUTING.md`, `docs/README.md`, `docs/build.md`,
   `docs/environment.md`, `docs/hardware.md`, `docs/testing.md`,
   `docs/tools.md`. Reference to dig into: `docs/architecture.md`,
   `docs/hw/`, `docs/ddi/`, `docs/software.md`, `docs/toolchain.md` and
   each code folder's `README.md` and `design.md`. Add a document only
   when none of these is its home.
2. **A fact stands once**, where a reader looks for it. Everything else
   links to it. Reference facts only: what is true today, in the
   present tense. How something was found, what was tried first and who
   did it belong in the commit message. A date stands only beside a
   measured number that needs it.
3. **Short, plain sentences that talk to the reader.** Match the tone
   of the document you edit. No semicolons in prose, the spelling
   "license".
4. **Say "the graphics card"** where the model does not matter, and
   name the model where it does. Card-specific facts go to the card's
   file (`docs/hw/gts250.md`, `docs/hw/8800gt.md`), shared ones to
   `docs/hw/basics.md` and the topic files.
5. **A code change updates its documents in the same commit.** A game
   result goes into `GAMES.md`, what a developer needs to know about
   the game into `docs/software.md`.
6. **Open items live only in `docs/open-points.md`.** Closing one moves
   its fact to the reference document and deletes the item.
7. **The user documents** are plain ASCII with lines near 72
   characters, Windows 98 paths and no repository jargon. They name
   each other by their `.md` names: `install/baremetal.sh` turns those
   into the kit's `.TXT` names.
8. **Before you rename a file or a heading**, grep for citations (code
   comments cite documents by path, section number and heading) and fix
   them. `make doc-check` (part of `make test`) checks every link and
   citation.
9. **The archive** is `docs/history/`: what is no longer current goes
   there, and what no longer helps a reader may go. `ref/` is never
   touched.
10. **Plans**: larger work gets a plan in `docs/plans/`. Once executed,
    its surviving facts go into the reference documents and the plan
    moves unchanged to `docs/history/plans/`.
11. **Private matters stay out of tracked files.** You may keep a
    journal in `private/journal.md` (folder is gitignored) for session notes,
    the owner's machines' own troubles, other projects and plans.

## Where to look

| Question | Place |
| --- | --- |
| What the driver is, why, how it is built, how a frame flows | `docs/architecture.md`, then the folder's `design.md` |
| What is next, what is open | `docs/roadmap.md`, `docs/open-points.md` |
| How it got here, which decisions were taken | `docs/history.md` |
| What does ioctl X take | `core/include/nv50core/api.h` |
| What is known about the cards | `docs/hw/` (index in `docs/hw/README.md`) |
| What the Win9x runtime and DDI really do | `docs/ddi/`, then the DDK docs (not in repo) |
| Which games run, what a game does | `GAMES.md`, `docs/software.md`, `tests/games.md` |
| The driver's settings and switches | `SETTINGS.md`, `vxd/design.md` |
| How nouveau does it | `ref/linux/drivers/gpu/drm/nouveau/nvkm/` (`tools/gen/fetch-refs.sh`, pinned) |
| Register and method names | `core/hw/*.h`, generated from envytools rnndb |
| Pushbuffer encoding | `pushbuf/pb.h`, `pushbuf/README.md` |
| Tools, scripts and test programs | `tools/README.md`, `docs/tools.md`, `docs/testing.md` |
| Setting up a host, VM and test PC | `docs/environment.md`, `docs/hardware.md` |
| Toolchain facts (Watcom, MinGW) | `docs/toolchain.md` |

## Conventions

- Portable C lives in `core/`, `shader/`, `gl/` and `pushbuf/`;
  OS-specific code only under `core/os/`, `vxd/`, `drv16/`, `hal32/`,
  `gl32/`, `tab32/`.
- Log through `os_log()`; it goes to stderr on Linux, to COM1 and the log
  ring in the VxD.
- Commits are small and name the part or track: `fifo: create IB-mode
  channel`, `disp: policy: ...`, `docs: ...`. Work happens on a feature branch
  and reaches `main` through a pull request, one topic each (the
  template is `.github/pull_request_template.md`). A release is a tag
  on `main` (`docs/build.md` "Releases"). Push only when the owner
  asks.
- Bugs found in other projects (vmdisp9x, QuickInstall, distro packages...)
  go into `issues/` (gitignored), one Markdown file per issue: title, link to
  the affected repository or tracker, status (ready / draft), description,
  reproduction, evidence. The owner files them; do not ask, just write the
  file and keep working. The finding itself still goes into our docs like
  any other.
