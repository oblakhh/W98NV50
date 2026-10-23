# Win9x DDI notes

Notes on how the Windows 9x DirectDraw / Direct3D driver interface behaves
where the DDK documentation is thin or wrong. One file per topic, each
entry with the runtime version it was observed on and how.

Suggested files as they become necessary:

- `ddraw-surface-lifecycle.md` — order of CreateSurface / SetColorKey / Lock on the primary, what the runtime allocates itself
- `dp2-token-order.md` — observed DP2 streams from real games (link the recordings in `tests/`)
- `getdriverinfo2.md` — which GUIDs the DX9.0c runtime queries on 9x, in what order, and what happens when one is refused
- `caps-probing.md` — which caps bits specific games read and how they react

The DDK documentation itself is not in the repository.
