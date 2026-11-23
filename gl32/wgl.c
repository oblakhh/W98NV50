/* SPDX-License-Identifier: MIT */
/*
 * wgl.c - the WGL extensions' functions of nv50gl.dll
 * (docs/history/plans/msaa-plan.md WP1, P-D4, P-D5): wglGetExtensionsStringARB and
 * wglGetExtensionsStringEXT (WGL_ARB_extensions_string,
 * WGL_EXT_extensions_string), wglGetPixelFormatAttribivARB,
 * wglGetPixelFormatAttribfvARB and wglChoosePixelFormatARB
 * (WGL_ARB_pixel_format, with WGL_ARB_multisample's two attributes).
 *
 * How a program reaches them. OPENGL32.DLL has none of them: a program
 * asks wglGetProcAddress, which OPENGL32.DLL passes to the current
 * context's ICD (DrvGetProcAddress; with no context current it does not
 * ask the ICD at all), and icd.c answers these names here before gl/'s
 * table while gl/caps.c's row of each is in force (wgl_proc;
 * gl_drv_has_ext). The pointer is the function's own address in this DLL,
 * which stays loaded until the process ends (docs/ddi/runtime.md 15a), so
 * a pointer taken under a dummy window's context keeps working after that
 * context and window are gone: Soldier of Fortune II calls
 * wglChoosePixelFormatARB with no context current at all (the plan's WP0
 * reading).
 *
 * So nothing here touches gl/'s screen state or a context: the strings
 * are gl/caps.c's tables (gl_caps_wgl_string), the formats gl/pf.c's at
 * the desktop's colour format, which icd_pf_count asks of the VxD
 * (SCREEN_GET) as DrvDescribePixelFormat does. The numbers are the ICD's
 * own: OPENGL32.DLL numbers the ICD's formats first and its generic ones
 * after them, and WGL_NUMBER_PIXEL_FORMATS_ARB counts the ICD's only
 * (P-D5).
 *
 * Errors (SetLastError, after the call's log line): an invalid DC
 * ERROR_DC_NOT_FOUND (WGL_ARB_extensions_string's code, used by all five);
 * a format number outside 1..count ERROR_INVALID_PIXEL_FORMAT; an unknown
 * attribute, a layer plane other than 0 for an attribute of the main
 * plane, or no place for the answer ERROR_INVALID_DATA. A DC of another
 * device than the display (a printer's) has no formats. Every call runs
 * inside the exports' frame and is logged as they are (icd.c).
 */
#include "gl32.h"
#include "pf.h"
#include "wgl.h"

/* a DC the extensions accept; 0 for an invalid one (ERROR_DC_NOT_FOUND) */
static int dc_valid(HDC hdc)
{
    DWORD t;
    if (!hdc) return 0;
    t = GetObjectType(hdc);
    return t == OBJ_DC || t == OBJ_MEMDC || t == OBJ_METADC || t == OBJ_ENHMETADC;
}

/* the DC's formats and their colour format: the desktop's for a display
 * DC, none for any other device's */
static u32 dc_formats(HDC hdc, u32 *color)
{
    *color = 0;
    if (GetDeviceCaps(hdc, TECHNOLOGY) != DT_RASDISPLAY) return 0;
    return (u32)icd_pf_count(color);
}

static DWORD pf_error(int r)
{
    return r == GL_PF_E_FORMAT ? ERROR_INVALID_PIXEL_FORMAT : ERROR_INVALID_DATA;
}

/* up to eight {attribute, value} pairs of a list for the log line, never
 * more than size bytes (one pair prints up to 21 characters: an id above
 * 0xffff with a large value) */
static int clamp_int(float f)
{
    if (f != f) return 0;
    if (f >= 2147483647.0f) return 0x7fffffff;
    if (f <= -2147483648.0f) return (int)0x80000000u;
    return (int)f;
}

