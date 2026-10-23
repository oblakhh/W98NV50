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
