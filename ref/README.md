# ref/

Shallow clones of the reference sources. Everything here except `dumps/` is
gitignored; `tools/gen/fetch-refs.sh` recreates it.

    linux/      drivers/gpu/drm/nouveau — nvkm/engine/{fifo,gr,disp}, nvkm/subdev/{mmu,bar,fb,instmem}
    mesa/       src/gallium/drivers/nouveau/{nv50,codegen}
    wine/       include/ddrawi.h, d3dhal.h; dlls/ddraw/tests, dlls/d3d8/tests, dlls/d3d9/tests
    reactos/    sdk/include/ddk/d3dhal.h and friends
    envytools/  rnndb/, nva/, nvbios/, envydis/
    vmdisp9x/   16-bit driver and VxD template (Open Watcom build)
    vmhal9x/    DirectDraw HAL structure
    softgpu/    packaging reference
    rbil/       Ralf Brown's Interrupt List r61 (INTERRUP.F: VMM VxD services, vxd/SOURCES.md)

`dumps/` is committed: MMIO dumps taken under nouveau on this card, and the
VBIOS image. Name them `<date>-<state>.txt`, e.g. `2026-10-25-after-modeset.txt`.
