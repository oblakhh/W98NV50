/* SPDX-License-Identifier: MIT */
/*
 * test_d3dtok.c - checks every constant mirrored in shader/frontend/d3dtok.h
 * against MinGW-w64's d3d9types.h, using the MinGW compiler itself: a C
 * file with one _Static_assert per constant is generated into build/ and
 * compiled with i686-w64-mingw32-gcc -fsyntax-only. Skipped (with a
 * message, not a failure) when the cross compiler is not installed.
 */
#include "nv50core/types.h"
#include "frontend/d3dtok.h"
#include <stdio.h>
#include <stdlib.h>

struct ent { const char *name; unsigned long value; };

#define X(n, v) { "D3D" #n, (unsigned long)(v) },
static const struct ent ents[] = { SM_D3D_CONSTANTS(X) };
#undef X

int main(void)
{
    const char *path = "build/shader/tests/d3dtok_check.c";
    FILE *f;
    unsigned i;
    int r;

    if (system("i686-w64-mingw32-gcc --version > /dev/null 2>&1") != 0) {
        printf("skip: i686-w64-mingw32-gcc not found, d3dtok.h not checked against MinGW\nok\n");
        return 0;
    }
    f = fopen(path, "w");
    if (!f) { printf("FAIL: cannot write %s\n", path); return 1; }
    fprintf(f, "#include <windows.h>\n#include <d3d9types.h>\n");
    for (i = 0; i < sizeof ents / sizeof ents[0]; i++)
        fprintf(f, "_Static_assert((unsigned long)(%s) == %luUL, \"%s != 0x%lx\");\n",
                ents[i].name, ents[i].value, ents[i].name, ents[i].value);
    /* the version macros */
    fprintf(f, "_Static_assert(D3DPS_VERSION(1, 4) == 0x%08lxUL, \"D3DPS_VERSION\");\n", (unsigned long)SM_PS_VERSION(1, 4));
    fprintf(f, "_Static_assert(D3DVS_VERSION(1, 1) == 0x%08lxUL, \"D3DVS_VERSION\");\n", (unsigned long)SM_VS_VERSION(1, 1));
    fprintf(f, "_Static_assert(D3DVS_VERSION(3, 0) == 0x%08lxUL, \"D3DVS_VERSION\");\n", (unsigned long)SM_VS_VERSION(3, 0));
    fprintf(f, "_Static_assert(D3DSHADER_COMMENT(9) == 0x%08lxUL, \"D3DSHADER_COMMENT\");\n", (unsigned long)SM_COMMENT(9));
    fprintf(f, "_Static_assert(D3DPS_END() == 0x%08lxUL, \"D3DPS_END\");\n", (unsigned long)SM_END_TOKEN);
    fclose(f);
    r = system("i686-w64-mingw32-gcc -fsyntax-only -std=c11 build/shader/tests/d3dtok_check.c");
    if (r != 0) { printf("FAIL: d3dtok.h disagrees with MinGW d3d9types.h (see compiler output)\n"); return 1; }
    printf("%u constants match MinGW d3d9types.h\nok\n", (unsigned)(sizeof ents / sizeof ents[0]));
    return 0;
}