static void pairs(char *o, int size, const int *il, const float *fl)
{
    int k;
    o[0] = 0;
    if (!il && !fl) {
        lstrcpyA(o, " NULL");
        return;
    }
    for (k = 0; k < 8; k++) {
        int a = il ? il[2 * k] : clamp_int(fl[2 * k]);
        if (!a) {
            if (!k) lstrcpyA(o, " empty");
            return;
        }
        if (lstrlenA(o) > size - 26) break;
        if (il) wsprintfA(o + lstrlenA(o), " %x=%d", a, il[2 * k + 1]);
        else wsprintfA(o + lstrlenA(o), " %x=%d", a, clamp_int(fl[2 * k + 1] * 100.0f));    /* in hundredths */
    }
    lstrcatA(o, " ...");
}

/* ------------------------------------------------------------ WGL_ARB/EXT_extensions_string */

static const char *WINAPI w_GetExtensionsStringARB(HDC hdc)
{
    const char *s = NULL;
    DWORD err = 0;
    ENTER(E_WGL_EXTARB, "wglGetExtensionsStringARB");
    /* the string whatever the DC, as Mesa's stw does: a program that passes
     * wglGetCurrentDC() with nothing current and reads the answer must not
     * get NULL (the spec allows NULL for an invalid DC; compatibility first) */
    s = gl_caps_wgl_string();
    SAY(E_WGL_EXTARB, "(dc %lx) -> \"%.200s\"", (DWORD)hdc, s);
    LEAVE();
    if (err) SetLastError(err);
    return s;
}

static const char *WINAPI w_GetExtensionsStringEXT(void)
{
    const char *s;
    ENTER(E_WGL_EXTEXT, "wglGetExtensionsStringEXT");
    s = gl_caps_wgl_string();
    SAY(E_WGL_EXTEXT, "() -> \"%.200s\"", s);
    LEAVE();
    return s;
}

/* ------------------------------------------------------------ WGL_ARB_pixel_format */

/* both queries: each attribute into ivalues or fvalues; 0, or the error */
static DWORD attribs(HDC hdc, int i, int layer, UINT n, const int *attrs, int *ivalues, FLOAT *fvalues, int *bad)
{
    u32 color, k;
    int r, v;
    *bad = 0;
    if (!dc_valid(hdc)) return ERROR_DC_NOT_FOUND;
    if (n && (!attrs || (!ivalues && !fvalues))) return ERROR_INVALID_DATA;
    dc_formats(hdc, &color);
    for (k = 0; k < n; k++) {
        if ((r = gl_pf_attrib(i, color, icd_ms_formats(), layer, attrs[k], &v)) != GL_PF_OK) {
            *bad = attrs[k];
            return pf_error(r);
        }
        if (ivalues) ivalues[k] = v;
        else fvalues[k] = (FLOAT)v;
    }
    return 0;
}

static BOOL WINAPI w_GetPixelFormatAttribivARB(HDC hdc, int i, int layer, UINT n, const int *attrs, int *values)
{
    DWORD err;
    int bad;
    ENTER(E_WGL_ATTRIBIV, "wglGetPixelFormatAttribivARB");
    err = attribs(hdc, i, layer, n, attrs, values, NULL, &bad);
    if (err) SAY(E_WGL_ATTRIBIV, "(dc %lx, %d, plane %d, %u: %x ...) -> FALSE, error %lu (attribute %x)", (DWORD)hdc, i, layer,
                 n, n > 0 && attrs ? attrs[0] : 0, err, bad);
    else SAY(E_WGL_ATTRIBIV, "(dc %lx, %d, plane %d, %u: %x %x ...) -> TRUE: %d %d ...", (DWORD)hdc, i, layer, n,
             n > 0 ? attrs[0] : 0, n > 1 ? attrs[1] : 0, n > 0 ? values[0] : 0, n > 1 ? values[1] : 0);
    LEAVE();
    if (err) SetLastError(err);
    return !err;
}

