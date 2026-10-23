/* test_vram.c - unit test for the first-fit heap. No hardware. */
#include "nv50core/core.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_basic(void)
{
    struct vram_heap h;
    u64 a, b, c;
    CHECK(vram_heap_init(&h, 0x40000, 1 << 20) == NV50_OK);
    CHECK(vram_alloc(&h, 4096, 4096, &a) == NV50_OK && a == 0x40000);
    CHECK(vram_alloc(&h, 8192, 4096, &b) == NV50_OK && b == 0x41000);
    CHECK(vram_alloc(&h, 100, 65536, &c) == NV50_OK && c == 0x50000);   /* aligned past the first two */
    CHECK(vram_check(&h) == 0);
    CHECK(h.used == 4096 + 8192 + 4096);
    CHECK(vram_free(&h, b) == NV50_OK);
    CHECK(vram_free(&h, b) == NV50_ERR_INVAL);                          /* double free */
    CHECK(vram_free(&h, a) == NV50_OK);
    CHECK(vram_check(&h) == 0);
    /* a and b merged into one free block in front of the padding block */
    CHECK(vram_alloc(&h, 12288, 4096, &a) == NV50_OK && a == 0x40000);
    CHECK(vram_free(&h, a) == NV50_OK);
    CHECK(vram_free(&h, c) == NV50_OK);
    CHECK(h.nblocks == 1 && h.used == 0 && vram_largest_free(&h) == (1 << 20));
    vram_heap_fini(&h);
}

static void test_exhaust(void)
{
    struct vram_heap h;
    u64 off;
    int n = 0;
    CHECK(vram_heap_init(&h, 0, 64 * 4096) == NV50_OK);
    while (vram_alloc(&h, 4096, 4096, &off) == NV50_OK) n++;
    CHECK(n == 64);
    CHECK(vram_alloc(&h, 4096, 4096, &off) == NV50_ERR_NOMEM);
    CHECK(vram_check(&h) == 0);
    vram_heap_fini(&h);
}

static void test_random(void)
{
    struct vram_heap h;
    u64 offs[256];
    int live[256] = { 0 };
    int i, iter;
    srand(1234);
    CHECK(vram_heap_init(&h, 0x100000, 64 << 20) == NV50_OK);
    for (iter = 0; iter < 20000; iter++) {
        i = rand() % 256;
        if (live[i]) {
            CHECK(vram_free(&h, offs[i]) == NV50_OK);
            live[i] = 0;
        } else {
            u64 size = (u64)(rand() % 300 + 1) * 1024;
            u64 align = 4096u << (rand() % 5);
            int r = vram_alloc(&h, size, align, &offs[i]);
            if (r == NV50_OK) {
                CHECK((offs[i] & (align - 1)) == 0);
                live[i] = 1;
            } else {
                CHECK(r == NV50_ERR_NOMEM);
            }
        }
        if ((iter & 255) == 0) CHECK(vram_check(&h) == 0);
    }
    for (i = 0; i < 256; i++) if (live[i]) CHECK(vram_free(&h, offs[i]) == NV50_OK);
    CHECK(vram_check(&h) == 0 && h.nblocks == 1 && h.used == 0);
    vram_heap_fini(&h);
}

int main(void)
{
    test_basic();
    test_exhaust();
    test_random();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
