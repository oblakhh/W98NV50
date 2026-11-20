# docs/ddi: the Windows 9x DDI and runtime

How the Windows 98 SE DirectDraw/Direct3D runtime (DirectX 9.0c), GDI,
OPENGL32.DLL and Windows itself behave toward a display driver, as
observed where the DDK documentation is thin or wrong, and the DDI
headers the HAL is built on. It is written for whoever works on
`hal32/`, `drv16/`, `vxd/` or `gl32/` and needs to know what the system
really sends and expects. Each fact carries its evidence: the method and
the date it was seen. What individual applications do is in
[../compat.md](../compat.md); the hardware is in [../hw/](../hw/); the
DDK documentation itself is not in the repository.

| File | What it holds |
| --- | --- |
| [runtime.md](runtime.md) | What the 9x runtime does, by topic: the DCICOMMAND hand-off step by step and HAL placement, mode changes, driver-allocated surfaces, palettes, flip chains, GetDriverInfo (order and the HAL's answers) and GetDriverInfo2, caps per runtime, contexts, DrawPrimitives2 for DX7 and DX8, legacy DX5/DX6, surfaces and handles, process lifetime and faults, GDI and the DIB engine, Display Properties and the registry, VMM and the DOS box, input, time in the guest, OPENGL32.DLL and the ICD |
| [headers.md](headers.md) | The `hal32/ddi/` headers: coverage, verification against the references, pitfalls in other headers |
| [questions-settled.md](questions-settled.md) | The numbered runtime questions that code and docs cite ("questions-settled.md N"), each settled, open or not pursued |

The archive (`docs/history/`, `docs/hw/history.md`) cites two former
files of this folder, "handoff" and "d3d-handshake": their content is in
runtime.md, sections 2 (hand-off, placement, mode changes, surfaces,
palettes, flip chains), 3 (GetDriverInfo, the multisample bits), 5, 6
and 9 (the DX7 path).

Questions still open are tracked in [../open-points.md](../open-points.md),
section "Windows runtime", under their numbers.

## Conventions

- "The HAL" is `hal32/` (nv50hal.dll), "the DRV" `drv16/` (nv50.drv),
  "the VxD" `vxd/` (nv50core.vxd), "the ICD" `gl32/` (nv50gl.dll).
- "The VM" is the reference VM and "the test PC" the bare-metal PC of
  [../reference-setup.md](../reference-setup.md); a fact without a
  setup named was taken in the VM.
- Logs and captures kept outside the repository are marked "(not in the
  repository)".
