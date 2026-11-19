# Documentation map

Written in the present tense about how things are and why. Dates appear
as evidence ("measured 2026-11-03"), not as narrative. When a document
and the code disagree, the code is the arbiter until a human says
otherwise.

## Orientation

| File | What it is |
| --- | --- |
| `architecture.md` | The driver as built: binaries, GPU core, channels, memory, the HALs, the shader compiler, display, the tab, logging, how a frame flows, repository layout. |
| `DESIGN.md` | The design document: goals, scope, the decisions behind the architecture, risks. The repository copy is the source of truth; the live copy on claude.ai is a snapshot. |
| `roadmap.md` | Phases, gates and dates; the tracks after phase 6; the decisions that shape the order. |
| `open-points.md` | Everything known to be open, by topic. |
| `history.md` | A short timeline. |

## Building, environment, testing, tools

| File | What it is |
| --- | --- |
| `build.md` | Build targets and what each needs. |
| `environment.md` | The host, the card switching, the Windows 98 VM, the bare-metal PC. |
| `testing.md` | `make test`, `make hw-test`, the VM test programs, benchmarks, evidence. |
| `tools.md` | Every tool, script, generator and guest program: purpose, status, recommendation. |
| `toolchain.md` | What is proven about Open Watcom and MinGW for Windows 98 (the evidence behind rule 2). |

## Knowledge bases

| Directory or file | What it holds |
| --- | --- |
| `hw/` | What is known about the GTS 250, measured on the card: the card, the core bring-up, the 2D and 3D engines, the display, the context program, the registers. `hw/STATUS.md` is the phase gate log. |
| `ddi/` | What the Windows 9x DirectX runtime, GDI and Windows itself really do, as observed; the DDI headers and their provenance; open DDI questions. |
| `compat.md` | Games, benchmarks and SDK samples: what each does, what it needs, what is open. |
| `display-policy.md` | The display policy (ports, screens, clone, scaling), approved by the owner. |

## Working plans

`plans/` holds the step-by-step plans of the tracks after phase 6
(native modesetting, the driver tab, FSAA and its compression, phase 6
itself, the HAL lock and the fault frame of stabilisation items 11 and
12, the mini-VDD), and `8800gt.md`, a not-scheduled plan for a second card in the dev
host. They are working documents with their step status; the facts they
established are in the knowledge bases, the leftovers in `open-points.md`.

## Release

`public-release.md`: the checklist for taking the repository public, and
what the first release (0.9.0) added on the user side. The project's
public name is nv50-legacy; the repository and the internal names stay
nvlegacy (`build.md` "The version"). The user documents
themselves are outside `docs/`: `README.md` (the front page, users
first), `RELEASE-NOTES.md` (what is in the version, requirements, known
limits and issues, tested games), `install/README.md` (the kit's
`README.TXT`, the short install guide) and `install/BAREMETAL.md` (the
kit's `GUIDE.TXT`, the full guide). The version is kept in
`core/include/nv50core/version.h` (`build.md` "The version").

## History

`history/` holds frozen documents that code comments and provenance files
still cite by section: `hw-log.md` (the dated hardware log, "STATUS.md
<date>"), `handover.md` (the 2026-10-30 handover to the hardware, "HANDOVER.md
§n") and `open-points-2026-11-13.md` (the last diary-style open-points
list, "OPENPOINTS.md section n"). The knowledge base does not depend on
them; the live open items are in `open-points.md`.
