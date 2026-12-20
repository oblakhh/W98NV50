/* SPDX-License-Identifier: MIT */
/*
 * board.h - the graphics cards by PCI device ID: the name users see and
 * whether W98NV50 is confirmed on the card (board.c has the table).
 *
 * Portable (CLAUDE.md rule 2), no C library, no hardware access: the core
 * logs the name when it opens the card (bar.c), and the GeForce tab
 * (tab32), GL_RENDERER (gl/caps.c), nv50tool, nvinfo and the
 * card-information report compile this file in as well.
 */
#ifndef NV50CORE_BOARD_H
#define NV50CORE_BOARD_H

#include "nv50core/types.h"

struct nv50_board {
    u32 device;             /* PCI device ID (vendor 10de) */
    const char *name;       /* the model as nouveau's nvkm/engine/device/pci.c names it, pci.ids's
                             * where nouveau has none (0414, 0418) */
    u32 confirmed;          /* 1: drv16/nv50.inf installs on it; 0: the kit's TRY\NV50TRY.INF offers it */
};

/* The board of PCI configuration dword 0 (vendor in bits 15:0, device in
 * 31:16: nv50_info.pci_id), NULL when the table does not have it. 0 is the
 * GeForce GTS 250: a VxD from before nv50_info.pci_id (api.h, api 9) ran
 * on that card alone. */
const struct nv50_board *nv50_board_find(u32 pci_id);

/* The board's name from the table, or, for an ID the table does not have,
 * one made in buf from the chip and the ID: "NVIDIA G92 card 10DE:0620"
 * (chipset 0x92), "NVIDIA NV94 card 10DE:0622" (another chipset),
 * "NVIDIA card 10DE:0622" (chipset 0, unknown). buf takes 32 bytes; a
 * shorter one gets the name cut. */
const char *nv50_board_name(u32 pci_id, u32 chipset, char *buf, u32 size);

#endif /* NV50CORE_BOARD_H */