static BOOL WINAPI w_GetPixelFormatAttribfvARB(HDC hdc, int i, int layer, UINT n, const int *attrs, FLOAT *values)
{
    DWORD err;
    int bad;
    ENTER(E_WGL_ATTRIBFV, "wglGetPixelFormatAttribfvARB");
    err = attribs(hdc, i, layer, n, attrs, NULL, values, &bad);
    if (err) SAY(E_WGL_ATTRIBFV, "(dc %lx, %d, plane %d, %u: %x ...) -> FALSE, error %lu (attribute %x)", (DWORD)hdc, i, layer,
                 n, n > 0 && attrs ? attrs[0] : 0, err, bad);
    else SAY(E_WGL_ATTRIBFV, "(dc %lx, %d, plane %d, %u: %x %x ...) -> TRUE: %d %d ...", (DWORD)hdc, i, layer, n,
             n > 0 ? attrs[0] : 0, n > 1 ? attrs[1] : 0, n > 0 ? (int)values[0] : 0, n > 1 ? (int)values[1] : 0);
    LEAVE();
    if (err) SetLastError(err);
    return !err;
}

static BOOL WINAPI w_ChoosePixelFormatARB(HDC hdc, const int *il, const FLOAT *fl, UINT max, int *formats, UINT *num)
{
    char ilist[160], flist[160];
    u32 color, count = 0, n = 0;
    DWORD err = 0;
    int r;
    ENTER(E_WGL_CHOOSE, "wglChoosePixelFormatARB");
    if (!dc_valid(hdc)) {
        err = ERROR_DC_NOT_FOUND;
        if (num) *num = 0;
    } else {
        count = dc_formats(hdc, &color);
        if ((r = gl_pf_choose(color, icd_ms_formats(), il, fl, max, formats, &n)) != GL_PF_OK) err = pf_error(r);
        if (num) *num = n;
    }
    if (fr.say) {
        pairs(ilist, (int)sizeof ilist, il, NULL);
        pairs(flist, (int)sizeof flist, NULL, fl);
        if (err)
            icd_said(&fr, E_WGL_CHOOSE, "(dc %lx, int%s, float%s, max %u) -> FALSE, error %lu", (DWORD)hdc, ilist, flist, max,
                     err);
        else
            icd_said(&fr, E_WGL_CHOOSE, "(dc %lx, int%s, float%s, max %u) of %lu formats -> TRUE, %lu: %d %d %d ...",
                     (DWORD)hdc, ilist, flist, max, count, n, n > 0 ? formats[0] : 0, n > 1 ? formats[1] : 0,
                     n > 2 ? formats[2] : 0);
    }
    LEAVE();
    if (err) SetLastError(err);
    return !err;
}

/* ------------------------------------------------------------ DrvGetProcAddress */

static const struct {
    const char *name, *row;
    void (*proc)(void);                 /* the function's address (each its own type) */
} procs[] = {
    { "wglGetExtensionsStringARB", "WGL_ARB_extensions_string", (void (*)(void))w_GetExtensionsStringARB },
    { "wglGetExtensionsStringEXT", "WGL_EXT_extensions_string", (void (*)(void))w_GetExtensionsStringEXT },
    { "wglGetPixelFormatAttribivARB", "WGL_ARB_pixel_format", (void (*)(void))w_GetPixelFormatAttribivARB },
    { "wglGetPixelFormatAttribfvARB", "WGL_ARB_pixel_format", (void (*)(void))w_GetPixelFormatAttribfvARB },
    { "wglChoosePixelFormatARB", "WGL_ARB_pixel_format", (void (*)(void))w_ChoosePixelFormatARB },
};

/* byte for byte, as GetProcAddress compares (lstrcmpA's word sort would not) */
static int same(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

PROC wgl_proc(LPCSTR name)
{
    u32 k;
    if (!name) return NULL;
    for (k = 0; k < sizeof procs / sizeof procs[0]; k++)
        if (same(procs[k].name, name)) return gl_drv_has_ext(procs[k].row) ? (PROC)procs[k].proc : NULL;
    return NULL;
}
