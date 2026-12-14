# DirectX SDK samples

Here you find which DirectX SDK samples run against the driver, where
their binaries come from, how they are run and judged, and the result
of each. The samples cover DirectDraw (DX7.0a SDK), DX7 Direct3D
(DX7.0a SDK) and DX8 Direct3D (DX8.1 SDK). What individual samples
taught about the runtime and the driver is in
[docs/software.md](../../docs/software.md), and the test programs that
check the driver pixel by pixel are in
[docs/testing.md](../../docs/testing.md).

## Getting and running the samples

| SDK | Source | Samples |
| --- | --- | --- |
| DirectX 7.0a SDK | archive.org item `dx7adxf`, `dx7adxf.exe` (MD5 e55086ddcef274fbfe47fc3199ae4386) | DirectDraw: `DXF/samples/multimedia/ddraw/bin`. Direct3D: `DXF/samples/multimedia/d3dim/bin`. The five tutorials built from `src/tutorials` with MinGW |
| DirectX 8.1 SDK | archive.org, `dx81sdk_full.exe` (MD5 28533018267fa278bb1c603a67d86d2f) | `DXSDK/samples/Multimedia/Direct3D/bin`, with the media found through the `DX81SDK Samples Path` registry value |

The binaries reach the guest on a CD image. Full screen is a sample's
Alt-Enter switch (640x480x16 for the DX7 samples). Windowed is the
desktop (1024x768x32) or, for the DX8.1 samples, their default
400x300x32 device. A sample passes when it runs on the hardware device
(the T&L HAL for DX7, the HAL for DX8) and its picture is right.

**How they are judged**: by eye (photos of the card's monitor for the
runs before the capture device, then the capture device), by frames read
out of VRAM through BAR1 (`tools/vm/fbdump.py`), and, where a picture
needed proof, by both flip buffers read out of the guest. Golden images
taken with NVIDIA's driver under Windows XP were planned
(`tests/golden/<sample>/<res>.png`, compared by
`tools/capture/compare.py`) and have not been taken. The DX7 reference
rasterizer is not installed (the SDK ships only its symbols).
Pixel-exact checks are the job of the test programs (`ddtest`,
`d3dtest`, `d3d8test`).

## DX7.0a SDK: DirectDraw samples

The GTS 250 in the reference VM, nv50.drv + nv50core.vxd + nv50hal.dll,
judged by photos of the card's monitor (2026-11-02, details in
[docs/history/hardware-2026-12-13.md](../../docs/history/hardware-2026-12-13.md), 2026-11-02):

