# core/disp — native modesetting track

Port of nouveau's `nvkm/engine/disp/nv50.c` (EVO core and sync channels,
head configuration, DAC/SOR programming via the VBIOS init tables).
Starts after the phase 1 gate, developed and tested on Linux through VFIO
with `nv50tool disp-*` commands, folded into the VxD when it can set the
modes VBE sets today. Sets `NV50_COREF_NATIVE_DISP` when active.
