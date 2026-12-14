/* SPDX-License-Identifier: MIT */
/*
 * test_zbias.c - hal32/d3d/zbias.h: the polygon offset of D3DRS_ZBIAS.
 * Pins what emit_rs sends for every bias on both Z depths and every
 * interface: units of -n steps of the application's Z format in the
 * card's 2^-24 units, the clamp at 16, a slope factor of -n on DX7 and
 * DX8 contexts (interface 3 and 4) and none before DX7 (0 to 2), and
 * the offset's size against Motorhead's traced shadow (docs/software.md
 * "Motorhead").
 */
#include <stdio.h>
#include "d3d/zbias.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

int main(void)
{
    static const u32 bpps[3] = { 16, 24, 32 };
    u32 n, b, i;
    float f, u;

    for (i = 0; i <= 4; i++) {
        int slope = i >= 3;             /* DX7 and DX8 */
        for (b = 0; b < 3; b++) {
            float step = bpps[b] == 16 ? 256.0f : 1.0f;     /* one Z step in 2^-24 units */
            f = u = 99.0f;
            CHECK(!zbias_offset(0, bpps[b], i, &f, &u), "ZBIAS 0 on %u bits, interface %u: enabled", bpps[b], i);
            CHECK(f == 0.0f && u == 0.0f, "ZBIAS 0 on %u bits, interface %u: factor %g units %g", bpps[b], i, f, u);
            for (n = 1; n <= 40; n++) {
                u32 c = n > 16 ? 16 : n;
                float wf = slope ? -(float)c : 0.0f;
                f = u = 99.0f;
                CHECK(zbias_offset(n, bpps[b], i, &f, &u), "ZBIAS %u on %u bits, interface %u: not enabled", n, bpps[b], i);
                CHECK(f == wf, "ZBIAS %u on %u bits, interface %u: factor %g, want %g", n, bpps[b], i, f, wf);
                CHECK(u == -(float)c * step, "ZBIAS %u on %u bits, interface %u: units %g, want %g", n, bpps[b], i, u,
                      -(float)c * step);
            }
            f = u = 99.0f;
            CHECK(zbias_offset(0xFFFFFFFFu, bpps[b], i, &f, &u) && f == (slope ? -16.0f : 0.0f) && u == -16.0f * step,
                  "ZBIAS ~0 on %u bits, interface %u: %g %g", bpps[b], i, f, u);
        }
    }

    /* Motorhead's shadow in the view from ahead, through
     * IDirect3DDevice2 (interface 1): ZBIAS 16 on a 16-bit buffer, the
     * quad's depth slope 2e-4 a row, the car 0.98757 to 0.98840. The
     * offset factor * slope + units * 2^-24 stays below the car's depth
     * range. The same draw through DX7 moves by 3.4e-3, over the car. */
    zbias_offset(16, 16, 1, &f, &u);
    {
        float off = -(f * 2.0e-4f + u * (1.0f / 16777216.0f));
        CHECK(off > 2.4e-4f && off < 2.5e-4f, "Motorhead's shadow moves by %g, want 16 D16 steps (2.44e-4)", off);
        CHECK(off < 0.98840f - 0.98757f, "the shadow's offset %g covers the car's depth range", off);
    }
    zbias_offset(16, 16, 3, &f, &u);
    {
        float off = -(f * 2.0e-4f + u * (1.0f / 16777216.0f));
        CHECK(off > 3.4e-3f && off < 3.5e-3f, "the same shadow through DX7 moves by %g, want 3.44e-3", off);
    }

    if (fails) {
        printf("test_zbias: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_zbias: ok\n");
    return 0;
}