| Sample | Mode | Result |
| --- | --- | --- |
| DDEx1 | 640x480x8, 1 back buffer | flips, colour fill, GDI text through GetDC: right |
| DDEx2 | 640x480x8 | bitmap in the back buffer, palette: right |
| DDEx3 | 640x480x8 | BltFast from offscreen surfaces: right |
| DDEx4 | 640x480x8 | source colour-keyed sprites: right |
| DDEx5 | 640x480x8 | sprites plus palette animation: right |
| Donuts (DX7's SpaceDonuts) | 640x480x32 | splash and game play, 59.8 flips a second by the host's clock |
| Stretch | desktop 1024x768x32, windowed | 1x1, 3x3, 3x1 stretches through a clipper: right |
| Wormhole | 640x480x8 | palette animation: right |
| FSWindow | 640x480x16 | flip chain with a GDI dialog over it: right |
| DDOverlay | | "no overlays" (none advertised). Mosquito, the other overlay sample, not run |
| ModeTest | | lists 640x480..1600x1200 at 8/16/32 (the VBE path) |

## DX7.0a SDK: Direct3D samples and tutorials

All 27 samples and the five tutorials (the DX7 SDK has five, not six),
the reference VM, nv50hal.dll, on the T&L HAL device unless noted. They
are judged by photos of the card's monitor, and EnvCube also by both
flip buffers read out of the guest (2026-11-03, details in
[docs/history/hardware-2026-12-13.md](../../docs/history/hardware-2026-12-13.md), 2026-11-03):

| Sample | Mode | Result |
| --- | --- | --- |
| Bend | full screen | right |
| Billboard | full screen | right |
| Boids | full screen, and two windowed at once | right (two processes at once) |
| BumpEarth | windowed, Alt-Enter to 640x480x16 and back | right. A device rebuild takes L6V5U5 since it is offered (2026-12-03). With V8U8 alone it was the sample's own "Generic application error" ([docs/software.md](../../docs/software.md)) |
| BumpWaves | full screen | right (managed V8U8 bump map) |
| ClipMirror | full screen | right (user clip planes) |
| Compress | full screen | right (DXT1) |
| Dolphin | full screen | right |
| EnvCube | windowed, full screen | right (render to cube faces) |
| Filter | full screen | right |
| Fireworks | full screen | right |
| Flare | full screen | right |
| Lightmap | full screen | right |
| Lights | full screen | right |
| MFCFog | windowed (MFC) | right |
| MFCTex | windowed (MFC) | "Device validated OK", draws. Each of the 15 preset texture-stage effects validates and draws what its stages say (2026-12-03) |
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
| Tutorial Enumerate | windowed | lists RGB Emulation, Direct3D HAL, Direct3D T&L HAL. On the HAL device right (lit cones). The T&L HAL choice exits at once: the tutorial puts the Z buffer in video memory only for IID_IDirect3DHALDevice (winmain.cpp:424), and a hardware device does not take a system-memory Z buffer |

## DX8.1 SDK: Direct3D samples

The reference VM with the DX9.0c runtime, nv50hal.dll, the samples'
default windowed 400x300x32 device, judged by screen dumps through BAR1
(`tools/vm/fbdump.py`, captures not in the repository). Run with a
fixed-function driver, then with vertex and pixel shaders offered (both
2026-11-07). "sw vp" / "mixed vp": the sample
chose software or mixed vertex processing itself.

| Sample | Result |
| --- | --- |
| BillBoard, BumpEarth, BumpLens, ClipMirror, DotProduct3, Emboss, FishEye, Lighting, MFCFog, MFCTex, Pick, ProgressiveMesh, StencilDepth (D24S8), StencilMirror, Text3D | right (BumpEarth also after Alt-Enter to 640x480x16 and back, MFCTex's 15 preset effects each validated and judged, 2026-12-03) |
| BumpUnderWater, OptimizedMesh, ShadowVolume, Water | right (they need state blocks: CD3DFont's alpha test and blending stay set without them) |
| CubeMap | right (FVF 0x112 over 24-byte vertices: short strides are legal) |
| BumpWaves | right (needs `D3DPTEXTURECAPS_PROJECTED`) |
| EnhancedMesh | draws the mesh. N-patches are not advertised, so it does no tessellation |
| Cull | right since 2026-12-03: both views, the left (debug) one with the frustum's planes. Before, a Clear in one view after draws in the other cleared nothing (ours, [docs/software.md](../../docs/software.md)) |
| PointSprites | right on "HAL (hw vp)": 422 fps, the sparks as textured point sprites with their reflection (2026-11-15) |
| SphereMap, VertexBlend, SkinnedMesh (mixed vp) | right through the runtime's vertex processing |
| BumpSelfShadow, MFCPixelShader | on the HAL with pixel shaders: BumpSelfShadow's Earth bump-mapped (2026-11-07). MFCPixelShader's shaders 0-5 each compile and draw what their instructions say (2026-12-03) |
| VolumeFog | on the HAL (A8R8G8B8 render targets): a white fog volume among green pillars, not judged against a reference (the guest has only the reduced reference device, which renders nothing) |
| VertexShader, DolphinVS | hardware vertex processing, right |
| VolumeTexture | volume textures not advertised: reference rasterizer |
| RTPatch | patches not advertised: reference rasterizer |

The table names all 34 samples. The SDK's `Direct3D/bin` directory holds
36 files: these 34, `DxTex.exe` (the texture tool) and `Moire.scr` (a
screen saver). The gate log's "36" is that directory's count (listing of
the unpacked `dx81sdk_full.exe`, 2026-11-20). Both run once in the
reference VM with card B (2026-12-03):

| Program | Result |
| --- | --- |
| DxTex.exe | creates only a reference device, not the HAL: at start it says the computer has a reduced-functionality reference device and textures will not be visible. It opens `banana.bmp` (256x256 R8G8B8) with a black preview. The driver is not involved |
| Moire.scr | `Moire.scr /s`: full screen 1024x768x32 on "HAL (hw vp)", its moiré layers and colour cycling right, 35-40 fps by its own counter. A key ends it and the desktop is back |

## DX9 SDK samples

Not run ([docs/software.md](../../docs/software.md) "DirectX 9 SDK samples").
