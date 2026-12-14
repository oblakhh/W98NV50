/* SPDX-License-Identifier: MIT */
/*
 * board.c - the graphics cards by PCI device ID (board.h).
 *
 * The table holds every G92 board docs/plans/tesla.md 1.2 takes in
 * scope: desktop GeForce cards with one GPU. A confirmed card is one the
 * driver has run on as CONTRIBUTING.md "Add a graphics card" asks, and
 * the main INF, drv16/nv50.inf, installs on exactly those (the root
 * README.md's table of supported cards lists them). The others are
 * offered by the kit's second INF, TRY\NV50TRY.INF, which
 * tools/gen/tryinf.py makes from drv16/nv50.inf and this table when the
 * kit is built (INSTALL.md section 10 lists them for users).
 * tools/gen/check_version.py keeps the table, both INFs and the
 * documents in step. A card that gets confirmed moves: its last field
 * here becomes 1 and its two lines go into drv16/nv50.inf.
 *
 * One entry a line, in this form: tryinf.py and check_version.py read
 * the table from this file.
 */
#include "board.h"

static const struct nv50_board boards[] = {
    /* device   name                           confirmed */
    { 0x0615u, "GeForce GTS 250",               1 },
    { 0x0611u, "GeForce 8800 GT",               1 },
    { 0x0600u, "GeForce 8800 GTS 512",          0 },
    { 0x0601u, "GeForce 9800 GT",               0 },
    { 0x0602u, "GeForce 8800 GT",               0 },
    { 0x0603u, "GeForce GT 230",                0 },
    { 0x0605u, "GeForce 9800 GT",               0 },
    { 0x0606u, "GeForce 8800 GS",               0 },
    { 0x0607u, "GeForce GTS 240",               0 },
    { 0x060du, "GeForce 8800 GS",               0 },
    { 0x0610u, "GeForce 9600 GSO",              0 },
    { 0x0612u, "GeForce 9800 GTX/9800 GTX+",    0 },
    { 0x0613u, "GeForce 9800 GTX+",             0 },
    { 0x0614u, "GeForce 9800 GT",               0 },
    { 0x0410u, "GeForce GT 330",                0 },
    { 0x0414u, "GeForce 9800 GT",               0 },
    { 0x0418u, "GeForce GT 330 OEM",            0 },
};

const struct nv50_board *nv50_board_find(u32 pci_id)
{
    u32 i, dev = pci_id >> 16;
    if (pci_id == 0) dev = 0x0615u;
    else if ((pci_id & 0xffffu) != 0x10deu) return 0;
    for (i = 0; i < NV_ARRAY_SIZE(boards); i++)
        if (boards[i].device == dev) return &boards[i];
    return 0;
}

static u32 put_str(char *buf, u32 at, u32 size, const char *s)
{
    while (*s && at + 1 < size) buf[at++] = *s++;
    return at;
}

static u32 put_hex(char *buf, u32 at, u32 size, u32 v, u32 digits)
{
    static const char hex[] = "0123456789ABCDEF";
    while (digits-- && at + 1 < size) buf[at++] = hex[(v >> (digits * 4u)) & 15u];
    return at;
}

const char *nv50_board_name(u32 pci_id, u32 chipset, char *buf, u32 size)
{
    const struct nv50_board *b = nv50_board_find(pci_id);
    u32 n;
    if (b) return b->name;
    if (!buf || !size) return "NVIDIA card";
    n = put_str(buf, 0, size, "NVIDIA ");
    if (chipset == 0x92u) {
        n = put_str(buf, n, size, "G92 ");
    } else if (chipset) {
        n = put_str(buf, n, size, "NV");
        n = put_hex(buf, n, size, chipset, chipset > 0xffu ? 3u : 2u);
        n = put_str(buf, n, size, " ");
    }
    n = put_str(buf, n, size, "card ");
    n = put_hex(buf, n, size, pci_id & 0xffffu, 4u);
    n = put_str(buf, n, size, ":");
    n = put_hex(buf, n, size, pci_id >> 16, 4u);
    buf[n] = 0;
    return buf;
}
