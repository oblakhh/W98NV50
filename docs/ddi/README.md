# Win9x DDI notes

Notes on how the Windows 9x DirectDraw / Direct3D driver interface behaves
where the DDK documentation is thin or wrong. One file per topic, each
entry with the runtime version it was observed on and how.

Current files:

- `headers.md` — the `hal32/ddi/` DDI headers: coverage, verification, known gaps
- `handoff.md` — the DCICOMMAND hand-off as observed on 98 SE + DX9.0c (order, pointer kinds, versions)
- `open-questions.md` — runtime behaviour the headers cannot tell us, to settle on the VM
- `dp2-responses.md` — how DX9 query results return through DrawPrimitives2 (from documentation)
- `d3d-handshake.md` — the Direct3D DX7 path as observed: GetDriverInfo order, contexts, CreateSurfaceEx, DrawPrimitives2 traffic

Suggested files as they become necessary:

- `ddraw-surface-lifecycle.md` — order of CreateSurface / SetColorKey / Lock on the primary, what the runtime allocates itself
- `dp2-token-order.md` — observed DP2 streams from real games (link the recordings in `tests/`)
- `getdriverinfo2.md` — which GUIDs the DX9.0c runtime queries on 9x, in what order, and what happens when one is refused
- `caps-probing.md` — which caps bits specific games read and how they react

The DDK documentation itself is not in the repository.
