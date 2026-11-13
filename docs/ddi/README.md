# docs/ddi: the Windows 9x DDI and runtime

How the Windows 98 SE DirectDraw/Direct3D runtime (DirectX 9.0c), GDI and
Windows itself behave toward a display driver, as observed, where the DDK
documentation is thin or wrong; and the DDI headers the HAL is built on.
Entries carry the date and evidence of the observation. Applications are
in [../compat.md](../compat.md); the DDK documentation itself is not in the
repository.

| File | What it holds |
| --- | --- |
| [runtime.md](runtime.md) | What the 9x runtime really does, by topic: hand-off and HAL placement, GetDriverInfo/GetDriverInfo2, caps per runtime, contexts, DrawPrimitives2 for DX7 and DX8, legacy DX5/DX6, surfaces and handles, process lifetime, GDI and the DIB engine, Display Properties and the registry, VMM services, input, guest timing |
| [handoff.md](handoff.md) | The DCICOMMAND hand-off step by step as observed on 98 SE + DX9.0c (order, pointer kinds, versions), mode changes, driver-allocated surfaces, palettes, flip chains |
| [d3d-handshake.md](d3d-handshake.md) | The Direct3D DX7 path as observed: GetDriverInfo order and answers, contexts, CreateSurfaceEx, DrawPrimitives2 traffic; the DX8 format list's multisample bits |
| [dp2-responses.md](dp2-responses.md) | How DX9 query results return through DrawPrimitives2 (from documentation; not observed) |
| [headers.md](headers.md) | The `hal32/ddi/` headers: coverage, verification against the references, pitfalls in other headers |
| [open-questions.md](open-questions.md) | Runtime behaviour still to settle on the VM, with stable numbers that code and docs cite |
