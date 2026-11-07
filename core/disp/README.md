# core/disp — native modesetting track

Port of nouveau's `nvkm/engine/disp/nv50.c` (EVO core and sync channels,
head configuration, DAC/SOR programming via the VBIOS init tables).
Developed and tested on Linux through VFIO with `nv50tool disp-*` commands,
folded into the VxD when it can set the modes VBE sets today. Sets
`NV50_COREF_NATIVE_DISP` when active. Plan: `docs/modeset-plan.md`.

- `i2c.c` (M0): the bit-banged PNVIO I2C ports (`subdev/i2c/busnv50.c`,
  `bit.c`), used by the VBIOS interpreter (`core/bios`) and, from M2, for
  EDID reads.

The VBIOS side (tables, init-script interpreter, POST) is `core/bios/`.
