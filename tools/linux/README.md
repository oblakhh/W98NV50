# tools/linux: the card from Linux

Here you find the programs that drive the GTS 250 from the Linux host over VFIO
(`nv50tool`, `gl-gpu`), the hardware test sequence, the scripts that take
nouveau's reference dumps and traces, and two host-only readers (`gl-ref`
on the host's Mesa, `glstrings.py` on a game's files). The card tools
need the card bound to vfio-pci and the VM off (docs/testing.md 2.1).
Commands, preconditions and expected output are in
[docs/testing.md](../../docs/testing.md) section 2, and how they fit into
the work in [docs/tools.md](../../docs/tools.md).

| File | What | Needs |
| --- | --- | --- |
| `nv50tool.c` | `build/nv50tool`: the bring-up and card-test tool. Its header comment lists every command (docs/testing.md 2.3) | the card |
| `report_vfio.c`, `report_vfio.h` | `nv50tool report`: the VFIO backend of the card-information report (`tools/cardinfo/README.md` "The backend interface"). The card opened for reading only through `os_device_open_report`, the other functions' config space and the BAR sizes from sysfs | the card |
| `bringup.c`, `bringup.h` | the bring-up checks (init, channels, fill, copy, sysmem), shared by `nv50tool`, `shader-gpu`, `gl-gpu` and the simgpu integration tests: one implementation for the card and the model | |
| `stress.c` | `nv50tool stress` (docs/testing.md 2.4). Also run round-limited by `make test` over simgpu | the card |
| `hw-test.sh` | the `make hw-test` sequence (docs/testing.md 2.2) | the card |
| `gl-gpu/gl_gpu.c` | `build/gl-gpu`: the OpenGL driver `gl/` linked with the in-process core, its `gl_os` over `nv50_bo_alloc`, `bringup.c`'s channel and `nv50_fence_wait`. Runs the scenes of `gl/tests/scenes*.c` on the card in every configuration, the GL opened with `GL_OPT_EXT_TEST` and the extension entries bound from `gl_drv_get_proc` (docs/testing.md 2.6). The timing modes `gmtime`, `texspeed` and `readspeed`. It runs itself once more at its start with glibc's `rep movsb` and `rep stosb` thresholds out of reach (`GLIBC_TUNABLES`): on vfio-pci's uncached BAR1 they move a byte at a time (docs/hw/basics.md "BAR1 write-combining"). A subdirectory, since nv50tool links `tools/linux/*.c` | the card |
| `gl-gpu/g3d3d.c`, `g3d3d.h` | `build/gl-gpu g3d3d [fmt=F] [path=P] [size=N] [deep] [srclayer]`, also the first part of a run without arguments. The rest is below the table | the card |
| `gl-gpu/gdxt.c`, `gdxt.h` | `build/gl-gpu gdxt [fmt=F] [path=P] [size=N] [tables] [dump=DIR]`, also the second part of a run without arguments (after `g3d3d`): the S3TC storage probe. No GL: `pushbuf/`'s block chains (the four DXT storages, `G3D_TF_DXT1_RGB` among them) on the shader runner's 3D driver. Chains from 1 x 1 to 256 x 256 and non-square ones written through the 2D engine (RAW32 rows of blocks), M2MF or the CPU, judged byte for byte against the fake's layout and texel for texel against `gl/dxtc.c`'s decode. Then a 1024 x 1024 decode table a storage (every endpoint pair, index, DXT3 nibble and DXT5 alpha pair, `dump=` writes them) | the card |
| `gl-gpu/gdepth.c`, `gdepth.h` | `build/gl-gpu gdepth [part=P]`, also the third part of a run without arguments (after `gdxt`): the depth texture and compare probe. No GL: `G3D_TF_Z32F` levels written by M2MF, the TSC's compare and IR lookups with `IR_INSTF_TEX_SHADOW` on the shader runner's 3D driver, each case one pixel judged against the interpreter on the same IR. Parts: `coords`, `nearest` (the storages, the ZF32 TIC on colour kinds traps on purpose, the traps counted), `swizzle`, `funcs`, `linear`, `border`, `clamp`, `off`, `1d`, `level`, `copy` (the 2D engine's copy of a depth buffer into a depth level) | the card |
| `gl-gpu/ggenmip.c`, `ggenmip.h` | `build/gl-gpu ggenmip [fmt=F] [mode=M] [time]`, also the fourth part of a run without arguments (after `gdepth`): the 2D engine's bilinear 2:1 reduction that `gl/` generates mipmaps with. No GL: chains in `gl/`'s layout (RGBA8, RGBX8, R8, R32_FLOAT, BGRA8), level 0 written by the CPU, each level blitted from the one before, every texel judged against the box mean and the card's rounding rule. RG8's refusal printed. `time`: RGBA8 chains' GPU time | the card |
| `gl-ref/gl_ref.c` | `build/gl-ref`: the same scenes on the host's Mesa (llvmpipe, offscreen through EGL's surfaceless platform, libEGL opened at run time, `LIBGL_ALWAYS_SOFTWARE`): a check of the scenes' models against an independent GL. Checks about gl/'s own limits and the card print "known" (docs/testing.md 2.7). `make gl-ref-check`, not in `make test` (it follows the host's Mesa) | libEGL |
| `glstrings.py` | what OpenGL a Windows program asks for, from its PE files on the host: OpenGL imports, `gl*`/`wgl*`/`glu*` names and extension names found as ASCII or UTF-16LE strings (with the filter that drops non-GL tokens, listed as "not counted"), OpenGL modules named, pixel-format and driver hints, requirement messages, vendor strings, other 3D APIs. Per file or aggregated per game directory (`--aggregate`), zip, .pk3 and self-extractor members in memory (`--archives`), Markdown or JSON. Strictly read-only, standard library only. Tested by `tests/test_glstrings.py` in `make test` | |
| `nouveau-dump.sh OUT` | an MMIO dump under nouveau through `nvapeek`, converted to `nv50tool dump`'s format (docs/environment.md 4.6) | the card on nouveau, root (`nvapeek`) |
| `mmiotrace-nouveau.sh OUT` | mmiotrace of nouveau binding the card and running kmscube, read from the non-consuming `trace` file (docs/environment.md 4.6). Binds through `w98nv50-gpu-bind nouveau`. Refuses without `SUDO_USER` | root, `CONFIG_MMIOTRACE` |

**The rows in detail** (the rows above that say so):

- **`gl-gpu/g3d3d.c`, `g3d3d.h`**: The 3D texture storage probe. No GL:
  `pushbuf/`'s 3D chains (`g3d_tex_level3d`, the THREE_D TIC,
  `pb_nv50_2d_surface_tiled3d`) on the shader runner's 3D driver
  (`shader/tests/gpu/gpu3d.c`). Each chain (23 sizes from 1 x 1 x 1 to 512
  x 512 x 2, with `deep` 256 x 256 x 256, RGBA8, B5G6R5, BGRA4, L8) is
  written through the 2D engine (the slice by `DST_LAYER`, or by its
  offset), M2MF or the CPU, then judged: the buffer byte for byte against
  the fake's layout (`gl/tests/fake.c`), every texel of every level
  sampled, the mean between two slices, the wrap modes on r, the
  hardware's own level of detail, a box rewritten, the slices read back

The reference trace and dumps these scripts made are in `ref/dumps/`.
The scripts are needed again for any new nouveau reference sequence
(rule 5).
