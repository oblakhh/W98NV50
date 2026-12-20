/* SPDX-License-Identifier: MIT */
/* test_board.c - the graphics cards by PCI ID (core/board.c): the two
 * confirmed cards, a card not confirmed, an ID the table does not have
 * (named by its chip), a VxD from before nv50_info.pci_id (0: the GTS
 * 250), another vendor, and a short buffer. No hardware.
 *
 * Self-contained (no testcore.h, no fake card): tools/gen/watcom_check.py
 * also builds it with Open Watcom for Linux and runs it. */
#include "board.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static int named(u32 pci_id, u32 chipset, const char *want)
{
    char buf[40];
    const char *got = nv50_board_name(pci_id, chipset, buf, sizeof buf);
    if (strcmp(got, want)) {
        fprintf(stderr, "  %08lx NV%02lx: \"%s\", expected \"%s\"\n", (unsigned long)pci_id, (unsigned long)chipset, got,
                want);
        return 0;
    }
    return 1;
}

int main(void)
{
    const struct nv50_board *b;
    char small[12];

    b = nv50_board_find(0x061510deu);
    CHECK(b && b->confirmed && !strcmp(b->name, "GeForce GTS 250"));
    b = nv50_board_find(0x061110deu);
    CHECK(b && b->confirmed && !strcmp(b->name, "GeForce 8800 GT"));
    b = nv50_board_find(0x060110deu);
    CHECK(b && !b->confirmed && !strcmp(b->name, "GeForce 9800 GT"));
    b = nv50_board_find(0x060210deu);       /* an 8800 GT on another ID: not confirmed */
    CHECK(b && !b->confirmed && !strcmp(b->name, "GeForce 8800 GT"));
    CHECK(nv50_board_find(0x062010deu) == NULL);    /* a G94 "9800 GT" */
    CHECK(nv50_board_find(0x06151002u) == NULL);    /* another vendor */
    b = nv50_board_find(0);                         /* a VxD from before pci_id */
    CHECK(b && b->confirmed && b->device == 0x0615u);

    CHECK(named(0x061510deu, 0x92, "GeForce GTS 250"));
    CHECK(named(0x061410deu, 0x92, "GeForce 9800 GT"));
    CHECK(named(0x062010deu, 0x92, "NVIDIA G92 card 10DE:0620"));
    CHECK(named(0x062210deu, 0x94, "NVIDIA NV94 card 10DE:0622"));
    CHECK(named(0x062210deu, 0, "NVIDIA card 10DE:0622"));
    CHECK(!strcmp(nv50_board_name(0x062010deu, 0x92, small, sizeof small), "NVIDIA G92 "));
    CHECK(!strcmp(nv50_board_name(0x062010deu, 0x92, NULL, 0), "NVIDIA card"));

    if (fails) {
        fprintf(stderr, "test_board: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_board: ok\n");
    return 0;
}
