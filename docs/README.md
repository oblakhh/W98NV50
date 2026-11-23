# Documentation map

The developer documentation of nv50-legacy: what each document is for,
where a given kind of fact lives, and the rules that keep it that way.
Users start at the root `README.md` and `RELEASE-NOTES.md`; developers
start here, then `design.md` and `architecture.md`. Everything is written
in the present tense about how things are; dates appear only as evidence
("measured on card B, 2026-11-03") or in the history files. When a
document and the code disagree, the code is the arbiter until a
maintainer decides otherwise.

## Three roles

Every code folder has a `README.md`; folders with enough material also
have a `design.md` and, where useful, a `history.md`. `docs/` itself
follows the same split.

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
| `roadmap.md` | What comes after 0.9.0: four items, each with its goal, what "done" means and what is not planned. |
| `open-points.md` | The single list of everything known to be open, by part of the system, each with what closes it. |
| `history.md` | The timeline up to 0.9.0, the decision log, what was overturned or parked. |
| `gates.md` | The passed phase gates with their evidence in short. |

**Building, environment, testing, tools**

| File | What it is |
| --- | --- |
| `build.md` | Build targets, what each needs, the version source. |
| `toolchain.md` | What is proven about Open Watcom and MinGW for Windows 98 (the evidence behind rule 2). |
| `environment.md` | How to set up a development environment: a Linux host with the card on vfio-pci, the Windows 98 VM, optionally a capture device and a bare-metal PC. |
| `reference-setup.md` | The machines this project runs on (the reference host, the reference VM, the test PC, card A and card B) and their quirks. |
| `testing.md` | `make test`, `make hw-test`, the VM test programs, benchmarks, what counts as evidence. |
| `tools.md` | The tool families and what each is for; the inventory is `tools/README.md`. |

**Knowledge bases** (topic files, cited by name and heading)

| Directory or file | What it holds |
| --- | --- |
| `hw/` | What is known about the GTS 250, measured on the card: the card, the core bring-up, the 2D and 3D engines, the display, the context program, the registers. `hw/history.md` is the dated hardware log (append-only); `hw/STATUS.md` points to it and to `gates.md`. |
| `ddi/` | What the Windows 9x DirectX runtime, GDI, the VDD and OPENGL32.DLL really do, as observed; the DDI headers and their provenance; the settled DDI questions. |
| `compat.md` | Games, benchmarks and SDK samples: what each does, what it needs, how it runs. |
| `display-policy.md` | The display policy: ports, screens, clone mode, scaling. |

**Plans and the archive**

| Directory | What it holds |
| --- | --- |
| `plans/` | Plans not yet executed: the GeForce 8800 GT (`8800gt.md`), the shadow framebuffer (`shadowfb-plan.md`), S3TC texture compression for OpenGL (`s3tc-plan.md`, branch `gl-s3tc`) and multisample pixel formats for OpenGL (`msaa-plan.md`, branch `gl-msaa`). Once a plan is executed, its facts are folded into the design documents and the plan moves to `history/plans/`. |
| `history/` | The project archive, append-only (existing files are never edited): the design and the roadmap as they stood in 2026-11 (`DESIGN-2026-11.md`, `roadmap-2026-11.md`), the full gate log with the runs that did not pass (`gate-log-2026-11.md`), the record of the runtime's DP2 responses (`dp2-responses.md`), and the executed plans (`plans/`, text unchanged so that section citations still resolve). |

The code folders' own documents (`architecture.md` section 14 has the
tree):

| Folder | Documents |
| --- | --- |
| `core/` (with `core/hw/`, `core/bios/`) | `README.md` each |
| `core/disp/` | `README.md`, `design.md` (the display engine, the recovery ladder) |
| `vxd/` | `README.md`, `design.md` (the VxD, the mini-VDD, the registry switches) |
| `drv16/` | `README.md`, `design.md` |
| `hal32/` | `README.md`, `design.md` (sections numbered and cited), `history.md` |
| `shader/` | `README.md` (the compiler's overview); `ir/`, `frontend/` and `backend/nv50/` each a `README.md` and a `design.md` (section numbers kept from the former READMEs and the former `FF.md`) |
| `gl/` | `README.md`, `design.md` (the OpenGL driver) |
| `gl32/`, `tab32/`, `pushbuf/` | `README.md` each |
| `tools/` | `README.md` (the tool index) and a `README.md` per tool folder |
| `tests/` | `README.md`, `games.md`, `sdk/README.md` |
| `install/` | `README.md` and `BAREMETAL.md`, the kit's user documents |

## Where does a fact live

A fact is written once, in the place below, and everything else links to
it.

| Kind of fact | Place |
| --- | --- |
| A register, a method, a measured behaviour of the card | `docs/hw/` topic file, with "(method, date)" |
| What Windows, the DirectX runtime, the VDD or OPENGL32.DLL does | `docs/ddi/` topic file |
| How a game, benchmark or sample behaves on the driver | `docs/compat.md` |
| A toolchain fact (Open Watcom, MinGW, Win98 binaries) | `docs/toolchain.md` |
| A code contract, invariant or sequence | the code folder's `design.md` (or `README.md` where there is no design.md) |
| An ioctl's arguments | `core/include/nv50core/api.h` |
| Why the project is shaped as it is | `docs/design.md`; the decision and its date in `docs/history.md` |
| Something known to be open | `docs/open-points.md`, and nowhere else |
| A passed gate | `docs/gates.md` |
| A tool's purpose and use | `tools/README.md` and the tool folder's README |
| How to set up a machine | `docs/environment.md`; the reference machines' specifics in `docs/reference-setup.md` |
| What users get, the known issues | `RELEASE-NOTES.md` (root) |
| Private matters (troubles of a contributor's own machines that are not the driver's, purchases) | `journal.md` at the root, gitignored; never in tracked files |

## Rules for writing

- Present tense. A fact may carry one evidence parenthesis, "(method,
  date)"; no times of day, no step ids as headings, no "first results".
- Closing an open item means: the fact goes into its reference document
  and the item is deleted from `open-points.md`, in the same commit.
- A code change updates its folder's `README.md` or `design.md` in the
  same commit.
- Before renaming a file or a heading, grep for citations and fix them.
  Numbered sections, the design's directions and numbered questions are
  never renumbered: code comments cite them.
- Generic text names no machine; the reference machines are "the
  reference host", "the reference VM", "the test PC", "card A" and
  "card B" (`reference-setup.md`).
- Every document opens with an introduction; files over about 200 lines
  get a contents list.
- `docs/history/` and `docs/hw/history.md` are append-only; `ref/` is
  never touched.

## For agents and for humans

- **Agents** start with the root `CLAUDE.md` (build and test commands,
  the non-negotiable rules, where to look), then this map.
- **Humans** new to the project: the root `README.md`, then `design.md`,
  then `architecture.md`; `CONTRIBUTING.md` for how changes are made;
  `environment.md` and `testing.md` before touching a card.
- **Users** of the driver: the root `README.md`, `RELEASE-NOTES.md`, and
  the kit's guides (`install/README.md`, `install/BAREMETAL.md`).
