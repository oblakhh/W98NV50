# W98NV50: native Windows 98 driver for Tesla-generation GeForce cards (G8x/G9x)

Read `docs/README.md` for the map of the documentation, then
`docs/architecture.md` (what the driver is, why, and how it is built)
and `docs/roadmap.md` (where it goes). `CONTRIBUTING.md` is the way in
for people, and it holds for agents too.

## State

Desktop and native modesetting, DirectDraw and Direct3D up to the DirectX 8.1 level, an
OpenGL 1.4.0 ICD with S3TC and multisample pixel formats, 8-bit
paletted textures, transparency antialiasing, full-screen DOS boxes with the mini-VDD and the shadow framebuffer, the driver's three tabs.
Cards: the GeForce GTS 250, 8800 GT and 9800 GT (`README.md`
"Supported cards"). Next: `docs/roadmap.md` (stabilisation and
compatibility, more Tesla-generation cards, test what we ship, three
tabs and settings per game); the work list is `docs/open-points.md`.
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
   file (`docs/hw/gts250.md`, `docs/hw/8800gt.md`, `docs/hw/9800gt.md`),
   shared ones to `docs/hw/basics.md` and the topic files.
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

## Branches, pull requests and releases

A simplified Gitflow. `CONTRIBUTING.md` "How code gets in" explains it to
people, `docs/build.md` "Continuous integration" and "Releases" has the
workflows and the checklists. These rules hold for every session:

1. **`main` is the released driver**, and the default branch. Nothing is
   on it, no document either, that is not in the release. A merge into
   it publishes: `release.yaml` builds, tags `vX.Y.Z` and makes the
   GitHub release. Never tag by hand.
2. **`devel` is the next release**: finished changes that build and pass
   `make test`. A push to it publishes the pre-release `snapshot`,
   version `X.Y.Z-snapshot-YYYYMMDD-HHMM`. A green build does not mean
   that a card has run it: say which it is.
3. **`main` changes only by pull request.** Our own work goes to `devel`
   without one, from its branch and only when the owner says so for
   that branch (rule 7).
4. **Every piece of work is a branch from the tip of `devel`**:
   `feature/<topic>`, or `fix/<topic>` for a bug. A branch holds a
   whole working feature: the code, its tests, its documents and what
   the tests on the cards showed. Do not split a feature over several
   branches, and do not open one for each small step or finding: what
   belongs to the feature goes into its branch. Unrelated work gets its
   own.
5. **The branch stays on this machine while it grows**, and it may be
   messy, with as many commits as the work brings. Push it early only
   when others work on it, with a pull request to follow, or to keep the
   state of a long piece of work safe.
6. **Before it goes to `devel`, treat it like a pre-release**: rebase on
   `origin/devel` (never merge `devel` into the branch) and squash its
   commits into a clean series: as many as needed, as few as possible.
   They build on each other or stand each on its own, whichever suits
   the feature. Each one builds, and its message makes it easy to
   understand what changed and why. Fixes to the branch's own work
   disappear in the commit they fix. Then `make test`, the card tests
   that the change calls for, the documents, and a line in the top
   section of `RELEASE-NOTES.md` when users notice the change. Tell the
   owner what ran, on which card and where, and what did not.
7. **Onto `devel` only when the owner says so**, each time. Push the tidy
   branch once: `devel` takes no commit without a green build. When it is
   green: `git push origin <branch>:devel`, a fast-forward. Look at the
   snapshot's run afterwards, then delete the branch.
8. **A pull request to `devel`** is for contributors and for topics worth a
   discussion. Fill in the template. Rebase merge when each commit says
   something of its own, else squash, never a merge commit. `devel` to
   `main` always gets a merge commit.
9. **A release** is the owner's decision: a pull request from `devel` to
   `main`, after the tests on the cards and a round of games. The
   version on `devel` is always the next one, and its section in the notes
   has no date: the build puts the day of the merge into the kit. After
   the release a commit on `devel` starts the next version, with
   `tools/setversion.py`, never by hand.
10. **An urgent fix** of the released driver is the one exception:
    `hotfix/<topic>` from `main`, with the next patch number, by pull
    request to `main`, then `main` merged back into `devel` at once
    (`docs/build.md` "Releases").
11. **A contributor's pull request** goes to `devel` as well. Read all of
    it, the workflows and scripts first, before anything of it is built
    or run on our machines: a driver can harm a PC, a build script the
    host.
12. **Pull requests, releases and `main` are the owner's.** Never rewrite
    `main` or `devel`, and never touch a contributor's branch. A branch of
    our own may be force pushed after a rebase.
13. **What the owner reviews is checked out in the main folder.** Extra
    worktrees under `tmp/` are for parallel work only.

## Conventions

- Portable C lives in `core/`, `shader/`, `gl/` and `pushbuf/`;
  OS-specific code only under `core/os/`, `vxd/`, `drv16/`, `hal32/`,
  `gl32/`, `tab32/`.
- Log through `os_log()`; it goes to stderr on Linux, to COM1 and the log
  ring in the VxD.
- The subject of a commit names the part: `fifo: create IB-mode channel`,
  `disp: policy: ...`, `docs: ...`. How many commits a branch brings to
  `devel`: "Branches, pull requests and releases", rule 6.
- Bugs found in other projects (vmdisp9x, QuickInstall, distro packages...)
  go into `issues/` (gitignored), one Markdown file per issue: title, link to
  the affected repository or tracker, status (ready / draft), description,
  reproduction, evidence. The owner files them; do not ask, just write the
  file and keep working. The finding itself still goes into our docs like
  any other.
