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

Phase 5 D5, DX7.0a SDK Direct3D samples (`DXF/samples/multimedia/d3dim/bin`)
and the five DX7 tutorials (built from `src/tutorials` with MinGW), GTS 250
in the Win98 SE VM, nv50hal.dll, on the T&L HAL device unless noted.
Full screen is the samples' Alt-Enter switch, 640x480x16; windowed is the
1024x768x32 desktop. Judged by webcam photos of the card's monitor, and for
EnvCube by both flip buffers read out of the guest (`tools/vm/fbdump.py`).
Details: docs/hw/STATUS.md 2026-11-03. The DX7 SDK has five tutorials, not
six as the table above says.

| Sample | Mode | Result |
| --- | --- | --- |
| Bend | full screen | right |
| Billboard | full screen | right |
| Boids | full screen; two windowed at once | right (two processes at once since the msvcrt fix) |
| BumpEarth | windowed | right. Alt-Enter or maximising: the sample's own "Generic application error" on any device rebuild (STATUS.md) |
| BumpWaves | full screen | right (managed V8U8 bump map) |
| ClipMirror | full screen | right (user clip planes) |
| Compress | full screen | right (DXT1) |
| Dolphin | full screen | right |
| EnvCube | windowed, full screen | right (render to cube faces; full screen since the flip-chain handle fix) |
| Filter | full screen | right |
| Fireworks | full screen | right |
| Flare | full screen | right |
| Lightmap | full screen | right |
| Lights | full screen | right |
| MFCFog | windowed (MFC) | right |
| MFCTex | windowed (MFC) | "Device validated OK", draws; the preset combo was not driven |
| Mipmap | full screen | right |
| MTexture | full screen | right |
| ShadowVol | full screen | right (stencil) |
| ShadowVol2 | full screen | right |
| SphereMap | full screen | right |
| StencilDepth | full screen | right |
| StencilMirror | full screen | right |
| VBuffer | full screen | right |
| VideoTex | full screen | right |
| WBuffer | full screen | right |
| XFile | full screen | right (tiger.x) |
| Tutorial Triangle | windowed | right |
| Tutorial DrawPrims | windowed | right |
| Tutorial ZBuffer | windowed | right |
| Tutorial Texture | windowed | right |
| Tutorial Enumerate | windowed | lists RGB Emulation, Direct3D HAL, Direct3D T&L HAL; on the HAL device right (lit cones). The T&L HAL choice exits at once: the tutorial puts the Z buffer in video memory only for IID_IDirect3DHALDevice (winmain.cpp:424), and a hardware device does not take a system-memory Z buffer |

D7 (2026-11-07), DX8.1 SDK binaries (`DXSDK/samples/Multimedia/Direct3D/bin`
from archive.org's `dx81sdk_full.exe`, MD5 28533018267fa278bb1c603a67d86d2f;
media through the `DX81SDK Samples Path` registry value), GTS 250 in the
Win98 SE VM with the DX9.0c runtime, nv50hal.dll at ab6d00b, the samples'
default windowed 400x300x32 device. Judged by screen dumps through BAR1
(`tools/vm/fbdump.py`, captures of 2026-11-07, not in the repository;, "before" =
first run, "after" = with the fixes). "sw vp" / "mixed vp": the sample
chose software or mixed vertex processing itself (no vertex shaders or
vertex blending advertised).

| Sample | Result |
| --- | --- |
| BillBoard, BumpEarth, BumpLens, ClipMirror, DotProduct3, Emboss, FishEye, Lighting, MFCFog, MFCTex, Pick, ProgressiveMesh, StencilDepth (D24S8), StencilMirror, Text3D | right |
| BumpUnderWater, OptimizedMesh, ShadowVolume, Water | right since the state blocks (first run: black, or the mesh missing: CD3DFont's alpha test and blending stayed set) |
| CubeMap | right since short strides are accepted (the teapot was refused: FVF 0x112 over 24-byte vertices) |
| BumpWaves | right since `D3DPTEXTURECAPS_PROJECTED` (the water was undivided stripes) |
| EnhancedMesh | draws the mesh; N-patches are not advertised, so no tessellation |
| Cull | draws; its second (debug) view not judged |
| PointSprites, SphereMap, VertexBlend, SkinnedMesh (mixed vp) | right through the runtime's vertex processing |
| BumpSelfShadow, MFCPixelShader | on the HAL since phase 6 (2026-11-07): BumpSelfShadow's Earth bump-mapped, MFCPixelShader's shader 0 (the other five not yet switched to) |
| VolumeFog | on the HAL since A8R8G8B8 render targets (phase 6, 2026-11-07): fog volume among green pillars, not yet judged against a reference |
| VertexShader, DolphinVS | hardware vertex processing since phase 6 (2026-11-07), right |
| VolumeTexture | volume textures not advertised: reference rasterizer |
| RTPatch | patches not advertised: reference rasterizer |
