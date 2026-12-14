# tests: applications and where the test suites live

Here you find the lists of the applications the driver is tested with
(the games and benchmarks, and the DirectX SDK samples) and a map of
where the code-level test suites live and how you run them. Those
suites sit next to the code they test and run from the top-level
`make`. The full procedures, preconditions and expected results are in
[docs/testing.md](../docs/testing.md).

| File | What it holds |
| --- | --- |
| [games.md](games.md) | How to set up, start, steer and quit each game and benchmark in a test run, in the VM and on the test PC |
| [sdk/README.md](sdk/README.md) | The DirectX SDK samples (DX7.0a DirectDraw and Direct3D, DX8.1 Direct3D): where to get them, how they are run and judged, the result of each |

The list of tested titles with their results is
[GAMES.md](../GAMES.md), what each application does and needs is in
[docs/software.md](../docs/software.md). Open items about applications are
in [docs/open-points.md](../docs/open-points.md).

## The test levels

The levels go from cheapest to most expensive. A check prints one line,
a failure says FAIL, and a run passes with 0 failures.

| Level | Where the tests live | How to run | Needs |
| --- | --- | --- | --- |
| Unit and integration tests, generator and toolchain checks | `core/tests/`, `shader/tests/`, `pushbuf/tests/`, `hal32/tests/`, `gl/tests/`, `tools/simgpu/tests/`, `core/tests/sim/`, `hal32/ddi/tests/`, the checks under `tools/gen/` | `make test` | GCC, Python 3. Open Watcom and MinGW for their checks (skipped with a message otherwise) |
| Cross-checks against reference sources | `tools/gen/` | `make gen-check`, `make shader-hw-check`, `make ddi-check`, `make drv16-check`, and `make gl-ref-check` | `ref/` (`tools/gen/fetch-refs.sh`). `gl-ref-check` needs libEGL instead |
| Card tests on Linux | `tools/linux/` (`nv50tool`), `shader/tests/gpu/` (`shader-gpu`), `tools/linux/gl-gpu/` (`gl-gpu`) | `make hw-test` | the card bound to vfio-pci, nothing else using it |
| Guest test programs | `tools/win98/` (`ddtest`, `d3dtest`, `d3d8test`, `gammatest`, `haltest`, `sehtest`, `gdibench`, `gltest`, ...) | `make win98`, then in the guest. `tools/vm/gates.sh` runs the six gate runs (ddtest, d3dtest, d3dtest legacy, d3d8test, d3d8test fsaa, gammatest) in the reference VM | Windows 98 SE with the driver installed, in a VM with the card passed through or on a PC |
| Applications | this folder: [games.md](games.md), [sdk/README.md](sdk/README.md) | by hand or through the remote agent, benchmarks on a quiet host | the guest, the games and SDK binaries, a person's eyes for the gates |

The guest programs' arguments and latest results are in
[docs/testing.md](../docs/testing.md) section 3. How to set up the VM
and the bare-metal PC is in
[docs/environment.md](../docs/environment.md).
