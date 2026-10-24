/*
 * shim/subdev/fb.h - stands in for nouveau include/nvkm/subdev/fb.h in the
 * ctxprog harness. ctxnv50.c reads device->fb->ram->type once (the 0x407d08
 * default, only on chipsets >= 0xa0) and compares it with
 * NVKM_RAM_TYPE_GDDR5. The enum is copied from nouveau's fb.h (MIT) so the
 * names and order match.
 */
#ifndef CTXPROG_SHIM_FB_H
#define CTXPROG_SHIM_FB_H

enum nvkm_ram_type {
	NVKM_RAM_TYPE_UNKNOWN = 0,
	NVKM_RAM_TYPE_STOLEN,
	NVKM_RAM_TYPE_SGRAM,
	NVKM_RAM_TYPE_SDRAM,
	NVKM_RAM_TYPE_DDR1,
	NVKM_RAM_TYPE_DDR2,
	NVKM_RAM_TYPE_DDR3,
	NVKM_RAM_TYPE_GDDR2,
	NVKM_RAM_TYPE_GDDR3,
	NVKM_RAM_TYPE_GDDR4,
	NVKM_RAM_TYPE_GDDR5,
	NVKM_RAM_TYPE_GDDR5X,
	NVKM_RAM_TYPE_GDDR6,
	NVKM_RAM_TYPE_HBM2,
};

struct nvkm_ram {
	enum nvkm_ram_type type;
};

struct nvkm_fb {
	struct nvkm_ram *ram;
};

#endif
