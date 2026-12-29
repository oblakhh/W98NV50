# tools: the index

Here you find the tools around the driver, none of them part of it: host
scripts for the card and the VM, the Linux card tools, the generators
and toolchain checks, the guest test programs, DOS probes, a device
model for hardware-free tests, and the shim for remote control. Each
folder's README lists its files, what each does and what it needs. How
the families are used together is in
[docs/tools.md](../docs/tools.md), building in
[docs/build.md](../docs/build.md), and the test procedures in
[docs/testing.md](../docs/testing.md).

| Folder | What | Runs on | Needs beyond a Linux host |
| --- | --- | --- | --- |
| [`gen/`](gen/README.md) | generators of committed files, the toolchain checks (Open Watcom subset, api.h layout, PE and NE audits, post-link fixes, the version), the cross-checks against `ref/` | Linux | Open Watcom, MinGW for their checks, `ref/` for the cross-checks |
| [`simgpu/`](simgpu/README.md) | a software model of the G92 the core's integration tests run against | Linux | nothing |
| [`cardinfo/`](cardinfo/README.md) | the card-information package: the report code `nv50tool report` and the DOS program share, and `check`, the verdict on a card we do not have | Linux. The report code also builds for DOS | `nv50tool report`: the card on vfio-pci. `check`: nothing |
| [`linux/`](linux/README.md) | `nv50tool`, `gl-gpu` and the hardware test sequence over VFIO, nouveau reference dumps and traces, `gl-ref` on the host's Mesa, `glstrings.py` | Linux | the card on vfio-pci (or nouveau for the references). `gl-ref` and `glstrings.py` need no card |
| [`vm/`](vm/README.md) | host setup, card switching, the Windows 98 VM: start, drive, deploy, test loop, screen capture | Linux | the card, the VM, and optionally a capture device, a webcam, rcagent |
| [`capture/`](capture/README.md) | judging capture frames: glitch watching, image diff | Linux | optional: a capture device and capd |
| [`win98/`](win98/README.md) | the guest test programs, `nvlog`, `nvset`, probes and helpers | Windows 98 (the VM or a PC) | `make win98` |
| [`dos/`](dos/README.md) | DOS programs: the PCI bus, VGA and VBE modes, a DOS game's timing and flips, the card-information package (`NV50INFO`) | DOS, a DOS box | Open Watcom to build, a PC or the VM to run |
| [`remote/`](remote/README.md) | the shim for rcagent's client, `winupdate.sh` | Linux | the rcagent repository, a PC or VM running the agent |

**The next version.** `tools/setversion.py --bugfix`, `--minor` or
`--major` sets it in every file that has it
([docs/build.md](../docs/build.md) "Releases").

**Optional parts.** The tools that need hardware beyond the card are
optional for a new setup: the capture tools (`tools/vm/capd.py`,
`capview.sh`, `capshot.py`, `tools/capture/`) need a capture device on
the card's digital output, `camshot.sh` a webcam, `dosbox-rt.sh`'s
picture check a capture device (`DOSBOX_PICTURE=0` without), the remote
tools the rcagent repository and a guest or PC running it,
`winupdate.sh` a bare-metal PC. Everything else needs only the host,
the card and the VM (docs/environment.md section 1).

## Makefile targets that check or generate

| Target | What | Needs |
| --- | --- | --- |
| `test` | everything without hardware (docs/testing.md 1) | GCC, Python. It also uses Watcom and MinGW when they are installed |
| `hw-test` | the card tests (docs/testing.md 2.2) | the card on vfio-pci, the VM off |
| `watcom-check` | docs/toolchain.md's Watcom facts, part of `test` | Open Watcom |
| `mingw-check` | the DLL recipe and import audit, part of `test` | MinGW |
| `gen`, `gen-ctxprog`, `gen-gl`, `gen-bios` | regenerate the register headers, the context program, the GL entry table, the synthetic ROM's nvbios listing | `gen-bios`: `ref/envytools` built |
| `doc-check` | the documents' links and citations (`tools/gen/doccheck.py`). Part of `test` | |
| `gen-stale` | the committed headers and GL table equal a fresh generation, part of `test` | |
| `gen-traces` | rewrite the golden MMIO traces | |
| `gen-check`, `ctxprog-check`, `shader-hw-check`, `ddi-check`, `drv16-check` | cross-checks against `ref/` (docs/build.md "Cross-checks") | `ref/`, the envytools build |
| `gl-ref-check` | the GL scenes on the host's Mesa (docs/testing.md 2.7) | libEGL |
| `win98`, `deploy`, `baremetal`, `clean` | builds and packaging (docs/build.md) | Open Watcom, MinGW, and for `deploy` the VM's disks |

## Generators and checks outside tools/

| Files | What |
| --- | --- |
| `core/hw/gen/gen_regs.py`, `test_gen_regs.py`, `rnndb/` (snapshot) | the register and method headers from envytools rnndb |
| `shader/tests/nv50_hw_check.py` | `make shader-hw-check`'s envydis/envyas round trip |
| `hal32/ddi/tests/ddi_layout.py`, `layout.c` | `make ddi-check` |
| `shader/tests/gpu/` (`build/shader-gpu`) | the compiler's programs on the card |
| `gl/tests/` (`scenes*.c`, `fake.c`, `test_gl_*`) | the GL conformance scenes (card and guest) and gl/'s host tests |
| `core/tests/sim/` | the core over simgpu |
| `install/baremetal.sh` | `make baremetal`: the release kit (install/README.md) |

Scratch work and one-off scripts go into the gitignored `tmp/` at the
repository's root. A tool worth keeping moves into the folder it belongs
to here, with a line in that folder's README.
