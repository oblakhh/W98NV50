# SDK sample matrix

Which DirectX SDK samples gate which phase, and how each is judged
(golden image from Windows XP on the same card, `tools/capture/compare.py`
threshold, or "completes without error" for non-visual ones).

| Phase | Sample | Judged by |
| --- | --- | --- |
| 3 | DX7 SDK ddraw: DDEx1–DDEx5, Donuts, SpaceDonuts, Stretch, Overlay (deferred) | completes, visual check |
| 5 | DX7 SDK d3d: Tutorials 1–6, BumpEarth, Lightmap, EnvCube, Billboard, Fog, MFCFog | golden images |
| 6 | DX8.1 SDK: VertexShader, PixelShader, Dolphin, SkinnedMesh, SphereMap, VolumeTexture, PointSprites, ShadowVolume | golden images |
| 7 | DX9 SDK (Oct 2004 or earlier, 98-compatible): HLSLWithoutEffects, Instancing, HDRLighting (fp16), ShadowMap, PixelMotionBlur, MultiRenderTargets (CubeMapGS is DX10, skip) | golden images |

Golden images live in `tests/golden/<sample>/<res>.png`, captured from XP
with the official NVIDIA driver at identical settings.

## Results

Phase 3, DX7.0a SDK binaries (`DXF/samples/multimedia/ddraw/bin`), GTS 250 in
the Win98 SE VM, nv50.drv + nv50core.vxd (API 3) + nv50hal.dll, judged by
webcam photos of the card's monitor (details: docs/hw/STATUS.md 2026-11-02):

| Sample | Mode | Result |
| --- | --- | --- |
| DDEx1 | 640x480x8, 1 back buffer | flips, colour fill, GDI text through GetDC: right |
| DDEx2 | 640x480x8 | bitmap in the back buffer, palette: right |
| DDEx3 | 640x480x8 | BltFast from offscreen surfaces: right |
| DDEx4 | 640x480x8 | source colour-keyed sprites: right |
| DDEx5 | 640x480x8 | sprites plus palette animation: right |
| Donuts (DX7's SpaceDonuts) | 640x480x32 | splash and game play; 59.8 flips a second by the host's clock |
| Stretch | desktop 1024x768x32, windowed | 1x1, 3x3, 3x1 stretches through a clipper: right |
| Wormhole | 640x480x8 | palette animation: right |
| FSWindow | 640x480x16 | flip chain with a GDI dialog over it: right |
| DDOverlay | | "no overlays" (none advertised; deferred). Mosquito, the other overlay sample, not run |
| ModeTest | | lists 640x480..1600x1200 at 8/16/32 |
