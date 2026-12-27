/* SPDX-License-Identifier: MIT */
/*
 * scenes.c - see scenes.h. GL 1.1 references are to the specification's
 * sections ("2.6.1"); hardware facts the models rely on are cited from
 * docs/hw/3d.md.
 *
 * The model works in GL window coordinates: pixel (i, j) has its centre at
 * (i + 0.5, j + 0.5), row 0 is the lowest, and glReadPixels returns row 0
 * first. Nothing here knows how gl/ stores its buffers: the y flip, the
 * winding and the provoking vertex are only right if the pictures match.
 *
 * Colours: the flat colours come from a palette whose bytes (0, 32, 64,
 * 96, 128, 255) quantise to the same value in 5 and 6 bits whether the
 * ROP rounds 255 c and keeps the top bits (draws, docs/hw/3d.md "ROP") or
 * rounds c (2^b - 1) (clears); those pixels are judged exactly.
 * Interpolated colours are judged within 2 of 255, or one step and 2 of
 * 255 in a 5- or 6-bit channel.
 */
#include "scenes_int.h"
#include "msaa.h"                       /* G11: the card's sample positions (core/msaa.c), gls.pos's default */
#include <stdarg.h>
#include <stddef.h>
#include <string.h>                     /* memcpy, memset: hal32/crt.c in gltest */

#define MAXPX (GLS_MAX_W * GLS_MAX_H)
#define EDGE  0.05                      /* pixels this close to an edge are not judged */

static GLubyte got[MAXPX * 4], want[MAXPX * 4];
static unsigned char care[MAXPX];       /* 0: not judged, 1: exact, 2: interpolated */
/* Forced FSAA (G11; gls.ms) and sample buffers (gls.app_ms): every
 * pixel's samples as the targets store them, at gls.pos's positions
 * (core/msaa.h's on the card); want[] is their mean (what the resolve
 * gives), split[] says they differ (an edge: the resolve's rounding adds
 * to the tolerance). With one sample want[] is all there is. */
static int ms_n = 1;
static double ms_off[NV50_MS_MAX][2];   /* sample s in its pixel, GL window coordinates (x right, y up) */
static GLubyte wsm[MAXPX * NV50_MS_MAX * 4];
static unsigned char split[MAXPX];

/* ------------------------------------------------------------ text */

static void put(char *o, unsigned size, unsigned *n, char c)
{
    if (*n + 1 < size) o[(*n)++] = c;   /* truncates at size - 1 */
}

static void put_u(char *o, unsigned size, unsigned *n, unsigned v, unsigned base)
{
    char t[12];
    unsigned k = 0;
    do { t[k++] = "0123456789abcdef"[v % base]; v /= base; } while (v && k < sizeof t);
    while (k) put(o, size, n, t[--k]);
}

/* %d %u %x %s %c, no width */
static unsigned vfmt(char *o, unsigned size, const char *f, va_list ap)
{
    unsigned n = 0;
    for (; *f; f++) {
        if (*f != '%') { put(o, size, &n, *f); continue; }
        switch (*++f) {
        case 'd': { int v = va_arg(ap, int); if (v < 0) { put(o, size, &n, '-'); v = -v; } put_u(o, size, &n, (unsigned)v, 10); break; }
        case 'u': put_u(o, size, &n, va_arg(ap, unsigned), 10); break;
        case 'x': put_u(o, size, &n, va_arg(ap, unsigned), 16); break;
        case 'c': put(o, size, &n, (char)va_arg(ap, int)); break;
        case 's': { const char *s = va_arg(ap, const char *); while (s && *s) put(o, size, &n, *s++); break; }
        default: put(o, size, &n, *f); break;
        }
    }
    if (size) o[n < size ? n : size - 1] = 0;
    return n;
}

static char cur_name[64];               /* group/name of the scene that runs */

static void puts_(char *o, unsigned size, unsigned *n, const char *s)
{
    while (s && *s) put(o, size, n, *s++);
}

/* "ok   group/name what (config): message" or "FAIL ..." */
static void vsay(struct gls *e, int ok, const char *what, const char *fmt, va_list ap)
{
    char line[400], msg[300];
    unsigned n = 0;
    vfmt(msg, sizeof msg, fmt, ap);
    puts_(line, sizeof line, &n, ok ? "ok   " : "FAIL ");
    puts_(line, sizeof line, &n, cur_name);
    if (what && *what) {
        put(line, sizeof line, &n, ' ');
        puts_(line, sizeof line, &n, what);
    }
    puts_(line, sizeof line, &n, " (");
    puts_(line, sizeof line, &n, e->config);
    put(line, sizeof line, &n, ')');
    if (msg[0]) {
        puts_(line, sizeof line, &n, ": ");
        puts_(line, sizeof line, &n, msg);
    }
    line[n < sizeof line ? n : sizeof line - 1] = 0;
    e->checks++;
    if (!ok) e->fails++;
    e->print(e->ctx, line);
}

static void say(struct gls *e, int ok, const char *what, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsay(e, ok, what, fmt, ap);
    va_end(ap);
}

/* "info group/name: message" */
static void vnote(struct gls *e, const char *fmt, va_list ap)
{
    char line[400];
    unsigned n = 0;
    const char *pre = "info ", *s = cur_name;
    while (*pre) put(line, sizeof line, &n, *pre++);
    while (*s) put(line, sizeof line, &n, *s++);
    put(line, sizeof line, &n, ':');
    put(line, sizeof line, &n, ' ');
    vfmt(line + n, sizeof line - n, fmt, ap);
    e->print(e->ctx, line);
}

static void note(struct gls *e, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vnote(e, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------ binding */

#define B(n) { "gl" #n, (unsigned)((char *)&((struct gls_gl *)0)->n - (char *)0) }
static const struct { const char *name; unsigned off; } names[] = {
    B(Begin), B(End), B(Vertex2f), B(Vertex3f), B(Vertex4f), B(Color4ub), B(Color4f), B(Color3f), B(Rectf),
    B(Enable), B(Disable), B(IsEnabled), B(ClearColor), B(ClearDepth), B(ClearStencil), B(Clear), B(Viewport),
    B(DepthRange), B(Scissor), B(ShadeModel), B(FrontFace), B(CullFace), B(PolygonMode), B(PolygonOffset),
    B(AlphaFunc), B(BlendFunc), B(DepthFunc), B(DepthMask), B(ColorMask), B(StencilFunc), B(StencilOp),
    B(StencilMask), B(LineWidth), B(PointSize), B(PixelStorei), B(ReadPixels), B(GetError), B(GetIntegerv),
    B(GetFloatv), B(GetString), B(MatrixMode), B(LoadIdentity), B(LoadMatrixf), B(MultMatrixf), B(PushMatrix),
    B(PopMatrix), B(Translatef), B(Rotatef), B(Scalef), B(Ortho), B(Frustum), B(Finish),
    B(GenTextures), B(BindTexture), B(DeleteTextures), B(IsTexture), B(TexImage2D), B(TexSubImage2D),
    B(TexParameteri), B(TexParameterfv), B(TexEnvi), B(TexEnvfv), B(TexCoord2f),
    B(VertexPointer), B(ColorPointer), B(TexCoordPointer), B(NormalPointer), B(EnableClientState),
    B(DisableClientState), B(DrawArrays), B(DrawElements), B(ArrayElement), B(InterleavedArrays), B(GetPointerv),
    B(ClipPlane), B(GetClipPlane), B(GetBooleanv), B(TexCoord4f), B(Color3ub),
    B(CallList), B(CallLists), B(IsList), B(DeleteLists),
    B(Fogf), B(Fogfv), B(Fogi), B(Hint), B(TexParameterf), B(GetTexParameterfv),
    B(TexEnvf), B(GetTexEnvfv), B(GetTexEnviv),
    B(Lightfv), B(Lightf), B(LightModelfv), B(LightModeli), B(Materialfv), B(Materialf), B(ColorMaterial), B(Normal3f),
    B(GetMaterialfv), B(TexGeni), B(TexGenfv), B(TexCoord3f),
    /* the rest of GL 1.1 (scenes.h) */
    B(NewList), B(EndList), B(GenLists), B(ListBase), B(Bitmap), B(Color3b), B(Color3bv), B(Color3d), B(Color3dv),
    B(Color3fv), B(Color3i), B(Color3iv), B(Color3s), B(Color3sv), B(Color3ubv), B(Color3ui), B(Color3uiv),
    B(Color3us), B(Color3usv), B(Color4b), B(Color4bv), B(Color4d), B(Color4dv), B(Color4fv), B(Color4i),
    B(Color4iv), B(Color4s), B(Color4sv), B(Color4ubv), B(Color4ui), B(Color4uiv), B(Color4us), B(Color4usv),
    B(EdgeFlag), B(EdgeFlagv), B(Indexd), B(Indexdv), B(Indexf), B(Indexfv), B(Indexi), B(Indexiv), B(Indexs),
    B(Indexsv), B(Normal3b), B(Normal3bv), B(Normal3d), B(Normal3dv), B(Normal3fv), B(Normal3i), B(Normal3iv),
    B(Normal3s), B(Normal3sv), B(RasterPos2d), B(RasterPos2dv), B(RasterPos2f), B(RasterPos2fv), B(RasterPos2i),
    B(RasterPos2iv), B(RasterPos2s), B(RasterPos2sv), B(RasterPos3d), B(RasterPos3dv), B(RasterPos3f),
    B(RasterPos3fv), B(RasterPos3i), B(RasterPos3iv), B(RasterPos3s), B(RasterPos3sv), B(RasterPos4d),
    B(RasterPos4dv), B(RasterPos4f), B(RasterPos4fv), B(RasterPos4i), B(RasterPos4iv), B(RasterPos4s),
    B(RasterPos4sv), B(Rectd), B(Rectdv), B(Rectfv), B(Recti), B(Rectiv), B(Rects), B(Rectsv), B(TexCoord1d),
    B(TexCoord1dv), B(TexCoord1f), B(TexCoord1fv), B(TexCoord1i), B(TexCoord1iv), B(TexCoord1s), B(TexCoord1sv),
    B(TexCoord2d), B(TexCoord2dv), B(TexCoord2fv), B(TexCoord2i), B(TexCoord2iv), B(TexCoord2s), B(TexCoord2sv),
    B(TexCoord3d), B(TexCoord3dv), B(TexCoord3fv), B(TexCoord3i), B(TexCoord3iv), B(TexCoord3s), B(TexCoord3sv),
    B(TexCoord4d), B(TexCoord4dv), B(TexCoord4fv), B(TexCoord4i), B(TexCoord4iv), B(TexCoord4s), B(TexCoord4sv),
    B(Vertex2d), B(Vertex2dv), B(Vertex2fv), B(Vertex2i), B(Vertex2iv), B(Vertex2s), B(Vertex2sv), B(Vertex3d),
    B(Vertex3dv), B(Vertex3fv), B(Vertex3i), B(Vertex3iv), B(Vertex3s), B(Vertex3sv), B(Vertex4d), B(Vertex4dv),
    B(Vertex4fv), B(Vertex4i), B(Vertex4iv), B(Vertex4s), B(Vertex4sv), B(Fogiv), B(Lighti), B(Lightiv),
    B(LightModelf), B(LightModeliv), B(LineStipple), B(Materiali), B(Materialiv), B(PolygonStipple),
    B(TexParameteriv), B(TexImage1D), B(TexEnviv), B(TexGend), B(TexGendv), B(TexGenf), B(TexGeniv),
    B(FeedbackBuffer), B(SelectBuffer), B(RenderMode), B(InitNames), B(LoadName), B(PassThrough), B(PopName),
    B(PushName), B(DrawBuffer), B(ClearAccum), B(ClearIndex), B(IndexMask), B(Accum), B(Flush), B(PopAttrib),
    B(PushAttrib), B(Map1d), B(Map1f), B(Map2d), B(Map2f), B(MapGrid1d), B(MapGrid1f), B(MapGrid2d), B(MapGrid2f),
    B(EvalCoord1d), B(EvalCoord1dv), B(EvalCoord1f), B(EvalCoord1fv), B(EvalCoord2d), B(EvalCoord2dv),
    B(EvalCoord2f), B(EvalCoord2fv), B(EvalMesh1), B(EvalPoint1), B(EvalMesh2), B(EvalPoint2), B(LogicOp),
    B(PixelZoom), B(PixelTransferf), B(PixelTransferi), B(PixelStoref), B(PixelMapfv), B(PixelMapuiv),
    B(PixelMapusv), B(ReadBuffer), B(CopyPixels), B(DrawPixels), B(GetDoublev), B(GetLightfv), B(GetLightiv),
    B(GetMapdv), B(GetMapfv), B(GetMapiv), B(GetMaterialiv), B(GetPixelMapfv), B(GetPixelMapuiv), B(GetPixelMapusv),
    B(GetPolygonStipple), B(GetTexGendv), B(GetTexGenfv), B(GetTexGeniv), B(GetTexImage), B(GetTexParameteriv),
    B(GetTexLevelParameterfv), B(GetTexLevelParameteriv), B(LoadMatrixd), B(MultMatrixd), B(Rotated), B(Scaled),
    B(Translated), B(EdgeFlagPointer), B(IndexPointer), B(Indexub), B(Indexubv), B(AreTexturesResident),
    B(CopyTexImage1D), B(CopyTexImage2D), B(CopyTexSubImage1D), B(CopyTexSubImage2D), B(PrioritizeTextures),
    B(TexSubImage1D), B(PopClientAttrib), B(PushClientAttrib),
};
#undef B

int gls_bind(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx)
{
    unsigned i;
    int missing = 0;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        gl_proc f = proc(ctx, names[i].name);
        if (!f) missing++;
        *(gl_proc *)((char *)&e->gl + names[i].off) = f;
    }
    return missing;
}

#define X(n) { "gl" #n, (unsigned)((char *)&((struct gls_ext *)0)->n - (char *)0) }
static const struct { const char *name; unsigned off; } xnames[] = {
    X(ActiveTextureARB), X(ClientActiveTextureARB), X(MultiTexCoord2fARB), X(MultiTexCoord2fvARB), X(LockArraysEXT),
    X(UnlockArraysEXT), X(DrawRangeElements), X(DrawRangeElementsEXT), X(TexImage3DEXT), X(TexSubImage3DEXT),
};
#undef X

/* GL 1.2 and 1.3's entries of struct gls_gl (scenes.h): from the same
 * lookup, NULL while the version has none */
#define B(n) { "gl" #n, (unsigned)((char *)&((struct gls_gl *)0)->n - (char *)0) }
static const struct { const char *name; unsigned off; } vnames[] = {
    B(TexImage3D), B(TexSubImage3D), B(CopyTexSubImage3D), B(ActiveTexture), B(ClientActiveTexture),
    B(MultiTexCoord1d), B(MultiTexCoord1dv), B(MultiTexCoord1f), B(MultiTexCoord1fv), B(MultiTexCoord1i),
    B(MultiTexCoord1iv), B(MultiTexCoord1s), B(MultiTexCoord1sv), B(MultiTexCoord2d), B(MultiTexCoord2dv),
    B(MultiTexCoord2f), B(MultiTexCoord2fv), B(MultiTexCoord2i), B(MultiTexCoord2iv), B(MultiTexCoord2s),
    B(MultiTexCoord2sv), B(MultiTexCoord3d), B(MultiTexCoord3dv), B(MultiTexCoord3f), B(MultiTexCoord3fv),
    B(MultiTexCoord3i), B(MultiTexCoord3iv), B(MultiTexCoord3s), B(MultiTexCoord3sv), B(MultiTexCoord4d),
    B(MultiTexCoord4dv), B(MultiTexCoord4f), B(MultiTexCoord4fv), B(MultiTexCoord4i), B(MultiTexCoord4iv),
    B(MultiTexCoord4s), B(MultiTexCoord4sv), B(LoadTransposeMatrixf), B(LoadTransposeMatrixd),
    B(MultTransposeMatrixf), B(MultTransposeMatrixd), B(SampleCoverage), B(CompressedTexImage3D),
    B(CompressedTexImage2D), B(CompressedTexImage1D), B(CompressedTexSubImage3D), B(CompressedTexSubImage2D),
    B(CompressedTexSubImage1D), B(GetCompressedTexImage),
    /* GL_ARB_texture_compression's names (docs/history/plans/s3tc-plan.md 3.7): NULL while its row is not given */
    B(CompressedTexImage3DARB), B(CompressedTexImage2DARB), B(CompressedTexImage1DARB),
    B(CompressedTexSubImage3DARB), B(CompressedTexSubImage2DARB), B(CompressedTexSubImage1DARB),
    B(GetCompressedTexImageARB),
    /* GL_ARB_multisample's name (docs/history/plans/msaa-plan.md 3.4): NULL while its row is not given */
    B(SampleCoverageARB),
    /* GL 1.4's core entries, then its extensions' names (docs/history/plans/gl14-plan.md 3.7) */
    B(BlendFuncSeparate), B(MultiDrawArrays), B(MultiDrawElements), B(PointParameterf), B(PointParameterfv),
    B(PointParameteri), B(PointParameteriv), B(FogCoordf), B(FogCoordfv), B(FogCoordd), B(FogCoorddv),
    B(FogCoordPointer), B(SecondaryColor3b), B(SecondaryColor3bv), B(SecondaryColor3d), B(SecondaryColor3dv),
    B(SecondaryColor3f), B(SecondaryColor3fv), B(SecondaryColor3i), B(SecondaryColor3iv), B(SecondaryColor3s),
    B(SecondaryColor3sv), B(SecondaryColor3ub), B(SecondaryColor3ubv), B(SecondaryColor3ui), B(SecondaryColor3uiv),
    B(SecondaryColor3us), B(SecondaryColor3usv), B(SecondaryColorPointer), B(WindowPos2d), B(WindowPos2dv),
    B(WindowPos2f), B(WindowPos2fv), B(WindowPos2i), B(WindowPos2iv), B(WindowPos2s), B(WindowPos2sv), B(WindowPos3d),
    B(WindowPos3dv), B(WindowPos3f), B(WindowPos3fv), B(WindowPos3i), B(WindowPos3iv), B(WindowPos3s), B(WindowPos3sv),
    B(BlendColor), B(BlendEquation), B(BlendColorEXT), B(BlendEquationEXT), B(BlendFuncSeparateEXT), B(FogCoordfEXT),
    B(FogCoordfvEXT), B(FogCoorddEXT), B(FogCoorddvEXT), B(FogCoordPointerEXT), B(MultiDrawArraysEXT),
    B(MultiDrawElementsEXT), B(PointParameterfARB), B(PointParameterfvARB), B(PointParameterfEXT),
    B(PointParameterfvEXT), B(SecondaryColor3bEXT), B(SecondaryColor3bvEXT), B(SecondaryColor3dEXT),
    B(SecondaryColor3dvEXT), B(SecondaryColor3fEXT), B(SecondaryColor3fvEXT), B(SecondaryColor3iEXT),
    B(SecondaryColor3ivEXT), B(SecondaryColor3sEXT), B(SecondaryColor3svEXT), B(SecondaryColor3ubEXT),
    B(SecondaryColor3ubvEXT), B(SecondaryColor3uiEXT), B(SecondaryColor3uivEXT), B(SecondaryColor3usEXT),
    B(SecondaryColor3usvEXT), B(SecondaryColorPointerEXT), B(WindowPos2dARB), B(WindowPos2dvARB), B(WindowPos2fARB),
    B(WindowPos2fvARB), B(WindowPos2iARB), B(WindowPos2ivARB), B(WindowPos2sARB), B(WindowPos2svARB), B(WindowPos3dARB),
    B(WindowPos3dvARB), B(WindowPos3fARB), B(WindowPos3fvARB), B(WindowPos3iARB), B(WindowPos3ivARB), B(WindowPos3sARB),
    B(WindowPos3svARB),
    /* GL_EXT_paletted_texture's (docs/history/plans/paletted.md S7): NULL while its row is not in force */
    B(ColorTableEXT), B(ColorSubTableEXT), B(GetColorTableEXT), B(GetColorTableParameterivEXT),
    B(GetColorTableParameterfvEXT),
};
#undef B

int gls_bind_ext(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx)
{
    unsigned i;
    int missing = 0;
    for (i = 0; i < sizeof xnames / sizeof xnames[0]; i++) {
        gl_proc f = proc(ctx, xnames[i].name);
        if (!f) missing++;
        *(gl_proc *)((char *)&e->ext + xnames[i].off) = f;
    }
    for (i = 0; i < sizeof vnames / sizeof vnames[0]; i++)
        *(gl_proc *)((char *)&e->gl + vnames[i].off) = proc(ctx, vnames[i].name);
    return missing;
}

/* ------------------------------------------------------------ the model */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* the byte glReadPixels gives for a stored component: the n-bit value to
 * [0, 1], rounded to 8 bits (4.3.2) */
static int expand(int q, int bits)
{
    int max = (1 << bits) - 1;
    return (q * 255 * 2 + max) / (2 * max);
}

/* colour c of a draw stored in `bits` bits and read back as a byte: the
 * ROP rounds 255 c and keeps the top bits (docs/hw/3d.md); no channel
 * (alpha of R5G6B5) reads 1 */
static int qdraw(double c, int bits)
{
    int k = clampi((int)(c * 255.0 + 0.5), 0, 255);
    if (bits == 0) return 255;
    if (bits >= 8) return k;
    return expand(k >> (8 - bits), bits);
}

static int bits_of(const struct gls *e, int ch)
{
    return ch == 0 ? e->rbits : ch == 1 ? e->gbits : ch == 2 ? e->bbits : e->abits;
}

static void m_set(struct gls *e, int x, int y, const double c[4], int how)
{
    int i, k, s;
    if (x < 0 || y < 0 || x >= e->w || y >= e->h) return;
    i = y * e->w + x;
    care[i] = (unsigned char)how;
    for (k = 0; k < 4; k++) want[i * 4 + k] = (GLubyte)qdraw(c[k], bits_of(e, k));
    if (ms_n > 1) {                     /* every sample */
        for (s = 0; s < ms_n; s++)
            for (k = 0; k < 4; k++) wsm[(i * NV50_MS_MAX + s) * 4 + k] = want[i * 4 + k];
        split[i] = 0;
    }
}

static void m_dc(struct gls *e, int x, int y)
{
    if (x < 0 || y < 0 || x >= e->w || y >= e->h) return;
    care[y * e->w + x] = 0;
}

/* forced FSAA: a primitive over pixel (x, y) whose sample s lies d[s]
 * from its edges (positive inside) gives the samples inside colour c;
 * the pixel is not judged when a sample lies within EDGE of an edge (the
 * fill rule) or it was not judged before and the primitive leaves samples
 * of it as they were. The pixel's colour is the mean of its samples. */
static void m_cover(struct gls *e, int x, int y, const double *d, const double c[4], int how)
{
    int s, k, n = 0, i;
    if (x < 0 || y < 0 || x >= e->w || y >= e->h) return;
    for (s = 0; s < ms_n; s++) {
        if (d[s] > EDGE) n++;
        else if (d[s] > -EDGE) {
            m_dc(e, x, y);
            return;
        }
    }
    if (!n) return;
    if (n == ms_n) {
        m_set(e, x, y, c, how);
        return;
    }
    i = y * e->w + x;
    if (!care[i]) return;
    if (how > care[i]) care[i] = (unsigned char)how;
    for (s = 0; s < ms_n; s++)
        if (d[s] > EDGE)
            for (k = 0; k < 4; k++) wsm[(i * NV50_MS_MAX + s) * 4 + k] = (GLubyte)qdraw(c[k], bits_of(e, k));
    split[i] = 0;
    for (k = 0; k < 4; k++) {
        unsigned sum = 0;
        for (s = 0; s < ms_n; s++) {
            sum += wsm[(i * NV50_MS_MAX + s) * 4 + k];
            if (wsm[(i * NV50_MS_MAX + s) * 4 + k] != wsm[i * NV50_MS_MAX * 4 + k]) split[i] = 1;
        }
        want[i * 4 + k] = (GLubyte)((sum + (unsigned)ms_n / 2) / (unsigned)ms_n);
    }
}

static void m_fill(struct gls *e, const double c[4])
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) m_set(e, x, y, c, 1);
}

/* a GL window-coordinate rectangle whose edges lie off the pixel centres:
 * the pixels with centres inside */
static void m_rect(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double cx = x + 0.5, cy = y + 0.5;
            double d = cx - x0;
            if (ms_n > 1) {             /* forced FSAA: each sample */
                double ds[NV50_MS_MAX];
                int s;
                for (s = 0; s < ms_n; s++) {
                    double sx = x + ms_off[s][0], sy = y + ms_off[s][1], v = sx - x0;
                    if (x1 - sx < v) v = x1 - sx;
                    if (sy - y0 < v) v = sy - y0;
                    if (y1 - sy < v) v = y1 - sy;
                    ds[s] = v;
                }
                m_cover(e, x, y, ds, c, 1);
                continue;
            }
            if (x1 - cx < d) d = x1 - cx;
            if (cy - y0 < d) d = cy - y0;
            if (y1 - cy < d) d = y1 - cy;
            if (d > EDGE) m_set(e, x, y, c, 1);
            else if (d > -EDGE) m_dc(e, x, y);
        }
}

/* a triangle (3.5.1): pixels whose centre is inside, colour flat (`flat`
 * not NULL) or interpolated perspective-correctly by the clip w's */
static void m_tri(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c, const double *flat)
{
    double area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    double la, lb, lc;
    int x, y, k;
    if (area == 0.0) return;
    la = (b->x - c->x) * (b->x - c->x) + (b->y - c->y) * (b->y - c->y);
    lb = (c->x - a->x) * (c->x - a->x) + (c->y - a->y) * (c->y - a->y);
    lc = (a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y);
    {   /* square roots without libm: Newton */
        double *l[3];
        int i, n;
        l[0] = &la; l[1] = &lb; l[2] = &lc;
        for (i = 0; i < 3; i++) {
            double v = *l[i], s = v > 1 ? v : 1;
            for (n = 0; n < 60; n++) s = 0.5 * (s + v / s);
            *l[i] = s;
        }
    }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double px = x + 0.5, py = y + 0.5;
            /* signed areas of the sub-triangles, positive inside */
            double wa = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            double wb = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            double wc = 1.0 - wa - wb;
            /* distances in pixels: barycentric * twice the area / the opposite edge */
            double da = wa * (area < 0 ? -area : area) / la, db = wb * (area < 0 ? -area : area) / lb;
            double dc = wc * (area < 0 ? -area : area) / lc, d = da;
            if (db < d) d = db;
            if (dc < d) d = dc;
            if (ms_n > 1) {
                /* forced FSAA: coverage at each sample, the colour where a
                 * single fragment is shaded: the pixel's centre (no
                 * centroid), interpolated there even outside */
                double ds[NV50_MS_MAX], col[4], A = area < 0 ? -area : area;
                int s;
                for (s = 0; s < ms_n; s++) {
                    double qx = x + ms_off[s][0], qy = y + ms_off[s][1];
                    double sa = ((b->x - qx) * (c->y - qy) - (c->x - qx) * (b->y - qy)) / area;
                    double sb = ((c->x - qx) * (a->y - qy) - (a->x - qx) * (c->y - qy)) / area;
                    double sc = 1.0 - sa - sb, v = sa * A / la;
                    if (sb * A / lb < v) v = sb * A / lb;
                    if (sc * A / lc < v) v = sc * A / lc;
                    ds[s] = v;
                }
                if (flat) {
                    for (k = 0; k < 4; k++) col[k] = flat[k];
                } else {
                    double ia = wa / a->w, ib = wb / b->w, ic = wc / c->w, sum = ia + ib + ic;
                    for (k = 0; k < 4; k++) col[k] = (ia * a->c[k] + ib * b->c[k] + ic * c->c[k]) / sum;
                }
                m_cover(e, x, y, ds, col, flat ? 1 : 2);
                continue;
            }
            if (d > EDGE) {
                double col[4];
                if (flat) {
                    for (k = 0; k < 4; k++) col[k] = flat[k];
                    m_set(e, x, y, col, 1);
                } else {
                    double ia = wa / a->w, ib = wb / b->w, ic = wc / c->w, s = ia + ib + ic;
                    for (k = 0; k < 4; k++) col[k] = (ia * a->c[k] + ib * b->c[k] + ic * c->c[k]) / s;
                    m_set(e, x, y, col, 2);
                }
            } else if (d > -EDGE) {
                m_dc(e, x, y);
            }
        }
}

/* the pixels of a triangle (and those near its edges) not judged: where
 * the model cannot tell which way the card goes */
static void m_tri_dc(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c)
{
    double area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    int x, y;
    if (area == 0.0) return;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double px = x + 0.5, py = y + 0.5;
            double wa = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            double wb = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            double wc = 1.0 - wa - wb;
            if (wa > -0.05 && wb > -0.05 && wc > -0.05) m_dc(e, x, y);
        }
}

/* GL window coordinates of object vertex v under mvp (column-major) and
 * viewport vp (2.10) */
static void project(const double *mvp, const double *vp, const double *v, struct mv *o)
{
    double cl[4];
    int r;
    for (r = 0; r < 4; r++) cl[r] = mvp[r] * v[0] + mvp[4 + r] * v[1] + mvp[8 + r] * v[2] + mvp[12 + r] * v[3];
    o->w = cl[3];
    o->x = vp[0] + (cl[0] / cl[3] + 1.0) * vp[2] * 0.5;
    o->y = vp[1] + (cl[1] / cl[3] + 1.0) * vp[3] * 0.5;
    o->z = cl[2] / cl[3];
}

static void mat_mul(double *r, const double *a, const double *b)
{
    double t[16];
    int i, j, k;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double s = 0;
            for (k = 0; k < 4; k++) s += a[k * 4 + i] * b[j * 4 + k];
            t[j * 4 + i] = s;
        }
    for (i = 0; i < 16; i++) r[i] = t[i];
}

static void mat_id(double *m)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = (i % 5) == 0 ? 1.0 : 0.0;
}

/* glOrtho's matrix (2.10.2) */
static void mat_ortho(double *m, double l, double r, double b, double t, double n, double f)
{
    mat_id(m);
    m[0] = 2 / (r - l);
    m[5] = 2 / (t - b);
    m[10] = -2 / (f - n);
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[14] = -(f + n) / (f - n);
}

/* "x,y=RRGGBBAA/RRGGBBAA" of pixel i */
static void describe(char *o, unsigned size, int x, int y, int i)
{
    static const char hex[] = "0123456789abcdef";
    unsigned n = 0;
    int k;
    put_u(o, size, &n, (unsigned)x, 10);
    put(o, size, &n, ',');
    put_u(o, size, &n, (unsigned)y, 10);
    put(o, size, &n, '=');
    for (k = 0; k < 8; k++) {
        GLubyte v = k < 4 ? got[i * 4 + k] : want[i * 4 + k - 4];
        if (k == 4) put(o, size, &n, '/');
        put(o, size, &n, hex[v >> 4]);
        put(o, size, &n, hex[v & 15]);
    }
    o[n < size ? n : size - 1] = 0;
}

/* is pixel i what the model says (within its tolerance: 1 exact, 2 an
 * interpolated or computed colour, 3 a texel of a format GL may store in
 * 4 bits a component) */
static int pixel_ok(const struct gls *e, int i)
{
    int k;
    for (k = 0; k < 4; k++) {
        int d = (int)got[i * 4 + k] - (int)want[i * 4 + k], b = bits_of(e, k);
        int t = care[i] == 2 ? (b && b < 8 ? 255 / ((1 << b) - 1) + 2 : 2) : care[i] == 3 ? 19 : 0;
        /* forced FSAA, an edge: the resolve's box mean rounds once (8x
         * twice), and at fewer than 8 bits into the stored bits again */
        if (ms_n > 1 && split[i]) {
            int ts = b && b < 8 ? 255 / ((1 << b) - 1) + 2 : 2;
            if (care[i] == 2) ts += t;
            if (ts > t) t = ts;
        }
        if (d < -t || d > t) return 0;
    }
    return 1;
}

static void read_all(struct gls *e)
{
    int k;
    for (k = 0; k < e->w * e->h * 4; k++) got[k] = 0xcd;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, got);
}

/* read back the whole drawable and compare with the model */
static int check(struct gls *e, const char *what)
{
    int x, y, judged = 0, wrong = 0;
    char first[3][48];
    first[0][0] = first[1][0] = first[2][0] = 0;
    read_all(e);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int i = y * e->w + x;
            if (!care[i]) continue;
            judged++;
            if (pixel_ok(e, i)) continue;
            if (wrong < 3) describe(first[wrong], sizeof first[0], x, y, i);
            wrong++;
        }
    if (!wrong) {
        say(e, 1, what, "%d pixels judged", judged);
        return 1;
    }
    say(e, 0, what, "%d of %d pixels wrong (x,y=got/want RGBA): %s %s %s", wrong, judged, first[0], first[1], first[2]);
    /* a map of the lowest rows, row 0 last as on the screen: . right, X wrong, blank not judged */
    if (e->w <= 96) {
        int top = e->h > 24 ? 24 : e->h;
        for (y = top - 1; y >= 0; y--) {
            char row[GLS_MAX_W + 1];
            for (x = 0; x < e->w; x++) {
                int i = y * e->w + x;
                row[x] = !care[i] ? ' ' : pixel_ok(e, i) ? '.' : 'X';
            }
            row[e->w] = 0;
            note(e, "  %s", row);
        }
    }
    return 0;
}

/* the GL error must be `want` (and is cleared) */
static void expect_error(struct gls *e, GLenum wanted, const char *what)
{
    GLenum err = e->gl.GetError();
    while (e->gl.GetError() != GL_NO_ERROR) { }
    say(e, err == wanted, what, "glGetError %x, want %x", err, wanted);
}

/* ------------------------------------------------------------ state */

/* GL's initial state as far as the scenes use it, an orthographic
 * projection with window coordinates as object coordinates, and dithering
 * off (scenes that judge exact colours; basic/dither turns it on) */
static void cmb_reset(struct gls *e);
static void pkg_resets(struct gls *e);

static void reset(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Viewport(0, 0, e->w, e->h);
    g->DepthRange(0.0, 1.0);
    g->Scissor(0, 0, e->w, e->h);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->LoadIdentity();
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_CULL_FACE);
    g->Disable(GL_DEPTH_TEST);
    g->Disable(GL_STENCIL_TEST);
    g->Disable(GL_ALPHA_TEST);
    g->Disable(GL_BLEND);
    g->Disable(GL_POLYGON_OFFSET_FILL);
    g->Disable(GL_DITHER);
    g->ShadeModel(GL_SMOOTH);
    g->FrontFace(GL_CCW);
    g->CullFace(GL_BACK);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    g->PolygonOffset(0.0f, 0.0f);
    g->DepthFunc(GL_LESS);
    g->DepthMask(GL_TRUE);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilFunc(GL_ALWAYS, 0, ~0u);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->StencilMask(~0u);
    g->AlphaFunc(GL_ALWAYS, 0.0f);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    g->ClearDepth(1.0);
    g->ClearStencil(0);
    g->Color4ub(255, 255, 255, 255);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    /* G8: the arrays off, the clip planes off, unit 1 as unit 0, no lock */
    {
        int k;
        g->DisableClientState(GL_VERTEX_ARRAY);
        g->DisableClientState(GL_COLOR_ARRAY);
        g->DisableClientState(GL_NORMAL_ARRAY);
        g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
        for (k = 0; k < 6; k++) g->Disable(GL_CLIP_PLANE0 + (GLenum)k);
        if (e->ext.ActiveTextureARB) {
            e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
            g->Disable(GL_TEXTURE_2D);
            g->BindTexture(GL_TEXTURE_2D, 0);
            g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
            e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        }
        if (e->ext.ClientActiveTextureARB) {
            e->ext.ClientActiveTextureARB(GL_TEXTURE1_ARB);
            g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
            e->ext.ClientActiveTextureARB(GL_TEXTURE0_ARB);
        }
        if (e->ext.UnlockArraysEXT) e->ext.UnlockArraysEXT();   /* an error when nothing is locked: cleared below */
        /* G10: fog off at table 6.8's values, GL_NV_fog_distance's
         * default (an error without the extension: cleared below) */
        g->Disable(GL_FOG);
        g->Fogi(GL_FOG_MODE, GL_EXP);
        g->Fogf(GL_FOG_DENSITY, 1.0f);
        g->Fogf(GL_FOG_START, 0.0f);
        g->Fogf(GL_FOG_END, 1.0f);
        {
            static const GLfloat zero[4] = { 0, 0, 0, 0 };
            g->Fogfv(GL_FOG_COLOR, zero);
        }
        g->Hint(GL_FOG_HINT, GL_DONT_CARE);
        g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
        /* G18: no LOD bias on either unit and the combine state as it is at
         * first (errors without the extensions) */
        if (e->ext.ActiveTextureARB) {
            e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
            g->TexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
            cmb_reset(e);
            e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        }
        g->TexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
        cmb_reset(e);
        g->TexCoord4f(0.0f, 0.0f, 0.0f, 1.0f);
        if (e->ext.MultiTexCoord2fARB) e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 0.0f, 0.0f);
    }
    /* G21: lighting off at tables 6.9-6.11's values (the modelview is the
     * identity here: the positions are as given) */
    {
        static const GLfloat zero[4] = { 0, 0, 0, 1 }, one[4] = { 1, 1, 1, 1 }, pos[4] = { 0, 0, 1, 0 },
                             dir[3] = { 0, 0, -1 }, amb[4] = { 0.2f, 0.2f, 0.2f, 1 }, dif[4] = { 0.8f, 0.8f, 0.8f, 1 };
        int k;
        g->Disable(GL_LIGHTING);
        g->Disable(GL_NORMALIZE);
        g->Disable(GL_COLOR_MATERIAL);
        for (k = 0; k < 8; k++) {
            GLenum li = GL_LIGHT0 + (GLenum)k;
            g->Disable(li);
            g->Lightfv(li, GL_AMBIENT, zero);
            g->Lightfv(li, GL_DIFFUSE, k ? zero : one);
            g->Lightfv(li, GL_SPECULAR, k ? zero : one);
            g->Lightfv(li, GL_POSITION, pos);
            g->Lightfv(li, GL_SPOT_DIRECTION, dir);
            g->Lightf(li, GL_SPOT_EXPONENT, 0.0f);
            g->Lightf(li, GL_SPOT_CUTOFF, 180.0f);
            g->Lightf(li, GL_CONSTANT_ATTENUATION, 1.0f);
            g->Lightf(li, GL_LINEAR_ATTENUATION, 0.0f);
            g->Lightf(li, GL_QUADRATIC_ATTENUATION, 0.0f);
        }
        g->ColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
        g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, amb);
        g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
        g->Materialfv(GL_FRONT_AND_BACK, GL_SPECULAR, zero);
        g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, zero);
        g->Materialf(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);
        g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
        g->LightModeli(GL_LIGHT_MODEL_LOCAL_VIEWER, 0);
        g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
        g->Normal3f(0.0f, 0.0f, 1.0f);
    }
    /* G21: each unit's coordinate generation off at table 6.14's values,
     * its texture matrix the identity, its cube map off and unbound (an
     * error without GL_ARB_texture_cube_map: cleared below) */
    {
        static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
        int u, k, nu = e->ext.ActiveTextureARB ? 2 : 1;
        for (u = 0; u < nu; u++) {
            if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB + (GLenum)u);
            for (k = 0; k < 4; k++) {
                GLfloat p[4] = { 0, 0, 0, 0 };
                if (k < 2) p[k] = 1;
                g->Disable(GL_TEXTURE_GEN_S + (GLenum)k);
                g->TexGeni(coords[k], GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
                g->TexGenfv(coords[k], GL_OBJECT_PLANE, p);
                g->TexGenfv(coords[k], GL_EYE_PLANE, p);
            }
            g->MatrixMode(GL_TEXTURE);
            {   /* the stack back to one matrix (an earlier scene may have pushed) */
                GLint depth = 1;
                g->GetIntegerv(GL_TEXTURE_STACK_DEPTH, &depth);
                while (depth-- > 1) g->PopMatrix();
            }
            g->LoadIdentity();
            g->MatrixMode(GL_MODELVIEW);
            g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
            g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 0);
        }
        if (e->ext.ActiveTextureARB) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    pkg_resets(e);                      /* the state the packages' scenes change (scenes_int.h) */
    while (g->GetError() != GL_NO_ERROR) { }
}

/* the palette (see the top): k * 32 for k < 5, and 255 */
static const unsigned char pal[6] = { 0, 32, 64, 96, 128, 255 };

static void colour_of(int i, double c[4], GLubyte b[4])
{
    /* i -> a distinct RGB of the palette, opaque */
    int r = pal[(i * 5 + 1) % 6], gg = pal[(i * 2 + 3) % 6], bb = pal[(i + 4) % 6];
    if (r == gg && gg == bb) bb = pal[(i + 5) % 6];
    b[0] = (GLubyte)r; b[1] = (GLubyte)gg; b[2] = (GLubyte)bb; b[3] = 255;
    c[0] = r / 255.0; c[1] = gg / 255.0; c[2] = bb / 255.0; c[3] = 1.0;
}

static void clear_to(struct gls *e, int r, int g, int b, int a)
{
    double c[4];
    c[0] = r / 255.0; c[1] = g / 255.0; c[2] = b / 255.0; c[3] = a / 255.0;
    e->gl.ClearColor((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
    e->gl.Clear(GL_COLOR_BUFFER_BIT);
    m_fill(e, c);
}

/* ------------------------------------------------------------ helpers for drawing */

static void vtx(struct gls *e, double x, double y)
{
    e->gl.Vertex2f((GLfloat)x, (GLfloat)y);
}

static void col(struct gls *e, const GLubyte b[4])
{
    e->gl.Color4ub(b[0], b[1], b[2], b[3]);
}

/* a model vertex at GL window position (x, y) with colour c (w = 1: the
 * scenes' orthographic projection maps object to window coordinates) */
static struct mv wv(double x, double y, const double *c)
{
    struct mv v;
    int k;
    v.x = x;
    v.y = y;
    v.z = 0;
    v.w = 1;
    for (k = 0; k < 4; k++) v.c[k] = c ? c[k] : 1.0;
    return v;
}

/* the triangles a polygon primitive is made of, each with its vertices in
 * the order that decides its facing (2.6.1, 2.13.1: every second triangle
 * of a strip reversed) and GL's provoking vertex (table 2.2) */
static unsigned decompose(GLenum prim, unsigned n, unsigned tri[][3], unsigned *prov)
{
    unsigned k, t = 0;
    switch (prim) {
    case GL_TRIANGLES:
        for (k = 0; k + 2 < n; k += 3, t++) { tri[t][0] = k; tri[t][1] = k + 1; tri[t][2] = k + 2; prov[t] = k + 2; }
        break;
    case GL_TRIANGLE_STRIP:
        for (k = 0; k + 2 < n; k++, t++) {
            tri[t][0] = (k & 1) ? k + 1 : k;
            tri[t][1] = (k & 1) ? k : k + 1;
            tri[t][2] = k + 2;
            prov[t] = k + 2;
        }
        break;
    case GL_TRIANGLE_FAN:
        for (k = 1; k + 1 < n; k++, t++) { tri[t][0] = 0; tri[t][1] = k; tri[t][2] = k + 1; prov[t] = k + 1; }
        break;
    case GL_QUADS:
        for (k = 0; k + 3 < n; k += 4) {
            tri[t][0] = k; tri[t][1] = k + 1; tri[t][2] = k + 2; prov[t++] = k + 3;
            tri[t][0] = k; tri[t][1] = k + 2; tri[t][2] = k + 3; prov[t++] = k + 3;
        }
        break;
    case GL_QUAD_STRIP:                 /* quad k: vertices 2k, 2k+1, 2k+3, 2k+2 around; provoking 2k+3 */
        for (k = 0; 2 * k + 3 < n; k++) {
            tri[t][0] = 2 * k; tri[t][1] = 2 * k + 1; tri[t][2] = 2 * k + 3; prov[t++] = 2 * k + 3;
            tri[t][0] = 2 * k; tri[t][1] = 2 * k + 3; tri[t][2] = 2 * k + 2; prov[t++] = 2 * k + 3;
        }
        break;
    case GL_POLYGON:                    /* provoking: the first vertex */
        for (k = 1; k + 1 < n; k++, t++) { tri[t][0] = 0; tri[t][1] = k; tri[t][2] = k + 1; prov[t] = 0; }
        break;
    }
    return t;
}

static const char *prim_name(GLenum p)
{
    static const char *const n[10] = { "POINTS", "LINES", "LINE_LOOP", "LINE_STRIP", "TRIANGLES", "TRIANGLE_STRIP",
                                       "TRIANGLE_FAN", "QUADS", "QUAD_STRIP", "POLYGON" };
    return p < 10 ? n[p] : "?";
}

/* the six polygon primitives, each in a cell of the drawable: vertices in
 * cell coordinates (a 20 x 16 cell; off the pixel grid) */
struct pshape { GLenum prim; unsigned n; double v[10][2]; };
static const struct pshape shapes[6] = {
    { GL_TRIANGLES, 6, { { 1.2, 1.3 }, { 9.7, 2.1 }, { 4.1, 13.6 }, { 11.3, 3.2 }, { 18.6, 1.4 }, { 17.2, 14.7 } } },
    { GL_TRIANGLE_STRIP, 6, { { 1.3, 1.2 }, { 1.7, 14.6 }, { 7.2, 2.3 }, { 8.1, 13.4 }, { 18.4, 1.7 }, { 17.6, 14.3 } } },
    { GL_TRIANGLE_FAN, 6, { { 10.2, 8.3 }, { 1.4, 1.6 }, { 18.7, 1.2 }, { 18.3, 14.6 }, { 9.6, 15.2 }, { 1.2, 13.7 } } },
    { GL_QUADS, 8, { { 1.2, 1.4 }, { 8.6, 1.3 }, { 8.3, 14.2 }, { 1.6, 13.7 }, { 10.7, 3.3 }, { 18.6, 1.2 },
                     { 17.4, 14.6 }, { 11.3, 12.2 } } },
    { GL_QUAD_STRIP, 8, { { 1.3, 1.2 }, { 1.6, 14.7 }, { 6.4, 2.3 }, { 7.1, 13.6 }, { 12.6, 1.6 }, { 13.2, 14.4 },
                          { 18.7, 2.4 }, { 18.2, 13.3 } } },
    { GL_POLYGON, 5, { { 3.2, 1.3 }, { 16.6, 1.7 }, { 18.7, 9.4 }, { 10.4, 15.3 }, { 1.3, 10.2 } } },
};

/* the origin of cell k of a grid of 20 x 16 cells, from the lower left */
static void cell(const struct gls *e, unsigned k, double *x, double *y)
{
    unsigned per = (unsigned)e->w / 20;
    if (!per) per = 1;
    *x = (k % per) * 20.0;
    *y = (k / per) * 16.0;
}

/* ------------------------------------------------------------ basic */

/* A new drawable before anything is cleared or drawn in it (G10): colour
 * 0, depth 1, stencil 0, the values gl/ clears new buffers to (gl/fb.c
 * fb_init). GL leaves them undefined; but a Z32_FLOAT buffer's stale VRAM
 * holds depths below 0 and NaNs, which fail even window depth 0 under
 * GL_LEQUAL, and Return to Castle Wolfenstein draws its cinematics'
 * letterbox bars so on a depth buffer it never clears. Then such a quad
 * draws everywhere. Judged only as the first scene on its drawable (the
 * table's first: gl-gpu's and gltest's configurations each make one). */
static void s_fresh(struct gls *e)
{
    static GLfloat zb[GLS_MAX_W * GLS_MAX_H];
    static GLubyte sb[GLS_MAX_W * GLS_MAX_H];
    const struct gls_gl *g = &e->gl;
    double c[4];
    int i, n = e->w * e->h, wrong;
    if (e->ran) {
        note(e, "basic/fresh: not the first scene on this drawable: nothing to judge");
        return;
    }
    c[0] = c[1] = c[2] = c[3] = 0.0;
    m_fill(e, c);
    check(e, "colour 0 at first");
    if (e->dbits) {
        for (i = 0; i < n; i++) zb[i] = -7.0f;
        g->PixelStorei(GL_PACK_ALIGNMENT, 4);
        g->ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, zb);
        for (wrong = i = 0; i < n; i++) if (zb[i] != 1.0f) wrong++;
        say(e, wrong == 0, "depth 1 at first", "%d depths, %d not 1", n, wrong);
    }
    if (e->sbits) {
        for (i = 0; i < n; i++) sb[i] = 0xcd;
        g->PixelStorei(GL_PACK_ALIGNMENT, 1);
        g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sb);
        for (wrong = i = 0; i < n; i++) if (sb[i] != 0) wrong++;
        say(e, wrong == 0, "stencil 0 at first", "%d indices, %d not 0", n, wrong);
    }
    if (e->dbits) {
        /* the letterbox bar: window depth 0 (object z 1 under reset's
         * glOrtho(..., -1, 1)), GL_LEQUAL, no depth writes */
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_LEQUAL);
        g->DepthMask(GL_FALSE);
        g->Color4ub(255, 255, 255, 255);
        g->Begin(GL_QUADS);
        g->Vertex3f(0.0f, 0.0f, 1.0f);
        g->Vertex3f((GLfloat)e->w, 0.0f, 1.0f);
        g->Vertex3f((GLfloat)e->w, (GLfloat)e->h, 1.0f);
        g->Vertex3f(0.0f, (GLfloat)e->h, 1.0f);
        g->End();
        c[0] = c[1] = c[2] = c[3] = 1.0;
        m_fill(e, c);
        check(e, "a quad at window depth 0 under GL_LEQUAL, never cleared");
    }
}

static void s_clear(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 32, 64, 128, 255);
    check(e, "colour");
    clear_to(e, 255, 0, 96, 32);
    check(e, "second colour");
    /* the colour mask on a clear (4.2.3): red and blue only */
    g->ColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    g->ClearColor(64 / 255.0f, 1.0f, 128 / 255.0f, 0.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    c[0] = 64 / 255.0; c[1] = 0.0; c[2] = 128 / 255.0; c[3] = 32 / 255.0;
    m_fill(e, c);
    check(e, "colour mask red, blue");
}

static void s_clear_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(5, 3, 20, 10);
    g->ClearColor(1.0f, 128 / 255.0f, 0.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    c[0] = 1.0; c[1] = 128 / 255.0; c[2] = 0.0; c[3] = 1.0;
    m_rect(e, 5, 3, 25, 13, c);
    check(e, "box 5,3 20x10");
    /* a box over the top left corner, partly outside */
    g->Scissor(-4, e->h - 6, 12, 40);
    g->ClearColor(0.0f, 1.0f, 1.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    c[0] = 0.0; c[1] = 1.0; c[2] = 1.0;
    m_rect(e, -4, e->h - 6, 8, e->h + 34, c);
    check(e, "box over the top left corner");
    g->Scissor(9, 9, 0, 5);             /* empty: clears nothing */
    g->ClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    check(e, "empty box");
}

static void s_viewport(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLint vp[4];
    clear_to(e, 0, 0, 64, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Viewport(7, 5, 30, 20);
    g->Color4ub(255, 255, 0, 255);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);  /* NDC's whole square: the viewport exactly */
    c[0] = 1.0; c[1] = 1.0; c[2] = 0.0; c[3] = 1.0;
    m_rect(e, 7, 5, 37, 25, c);
    check(e, "7,5 30x20");
    g->Viewport(-10, e->h - 12, 30, 20);
    g->Color4ub(0, 255, 128, 255);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);
    c[0] = 0.0; c[1] = 1.0; c[2] = 128 / 255.0;
    m_rect(e, -10, e->h - 12, 20, e->h + 8, c);
    check(e, "over the top left corner");
    g->Viewport(0, 0, e->w, e->h);
    g->Color4ub(255, 0, 255, 255);
    g->Rectf(-0.5f, -0.5f, 0.5f, 0.5f);
    c[0] = 1.0; c[1] = 0.0; c[2] = 1.0;
    m_rect(e, e->w * 0.25, e->h * 0.25, e->w * 0.75, e->h * 0.75, c);
    check(e, "the middle half");
    g->Viewport(3, 4, 50, 40);
    g->GetIntegerv(GL_VIEWPORT, vp);
    say(e, vp[0] == 3 && vp[1] == 4 && vp[2] == 50 && vp[3] == 40, "GL_VIEWPORT", "%d %d %d %d", vp[0], vp[1], vp[2], vp[3]);
}

static void s_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 64, 0, 0, 255);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(10, 8, 17, 11);
    g->Color4ub(0, 128, 255, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    c[0] = 0.0; c[1] = 128 / 255.0; c[2] = 1.0; c[3] = 1.0;
    m_rect(e, 10, 8, 27, 19, c);
    check(e, "box 10,8 17x11");
    g->Scissor(0, 0, 0, 0);
    g->Color4ub(255, 255, 255, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    check(e, "empty box");
    g->Disable(GL_SCISSOR_TEST);
    g->Scissor(1, 1, 2, 2);             /* off: no effect */
    g->Color4ub(0, 64, 0, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    c[0] = 0.0; c[1] = 64 / 255.0; c[2] = 0.0;
    m_fill(e, c);
    check(e, "test off");
}

static void s_points(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int pts[8][2] = { { 0, 0 }, { 5, 3 }, { 17, 9 }, { 30, 1 }, { 2, 20 }, { 44, 30 }, { 1, 2 }, { 0, 40 } };
    GLfloat range[2] = { 0, 0 };
    double c[4];
    GLubyte b[4];
    int i;
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_POINTS);
    for (i = 0; i < 8; i++) {
        if (pts[i][0] >= e->w || pts[i][1] >= e->h) continue;
        colour_of(i + 1, c, b);
        col(e, b);
        vtx(e, pts[i][0] + 0.5, pts[i][1] + 0.5);
        m_set(e, pts[i][0], pts[i][1], c, 1);
    }
    g->End();
    /* the top right corner pixel */
    g->Begin(GL_POINTS);
    colour_of(3, c, b);
    col(e, b);
    vtx(e, e->w - 0.5, e->h - 0.5);
    g->End();
    m_set(e, e->w - 1, e->h - 1, c, 1);
    check(e, "at pixel centres");
    g->GetFloatv(GL_POINT_SIZE_RANGE, range);
    say(e, range[0] == 1.0f && range[1] >= 1.0f, "GL_POINT_SIZE_RANGE", "%d..%d", (int)range[0], (int)range[1]);
    if (range[1] != 1.0f) return;       /* wider points: wide/points (scenes_raster.c) */
    /* sizes are clamped to the range (3.3) */
    g->PointSize(4.0f);
    g->Begin(GL_POINTS);
    colour_of(4, c, b);
    col(e, b);
    vtx(e, 25.5, 20.5);
    g->End();
    g->PointSize(1.0f);
    m_set(e, 25, 20, c, 1);
    check(e, "size 4 clamped to 1");
}

/* a segment by the diamond-exit rule (3.4.1) for end points inside their
 * pixels' diamonds (the scenes' lines): the first pixel is drawn, the last
 * is not, and every column (row, for a y-major line) between has the
 * pixel at the line's height at the column's centre. Pixels the line
 * passes within EDGE of a pixel boundary are not judged. */
static void m_line(struct gls *e, double x0, double y0, double x1, double y1, const double *c)
{
    double dx = x1 - x0, dy = y1 - y0;
    int xmajor = (dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy);
    int i0 = (int)(xmajor ? x0 : y0), i1 = (int)(xmajor ? x1 : y1), step = i1 >= i0 ? 1 : -1, i;
    if (ms_n > 1) {
        /* forced FSAA: GL 1.3's multisample rule (3.4.4, ARB_multisample):
         * the samples inside the segment's rectangle of width 1, its ends
         * square at the end points, whatever LINE_SMOOTH says */
        double len = dx * dx + dy * dy, s2 = len > 1 ? len : 1, ux, uy;
        int x, y, n, s;
        for (n = 0; n < 60; n++) s2 = 0.5 * (s2 + len / s2);
        len = s2;
        if (len == 0.0) return;
        ux = dx / len;
        uy = dy / len;
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                double ds[NV50_MS_MAX];
                for (s = 0; s < ms_n; s++) {
                    double qx = x + ms_off[s][0] - x0, qy = y + ms_off[s][1] - y0;
                    double along = qx * ux + qy * uy, across = qx * -uy + qy * ux, v = along;
                    if (len - along < v) v = len - along;
                    if (0.5 - (across < 0 ? -across : across) < v) v = 0.5 - (across < 0 ? -across : across);
                    ds[s] = v;
                }
                m_cover(e, x, y, ds, c, 1);
            }
        return;
    }
    for (i = i0; i != i1; i += step) {
        double o, f;
        int j;
        if (i == i0) {                  /* the start pixel */
            if (xmajor) m_set(e, i, (int)y0, c, 1);
            else m_set(e, (int)x0, i, c, 1);
            continue;
        }
        if (xmajor) o = y0 + (i + 0.5 - x0) / dx * dy;
        else o = x0 + (i + 0.5 - y0) / dy * dx;
        j = (int)o;
        f = o - j;
        if (f < EDGE || f > 1 - EDGE) {
            if (xmajor) { m_dc(e, i, j); m_dc(e, i, j - 1); }
            else { m_dc(e, j, i); m_dc(e, j - 1, i); }
            continue;
        }
        if (xmajor) m_set(e, i, j, c, 1);
        else m_set(e, j, i, c, 1);
    }
}

static void s_lines(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat range[2] = { 0, 0 };
    double c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    /* GL_LINES: a horizontal, a vertical and a shallow one */
    g->Begin(GL_LINES);
    colour_of(1, c, b); col(e, b);
    vtx(e, 4.5, 10.5); vtx(e, 20.5, 10.5);
    m_line(e, 4.5, 10.5, 20.5, 10.5, c);
    colour_of(2, c, b); col(e, b);
    vtx(e, 30.5, 4.5); vtx(e, 30.5, 30.5);
    m_line(e, 30.5, 4.5, 30.5, 30.5, c);
    colour_of(3, c, b); col(e, b);
    vtx(e, 34.5, 2.7); vtx(e, 58.5, 10.3);
    m_line(e, 34.5, 2.7, 58.5, 10.3, c);
    g->End();
    check(e, "GL_LINES");
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_LINE_STRIP);            /* an L: down, then right */
    colour_of(4, c, b); col(e, b);
    vtx(e, 3.5, 30.5); vtx(e, 3.5, 5.5); vtx(e, 25.5, 5.5);
    g->End();
    m_line(e, 3.5, 30.5, 3.5, 5.5, c);
    m_line(e, 3.5, 5.5, 25.5, 5.5, c);
    g->Begin(GL_LINE_LOOP);             /* a rectangle */
    colour_of(5, c, b); col(e, b);
    vtx(e, 32.5, 4.5); vtx(e, 50.5, 4.5); vtx(e, 50.5, 20.5); vtx(e, 32.5, 20.5);
    g->End();
    m_line(e, 32.5, 4.5, 50.5, 4.5, c);
    m_line(e, 50.5, 4.5, 50.5, 20.5, c);
    m_line(e, 50.5, 20.5, 32.5, 20.5, c);
    m_line(e, 32.5, 20.5, 32.5, 4.5, c);
    check(e, "GL_LINE_STRIP, GL_LINE_LOOP");
    g->GetFloatv(GL_LINE_WIDTH_RANGE, range);
    say(e, range[0] == 1.0f && range[1] >= 1.0f, "GL_LINE_WIDTH_RANGE", "%d..%d", (int)range[0], (int)range[1]);
    if (range[1] != 1.0f) return;       /* wider lines: wide/lines (scenes_raster.c) */
    g->LineWidth(3.0f);                 /* clamped to the range (3.4.2) */
    g->Begin(GL_LINES);
    colour_of(6, c, b); col(e, b);
    vtx(e, 8.5, 40.5); vtx(e, 40.5, 40.5);
    g->End();
    g->LineWidth(1.0f);
    if (e->h > 42) m_line(e, 8.5, 40.5, 40.5, 40.5, c);
    check(e, "width 3 clamped to 1");
}

/* each polygon primitive in its cell, one colour each (coverage) */
static void s_polygons(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned s, k, t, nt, tri[16][3], prov[16];
    char what[48];
    for (s = 0; s < 6; s++) {
        const struct pshape *p = &shapes[s];
        double ox, oy, c[4];
        GLubyte b[4];
        struct mv v[10];
        clear_to(e, 0, 0, 0, 255);
        cell(e, s, &ox, &oy);
        colour_of(s + 2, c, b);
        col(e, b);
        g->Begin(p->prim);
        for (k = 0; k < p->n; k++) {
            vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
            v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c);
        }
        g->End();
        nt = decompose(p->prim, p->n, tri, prov);
        for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c);
        {
            unsigned n = 0;
            const char *nm = prim_name(p->prim);
            while (*nm && n < sizeof what - 1) what[n++] = *nm++;
            what[n] = 0;
        }
        check(e, what);
    }
}

/* A flat triangle given in clip coordinates, clipped at the near plane
 * (z >= -w, 2.11) and put into the model in colour c: the clipped polygon
 * (three or four vertices) as a fan */
static void m_tri_near(struct gls *e, const double (*cl)[4], const double *vp, const double *c)
{
    double out[4][4];
    struct mv v[4];
    unsigned i, n = 0, k;
    for (i = 0; i < 3; i++) {
        const double *a = cl[i], *b = cl[(i + 1) % 3];
        double da = a[2] + a[3], db = b[2] + b[3];
        if (da >= 0) { for (k = 0; k < 4; k++) out[n][k] = a[k]; n++; }
        if ((da >= 0) != (db >= 0)) {
            double t = da / (da - db);
            for (k = 0; k < 4; k++) out[n][k] = a[k] + t * (b[k] - a[k]);
            n++;
        }
    }
    if (n < 3) return;
    for (i = 0; i < n; i++) {
        v[i].w = out[i][3];
        v[i].x = vp[0] + (out[i][0] / out[i][3] + 1.0) * vp[2] * 0.5;
        v[i].y = vp[1] + (out[i][1] / out[i][3] + 1.0) * vp[3] * 0.5;
        v[i].z = out[i][2] / out[i][3];
        for (k = 0; k < 4; k++) v[i].c[k] = c[k];
    }
    for (i = 1; i + 1 < n; i++) m_tri(e, &v[0], &v[i], &v[i + 1], c);
}

/* Flat shading of clipped primitives (2.13.7 with 2.11: clipping leaves a
 * flat primitive its provoking vertex's colour): the six polygon
 * primitives with every vertex a colour of its own, enlarged about the
 * drawable's middle until their vertices lie hundreds and then tens of
 * thousands of pixels outside the viewport; then a fan and a strip on a
 * floor under a frustum with vertices behind the eye, as a game's water
 * around the viewer has them (Quake 2's subdivided water in GL_FLAT, Sega
 * Bass Fishing's strips through Direct3D) */
static void s_flat_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double scales[2] = { 40.0, 3000.0 };
    unsigned s, k, t, nt, tri[16][3], prov[16], sc;
    g->ShadeModel(GL_FLAT);
    for (sc = 0; sc < 2; sc++)
        for (s = 0; s < 6; s++) {
            const struct pshape *p = &shapes[s];
            double c[10][4], f = scales[sc];
            GLubyte b[10][4];
            struct mv v[10];
            char what[64];
            clear_to(e, 0, 0, 0, 255);
            g->Begin(p->prim);
            for (k = 0; k < p->n; k++) {
                /* about the cell's (10.3, 8.1), which lies inside every shape */
                double x = e->w * 0.5 + (p->v[k][0] - 10.3) * f, y = e->h * 0.5 + (p->v[k][1] - 8.1) * f;
                colour_of((int)k + 1, c[k], b[k]);
                col(e, b[k]);
                vtx(e, x, y);
                v[k] = wv((double)(GLfloat)x, (double)(GLfloat)y, c[k]);
            }
            g->End();
            nt = decompose(p->prim, p->n, tri, prov);
            for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c[prov[t]]);
            {
                unsigned n = 0;
                const char *nm = prim_name(p->prim), *tail = sc ? " 3000 times the cell" : " 40 times the cell";
                while (*nm && n < sizeof what - 1) what[n++] = *nm++;
                while (*tail && n < sizeof what - 1) what[n++] = *tail++;
                what[n] = 0;
            }
            check(e, what);
        }
    /* a floor at y = -1 under glFrustum, the eye at the origin looking down
     * -z: a fan about a point in front of the eye and a strip along z,
     * both with vertices behind the eye; and the fan once more in one
     * colour after them (the colour the draw before it left must not show) */
    {
        static const double fan[6][3] = { { 0.2, -1, -4 }, { -3, -1, -9 }, { 3, -1, -9 }, { 3, -1, 2 }, { -3, -1, 2 },
                                          { -3, -1, -9 } };
        static const double strip[10][3] = { { -3, -1, -9.5 }, { 3, -1, -9.5 }, { -3, -1, -6 }, { 3, -1, -6 },
                                             { -3, -1, -3 }, { 3, -1, -3 }, { -3, -1, 0.5 }, { 3, -1, 0.5 },
                                             { -3, -1, 3 }, { 3, -1, 3 } };
        double pm[16], vp[4], l = -1, r = 1, bo = -0.75, tp = 0.75, n = 1.5, fa = 10;
        int i, pass;
        for (i = 0; i < 16; i++) pm[i] = 0;
        pm[0] = 2 * n / (r - l);
        pm[5] = 2 * n / (tp - bo);
        pm[8] = (r + l) / (r - l);
        pm[9] = (tp + bo) / (tp - bo);
        pm[10] = -(fa + n) / (fa - n);
        pm[11] = -1;
        pm[14] = -2 * fa * n / (fa - n);
        vp[0] = 0; vp[1] = 0; vp[2] = e->w; vp[3] = e->h;
        g->MatrixMode(GL_PROJECTION);
        g->LoadIdentity();
        g->Frustum(l, r, bo, tp, n, fa);
        g->MatrixMode(GL_MODELVIEW);
        for (pass = 0; pass < 3; pass++) {
            const double (*ov)[3] = pass == 1 ? strip : fan;
            GLenum prim = pass == 1 ? GL_TRIANGLE_STRIP : GL_TRIANGLE_FAN;
            unsigned nv = pass == 1 ? 10 : 6;
            double c[10][4], cl[10][4];
            GLubyte b[10][4];
            if (pass < 2) clear_to(e, 0, 0, 0, 255);   /* the third over the strip */
            g->Begin(prim);
            for (k = 0; k < nv; k++) {
                int q;
                colour_of(pass == 2 ? 4 : (int)k + 1, c[k], b[k]);
                col(e, b[k]);
                g->Vertex3f((GLfloat)ov[k][0], (GLfloat)ov[k][1], (GLfloat)ov[k][2]);
                for (q = 0; q < 4; q++)
                    cl[k][q] = pm[q] * ov[k][0] + pm[4 + q] * ov[k][1] + pm[8 + q] * ov[k][2] + pm[12 + q];
            }
            g->End();
            nt = decompose(prim, nv, tri, prov);
            for (t = 0; t < nt; t++) {
                double tc[3][4];
                for (k = 0; k < 3; k++) memcpy(tc[k], cl[tri[t][k]], sizeof tc[k]);
                m_tri_near(e, (const double (*)[4])tc, vp, c[prov[t]]);
            }
            check(e, pass == 0 ? "a fan on a floor with vertices behind the eye"
                   : pass == 1 ? "a strip on a floor running behind the eye"
                   : "the fan in one colour over the strip");
        }
    }
}

static void s_smooth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cs[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
    struct mv a, b, c;
    clear_to(e, 0, 0, 0, 255);
    a = wv(2.3, 1.7, cs[0]);
    b = wv(e->w - 3.4, 6.2, cs[1]);
    c = wv(e->w * 0.4 + 0.3, e->h - 2.6, cs[2]);
    g->Begin(GL_TRIANGLES);
    g->Color4f(1, 0, 0, 1); vtx(e, a.x, a.y);
    g->Color4f(0, 1, 0, 1); vtx(e, b.x, b.y);
    g->Color4f(0, 0, 1, 1); vtx(e, c.x, c.y);
    g->End();
    m_tri(e, &a, &b, &c, NULL);
    check(e, "interpolated colours");
}

/* flat shading (2.13.7): every primitive takes the colour of GL's
 * provoking vertex (table 2.2): the last vertex of each line, triangle and
 * quad, the first of a polygon */
static void s_flat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned s, k, t, nt, tri[16][3], prov[16];
    char what[48];
    g->ShadeModel(GL_FLAT);
    for (s = 0; s < 6; s++) {
        const struct pshape *p = &shapes[s];
        double ox, oy, c[10][4];
        GLubyte b[10][4];
        struct mv v[10];
        clear_to(e, 0, 0, 0, 255);
        cell(e, s, &ox, &oy);
        g->Begin(p->prim);
        for (k = 0; k < p->n; k++) {
            colour_of(k + 1, c[k], b[k]);
            col(e, b[k]);
            vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
            v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c[k]);
        }
        g->End();
        nt = decompose(p->prim, p->n, tri, prov);
        for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c[prov[t]]);
        {
            unsigned n = 0;
            const char *nm = prim_name(p->prim);
            while (*nm && n < sizeof what - 1) what[n++] = *nm++;
            what[n] = 0;
        }
        check(e, what);
    }
    /* lines: LINES 2i, LINE_STRIP i+1, LINE_LOOP i+1 and vertex 1 for the closing one */
    {
        double c[5][4];
        GLubyte b[5][4];
        static const double lv[4][2] = { { 6.5, 4.5 }, { 40.5, 4.5 }, { 40.5, 30.5 }, { 6.5, 30.5 } };
        for (k = 0; k < 5; k++) colour_of(k + 1, c[k], b[k]);
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINES);
        col(e, b[0]); vtx(e, lv[0][0], lv[0][1]);
        col(e, b[1]); vtx(e, lv[1][0], lv[1][1]);
        col(e, b[2]); vtx(e, lv[2][0], lv[2][1]);
        col(e, b[3]); vtx(e, lv[3][0], lv[3][1]);
        g->End();
        m_line(e, lv[0][0], lv[0][1], lv[1][0], lv[1][1], c[1]);
        m_line(e, lv[2][0], lv[2][1], lv[3][0], lv[3][1], c[3]);
        check(e, "LINES");
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINE_STRIP);
        for (k = 0; k < 4; k++) { col(e, b[k]); vtx(e, lv[k][0], lv[k][1]); }
        g->End();
        for (k = 0; k < 3; k++) m_line(e, lv[k][0], lv[k][1], lv[k + 1][0], lv[k + 1][1], c[k + 1]);
        check(e, "LINE_STRIP");
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINE_LOOP);
        for (k = 0; k < 4; k++) { col(e, b[k]); vtx(e, lv[k][0], lv[k][1]); }
        g->End();
        for (k = 0; k < 3; k++) m_line(e, lv[k][0], lv[k][1], lv[k + 1][0], lv[k + 1][1], c[k + 1]);
        m_line(e, lv[3][0], lv[3][1], lv[0][0], lv[0][1], c[0]);
        check(e, "LINE_LOOP");
    }
}

/* the facing of a triangle by its window-coordinate area (2.13.1) */
static int is_front(const struct mv *a, const struct mv *b, const struct mv *c, GLenum front_face)
{
    double area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    return (area > 0) == (front_face == GL_CCW);
}

static int culled(int front, GLenum mode)
{
    return mode == GL_FRONT_AND_BACK || (mode == GL_FRONT && front) || (mode == GL_BACK && !front);
}

/* culling after the y flip: a counter-clockwise and a clockwise triangle
 * (in GL's window coordinates) under each front face and cull mode, then
 * the same under a projection that turns y over, then the polygon
 * primitives drawn counter-clockwise */
static void s_cull(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum faces[2] = { GL_CCW, GL_CW }, modes[3] = { GL_BACK, GL_FRONT, GL_FRONT_AND_BACK };
    static const char *const fn[2] = { "CCW", "CW" }, *const mn[3] = { "BACK", "FRONT", "FRONT_AND_BACK" };
    unsigned f, m, flip;
    char what[64];
    g->Enable(GL_CULL_FACE);
    for (flip = 0; flip < 2; flip++)
        for (f = 0; f < 2; f++)
            for (m = 0; m < 3; m++) {
                double c0[4], c1[4];
                GLubyte b0[4], b1[4];
                struct mv ccw[3], cw[3];
                /* object coordinates; under `flip` window y = h - object y */
                static const double tccw[3][2] = { { 3.3, 3.2 }, { 20.6, 4.1 }, { 9.7, 18.6 } };
                static const double tcw[3][2] = { { 26.3, 3.4 }, { 33.2, 18.7 }, { 45.6, 4.2 } };
                unsigned k;
                clear_to(e, 0, 0, 0, 255);
                g->MatrixMode(GL_PROJECTION);
                g->LoadIdentity();
                if (flip) g->Ortho(0.0, e->w, e->h, 0.0, -1.0, 1.0);
                else g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
                g->MatrixMode(GL_MODELVIEW);
                g->FrontFace(faces[f]);
                g->CullFace(modes[m]);
                colour_of(2, c0, b0);
                colour_of(5, c1, b1);
                g->Begin(GL_TRIANGLES);
                col(e, b0);
                for (k = 0; k < 3; k++) {
                    vtx(e, tccw[k][0], tccw[k][1]);
                    ccw[k] = wv(tccw[k][0], flip ? e->h - tccw[k][1] : tccw[k][1], c0);
                }
                col(e, b1);
                for (k = 0; k < 3; k++) {
                    vtx(e, tcw[k][0], tcw[k][1]);
                    cw[k] = wv(tcw[k][0], flip ? e->h - tcw[k][1] : tcw[k][1], c1);
                }
                g->End();
                if (!culled(is_front(&ccw[0], &ccw[1], &ccw[2], faces[f]), modes[m])) m_tri(e, &ccw[0], &ccw[1], &ccw[2], c0);
                if (!culled(is_front(&cw[0], &cw[1], &cw[2], faces[f]), modes[m])) m_tri(e, &cw[0], &cw[1], &cw[2], c1);
                {
                    unsigned n = 0;
                    const char *parts[4];
                    unsigned q;
                    parts[0] = fn[f]; parts[1] = " cull "; parts[2] = mn[m]; parts[3] = flip ? " y turned over" : "";
                    for (q = 0; q < 4; q++) {
                        const char *s = parts[q];
                        while (*s && n < sizeof what - 1) what[n++] = *s++;
                    }
                    what[n] = 0;
                }
                check(e, what);
            }
    reset(e);
    g->Enable(GL_CULL_FACE);
    for (m = 0; m < 2; m++) {           /* the polygon primitives as drawn (counter-clockwise): BACK keeps, FRONT culls */
        unsigned s, k, t, nt, tri[16][3], prov[16];
        clear_to(e, 0, 0, 0, 255);
        g->CullFace(modes[m]);
        for (s = 0; s < 6; s++) {
            const struct pshape *p = &shapes[s];
            double ox, oy, c[4];
            GLubyte b[4];
            struct mv v[10];
            cell(e, s, &ox, &oy);
            if (oy + 16 > e->h) continue;
            colour_of(s + 1, c, b);
            col(e, b);
            g->Begin(p->prim);
            for (k = 0; k < p->n; k++) {
                vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
                v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c);
            }
            g->End();
            nt = decompose(p->prim, p->n, tri, prov);
            for (t = 0; t < nt; t++)
                if (!culled(is_front(&v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], GL_CCW), modes[m]))
                    m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c);
        }
        check(e, m ? "the polygon primitives, cull FRONT" : "the polygon primitives, cull BACK");
    }
}

/* a rectangle whose edges lie close to pixel centres: exactly the pixels
 * whose centres are inside, judged at every pixel */
static void m_rect_exact(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    int x, y;
    if (ms_n > 1) {                     /* forced FSAA: the samples decide, not the centres */
        m_rect(e, x0, y0, x1, y1, c);
        return;
    }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++)
            if (x + 0.5 > x0 && x + 0.5 < x1 && y + 0.5 > y0 && y + 0.5 < y1) m_set(e, x, y, c, 1);
}

/* pixel centres after the y flip: edges 1/100 of a pixel on either side
 * of a centre decide the column and the row; row 0 is the lowest and comes
 * first out of glReadPixels */
static void s_centres(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4], px[4];
    GLint sub = 0;
    clear_to(e, 0, 0, 0, 255);
    colour_of(1, c, b);
    col(e, b);
    g->Rectf(2.49f, 3.49f, 6.51f, 7.51f);    /* columns 2..6, rows 3..7 */
    m_rect_exact(e, 2.49, 3.49, 6.51, 7.51, c);
    colour_of(2, c, b);
    col(e, b);
    g->Rectf(10.51f, 3.51f, 14.49f, 7.49f);  /* columns 11..13, rows 4..6 */
    m_rect_exact(e, 10.51, 3.51, 14.49, 7.49, c);
    colour_of(3, c, b);
    col(e, b);
    g->Rectf(20.01f, (GLfloat)e->h - 2.99f, 21.99f, (GLfloat)e->h - 0.01f);   /* the top rows */
    m_rect_exact(e, 20.01, e->h - 2.99, 21.99, e->h - 0.01, c);
    check(e, "edges 0.01 from centres");
    /* the lowest left pixel is the first glReadPixels gives */
    clear_to(e, 0, 0, 0, 255);
    colour_of(4, c, b);
    col(e, b);
    g->Rectf(0.0f, 0.0f, 1.0f, 1.0f);
    px[0] = px[1] = px[2] = px[3] = 0;
    g->ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    say(e, px[0] == (GLubyte)qdraw(c[0], e->rbits) && px[1] == (GLubyte)qdraw(c[1], e->gbits) &&
           px[2] == (GLubyte)qdraw(c[2], e->bbits), "pixel 0,0 is the lowest left", "%x %x %x", px[0], px[1], px[2]);
    g->ReadPixels(0, e->h - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    say(e, px[0] == 0 && px[1] == 0 && px[2] == 0, "the top left is clear", "%x %x %x", px[0], px[1], px[2]);
    g->GetIntegerv(GL_SUBPIXEL_BITS, &sub);
    say(e, sub >= 4, "GL_SUBPIXEL_BITS", "%d", sub);
}

/* the fill rule (3.5.1): a fragment whose centre lies on an edge two
 * polygons share is produced by exactly one of them. Drawn with additive
 * blending of a quarter, a pixel drawn twice shows half */
static void s_fill(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, twice = 0, holes = 0, once = 0, inside;
    int l = 0, r = 0, b = 0, t = 0;     /* edge pixels of the outline drawn */
    GLfloat q = 64 / 255.0f;
    clear_to(e, 0, 0, 0, 0);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->Color4f(q, q, q, q);
    /* a quad with its corners on pixel centres, cut along a diagonal through
     * the centre of pixel (7, 6) */
    g->Begin(GL_TRIANGLES);
    vtx(e, 2.5, 2.5); vtx(e, 12.5, 2.5); vtx(e, 12.5, 10.5);
    vtx(e, 2.5, 2.5); vtx(e, 12.5, 10.5); vtx(e, 2.5, 10.5);
    g->End();
    /* a fan round the centre of pixel (20, 8), its outer vertices on centres */
    g->Begin(GL_TRIANGLE_FAN);
    vtx(e, 20.5, 8.5);
    vtx(e, 16.5, 4.5); vtx(e, 20.5, 3.5); vtx(e, 24.5, 4.5); vtx(e, 25.5, 8.5);
    vtx(e, 24.5, 12.5); vtx(e, 20.5, 13.5); vtx(e, 16.5, 12.5); vtx(e, 15.5, 8.5); vtx(e, 16.5, 4.5);
    g->End();
    read_all(e);
    if (ms_n > 1) {
        /* forced FSAA: the rule decides per sample; a sample drawn twice
         * lifts its pixel above a quarter, one missed leaves an inside
         * pixel below it; the outline's pixels are blended (their centres'
         * edges cut through the samples) */
        int q8 = qdraw(64 / 255.0, e->gbits), t = e->gbits < 8 ? 255 / ((1 << e->gbits) - 1) + 2 : 2, over = 0;
        for (y = 0; y < 16 && y < e->h; y++)
            for (x = 0; x < 30 && x < e->w; x++) {
                int v = got[(y * e->w + x) * 4 + 1];
                int in_quad = x >= 3 && x <= 11 && y >= 3 && y <= 9;
                int in_fan = (x >= 17 && x <= 23 && y >= 5 && y <= 11) || (x == 20 && (y == 4 || y == 12)) ||
                             (y == 8 && (x == 16 || x == 24));
                if (v > q8 + t) over++;
                if ((in_quad || in_fan) && v < q8 - t) holes++;
                if (v > t && v < q8 - t) once++;
            }
        say(e, over == 0 && holes == 0, "no sample twice, none missing (per sample)",
            "%d pixels above a quarter, %d holes, %d edge pixels blended", over, holes, once);
        return;
    }
    for (y = 0; y < 16 && y < e->h; y++)
        for (x = 0; x < 30 && x < e->w; x++) {
            int v = got[(y * e->w + x) * 4 + 1];        /* green: 6 bits at 16 bpp, 8 at 32 */
            int half = v > 96;
            int any = v > 32;
            /* strictly inside the quad or the fan's octagon (its centre pixel included) */
            int in_quad = x >= 3 && x <= 11 && y >= 3 && y <= 9;
            int in_fan = (x >= 17 && x <= 23 && y >= 5 && y <= 11) || (x == 20 && (y == 4 || y == 12)) ||
                         (y == 8 && (x == 16 || x == 24));
            inside = in_quad || in_fan;
            if (half) twice++;
            if (inside && !any) holes++;
            if (any && !half) once++;
            if (y >= 3 && y <= 9 && any) { if (x == 2) l++; if (x == 12) r++; }
            if (x >= 3 && x <= 11 && any) { if (y == 2) b++; if (y == 10) t++; }
        }
    say(e, twice == 0 && holes == 0, "no pixel twice, none missing", "%d pixels drawn once, %d twice, %d holes",
        once, twice, holes);
    say(e, (l == 7) != (r == 7) && (b == 9) != (t == 9) && (l == 0 || l == 7) && (r == 0 || r == 7) &&
           (b == 0 || b == 9) && (t == 0 || t == 9), "outline edges: one of left/right, one of bottom/top",
        "left %d, right %d, bottom %d, top %d of 7/7/9/9", l, r, b, t);
    note(e, "the edges through pixel centres the rasteriser keeps (GL window coordinates): %s and %s",
         l == 7 ? "left" : r == 7 ? "right" : "?", t == 9 ? "top" : b == 9 ? "bottom" : "?");
}

/* GL_DITHER (4.1.7) at 16 bpp: a colour between two steps lands within one
 * step, and both neighbours occur; at 32 bpp nothing changes */
static void s_dither(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, lo = 255, hi = 0, bad = 0;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_DITHER);
    g->Color4ub(100, 100, 100, 255);
    g->Rectf(0.0f, 0.0f, 16.0f, 16.0f);
    g->Disable(GL_DITHER);
    read_all(e);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            int v = got[(y * e->w + x) * 4];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            if (e->rbits >= 8 ? v != 100 : (v < 100 - 255 / 31 - 1 || v > 100 + 255 / 31 + 1)) bad++;
        }
    if (e->rbits >= 8) {
        say(e, bad == 0, "8 bits: unchanged", "red %d..%d, %d off", lo, hi, bad);
    } else {
        say(e, bad == 0 && lo < hi, "within one step, both neighbours", "red %d..%d, %d off", lo, hi, bad);
    }
}

static int same_prefix(const GLubyte *s, const char *p)
{
    while (*p) if (!s || *s++ != (GLubyte)*p++) return 0;
    return 1;
}

static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const GLubyte *s;
    g->Begin(GL_TRIANGLES);
    g->Begin(GL_TRIANGLES);
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "glBegin inside glBegin");
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "glEnd without glBegin");
    g->Begin(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glBegin(bad)");
    g->Enable(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glEnable(bad)");
    g->Begin(GL_POINTS);
    g->DepthFunc(GL_LESS);
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "state between glBegin and glEnd");
    g->Viewport(0, 0, -1, 4);
    expect_error(e, GL_INVALID_VALUE, "glViewport negative");
    g->Viewport(0, 0, e->w, e->h);
    s = g->GetString(GL_VERSION);
    /* a version this driver may name (caps.c GL_CORE_STR; its form: core12/version) */
    say(e, same_prefix(s, "1.1.0 ") || same_prefix(s, "1.2.1 ") || same_prefix(s, "1.3.0 ") ||
            same_prefix(s, "1.4.0 "), "GL_VERSION", "%s",
        s ? (const char *)s : "(null)");
    s = g->GetString(GL_EXTENSIONS);
    {   /* what caps.c reports (rule 1): names "GL_..." or "WGL_..." one
         * space apart, under 1024 bytes: old games copy it into fixed
         * buffers, of 1024 bytes in Quake III 1.11 and Wolfenstein's
         * multiplayer (docs/history/plans/s3tc-plan.md D4); what each name means
         * is its own scene's */
        unsigned n = 0, ok = s != NULL;
        while (ok && n < 4096 && s[n]) {       /* bounded: not a strlen call (gltest has no C runtime) */
            if (s[n] == 'W' && s[n + 1] == 'G' && s[n + 2] == 'L' && s[n + 3] == '_') n++;
            if (s[n] != 'G' || s[n + 1] != 'L' || s[n + 2] != '_') ok = 0;
            while (ok && s[n] && s[n] != ' ') n++;
            if (ok && s[n] == ' ') n++;
        }
        say(e, ok && n < 1024, "GL_EXTENSIONS", "%u: %s", n, s ? (const char *)s : "(null)");
    }
    s = g->GetString(GL_RENDERER);
    note(e, "GL_RENDERER %s, GL_VENDOR %s", s ? (const char *)s : "(null)",
         g->GetString(GL_VENDOR) ? (const char *)g->GetString(GL_VENDOR) : "(null)");
}

/* ------------------------------------------------------------ xform */

/* draws the triangles tri[] (object coordinates, z per vertex) with the
 * current matrices and puts them into the model with mvp and vp; smooth
 * colours from cs[] (NULL: flat colour c) */
static void draw_model(struct gls *e, const double *mvp, const double *vp, const double (*ov)[3], unsigned n,
                       const double (*cs)[4], const double *c)
{
    const struct gls_gl *g = &e->gl;
    unsigned k;
    struct mv v[3];
    g->Begin(GL_TRIANGLES);
    for (k = 0; k < n; k++) {
        double o[4];
        o[0] = ov[k][0]; o[1] = ov[k][1]; o[2] = ov[k][2]; o[3] = 1;
        if (cs) g->Color4f((GLfloat)cs[k][0], (GLfloat)cs[k][1], (GLfloat)cs[k][2], (GLfloat)cs[k][3]);
        else g->Color4f((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
        g->Vertex3f((GLfloat)o[0], (GLfloat)o[1], (GLfloat)o[2]);
        project(mvp, vp, o, &v[k % 3]);
        {
            unsigned q;
            for (q = 0; q < 4; q++) v[k % 3].c[q] = cs ? cs[k][q] : c[q];
        }
        if (k % 3 == 2) m_tri(e, &v[0], &v[1], &v[2], cs ? NULL : c);
    }
    g->End();
}

static void vp_full(const struct gls *e, double *vp)
{
    vp[0] = 0; vp[1] = 0; vp[2] = e->w; vp[3] = e->h;
}

static void s_ortho(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double q[6][3] = { { -7.3, -3.2, 0 }, { 6.1, -4.1, 0 }, { 2.2, 4.3, 0 },
                                    { -8.7, 1.1, 0.5 }, { -2.4, 4.6, 0.5 }, { -9.1, 4.4, 0.5 } };
    double p[16], vp[4], c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(-10.0, 10.0, -5.0, 5.0, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    mat_ortho(p, -10, 10, -5, 5, -1, 1);
    vp_full(e, vp);
    colour_of(2, c, b);
    draw_model(e, p, vp, q, 6, NULL, c);
    check(e, "glOrtho(-10, 10, -5, 5)");
}

static void s_frustum(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double q[6][3] = { { -1.6, -1.1, -2.0 }, { 1.7, -1.2, -4.5 }, { 1.4, 1.3, -6.0 },
                                    { -1.6, -1.1, -2.0 }, { 1.4, 1.3, -6.0 }, { -1.3, 1.2, -3.0 } };
    static const double cs[6][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 },
                                     { 1, 0, 0, 1 }, { 0, 0, 1, 1 }, { 1, 1, 0, 1 } };
    double p[16], vp[4];
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.5, 10.0);
    g->MatrixMode(GL_MODELVIEW);
    {   /* glFrustum's matrix (2.10.2) */
        double l = -1, r = 1, bo = -0.75, t = 0.75, n = 1.5, f = 10;
        int i;
        for (i = 0; i < 16; i++) p[i] = 0;
        p[0] = 2 * n / (r - l);
        p[5] = 2 * n / (t - bo);
        p[8] = (r + l) / (r - l);
        p[9] = (t + bo) / (t - bo);
        p[10] = -(f + n) / (f - n);
        p[11] = -1;
        p[14] = -2 * f * n / (f - n);
    }
    vp_full(e, vp);
    draw_model(e, p, vp, q, 6, cs, NULL);
    check(e, "glFrustum, colours perspective-correct");
}

/* translate, rotate, scale, load and multiply, against the model's own
 * matrices (rotations by 90 and 45 degrees, exact in the model) */
static void s_transforms(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double tri[3][3] = { { 0, 0, 0 }, { 8, 0, 0 }, { 0, 6, 0 } };
    double proj[16], m[16], t[16], mvp[16], vp[4], c[4];
    GLubyte b[4];
    GLfloat mf[16], back[16];
    int i, ok;
    vp_full(e, vp);
    mat_ortho(proj, 0, e->w, 0, e->h, -1, 1);
    /* translate (20.3, 9.2), rotate 90 about z, scale (1.5, 2): x' = 20.3 - 2y, y' = 9.2 + 1.5x */
    clear_to(e, 0, 0, 0, 255);
    g->Translatef(20.3f, 9.2f, 0.0f);
    g->Rotatef(90.0f, 0.0f, 0.0f, 1.0f);
    g->Scalef(1.5f, 2.0f, 1.0f);
    mat_id(m);
    m[0] = 0; m[1] = 1.5; m[4] = -2; m[5] = 0; m[12] = 20.3; m[13] = 9.2;
    mat_mul(mvp, proj, m);
    colour_of(1, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "translate, rotate 90, scale");
    /* rotate 45 about z after a translation */
    clear_to(e, 0, 0, 0, 255);
    g->LoadIdentity();
    g->Translatef(30.4f, 4.3f, 0.0f);
    g->Rotatef(45.0f, 0.0f, 0.0f, 2.0f);         /* the axis is normalised */
    mat_id(m);
    m[0] = m[5] = 0.70710678118654752;
    m[1] = 0.70710678118654752;
    m[4] = -0.70710678118654752;
    m[12] = 30.4; m[13] = 4.3;
    mat_mul(mvp, proj, m);
    colour_of(3, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "rotate 45 about (0, 0, 2)");
    /* glLoadMatrixf and glMultMatrixf (column-major), and glGetFloatv back */
    clear_to(e, 0, 0, 0, 255);
    mat_id(t);
    t[0] = 2.0; t[5] = 0.5; t[12] = 3.1; t[13] = 2.2;            /* a scale and a translation */
    for (i = 0; i < 16; i++) mf[i] = (GLfloat)t[i];
    g->LoadMatrixf(mf);
    mat_id(m);
    m[4] = 0.5; m[13] = 1.3;                                      /* a shear: x' = x + y/2, y' = y + 1.3 */
    for (i = 0; i < 16; i++) mf[i] = (GLfloat)m[i];
    g->MultMatrixf(mf);
    mat_mul(t, t, m);
    g->GetFloatv(GL_MODELVIEW_MATRIX, back);
    ok = 1;
    for (i = 0; i < 16; i++) if (back[i] != (GLfloat)t[i]) ok = 0;
    say(e, ok, "glGetFloatv(GL_MODELVIEW_MATRIX)", "%s", ok ? "load * mult" : "differs");
    mat_mul(mvp, proj, t);
    colour_of(4, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "glLoadMatrixf * glMultMatrixf");
    g->LoadIdentity();
}

/* the stacks' depths (GL 1.1's minimums, caps.c rows "xform/stacks") and
 * their errors (2.10.2) */
static void s_stacks(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint max[3] = { 0, 0, 0 }, depth = 0;
    double c[4];
    GLubyte b[4];
    int i;
    g->GetIntegerv(GL_MAX_MODELVIEW_STACK_DEPTH, &max[0]);
    g->GetIntegerv(GL_MAX_PROJECTION_STACK_DEPTH, &max[1]);
    g->GetIntegerv(GL_MAX_TEXTURE_STACK_DEPTH, &max[2]);
    say(e, max[0] == 32 && max[1] == 2 && max[2] == 2, "GL_MAX_*_STACK_DEPTH", "%d %d %d", max[0], max[1], max[2]);
    clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < 31; i++) {          /* to depth 32, a pixel to the right each */
        g->PushMatrix();
        g->Translatef(1.0f, 0.0f, 0.0f);
    }
    g->GetIntegerv(GL_MODELVIEW_STACK_DEPTH, &depth);
    expect_error(e, GL_NO_ERROR, "31 pushes");
    say(e, depth == 32, "GL_MODELVIEW_STACK_DEPTH", "%d", depth);
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "a 32nd push");
    colour_of(1, c, b);
    col(e, b);
    g->Begin(GL_POINTS);
    vtx(e, 0.5, 2.5);
    g->End();
    m_set(e, 31, 2, c, 1);
    for (i = 0; i < 31; i++) g->PopMatrix();
    expect_error(e, GL_NO_ERROR, "31 pops");
    g->PopMatrix();
    expect_error(e, GL_STACK_UNDERFLOW, "a 32nd pop");
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_POINTS);
    vtx(e, 0.5, 4.5);
    g->End();
    m_set(e, 0, 4, c, 1);
    check(e, "points after the pushes and the pops");
    g->MatrixMode(GL_PROJECTION);
    g->PushMatrix();
    expect_error(e, GL_NO_ERROR, "projection: one push");
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "projection: a second push");
    g->PopMatrix();
    g->PopMatrix();
    expect_error(e, GL_STACK_UNDERFLOW, "projection: a second pop");
    g->MatrixMode(GL_TEXTURE);
    g->PushMatrix();
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "texture: a second push");
    g->PopMatrix();
    g->MatrixMode(GL_MODELVIEW);
    g->MatrixMode(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glMatrixMode(bad)");
    g->Ortho(1.0, 1.0, 0.0, 1.0, 0.0, 1.0);
    expect_error(e, GL_INVALID_VALUE, "glOrtho with left = right");
    g->Frustum(-1.0, 1.0, -1.0, 1.0, 0.0, 1.0);
    expect_error(e, GL_INVALID_VALUE, "glFrustum with near 0");
}

/* the window depth (2.10.1: (f - n)/2 z + (n + f)/2) through the depth
 * test against a cleared depth of 0.75 */
static void s_depth_range(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4], bg[4];
    GLubyte b[4];
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();                  /* object z = clip z = NDC z */
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);   /* z unchanged: near -1 maps to -1 */
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    g->ClearDepth(0.75);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    clear_to(e, 0, 0, 0, 255);
    bg[0] = bg[1] = bg[2] = 0; bg[3] = 1;
    (void)bg;
    colour_of(1, c, b);
    col(e, b);
    /* z 0 -> window 0.5 < 0.75: drawn */
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, 0); g->Vertex3f(12, 2, 0); g->Vertex3f(12, 12, 0); g->Vertex3f(2, 12, 0);
    g->End();
    m_rect(e, 2, 2, 12, 12, c);
    /* range (0.8, 1): z 0 -> 0.9 > 0.75: hidden */
    g->DepthRange(0.8, 1.0);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(14, 2, 0); g->Vertex3f(24, 2, 0); g->Vertex3f(24, 12, 0); g->Vertex3f(14, 12, 0);
    g->End();
    /* range (1, 0), reversed: z 0.8 -> 0.1: drawn */
    g->DepthRange(1.0, 0.0);
    colour_of(3, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(26, 2, 0.8f); g->Vertex3f(36, 2, 0.8f); g->Vertex3f(36, 12, 0.8f); g->Vertex3f(26, 12, 0.8f);
    g->End();
    m_rect(e, 26, 2, 36, 12, c);
    /* range (0, 1) again: z 0.6 -> 0.8 > 0.75 hidden, z 0.4 -> 0.7 drawn */
    g->DepthRange(0.0, 1.0);
    colour_of(4, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(38, 2, 0.6f); g->Vertex3f(48, 2, 0.6f); g->Vertex3f(48, 12, 0.6f); g->Vertex3f(38, 12, 0.6f);
    g->Vertex3f(50, 2, 0.4f); g->Vertex3f(60, 2, 0.4f); g->Vertex3f(60, 12, 0.4f); g->Vertex3f(50, 12, 0.4f);
    g->End();
    m_rect(e, 50, 2, 60, 12, c);
    check(e, "window z against a cleared 0.75");
    g->Disable(GL_DEPTH_TEST);
}

/* clipping (2.11): GL's clip volume is -w <= z <= w; x and y clip to the
 * viewport, not to the drawable */
static void s_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    static const GLfloat zs[4] = { -0.99f, 0.99f, -1.01f, 1.01f };
    int k;
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);   /* object z = NDC z */
    g->MatrixMode(GL_MODELVIEW);
    for (k = 0; k < 4; k++) {
        GLfloat x = 2.0f + 12.0f * k;
        colour_of(k + 1, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, zs[k]); g->Vertex3f(x + 10, 2, zs[k]); g->Vertex3f(x + 10, 12, zs[k]); g->Vertex3f(x, 12, zs[k]);
        g->End();
        if (k < 2) m_rect(e, x, 2, x + 10, 12, c);
    }
    check(e, "z -0.99 and 0.99 drawn, -1.01 and 1.01 clipped");
    /* a viewport of 20 x 12 at (8, 20): a triangle three times its size
     * draws only inside it */
    clear_to(e, 0, 0, 0, 255);
    g->Viewport(8, 20, 20, 12);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    colour_of(5, c, b);
    col(e, b);
    g->Begin(GL_TRIANGLES);
    g->Vertex2f(-3.0f, -3.0f); g->Vertex2f(5.0f, -3.0f); g->Vertex2f(-3.0f, 5.0f);
    g->End();
    m_rect(e, 8, 20, 28, 32, c);
    check(e, "x and y clipped to the viewport");
}

/* GL_MAX_VIEWPORT_DIMS (caps.c row "xform/viewport-max"): a viewport of
 * 8192 x 8192 placed so the drawable sees part of it, and a larger one
 * clamped (2.10.1) */
static void s_viewport_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint dims[2] = { 0, 0 }, vp[4];
    double c[4];
    GLubyte b[4];
    double x0 = 10, x1 = 30, y0 = 5, y1 = 20, ox = -4000, oy = -4000, s = 8192;
    g->GetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
    say(e, dims[0] == 8192 && dims[1] == 8192, "GL_MAX_VIEWPORT_DIMS", "%d %d", dims[0], dims[1]);
    clear_to(e, 0, 0, 0, 255);
    g->Viewport((GLint)ox, (GLint)oy, (GLsizei)s, (GLsizei)s);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    colour_of(2, c, b);
    col(e, b);
    g->Rectf((GLfloat)((x0 - ox) / s * 2 - 1), (GLfloat)((y0 - oy) / s * 2 - 1), (GLfloat)((x1 - ox) / s * 2 - 1),
             (GLfloat)((y1 - oy) / s * 2 - 1));
    m_rect(e, x0, y0, x1, y1, c);
    check(e, "8192 x 8192 at -4000, -4000");
    g->Viewport(0, 0, 10000, 9000);
    g->GetIntegerv(GL_VIEWPORT, vp);
    say(e, vp[2] == 8192 && vp[3] == 8192, "a larger viewport clamped", "%d x %d", vp[2], vp[3]);
}

/* polygon offset (3.5.5): coplanar quads, the second pulled forward by
 * units -1 wins under GL_LESS, pushed back by +1 loses under GL_LEQUAL;
 * a tilted quad's slope factor */
static void s_offset(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    int k;
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 4; k++) {           /* at z 0.2, 0.5, 0.8 (window 0.6, 0.75, 0.9) and tilted */
        GLfloat x = 2.0f + 14.0f * k, z = k == 0 ? 0.2f : k == 1 ? 0.5f : 0.8f;
        GLfloat z1 = k == 3 ? 0.9f : z;  /* k = 3: z from 0.1 at the left to 0.9 at the right */
        GLfloat z0 = k == 3 ? 0.1f : z;
        colour_of(1, c, b);
        col(e, b);
        g->DepthFunc(GL_LESS);
        g->Disable(GL_POLYGON_OFFSET_FILL);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, z0); g->Vertex3f(x + 12, 2, z1); g->Vertex3f(x + 12, 10, z1); g->Vertex3f(x, 10, z0);
        g->End();
        /* the same quad pulled forward: wins under LESS */
        g->Enable(GL_POLYGON_OFFSET_FILL);
        g->PolygonOffset(k == 3 ? -1.0f : 0.0f, -1.0f);
        colour_of(2, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, z0); g->Vertex3f(x + 12, 2, z1); g->Vertex3f(x + 12, 10, z1); g->Vertex3f(x, 10, z0);
        g->End();
        m_rect(e, x, 2, x + 12, 10, c);
        g->Disable(GL_POLYGON_OFFSET_FILL);
    }
    check(e, "pulled forward by units -1 (and factor -1 on the tilted quad)");
    /* the upper row: first the plain quads, then the pushed-back ones */
    clear_to(e, 0, 0, 0, 255);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    for (k = 0; k < 4; k++) {
        GLfloat x = 2.0f + 14.0f * k, z = k == 0 ? 0.2f : k == 1 ? 0.5f : 0.8f;
        GLfloat z1 = k == 3 ? 0.9f : z, z0 = k == 3 ? 0.1f : z;
        g->DepthFunc(GL_LESS);
        g->Disable(GL_POLYGON_OFFSET_FILL);
        colour_of(5, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 12, z0); g->Vertex3f(x + 12, 12, z1); g->Vertex3f(x + 12, 20, z1); g->Vertex3f(x, 20, z0);
        g->End();
        m_rect(e, x, 12, x + 12, 20, c);
        g->DepthFunc(GL_LEQUAL);
        g->Enable(GL_POLYGON_OFFSET_FILL);
        g->PolygonOffset(k == 3 ? 1.0f : 0.0f, 1.0f);
        colour_of(6, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 12, z0); g->Vertex3f(x + 12, 12, z1); g->Vertex3f(x + 12, 20, z1); g->Vertex3f(x, 20, z0);
        g->End();
        /* and without the offset, LEQUAL passes on the same quad */
        g->Disable(GL_POLYGON_OFFSET_FILL);
        colour_of(1, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 22, z0); g->Vertex3f(x + 12, 22, z1); g->Vertex3f(x + 12, 30, z1); g->Vertex3f(x, 30, z0);
        g->End();
        m_rect(e, x, 22, x + 12, 30, c);
    }
    check(e, "pushed back by units +1 loses under GL_LEQUAL");
    g->Disable(GL_POLYGON_OFFSET_FILL);
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
}

/* ------------------------------------------------------------ raster */

static const GLenum funcs[8] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };

static int compare(GLenum f, double a, double b)  /* a FUNC b */
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return a < b;
    case GL_EQUAL: return a == b;
    case GL_LEQUAL: return a <= b;
    case GL_GREATER: return a > b;
    case GL_NOTEQUAL: return a != b;
    case GL_GEQUAL: return a >= b;
    }
    return 1;
}

/* the alpha test (4.1.3): the fragment's alpha FUNC the reference; alphas
 * and references chosen so that the comparison never rests on rounding.
 * With the driver's transparency antialiasing (gls.taa) on a drawable
 * rasterized by 4 or 8 samples, GL_GREATER and GL_GEQUAL at reference
 * 0.5 cover the samples gls_taa_cover gives (the test replaced, of the
 * sharpened alpha or the plain one by gls.taa_variant;
 * docs/history/plans/transparency-aa-plan.md); both pass from 128/255 */
static void s_alpha(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int alphas[4] = { 0, 64, 192, 255 };
    static const GLfloat refs[3] = { 0.0f, 0.5f, 1.0f };
    unsigned f, r, a;
    double c[4];
    int taa = e->taa && ms_n >= (int)NV50_TAA_MIN_SAMPLES;
    g->ShadeModel(GL_FLAT);             /* the provoking vertex's alpha, not interpolated */
    for (r = 0; r < 3; r++) {
        clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_ALPHA_TEST);
        for (f = 0; f < 8; f++) {
            g->AlphaFunc(funcs[f], refs[r]);
            for (a = 0; a < 4; a++) {
                double x = 1 + f * 7.0, y = 1 + a * 7.0;
                g->Color4ub(255, 128, (GLubyte)(a * 32), (GLubyte)alphas[a]);
                g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + 6), (GLfloat)(y + 6));
                c[0] = 1; c[1] = 128 / 255.0; c[2] = a * 32 / 255.0; c[3] = alphas[a] / 255.0;
                if (taa && r == 1 && (funcs[f] == GL_GREATER || funcs[f] == GL_GEQUAL)) {
                    int i, j, s;
                    c[3] = gls_taa_alpha(e, alphas[a], 128, 0, 1);  /* the alpha written: sharpened (not with TaaVariant 2) */
                    for (j = (int)y; j < (int)y + 6; j++)
                        for (i = (int)x; i < (int)x + 6; i++) {
                            u32 alt, m = gls_taa_cover(e, alphas[a], 128, i, j, 0, 1, &alt);
                            double d[NV50_MS_MAX];
                            for (s = 0; s < (int)NV50_MS_MAX; s++) d[s] = (m >> s) & 1u ? 1.0 : -1.0;
                            if (m != alt) m_dc(e, i, j);
                            else m_cover(e, i, j, d, c, 1);
                        }
                } else if (compare(funcs[f], alphas[a] / 255.0, refs[r])) {
                    m_rect(e, x, y, x + 6, y + 6, c);
                }
            }
        }
        g->Disable(GL_ALPHA_TEST);
        check(e, r == 0 ? "every function, reference 0" : r == 1 ? "every function, reference 0.5" : "every function, reference 1");
    }
}

/* a blend factor (4.1.6, tables 4.1, 4.2) for channel k */
static double factor(GLenum f, const double *s, const double *d, int k)
{
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_COLOR: return s[k];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[k];
    case GL_DST_COLOR: return d[k];
    case GL_ONE_MINUS_DST_COLOR: return 1 - d[k];
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_ALPHA: return d[3];
    case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case GL_SRC_ALPHA_SATURATE: {
        double v = s[3] < 1 - d[3] ? s[3] : 1 - d[3];
        return k == 3 ? 1 : v;
    }
    }
    return 1;
}

static void s_blend(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum src[9] = { GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA,
                                   GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE };
    static const GLenum dst[8] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA,
                                   GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA };
    /* the pairs the games use (plan 5.1) besides every source with ZERO and
     * ONE with every destination */
    static const GLenum pairs[10][2] = {
        { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA }, { GL_ONE, GL_ONE }, { GL_DST_COLOR, GL_ZERO },
        { GL_ZERO, GL_SRC_COLOR }, { GL_DST_COLOR, GL_SRC_COLOR }, { GL_ONE, GL_ONE_MINUS_SRC_ALPHA },
        { GL_ONE_MINUS_DST_COLOR, GL_ONE }, { GL_SRC_ALPHA_SATURATE, GL_ONE }, { GL_ZERO, GL_ONE_MINUS_SRC_COLOR },
        { GL_ONE_MINUS_DST_ALPHA, GL_DST_ALPHA } };
    GLenum list[40][2];
    unsigned n = 0, i, k;
    /* destination and source in the palette; alphas 96 and 64 */
    static const double dc[4] = { 128 / 255.0, 64 / 255.0, 1.0, 96 / 255.0 };
    static const double sc[4] = { 1.0, 96 / 255.0, 32 / 255.0, 64 / 255.0 };
    for (i = 0; i < 9; i++) { list[n][0] = src[i]; list[n][1] = GL_ZERO; n++; }
    for (i = 0; i < 8; i++) { list[n][0] = GL_ONE; list[n][1] = dst[i]; n++; }
    for (i = 0; i < 10; i++) { list[n][0] = pairs[i][0]; list[n][1] = pairs[i][1]; n++; }
    clear_to(e, 128, 64, 255, 96);
    g->Enable(GL_BLEND);
    g->ShadeModel(GL_FLAT);
    for (i = 0; i < n; i++) {
        double x = 1 + (i % 9) * 7.0, y = 1 + (i / 9) * 7.0, d[4], s[4], r[4];
        if (x + 6 > e->w || y + 6 > e->h) continue;
        g->BlendFunc(list[i][0], list[i][1]);
        g->Color4f((GLfloat)sc[0], (GLfloat)sc[1], (GLfloat)sc[2], (GLfloat)sc[3]);
        g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + 6), (GLfloat)(y + 6));
        for (k = 0; k < 4; k++) {
            /* what the target holds: the bits it has (no alpha: 1) */
            int b = bits_of(e, k);
            d[k] = b ? qdraw(dc[k], b) / 255.0 : 1.0;
            s[k] = sc[k];
        }
        for (k = 0; k < 4; k++) {
            r[k] = s[k] * factor(list[i][0], s, d, (int)k) + d[k] * factor(list[i][1], s, d, (int)k);
            if (r[k] > 1) r[k] = 1;
        }
        {
            int x0 = (int)x, y0 = (int)y, xx, yy;
            for (yy = y0; yy < y0 + 6; yy++)
                for (xx = x0; xx < x0 + 6; xx++) m_set(e, xx, yy, r, 2);
        }
    }
    g->Disable(GL_BLEND);
    check(e, "27 factor pairs on a destination with alpha 96");
}

/* the depth test (4.1.6) with every function, the depth mask */
static void s_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zs[3] = { -0.5f, 0.0f, 0.5f };      /* window 0.25, 0.5, 0.75 */
    unsigned f, k;
    double c[4];
    GLubyte b[4];
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    clear_to(e, 0, 0, 0, 255);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    /* a base quad at window z 0.5 in every cell (LESS against the clear 1) */
    colour_of(1, c, b);
    col(e, b);
    g->DepthFunc(GL_LESS);
    for (f = 0; f < 8; f++)
        for (k = 0; k < 3; k++) {
            GLfloat x = 1.0f + f * 7.0f, y = 1.0f + k * 7.0f;
            g->Begin(GL_QUADS);
            g->Vertex3f(x, y, 0); g->Vertex3f(x + 6, y, 0); g->Vertex3f(x + 6, y + 6, 0); g->Vertex3f(x, y + 6, 0);
            g->End();
            m_rect(e, x, y, x + 6, y + 6, c);
        }
    /* then a quad at 0.25, 0.5 (the same geometry: the same depths, 2.14
     * invariance), 0.75 with each function */
    for (f = 0; f < 8; f++) {
        g->DepthFunc(funcs[f]);
        for (k = 0; k < 3; k++) {
            GLfloat x = 1.0f + f * 7.0f, y = 1.0f + k * 7.0f;
            colour_of(2 + (int)k, c, b);
            col(e, b);
            g->Begin(GL_QUADS);
            g->Vertex3f(x, y, zs[k]); g->Vertex3f(x + 6, y, zs[k]); g->Vertex3f(x + 6, y + 6, zs[k]); g->Vertex3f(x, y + 6, zs[k]);
            g->End();
            if (compare(funcs[f], zs[k], 0.0)) m_rect(e, x, y, x + 6, y + 6, c);
        }
    }
    check(e, "every function against 0.5");
    /* the depth mask: a quad drawn with writes off leaves the depth, a
     * second one behind the first still passes LESS against the old value */
    clear_to(e, 0, 0, 0, 255);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    g->DepthFunc(GL_LESS);
    g->DepthMask(GL_FALSE);
    colour_of(1, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, -0.5f); g->Vertex3f(20, 2, -0.5f); g->Vertex3f(20, 20, -0.5f); g->Vertex3f(2, 20, -0.5f);
    g->End();
    g->DepthMask(GL_TRUE);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, 0.5f); g->Vertex3f(20, 2, 0.5f); g->Vertex3f(20, 20, 0.5f); g->Vertex3f(2, 20, 0.5f);
    g->End();
    m_rect(e, 2, 2, 20, 20, c);
    /* the test off: no test, and no depth write either (4.1.6) */
    g->Disable(GL_DEPTH_TEST);
    colour_of(3, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(24, 2, -0.9f); g->Vertex3f(40, 2, -0.9f); g->Vertex3f(40, 20, -0.9f); g->Vertex3f(24, 20, -0.9f);
    g->End();
    g->Enable(GL_DEPTH_TEST);
    colour_of(4, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(24, 2, 0.5f); g->Vertex3f(40, 2, 0.5f); g->Vertex3f(40, 20, 0.5f); g->Vertex3f(24, 20, 0.5f);
    g->End();
    m_rect(e, 24, 2, 40, 20, c);
    check(e, "depth mask off, test off: no depth written");
    g->Disable(GL_DEPTH_TEST);
}

static void s_colormask(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 64, 64, 64, 64);
    g->ColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_TRUE);
    g->Color4ub(255, 255, 255, 255);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->ColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
    g->Color4ub(0, 128, 0, 0);
    g->Rectf(22.0f, 2.0f, 40.0f, 20.0f);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->Color4ub(255, 0, 255, 0);
    g->Rectf(42.0f, 2.0f, 60.0f, 20.0f);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    c[0] = 1; c[1] = 64 / 255.0; c[2] = 64 / 255.0; c[3] = 1;
    m_rect(e, 2, 2, 20, 20, c);
    c[0] = 64 / 255.0; c[1] = 128 / 255.0; c[2] = 64 / 255.0; c[3] = 64 / 255.0;
    m_rect(e, 22, 2, 40, 20, c);
    check(e, "red and alpha, green, none");
}

/* GL's stencil operations on a value v (4.1.4): INCR and DECR saturate */
static int sop(GLenum op, int v, int ref, int wmask)
{
    int r;
    switch (op) {
    case GL_ZERO: r = 0; break;
    case GL_REPLACE: r = ref; break;
    case GL_INCR: r = v < 255 ? v + 1 : 255; break;
    case GL_DECR: r = v > 0 ? v - 1 : 0; break;
    case GL_INVERT: r = ~v & 255; break;
    default: r = v; break;
    }
    return (v & ~wmask) | (r & wmask);
}

/* the stencil test and operations (4.1.4), shown by a pass per stencil
 * value that draws only where the stencil equals it */
static void s_stencil(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static int sv[GLS_MAX_W * GLS_MAX_H];
    /* rectangles (x0, y0, x1, y1), the function, reference, masks and ops of each pass */
    struct pass { int x0, y0, x1, y1; GLenum func; int ref, vmask, wmask; GLenum fail, zpass; };
    static const struct pass ps[] = {
        { 2, 2, 30, 30, GL_ALWAYS, 1, 255, 255, GL_KEEP, GL_REPLACE },     /* 1 in A */
        { 16, 10, 46, 40, GL_ALWAYS, 0, 255, 255, GL_KEEP, GL_INCR },      /* +1 in B */
        { 10, 18, 40, 24, GL_EQUAL, 2, 255, 255, GL_KEEP, GL_INCR },       /* 2 -> 3 in A and B */
        { 34, 4, 60, 34, GL_LESS, 0, 255, 255, GL_KEEP, GL_DECR },         /* 0 < v: v - 1; 0 stays */
        { 4, 32, 26, 44, GL_NOTEQUAL, 1, 255, 255, GL_ZERO, GL_INVERT },   /* v != 1: ~v; v == 1: 0 */
        { 40, 30, 62, 44, GL_GEQUAL, 0, 1, 0x0f, GL_KEEP, GL_INVERT },     /* (0 >= v & 1): low bits inverted */
        { 50, 2, 62, 20, GL_GREATER, 3, 255, 255, GL_REPLACE, GL_KEEP },   /* 3 > v: keep; else 3 */
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    };
    unsigned p;
    int x, y, v, pass_ok = 1;
    if (!e->sbits) {
        /* no stencil buffer: the test passes and nothing is stored (4.1.4) */
        double c[4];
        clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_STENCIL_TEST);
        g->StencilFunc(GL_NEVER, 0, 255);
        g->Color4ub(255, 0, 0, 255);
        g->Rectf(2, 2, 20, 20);
        g->Disable(GL_STENCIL_TEST);
        c[0] = 1; c[1] = 0; c[2] = 0; c[3] = 1;
        m_rect(e, 2, 2, 20, 20, c);
        check(e, "no stencil buffer: the test passes");
        return;
    }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) sv[y * e->w + x] = 0;
    clear_to(e, 0, 0, 0, 255);
    g->ClearStencil(0);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_STENCIL_TEST);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    for (p = 0; ps[p].x1; p++) {
        const struct pass *q = &ps[p];
        g->StencilFunc(q->func, q->ref, (GLuint)q->vmask);
        g->StencilMask((GLuint)q->wmask);
        g->StencilOp(q->fail, GL_KEEP, q->zpass);
        g->Rectf((GLfloat)q->x0, (GLfloat)q->y0, (GLfloat)q->x1, (GLfloat)q->y1);
        for (y = q->y0; y < q->y1 && y < e->h; y++)
            for (x = q->x0; x < q->x1 && x < e->w; x++) {
                int *s = &sv[y * e->w + x];
                int pass = compare(q->func, q->ref & q->vmask, *s & q->vmask);
                *s = sop(pass ? q->zpass : q->fail, *s, q->ref, q->wmask);
            }
    }
    g->StencilMask(255);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    /* reveal: every value that occurs gets its own colour */
    for (v = 0; v < 256 && pass_ok; v++) {
        int any = 0;
        for (y = 0; y < e->h && !any; y++)
            for (x = 0; x < e->w; x++) if (sv[y * e->w + x] == v) { any = 1; break; }
        if (!any) continue;
        {
            double c[4];
            GLubyte b[4];
            colour_of(v % 11 + 1, c, b);
            col(e, b);
            g->StencilFunc(GL_EQUAL, v, 255);
            g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
            for (y = 0; y < e->h; y++)
                for (x = 0; x < e->w; x++) if (sv[y * e->w + x] == v) m_set(e, x, y, c, 1);
        }
    }
    g->Disable(GL_STENCIL_TEST);
    check(e, "REPLACE, INCR, DECR, ZERO, INVERT under masks and functions");
    /* the z-fail operation: a depth test that fails increments */
    if (e->dbits) {
        double c[4];
        GLubyte b[4];
        clear_to(e, 0, 0, 0, 255);
        g->ClearDepth(0.0);
        g->ClearStencil(5);
        g->Clear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        g->ClearDepth(1.0);
        g->Enable(GL_DEPTH_TEST);
        g->Enable(GL_STENCIL_TEST);
        g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        g->StencilFunc(GL_ALWAYS, 0, 255);
        g->StencilOp(GL_KEEP, GL_INCR, GL_ZERO);
        g->Rectf(4, 4, 24, 24);         /* depth fails everywhere: 5 -> 6 */
        g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        g->Disable(GL_DEPTH_TEST);
        g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        g->StencilFunc(GL_EQUAL, 6, 255);
        colour_of(2, c, b);
        col(e, b);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        g->Disable(GL_STENCIL_TEST);
        g->ClearStencil(0);
        m_rect(e, 4, 4, 24, 24, c);
        check(e, "z-fail INCR");
    }
}

/* polygon mode (3.5.4): GL_LINE draws the edges, GL_POINT the vertices */
static void s_polymode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, edge = 0, inner = 0;
    double c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    colour_of(1, c, b);
    col(e, b);
    g->Rectf(4.5f, 4.5f, 30.5f, 20.5f);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    read_all(e);
    for (y = 0; y < 26; y++)
        for (x = 0; x < 36; x++) {
            int lit = got[(y * e->w + x) * 4] || got[(y * e->w + x) * 4 + 1] || got[(y * e->w + x) * 4 + 2];
            int on_edge = ((x == 4 || x == 30) && y >= 4 && y <= 20) || ((y == 4 || y == 20) && x >= 4 && x <= 30);
            int in = x >= 6 && x <= 28 && y >= 6 && y <= 18;
            if (lit && in) inner++;
            if (lit && on_edge) edge++;
        }
    say(e, inner == 0 && edge >= 2 * (25 + 15), "GL_LINE: the outline, an empty inside", "%d edge pixels, %d inside",
        edge, inner);
    clear_to(e, 0, 0, 0, 255);
    g->PolygonMode(GL_FRONT, GL_POINT);
    g->PolygonMode(GL_BACK, GL_FILL);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_TRIANGLES);             /* counter-clockwise: front, drawn as its vertices */
    vtx(e, 6.5, 6.5); vtx(e, 30.5, 6.5); vtx(e, 6.5, 20.5);
    g->End();
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    m_set(e, 6, 6, c, 1);
    m_set(e, 30, 6, c, 1);
    m_set(e, 6, 20, c, 1);
    check(e, "GL_POINT on the front face: the three vertices");
}

/* ------------------------------------------------------------ read */

/* a picture of distinct pixels: points at every centre */
static void pattern(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y;
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_POINTS);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double c[4];
            c[0] = pal[(x + y) % 6] / 255.0;
            c[1] = pal[(x / 6 + y * 5) % 6] / 255.0;
            c[2] = pal[(x * 7 + y / 6) % 6] / 255.0;
            c[3] = pal[(x + 2 * y) % 6] / 255.0;
            g->Color4f((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
            vtx(e, x + 0.5, y + 0.5);
            m_set(e, x, y, c, 1);
        }
    g->End();
}

static void s_read_full(struct gls *e)
{
    pattern(e);
    check(e, "every pixel distinct, GL_RGBA bytes");
}

/* the components of one model pixel in `format` as floats */
static unsigned comps(GLenum format, const GLubyte *px, double *o)
{
    double r = px[0] / 255.0, g = px[1] / 255.0, b = px[2] / 255.0, a = px[3] / 255.0, l = r + g + b;
    if (l > 1) l = 1;
    switch (format) {
    case GL_RED: o[0] = r; return 1;
    case GL_GREEN: o[0] = g; return 1;
    case GL_BLUE: o[0] = b; return 1;
    case GL_ALPHA: o[0] = a; return 1;
    case GL_LUMINANCE: o[0] = l; return 1;
    case GL_LUMINANCE_ALPHA: o[0] = l; o[1] = a; return 2;
    case GL_RGB: o[0] = r; o[1] = g; o[2] = b; return 3;
    default: o[0] = r; o[1] = g; o[2] = b; o[3] = a; return 4;
    }
}

/* sub-rectangles in every colour format and both types under pack
 * alignments 1, 2, 4, 8 (4.3.2, table 4.5): the values, and the row
 * padding left as it was */
static void s_read_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum formats[8] = { GL_RGBA, GL_RGB, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE,
                                       GL_LUMINANCE_ALPHA };
    static const char *const fnames[8] = { "RGBA", "RGB", "RED", "GREEN", "BLUE", "ALPHA", "LUMINANCE",
                                           "LUMINANCE_ALPHA" };
    static const int aligns[4] = { 1, 2, 4, 8 };
    static unsigned char buf[4 * 4 * 16 * 16 + 64];
    const int rx = 3, ry = 5, rw = 13, rh = 7;
    unsigned f, t, a;
    int bad = 0, cases = 0;
    char first[96];
    first[0] = 0;
    pattern(e);
    if (!check(e, "the picture read")) return;
    for (f = 0; f < 8; f++)
        for (t = 0; t < 2; t++)
            for (a = 0; a < 4; a++) {
                GLenum type = t ? GL_FLOAT : GL_UNSIGNED_BYTE;
                unsigned es = t ? 4 : 1, nc = 0, row, stride, i;
                int x, y, ok = 1;
                double tmp[4];
                nc = comps(formats[f], want, tmp);
                row = (unsigned)rw * nc * es;
                stride = es >= (unsigned)aligns[a] ? row : (row + (unsigned)aligns[a] - 1) / (unsigned)aligns[a] * (unsigned)aligns[a];
                for (i = 0; i < sizeof buf; i++) buf[i] = 0xcd;
                g->PixelStorei(GL_PACK_ALIGNMENT, aligns[a]);
                g->ReadPixels(rx, ry, rw, rh, formats[f], type, buf);
                cases++;
                for (y = 0; y < rh && ok; y++) {
                    for (x = 0; x < rw && ok; x++) {
                        const GLubyte *px = &want[((ry + y) * e->w + rx + x) * 4];
                        double v[4];
                        unsigned k;
                        comps(formats[f], px, v);
                        for (k = 0; k < nc; k++) {
                            const unsigned char *p = buf + y * stride + (x * nc + k) * es;
                            if (t) {
                                float fv;
                                double d;
                                unsigned char *q = (unsigned char *)&fv;
                                unsigned z;
                                for (z = 0; z < 4; z++) q[z] = p[z];
                                d = fv - v[k];
                                if (d < -1e-6 || d > 1e-6) ok = 0;
                            } else {
                                int want_b = (int)(v[k] * 255 + 0.5), dd = (int)*p - want_b;
                                if (dd < -(formats[f] >= GL_LUMINANCE) || dd > (formats[f] >= GL_LUMINANCE)) ok = 0;
                            }
                        }
                    }
                    /* the padding after the row's data */
                    for (i = row; i < stride && ok; i++) if (buf[y * stride + i] != 0xcd) ok = 0;
                }
                for (i = stride * (unsigned)rh; i < stride * (unsigned)rh + 16; i++) if (buf[i] != 0xcd) ok = 0;
                if (!ok) {
                    if (!bad) {
                        unsigned n = 0;
                        const char *s = fnames[f];
                        while (*s && n < sizeof first - 16) first[n++] = *s++;
                        first[n++] = ' ';
                        s = t ? "FLOAT" : "UNSIGNED_BYTE";
                        while (*s && n < sizeof first - 8) first[n++] = *s++;
                        first[n++] = ' ';
                        first[n++] = (char)('0' + aligns[a]);
                        first[n] = 0;
                    }
                    bad++;
                }
            }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    say(e, bad == 0, "13x7 at 3,5: 8 formats x 2 types x 4 alignments", "%d of %d cases wrong%s%s", bad, cases,
        bad ? ", first " : "", first);
}

/* a rectangle over the drawable's top left corner: what lies inside is
 * read, the rest of the buffer is left alone (its values are undefined) */
static void s_read_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte buf[10 * 8 * 4];
    int x, y, ok = 1, outside_kept = 1;
    unsigned i;
    pattern(e);
    for (i = 0; i < sizeof buf; i++) buf[i] = 0xcd;
    g->ReadPixels(-3, e->h - 4, 10, 8, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 10; x++) {
            int wx = x - 3, wy = e->h - 4 + y, k;
            const GLubyte *p = buf + (y * 10 + x) * 4;
            if (wx >= 0 && wy < e->h) {
                for (k = 0; k < 4; k++) if (p[k] != want[(wy * e->w + wx) * 4 + k]) ok = 0;
            } else {
                for (k = 0; k < 4; k++) if (p[k] != 0xcd) outside_kept = 0;
            }
        }
    say(e, ok, "10x8 at -3,h-4: the part inside", "%s", ok ? "as drawn" : "differs");
    say(e, outside_kept, "10x8 at -3,h-4: the part outside not written", "%s", outside_kept ? "kept" : "written");
}

/* ------------------------------------------------------------ read: depth and stencil (G9) */

/* The depth model: the window depth of every pixel as cleared or drawn,
 * judged within one step of the depth bits the pixel format reports (a
 * driver may keep the depth in fixed point; gl/ keeps a float) for clears,
 * and within 2^-16 for drawn depths (the rasterised depth is a plane
 * evaluated at the pixel centre, docs/hw/3d.md "Depth and stencil"). */
static double zm[GLS_MAX_W * GLS_MAX_H];
static int sm[GLS_MAX_W * GLS_MAX_H];

static double zstep(const struct gls *e)
{
    double s = 1.0;
    int k;
    for (k = 0; k < (e->dbits < 24 ? e->dbits : 24); k++) s *= 0.5;
    return s * 1.01;
}

/* scissored depth (and stencil) clears of [x0, x1) x [y0, y1) */
static void zs_clear(struct gls *e, int x0, int y0, int x1, int y1, double z, int st, GLbitfield what)
{
    const struct gls_gl *g = &e->gl;
    int x, y;
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(x0, y0, x1 - x0, y1 - y0);
    g->ClearDepth(z);
    g->ClearStencil(st);
    g->Clear(what);
    g->Disable(GL_SCISSOR_TEST);
    g->Scissor(0, 0, e->w, e->h);
    for (y = y0; y < y1 && y < e->h; y++)
        for (x = x0; x < x1 && x < e->w; x++) {
            if (what & GL_DEPTH_BUFFER_BIT) zm[y * e->w + x] = z;
            if (what & GL_STENCIL_BUFFER_BIT) sm[y * e->w + x] = st;
        }
}

/* a quad over [x0, x1) x [y0, y1) (integer edges: no centre on an edge)
 * with window depth z0 at x0 and z1 at x1, depth test ALWAYS with writes;
 * the projection is s_depth's (window z = (object z + 1) / 2) */
static void zquad(struct gls *e, int x0, int y0, int x1, int y1, double z0, double z1)
{
    const struct gls_gl *g = &e->gl;
    GLfloat a = (GLfloat)(2.0 * z0 - 1.0), b = (GLfloat)(2.0 * z1 - 1.0);
    int x, y;
    g->Begin(GL_QUADS);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, a);
    g->Vertex3f((GLfloat)x1, (GLfloat)y0, b);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, b);
    g->Vertex3f((GLfloat)x0, (GLfloat)y1, a);
    g->End();
    for (y = y0; y < y1 && y < e->h; y++)
        for (x = x0; x < x1 && x < e->w; x++)
            zm[y * e->w + x] = z0 + (x + 0.5 - x0) / (x1 - x0) * (z1 - z0);
}

static void zs_projection(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
    g->MatrixMode(GL_MODELVIEW);
}

/* v with seven decimals ("-0.1234567"; vfmt has no %f) */
static const char *dec7(char *o, double v)
{
    unsigned n = 0, size = 24, k;
    unsigned long q;
    if (v != v) { o[0] = 'N'; o[1] = 'a'; o[2] = 'N'; o[3] = 0; return o; }
    if (v < 0) { put(o, size, &n, '-'); v = -v; }
    if (v > 1e9) v = 1e9;
    q = (unsigned long)(v * 1e7 + 0.5);
    put_u(o, size, &n, (unsigned)(q / 10000000ul), 10);
    put(o, size, &n, '.');
    q %= 10000000ul;
    for (k = 1000000; k; k /= 10) put(o, size, &n, (char)('0' + (q / k) % 10));
    o[n] = 0;
    return o;
}

static float getf(const unsigned char *p)
{
    float f;
    unsigned char *q = (unsigned char *)&f;
    int k;
    for (k = 0; k < 4; k++) q[k] = p[k];
    return f;
}

/* an element of `type` at p as a double */
static double elem_of(GLenum type, const unsigned char *p)
{
    unsigned long u = (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 |
                      (unsigned long)p[3] << 24;
    switch (type) {
    case GL_UNSIGNED_BYTE: return p[0];
    case GL_BYTE: return (signed char)p[0];
    case GL_UNSIGNED_SHORT: return (double)(p[0] | p[1] << 8);
    case GL_SHORT: return (double)(short)(p[0] | p[1] << 8);
    case GL_UNSIGNED_INT: return (double)u;
    case GL_INT: return u >= 0x80000000ul ? (double)u - 4294967296.0 : (double)u;
    }
    return getf(p);
}

static const GLenum ztypes[7] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT,
                                  GL_FLOAT };
static const unsigned zsizes[7] = { 1, 1, 2, 2, 4, 4, 4 };
static const char *const znames[7] = { "UNSIGNED_BYTE", "BYTE", "UNSIGNED_SHORT", "SHORT", "UNSIGNED_INT", "INT",
                                       "FLOAT" };

/* the whole depth buffer as floats against zm: tolerance tol where
 * drawn[i], else one step of the depth bits */
static int zcheck(struct gls *e, const char *what, const unsigned char *drawn, double tol)
{
    static float buf[GLS_MAX_W * GLS_MAX_H];
    int i, wrong = 0, first = -1;
    double step = zstep(e), dmax = 0;
    for (i = 0; i < e->w * e->h; i++) buf[i] = -7.0f;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, buf);
    for (i = 0; i < e->w * e->h; i++) {
        double d = buf[i] - zm[i], t = drawn && drawn[i] ? tol : step;
        if (drawn && drawn[i] && (d > dmax || -d > dmax)) dmax = d < 0 ? -d : d;
        if (d < -t || d > t) {
            if (first < 0) first = i;
            wrong++;
        }
    }
    if (!wrong) {
        if (drawn) {
            char a[24];
            say(e, 1, what, "%d depths as floats; drawn ones within %s of the plane (x 2^24: %u)", e->w * e->h,
                dec7(a, dmax), (unsigned)(dmax * 16777216.0 + 0.5));
        } else {
            say(e, 1, what, "%d depths as floats", e->w * e->h);
        }
        return 1;
    }
    {
        char a[24], b[24];
        say(e, 0, what, "%d of %d depths wrong, first at %d,%d: %s, want %s", wrong, e->w * e->h, first % e->w,
            first / e->w, dec7(a, buf[first]), dec7(b, zm[first]));
    }
    return 0;
}

/* glReadPixels(GL_DEPTH_COMPONENT) (4.3.2): scissored depth clears and
 * drawn depths read as floats with the y flip, every type under every
 * pack alignment against the conversion of table 4.7, clipping, a read in
 * the middle of a frame as Quake III's flares do, the errors */
static void s_read_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char drawn[GLS_MAX_W * GLS_MAX_H];
    static unsigned char buf[16 * 16 * 4 + 64];
    static const double cz[5] = { 0.0, 0.25, 0.5, 0.75, 1.0 / 3.0 };
    int i, x, y, k, bad = 0, cases = 0;
    unsigned t, a;
    char first[96];
    if (!e->dbits) {
        g->ReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, buf);
        expect_error(e, GL_INVALID_OPERATION, "no depth buffer");
        return;
    }
    zs_projection(e);
    for (i = 0; i < e->w * e->h; i++) drawn[i] = 0;
    clear_to(e, 0, 0, 0, 255);
    zs_clear(e, 0, 0, e->w, e->h, 1.0, 0, GL_DEPTH_BUFFER_BIT);
    /* five clears in bands of the lower half: the y flip and the x order */
    for (k = 0; k < 5; k++) zs_clear(e, 2 + k * 11, 2, 12 + k * 11, 20, cz[k], 0, GL_DEPTH_BUFFER_BIT);
    if (!zcheck(e, "scissored clears 0, 1/4, 1/2, 3/4, 1/3 over 1", NULL, 0)) return;
    /* drawn: a flat quad at 0.3 and one sloped from 0.1 to 0.9 in the upper half */
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    zquad(e, 3, 24, 30, 40, 0.3, 0.3);
    zquad(e, 32, 24, 62, 44, 0.1, 0.9);
    g->Disable(GL_DEPTH_TEST);
    for (y = 24; y < 44 && y < e->h; y++)
        for (x = 3; x < 62 && x < e->w; x++)
            if ((x < 30 && y < 40) || x >= 32) drawn[y * e->w + x] = 1;
    if (!zcheck(e, "quads at 0.3 and from 0.1 to 0.9", drawn, 1.0 / 65536)) return;
    /* every type and alignment on a sub-rectangle over three clears and
     * the sloped quad, against the conversion of the float read of each pixel
     * (table 4.7, rounded; one count of slack, 2^-22 of the range for the
     * 32-bit types) */
    first[0] = 0;
    for (t = 0; t < 7; t++)
        for (a = 1; a <= 8; a *= 2) {
            const int rx = 25, ry = 15, rw = 11, rh = 12;
            static float ref[16 * 16];
            unsigned es = zsizes[t], row = (unsigned)rw * es, stride = es >= a ? row : (row + a - 1) / a * a, j;
            int ok = 1;
            g->PixelStorei(GL_PACK_ALIGNMENT, 4);
            g->ReadPixels(rx, ry, rw, rh, GL_DEPTH_COMPONENT, GL_FLOAT, ref);
            for (j = 0; j < sizeof buf; j++) buf[j] = 0xcd;
            g->PixelStorei(GL_PACK_ALIGNMENT, (GLint)a);
            g->ReadPixels(rx, ry, rw, rh, GL_DEPTH_COMPONENT, ztypes[t], buf);
            cases++;
            for (y = 0; y < rh; y++) {
                for (x = 0; x < rw; x++) {
                    double c = ref[y * rw + x], want, got = elem_of(ztypes[t], buf + y * stride + x * es), slack = 1;
                    switch (ztypes[t]) {
                    case GL_UNSIGNED_BYTE: want = c * 255.0; break;
                    case GL_BYTE: want = (255.0 * c - 1) / 2; break;
                    case GL_UNSIGNED_SHORT: want = c * 65535.0; break;
                    case GL_SHORT: want = (65535.0 * c - 1) / 2; break;
                    case GL_UNSIGNED_INT: want = c * 4294967295.0; slack = 1024; break;
                    case GL_INT: want = (4294967295.0 * c - 1) / 2; slack = 1024; break;
                    default: want = c; slack = 0; break;
                    }
                    if (got < want - slack || got > want + slack) ok = 0;
                }
                for (j = row; j < stride; j++) if (buf[y * stride + j] != 0xcd) ok = 0;
            }
            for (j = stride * (unsigned)rh; j < stride * (unsigned)rh + 16; j++) if (buf[j] != 0xcd) ok = 0;
            if (!ok && !bad) {
                unsigned n = 0;
                const char *q = znames[t];
                while (*q && n < sizeof first - 4) first[n++] = *q++;
                first[n++] = ' ';
                first[n++] = (char)('0' + a);
                first[n] = 0;
            }
            if (!ok) bad++;
        }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    say(e, bad == 0, "11x12 at 25,15: 7 types x 4 alignments", "%d of %d cases wrong%s%s", bad, cases, bad ? ", first " : "",
        first);
    /* over the top right corner: what lies inside is read, the rest kept */
    {
        static float fb[8 * 6];
        int in_ok = 1, kept = 1;
        for (i = 0; i < 8 * 6; i++) fb[i] = -7.0f;
        g->ReadPixels(e->w - 5, e->h - 2, 8, 6, GL_DEPTH_COMPONENT, GL_FLOAT, fb);
        for (y = 0; y < 6; y++)
            for (x = 0; x < 8; x++) {
                int wx = e->w - 5 + x, wy = e->h - 2 + y;
                double d;
                if (wx < e->w && wy < e->h) {
                    d = fb[y * 8 + x] - zm[wy * e->w + wx];
                    if (d < -zstep(e) || d > zstep(e)) in_ok = 0;
                } else if (fb[y * 8 + x] != -7.0f) {
                    kept = 0;
                }
            }
        say(e, in_ok && kept, "8x6 over the top right corner", "inside %s, outside %s", in_ok ? "as cleared" : "differs",
            kept ? "kept" : "written");
    }
    /* Quake III's flare test (tr_flares.c RB_TestFlare): one depth inside
     * the frame, the frame goes on and the next read sees the next draw */
    {
        float z1 = -1, z2 = -1;
        double c[4];
        GLubyte b[4];
        char a[24], b2[24];
        clear_to(e, 0, 0, 0, 255);
        g->ClearDepth(1.0);
        g->Clear(GL_DEPTH_BUFFER_BIT);
        g->Enable(GL_DEPTH_TEST);
        g->DepthFunc(GL_LESS);
        colour_of(1, c, b);
        col(e, b);
        zquad(e, 4, 4, 30, 30, 0.6, 0.6);
        m_rect(e, 4, 4, 30, 30, c);
        g->ReadPixels(10, 10, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z1);
        colour_of(2, c, b);
        col(e, b);
        zquad(e, 8, 8, 20, 20, 0.4, 0.4);
        m_rect(e, 8, 8, 20, 20, c);
        g->ReadPixels(10, 10, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z2);
        colour_of(3, c, b);
        col(e, b);
        zquad(e, 16, 16, 40, 40, 0.5, 0.5);     /* behind the 0.4 quad, in front of the 0.6 one */
        for (y = 16; y < 40; y++)
            for (x = 16; x < 40; x++)
                if (!(x < 20 && y < 20) && x < e->w && y < e->h) m_set(e, x, y, c, 1);
        g->Disable(GL_DEPTH_TEST);
        say(e, z1 > 0.6 - 1.0 / 65536 && z1 < 0.6 + 1.0 / 65536 && z2 > 0.4 - 1.0 / 65536 && z2 < 0.4 + 1.0 / 65536,
            "one depth inside a frame, twice", "%s then %s, want 0.6 then 0.4", dec7(a, z1), dec7(b2, z2));
        check(e, "the frame drawn on after the reads");
    }
    g->ReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_BITMAP, buf);
    expect_error(e, GL_INVALID_ENUM, "GL_BITMAP");
    g->ReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, 0x1234, buf);
    expect_error(e, GL_INVALID_ENUM, "an unknown type");
}

/* glReadPixels(GL_STENCIL_INDEX) (4.3.2): scissored stencil clears and
 * the stencil operations read as bytes with the y flip, every type under
 * every alignment (masked to the type, table 4.6), clipping, and Quake
 * III's r_measureOverdraw: INCR on every fragment, the whole buffer read
 * and summed */
static void s_read_stencil(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char buf[GLS_MAX_W * GLS_MAX_H + 4 * GLS_MAX_H + 64];
    struct op { int x0, y0, x1, y1; GLenum func; int ref; GLenum zpass; };
    static const struct op ops[] = {
        { 4, 4, 30, 20, GL_ALWAYS, 0x5a, GL_REPLACE },
        { 20, 10, 50, 30, GL_ALWAYS, 0, GL_INCR },
        { 10, 15, 40, 40, GL_NOTEQUAL, 0x5a, GL_INVERT },
        { 30, 2, 62, 12, GL_ALWAYS, 0, GL_DECR },
        { 0, 0, 0, 0, 0, 0, 0 },
    };
    int x, y, i, wrong = 0, first = -1, bad = 0, cases = 0;
    unsigned t, a, p, stride;
    char fname[96];
    if (!e->sbits) {
        g->ReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
        expect_error(e, GL_INVALID_OPERATION, "no stencil buffer");
        return;
    }
    clear_to(e, 0, 0, 0, 255);
    zs_clear(e, 0, 0, e->w, e->h, 1.0, 0, GL_STENCIL_BUFFER_BIT);
    zs_clear(e, 1, 1, 9, 9, 1.0, 1, GL_STENCIL_BUFFER_BIT);
    zs_clear(e, 50, 34, 60, 44, 1.0, 0x7f, GL_STENCIL_BUFFER_BIT);
    zs_clear(e, 2, 38, 12, 46, 1.0, 0x80, GL_STENCIL_BUFFER_BIT);
    zs_clear(e, 52, 14, 62, 24, 1.0, 0xff, GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_STENCIL_TEST);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    for (p = 0; ops[p].x1; p++) {
        const struct op *q = &ops[p];
        g->StencilFunc(q->func, q->ref, 255);
        g->StencilOp(GL_KEEP, GL_KEEP, q->zpass);
        g->Rectf((GLfloat)q->x0, (GLfloat)q->y0, (GLfloat)q->x1, (GLfloat)q->y1);
        for (y = q->y0; y < q->y1 && y < e->h; y++)
            for (x = q->x0; x < q->x1 && x < e->w; x++) {
                int *v = &sm[y * e->w + x];
                *v = sop(compare(q->func, q->ref, *v) ? q->zpass : GL_KEEP, *v, q->ref, 255);
            }
    }
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->StencilFunc(GL_ALWAYS, 0, 255);
    g->Disable(GL_STENCIL_TEST);
    /* the whole buffer as bytes, rows aligned to 4 */
    stride = ((unsigned)e->w + 3) & ~3u;
    for (i = 0; i < (int)sizeof buf; i++) buf[i] = 0xcd;
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
    for (y = 0; y < e->h; y++) {
        for (x = 0; x < e->w; x++)
            if (buf[y * stride + x] != sm[y * e->w + x]) {
                if (first < 0) first = y * e->w + x;
                wrong++;
            }
        for (x = e->w; x < (int)stride; x++) if (buf[y * stride + x] != 0xcd) wrong++;
    }
    if (wrong) {
        say(e, 0, "clears, REPLACE, INCR, INVERT, DECR as bytes", "%d wrong, first at %d,%d: %u, want %d", wrong,
            first < 0 ? -1 : first % e->w, first < 0 ? -1 : first / e->w,
            first < 0 ? 0u : (unsigned)buf[(first / e->w) * stride + first % e->w], first < 0 ? 0 : sm[first]);
        return;
    }
    say(e, 1, "clears, REPLACE, INCR, INVERT, DECR as bytes", "%d indices", e->w * e->h);
    /* every type and alignment on a sub-rectangle */
    fname[0] = 0;
    for (t = 0; t < 7; t++)
        for (a = 1; a <= 8; a *= 2) {
            const int rx = 3, ry = 13, rw = 13, rh = 9;
            unsigned es = zsizes[t], row = (unsigned)rw * es, st = es >= a ? row : (row + a - 1) / a * a, j;
            int ok = 1;
            for (j = 0; j < sizeof buf; j++) buf[j] = 0xcd;
            g->PixelStorei(GL_PACK_ALIGNMENT, (GLint)a);
            g->ReadPixels(rx, ry, rw, rh, GL_STENCIL_INDEX, ztypes[t], buf);
            cases++;
            for (y = 0; y < rh; y++) {
                for (x = 0; x < rw; x++) {
                    int v = sm[(ry + y) * e->w + rx + x];
                    double want = ztypes[t] == GL_BYTE ? (double)(v & 0x7f) : (double)v;
                    if (elem_of(ztypes[t], buf + y * st + x * es) != want) ok = 0;
                }
                for (j = row; j < st; j++) if (buf[y * st + j] != 0xcd) ok = 0;
            }
            for (j = st * (unsigned)rh; j < st * (unsigned)rh + 16; j++) if (buf[j] != 0xcd) ok = 0;
            if (!ok && !bad) {
                unsigned n = 0;
                const char *q = znames[t];
                while (*q && n < sizeof fname - 4) fname[n++] = *q++;
                fname[n++] = ' ';
                fname[n++] = (char)('0' + a);
                fname[n] = 0;
            }
            if (!ok) bad++;
        }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    say(e, bad == 0, "13x9 at 3,13: 7 types x 4 alignments", "%d of %d cases wrong%s%s", bad, cases, bad ? ", first " : "",
        fname);
    /* over the bottom left corner */
    {
        int in_ok = 1, kept = 1;
        for (i = 0; i < 8 * 8; i++) buf[i] = 0xcd;
        g->PixelStorei(GL_PACK_ALIGNMENT, 1);
        g->ReadPixels(-3, -5, 8, 8, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
        g->PixelStorei(GL_PACK_ALIGNMENT, 4);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                int wx = x - 3, wy = y - 5;
                if (wx >= 0 && wy >= 0) {
                    if (buf[y * 8 + x] != sm[wy * e->w + wx]) in_ok = 0;
                } else if (buf[y * 8 + x] != 0xcd) {
                    kept = 0;
                }
            }
        say(e, in_ok && kept, "8x8 over the bottom left corner", "inside %s, outside %s", in_ok ? "as drawn" : "differs",
            kept ? "kept" : "written");
    }
    /* r_measureOverdraw (tr_backend.c RB_SwapBuffers): overlapping
     * rectangles with INCR, the indices summed */
    {
        unsigned long sum = 0, want = 0;
        clear_to(e, 0, 0, 0, 255);
        g->ClearStencil(0);
        g->Clear(GL_STENCIL_BUFFER_BIT);
        g->Enable(GL_STENCIL_TEST);
        g->StencilFunc(GL_ALWAYS, 0, ~0u);
        g->StencilOp(GL_KEEP, GL_INCR, GL_INCR);
        g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        for (i = 0; i < 6; i++) {
            int x0 = 2 + i * 6, y0 = 3 + i * 4, x1 = x0 + 24, y1 = y0 + 18;
            g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
            if (x1 > e->w) x1 = e->w;
            if (y1 > e->h) y1 = e->h;
            want += (unsigned long)(x1 - x0) * (unsigned long)(y1 - y0);
        }
        g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        g->Disable(GL_STENCIL_TEST);
        for (i = 0; i < (int)sizeof buf; i++) buf[i] = 0;
        g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, buf);
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) sum += buf[y * stride + x];
        say(e, sum == want, "Quake III's overdraw count", "%u fragments, want %u", (unsigned)sum, (unsigned)want);
    }
    g->ReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, 0x1234, buf);
    expect_error(e, GL_INVALID_ENUM, "an unknown type");
}

/* ------------------------------------------------------------ lists (G9) */

/* Display lists (5.4) as far as Quake III uses them: glCallList of a list
 * that is not defined does nothing and is no error (Quake III calls it for
 * a surface type no shipped map has), between glBegin and glEnd too;
 * glCallLists the same in every type; glIsList, glDeleteLists of names
 * that are no lists. gl/ defines no lists (glNewList is not implemented):
 * the scene uses no list a program made. */
static void s_lists_undefined(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum types[10] = { GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT,
                                      GL_FLOAT, GL_2_BYTES, GL_3_BYTES, GL_4_BYTES };
    static const unsigned char names[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    double c[4];
    GLubyte b[4];
    GLenum err;
    GLboolean is;
    unsigned k;
    clear_to(e, 0, 0, 0, 255);
    colour_of(1, c, b);
    col(e, b);
    g->Rectf(2, 2, 20, 20);
    m_rect(e, 2, 2, 20, 20, c);
    g->CallList(1);                     /* not 0: Mesa says GL_INVALID_VALUE for it, GL 1.1 names no error */
    g->CallList(0xffffffffu);
    for (k = 0; k < 10; k++) g->CallLists(3, types[k], names);
    g->CallLists(0, GL_UNSIGNED_BYTE, names);
    is = (GLboolean)(g->IsList(1) | g->IsList(0));
    g->DeleteLists(1, 4);
    g->DeleteLists(0, 0);
    err = g->GetError();
    say(e, err == GL_NO_ERROR && !is, "glCallList, glCallLists in 10 types, glIsList, glDeleteLists",
        "glGetError %x, glIsList %s", err, is ? "TRUE" : "FALSE");
    while (g->GetError() != GL_NO_ERROR) { }
    /* inside glBegin/glEnd: the primitive goes on as if nothing was called */
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex2f(24, 4);
    g->CallList(3);
    g->Vertex2f(44, 4);
    g->CallLists(2, GL_UNSIGNED_BYTE, names);
    g->Vertex2f(44, 24);
    g->Vertex2f(24, 24);
    g->End();
    m_rect(e, 24, 4, 44, 24, c);
    expect_error(e, GL_NO_ERROR, "inside glBegin/glEnd");
    check(e, "the pictures drawn around the calls");
    g->CallLists(-1, GL_UNSIGNED_BYTE, names);
    expect_error(e, GL_INVALID_VALUE, "glCallLists of -1 lists");
    g->CallLists(1, GL_DOUBLE, names);
    expect_error(e, GL_INVALID_ENUM, "glCallLists of GL_DOUBLE");
    g->DeleteLists(1, -1);
    expect_error(e, GL_INVALID_VALUE, "glDeleteLists of a range -1");
}

/* ------------------------------------------------------------ the list */

/* ------------------------------------------------------------ tex */

/* The texture model (GL 1.1 3.8): a texture's levels as the components
 * its base format has (L and I in [0], A in [3], RGB in [0..2]), sampled
 * by GL's rules for the wraps (3.8.5), the filters and the level (3.8.6,
 * 3.8.7), with the card's linear weights (rounded half up to 1/256 an
 * axis, the bilinear corner rule; docs/hw/3d.md "Filtering weights"), and
 * the environment of table 3.11 on the fragment's colour. Nothing here
 * knows how the driver stores a texel (struct mt: scenes_int.h). */

static struct mt mtex;

static void mt_init(struct mt *t, int w, int h, int base)
{
    int k;
    t->w = w;
    t->h = h;
    t->nlvl = 1;
    t->base = base;
    t->minf = GL_NEAREST_MIPMAP_LINEAR;
    t->magf = GL_LINEAR;
    t->ws = t->wt = GL_REPEAT;
    for (k = 0; k < 4; k++) t->border[k] = 0;
}

/* texel (i, j) of level l as doubles; i or j outside the level: the
 * border colour (only GL_CLAMP to the letter and GL 1.3's
 * GL_CLAMP_TO_BORDER reach outside) */
static void mt_texel(const struct mt *t, int l, int i, int j, double o[4])
{
    int w = t->w >> l, h = t->h >> l, k;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (i < 0 || j < 0 || i >= w || j >= h) {
        for (k = 0; k < 4; k++) o[k] = t->border[k];
        return;
    }
    for (k = 0; k < 4; k++) o[k] = t->tx[l][(j * w + i) * 4 + k] / 255.0;
}

static int imod(int a, int n)
{
    int r = a % n;
    return r < 0 ? r + n : r;
}

static double ffloor(double v)
{
    double f = (double)(long)v;
    return f > v ? f - 1 : f;
}

/* one texel index of a coordinate u (in texels) on an axis of n texels;
 * GL 1.4's GL_MIRRORED_REPEAT (3.8.7: mirror(f), then clamped to the
 * edge) as the index mirrored in each second period, which is the same
 * texel under NEAREST and the same pair and weights under LINEAR */
static int wrap_i(const struct gls *e, GLenum wrap, int i, int n)
{
    if (wrap == GL_REPEAT) return imod(i, n);
    if (wrap == GL_MIRRORED_REPEAT) {
        int m = imod(i, 2 * n);
        return m < n ? m : 2 * n - 1 - m;
    }
    if (wrap == GL_CLAMP && e->clamp_spec) return i;    /* outside: the border (mt_texel) */
    if (wrap == GL_CLAMP_TO_BORDER) return i;           /* GL 1.3 3.8.5: likewise */
    return i < 0 ? 0 : i >= n ? n - 1 : i;              /* clamp-to-edge (D3) */
}

/* level l at (s, t), with filter f (GL_NEAREST or GL_LINEAR) */
static void mt_level(const struct gls *e, const struct mt *t, int l, double s, double tt, GLenum f, double o[4])
{
    int w = t->w >> l, h = t->h >> l, k;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (t->ws == GL_CLAMP) s = s < 0 ? 0 : s > 1 ? 1 : s;        /* 3.8.5 */
    if (t->wt == GL_CLAMP) tt = tt < 0 ? 0 : tt > 1 ? 1 : tt;
    if (f == GL_NEAREST) {
        int i = (int)ffloor(s * w), j = (int)ffloor(tt * h);
        /* s = 1 takes the last texel (3.17); beyond 1 GL_CLAMP_TO_BORDER's border */
        if (t->ws != GL_REPEAT && t->ws != GL_MIRRORED_REPEAT && i >= w && (t->ws != GL_CLAMP_TO_BORDER || s <= 1))
            i = w - 1;
        if (t->wt != GL_REPEAT && t->wt != GL_MIRRORED_REPEAT && j >= h && (t->wt != GL_CLAMP_TO_BORDER || tt <= 1))
            j = h - 1;
        mt_texel(t, l, wrap_i(e, t->ws, i, w), wrap_i(e, t->wt, j, h), o);
    } else {
        double u = s * w - 0.5, v = tt * h - 0.5, c00[4], c10[4], c01[4], c11[4];
        int i0 = (int)ffloor(u), j0 = (int)ffloor(v);
        int A = (int)((u - i0) * 256.0 + 0.5), B = (int)((v - j0) * 256.0 + 0.5);
        int w11 = (A * B + 128) / 256, w10 = A - w11, w01 = B - w11, w00 = 256 - A - B + w11;
        mt_texel(t, l, wrap_i(e, t->ws, i0, w), wrap_i(e, t->wt, j0, h), c00);
        mt_texel(t, l, wrap_i(e, t->ws, i0 + 1, w), wrap_i(e, t->wt, j0, h), c10);
        mt_texel(t, l, wrap_i(e, t->ws, i0, w), wrap_i(e, t->wt, j0 + 1, h), c01);
        mt_texel(t, l, wrap_i(e, t->ws, i0 + 1, w), wrap_i(e, t->wt, j0 + 1, h), c11);
        for (k = 0; k < 4; k++) o[k] = (w00 * c00[k] + w10 * c10[k] + w01 * c01[k] + w11 * c11[k]) / 256.0;
    }
}

/* the texture at (s, t) and level of detail lambda (3.8.6, 3.8.7; c = 0:
 * the scenes keep away from lambda in (0, 0.5]) */
static void mt_sample(const struct gls *e, const struct mt *t, double s, double tt, double lambda, double o[4])
{
    int q = t->nlvl - 1, d, k;
    GLenum f = t->minf;
    if (lambda <= 0 || f == GL_NEAREST || f == GL_LINEAR) {
        mt_level(e, t, 0, s, tt, lambda <= 0 ? t->magf : f, o);
        return;
    }
    if (f == GL_NEAREST_MIPMAP_NEAREST || f == GL_LINEAR_MIPMAP_NEAREST) {
        d = lambda <= 0.5 ? 0 : (int)ffloor(lambda + 0.5);
        if (d > q) d = q;
        mt_level(e, t, d, s, tt, f == GL_NEAREST_MIPMAP_NEAREST ? GL_NEAREST : GL_LINEAR, o);
    } else {
        double a[4], b[4], fr;
        int d1;
        d = (int)ffloor(lambda);
        fr = lambda - d;
        if (d >= q) { d = q; fr = 0; }
        d1 = d + 1 > q ? q : d + 1;
        mt_level(e, t, d, s, tt, f == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR, a);
        mt_level(e, t, d1, s, tt, f == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR, b);
        for (k = 0; k < 4; k++) o[k] = a[k] * (1 - fr) + b[k] * fr;
    }
}

/* table 3.11: the fragment f after the texture t (components as above)
 * of base `base` in `mode`, environment colour c */
static void m_env(GLenum mode, int base, const double *f, const double *t, const double *c, double *o)
{
    int k;
    double L = t[0], A = t[3];
    for (k = 0; k < 4; k++) o[k] = f[k];
    switch (base) {
    case MB_A:
        if (mode == GL_REPLACE) o[3] = A;
        else if (mode == GL_MODULATE || mode == GL_BLEND) o[3] = f[3] * A;
        break;                                          /* DECAL: undefined; the scenes do not draw it */
    case MB_L:
    case MB_LA:
        for (k = 0; k < 3; k++)
            o[k] = mode == GL_REPLACE ? L : mode == GL_MODULATE ? f[k] * L : mode == GL_BLEND ? f[k] * (1 - L) + c[k] * L : f[k];
        if (base == MB_LA) o[3] = mode == GL_REPLACE ? A : mode == GL_DECAL ? f[3] : f[3] * A;
        break;
    case MB_I:
        for (k = 0; k < 4; k++)
            o[k] = mode == GL_REPLACE ? L : mode == GL_MODULATE ? f[k] * L : mode == GL_BLEND ? f[k] * (1 - L) + c[k] * L : f[k];
        break;
    default:                                            /* RGB, RGBA */
        for (k = 0; k < 3; k++)
            o[k] = mode == GL_REPLACE ? t[k] : mode == GL_MODULATE ? f[k] * t[k]
                 : mode == GL_DECAL ? (base == MB_RGB ? t[k] : f[k] * (1 - A) + t[k] * A) : f[k] * (1 - t[k]) + c[k] * t[k];
        if (base == MB_RGBA && mode != GL_DECAL) o[3] = mode == GL_REPLACE ? A : f[3] * A;
        break;
    }
}

/* what the drawable holds after a fragment c is blended with SRC_ALPHA,
 * ONE_MINUS_SRC_ALPHA over the stored colour dst (bytes as read back) */
static void m_over(const struct gls *e, const double *c, const int *bg, double *o)
{
    int k;
    for (k = 0; k < 4; k++) {
        double d = bits_of(e, k) ? qdraw(bg[k] / 255.0, bits_of(e, k)) / 255.0 : 1.0;
        o[k] = c[k] * c[3] + d * (1 - c[3]);
        if (o[k] > 1) o[k] = 1;
    }
}

/* a textured quad over window pixels [x0, x1) x [y0, y1), texture
 * coordinates (s0, t0) at its lower left and (s1, t1) at its upper right */
static void tquad(struct gls *e, double x0, double y0, double x1, double y1, double s0, double t0, double s1, double t1)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    g->TexCoord2f((GLfloat)s0, (GLfloat)t0); vtx(e, x0, y0);
    g->TexCoord2f((GLfloat)s1, (GLfloat)t0); vtx(e, x1, y0);
    g->TexCoord2f((GLfloat)s1, (GLfloat)t1); vtx(e, x1, y1);
    g->TexCoord2f((GLfloat)s0, (GLfloat)t1); vtx(e, x0, y1);
    g->End();
}

/* the model of tquad (integer pixel edges): the texture sampled at every
 * centre, the environment on fragment colour f, then `blend_bg` (not
 * NULL: blended over that stored colour), at tolerance `how` */
static void m_tquad(struct gls *e, const struct mt *t, int x0, int y0, int x1, int y1, double s0, double t0, double s1,
                    double t1, double lambda, GLenum mode, const double *f, const double *cc, const int *blend_bg, int how)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double s = s0 + (x + 0.5 - x0) / (x1 - x0) * (s1 - s0), tt = t0 + (y + 0.5 - y0) / (y1 - y0) * (t1 - t0);
            double tx[4], c[4], o[4];
            int k;
            mt_sample(e, t, s, tt, lambda, tx);
            m_env(mode, t->base, f, tx, cc, c);
            if (blend_bg) m_over(e, c, blend_bg, o);
            else for (k = 0; k < 4; k++) o[k] = c[k];
            m_set(e, x, y, o, how);
        }
}

/* the bytes of a client image of format fmt from the model's level l (the
 * components the format has; L of an RGB(A) image is R) */
static unsigned put_px(GLenum fmt, const unsigned char *m, unsigned char *o)
{
    switch (fmt) {
    case GL_LUMINANCE: case GL_ALPHA: o[0] = fmt == GL_ALPHA ? m[3] : m[0]; return 1;
    case GL_LUMINANCE_ALPHA: o[0] = m[0]; o[1] = m[3]; return 2;
    case GL_RGB: o[0] = m[0]; o[1] = m[1]; o[2] = m[2]; return 3;
    default: o[0] = m[0]; o[1] = m[1]; o[2] = m[2]; o[3] = m[3]; return 4;
    }
}

/* glTexImage2D of the model's level l in client format fmt, unsigned
 * bytes, rows padded to the unpack alignment of 4 */
static void tex_upload(struct gls *e, const struct mt *t, int l, GLint internal, GLenum fmt)
{
    static unsigned char img[MT_MAX * MT_MAX * 4 + 64];
    int w = t->w >> l, h = t->h >> l, x, y;
    unsigned n = 0, stride;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    stride = (unsigned)w * (fmt == GL_RGBA ? 4 : fmt == GL_RGB ? 3 : fmt == GL_LUMINANCE_ALPHA ? 2 : 1);
    stride = (stride + 3) & ~3u;
    for (y = 0; y < h; y++)
        for (x = 0, n = (unsigned)y * stride; x < w; x++) n += put_px(fmt, &t->tx[l][(y * w + x) * 4], img + n);
    e->gl.TexImage2D(GL_TEXTURE_2D, l, internal, w, h, 0, fmt, GL_UNSIGNED_BYTE, img);
}

static void tex_params(struct gls *e, const struct mt *t)
{
    const struct gls_gl *g = &e->gl;
    GLfloat b[4];
    int k;
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)t->minf);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)t->magf);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)t->ws);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)t->wt);
    for (k = 0; k < 4; k++) b[k] = (GLfloat)t->border[k];
    g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, b);
}

/* the model's components of a texel of base `base` from RGBA bytes (what a
 * texture of that internal format keeps of an RGBA image, table 3.15) */
static void keep(int base, unsigned char *px)
{
    if (base == MB_A) px[0] = px[1] = px[2] = 0;
    if (base == MB_L || base == MB_I) { px[1] = px[2] = 0; px[3] = base == MB_I ? px[0] : 255; }
    if (base == MB_LA) px[1] = px[2] = 0;
    if (base == MB_RGB) px[3] = 255;
}

/* a texel of distinct bytes (the palette and between) */
static unsigned char tbyte(int i, int k)
{
    static const unsigned char v[11] = { 0, 255, 32, 224, 64, 192, 96, 160, 128, 16, 240 };
    return v[(i * 3 + k * 5 + i / 4) % 11];
}

static const double frag_c[4] = { 96 / 255.0, 160 / 255.0, 224 / 255.0, 192 / 255.0 };
static const double env_c[4] = { 255 / 255.0, 64 / 255.0, 32 / 255.0, 128 / 255.0 };
static const int bg_c[4] = { 64, 128, 32, 64 };

static void set_frag(struct gls *e)
{
    e->gl.Color4f((GLfloat)frag_c[0], (GLfloat)frag_c[1], (GLfloat)frag_c[2], (GLfloat)frag_c[3]);
}

/* formats: every internal format family from the client formats the
 * games and GL 1.1 give, GL_REPLACE, a 4 x 4 texture drawn texel for
 * pixel (centres on centres: the filter does not matter); each cell again
 * blended with its alpha over the background, so alpha shows on a
 * drawable without alpha bits too */
static void s_tex_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; GLenum fmt; int base, how; } f[] = {
        { GL_RGBA8, GL_RGBA, MB_RGBA, 2 }, { 4, GL_RGBA, MB_RGBA, 2 }, { GL_RGBA, GL_RGBA, MB_RGBA, 2 },
        { GL_RGBA4, GL_RGBA, MB_RGBA, 3 }, { GL_RGB5_A1, GL_RGBA, MB_RGBA, 3 }, { GL_RGB8, GL_RGB, MB_RGB, 2 },
        { 3, GL_RGB, MB_RGB, 2 }, { GL_RGB5, GL_RGB, MB_RGB, 3 }, { GL_RGB, GL_RGBA, MB_RGB, 2 },
        { GL_RGBA, GL_RGB, MB_RGBA, 2 }, { GL_LUMINANCE8, GL_LUMINANCE, MB_L, 2 }, { 1, GL_LUMINANCE, MB_L, 2 },
        { GL_LUMINANCE, GL_RGBA, MB_L, 2 }, { GL_ALPHA8, GL_ALPHA, MB_A, 2 }, { GL_ALPHA, GL_RGBA, MB_A, 2 },
        { GL_INTENSITY8, GL_LUMINANCE, MB_I, 2 }, { GL_INTENSITY, GL_RGBA, MB_I, 2 },
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, MB_LA, 2 }, { 2, GL_LUMINANCE_ALPHA, MB_LA, 2 },
        { GL_LUMINANCE_ALPHA, GL_RGBA, MB_LA, 2 }, { GL_RGBA, GL_LUMINANCE, MB_RGBA, 2 },
        { GL_RGBA, GL_LUMINANCE_ALPHA, MB_RGBA, 2 }, { GL_RGB, GL_LUMINANCE, MB_RGB, 2 }, { GL_RGBA, GL_ALPHA, MB_RGBA, 2 },
    };
    unsigned i, k;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
        g->Enable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        if (pass) {
            g->Enable(GL_BLEND);
            g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        set_frag(e);
        for (i = 0; i < sizeof f / sizeof f[0]; i++) {
            int x = 1 + (int)(i % 12) * 5, y = 1 + (int)(i / 12) * 5, j;
            if (x + 4 > e->w || y + 4 > e->h) continue;
            mt_init(&mtex, 4, 4, f[i].base);
            mtex.minf = mtex.magf = GL_NEAREST;
            /* the client image's components, then what the format keeps:
             * a luminance image gives R = G = B = L, an alpha image A */
            for (j = 0; j < 16; j++) {
                unsigned char *px = &mtex.tx[0][j * 4];
                for (k = 0; k < 4; k++) px[k] = tbyte(j + (int)i, (int)k);
                if (f[i].fmt == GL_LUMINANCE || f[i].fmt == GL_LUMINANCE_ALPHA) { px[1] = px[2] = px[0]; if (f[i].fmt == GL_LUMINANCE) px[3] = 255; }
                if (f[i].fmt == GL_ALPHA) px[0] = px[1] = px[2] = 0;
                if (f[i].fmt == GL_RGB) px[3] = 255;
            }
            g->BindTexture(GL_TEXTURE_2D, 200 + i);
            tex_params(e, &mtex);
            tex_upload(e, &mtex, 0, f[i].internal, f[i].fmt);
            for (j = 0; j < 16; j++) keep(f[i].base, &mtex.tx[0][j * 4]);
            tquad(e, x, y, x + 4, y + 4, 0, 0, 1, 1);
            m_tquad(e, &mtex, x, y, x + 4, y + 4, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, pass ? bg_c : NULL, f[i].how);
        }
        g->Disable(GL_BLEND);
        g->Disable(GL_TEXTURE_2D);
        check(e, pass ? "24 internal and client formats, GL_REPLACE, blended by their alpha"
                      : "24 internal and client formats, GL_REPLACE");
    }
    for (i = 0; i < sizeof f / sizeof f[0]; i++) {
        GLuint n = 200 + i;
        g->DeleteTextures(1, &n);
    }
}

/* the environment: GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE on every
 * base format (DECAL only where GL defines it: RGB, RGBA), a 2 x 2
 * texture magnified twice by GL_NEAREST, with GL_TEXTURE_ENV_COLOR for
 * GL_BLEND; then blended over the background */
static void s_tex_env(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[4] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    static const struct { GLint internal; int base; } b[6] = {
        { GL_ALPHA, MB_A }, { GL_LUMINANCE, MB_L }, { GL_LUMINANCE_ALPHA, MB_LA }, { GL_INTENSITY, MB_I },
        { GL_RGB, MB_RGB }, { GL_RGBA, MB_RGBA } };
    GLfloat cc[4];
    unsigned m, i, n = 0, k;
    int pass, j;
    for (k = 0; k < 4; k++) cc[k] = (GLfloat)env_c[k];
    for (pass = 0; pass < 2; pass++) {
        clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
        g->Enable(GL_TEXTURE_2D);
        g->TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, cc);
        if (pass) {
            g->Enable(GL_BLEND);
            g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        set_frag(e);
        n = 0;
        for (i = 0; i < 6; i++) {
            mt_init(&mtex, 2, 2, b[i].base);
            mtex.minf = mtex.magf = GL_NEAREST;
            for (j = 0; j < 4; j++)
                for (k = 0; k < 4; k++) mtex.tx[0][j * 4 + k] = tbyte(j * 2 + (int)i, (int)k);
            g->BindTexture(GL_TEXTURE_2D, 300 + i);
            tex_params(e, &mtex);
            tex_upload(e, &mtex, 0, b[i].internal, GL_RGBA);
            for (j = 0; j < 4; j++) keep(b[i].base, &mtex.tx[0][j * 4]);
            for (m = 0; m < 4; m++) {
                int x, y;
                if (modes[m] == GL_DECAL && b[i].base != MB_RGB && b[i].base != MB_RGBA) continue;
                x = 1 + (int)(n % 12) * 5;
                y = 1 + (int)(n / 12) * 5;
                n++;
                g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)modes[m]);
                tquad(e, x, y, x + 4, y + 4, 0, 0, 1, 1);
                m_tquad(e, &mtex, x, y, x + 4, y + 4, 0, 0, 1, 1, -1, modes[m], frag_c, env_c, pass ? bg_c : NULL, 2);
            }
        }
        g->Disable(GL_BLEND);
        g->Disable(GL_TEXTURE_2D);
        check(e, pass ? "4 modes on 6 base formats, blended by their alpha" : "4 modes on 6 base formats");
    }
    for (i = 0; i < 6; i++) {
        GLuint t = 300 + i;
        g->DeleteTextures(1, &t);
    }
}

/* a 4 x 4 texture of distinct texels */
static void mt_pattern(struct mt *t, int w, int h, int seed)
{
    int j, k;
    for (j = 0; j < w * h; j++)
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = tbyte(j + seed, k);
    for (j = 0; j < w * h; j++) t->tx[0][j * 4 + 3] = 255;
}

/* the filters: magnified eight times by GL_LINEAR (with GL_REPEAT across
 * the edges) and six times by GL_NEAREST half a texel off, minified twice
 * by GL_LINEAR and GL_NEAREST without mipmaps (between texel centres; a
 * quarter texel off) */
static void s_tex_filter(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLenum f; int x, y, size, w; double s0, t0, s1, t1, lambda; } c[5] = {
        { GL_LINEAR, 0, 8, 32, 4, 0, 0, 1, 1, -3 },
        { GL_NEAREST, 32, 24, 24, 4, 0.125, 0.125, 1.125, 1.125, -2.585 },
        { GL_LINEAR, 32, 0, 8, 16, 0, 0, 1, 1, 1 },
        { GL_NEAREST, 40, 0, 8, 16, 0.25 / 16, 0.25 / 16, 1 + 0.25 / 16, 1 + 0.25 / 16, 1 },
        { GL_LINEAR, 48, 0, 8, 16, 0.25 / 16, 0.5 / 16, 1 + 0.25 / 16, 1 + 0.5 / 16, 1 },
    };
    unsigned i;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 400);
    for (i = 0; i < 5; i++) {
        if (c[i].x + c[i].size > e->w || c[i].y + c[i].size > e->h) continue;
        mt_init(&mtex, c[i].w, c[i].w, MB_RGB);
        mt_pattern(&mtex, c[i].w, c[i].w, (int)i * 7);
        mtex.minf = mtex.magf = c[i].f;
        tex_params(e, &mtex);
        tex_upload(e, &mtex, 0, GL_RGB, GL_RGB);
        tquad(e, c[i].x, c[i].y, c[i].x + c[i].size, c[i].y + c[i].size, c[i].s0, c[i].t0, c[i].s1, c[i].t1);
        m_tquad(e, &mtex, c[i].x, c[i].y, c[i].x + c[i].size, c[i].y + c[i].size, c[i].s0, c[i].t0, c[i].s1, c[i].t1,
                c[i].lambda, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "LINEAR and NEAREST magnified 8x and 6x (REPEAT), minified 2x");
    {
        GLuint t = 400;
        g->DeleteTextures(1, &t);
    }
}

/* mipmaps given level by level (each level a colour of its own), every
 * minification filter at levels of detail from -1 to 7 (8x8 quads with
 * texture coordinates scaled by 2^lambda) */
static void s_tex_mipmap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLenum f; double lambda; } c[] = {
        { GL_NEAREST_MIPMAP_NEAREST, 1 }, { GL_NEAREST_MIPMAP_NEAREST, 2 }, { GL_NEAREST_MIPMAP_NEAREST, 3 },
        { GL_NEAREST_MIPMAP_NEAREST, 4 }, { GL_NEAREST_MIPMAP_NEAREST, 5 }, { GL_NEAREST_MIPMAP_NEAREST, 6 },
        { GL_NEAREST_MIPMAP_NEAREST, 7.25 }, { GL_NEAREST_MIPMAP_NEAREST, 1.25 }, { GL_NEAREST_MIPMAP_NEAREST, 1.75 },
        { GL_NEAREST_MIPMAP_NEAREST, 3.3 }, { GL_LINEAR_MIPMAP_NEAREST, 2 }, { GL_LINEAR_MIPMAP_NEAREST, 2.75 },
        { GL_NEAREST_MIPMAP_LINEAR, 1.5 }, { GL_NEAREST_MIPMAP_LINEAR, 2.25 }, { GL_LINEAR_MIPMAP_LINEAR, 3.5 },
        { GL_LINEAR_MIPMAP_LINEAR, 4.75 }, { GL_LINEAR_MIPMAP_LINEAR, 6.5 }, { GL_LINEAR_MIPMAP_LINEAR, -1 },
        { GL_LINEAR, 2.5 }, { GL_NEAREST, 3 },
    };
    static const unsigned char lc[7][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 },
                                            { 0, 255, 255 }, { 255, 0, 255 }, { 128, 128, 128 } };
    unsigned i;
    int l, j;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 401);
    mt_init(&mtex, 64, 64, MB_RGB);
    mtex.nlvl = 7;
    for (l = 0; l < 7; l++) {
        int n = (64 >> l) * (64 >> l);
        for (j = 0; j < n; j++) {
            mtex.tx[l][j * 4] = lc[l][0];
            mtex.tx[l][j * 4 + 1] = lc[l][1];
            mtex.tx[l][j * 4 + 2] = lc[l][2];
            mtex.tx[l][j * 4 + 3] = 255;
        }
        tex_upload(e, &mtex, l, GL_RGB8, GL_RGBA);
    }
    for (i = 0; i < sizeof c / sizeof c[0]; i++) {
        int x = 1 + (int)(i % 7) * 9, y = 1 + (int)(i / 7) * 9;
        double sc = 8.0 / 64.0, k = 1;
        if (x + 8 > e->w || y + 8 > e->h) continue;
        mtex.minf = c[i].f;
        mtex.magf = GL_LINEAR;
        tex_params(e, &mtex);
        /* 2^lambda texels a pixel */
        {
            double lam = c[i].lambda;
            int n;
            if (lam >= 0) { for (n = 0; n < (int)lam; n++) k *= 2; }
            else { for (n = 0; n < (int)-lam; n++) k /= 2; }
            lam -= (int)lam;
            if (lam > 0) k *= lam == 0.25 ? 1.189207115 : lam == 0.5 ? 1.414213562 : lam == 0.75 ? 1.681792831 : 1.231144413;
        }
        tquad(e, x, y, x + 8, y + 8, 0, 0, sc * k, sc * k);
        m_tquad(e, &mtex, x, y, x + 8, y + 8, 0, 0, sc * k, sc * k, c[i].lambda, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "the six minification filters at levels of detail -1 .. 7.25");
    {
        GLuint t = 401;
        g->DeleteTextures(1, &t);
    }
}

/* the wraps: GL_REPEAT and GL_CLAMP on s and t, GL_NEAREST from -1 to 2;
 * then GL_LINEAR at the edges of a GL_CLAMP texture with a border colour
 * (by the plan's D3 GL_CLAMP is clamp-to-edge: no border; under
 * GlClampSpec the border is blended in) and GL_REPEAT's edges */
static void s_tex_wrap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum w[4][2] = { { GL_REPEAT, GL_REPEAT }, { GL_CLAMP, GL_CLAMP }, { GL_REPEAT, GL_CLAMP },
                                    { GL_CLAMP, GL_REPEAT } };
    unsigned i;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 402);
    mt_init(&mtex, 4, 4, MB_RGB);
    mt_pattern(&mtex, 4, 4, 3);
    mtex.minf = mtex.magf = GL_NEAREST;
    mtex.border[0] = 1;
    mtex.border[2] = 1;
    mtex.border[3] = 1;
    tex_upload(e, &mtex, 0, GL_RGB, GL_RGB);
    for (i = 0; i < 4; i++) {
        int x = 1 + (int)(i % 2) * 26, y = (int)(i / 2) * 24;
        mtex.ws = w[i][0];
        mtex.wt = w[i][1];
        tex_params(e, &mtex);
        tquad(e, x, y, x + 24, y + 24, -1, -1, 2, 2);
        m_tquad(e, &mtex, x, y, x + 24, y + 24, -1, -1, 2, 2, -1, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "REPEAT and CLAMP on s and t, NEAREST, s and t from -1 to 2");
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    mtex.minf = mtex.magf = GL_LINEAR;
    for (i = 0; i < 2; i++) {
        int x = 1 + (int)i * 30;
        mtex.ws = mtex.wt = i ? GL_REPEAT : GL_CLAMP;
        tex_params(e, &mtex);
        tquad(e, x, 4, x + 28, 32, -0.125, -0.125, 1.625, 1.625);
        m_tquad(e, &mtex, x, 4, x + 28, 32, -0.125, -0.125, 1.625, 1.625, -2, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, e->clamp_spec ? "LINEAR at the edges: GL_CLAMP to the letter (the border blended in), GL_REPEAT"
                           : "LINEAR at the edges: GL_CLAMP as clamp-to-edge (D3: no border), GL_REPEAT");
    {
        GLuint t = 402;
        g->DeleteTextures(1, &t);
    }
}

/* sub-images, and changes between two draws of one frame: each draw
 * samples what the texture held when it was drawn */
static void s_tex_subimage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char img[16 * 16 * 4];
    int x, y, k;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->BindTexture(GL_TEXTURE_2D, 403);
    mt_init(&mtex, 16, 16, MB_RGBA);
    mtex.minf = mtex.magf = GL_NEAREST;
    for (k = 0; k < 256; k++) {
        mtex.tx[0][k * 4] = tbyte(k, 0);
        mtex.tx[0][k * 4 + 1] = tbyte(k, 1);
        mtex.tx[0][k * 4 + 2] = tbyte(k, 2);
        mtex.tx[0][k * 4 + 3] = 255;
    }
    tex_params(e, &mtex);
    tex_upload(e, &mtex, 0, GL_RGBA8, GL_RGBA);
    tquad(e, 0, 8, 32, 40, 0, 0, 1, 1);
    m_tquad(e, &mtex, 0, 8, 32, 40, 0, 0, 1, 1, -1, GL_REPLACE, frag_c, env_c, NULL, 2);
    /* RGB bytes, 3 x 5 at (2, 9), rows of 9 bytes under alignment 1 */
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (y = 0; y < 5; y++)
        for (x = 0; x < 3; x++) {
            unsigned char *m = &mtex.tx[0][((9 + y) * 16 + 2 + x) * 4];
            img[(y * 3 + x) * 3] = m[0] = (unsigned char)(250 - x * 40);
            img[(y * 3 + x) * 3 + 1] = m[1] = (unsigned char)(y * 50);
            img[(y * 3 + x) * 3 + 2] = m[2] = 128;
            m[3] = 255;
        }
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 2, 9, 3, 5, GL_RGB, GL_UNSIGNED_BYTE, img);
    /* RGBA bytes, a whole row at the top, and one texel in the corner */
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (x = 0; x < 16; x++) {
        unsigned char *m = &mtex.tx[0][(15 * 16 + x) * 4];
        for (k = 0; k < 4; k++) img[x * 4 + k] = m[k] = (unsigned char)(k == 3 ? 255 : x * 16 + k * 5);
    }
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 15, 16, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    img[0] = 0; img[1] = 255; img[2] = 0; img[3] = 255;
    mtex.tx[0][15 * 4] = 0; mtex.tx[0][15 * 4 + 1] = 255; mtex.tx[0][15 * 4 + 2] = 0;
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 15, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    /* luminance bytes into the RGBA texture: R = G = B = L, A = 1 */
    for (y = 0; y < 2; y++)
        for (x = 0; x < 4; x++) {
            unsigned char *m = &mtex.tx[0][((4 + y) * 16 + 10 + x) * 4];
            img[y * 4 + x] = m[0] = m[1] = m[2] = (unsigned char)(x * 60 + y * 20);
            m[3] = 255;
        }
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 10, 4, 4, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, img);
    tquad(e, 32, 8, 64, 40, 0, 0, 1, 1);
    m_tquad(e, &mtex, 32, 8, 64, 40, 0, 0, 1, 1, -1, GL_REPLACE, frag_c, env_c, NULL, 2);
    g->Disable(GL_TEXTURE_2D);
    check(e, "before (left) and after (right) sub-images in RGB (alignment 1), RGBA, LUMINANCE, one frame");
    {
        GLuint t = 403;
        g->DeleteTextures(1, &t);
    }
}

/* A texture rewritten before every draw of one frame, as games stream
 * their dynamic lightmaps (Unreal Tournament: glBindTexture,
 * glTexSubImage2D of the whole level, glTexParameteri twice, the surface's
 * fans, once a changed lightmap; Quake 2 without multitexture:
 * glTexSubImage2D of the first rows of its 128 x 128 block, then the
 * surfaces): each quad must show the texels given just before it. No
 * read-back between the draws: they are one frame's commands. */
static void s_tex_stream(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char img[128 * 128 * 4];
    int cols = e->w / 4, rows = e->h / 4, i, k, pass;
    for (pass = 0; pass < 2; pass++) {
        int size = pass ? 128 : 8, n = cols * rows;
        clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->BindTexture(GL_TEXTURE_2D, 404);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        memset(img, 0, sizeof img);
        g->TexImage2D(GL_TEXTURE_2D, 0, pass ? GL_RGB : GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        for (i = 0; i < n; i++) {
            double c[4];
            GLubyte b[4];
            int x0 = (i % cols) * 4, y0 = (i / cols) * 4, h = pass ? 1 + i % 37 : size, t;
            colour_of(i + 1, c, b);
            for (t = 0; t < size * h; t++)
                for (k = 0; k < 4; k++) img[t * 4 + k] = b[k];
            g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size, h, GL_RGBA, GL_UNSIGNED_BYTE, img);
            if (!pass) {
                g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            }
            /* the rows just given: t from the middle of row 0 to that of row h - 1 */
            g->Begin(GL_TRIANGLE_FAN);
            g->TexCoord2f(0.25f, 0.5f / (GLfloat)size); vtx(e, x0, y0);
            g->TexCoord2f(0.75f, 0.5f / (GLfloat)size); vtx(e, x0 + 4, y0);
            g->TexCoord2f(0.75f, (GLfloat)(h - 0.5) / (GLfloat)size); vtx(e, x0 + 4, y0 + 4);
            g->TexCoord2f(0.25f, (GLfloat)(h - 0.5) / (GLfloat)size); vtx(e, x0, y0 + 4);
            g->End();
            m_rect(e, x0, y0, x0 + 4, y0 + 4, c);
        }
        g->Disable(GL_TEXTURE_2D);
        check(e, pass ? "128 x 128, its first rows rewritten before each quad (Quake 2's dynamic lightmap block)"
                      : "8 x 8 rewritten whole before each quad (Unreal Tournament's changed lightmaps)");
        {
            GLuint t = 404;
            g->DeleteTextures(1, &t);
        }
    }
}

/* a 1 x 1 texture of one colour, bound under `name` */
static void solid(struct gls *e, GLuint name, int r, int gg, int b)
{
    unsigned char px[4];
    px[0] = (unsigned char)r; px[1] = (unsigned char)gg; px[2] = (unsigned char)b; px[3] = 255;
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    e->gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

static void m_solid(struct gls *e, int x, int y, int r, int gg, int b)
{
    double c[4];
    c[0] = r / 255.0; c[1] = gg / 255.0; c[2] = b / 255.0; c[3] = frag_c[3];
    m_rect(e, x, y, x + 6, y + 6, c);
}

/* texture names: the application's own numbers (Quake's way), names from
 * glGenTextures, glIsTexture, a texture deleted and made again, the
 * default texture; textures switched between the draws of one frame */
static void s_tex_names(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint own[3] = { 1153, 7, 0x7fffffff };
    static const int col[3][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 } };
    GLuint gen[3], n;
    GLint b = -1;
    int i;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    say(e, !g->IsTexture(own[0]) && !g->IsTexture(own[1]), "", "glIsTexture of names never bound: false");
    for (i = 0; i < 3; i++) solid(e, own[i], col[i][0], col[i][1], col[i][2]);
    say(e, g->IsTexture(own[0]) && g->IsTexture(own[1]) && g->IsTexture(own[2]), "", "glIsTexture of bound names: true");
    /* switched between draws: A B C A B C */
    for (i = 0; i < 6; i++) {
        int x = 1 + i * 7;
        g->BindTexture(GL_TEXTURE_2D, own[i % 3]);
        g->Rectf((GLfloat)x, 1.0f, (GLfloat)(x + 6), 7.0f);
        m_solid(e, x, 1, col[i % 3][0], col[i % 3][1], col[i % 3][2]);
    }
    /* glGenTextures: unused names, not textures until bound */
    g->GenTextures(3, gen);
    say(e, gen[0] && gen[1] && gen[2] && gen[0] != gen[1] && gen[1] != gen[2] && gen[0] != gen[2] &&
               gen[0] != own[0] && gen[0] != own[1] && gen[1] != own[1] && gen[2] != own[1] && !g->IsTexture(gen[0]),
        "", "glGenTextures: %u %u %u, unused, not textures yet", gen[0], gen[1], gen[2]);
    solid(e, gen[1], 255, 255, 0);
    g->Rectf(43.0f, 1.0f, 49.0f, 7.0f);
    m_solid(e, 43, 1, 255, 255, 0);
    /* delete the second own name: gone; bound again it is a new, empty
     * texture (incomplete: the fragment's colour), then made anew */
    n = own[1];
    g->DeleteTextures(1, &n);
    say(e, !g->IsTexture(own[1]) && g->IsTexture(own[0]), "", "glDeleteTextures: the name is free, the others stay");
    g->BindTexture(GL_TEXTURE_2D, own[1]);
    g->Rectf(1.0f, 9.0f, 7.0f, 15.0f);
    m_rect(e, 1, 9, 7, 15, frag_c);
    solid(e, own[1], 255, 128, 0);
    g->Rectf(8.0f, 9.0f, 14.0f, 15.0f);
    m_solid(e, 8, 9, 255, 128, 0);
    /* deleting the bound texture binds the default texture (3.8.8): empty,
     * then with an image of its own */
    n = own[1];
    g->DeleteTextures(1, &n);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b);
    say(e, b == 0, "", "the binding after the bound texture is deleted: %d", b);
    g->Rectf(15.0f, 9.0f, 21.0f, 15.0f);
    m_rect(e, 15, 9, 21, 15, frag_c);
    solid(e, 0, 0, 128, 255);
    g->Rectf(22.0f, 9.0f, 28.0f, 15.0f);
    m_solid(e, 22, 9, 0, 128, 255);
    g->BindTexture(GL_TEXTURE_2D, own[2]);
    g->Rectf(29.0f, 9.0f, 35.0f, 15.0f);
    m_solid(e, 29, 9, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->Rectf(36.0f, 9.0f, 42.0f, 15.0f);
    m_solid(e, 36, 9, 0, 128, 255);
    g->Disable(GL_TEXTURE_2D);
    check(e, "own names switched between draws, glGenTextures, delete and re-create, the default texture");
    /* sizes GL 1.1 refuses */
    {
        unsigned char px[64];
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 3, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        expect_error(e, GL_INVALID_VALUE, "a width of 3");
        g->TexImage2D(GL_TEXTURE_2D, 0, 5, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        expect_error(e, GL_INVALID_VALUE, "internal format 5");
    }
    g->DeleteTextures(3, gen);
    g->DeleteTextures(1, &own[0]);
    g->DeleteTextures(1, &own[2]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);   /* the default texture empty again */
}

/* completeness (3.8.9): an incomplete texture samples as if its unit were
 * off, the fragment keeps its colour (3.8.10); level 0 is red where the
 * texture is complete */
static void m_red8(struct gls *e, int x, int y)
{
    double c[4];
    c[0] = 1; c[1] = 0; c[2] = 0; c[3] = frag_c[3];   /* GL_REPLACE on RGB: the fragment's alpha */
    m_rect(e, x, y, x + 8, y + 8, c);
}

static void s_tex_incomplete(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char px[8 * 8 * 4];
    int k, n = 0;
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 8 * 8; k++) { px[k * 4] = 255; px[k * 4 + 1] = 0; px[k * 4 + 2] = 0; px[k * 4 + 3] = 255; }
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 404);
#define CELL(complete) do { int x = 1 + (n % 7) * 9, y = 1 + (n / 7) * 9; n++;                          \
        tquad(e, x, y, x + 8, y + 8, 0, 0, 1, 1);                                                          \
        if (complete) m_red8(e, x, y); else m_rect(e, x, y, x + 8, y + 8, frag_c); } while (0)
    /* only level 0, the default minification filter wants mipmaps */
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(0);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    CELL(1);
    /* levels 0, 1, 3: level 2 missing */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGB, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    g->TexImage2D(GL_TEXTURE_2D, 3, GL_RGB, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(0);
    g->TexImage2D(GL_TEXTURE_2D, 2, GL_RGB, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(1);
    /* level 1 of the wrong size, then of another base format */
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGB, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(0);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(0);
    g->TexImage2D(GL_TEXTURE_2D, 1, GL_RGB8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(1);
    /* level 0 of size 0: undefined */
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(0);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CELL(1);
    /* GL_TEXTURE_2D off with a complete texture */
    g->Disable(GL_TEXTURE_2D);
    CELL(0);
#undef CELL
    check(e, "level 0 only with a mipmap filter, a level missing, of the wrong size and format, TEXTURE_2D off");
    {
        GLuint t = 404;
        g->DeleteTextures(1, &t);
    }
}

/* a texture re-specified between the draws of one frame: the same size
 * (written in place), another format of the same size, another size
 * (a new chain) */
static void s_tex_respec(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int col[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 128 }, { 255, 255, 0, 255 } };
    static unsigned char px[8 * 8 * 4];
    int i, k;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 405);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    for (i = 0; i < 4; i++) {
        int size = i == 3 ? 8 : 4;
        double c[4];
        for (k = 0; k < size * size; k++) {
            px[k * 4] = (unsigned char)col[i][0];
            px[k * 4 + 1] = (unsigned char)col[i][1];
            px[k * 4 + 2] = (unsigned char)col[i][2];
            px[k * 4 + 3] = (unsigned char)col[i][3];
        }
        g->TexImage2D(GL_TEXTURE_2D, 0, i == 2 ? GL_RGBA : GL_RGB, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        g->Rectf((GLfloat)(1 + i * 9), 1.0f, (GLfloat)(9 + i * 9), 9.0f);
        for (k = 0; k < 3; k++) c[k] = col[i][k] / 255.0;
        c[3] = i == 2 ? col[i][3] / 255.0 : frag_c[3];
        m_rect(e, 1 + i * 9, 1, 9 + i * 9, 9, c);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "level 0 again: the same size, RGB to RGBA, 4x4 to 8x8, between draws");
    {
        GLuint t = 405;
        g->DeleteTextures(1, &t);
    }
}

/* GL_MAX_TEXTURE_SIZE (caps.c names this scene): a texture of that size
 * (4096 until the driver reports it), level 0 made without texels and
 * filled by sub-images at its corners and middle, each drawn texel for
 * pixel; twice the size is refused */
static void s_tex_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char px[8 * 8 * 4];
    GLint max = 0;
    int n, i, x, y, k;
    g->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    if (g->GetError() != GL_NO_ERROR || max <= 0) {
        note(e, "GL_MAX_TEXTURE_SIZE not reported yet: 4096 tried");
        max = 4096;
    }
    n = max;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    g->BindTexture(GL_TEXTURE_2D, 406);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    {
        GLenum er = g->GetError();
        say(e, er == GL_NO_ERROR, "", "a %dx%d RGBA8 texture: glGetError %x", n, n, er);
        if (er != GL_NO_ERROR) {
            g->Disable(GL_TEXTURE_2D);
            return;
        }
    }
    for (i = 0; i < 5; i++) {
        int tx = i == 4 ? n / 2 : (i & 1) ? n - 8 : 0, ty = i == 4 ? n / 4 : (i & 2) ? n - 8 : 0, cx = 1 + i * 10;
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                unsigned char *p = px + (y * 8 + x) * 4;
                p[0] = tbyte(x + y * 8 + i, 0);
                p[1] = tbyte(x + y * 8 + i, 1);
                p[2] = (unsigned char)(i * 50);
                p[3] = 255;
            }
        g->TexSubImage2D(GL_TEXTURE_2D, 0, tx, ty, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, px);
        tquad(e, cx, 4, cx + 8, 12, (double)tx / n, (double)ty / n, (double)(tx + 8) / n, (double)(ty + 8) / n);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                double c[4];
                const unsigned char *p = px + (y * 8 + x) * 4;
                for (k = 0; k < 3; k++) c[k] = p[k] / 255.0;
                c[3] = 1;
                m_set(e, cx + x, 4 + y, c, 1);
            }
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "the corners and the middle of the largest texture");
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, n * 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    expect_error(e, GL_INVALID_VALUE, "twice GL_MAX_TEXTURE_SIZE");
    {
        GLuint t = 406;
        g->DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ swap */

static int has_word(const char *list, const char *word)
{
    const char *p = list;
    unsigned n = 0;
    while (word[n]) n++;
    while (p && *p) {
        unsigned k = 0;
        while (p[k] && p[k] != ' ') k++;
        if (k == n) {
            unsigned i = 0;
            while (i < n && p[i] == word[i]) i++;
            if (i == n) return 1;
        }
        p += k;
        while (*p == ' ') p++;
    }
    return 0;
}

/* WGL_EXT_swap_control as far as a program without a display can see it
 * (what the interval does to the swap is gltest's `swap`): the name in the
 * extension string and the two functions come together or not at all; the
 * interval starts at 1, takes 0 and larger numbers, refuses a negative one
 * and keeps the last good value then. */
static void s_swap_interval(struct gls *e)
{
    int named = has_word((const char *)e->gl.GetString(GL_EXTENSIONS), "WGL_EXT_swap_control");
    int funcs = e->SwapIntervalEXT && e->GetSwapIntervalEXT, v0, v1, v2, v3, r0, r1, r2, r3;
    say(e, named == funcs && (!e->SwapIntervalEXT) == (!e->GetSwapIntervalEXT), "name and functions",
        "WGL_EXT_swap_control %s, wglSwapIntervalEXT %s, wglGetSwapIntervalEXT %s", named ? "reported" : "not reported",
        e->SwapIntervalEXT ? "there" : "NULL", e->GetSwapIntervalEXT ? "there" : "NULL");
    if (!funcs) {
        note(e, "not reported: nothing more to check");
        return;
    }
    v0 = e->GetSwapIntervalEXT();
    r0 = e->SwapIntervalEXT(0);
    v1 = e->GetSwapIntervalEXT();
    r1 = e->SwapIntervalEXT(3);
    v2 = e->GetSwapIntervalEXT();
    r2 = e->SwapIntervalEXT(-1);
    v3 = e->GetSwapIntervalEXT();
    r3 = e->SwapIntervalEXT(1);
    say(e, v0 == 1, "the default", "wglGetSwapIntervalEXT %d, want 1", v0);
    say(e, r0 && v1 == 0 && r1 && v2 == 3, "set and get", "0 -> %d, reads %d; 3 -> %d, reads %d", r0, v1, r1, v2);
    say(e, !r2 && v3 == 3, "a negative interval", "-1 -> %d, reads %d (want 0, 3)", r2, v3);
    say(e, r3 && e->GetSwapIntervalEXT() == 1, "back to 1", "%d, reads %d", r3, e->GetSwapIntervalEXT());
}

/* ------------------------------------------------------------ G8: shared */

/* a scene that needs an extension entry the driver did not give: FAIL */
static int need(struct gls *e, int given, const char *name)
{
    if (given) return 1;
    say(e, 0, name, "not given: the extension is neither reported (caps.c) nor pending under GL_OPT_EXT_TEST "
                    "(gl-gpu)");
    return 0;
}

/* the six shapes' vertices of basic/polygons, every one its own palette
 * colour (bytes in c), each shape in its cell; out[s] the first vertex of
 * shape s */
static GLfloat sv[60 * 2];
static GLubyte sc[60 * 4];
static double scd[60][4];

static unsigned shape_arrays(const struct gls *e, unsigned *out)
{
    unsigned s, k, n = 0;
    for (s = 0; s < 6; s++) {
        double ox, oy;
        cell(e, s, &ox, &oy);
        out[s] = n;
        for (k = 0; k < shapes[s].n; k++, n++) {
            sv[2 * n] = (GLfloat)(ox + shapes[s].v[k][0]);
            sv[2 * n + 1] = (GLfloat)(oy + shapes[s].v[k][1]);
            colour_of((int)(s * 4 + k + 1), scd[n], &sc[4 * n]);
        }
    }
    return n;
}

/* shape s drawn flat from the arrays' vertices first .. (perm: the
 * storage position of vertex k, or none) */
static void m_shape_flat(struct gls *e, unsigned s, unsigned first)
{
    const struct pshape *p = &shapes[s];
    unsigned tri[16][3], prov[16], nt, t, k;
    struct mv v[10];
    for (k = 0; k < p->n; k++) v[k] = wv(sv[2 * (first + k)], sv[2 * (first + k) + 1], scd[first + k]);
    nt = decompose(p->prim, p->n, tri, prov);
    for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], scd[first + prov[t]]);
}

static int cell_fits(const struct gls *e, unsigned s)
{
    double ox, oy;
    cell(e, s, &ox, &oy);
    return ox + 20 <= e->w && oy + 16 <= e->h;
}

/* ------------------------------------------------------------ arrays */

/* glDrawArrays: the six polygon primitives from a float position array and
 * an unsigned-byte colour array, flat shaded (each primitive the colour of
 * GL's provoking vertex, table 2.2) */
static void s_arr_draw(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned first[6], s;
    shape_arrays(e, first);
    clear_to(e, 0, 0, 0, 255);
    g->ShadeModel(GL_FLAT);
    g->VertexPointer(2, GL_FLOAT, 0, sv);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, sc);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    for (s = 0; s < 6; s++) {
        if (!cell_fits(e, s)) continue;
        g->DrawArrays(shapes[s].prim, (GLint)first[s], (GLsizei)shapes[s].n);
        m_shape_flat(e, s, first[s]);
    }
    check(e, "six primitives, flat, colour array");
}

/* glDrawElements with each index type: the same shapes, their vertices
 * stored backwards (the indices name them) */
static void s_arr_elements(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat rv[60 * 2];
    static GLubyte rc[60 * 4];
    static GLubyte i8[10];
    static GLushort i16[10];
    static GLuint i32[10];
    unsigned first[6], s, k, n;
    n = shape_arrays(e, first);
    for (k = 0; k < n; k++) {               /* vertex k at storage n - 1 - k */
        rv[2 * (n - 1 - k)] = sv[2 * k];
        rv[2 * (n - 1 - k) + 1] = sv[2 * k + 1];
        memcpy(&rc[4 * (n - 1 - k)], &sc[4 * k], 4);
    }
    clear_to(e, 0, 0, 0, 255);
    g->ShadeModel(GL_FLAT);
    g->VertexPointer(2, GL_FLOAT, 0, rv);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, rc);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    for (s = 0; s < 6; s++) {
        if (!cell_fits(e, s)) continue;
        for (k = 0; k < shapes[s].n; k++) {
            unsigned at = n - 1 - (first[s] + k);
            i8[k] = (GLubyte)at;
            i16[k] = (GLushort)at;
            i32[k] = at;
        }
        if (s % 3 == 0) g->DrawElements(shapes[s].prim, (GLsizei)shapes[s].n, GL_UNSIGNED_BYTE, i8);
        else if (s % 3 == 1) g->DrawElements(shapes[s].prim, (GLsizei)shapes[s].n, GL_UNSIGNED_SHORT, i16);
        else g->DrawElements(shapes[s].prim, (GLsizei)shapes[s].n, GL_UNSIGNED_INT, i32);
        m_shape_flat(e, s, first[s]);
    }
    check(e, "six primitives through byte, short and int indices");
}

/* one array component as type t: the vertex arrays' formats */
static void put_t(void *p, GLenum t, double v)
{
    switch (t) {
    case GL_BYTE: { GLbyte x = (GLbyte)v; memcpy(p, &x, 1); break; }
    case GL_UNSIGNED_BYTE: { GLubyte x = (GLubyte)v; memcpy(p, &x, 1); break; }
    case GL_SHORT: { GLshort x = (GLshort)v; memcpy(p, &x, 2); break; }
    case GL_UNSIGNED_SHORT: { GLushort x = (GLushort)v; memcpy(p, &x, 2); break; }
    case GL_INT: { GLint x = (GLint)v; memcpy(p, &x, 4); break; }
    case GL_UNSIGNED_INT: { GLuint x = (GLuint)v; memcpy(p, &x, 4); break; }
    case GL_DOUBLE: memcpy(p, &v, 8); break;
    default: { GLfloat x = (GLfloat)v; memcpy(p, &x, 4); break; }
    }
}

static unsigned t_size(GLenum t)
{
    return t == GL_BYTE || t == GL_UNSIGNED_BYTE ? 1 : t == GL_SHORT || t == GL_UNSIGNED_SHORT ? 2 : t == GL_DOUBLE ? 8 : 4;
}

/* the value of type t whose conversion (table 2.6) is the palette byte b:
 * exact for the unsigned types and the floats; the signed types reach 0
 * and 255 only (their (2c + 1) / (2^n - 1)) */
static double col_val(GLenum t, int b)
{
    switch (t) {
    case GL_BYTE: return b ? 127.0 : -128.0;
    case GL_SHORT: return b ? 32767.0 : -32768.0;
    case GL_INT: return b ? 2147483647.0 : -2147483648.0;
    case GL_UNSIGNED_BYTE: return b;
    case GL_UNSIGNED_SHORT: return b * 257.0;
    case GL_UNSIGNED_INT: return b * 16843009.0;
    default: return b / 255.0;
    }
}

/* the array formats: quads of 8 x 8, each from another vertex format
 * (2, 3 and 4 components of shorts, ints, floats and doubles, w 2 and 4
 * divided out, a stride) and colour format (3 and 4 components of every
 * type) */
static void s_arr_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum vt[4] = { GL_SHORT, GL_INT, GL_FLOAT, GL_DOUBLE };
    static const GLenum ct[8] = { GL_UNSIGNED_BYTE, GL_FLOAT, GL_UNSIGNED_SHORT, GL_UNSIGNED_INT, GL_DOUBLE, GL_BYTE,
                                  GL_SHORT, GL_INT };
    static unsigned char vb[4 * 64], cb[4 * 64];
    unsigned i;
    clear_to(e, 0, 0, 0, 255);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    for (i = 0; i < 24; i++) {
        int x0 = 1 + (int)(i % 6) * 10, y0 = 1 + (int)(i / 6) * 10, vs = 2 + (int)(i % 3), cs = 3 + (int)(i / 3 % 2);
        GLenum vty = vt[i % 4], cty = ct[i % 8];
        unsigned vstride = (unsigned)vs * t_size(vty) + (i & 4 ? 4u : 0u), cstride = (unsigned)cs * t_size(cty);
        double w = vs == 4 ? (double)(2 << (i % 2)) : 1.0, c[4];
        GLubyte b[4];
        unsigned k, q;
        if (x0 + 8 > e->w || y0 + 8 > e->h) continue;
        colour_of((int)i + 3, c, b);
        if (cty == GL_BYTE || cty == GL_SHORT || cty == GL_INT) {     /* 0 and 255 only */
            for (k = 0; k < 3; k++) { b[k] = (GLubyte)((i + k) % 3 ? 255 : 0); c[k] = b[k] / 255.0; }
        }
        b[3] = cs == 4 ? pal[(i + 2) % 6] : 255;
        c[3] = b[3] / 255.0;
        if (cty == GL_BYTE || cty == GL_SHORT || cty == GL_INT) { b[3] = cs == 4 ? 0 : 255; c[3] = b[3] / 255.0; }
        for (q = 0; q < 4; q++) {
            double px = x0 + (q == 1 || q == 2 ? 8 : 0), py = y0 + (q >= 2 ? 8 : 0), comp[4];
            comp[0] = px * w; comp[1] = py * w; comp[2] = 0; comp[3] = w;
            for (k = 0; k < (unsigned)vs; k++) put_t(vb + q * vstride + k * t_size(vty), vty, k == 3 ? w : comp[k]);
            for (k = 0; k < (unsigned)cs; k++) put_t(cb + q * cstride + k * t_size(cty), cty, col_val(cty, b[k]));
        }
        g->VertexPointer(vs, vty, (GLsizei)(i & 4 ? vstride : 0), vb);
        g->ColorPointer(cs, cty, 0, cb);
        g->DrawArrays(GL_QUADS, 0, 4);
        m_rect(e, x0, y0, x0 + 8, y0 + 8, c);
    }
    check(e, "24 vertex and colour formats");
}

/* glArrayElement between glBegin and glEnd, mixed with glColor while the
 * colour array is off */
static void s_arr_element(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned first[6], s, k;
    shape_arrays(e, first);
    clear_to(e, 0, 0, 0, 255);
    g->ShadeModel(GL_FLAT);
    g->VertexPointer(2, GL_FLOAT, 0, sv);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, sc);
    g->EnableClientState(GL_VERTEX_ARRAY);
    for (s = 0; s < 6; s++) {
        if (!cell_fits(e, s)) continue;
        if (s & 1) g->EnableClientState(GL_COLOR_ARRAY);
        else g->DisableClientState(GL_COLOR_ARRAY);
        g->Begin(shapes[s].prim);
        for (k = 0; k < shapes[s].n; k++) {
            if (!(s & 1)) col(e, &sc[4 * (first[s] + k)]);     /* the current colour */
            g->ArrayElement((GLint)(first[s] + k));
        }
        g->End();
        m_shape_flat(e, s, first[s]);
    }
    check(e, "glArrayElement in glBegin/glEnd, with and without the colour array");
}

/* glInterleavedArrays: a quad from each of six formats, a texture under
 * the ones with coordinates */
static void s_arr_interleaved(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum fm[6] = { GL_V2F, GL_C4UB_V2F, GL_C3F_V3F, GL_N3F_V3F, GL_T2F_C4UB_V3F, GL_T4F_V4F };
    static unsigned char blk[4 * 64];
    double cur[4] = { 96 / 255.0, 128 / 255.0, 32 / 255.0, 1 };
    unsigned i, q, k;
    clear_to(e, 0, 0, 0, 255);
    mt_init(&mtex, 2, 2, MB_RGB);
    mtex.minf = mtex.magf = GL_NEAREST;
    for (k = 0; k < 4; k++) {
        mtex.tx[0][k * 4] = tbyte((int)k, 0);
        mtex.tx[0][k * 4 + 1] = tbyte((int)k, 1);
        mtex.tx[0][k * 4 + 2] = tbyte((int)k, 2);
        mtex.tx[0][k * 4 + 3] = 255;
    }
    g->BindTexture(GL_TEXTURE_2D, 700);
    tex_params(e, &mtex);
    tex_upload(e, &mtex, 0, GL_RGB, GL_RGBA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    for (i = 0; i < 6; i++) {
        int x0 = 2 + (int)(i % 3) * 20, y0 = 2 + (int)(i / 3) * 20, tex = fm[i] == GL_T2F_C4UB_V3F || fm[i] == GL_T4F_V4F;
        int hasc = fm[i] == GL_C4UB_V2F || fm[i] == GL_C3F_V3F || fm[i] == GL_T2F_C4UB_V3F;
        unsigned s = fm[i] == GL_V2F ? 8 : fm[i] == GL_C4UB_V2F ? 12 : fm[i] == GL_C3F_V3F || fm[i] == GL_N3F_V3F ? 24
                   : fm[i] == GL_T2F_C4UB_V3F ? 24 : 32;
        double c[4];
        GLubyte b[4];
        if (x0 + 16 > e->w || y0 + 16 > e->h) continue;
        colour_of((int)i + 1, c, b);
        memset(blk, 0, sizeof blk);
        for (q = 0; q < 4; q++) {
            unsigned char *el = blk + q * s;
            float px = (float)(x0 + (q == 1 || q == 2 ? 16 : 0)), py = (float)(y0 + (q >= 2 ? 16 : 0));
            float ts = (q == 1 || q == 2) ? 1.0f : 0.0f, tt = q >= 2 ? 1.0f : 0.0f;
            switch (fm[i]) {
            case GL_V2F: memcpy(el, &px, 4); memcpy(el + 4, &py, 4); break;
            case GL_C4UB_V2F: memcpy(el, b, 4); memcpy(el + 4, &px, 4); memcpy(el + 8, &py, 4); break;
            case GL_C3F_V3F:
                for (k = 0; k < 3; k++) { float f = (float)c[k]; memcpy(el + 4 * k, &f, 4); }
                memcpy(el + 12, &px, 4); memcpy(el + 16, &py, 4);
                break;
            case GL_N3F_V3F: { float nz = 1.0f; memcpy(el + 8, &nz, 4); memcpy(el + 12, &px, 4); memcpy(el + 16, &py, 4); break; }
            case GL_T2F_C4UB_V3F:
                memcpy(el, &ts, 4); memcpy(el + 4, &tt, 4); memcpy(el + 8, b, 4);
                memcpy(el + 12, &px, 4); memcpy(el + 16, &py, 4);
                break;
            default: {                      /* T4F_V4F: q = 1, w = 2 */
                float one = 1.0f, two = 2.0f, x2 = px * 2.0f, y2 = py * 2.0f;
                memcpy(el, &ts, 4); memcpy(el + 4, &tt, 4); memcpy(el + 12, &one, 4);
                memcpy(el + 16, &x2, 4); memcpy(el + 20, &y2, 4); memcpy(el + 28, &two, 4);
                break;
            }
            }
        }
        g->Color4f((GLfloat)cur[0], (GLfloat)cur[1], (GLfloat)cur[2], (GLfloat)cur[3]);
        if (tex) g->Enable(GL_TEXTURE_2D);
        else g->Disable(GL_TEXTURE_2D);
        g->InterleavedArrays(fm[i], 0, blk);
        g->DrawArrays(GL_QUADS, 0, 4);
        if (tex) m_tquad(e, &mtex, x0, y0, x0 + 16, y0 + 16, 0, 0, 1, 1, -1, GL_MODULATE, hasc ? c : cur, env_c, NULL, 2);
        else m_rect(e, x0, y0, x0 + 16, y0 + 16, hasc ? c : cur);
    }
    g->Disable(GL_TEXTURE_2D);
    g->DisableClientState(GL_NORMAL_ARRAY);
    check(e, "V2F, C4UB_V2F, C3F_V3F, N3F_V3F, T2F_C4UB_V3F, T4F_V4F");
    {
        GLuint t = 700;
        g->DeleteTextures(1, &t);
    }
}

/* arrays that are off take the current values: the colour, and the
 * texture coordinates under a texture */
static void s_arr_current(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[8];
    static GLubyte c[16];
    static GLfloat t[8];
    double cd[4], cur[4];
    GLubyte b[4];
    unsigned q;
    clear_to(e, 0, 0, 0, 255);
    for (q = 0; q < 4; q++) {
        v[2 * q] = (GLfloat)(q == 1 || q == 2 ? 20 : 0);
        v[2 * q + 1] = (GLfloat)(q >= 2 ? 20 : 0);
        t[2 * q] = 0.75f;
        t[2 * q + 1] = 0.25f;
    }
    colour_of(4, cd, b);
    for (q = 0; q < 4; q++) memcpy(&c[4 * q], b, 4);
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, c);
    g->TexCoordPointer(2, GL_FLOAT, 0, t);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    g->Translatef(2.0f, 2.0f, 0.0f);
    g->DrawArrays(GL_QUADS, 0, 4);              /* the array's colour */
    m_rect(e, 2, 2, 22, 22, cd);
    g->DisableClientState(GL_COLOR_ARRAY);
    colour_of(2, cur, b);
    col(e, b);
    g->Translatef(22.0f, 0.0f, 0.0f);
    g->DrawArrays(GL_QUADS, 0, 4);              /* the current colour */
    m_rect(e, 24, 2, 44, 22, cur);
    /* a 2 x 2 texture: the array's coordinates pick texel (1, 0), the current ones (0, 1) */
    mt_init(&mtex, 2, 2, MB_RGBA);
    mtex.minf = mtex.magf = GL_NEAREST;
    for (q = 0; q < 16; q++) mtex.tx[0][q] = tbyte((int)q, (int)(q % 4));
    g->BindTexture(GL_TEXTURE_2D, 701);
    tex_params(e, &mtex);
    tex_upload(e, &mtex, 0, GL_RGBA, GL_RGBA);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->LoadIdentity();
    g->Translatef(2.0f, 24.0f, 0.0f);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    if (e->h >= 46) {
        g->DrawArrays(GL_QUADS, 0, 4);
        m_tquad(e, &mtex, 2, 24, 22, 44, 0.75, 0.25, 0.75, 0.25, -1, GL_REPLACE, cur, env_c, NULL, 2);
        g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
        g->TexCoord2f(0.25f, 0.75f);
        g->Translatef(22.0f, 0.0f, 0.0f);
        g->DrawArrays(GL_QUADS, 0, 4);
        m_tquad(e, &mtex, 24, 24, 44, 44, 0.25, 0.75, 0.25, 0.75, -1, GL_REPLACE, cur, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "the colour and texture coordinate arrays on and off");
    {
        GLuint n = 701;
        g->DeleteTextures(1, &n);
    }
}

/* glDrawRangeElements (GL 1.2's name, and GL_EXT_draw_range_elements'
 * EXT one): the shapes of arrays/elements with their index ranges */
static void s_arr_range(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLushort idx[10];
    unsigned first[6], s, k;
    if (!need(e, e->ext.DrawRangeElements != NULL, "glDrawRangeElements") ||
        !need(e, e->ext.DrawRangeElementsEXT != NULL, "glDrawRangeElementsEXT"))
        return;
    shape_arrays(e, first);
    clear_to(e, 0, 0, 0, 255);
    g->ShadeModel(GL_FLAT);
    g->VertexPointer(2, GL_FLOAT, 0, sv);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, sc);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    for (s = 0; s < 6; s++) {
        if (!cell_fits(e, s)) continue;
        for (k = 0; k < shapes[s].n; k++) idx[k] = (GLushort)(first[s] + k);
        if (s & 1) e->ext.DrawRangeElements(shapes[s].prim, first[s], first[s] + shapes[s].n - 1, (GLsizei)shapes[s].n,
                                            GL_UNSIGNED_SHORT, idx);
        else e->ext.DrawRangeElementsEXT(shapes[s].prim, first[s], first[s] + shapes[s].n - 1, (GLsizei)shapes[s].n,
                                         GL_UNSIGNED_SHORT, idx);
        m_shape_flat(e, s, first[s]);
    }
    check(e, "six primitives, glDrawRangeElements and its EXT name");
    e->ext.DrawRangeElements(GL_TRIANGLES, 5, 4, 3, GL_UNSIGNED_SHORT, idx);
    expect_error(e, GL_INVALID_VALUE, "end below start");
}

/* texture coordinate arrays: floats, shorts and ints of 2 components, and
 * 4 with q (the same q on every vertex of a quad, divided out) */
static void s_arr_texcoord(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char tb[4 * 32];
    static GLfloat v[8];
    static const GLenum tt[4] = { GL_FLOAT, GL_SHORT, GL_INT, GL_DOUBLE };
    unsigned i, q, k;
    clear_to(e, 0, 0, 0, 255);
    set_frag(e);                        /* an RGB texture keeps the fragment's alpha */
    mt_init(&mtex, 4, 4, MB_RGB);
    mt_pattern(&mtex, 4, 4, 3);
    mtex.minf = mtex.magf = GL_NEAREST;
    g->BindTexture(GL_TEXTURE_2D, 702);
    tex_params(e, &mtex);
    tex_upload(e, &mtex, 0, GL_RGB, GL_RGB);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (q = 0; q < 4; q++) {
        v[2 * q] = (GLfloat)(q == 1 || q == 2 ? 16 : 0);
        v[2 * q + 1] = (GLfloat)(q >= 2 ? 16 : 0);
    }
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    for (i = 0; i < 6; i++) {
        int x0 = 2 + (int)(i % 3) * 20, y0 = 2 + (int)(i / 3) * 20, size = i < 4 ? 2 : 4;
        GLenum type = tt[i % 4];
        double qv = i == 5 ? 4.0 : 2.0, s0 = 0, t0 = 0, s1 = 1, t1 = 1;
        if (x0 + 16 > e->w || y0 + 16 > e->h) continue;
        if (type == GL_SHORT || type == GL_INT) { s0 = -1; t0 = 0; s1 = 2; t1 = 3; }   /* integers: GL_REPEAT */
        for (q = 0; q < 4; q++) {
            double c[4];
            c[0] = q == 1 || q == 2 ? s1 : s0;
            c[1] = q >= 2 ? t1 : t0;
            c[2] = 0;
            c[3] = qv;
            if (size == 4) { c[0] *= qv; c[1] *= qv; }
            for (k = 0; k < (unsigned)size; k++) put_t(tb + (q * (unsigned)size + k) * t_size(type), type, c[k]);
        }
        g->TexCoordPointer(size, type, 0, tb);
        g->LoadIdentity();
        g->Translatef((GLfloat)x0, (GLfloat)y0, 0.0f);
        g->DrawArrays(GL_QUADS, 0, 4);
        m_tquad(e, &mtex, x0, y0, x0 + 16, y0 + 16, s0, t0, s1, t1, -2, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "float, short, int and double coordinates, 4 with q");
    {
        GLuint n = 702;
        g->DeleteTextures(1, &n);
    }
}

/* ------------------------------------------------------------ cva */

/* Quake III's draws: the positions of n quads (3 floats a vertex, 16
 * bytes apart: tr_shade.c's input->xyz), two passes through
 * glDrawElements of unsigned ints, the second added (ONE, ONE) with other
 * colours; colour A and B of quad i */
#define CVA_N 12
static float cva_xyz[CVA_N * 4][4];
static GLubyte cva_col[CVA_N * 4][4], cva_col2[CVA_N * 4][4];
static GLuint cva_idx[CVA_N * 6];

static int cva_pal(int i, int pass, int k)
{
    static const unsigned char part[3] = { 0, 32, 64 };          /* sums stay in the palette (up to 128) */
    return k == 3 ? 255 : part[(i * (pass + 2) + k * (3 - pass) + pass) % 3];
}

static void cva_setup(const struct gls *e, float dx)
{
    int i, q, k;
    for (i = 0; i < CVA_N; i++) {
        int x0 = 2 + (i % 6) * 10, y0 = 2 + (i / 6) * 12;
        for (q = 0; q < 4; q++) {
            float *p = cva_xyz[i * 4 + q];
            p[0] = (float)(x0 + (q == 1 || q == 2 ? 8 : 0)) + dx;
            p[1] = (float)(y0 + (q >= 2 ? 10 : 0));
            p[2] = 0.0f;
            p[3] = 12345.0f;                                    /* the pad Quake III leaves */
            for (k = 0; k < 4; k++) {
                cva_col[i * 4 + q][k] = (GLubyte)cva_pal(i, 0, k);
                cva_col2[i * 4 + q][k] = (GLubyte)cva_pal(i, 1, k);
            }
        }
        cva_idx[i * 6 + 0] = (GLuint)(i * 4 + 0); cva_idx[i * 6 + 1] = (GLuint)(i * 4 + 1);
        cva_idx[i * 6 + 2] = (GLuint)(i * 4 + 2); cva_idx[i * 6 + 3] = (GLuint)(i * 4 + 0);
        cva_idx[i * 6 + 4] = (GLuint)(i * 4 + 2); cva_idx[i * 6 + 5] = (GLuint)(i * 4 + 3);
    }
    (void)e;
}

/* the model of both passes over a black drawable (quad i with offset dx) */
static void m_cva(struct gls *e, float dx, int passes)
{
    int i, k;
    for (i = 0; i < CVA_N; i++) {
        int x0 = 2 + (i % 6) * 10, y0 = 2 + (i / 6) * 12;
        double c[4];
        for (k = 0; k < 4; k++) {
            int s = cva_pal(i, 0, k) + (passes > 1 ? cva_pal(i, 1, k) : 0);
            c[k] = (s > 255 ? 255 : s) / 255.0;
        }
        if (x0 + dx + 8 <= e->w && y0 + 10 <= e->h) {
            int x, y;
            for (y = y0; y < y0 + 10; y++)          /* a blend of two draws: one step of tolerance at 16 bpp */
                for (x = (int)(x0 + dx); x < (int)(x0 + dx) + 8; x++) m_set(e, x, y, c, 2);
        }
    }
}

static void cva_passes(struct gls *e, int lock, int after)
{
    const struct gls_gl *g = &e->gl;
    g->VertexPointer(3, GL_FLOAT, 16, cva_xyz);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, cva_col);
    if (after == 1) g->DisableClientState(GL_COLOR_ARRAY);   /* enabled after the lock */
    else g->EnableClientState(GL_COLOR_ARRAY);
    if (lock) e->ext.LockArraysEXT(0, CVA_N * 4);
    if (after == 1) g->EnableClientState(GL_COLOR_ARRAY);
    g->DrawElements(GL_TRIANGLES, CVA_N * 6, GL_UNSIGNED_INT, cva_idx);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    if (after == 2) {
        /* the locked array's memory rewritten and specified again at the
         * same address (tr_shade.c RB_FogPass after a single pass) */
        memcpy(cva_col, cva_col2, sizeof cva_col);
        g->EnableClientState(GL_COLOR_ARRAY);
        g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, cva_col);
    } else if (after) {
        /* the same array, new contents (tr_shade.c's tess.svars.colors) */
        memcpy(cva_col, cva_col2, sizeof cva_col);
    } else {
        g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, cva_col2);
    }
    g->DrawElements(GL_TRIANGLES, CVA_N * 6, GL_UNSIGNED_INT, cva_idx);
    g->Disable(GL_BLEND);
    if (lock) e->ext.UnlockArraysEXT();
}

/* the same two passes without and with the lock: the same picture */
static void s_cva_same(struct gls *e)
{
    if (!need(e, e->ext.LockArraysEXT != NULL, "glLockArraysEXT")) return;
    cva_setup(e, 0.0f);
    clear_to(e, 0, 0, 0, 255);
    cva_passes(e, 0, 0);
    m_cva(e, 0.0f, 2);
    check(e, "two passes, not locked");
    cva_setup(e, 0.0f);
    clear_to(e, 0, 0, 0, 255);
    cva_passes(e, 1, 0);
    m_cva(e, 0.0f, 2);
    check(e, "two passes, locked");
}

/* Quake III's lock: positions locked, colours enabled after it and
 * changed in the same memory between the passes */
static void s_cva_after(struct gls *e)
{
    if (!need(e, e->ext.LockArraysEXT != NULL, "glLockArraysEXT")) return;
    cva_setup(e, 0.0f);
    clear_to(e, 0, 0, 0, 255);
    cva_passes(e, 1, 1);
    m_cva(e, 0.0f, 2);
    check(e, "colours enabled after the lock, new contents each pass");
}

/* The Quake III engine's fog pass after a single pass (tr_shade.c
 * RB_StageIteratorVertexLitTexture, RB_FogPass): the colours enabled and
 * locked with the positions, drawn, then the same memory filled with other
 * colours and glColorPointer called with the same address before the
 * second draw. The extension leaves changed contents of a locked array
 * undefined; the engine relies on the pointer call (Return to Castle
 * Wolfenstein's fogged models, docs/software.md) */
static void s_cva_respecify(struct gls *e)
{
    if (!need(e, e->ext.LockArraysEXT != NULL, "glLockArraysEXT")) return;
    cva_setup(e, 0.0f);
    clear_to(e, 0, 0, 0, 255);
    cva_passes(e, 1, 2);
    m_cva(e, 0.0f, 2);
    check(e, "colours locked, rewritten and specified again at the same address");
}

/* a locked array's pointer changed under the lock: drawn from the new one;
 * an index beyond the locked range */
static void s_cva_repoint(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static float moved[CVA_N * 4][4];
    int i;
    if (!need(e, e->ext.LockArraysEXT != NULL, "glLockArraysEXT")) return;
    cva_setup(e, 0.0f);
    clear_to(e, 0, 0, 0, 255);
    g->VertexPointer(3, GL_FLOAT, 16, cva_xyz);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, cva_col);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    e->ext.LockArraysEXT(0, CVA_N * 2);                 /* the first half */
    g->DrawElements(GL_TRIANGLES, CVA_N * 3, GL_UNSIGNED_INT, cva_idx);
    for (i = 0; i < CVA_N * 4; i++) {
        memcpy(moved[i], cva_xyz[i], sizeof moved[i]);
        moved[i][1] += 26.0f;                           /* the second row of quads, moved up */
    }
    g->VertexPointer(3, GL_FLOAT, 16, moved);
    g->DrawElements(GL_TRIANGLES, CVA_N * 3, GL_UNSIGNED_INT, cva_idx);
    /* the second half: indices beyond the lock */
    g->VertexPointer(3, GL_FLOAT, 16, cva_xyz);
    g->DrawElements(GL_TRIANGLES, CVA_N * 3, GL_UNSIGNED_INT, cva_idx + CVA_N * 3);
    e->ext.UnlockArraysEXT();
    for (i = 0; i < CVA_N; i++) {
        int x0 = 2 + (i % 6) * 10, y0 = 2 + (i / 6) * 12, k;
        double c[4];
        for (k = 0; k < 4; k++) c[k] = cva_pal(i, 0, k) / 255.0;
        if (x0 + 8 > e->w) continue;
        if (y0 + 10 <= e->h) m_rect(e, x0, y0, x0 + 8, y0 + 10, c);
        if (i < CVA_N / 2 && y0 + 36 <= e->h) m_rect(e, x0, y0 + 26, x0 + 8, y0 + 36, c);
    }
    check(e, "the locked array repointed; indices past the locked range");
}

/* the errors and queries of the extension */
static void s_cva_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint first = -1, count = -1;
    if (!need(e, e->ext.LockArraysEXT != NULL, "glLockArraysEXT")) return;
    e->ext.LockArraysEXT(0, 0);
    expect_error(e, GL_INVALID_VALUE, "count 0");
    e->ext.LockArraysEXT(-1, 3);
    expect_error(e, GL_INVALID_VALUE, "first -1");
    e->ext.UnlockArraysEXT();
    expect_error(e, GL_INVALID_OPERATION, "unlock without a lock");
    e->ext.LockArraysEXT(2, 5);
    g->GetIntegerv(GL_ARRAY_ELEMENT_LOCK_FIRST_EXT, &first);
    g->GetIntegerv(GL_ARRAY_ELEMENT_LOCK_COUNT_EXT, &count);
    say(e, first == 2 && count == 5, "", "GL_ARRAY_ELEMENT_LOCK_FIRST/COUNT_EXT %d %d", first, count);
    e->ext.LockArraysEXT(0, 1);
    expect_error(e, GL_INVALID_OPERATION, "lock twice");
    e->ext.UnlockArraysEXT();
    expect_error(e, GL_NO_ERROR, "unlock");
    g->Begin(GL_POINTS);
    e->ext.LockArraysEXT(0, 1);
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "lock inside glBegin");
}

/* ------------------------------------------------------------ mtex */

static struct mt mtex1;                 /* unit 1's texture */
static const double env1_c[4] = { 32 / 255.0, 224 / 255.0, 160 / 255.0, 64 / 255.0 };

/* both units' texture coordinates at a quad's corners: unit 0 (s0, t0) ..
 * (s1, t1), unit 1 (u0, v0) .. (u1, v1) */
static void tquad2(struct gls *e, double x0, double y0, double x1, double y1, double s0, double t0, double s1,
                   double t1, double u0, double v0, double u1, double v1)
{
    const struct gls_gl *g = &e->gl;
    gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
    g->Begin(GL_QUADS);
    mt2(GL_TEXTURE0_ARB, (GLfloat)s0, (GLfloat)t0); mt2(GL_TEXTURE1_ARB, (GLfloat)u0, (GLfloat)v0); vtx(e, x0, y0);
    mt2(GL_TEXTURE0_ARB, (GLfloat)s1, (GLfloat)t0); mt2(GL_TEXTURE1_ARB, (GLfloat)u1, (GLfloat)v0); vtx(e, x1, y0);
    mt2(GL_TEXTURE0_ARB, (GLfloat)s1, (GLfloat)t1); mt2(GL_TEXTURE1_ARB, (GLfloat)u1, (GLfloat)v1); vtx(e, x1, y1);
    mt2(GL_TEXTURE0_ARB, (GLfloat)s0, (GLfloat)t1); mt2(GL_TEXTURE1_ARB, (GLfloat)u0, (GLfloat)v1); vtx(e, x0, y1);
    g->End();
}

/* the model of tquad2: unit 0's environment on the fragment, then unit 1's
 * on that (3.8.10; a unit that is off (mode 0) passes it on) */
static void m_tquad2(struct gls *e, int x0, int y0, int x1, int y1, double s0, double t0, double s1, double t1,
                     double u0, double v0, double u1, double v1, GLenum mode0, GLenum mode1, const double *f)
{
    int x, y, k;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double fx = (x + 0.5 - x0) / (x1 - x0), fy = (y + 0.5 - y0) / (y1 - y0), a[4], b[4], c0[4], c1[4];
            if (mode0) {
                mt_sample(e, &mtex, s0 + fx * (s1 - s0), t0 + fy * (t1 - t0), -1, a);
                m_env(mode0, mtex.base, f, a, env_c, c0);
            } else {
                for (k = 0; k < 4; k++) c0[k] = f[k];
            }
            if (mode1) {
                mt_sample(e, &mtex1, u0 + fx * (u1 - u0), v0 + fy * (v1 - v0), -1, b);
                m_env(mode1, mtex1.base, c0, b, env1_c, c1);
            } else {
                for (k = 0; k < 4; k++) c1[k] = c0[k];
            }
            m_set(e, x, y, c1, 2);
        }
}

/* a 2 x 2 texture of base `base` under `name` on the active unit, the
 * model in t */
static void tex2x2(struct gls *e, struct mt *t, GLuint name, int base, GLint internal, int seed)
{
    int j, k;
    mt_init(t, 2, 2, base);
    t->minf = t->magf = GL_NEAREST;
    for (j = 0; j < 4; j++)
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = tbyte(j * 2 + seed, k);
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    tex_params(e, t);
    tex_upload(e, t, 0, internal, GL_RGBA);
    for (j = 0; j < 4; j++) keep(base, &t->tx[0][j * 4]);
}

static void env_colours(struct gls *e)
{
    GLfloat c0[4], c1[4];
    int k;
    for (k = 0; k < 4; k++) { c0[k] = (GLfloat)env_c[k]; c1[k] = (GLfloat)env1_c[k]; }
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c1);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c0);
}

static int mtex_entries(struct gls *e)
{
    return need(e, e->ext.ActiveTextureARB != NULL, "glActiveTextureARB") &&
           need(e, e->ext.ClientActiveTextureARB != NULL, "glClientActiveTextureARB") &&
           need(e, e->ext.MultiTexCoord2fARB != NULL, "glMultiTexCoord2fARB");
}

/* GL_MAX_TEXTURE_UNITS_ARB (caps.c's row names this scene) and the unit queries */
static void s_mtex_units(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint n = 0, a = 0, c = 0;
    if (!mtex_entries(e)) return;
    g->GetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, &n);
    say(e, n >= 2, "", "GL_MAX_TEXTURE_UNITS_ARB %d", n);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    e->ext.ClientActiveTextureARB(GL_TEXTURE1_ARB);
    g->GetIntegerv(GL_ACTIVE_TEXTURE_ARB, &a);
    g->GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE_ARB, &c);
    say(e, a == GL_TEXTURE1_ARB && c == GL_TEXTURE1_ARB, "", "active %x, client active %x", a, c);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    e->ext.ClientActiveTextureARB(GL_TEXTURE0_ARB);
    expect_error(e, GL_NO_ERROR, "the queries");
}

/* every pair of GL 1.1's environment modes on the two units, over the
 * six base formats on each */
static void s_mtex_env(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum modes[4] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    static const struct { GLint internal; int base; } b[6] = {
        { GL_ALPHA, MB_A }, { GL_LUMINANCE, MB_L }, { GL_LUMINANCE_ALPHA, MB_LA }, { GL_INTENSITY, MB_I },
        { GL_RGB, MB_RGB }, { GL_RGBA, MB_RGBA } };
    unsigned m0, m1, n = 0, i;
    int pass;
    if (!mtex_entries(e)) return;
    for (pass = 0; pass < 2; pass++) {
        clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
        env_colours(e);
        if (pass) {
            g->Enable(GL_BLEND);
            g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        set_frag(e);
        n = 0;
        for (m0 = 0; m0 < 4; m0++)
            for (m1 = 0; m1 < 4; m1++)
                for (i = 0; i < 6; i++) {
                    unsigned b0 = (i + m1) % 6, b1 = (i * 5 + m0) % 6;
                    int x, y;
                    if ((modes[m0] == GL_DECAL && b[b0].base != MB_RGB && b[b0].base != MB_RGBA) ||
                        (modes[m1] == GL_DECAL && b[b1].base != MB_RGB && b[b1].base != MB_RGBA))
                        continue;
                    x = 1 + (int)(n % 12) * 5;
                    y = 1 + (int)(n / 12) * 5;
                    n++;
                    if (x + 4 > e->w || y + 4 > e->h) continue;
                    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                    tex2x2(e, &mtex, 800 + b0, b[b0].base, b[b0].internal, (int)b0);
                    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)modes[m0]);
                    g->Enable(GL_TEXTURE_2D);
                    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
                    tex2x2(e, &mtex1, 810 + b1, b[b1].base, b[b1].internal, (int)b1 + 3);
                    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)modes[m1]);
                    g->Enable(GL_TEXTURE_2D);
                    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                    tquad2(e, x, y, x + 4, y + 4, 0, 0, 1, 1, 1, 0, 0, 1);   /* unit 1 mirrored in s */
                    if (pass) {
                        int xx, yy;
                        for (yy = y; yy < y + 4; yy++)        /* blended by its alpha */
                            for (xx = x; xx < x + 4; xx++) {
                                double c[4], o[4], tx0[4], tx1[4], c0[4];
                                double fx = (xx + 0.5 - x) / 4.0, fy = (yy + 0.5 - y) / 4.0;
                                mt_sample(e, &mtex, fx, fy, -1, tx0);
                                m_env(modes[m0], mtex.base, frag_c, tx0, env_c, c0);
                                mt_sample(e, &mtex1, 1 - fx, fy, -1, tx1);
                                m_env(modes[m1], mtex1.base, c0, tx1, env1_c, c);
                                m_over(e, c, bg_c, o);
                                m_set(e, xx, yy, o, 2);
                            }
                    } else {
                        m_tquad2(e, x, y, x + 4, y + 4, 0, 0, 1, 1, 1, 0, 0, 1, modes[m0], modes[m1], frag_c);
                    }
                }
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        g->Disable(GL_TEXTURE_2D);
        g->Disable(GL_BLEND);
        check(e, pass ? "4 x 4 modes on two units, blended by their alpha" : "4 x 4 modes on two units");
    }
    for (i = 0; i < 6; i++) {
        GLuint t0 = 800 + i, t1 = 810 + i;
        g->DeleteTextures(1, &t0);
        g->DeleteTextures(1, &t1);
    }
}

/* unit 1 on its own: unit 0 off, its coordinates elsewhere; then unit 0
 * on with an incomplete texture (off by 3.8.10) */
static void s_mtex_unit1(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (!mtex_entries(e)) return;
    clear_to(e, 0, 0, 0, 255);
    env_colours(e);
    set_frag(e);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2(e, &mtex1, 820, MB_RGBA, GL_RGBA, 5);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    tquad2(e, 2, 2, 22, 22, 0.25, 0.25, 0.25, 0.25, 0, 0, 1, 1);
    m_tquad2(e, 2, 2, 22, 22, 0.25, 0.25, 0.25, 0.25, 0, 0, 1, 1, 0, GL_MODULATE, frag_c);
    /* unit 0 enabled with a texture that has no image: still off */
    g->BindTexture(GL_TEXTURE_2D, 821);
    g->Enable(GL_TEXTURE_2D);
    tquad2(e, 26, 2, 46, 22, 0.25, 0.25, 0.25, 0.25, 1, 1, 0, 0);
    m_tquad2(e, 26, 2, 46, 22, 0.25, 0.25, 0.25, 0.25, 1, 1, 0, 0, 0, GL_MODULATE, frag_c);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    check(e, "unit 1 alone, after a unit 0 that is off");
    {
        GLuint t[2] = { 820, 821 };
        g->DeleteTextures(2, t);
    }
}

/* Not GL (G9, a driver's accommodation): Quake III's immediate path
 * (r_primitives 3, tr_shade.c R_ArrayElementDiscrete) gives
 * glMultiTexCoord2fARB the unit's number, 0 or 1, as its target, which
 * the specification refuses (GL_INVALID_ENUM); gl/ takes it as
 * GL_TEXTUREi_ARB, as Mesa does (vbo_attrib_tmp.h: the target's low three
 * bits, no error). A strip as the game sends it: glColor4ubv, the two
 * units' coordinates by number, glVertex3fv, both units MODULATE. */
static void s_compat_unit_numbers(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat xy[4][3] = { { 4, 4, 0 }, { 34, 4, 0 }, { 4, 30, 0 }, { 34, 30, 0 } };
    static const GLfloat st[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    static const GLubyte white[4] = { 255, 255, 255, 255 };
    gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
    double f[4];
    unsigned k;
    if (!mtex_entries(e)) return;
    clear_to(e, 0, 0, 0, 255);
    tex2x2(e, &mtex, 830, MB_RGBA, GL_RGBA, 2);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2(e, &mtex1, 831, MB_RGBA, GL_RGBA, 6);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    g->Begin(GL_TRIANGLE_STRIP);
    for (k = 0; k < 4; k++) {
        g->Color4ub(white[0], white[1], white[2], white[3]);
        mt2(0, st[k][0], st[k][1]);
        mt2(1, 1.0f - st[k][0], st[k][1]);  /* unit 1 mirrored in s: the units differ */
        g->Vertex3f(xy[k][0], xy[k][1], xy[k][2]);
    }
    g->End();
    expect_error(e, GL_NO_ERROR, "glMultiTexCoord2fARB(0 and 1, ...)");
    /* the same quad with the enums beside it, as the model */
    tquad2(e, 38, 4, 60, 30, 0, 0, 1, 1, 1, 0, 0, 1);
    for (k = 0; k < 4; k++) f[k] = 1.0;
    m_tquad2(e, 4, 4, 34, 30, 0, 0, 1, 1, 1, 0, 0, 1, GL_MODULATE, GL_MODULATE, f);
    m_tquad2(e, 38, 4, 60, 30, 0, 0, 1, 1, 1, 0, 0, 1, GL_MODULATE, GL_MODULATE, f);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    check(e, "unit numbers as targets draw as GL_TEXTURE0_ARB/GL_TEXTURE1_ARB");
    {
        GLint n = 2;                    /* a number beyond the units: refused (docs/history/plans/gl14-plan.md WP9: 4) */
        g->GetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, &n);
        mt2((GLenum)n, 0.0f, 0.0f);
        expect_error(e, GL_INVALID_ENUM, "glMultiTexCoord2fARB(GL_MAX_TEXTURE_UNITS, ...): no such unit");
    }
    {
        GLuint t[2] = { 830, 831 };
        g->DeleteTextures(2, t);
    }
}

/* each unit's coordinate array (glClientActiveTextureARB), glDrawArrays
 * and glDrawElements; a quad of each */
static void s_mtex_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[8], t0[8], t1[8];
    static const GLubyte idx[4] = { 0, 1, 2, 3 };
    unsigned q;
    if (!mtex_entries(e)) return;
    clear_to(e, 0, 0, 0, 255);
    env_colours(e);
    set_frag(e);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    tex2x2(e, &mtex, 830, MB_RGB, GL_RGB, 1);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2(e, &mtex1, 831, MB_L, GL_LUMINANCE, 4);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    for (q = 0; q < 4; q++) {
        v[2 * q] = (GLfloat)(q == 1 || q == 2 ? 20 : 0);
        v[2 * q + 1] = (GLfloat)(q >= 2 ? 20 : 0);
        t0[2 * q] = (GLfloat)(q == 1 || q == 2 ? 1 : 0);
        t0[2 * q + 1] = (GLfloat)(q >= 2 ? 1 : 0);
        t1[2 * q] = 1.0f - t0[2 * q];
        t1[2 * q + 1] = 1.0f - t0[2 * q + 1];
    }
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->EnableClientState(GL_VERTEX_ARRAY);
    e->ext.ClientActiveTextureARB(GL_TEXTURE0_ARB);
    g->TexCoordPointer(2, GL_FLOAT, 0, t0);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    e->ext.ClientActiveTextureARB(GL_TEXTURE1_ARB);
    g->TexCoordPointer(2, GL_FLOAT, 0, t1);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    e->ext.ClientActiveTextureARB(GL_TEXTURE0_ARB);
    g->Translatef(2.0f, 2.0f, 0.0f);
    g->DrawArrays(GL_QUADS, 0, 4);
    m_tquad2(e, 2, 2, 22, 22, 0, 0, 1, 1, 1, 1, 0, 0, GL_REPLACE, GL_MODULATE, frag_c);
    g->LoadIdentity();
    g->Translatef(24.0f, 2.0f, 0.0f);
    g->DrawElements(GL_QUADS, 4, GL_UNSIGNED_BYTE, idx);
    m_tquad2(e, 24, 2, 44, 22, 0, 0, 1, 1, 1, 1, 0, 0, GL_REPLACE, GL_MODULATE, frag_c);
    /* unit 1's array off: its current coordinates */
    e->ext.ClientActiveTextureARB(GL_TEXTURE1_ARB);
    g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    e->ext.ClientActiveTextureARB(GL_TEXTURE0_ARB);
    e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, 0.75f, 0.25f);
    g->LoadIdentity();
    g->Translatef(2.0f, 24.0f, 0.0f);
    if (e->h >= 46) {
        g->DrawArrays(GL_QUADS, 0, 4);
        m_tquad2(e, 2, 24, 22, 44, 0, 0, 1, 1, 0.75, 0.25, 0.75, 0.25, GL_REPLACE, GL_MODULATE, frag_c);
    }
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    check(e, "each unit's coordinate array");
    {
        GLuint t[2] = { 830, 831 };
        g->DeleteTextures(2, t);
    }
}

/* the state each unit has: bindings, parameters and the environment
 * belong to the active unit; a texture deleted while unit 1 has it bound
 * leaves unit 1 the default texture (3.8.8), which has no image: off */
static void s_mtex_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint b0 = -1, b1 = -1;
    GLuint t = 841;
    if (!mtex_entries(e)) return;
    clear_to(e, 0, 0, 0, 255);
    env_colours(e);
    set_frag(e);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    tex2x2(e, &mtex, 840, MB_RGBA, GL_RGBA, 2);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2(e, &mtex1, 841, MB_RGB, GL_RGB, 6);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    g->Enable(GL_TEXTURE_2D);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b1);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b0);
    say(e, b0 == 840 && b1 == 841, "", "GL_TEXTURE_BINDING_2D of units 0 and 1: %d %d", b0, b1);
    tquad2(e, 2, 2, 22, 22, 0, 0, 1, 1, 0, 0, 1, 1);
    m_tquad2(e, 2, 2, 22, 22, 0, 0, 1, 1, 0, 0, 1, 1, GL_MODULATE, GL_DECAL, frag_c);
    g->DeleteTextures(1, &t);                           /* unit 1's texture: unit 1 now off */
    tquad2(e, 26, 2, 46, 22, 0, 0, 1, 1, 0, 0, 1, 1);
    m_tquad2(e, 26, 2, 46, 22, 0, 0, 1, 1, 0, 0, 1, 1, GL_MODULATE, 0, frag_c);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->GetIntegerv(GL_TEXTURE_BINDING_2D, &b1);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    say(e, b1 == 0, "", "unit 1 after its texture was deleted: %d", b1);
    check(e, "bindings, environments, a deleted texture per unit");
    t = 840;
    g->DeleteTextures(1, &t);
}

/* ------------------------------------------------------------ envadd */

/* GL_EXT_texture_env_add's GL_ADD: Cf + Ct (clamped), alpha Af At (Af +
 * Ai for intensity) */
static void m_add(int base, const double *f, const double *t, double *o)
{
    int k;
    for (k = 0; k < 4; k++) o[k] = f[k];
    if (base != MB_A)
        for (k = 0; k < 3; k++) o[k] = f[k] + t[base == MB_RGB || base == MB_RGBA ? k : 0];
    if (base == MB_I) o[3] = f[3] + t[0];
    else if (base == MB_A || base == MB_LA || base == MB_RGBA) o[3] = f[3] * t[3];
    for (k = 0; k < 4; k++) if (o[k] > 1) o[k] = 1;
}

/* GL_ADD on the six base formats on unit 0, then on unit 1 over a
 * modulated unit 0 (Quake III's additive two-texture stages) */
static void s_envadd(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; int base; } b[6] = {
        { GL_ALPHA, MB_A }, { GL_LUMINANCE, MB_L }, { GL_LUMINANCE_ALPHA, MB_LA }, { GL_INTENSITY, MB_I },
        { GL_RGB, MB_RGB }, { GL_RGBA, MB_RGBA } };
    unsigned i;
    GLenum err;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    err = g->GetError();
    if (err != GL_NO_ERROR) {
        say(e, 0, "GL_ADD", "refused (%x): GL_EXT_texture_env_add neither reported nor pending (GL_OPT_EXT_TEST)", err);
        g->Disable(GL_TEXTURE_2D);
        return;
    }
    set_frag(e);
    for (i = 0; i < 6; i++) {
        int x = 1 + (int)i * 10, y, xx, yy;
        if (x + 8 > e->w) continue;
        tex2x2(e, &mtex, 850 + i, b[i].base, b[i].internal, (int)i);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
        y = 1;
        tquad(e, x, y, x + 8, y + 8, 0, 0, 1, 1);
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double t[4], o[4];
                mt_sample(e, &mtex, (xx + 0.5 - x) / 8.0, (yy + 0.5 - y) / 8.0, -1, t);
                m_add(b[i].base, frag_c, t, o);
                m_set(e, xx, yy, o, 2);
            }
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_ADD on 6 base formats");
    if (!mtex_entries(e)) return;
    clear_to(e, 0, 0, 0, 255);
    set_frag(e);
    env_colours(e);
    for (i = 0; i < 6; i++) {
        int x = 1 + (int)i * 10, y = 12, xx, yy;
        if (x + 8 > e->w || y + 8 > e->h) continue;
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        tex2x2(e, &mtex, 860, MB_RGB, GL_RGB, 9);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        g->Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        tex2x2(e, &mtex1, 850 + i, b[i].base, b[i].internal, (int)i);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
        g->Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        tquad2(e, x, y, x + 8, y + 8, 0, 0, 1, 1, 0, 1, 1, 0);
        for (yy = y; yy < y + 8; yy++)
            for (xx = x; xx < x + 8; xx++) {
                double fx = (xx + 0.5 - x) / 8.0, fy = (yy + 0.5 - y) / 8.0, t0[4], t1[4], c0[4], o[4];
                mt_sample(e, &mtex, fx, fy, -1, t0);
                m_env(GL_MODULATE, MB_RGB, frag_c, t0, env_c, c0);
                mt_sample(e, &mtex1, fx, 1 - fy, -1, t1);
                m_add(b[i].base, c0, t1, o);
                m_set(e, xx, yy, o, 2);
            }
    }
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_ADD on unit 1 over GL_MODULATE on unit 0");
    for (i = 0; i < 6; i++) {
        GLuint t = 850 + i;
        g->DeleteTextures(1, &t);
    }
    {
        GLuint t = 860;
        g->DeleteTextures(1, &t);
    }
}

/* ------------------------------------------------------------ clip */

/* the planes in eye coordinates and the pixel centres against them: with
 * the scenes' orthographic projection and an identity modelview at the
 * draw, eye coordinates are window coordinates (z 0) */
static void m_clip(struct gls *e, const double (*p)[4], unsigned np, const double c[4])
{
    int x, y;
    unsigned k;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double d = 1e9, ds[NV50_MS_MAX];
            int q;
            for (q = 0; q < ms_n; q++) ds[q] = 1e9;
            for (k = 0; k < np; k++) {
                double n = p[k][0] * p[k][0] + p[k][1] * p[k][1], s = n, r, v;
                int it;
                for (it = 0; it < 40; it++) s = 0.5 * (s + n / s);   /* sqrt */
                v = (p[k][0] * (x + 0.5) + p[k][1] * (y + 0.5) + p[k][3]) / s;
                r = v;
                if (r < d) d = r;
                for (q = 0; ms_n > 1 && q < ms_n; q++) {    /* forced FSAA: at each sample */
                    v = (p[k][0] * (x + ms_off[q][0]) + p[k][1] * (y + ms_off[q][1]) + p[k][3]) / s;
                    if (v < ds[q]) ds[q] = v;
                }
            }
            if (ms_n > 1) m_cover(e, x, y, ds, c, 1);
            else if (d > EDGE) m_set(e, x, y, c, 1);
            else if (d > -EDGE) m_dc(e, x, y);
        }
}

/* GL_MAX_CLIP_PLANES (caps.c's row names this scene) and six planes at
 * once around the drawable's middle */
static void s_clip_six(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double p[6][4], c[4];
    GLubyte b[4];
    GLint n = 0;
    unsigned k;
    double cx = e->w * 0.5 + 0.31, cy = e->h * 0.5 - 0.27;
    g->GetIntegerv(GL_MAX_CLIP_PLANES, &n);
    say(e, n >= 6, "", "GL_MAX_CLIP_PLANES %d", n);
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 6; k++) {          /* a hexagon: normals at 60 degree steps, 14.3 pixels from the middle */
        static const double cs[6][2] = { { 1, 0 }, { 0.5, 0.8660254037844386 }, { -0.5, 0.8660254037844386 },
                                         { -1, 0 }, { -0.5, -0.8660254037844386 }, { 0.5, -0.8660254037844386 } };
        GLdouble eq[4];
        p[k][0] = -cs[k][0];
        p[k][1] = -cs[k][1];
        p[k][2] = 0;
        p[k][3] = 14.3 + cs[k][0] * cx + cs[k][1] * cy;
        eq[0] = p[k][0]; eq[1] = p[k][1]; eq[2] = p[k][2]; eq[3] = p[k][3];
        g->ClipPlane(GL_CLIP_PLANE0 + k, eq);
        g->Enable(GL_CLIP_PLANE0 + k);
    }
    colour_of(3, c, b);
    col(e, b);
    g->Rectf(-5.0f, -5.0f, (GLfloat)e->w + 5.0f, (GLfloat)e->h + 5.0f);
    for (k = 0; k < 6; k++) g->Disable(GL_CLIP_PLANE0 + k);
    m_clip(e, (const double (*)[4])p, 6, c);
    check(e, "six planes: a hexagon");
}

/* 2.11: a plane is taken through the inverse of the modelview when it is
 * given; drawn later under other matrices it stays where it was in eye
 * coordinates. Two planes given under a rotation and translation, drawn
 * under the identity and under another rotation; glGetClipPlane gives
 * them back in eye coordinates. */
static void s_clip_eye(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLdouble eq0[4] = { 1, 0, 0, -3 }, eq1[4] = { 0, -1, 0, 9 };
    double p[2][4], c[4], ang = 30.0 * 3.14159265358979323846 / 180.0, co, si, tx = 30.5, ty = 20.25;
    GLdouble got[4];
    GLubyte b[4];
    int k, ok = 1, it;
    /* the model: M = T(tx, ty) Rz(30), M^-1 = Rz(-30) T(-tx, -ty); p' = p M^-1:
     * (a row times the matrix): p'.x = p.x cos - p.y sin, p'.y = p.x sin + p.y cos,
     * p'.w = p.w - (p'.x tx + p'.y ty) */
    {   /* cos and sin of 30 degrees without libm */
        double t = ang, t2 = t * t;
        co = 1 - t2 / 2 + t2 * t2 / 24 - t2 * t2 * t2 / 720 + t2 * t2 * t2 * t2 / 40320;
        si = t - t * t2 / 6 + t * t2 * t2 / 120 - t * t2 * t2 * t2 / 5040 + t * t2 * t2 * t2 * t2 / 362880;
        (void)it;
    }
    for (k = 0; k < 2; k++) {
        const GLdouble *q = k ? eq1 : eq0;
        p[k][0] = q[0] * co - q[1] * si;
        p[k][1] = q[0] * si + q[1] * co;
        p[k][2] = q[2];
        p[k][3] = q[3] - (p[k][0] * tx + p[k][1] * ty);
    }
    clear_to(e, 0, 0, 0, 255);
    g->Translatef((GLfloat)tx, (GLfloat)ty, 0.0f);
    g->Rotatef(30.0f, 0.0f, 0.0f, 1.0f);
    g->ClipPlane(GL_CLIP_PLANE0, eq0);
    g->ClipPlane(GL_CLIP_PLANE3, eq1);
    g->Enable(GL_CLIP_PLANE0);
    g->Enable(GL_CLIP_PLANE3);
    g->LoadIdentity();
    for (k = 0; k < 2; k++) {
        g->GetClipPlane(k ? GL_CLIP_PLANE3 : GL_CLIP_PLANE0, got);
        for (it = 0; it < 4; it++)
            if (got[it] < p[k][it] - 1e-4 * (1 + (p[k][it] < 0 ? -p[k][it] : p[k][it])) ||
                got[it] > p[k][it] + 1e-4 * (1 + (p[k][it] < 0 ? -p[k][it] : p[k][it])))
                ok = 0;
    }
    say(e, ok, "glGetClipPlane", "the planes in eye coordinates");
    colour_of(4, c, b);
    col(e, b);
    g->Rectf(-5.0f, -5.0f, (GLfloat)e->w + 5.0f, (GLfloat)e->h + 5.0f);
    m_clip(e, (const double (*)[4])p, 2, c);
    check(e, "planes given under a rotation, drawn under the identity");
    /* drawn under another rotation: the same eye-space planes */
    clear_to(e, 0, 0, 0, 255);
    g->Translatef((GLfloat)e->w * 0.5f, (GLfloat)e->h * 0.5f, 0.0f);
    g->Rotatef(-50.0f, 0.0f, 0.0f, 1.0f);
    colour_of(5, c, b);
    col(e, b);
    g->Rectf(-200.0f, -200.0f, 200.0f, 200.0f);
    g->LoadIdentity();
    g->Disable(GL_CLIP_PLANE0);
    g->Disable(GL_CLIP_PLANE3);
    m_clip(e, (const double (*)[4])p, 2, c);
    check(e, "the same planes under another modelview at the draw");
}

/* a plane through z under a frustum: z_eye <= -4 kept on a floor from
 * z -2 to -10; in the picture the cut is the row where the floor is at
 * z -4 (a horizontal line, the floor's y being constant) */
static void s_clip_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLdouble eq[4] = { 0, 0, -1, -4 };
    static const double fl[4][3] = { { -3, -1, -2 }, { 3, -1, -2 }, { 3, -1, -10 }, { -3, -1, -10 } };
    double c[4], blk[4] = { 0, 0, 0, 1 }, p[16], vp[4], ycut;
    struct mv v[4];
    GLubyte b[4];
    int x, y, k;
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.0, 20.0);
    g->MatrixMode(GL_MODELVIEW);
    g->ClipPlane(GL_CLIP_PLANE1, eq);
    g->Enable(GL_CLIP_PLANE1);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    for (k = 0; k < 4; k++) g->Vertex3f((GLfloat)fl[k][0], (GLfloat)fl[k][1], (GLfloat)fl[k][2]);
    g->End();
    g->Disable(GL_CLIP_PLANE1);
    for (k = 0; k < 16; k++) p[k] = 0;      /* glFrustum's matrix (2.10.2) */
    p[0] = 1; p[5] = 1 / 0.75; p[10] = -21.0 / 19.0; p[11] = -1; p[14] = -40.0 / 19.0;
    vp_full(e, vp);
    for (k = 0; k < 4; k++) {
        double o[4];
        o[0] = fl[k][0]; o[1] = fl[k][1]; o[2] = fl[k][2]; o[3] = 1;
        project(p, vp, o, &v[k]);
    }
    m_tri(e, &v[0], &v[1], &v[2], c);
    m_tri(e, &v[0], &v[2], &v[3], c);
    /* the floor's row at z -4: y_ndc = (-1 / 4) / 0.75 */
    ycut = (1.0 - 1.0 / 3.0) * e->h * 0.5;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double d = y + 0.5 - ycut;
            if (ms_n > 1) {             /* forced FSAA: the samples below the cut are clipped */
                double ds[NV50_MS_MAX];
                int q;
                for (q = 0; q < ms_n; q++) ds[q] = ycut - (y + ms_off[q][1]);
                m_cover(e, x, y, ds, blk, 1);
            } else if (d < -EDGE) m_set(e, x, y, blk, 1);
            else if (d < EDGE) m_dc(e, x, y);
        }
    check(e, "a plane through the depth of a floor under a frustum");
}

/* ------------------------------------------------------------ stencil */

/* Quake III's stencil shadows (tr_shadows.c RB_ShadowTessEnd and
 * RB_ShadowFinish): a floor, the shadow volume's faces with the colour
 * mask off, front faces (back ones culled) incrementing where they pass
 * the depth test, back faces decrementing, then the darkening quad where
 * the stencil is not 0, blended DST_COLOR x ZERO */
static void s_st_shadow(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static int st[GLS_MAX_W * GLS_MAX_H];
    /* volumes: a rectangle with its front face at z_f and back face at z_b (object z; window depth
     * (1 - z) / 2 under the scenes' projection: larger z is nearer) */
    static const struct { double x0, y0, x1, y1, zf, zb; } vol[3] = {
        { 6, 6, 26, 26, 0.6, -0.6 },        /* through the floor: shadow */
        { 30, 6, 50, 26, 0.8, 0.4 },        /* in front of the floor: none */
        { 14, 30, 58, 44, 0.6, -0.6 },      /* past the floor's top edge: shadow on the floor only */
    };
    double floor_c[4] = { 1, 1, 1, 1 }, bg[4], dark[4], half = 128 / 255.0;
    int x, y, v, k;
    if (!e->sbits || !e->dbits) return;
    bg[0] = bg[1] = bg[2] = 64 / 255.0; bg[3] = 1;
    clear_to(e, 64, 64, 64, 255);
    g->ClearDepth(1.0);
    g->ClearStencil(0);
    g->Clear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LEQUAL);
    g->Color4ub(255, 255, 255, 255);
    g->Rectf(2.0f, 2.0f, (GLfloat)e->w - 2.0f, 36.0f);      /* the floor at z 0 */
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) st[y * e->w + x] = 0;
    m_rect(e, 2, 2, e->w - 2, 36, floor_c);
    /* the volumes, as RB_ShadowTessEnd: colour off, depth not written */
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->DepthMask(GL_FALSE);
    g->Enable(GL_STENCIL_TEST);
    g->StencilFunc(GL_ALWAYS, 1, 255);
    g->Enable(GL_CULL_FACE);
    for (k = 0; k < 2; k++) {
        unsigned i;
        g->CullFace(k ? GL_FRONT : GL_BACK);
        g->StencilOp(GL_KEEP, GL_KEEP, k ? GL_DECR : GL_INCR);
        for (i = 0; i < 3; i++) {
            /* the front face counter-clockwise at zf, the back face clockwise at zb */
            g->Begin(GL_QUADS);
            if (!k) {
                g->Vertex3f((GLfloat)vol[i].x0, (GLfloat)vol[i].y0, (GLfloat)vol[i].zf);
                g->Vertex3f((GLfloat)vol[i].x1, (GLfloat)vol[i].y0, (GLfloat)vol[i].zf);
                g->Vertex3f((GLfloat)vol[i].x1, (GLfloat)vol[i].y1, (GLfloat)vol[i].zf);
                g->Vertex3f((GLfloat)vol[i].x0, (GLfloat)vol[i].y1, (GLfloat)vol[i].zf);
            } else {
                g->Vertex3f((GLfloat)vol[i].x0, (GLfloat)vol[i].y0, (GLfloat)vol[i].zb);
                g->Vertex3f((GLfloat)vol[i].x0, (GLfloat)vol[i].y1, (GLfloat)vol[i].zb);
                g->Vertex3f((GLfloat)vol[i].x1, (GLfloat)vol[i].y1, (GLfloat)vol[i].zb);
                g->Vertex3f((GLfloat)vol[i].x1, (GLfloat)vol[i].y0, (GLfloat)vol[i].zb);
            }
            g->End();
            /* the model: the face's pixels where it passes LEQUAL against the floor (z 0) or the clear */
            for (y = 0; y < e->h; y++)
                for (x = 0; x < e->w; x++) {
                    double cx = x + 0.5, cy = y + 0.5, z = k ? vol[i].zb : vol[i].zf;
                    int on_floor = cx > 2 && cx < e->w - 2 && cy > 2 && cy < 36;
                    if (cx <= vol[i].x0 || cx >= vol[i].x1 || cy <= vol[i].y0 || cy >= vol[i].y1) continue;
                    if (on_floor && z < 0) continue;              /* behind the floor: depth fails */
                    v = st[y * e->w + x] + (k ? -1 : 1);
                    st[y * e->w + x] = v < 0 ? 0 : v > 255 ? 255 : v;
                }
        }
    }
    g->Disable(GL_CULL_FACE);
    g->CullFace(GL_BACK);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->DepthMask(GL_TRUE);
    /* RB_ShadowFinish: NOTEQUAL 0, the colour multiplied by one half */
    g->Disable(GL_DEPTH_TEST);
    g->StencilFunc(GL_NOTEQUAL, 0, 255);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_DST_COLOR, GL_ZERO);
    g->Color4ub(128, 128, 128, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    g->Disable(GL_BLEND);
    g->Disable(GL_STENCIL_TEST);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double cx = x + 0.5, cy = y + 0.5;
            int on_floor = cx > 2 && cx < e->w - 2 && cy > 2 && cy < 36, near_edge = 0;
            unsigned i;
            for (i = 0; i < 3; i++) {
                double dx0 = cx - vol[i].x0, dx1 = vol[i].x1 - cx, dy0 = cy - vol[i].y0, dy1 = vol[i].y1 - cy;
                if ((dx0 > -EDGE && dx0 < EDGE) || (dx1 > -EDGE && dx1 < EDGE) || (dy0 > -EDGE && dy0 < EDGE) ||
                    (dy1 > -EDGE && dy1 < EDGE))
                    near_edge = 1;
            }
            if (near_edge) { m_dc(e, x, y); continue; }
            if (!st[y * e->w + x]) continue;
            for (k = 0; k < 4; k++) dark[k] = (on_floor ? floor_c[k] : bg[k]) * (k < 3 ? half : 1.0);
            dark[3] = 1.0;
            m_set(e, x, y, dark, 2);
        }
    check(e, "volumes through, in front of and past the floor");
    g->DepthFunc(GL_LESS);
}

/* glClearStencil and stencil clears inside scissor boxes, revealed by
 * GL_EQUAL passes */
static void s_st_clear(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { int x0, y0, x1, y1, v; } box[3] = { { 4, 4, 30, 24, 3 }, { 20, 16, 50, 40, 7 }, { 40, 2, 60, 12, 255 } };
    static const int vals[4] = { 0, 3, 7, 255 };
    int i, x, y;
    if (!e->sbits) return;
    clear_to(e, 0, 0, 0, 255);
    g->ClearStencil(0);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_SCISSOR_TEST);
    for (i = 0; i < 3; i++) {
        g->Scissor(box[i].x0, box[i].y0, box[i].x1 - box[i].x0, box[i].y1 - box[i].y0);
        g->ClearStencil(box[i].v);
        g->Clear(GL_STENCIL_BUFFER_BIT);
    }
    g->Disable(GL_SCISSOR_TEST);
    g->Enable(GL_STENCIL_TEST);
    for (i = 0; i < 4; i++) {
        double c[4];
        GLubyte b[4];
        colour_of(i + 1, c, b);
        col(e, b);
        g->StencilFunc(GL_EQUAL, vals[i], 255);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                int v = 0, k;
                for (k = 0; k < 3; k++)
                    if (x >= box[k].x0 && x < box[k].x1 && y >= box[k].y0 && y < box[k].y1) v = box[k].v;
                if (v == vals[i]) m_set(e, x, y, c, 1);
            }
    }
    g->Disable(GL_STENCIL_TEST);
    g->ClearStencil(0);
    check(e, "stencil clears in scissor boxes: 0, 3, 7, 255");
}

/* the write mask (glStencilMask) on draws and the value mask of
 * glStencilFunc */
static void s_st_mask(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static int sv[GLS_MAX_W * GLS_MAX_H];
    int x, y, i;
    if (!e->sbits) return;
    clear_to(e, 0, 0, 0, 255);
    g->ClearStencil(0x55);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->ClearStencil(0);
    for (i = 0; i < e->w * e->h; i++) sv[i] = 0x55;
    g->Enable(GL_STENCIL_TEST);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    /* REPLACE 0xff through mask 0x0f: low bits set */
    g->StencilFunc(GL_ALWAYS, 0xff, 255);
    g->StencilMask(0x0f);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    g->Rectf(4.0f, 4.0f, 34.0f, 30.0f);
    for (y = 4; y < 30 && y < e->h; y++) for (x = 4; x < 34; x++) sv[y * e->w + x] = (sv[y * e->w + x] & 0xf0) | 0x0f;
    /* INVERT through mask 0xf0 */
    g->StencilMask(0xf0);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
    g->Rectf(20.0f, 14.0f, 58.0f, 42.0f);
    for (y = 14; y < 42 && y < e->h; y++)
        for (x = 20; x < 58 && x < e->w; x++) sv[y * e->w + x] = (sv[y * e->w + x] & 0x0f) | (~sv[y * e->w + x] & 0xf0);
    g->StencilMask(255);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    /* reveal by the low nibble, then by the high one */
    for (i = 0; i < 2; i++) {
        static const int lo[2] = { 0x0f, 0x05 }, hi[2] = { 0x50, 0xa0 };
        int k;
        for (k = 0; k < 2; k++) {
            double c[4];
            GLubyte b[4];
            int ref = i ? hi[k] : lo[k], mask = i ? 0xf0 : 0x0f;
            colour_of(i * 2 + k + 1, c, b);
            col(e, b);
            g->StencilFunc(GL_EQUAL, ref, (GLuint)mask);
            g->Rectf(0.0f, (GLfloat)(i * e->h / 2), (GLfloat)e->w, (GLfloat)((i + 1) * e->h / 2));
            for (y = i * e->h / 2; y < (i + 1) * e->h / 2; y++)
                for (x = 0; x < e->w; x++)
                    if ((sv[y * e->w + x] & mask) == ref) m_set(e, x, y, c, 1);
        }
    }
    g->Disable(GL_STENCIL_TEST);
    check(e, "write masks 0x0f and 0xf0, value masks 0x0f and 0xf0");
}

/* ------------------------------------------------------------ bgra */

static int bgra_ok(struct gls *e, const char *what)
{
    GLenum err = e->gl.GetError();
    if (err == GL_NO_ERROR) return 1;
    say(e, 0, what, "refused (%x): GL_EXT_bgra neither reported nor pending (GL_OPT_EXT_TEST)", err);
    while (e->gl.GetError() != GL_NO_ERROR) { }
    return 0;
}

/* textures from GL_BGR_EXT and GL_BGRA_EXT texels of unsigned bytes,
 * unsigned shorts and floats into RGBA, RGB and luminance storage, drawn
 * texel for pixel with GL_REPLACE; and glTexSubImage2D in BGRA */
static void s_bgra_tex(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; GLenum fmt, type; int base; } f[] = {
        { GL_RGBA, GL_BGRA_EXT, GL_UNSIGNED_BYTE, MB_RGBA }, { GL_RGB, GL_BGRA_EXT, GL_UNSIGNED_BYTE, MB_RGB },
        { GL_RGB, GL_BGR_EXT, GL_UNSIGNED_BYTE, MB_RGB }, { GL_RGBA, GL_BGR_EXT, GL_UNSIGNED_BYTE, MB_RGBA },
        { GL_RGBA8, GL_BGRA_EXT, GL_UNSIGNED_SHORT, MB_RGBA }, { GL_RGB8, GL_BGR_EXT, GL_FLOAT, MB_RGB },
        { GL_LUMINANCE, GL_BGRA_EXT, GL_UNSIGNED_BYTE, MB_L }, { GL_ALPHA, GL_BGRA_EXT, GL_FLOAT, MB_A },
    };
    static unsigned char img[16 * 16];
    unsigned i, j, k;
    clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    set_frag(e);
    for (i = 0; i < sizeof f / sizeof f[0]; i++) {
        int x = 1 + (int)i * 6, y = 1;
        unsigned n = f[i].fmt == GL_BGRA_EXT ? 4 : 3, es = f[i].type == GL_UNSIGNED_BYTE ? 1 : f[i].type == GL_FLOAT ? 4 : 2;
        if (x + 4 > e->w) continue;
        mt_init(&mtex, 4, 4, f[i].base);
        mtex.minf = mtex.magf = GL_NEAREST;
        for (j = 0; j < 16; j++) {
            unsigned char *px = &mtex.tx[0][j * 4];
            for (k = 0; k < 4; k++) px[k] = tbyte((int)(j + i), (int)k);
            if (n == 3) px[3] = 255;
            /* the client's B, G, R, A */
            for (k = 0; k < n; k++) {
                int v = px[k == 0 ? 2 : k == 2 ? 0 : k];
                unsigned char *d = img + (j * n + k) * es;
                if (es == 1) *d = (unsigned char)v;
                else if (es == 2) { GLushort s = (GLushort)(v * 257); memcpy(d, &s, 2); }
                else { GLfloat fv = (GLfloat)(v / 255.0); memcpy(d, &fv, 4); }
            }
        }
        g->BindTexture(GL_TEXTURE_2D, 900 + i);
        tex_params(e, &mtex);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        g->TexImage2D(GL_TEXTURE_2D, 0, f[i].internal, 4, 4, 0, f[i].fmt, f[i].type, img);
        g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        if (!bgra_ok(e, "glTexImage2D")) break;
        for (j = 0; j < 16; j++) keep(f[i].base, &mtex.tx[0][j * 4]);
        tquad(e, x, y, x + 4, y + 4, 0, 0, 1, 1);
        m_tquad(e, &mtex, x, y, x + 4, y + 4, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, bg_c, 2);
    }
    /* a sub-image of BGRA bytes into an RGBA texture: a 2 x 3 block at (1, 0) */
    if (e->h >= 12) {
        mt_init(&mtex, 4, 4, MB_RGBA);
        mtex.minf = mtex.magf = GL_NEAREST;
        for (j = 0; j < 16; j++)
            for (k = 0; k < 4; k++) mtex.tx[0][j * 4 + k] = tbyte((int)j + 3, (int)k);
        g->BindTexture(GL_TEXTURE_2D, 920);
        tex_params(e, &mtex);
        tex_upload(e, &mtex, 0, GL_RGBA, GL_RGBA);
        for (j = 0; j < 6; j++) {
            int tx = 1 + (int)(j % 2), ty = (int)(j / 2);
            unsigned char *m = &mtex.tx[0][(ty * 4 + tx) * 4];
            m[0] = (unsigned char)(250 - j * 30); m[1] = (unsigned char)(j * 40); m[2] = 77; m[3] = (unsigned char)(255 - j * 10);
            img[j * 4] = m[2]; img[j * 4 + 1] = m[1]; img[j * 4 + 2] = m[0]; img[j * 4 + 3] = m[3];
        }
        g->TexSubImage2D(GL_TEXTURE_2D, 0, 1, 0, 2, 3, GL_BGRA_EXT, GL_UNSIGNED_BYTE, img);
        if (bgra_ok(e, "glTexSubImage2D")) {
            tquad(e, 1, 7, 5, 11, 0, 0, 1, 1);
            m_tquad(e, &mtex, 1, 7, 5, 11, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, bg_c, 2);
        }
    }
    g->Disable(GL_BLEND);
    g->Disable(GL_TEXTURE_2D);
    check(e, "BGR and BGRA texels of bytes, shorts and floats, a BGRA sub-image");
    for (i = 0; i <= 20; i++) {
        GLuint t = 900 + i;
        g->DeleteTextures(1, &t);
    }
}

/* glReadPixels in GL_BGRA_EXT and GL_BGR_EXT: the RGBA read with red and
 * blue exchanged, bytes and floats, under alignments 1 and 4 */
static void s_bgra_read(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte ref[GLS_MAX_W * GLS_MAX_H * 4], b8[GLS_MAX_W * GLS_MAX_H * 4 + 64];
    static GLfloat bf[GLS_MAX_W * GLS_MAX_H * 4 + 16];
    int x, y, w = 13, h = 7, bad = 0, n, a;
    pattern(e);
    g->ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, ref);
    for (n = 3; n <= 4; n++)
        for (a = 1; a <= 4; a *= 4) {
            int stride = ((w * n) + a - 1) / a * a;
            g->PixelStorei(GL_PACK_ALIGNMENT, a);
            g->ReadPixels(5, 3, w, h, n == 4 ? GL_BGRA_EXT : GL_BGR_EXT, GL_UNSIGNED_BYTE, b8);
            if (!bgra_ok(e, "glReadPixels")) { g->PixelStorei(GL_PACK_ALIGNMENT, 4); return; }
            g->ReadPixels(5, 3, w, h, n == 4 ? GL_BGRA_EXT : GL_BGR_EXT, GL_FLOAT, bf);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    const GLubyte *r = ref + ((3 + y) * e->w + 5 + x) * 4;
                    const GLubyte *p = b8 + y * stride + x * n;
                    const GLfloat *q = bf + (y * w + x) * n;
                    int k;
                    for (k = 0; k < n; k++) {
                        int want = r[k == 0 ? 2 : k == 2 ? 0 : k];
                        if (p[k] != want) bad++;
                        if (q[k] < want / 255.0f - 1e-6f || q[k] > want / 255.0f + 1e-6f) bad++;
                    }
                }
        }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    say(e, bad == 0, "", "13 x 7 at (5, 3) as BGR and BGRA, bytes and floats, alignments 1 and 4: %d components wrong", bad);
}

/* ------------------------------------------------------------ fog (G10) */

/* e^x and the square root without libm (gltest has no C runtime) */
static double m_exp(double x)
{
    double s = 1, term = 1;
    int n = 0, i;
    while (x > 0.25 || x < -0.25) { x *= 0.5; n++; }
    for (i = 1; i < 16; i++) { term *= x / i; s += term; }
    while (n-- > 0) s *= s;
    return s;
}

static double m_sqrt(double v)
{
    double s = v > 1 ? v : 1;
    int i;
    if (v <= 0) return 0;
    for (i = 0; i < 60; i++) s = 0.5 * (s + v / s);
    return s;
}

/* GL 1.1 3.10: the fog state, and what it makes of a fragment colour c
 * at fog distance z: f clamped to [0, 1], C = f Cr + (1 - f) Cf for RGB,
 * alpha unchanged */
struct mfog { GLenum mode; double start, end, density; double col[4]; };

static void m_fog(const struct mfog *f, double z, const double *c, double *o)
{
    double k;
    int i;
    if (f->mode == GL_LINEAR) k = (f->end - z) / (f->end - f->start);
    else if (f->mode == GL_EXP) k = m_exp(-f->density * z);
    else k = m_exp(-(f->density * z) * (f->density * z));
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    for (i = 0; i < 3; i++) o[i] = k * c[i] + (1 - k) * f->col[i];
    o[3] = c[3];
}

static void fog_on(struct gls *e, const struct mfog *f)
{
    const struct gls_gl *g = &e->gl;
    GLfloat c[4];
    int k;
    for (k = 0; k < 4; k++) c[k] = (GLfloat)f->col[k];
    g->Fogi(GL_FOG_MODE, (GLint)f->mode);
    g->Fogf(GL_FOG_START, (GLfloat)f->start);
    g->Fogf(GL_FOG_END, (GLfloat)f->end);
    g->Fogf(GL_FOG_DENSITY, (GLfloat)f->density);
    g->Fogfv(GL_FOG_COLOR, c);
    g->Enable(GL_FOG);
}

static void mfog_init(struct mfog *f, GLenum mode, double start, double end, double density)
{
    f->mode = mode;
    f->start = start;
    f->end = end;
    f->density = density;
    f->col[0] = 32 / 255.0;
    f->col[1] = 128 / 255.0;
    f->col[2] = 224 / 255.0;
    f->col[3] = 64 / 255.0;             /* the fog colour's alpha is not used */
}

/* glOrtho(0, w, 0, h, n, f): object x, y are window coordinates, object z
 * the eye z; the clip z (-2 z / (f - n) - (f + n) / (f - n)) is neither
 * |z_eye| nor w = 1, so Direct3D's table-fog depth would differ */
static void ortho_depth(struct gls *e, double n, double f)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Ortho(0.0, e->w, 0.0, e->h, n, f);
    e->gl.MatrixMode(GL_MODELVIEW);
}

/* m_rect with a tolerance (computed colours are judged as interpolated) */
static void m_rect_how(struct gls *e, double x0, double y0, double x1, double y1, const double c[4], int how)
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double cx = x + 0.5, cy = y + 0.5;
            if (cx > x0 + EDGE && cx < x1 - EDGE && cy > y0 + EDGE && cy < y1 - EDGE) m_set(e, x, y, c, how);
            else if (cx > x0 - EDGE && cx < x1 + EDGE && cy > y0 - EDGE && cy < y1 + EDGE) m_dc(e, x, y);
        }
}

/* a quad over window x0..x1, y0..y1 whose eye z goes from z0 at x0 to z1 at x1 */
static void ezquad(struct gls *e, double x0, double y0, double x1, double y1, double z0, double z1)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_QUADS);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)z0);
    g->Vertex3f((GLfloat)x1, (GLfloat)y0, (GLfloat)z1);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, (GLfloat)z1);
    g->Vertex3f((GLfloat)x0, (GLfloat)y1, (GLfloat)z0);
    g->End();
}

/* its model: the fog of each pixel's own |z| (`sign`: z as it is, GL_EYE_PLANE) */
static void m_ezquad(struct gls *e, const struct mfog *f, int x0, int y0, int x1, int y1, double z0, double z1,
                    const double *c, int sign)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            double z = z0 + (x + 0.5 - x0) / (x1 - x0) * (z1 - z0), o[4];
            m_fog(f, sign ? z : z < 0 ? -z : z, c, o);
            m_set(e, x, y, o, 2);
        }
}

/* the three modes at six depths, one quad each at a constant eye z, a
 * cell each across the drawable: from unfogged (nearer than the linear
 * start) to all fog colour (beyond its end) */
static void s_fog_modes(struct gls *e)
{
    static const GLenum modes[3] = { GL_LINEAR, GL_EXP, GL_EXP2 };
    static const char *const what[3] = { "GL_LINEAR at six depths", "GL_EXP at six depths", "GL_EXP2 at six depths" };
    static const double z[6] = { 1.0, 3.5, 6.0, 9.5, 14.0, 22.0 };
    struct mfog f;
    unsigned m, k;
    int cw = (e->w - 2) / 6;
    ortho_depth(e, -2.0, 40.0);
    for (m = 0; m < 3; m++) {
        mfog_init(&f, modes[m], 2.0, 16.0, m == 1 ? 0.15 : 0.09);
        clear_to(e, 0, 0, 0, 255);
        fog_on(e, &f);
        for (k = 0; k < 6; k++) {
            double c[4], o[4];
            GLubyte b[4];
            int x0 = 1 + (int)k * cw;
            colour_of((int)k + 1, c, b);
            col(e, b);
            ezquad(e, x0, 2, x0 + cw - 1, e->h - 2, -z[k], -z[k]);
            m_fog(&f, z[k], c, o);
            m_rect_how(e, x0, 2, x0 + cw - 1, e->h - 2, o, 2);
        }
        e->gl.Disable(GL_FOG);
        check(e, what[m]);
    }
}

/* per pixel: quads whose eye z runs from 0.5 to 27 across the drawable;
 * the linear factor is 1 up to the start and 0 from the end on in each
 * pixel (a factor per vertex would be a straight line between 1 and 0),
 * EXP2 bends */
static void s_fog_depth(struct gls *e)
{
    struct mfog f;
    double c[4];
    GLubyte b[4];
    int mid = e->h / 2;
    ortho_depth(e, -2.0, 40.0);
    clear_to(e, 0, 0, 0, 255);
    colour_of(4, c, b);
    col(e, b);
    mfog_init(&f, GL_LINEAR, 6.0, 15.0, 1.0);
    fog_on(e, &f);
    ezquad(e, 1, 2, e->w - 1, mid - 1, -0.5, -27.0);
    m_ezquad(e, &f, 1, 2, e->w - 1, mid - 1, -0.5, -27.0, c, 0);
    mfog_init(&f, GL_EXP2, 6.0, 15.0, 0.11);
    fog_on(e, &f);
    ezquad(e, 1, mid + 1, e->w - 1, e->h - 2, -0.5, -27.0);
    m_ezquad(e, &f, 1, mid + 1, e->w - 1, e->h - 2, -0.5, -27.0, c, 0);
    e->gl.Disable(GL_FOG);
    check(e, "GL_LINEAR and GL_EXP2 along the depth, per pixel");
}

/* the eye plane crossed (glOrtho from -10 to 10: z from +4 to -4 across
 * the drawable): the fog distance is |z_eye| of each fragment, 0 in the
 * middle; |z| per vertex, interpolated, would be 4 everywhere */
static void s_fog_across(struct gls *e)
{
    struct mfog f;
    double c[4];
    GLubyte b[4];
    ortho_depth(e, -10.0, 10.0);
    clear_to(e, 0, 0, 0, 255);
    colour_of(2, c, b);
    col(e, b);
    mfog_init(&f, GL_EXP, 0.0, 1.0, 0.5);
    fog_on(e, &f);
    ezquad(e, 1, 2, e->w - 1, e->h - 2, 4.0, -4.0);
    m_ezquad(e, &f, 1, 2, e->w - 1, e->h - 2, 4.0, -4.0, c, 0);
    e->gl.Disable(GL_FOG);
    check(e, "GL_EXP across the eye plane: |z_eye| of each pixel");
}

/* a floor under a frustum (glFrustum(-1, 1, -0.75, 0.75, 1, 60)), 1.5
 * below the eye from 1.2 to 50 ahead: each row's eye distance is 2 / -y_ndc
 * (perspective-correct interpolation of z_eye) */
static void s_fog_floor(struct gls *e)
{
    static const GLenum modes[2] = { GL_LINEAR, GL_EXP };
    const struct gls_gl *g = &e->gl;
    struct mfog f;
    unsigned m;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    g->MatrixMode(GL_MODELVIEW);
    for (m = 0; m < 2; m++) {
        double c[4], bg[4] = { 0, 0, 0, 1 };
        GLubyte b[4];
        int x, y;
        double yfar = (1.0 - 2.0 / 50.0) * 0.5 * e->h;     /* the floor's far edge, y_ndc = -2 / 50 */
        mfog_init(&f, modes[m], 2.0, 30.0, 0.08);
        clear_to(e, 0, 0, 0, 255);
        colour_of(5, c, b);
        col(e, b);
        fog_on(e, &f);
        g->Begin(GL_QUADS);
        g->Vertex3f(-100.0f, -1.5f, -1.2f);
        g->Vertex3f(100.0f, -1.5f, -1.2f);
        g->Vertex3f(100.0f, -1.5f, -50.0f);
        g->Vertex3f(-100.0f, -1.5f, -50.0f);
        g->End();
        g->Disable(GL_FOG);
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                double yc = y + 0.5, yn = yc / e->h * 2.0 - 1.0, o[4];
                if (ms_n > 1) {         /* forced FSAA: the floor's samples, fogged as at the centre */
                    double ds[NV50_MS_MAX];
                    int q;
                    for (q = 0; q < ms_n; q++) ds[q] = yfar - (y + ms_off[q][1]);
                    if (yn < 0.0) m_fog(&f, -2.0 / yn, c, o);
                    else o[0] = o[1] = o[2] = o[3] = 0.0;
                    if (yn < 0.0) m_cover(e, x, y, ds, o, 2);
                    continue;
                }
                if (yc > yfar + EDGE) m_set(e, x, y, bg, 1);
                else if (yc > yfar - EDGE) m_dc(e, x, y);
                else {
                    m_fog(&f, -2.0 / yn, c, o);
                    m_set(e, x, y, o, 2);
                }
            }
        check(e, m ? "GL_EXP on a floor under a frustum" : "GL_LINEAR on a floor under a frustum");
    }
}

/* fog after two texture units (3.10: fog follows texturing; Wolfenstein's
 * lightmapped world): unit 0 GL_MODULATE, unit 1 GL_ADD (or GL_MODULATE
 * where GL_EXT_texture_env_add is not given), quads at three depths */
static void s_fog_units(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double z[3] = { 3.0, 8.0, 13.0 };
    gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
    struct mfog f;
    GLenum mode1 = GL_ADD;
    unsigned k;
    int cw = (e->w - 2) / 3;
    if (!mtex_entries(e)) return;
    ortho_depth(e, -2.0, 40.0);
    clear_to(e, 0, 0, 0, 255);
    set_frag(e);
    env_colours(e);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    tex2x2(e, &mtex, 870, MB_RGB, GL_RGB, 3);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2(e, &mtex1, 871, MB_RGB, GL_RGB, 7);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    if (g->GetError() != GL_NO_ERROR) {
        mode1 = GL_MODULATE;
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        note(e, "GL_ADD refused: unit 1 modulates");
    }
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    mfog_init(&f, GL_EXP, 0.0, 1.0, 0.12);
    fog_on(e, &f);
    for (k = 0; k < 3; k++) {
        int x0 = 1 + (int)k * cw, x1 = x0 + 2 * ((cw - 1) / 2), y0 = 2, y1 = y0 + 2 * ((e->h - 4) / 2), x, y;
        GLfloat zz = (GLfloat)-z[k];
        g->Begin(GL_QUADS);
        mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 0, 1); g->Vertex3f((GLfloat)x0, (GLfloat)y0, zz);
        mt2(GL_TEXTURE0_ARB, 1, 0); mt2(GL_TEXTURE1_ARB, 1, 1); g->Vertex3f((GLfloat)x1, (GLfloat)y0, zz);
        mt2(GL_TEXTURE0_ARB, 1, 1); mt2(GL_TEXTURE1_ARB, 1, 0); g->Vertex3f((GLfloat)x1, (GLfloat)y1, zz);
        mt2(GL_TEXTURE0_ARB, 0, 1); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex3f((GLfloat)x0, (GLfloat)y1, zz);
        g->End();
        for (y = y0; y < y1; y++)
            for (x = x0; x < x1; x++) {
                double fx = (x + 0.5 - x0) / (x1 - x0), fy = (y + 0.5 - y0) / (y1 - y0), t0[4], t1[4], c0[4], c1[4], o[4];
                mt_sample(e, &mtex, fx, fy, -1, t0);
                m_env(GL_MODULATE, MB_RGB, frag_c, t0, env_c, c0);
                mt_sample(e, &mtex1, fx, 1 - fy, -1, t1);
                if (mode1 == GL_ADD) m_add(MB_RGB, c0, t1, c1);
                else m_env(GL_MODULATE, MB_RGB, c0, t1, env1_c, c1);
                m_fog(&f, z[k], c1, o);
                m_set(e, x, y, o, 2);
            }
    }
    g->Disable(GL_FOG);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_EXP after GL_MODULATE on unit 0 and GL_ADD on unit 1, three depths");
    {
        GLuint t[2] = { 870, 871 };
        g->DeleteTextures(2, t);
    }
}

/* the fragment's alpha passes the fog unchanged (fog colour alpha unused);
 * GL_FOG off draws unfogged; the fog colour is clamped */
static void s_fog_alpha(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat over[4] = { 1.5f, -0.5f, 0.5f, 1.0f };
    struct mfog f;
    double c[4], o[4];
    int mid = e->w / 2;
    ortho_depth(e, -2.0, 40.0);
    clear_to(e, 0, 0, 0, 0);
    c[0] = 64 / 255.0; c[1] = 255 / 255.0; c[2] = 128 / 255.0; c[3] = 96 / 255.0;
    g->Color4ub(64, 255, 128, 96);
    mfog_init(&f, GL_LINEAR, 0.0, 10.0, 1.0);
    fog_on(e, &f);
    g->Fogfv(GL_FOG_COLOR, over);
    f.col[0] = 1.0; f.col[1] = 0.0; f.col[2] = 0.5; f.col[3] = 1.0;
    ezquad(e, 1, 2, mid - 1, e->h - 2, -4.0, -4.0);
    m_fog(&f, 4.0, c, o);
    m_rect_how(e, 1, 2, mid - 1, e->h - 2, o, 2);
    g->Disable(GL_FOG);
    ezquad(e, mid + 1, 2, e->w - 1, e->h - 2, -4.0, -4.0);
    m_rect_how(e, mid + 1, 2, e->w - 1, e->h - 2, c, 2);
    check(e, "alpha through the fog, a clamped fog colour, GL_FOG off");
}

/* glFog's state and errors, glGet of it, GL_FOG_HINT accepted */
static void s_fog_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum hints[3] = { GL_NICEST, GL_FASTEST, GL_DONT_CARE };
    GLint iv[4];
    GLfloat fv[4];
    unsigned k;
    int ok;
    g->Fogi(GL_FOG_MODE, GL_LINEAR);
    g->Fogf(GL_FOG_DENSITY, 0.5f);
    g->Fogf(GL_FOG_START, -3.0f);
    g->Fogf(GL_FOG_END, 12.5f);
    fv[0] = 0.25f; fv[1] = 0.5f; fv[2] = 0.75f; fv[3] = 1.0f;
    g->Fogfv(GL_FOG_COLOR, fv);
    g->Enable(GL_FOG);
    expect_error(e, GL_NO_ERROR, "glFog");
    g->GetIntegerv(GL_FOG_MODE, iv);
    ok = iv[0] == GL_LINEAR;
    g->GetFloatv(GL_FOG_DENSITY, fv); ok = ok && fv[0] == 0.5f;
    g->GetFloatv(GL_FOG_START, fv); ok = ok && fv[0] == -3.0f;
    g->GetFloatv(GL_FOG_END, fv); ok = ok && fv[0] == 12.5f;
    g->GetFloatv(GL_FOG_COLOR, fv); ok = ok && fv[0] == 0.25f && fv[1] == 0.5f && fv[2] == 0.75f && fv[3] == 1.0f;
    ok = ok && g->IsEnabled(GL_FOG);
    say(e, ok, "glGet", "the fog state read back");
    g->Fogi(GL_FOG_MODE, GL_REPLACE);
    expect_error(e, GL_INVALID_ENUM, "a bad mode");
    g->Fogf(GL_FOG_DENSITY, -1.0f);
    expect_error(e, GL_INVALID_VALUE, "a negative density");
    g->GetIntegerv(GL_FOG_MODE, iv);
    g->GetFloatv(GL_FOG_DENSITY, fv);
    say(e, iv[0] == GL_LINEAR && fv[0] == 0.5f, "errors", "leave the state alone");
    ok = 1;
    for (k = 0; k < 3; k++) {
        g->Hint(GL_FOG_HINT, hints[k]);
        g->GetIntegerv(GL_FOG_HINT, iv);
        ok = ok && iv[0] == (GLint)hints[k];
    }
    say(e, ok, "GL_FOG_HINT", "every mode kept");
    expect_error(e, GL_NO_ERROR, "glHint");
    g->Disable(GL_FOG);
}

/* ------------------------------------------------------------ fogdist (G10, GL_NV_fog_distance) */

/* is GL_FOG_DISTANCE_MODE_NV taken (reported, or pending under GL_OPT_EXT_TEST)? */
static int fogdist_given(struct gls *e)
{
    GLenum err;
    e->gl.Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    err = e->gl.GetError();
    if (err == GL_NO_ERROR) return 1;
    say(e, 0, "GL_FOG_DISTANCE_MODE_NV", "refused (%x): GL_NV_fog_distance neither reported nor pending (GL_OPT_EXT_TEST)",
        err);
    return 0;
}

static void s_fogdist_state(struct gls *e)
{
    static const GLenum modes[3] = { GL_EYE_RADIAL_NV, GL_EYE_PLANE, GL_EYE_PLANE_ABSOLUTE_NV };
    GLint v = 0;
    unsigned k;
    int ok = 1;
    if (!fogdist_given(e)) return;
    for (k = 0; k < 3; k++) {
        e->gl.Fogi(GL_FOG_DISTANCE_MODE_NV, (GLint)modes[k]);
        e->gl.GetIntegerv(GL_FOG_DISTANCE_MODE_NV, &v);
        if (v != (GLint)modes[k]) ok = 0;
    }
    say(e, ok, "", "the three modes kept and read back");
    e->gl.Fogi(GL_FOG_DISTANCE_MODE_NV, GL_LINEAR);
    expect_error(e, GL_INVALID_ENUM, "a bad mode");
    e->gl.GetIntegerv(GL_FOG_DISTANCE_MODE_NV, &v);
    say(e, v == GL_EYE_PLANE_ABSOLUTE_NV, "", "a bad mode leaves it alone (%x)", v);
}

/* a plane at eye z -10 under glFrustum(-1, 1, -0.75, 0.75, 1, 60), in
 * quads of 4 x 4 pixels: EYE_RADIAL_NV fogs by |eye xyz| (more towards
 * the edges; the extension lets it be computed per vertex, which the
 * small quads keep within the tolerance), EYE_PLANE_ABSOLUTE_NV by
 * |z| = 10 everywhere */
static void s_fogdist_radial(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct mfog f;
    unsigned pass;
    if (!fogdist_given(e)) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    g->MatrixMode(GL_MODELVIEW);
    for (pass = 0; pass < 2; pass++) {
        double c[4];
        GLubyte b[4];
        int x, y;
        mfog_init(&f, GL_LINEAR, 5.0, 20.0, 1.0);
        clear_to(e, 0, 0, 0, 255);
        colour_of(3, c, b);
        col(e, b);
        fog_on(e, &f);
        g->Fogi(GL_FOG_DISTANCE_MODE_NV, pass ? GL_EYE_PLANE_ABSOLUTE_NV : GL_EYE_RADIAL_NV);
        g->Begin(GL_QUADS);
        for (y = 0; y < e->h; y += 4)
            for (x = 0; x < e->w; x += 4) {
                int x1 = x + 4 > e->w ? e->w : x + 4, y1 = y + 4 > e->h ? e->h : y + 4;
                double ex0 = ((double)x / e->w * 2 - 1) * 10, ex1 = ((double)x1 / e->w * 2 - 1) * 10;
                double ey0 = ((double)y / e->h * 2 - 1) * 7.5, ey1 = ((double)y1 / e->h * 2 - 1) * 7.5;
                g->Vertex3f((GLfloat)ex0, (GLfloat)ey0, -10.0f);
                g->Vertex3f((GLfloat)ex1, (GLfloat)ey0, -10.0f);
                g->Vertex3f((GLfloat)ex1, (GLfloat)ey1, -10.0f);
                g->Vertex3f((GLfloat)ex0, (GLfloat)ey1, -10.0f);
            }
        g->End();
        g->Disable(GL_FOG);
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                double ex = ((x + 0.5) / e->w * 2 - 1) * 10, ey = ((y + 0.5) / e->h * 2 - 1) * 7.5, o[4];
                m_fog(&f, pass ? 10.0 : m_sqrt(ex * ex + ey * ey + 100.0), c, o);
                m_set(e, x, y, o, 2);
            }
        check(e, pass ? "EYE_PLANE_ABSOLUTE_NV on a plane at z -10" : "EYE_RADIAL_NV on a plane at z -10");
    }
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
}

/* GL_EYE_PLANE: the signed eye z (the extension's z_e). In front of the
 * eye it is negative: under the frustum GL_LINEAR from 5 is 1, no fog;
 * across the eye plane (glOrtho from -10 to 10) GL_EXP fogs only where z
 * is positive */
static void s_fogdist_plane(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct mfog f;
    double c[4];
    GLubyte b[4];
    if (!fogdist_given(e)) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    g->MatrixMode(GL_MODELVIEW);
    clear_to(e, 0, 0, 0, 255);
    colour_of(1, c, b);
    col(e, b);
    mfog_init(&f, GL_LINEAR, 5.0, 20.0, 1.0);
    fog_on(e, &f);
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE);
    g->Begin(GL_QUADS);
    g->Vertex3f(-20.0f, -20.0f, -10.0f);
    g->Vertex3f(20.0f, -20.0f, -10.0f);
    g->Vertex3f(20.0f, 20.0f, -10.0f);
    g->Vertex3f(-20.0f, 20.0f, -10.0f);
    g->End();
    m_rect_how(e, -1, -1, e->w + 1, e->h + 1, c, 2);
    check(e, "GL_EYE_PLANE in front of the eye: GL_LINEAR from 5 is no fog");
    ortho_depth(e, -10.0, 10.0);
    clear_to(e, 0, 0, 0, 255);
    colour_of(6, c, b);
    col(e, b);
    mfog_init(&f, GL_EXP, 0.0, 1.0, 0.5);
    fog_on(e, &f);
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE);
    ezquad(e, 1, 2, e->w - 1, e->h - 2, 4.0, -4.0);
    m_ezquad(e, &f, 1, 2, e->w - 1, e->h - 2, 4.0, -4.0, c, 1);
    g->Disable(GL_FOG);
    g->Fogi(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    check(e, "GL_EYE_PLANE across the eye plane: GL_EXP fogs only behind it");
}

/* ------------------------------------------------------------ aniso (G10, GL_EXT_texture_filter_anisotropic) */

/* a 64 x 64 texture whose seven levels are each one colour: the colour
 * seen says which level was sampled */
static const unsigned char lvl_c[7][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 },
                                           { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 } };

static void aniso_tex(struct gls *e, GLuint name, GLenum minf)
{
    static unsigned char img[64 * 64 * 4];
    int l, i;
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    for (l = 0; l < 7; l++) {
        int n = 64 >> l;
        for (i = 0; i < n * n; i++) {
            img[i * 4] = lvl_c[l][0];
            img[i * 4 + 1] = lvl_c[l][1];
            img[i * 4 + 2] = lvl_c[l][2];
            img[i * 4 + 3] = 255;
        }
        e->gl.TexImage2D(GL_TEXTURE_2D, l, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)minf);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

/* the largest anisotropy, or 0 (said) when the extension is not given */
static double aniso_max(struct gls *e)
{
    GLfloat m = 0;
    GLenum err;
    e->gl.GetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &m);
    err = e->gl.GetError();
    if (err == GL_NO_ERROR) return m;
    say(e, 0, "GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT", "refused (%x): GL_EXT_texture_filter_anisotropic neither reported nor "
        "pending (GL_OPT_EXT_TEST)", err);
    return 0;
}

static double m_log2(double v)
{
    double r = 0;
    while (v >= 2) { v *= 0.5; r += 1; }
    while (v < 1) { v *= 2; r -= 1; }
    /* the fraction: log2(v) for v in [1, 2) by squaring */
    {
        double f = 0.5;
        int i;
        for (i = 0; i < 30; i++) {
            v *= v;
            if (v >= 2) { v *= 0.5; r += f; }
            f *= 0.5;
        }
    }
    return r;
}

/* A band of `rows` rows over the whole width at y0 with rx texels a pixel
 * along x and ry along y (an affine mapping: the footprint's ratio is rx
 * / ry everywhere), sampled with anisotropy `a` (the effective one, the
 * driver's forced level included). Model: the extension's level of
 * detail, log2 of the major axis over min(ratio, a) (never below the
 * minor axis), and with a MIPMAP_NEAREST filter the nearest level's
 * colour (3.8.7, c = 0 with a linear magnification and a LINEAR_MIPMAP
 * minification; NEAREST_MIPMAP: c = 0.5) */
static void aniso_band(struct gls *e, int y0, int rows, double rx, double ry, double a, double c)
{
    double maj = rx > ry ? rx : ry, mn = rx > ry ? ry : rx, n = maj / mn, lambda, col[4];
    int d, x, y;
    if (n > a) n = a;
    if (n < 1) n = 1;
    lambda = m_log2(maj / n);
    if (lambda < m_log2(mn)) lambda = m_log2(mn);
    d = lambda <= c ? 0 : lambda <= 0.5 ? 0 : (int)ffloor(lambda + 0.5);
    if (d > 6) d = 6;
    tquad(e, 0, y0, e->w, y0 + rows, 0, 0, rx * e->w / 64.0, ry * rows / 64.0);
    col[0] = lvl_c[d][0] / 255.0; col[1] = lvl_c[d][1] / 255.0; col[2] = lvl_c[d][2] / 255.0; col[3] = 1;
    for (y = y0; y < y0 + rows; y++)
        for (x = 0; x < e->w; x++) m_set(e, x, y, col, 2);
}

static void aniso_set(struct gls *e, double a)
{
    GLfloat v = (GLfloat)a;
    e->gl.TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
}

/* GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT (caps.c's limit names this scene):
 * at least 2 (the extension's minimum) */
static void s_aniso_max(struct gls *e)
{
    double m = aniso_max(e);
    if (m == 0) return;
    say(e, m >= 2.0, "", "GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT %d", (int)m);
}

/* the parameter per texture: 1 at first, kept, below 1 refused */
static void s_aniso_state(struct gls *e)
{
    GLfloat v = 0;
    GLuint t[2] = { 880, 881 };
    double m = aniso_max(e);
    if (m == 0) return;
    e->gl.BindTexture(GL_TEXTURE_2D, t[0]);
    e->gl.GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
    say(e, v == 1.0f, "", "1 at first (%d / 100)", (int)(v * 100));
    aniso_set(e, 2.0);
    e->gl.BindTexture(GL_TEXTURE_2D, t[1]);
    aniso_set(e, m);
    e->gl.BindTexture(GL_TEXTURE_2D, t[0]);
    e->gl.GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
    say(e, v == 2.0f, "", "a texture's own (%d / 100)", (int)(v * 100));
    e->gl.TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 0.5f);
    expect_error(e, GL_INVALID_VALUE, "below 1");
    e->gl.GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
    say(e, v == 2.0f, "", "below 1 leaves it alone (%d / 100)", (int)(v * 100));
    e->gl.BindTexture(GL_TEXTURE_2D, t[1]);
    e->gl.GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
    say(e, v == (GLfloat)m, "", "the largest kept (%d / 100)", (int)(v * 100));
    e->gl.DeleteTextures(2, t);
    expect_error(e, GL_NO_ERROR, "the state");
}

/* which level a footprint samples: bands of 16 : 1 texels a pixel at
 * anisotropy 1, 2, 4 and the largest, 4 : 1 at the largest, and 4 : 4
 * (no anisotropy to take) at the largest; GL_LINEAR_MIPMAP_NEAREST. The
 * driver's forced level (gls.aniso_force) raises each band's own. */
static void s_aniso_levels(struct gls *e)
{
    static const struct { double rx, ry, a; } b[6] = { { 16, 1, 1 }, { 16, 1, 2 }, { 16, 1, 4 }, { 16, 1, 99 },
                                                       { 4, 1, 99 }, { 4, 4, 99 } };
    double m = aniso_max(e), f = e->aniso_force;
    int k, rows = (e->h - 7) / 6;
    if (m == 0) return;
    if (rows > 6) rows = 6;
    clear_to(e, 0, 0, 0, 255);
    aniso_tex(e, 882, GL_LINEAR_MIPMAP_NEAREST);
    e->gl.Enable(GL_TEXTURE_2D);
    for (k = 0; k < 6; k++) {
        double a = b[k].a > m ? m : b[k].a, eff = a < f ? f : a;
        aniso_set(e, a);
        aniso_band(e, 1 + k * (rows + 1), rows, b[k].rx, b[k].ry, eff, 0.0);
    }
    e->gl.Disable(GL_TEXTURE_2D);
    if (f >= 2) note(e, "the driver forces anisotropy %d", (int)f);
    check(e, "the level sampled: 16:1 at 1, 2, 4, the largest; 4:1 and 4:4 at the largest");
    {
        GLuint t = 882;
        e->gl.DeleteTextures(1, &t);
    }
}

/* the driver's forced anisotropy (the tab's aniso; gl-gpu's forced run,
 * gltest's aniso:forced): a linear minification at the application's 1
 * gets it, one at 16 keeps 16, a point minification is left alone (gl/'s
 * rule, the HAL's: the extension lets an implementation choose) */
static void s_aniso_forced(struct gls *e)
{
    double m = aniso_max(e), f = e->aniso_force;
    int rows = (e->h - 4) / 3;
    if (m == 0) return;
    if (f < 2) {
        note(e, "the driver forces no anisotropy here: nothing to judge (gl-gpu's forced run, gltest aniso:forced)");
        return;
    }
    if (rows > 10) rows = 10;
    clear_to(e, 0, 0, 0, 255);
    e->gl.Enable(GL_TEXTURE_2D);
    aniso_tex(e, 883, GL_LINEAR_MIPMAP_NEAREST);
    aniso_set(e, 1.0);
    aniso_band(e, 1, rows, 16, 1, f, 0.0);
    aniso_tex(e, 884, GL_LINEAR_MIPMAP_NEAREST);
    aniso_set(e, m);
    aniso_band(e, 2 + rows, rows, 16, 1, m < f ? f : m, 0.0);
    aniso_tex(e, 885, GL_NEAREST_MIPMAP_NEAREST);
    aniso_set(e, 1.0);
    aniso_band(e, 3 + 2 * rows, rows, 16, 1, 1.0, 0.5);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "forced: linear minification at 1 and at the largest, point minification");
    {
        GLuint t[3] = { 883, 884, 885 };
        e->gl.DeleteTextures(3, t);
    }
}

/* ------------------------------------------------------------ combine (G18) */

/* A unit's environment as GL_EXT/ARB_texture_env_combine (and
 * GL_NV_texture_env_combine4) keep it. mode 0: GL_MODULATE as GL 1.1 has
 * it. [0] colour, [1] alpha. */
struct cmb {
    GLenum mode;
    GLenum func[2], src[2][4], op[2][4];
    int scale[2];
};

/* the extension's initial state (combine4: the fourth argument is one) */
static void cmb_init(struct cmb *c, GLenum mode)
{
    int al;
    c->mode = mode;
    for (al = 0; al < 2; al++) {
        c->func[al] = GL_MODULATE;
        c->src[al][0] = GL_TEXTURE; c->src[al][1] = GL_PREVIOUS; c->src[al][2] = GL_CONSTANT; c->src[al][3] = GL_ZERO;
        c->op[al][0] = c->op[al][1] = al ? GL_SRC_ALPHA : GL_SRC_COLOR;
        c->op[al][2] = GL_SRC_ALPHA;
        c->op[al][3] = al ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE_MINUS_SRC_COLOR;
        c->scale[al] = 1;
    }
}

/* on the active unit */
static void cmb_set(struct gls *e, const struct cmb *c)
{
    const struct gls_gl *g = &e->gl;
    int al, n;
    if (!c->mode) {
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        return;
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)c->mode);
    for (al = 0; al < 2; al++) {
        g->TexEnvi(GL_TEXTURE_ENV, al ? GL_COMBINE_ALPHA : GL_COMBINE_RGB, (GLint)c->func[al]);
        g->TexEnvf(GL_TEXTURE_ENV, al ? GL_ALPHA_SCALE : GL_RGB_SCALE, (GLfloat)c->scale[al]);
        for (n = 0; n < (c->mode == GL_COMBINE4_NV ? 4 : 3); n++) {
            g->TexEnvi(GL_TEXTURE_ENV, (GLenum)((al ? GL_SOURCE0_ALPHA : GL_SOURCE0_RGB) + n), (GLint)c->src[al][n]);
            g->TexEnvi(GL_TEXTURE_ENV, (GLenum)((al ? GL_OPERAND0_ALPHA : GL_OPERAND0_RGB) + n), (GLint)c->op[al][n]);
        }
    }
}

/* the active unit's combine state as it is at first, the mode GL_MODULATE
 * (reset: every call an error where the extensions are not there) */
static void cmb_reset(struct gls *e)
{
    struct cmb c;
    cmb_init(&c, GL_COMBINE4_NV);
    cmb_set(e, &c);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

/* the texture source colour of a sample of base `base` (the extension's
 * table: (0, 0, 0, At), (Lt, Lt, Lt, 1), (Lt, Lt, Lt, At), (It, It, It,
 * It), (Rt, Gt, Bt, 1), (Rt, Gt, Bt, At)) from the model's components */
static void cmb_source(int base, const double *t, double *o)
{
    if (base == MB_A) { o[0] = o[1] = o[2] = 0; o[3] = t[3]; }
    else if (base == MB_L) { o[0] = o[1] = o[2] = t[0]; o[3] = 1; }
    else if (base == MB_LA) { o[0] = o[1] = o[2] = t[0]; o[3] = t[3]; }
    else if (base == MB_I) { o[0] = o[1] = o[2] = o[3] = t[0]; }
    else { o[0] = t[0]; o[1] = t[1]; o[2] = t[2]; o[3] = base == MB_RGB ? 1 : t[3]; }
}

/* The model, from the extensions' text: Arg n is source n through operand
 * n (a colour argument from the source's colour or its alpha, or one
 * minus them; an alpha argument from its alpha), the function's result
 * times the scale, clamped to [0, 1]. tex: both units' texture source
 * colours; unit: this one; cc: its constant colour; prim: the fragment's
 * primary colour; prev: the unit before's result. */
static void m_cmb(const struct cmb *c, const double (*tex)[4], int unit, const double *cc, const double *prim,
                  const double *prev, double *o)
{
    static const double zero[4] = { 0, 0, 0, 0 };
    int k, n;
    if (!c->mode) {
        for (k = 0; k < 4; k++) o[k] = prev[k] * tex[unit][k];
        return;
    }
    for (k = 0; k < 4; k++) {
        int al = k == 3;
        double a[4], v;
        for (n = 0; n < 4; n++) {
            GLenum s = c->src[al][n], op = c->op[al][n];
            const double *col = s == GL_TEXTURE ? tex[unit] : s == GL_CONSTANT ? cc : s == GL_PRIMARY_COLOR ? prim
                              : s == GL_PREVIOUS ? prev : s == GL_ZERO ? zero : tex[s - GL_TEXTURE0_ARB];
            v = op == GL_SRC_COLOR || op == GL_ONE_MINUS_SRC_COLOR ? col[k] : col[3];
            a[n] = op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA ? 1 - v : v;
        }
        switch (c->func[al]) {
        case GL_REPLACE: v = a[0]; break;
        case GL_MODULATE: v = a[0] * a[1]; break;
        case GL_ADD: v = c->mode == GL_COMBINE4_NV ? a[0] * a[1] + a[2] * a[3] : a[0] + a[1]; break;
        case GL_ADD_SIGNED: v = (c->mode == GL_COMBINE4_NV ? a[0] * a[1] + a[2] * a[3] : a[0] + a[1]) - 0.5; break;
        case GL_SUBTRACT: v = a[0] - a[1]; break;
        default: v = a[0] * a[2] + a[1] * (1 - a[2]); break;    /* GL_INTERPOLATE */
        }
        v *= c->scale[al];
        o[k] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

/* is the mode taken (GL_COMBINE, GL_COMBINE4_NV); FAIL when it is not */
static int cmb_given(struct gls *e, GLenum mode, const char *name)
{
    GLenum err;
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)mode);
    err = e->gl.GetError();
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    if (err == GL_NO_ERROR) return 1;
    say(e, 0, name, "refused (%x): the extension is neither reported nor pending (GL_OPT_EXT_TEST)", err);
    return 0;
}

/* GL_SUBTRACT is GL_ARB_texture_env_combine's: taken only with it */
static int cmb_subtract(struct gls *e)
{
    GLenum err;
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    err = e->gl.GetError();
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    return err == GL_NO_ERROR;
}

/* a 2 x 2 texture as tex2x2's with every byte divided by `div`: dark
 * enough that a scale of 2 or 4 shows before the clamp does */
static void tex2x2d(struct gls *e, struct mt *t, GLuint name, int base, GLint internal, int seed, int div)
{
    int j, k;
    mt_init(t, 2, 2, base);
    t->minf = t->magf = GL_NEAREST;
    for (j = 0; j < 4; j++)
        for (k = 0; k < 4; k++) t->tx[0][j * 4 + k] = (unsigned char)(tbyte(j * 2 + seed, k) / div);
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    tex_params(e, t);
    tex_upload(e, t, 0, internal, GL_RGBA);
    for (j = 0; j < 4; j++) keep(base, &t->tx[0][j * 4]);
}

static const double cmb_prim[4] = { 48 / 255.0, 80 / 255.0, 112 / 255.0, 96 / 255.0 };
static const double cmb_cc0[4] = { 64 / 255.0, 16 / 255.0, 96 / 255.0, 160 / 255.0 };
static const double cmb_cc1[4] = { 8 / 255.0, 120 / 255.0, 40 / 255.0, 72 / 255.0 };

static void cmb_colours(struct gls *e)
{
    GLfloat c0[4], c1[4];
    int k;
    for (k = 0; k < 4; k++) { c0[k] = (GLfloat)cmb_cc0[k]; c1[k] = (GLfloat)cmb_cc1[k]; }
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c1);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    e->gl.TexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c0);
    e->gl.Color4f((GLfloat)cmb_prim[0], (GLfloat)cmb_prim[1], (GLfloat)cmb_prim[2], (GLfloat)cmb_prim[3]);
}

/* One cell of n x n pixels at (x, y): unit 0 samples mtex across it under
 * u0, unit 1 (u1 not NULL; both units enabled by the caller) mtex1
 * mirrored in s under u1; the primary colour is cmb_prim, the units'
 * constants cmb_cc0 and cmb_cc1. Drawn and modelled; bg not NULL: blended
 * by its alpha over that stored colour; fog not NULL: at eye distance z. */
static void cmb_cell(struct gls *e, int x, int y, int n, const struct cmb *u0, const struct cmb *u1, const int *bg,
                     const struct mfog *fog, double z)
{
    const struct gls_gl *g = &e->gl;
    int xx, yy, k;
    cmb_set(e, u0);
    if (u1) {
        gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
        GLfloat zz = (GLfloat)-z;
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        cmb_set(e, u1);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        g->Begin(GL_QUADS);
        mt2(GL_TEXTURE0_ARB, 0, 0); mt2(GL_TEXTURE1_ARB, 1, 0); g->Vertex3f((GLfloat)x, (GLfloat)y, zz);
        mt2(GL_TEXTURE0_ARB, 1, 0); mt2(GL_TEXTURE1_ARB, 0, 0); g->Vertex3f((GLfloat)(x + n), (GLfloat)y, zz);
        mt2(GL_TEXTURE0_ARB, 1, 1); mt2(GL_TEXTURE1_ARB, 0, 1); g->Vertex3f((GLfloat)(x + n), (GLfloat)(y + n), zz);
        mt2(GL_TEXTURE0_ARB, 0, 1); mt2(GL_TEXTURE1_ARB, 1, 1); g->Vertex3f((GLfloat)x, (GLfloat)(y + n), zz);
        g->End();
    } else {
        tquad(e, x, y, x + n, y + n, 0, 0, 1, 1);
    }
    for (yy = y; yy < y + n; yy++)
        for (xx = x; xx < x + n; xx++) {
            double fx = (xx + 0.5 - x) / n, fy = (yy + 0.5 - y) / n, t[4], tex[2][4], c0[4], c1[4], o[4];
            mt_sample(e, &mtex, fx, fy, -1, t);
            cmb_source(mtex.base, t, tex[0]);
            if (u1) {
                mt_sample(e, &mtex1, 1 - fx, fy, -1, t);
                cmb_source(mtex1.base, t, tex[1]);
            } else {
                for (k = 0; k < 4; k++) tex[1][k] = 0;
            }
            if (!u0->mode && mtex.base == MB_A) {       /* GL 1.1's MODULATE on an alpha texture keeps the colour */
                for (k = 0; k < 3; k++) c0[k] = cmb_prim[k];
                c0[3] = cmb_prim[3] * tex[0][3];
            } else {
                m_cmb(u0, (const double (*)[4])tex, 0, cmb_cc0, cmb_prim, cmb_prim, c0);
            }
            if (u1) m_cmb(u1, (const double (*)[4])tex, 1, cmb_cc1, cmb_prim, c0, c1);
            else for (k = 0; k < 4; k++) c1[k] = c0[k];
            if (fog) {
                m_fog(fog, z, c1, o);
                for (k = 0; k < 4; k++) c1[k] = o[k];
            }
            if (bg) m_over(e, c1, bg, o);
            else for (k = 0; k < 4; k++) o[k] = c1[k];
            m_set(e, xx, yy, o, 2);
        }
}

/* where cell k of a 5-pixel grid lies; 0 when it does not fit */
static int cmb_at(const struct gls *e, unsigned k, int *x, int *y)
{
    unsigned per = (unsigned)((e->w - 1) / 5);
    *x = 1 + (int)(k % per) * 5;
    *y = 1 + (int)(k / per) * 5;
    return *y + 4 <= e->h;
}

static void cmb_blend(struct gls *e, int pass)
{
    clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
    if (pass) {
        e->gl.Enable(GL_BLEND);
        e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}

static void cmb_off(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->Disable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Disable(GL_BLEND);
}

/* every function at every pair of colour and alpha scales on one unit:
 * Arg0 the texture, Arg1 the fragment's colour, Arg2 the constant's
 * alpha; drawn plain and blended by its alpha */
static void s_combine_functions(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum funcs[6] = { GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT };
    unsigned nf = 6, f, s, a, k;
    int pass;
    if (!cmb_given(e, GL_COMBINE, "GL_COMBINE")) return;
    if (!cmb_subtract(e)) {
        nf = 5;
        note(e, "GL_SUBTRACT refused: GL_ARB_texture_env_combine is not there, the EXT one's five functions");
    }
    for (pass = 0; pass < 2; pass++) {
        cmb_blend(e, pass);
        cmb_colours(e);
        tex2x2d(e, &mtex, 900, MB_RGBA, GL_RGBA, 2, 3);
        g->Enable(GL_TEXTURE_2D);
        k = 0;
        for (f = 0; f < nf; f++)
            for (s = 0; s < 3; s++)
                for (a = 0; a < 3; a++) {
                    struct cmb c;
                    int x, y;
                    if (!cmb_at(e, k++, &x, &y)) continue;
                    cmb_init(&c, GL_COMBINE);
                    c.func[0] = funcs[f];
                    c.func[1] = funcs[(f + 2) % nf];
                    c.scale[0] = 1 << s;
                    c.scale[1] = 1 << a;
                    cmb_cell(e, x, y, 4, &c, NULL, pass ? bg_c : NULL, NULL, 0);
                }
        cmb_off(e);
        check(e, pass ? "the functions at scales 1, 2, 4, blended by their alpha" : "the functions at scales 1, 2, 4");
    }
    {
        GLuint t = 900;
        g->DeleteTextures(1, &t);
    }
}

/* the four sources through the four colour operands and the two alpha
 * operands, on unit 1 over a modulating unit 0 (so that GL_PREVIOUS is
 * not GL_PRIMARY_COLOR): as GL_REPLACE's Arg0, as GL_INTERPOLATE's Arg2
 * and as GL_ADD_SIGNED's Arg1 */
static void s_combine_sources(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum srcs[4] = { GL_TEXTURE, GL_CONSTANT, GL_PRIMARY_COLOR, GL_PREVIOUS };
    static const GLenum ops[4] = { GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA };
    unsigned s, o, v, k;
    int pass;
    if (!cmb_given(e, GL_COMBINE, "GL_COMBINE") || !mtex_entries(e)) return;
    for (pass = 0; pass < 2; pass++) {
        struct cmb u0;
        cmb_blend(e, pass);
        cmb_colours(e);
        tex2x2d(e, &mtex, 901, MB_RGBA, GL_RGBA, 4, 1);
        g->Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        tex2x2d(e, &mtex1, 902, MB_RGBA, GL_RGBA, 7, 2);
        g->Enable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        cmb_init(&u0, 0);
        k = 0;
        for (v = 0; v < 3; v++)
            for (s = 0; s < 4; s++)
                for (o = 0; o < 4; o++) {
                    struct cmb c;
                    int x, y;
                    if (!cmb_at(e, k++, &x, &y)) continue;
                    cmb_init(&c, GL_COMBINE);
                    if (v == 0) {
                        c.func[0] = c.func[1] = GL_REPLACE;
                        c.src[0][0] = srcs[s]; c.op[0][0] = ops[o];
                        c.src[1][0] = srcs[(s + 1) % 4]; c.op[1][0] = ops[2 + (o & 1)];
                    } else if (v == 1) {
                        c.func[0] = c.func[1] = GL_INTERPOLATE;
                        c.src[0][1] = GL_PRIMARY_COLOR;
                        c.src[0][2] = srcs[s]; c.op[0][2] = ops[o];
                        c.src[1][1] = GL_CONSTANT;
                        c.src[1][2] = srcs[(s + 2) % 4]; c.op[1][2] = ops[2 + (o & 1)];
                    } else {
                        c.func[0] = c.func[1] = GL_ADD_SIGNED;
                        c.src[0][0] = GL_CONSTANT;
                        c.src[0][1] = srcs[s]; c.op[0][1] = ops[o];
                        c.src[1][0] = GL_PRIMARY_COLOR;
                        c.src[1][1] = srcs[(s + 3) % 4]; c.op[1][1] = ops[2 + ((o >> 1) & 1)];
                    }
                    cmb_cell(e, x, y, 4, &u0, &c, pass ? bg_c : NULL, NULL, 0);
                }
        cmb_off(e);
        check(e, pass ? "4 sources x 4 operands in three positions, blended by their alpha"
                      : "4 sources x 4 operands in three positions");
    }
    {
        GLuint t[2] = { 901, 902 };
        g->DeleteTextures(2, t);
    }
}

/* two units as the games set them, over the six base formats on each:
 * Unreal Tournament's and Serious Sam's modulate at twice on unit 1 over
 * GL_MODULATE on unit 0; Unreal Tournament's interpolation by the previous
 * alpha; a modulate at four under an add-signed at twice; an interpolation
 * by the fragment's colour under a subtraction at twice (an add without
 * GL_ARB_texture_env_combine) */
static void s_combine_units(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; int base; } b[6] = {
        { GL_ALPHA, MB_A }, { GL_LUMINANCE, MB_L }, { GL_LUMINANCE_ALPHA, MB_LA }, { GL_INTENSITY, MB_I },
        { GL_RGB, MB_RGB }, { GL_RGBA, MB_RGBA } };
    unsigned v, i, k;
    int pass, sub;
    if (!cmb_given(e, GL_COMBINE, "GL_COMBINE") || !mtex_entries(e)) return;
    sub = cmb_subtract(e);
    for (pass = 0; pass < 2; pass++) {
        cmb_blend(e, pass);
        cmb_colours(e);
        k = 0;
        for (v = 0; v < 4; v++)
            for (i = 0; i < 6; i++) {
                struct cmb u0, u1;
                unsigned b0 = (i + v) % 6, b1 = (i * 5 + v * 2) % 6;
                int x, y;
                if (!cmb_at(e, k++, &x, &y)) continue;
                e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                tex2x2d(e, &mtex, 910 + b0, b[b0].base, b[b0].internal, (int)b0, 2);
                g->Enable(GL_TEXTURE_2D);
                e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
                tex2x2d(e, &mtex1, 920 + b1, b[b1].base, b[b1].internal, (int)b1 + 3, 2);
                g->Enable(GL_TEXTURE_2D);
                e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                cmb_init(&u0, GL_COMBINE);
                cmb_init(&u1, GL_COMBINE);
                switch (v) {
                case 0:
                    u0.mode = 0;
                    u1.scale[0] = 2;
                    break;
                case 1:
                    u0.func[0] = u0.func[1] = GL_REPLACE;
                    u1.func[0] = GL_INTERPOLATE; u1.func[1] = GL_REPLACE;
                    u1.src[0][1] = GL_PRIMARY_COLOR;
                    u1.src[0][2] = GL_PREVIOUS;
                    break;
                case 2:
                    u0.src[0][1] = u0.src[1][1] = GL_PRIMARY_COLOR;
                    u0.scale[0] = 4; u0.scale[1] = 2;
                    u1.func[0] = u1.func[1] = GL_ADD_SIGNED;
                    u1.scale[0] = 2; u1.scale[1] = 4;
                    break;
                default:
                    u0.func[0] = GL_INTERPOLATE; u0.func[1] = GL_ADD;
                    u0.src[0][1] = GL_CONSTANT;
                    u0.src[0][2] = GL_PRIMARY_COLOR; u0.op[0][2] = GL_SRC_COLOR;
                    u0.src[1][1] = GL_CONSTANT; u0.op[1][1] = GL_ONE_MINUS_SRC_ALPHA;
                    u1.func[0] = sub ? GL_SUBTRACT : GL_ADD; u1.func[1] = GL_MODULATE;
                    u1.src[0][0] = GL_PREVIOUS; u1.src[0][1] = GL_TEXTURE;
                    u1.src[1][0] = GL_CONSTANT; u1.src[1][1] = GL_PREVIOUS;
                    u1.scale[0] = 2; u1.scale[1] = 2;
                    break;
                }
                cmb_cell(e, x, y, 4, &u0, &u1, pass ? bg_c : NULL, NULL, 0);
            }
        cmb_off(e);
        check(e, pass ? "four two-unit environments on 6 base format pairs, blended by their alpha"
                      : "four two-unit environments on 6 base format pairs");
    }
    for (i = 0; i < 6; i++) {
        GLuint t[2];
        t[0] = 910 + i;
        t[1] = 920 + i;
        g->DeleteTextures(2, t);
    }
}

/* fog after two combining units (3.10: on the colour the last unit
 * leaves, the scale and the clamp done): linear fog at three depths under
 * a modulate at twice and under an add at four */
static void s_combine_fog(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double z[3] = { 2.0, 9.0, 16.0 };
    struct mfog f;
    unsigned v, k;
    if (!cmb_given(e, GL_COMBINE, "GL_COMBINE") || !mtex_entries(e)) return;
    ortho_depth(e, -2.0, 40.0);
    clear_to(e, 0, 0, 0, 255);
    cmb_colours(e);
    tex2x2d(e, &mtex, 930, MB_RGB, GL_RGB, 3, 2);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    tex2x2d(e, &mtex1, 931, MB_RGBA, GL_RGBA, 7, 3);
    g->Enable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    mfog_init(&f, GL_LINEAR, 4.0, 20.0, 1.0);
    fog_on(e, &f);
    for (v = 0; v < 2; v++)
        for (k = 0; k < 3; k++) {
            struct cmb u0, u1;
            int x = 1 + (int)(v * 3 + k) * 9, y = 1;
            if (x + 8 > e->w) continue;
            cmb_init(&u0, v ? GL_COMBINE : 0);
            cmb_init(&u1, GL_COMBINE);
            if (v) {
                u0.src[0][1] = GL_CONSTANT;
                u1.func[0] = GL_ADD;
                u1.scale[0] = 4;
            } else {
                u1.scale[0] = 2;
            }
            cmb_cell(e, x, y, 8, &u0, &u1, NULL, &f, z[k]);
        }
    g->Disable(GL_FOG);
    cmb_off(e);
    check(e, "linear fog at three depths after a modulate at twice and after an add at four on unit 1");
    {
        GLuint t[2] = { 930, 931 };
        g->DeleteTextures(2, t);
    }
}

static int cmb_geti(struct gls *e, GLenum pname)
{
    GLint v = -1;
    e->gl.GetTexEnviv(GL_TEXTURE_ENV, pname, &v);
    return (int)v;
}

/* the state: its initial values, each unit its own, glGetTexEnv, the errors */
static void s_combine_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f = 0;
    int ok;
    if (!cmb_given(e, GL_COMBINE, "GL_COMBINE")) return;
    ok = cmb_geti(e, GL_TEXTURE_ENV_MODE) == GL_MODULATE && cmb_geti(e, GL_COMBINE_RGB) == GL_MODULATE &&
         cmb_geti(e, GL_COMBINE_ALPHA) == GL_MODULATE && cmb_geti(e, GL_SOURCE0_RGB) == GL_TEXTURE &&
         cmb_geti(e, GL_SOURCE1_RGB) == GL_PREVIOUS && cmb_geti(e, GL_SOURCE2_RGB) == GL_CONSTANT &&
         cmb_geti(e, GL_SOURCE0_ALPHA) == GL_TEXTURE && cmb_geti(e, GL_SOURCE1_ALPHA) == GL_PREVIOUS &&
         cmb_geti(e, GL_SOURCE2_ALPHA) == GL_CONSTANT && cmb_geti(e, GL_OPERAND0_RGB) == GL_SRC_COLOR &&
         cmb_geti(e, GL_OPERAND1_RGB) == GL_SRC_COLOR && cmb_geti(e, GL_OPERAND2_RGB) == GL_SRC_ALPHA &&
         cmb_geti(e, GL_OPERAND0_ALPHA) == GL_SRC_ALPHA && cmb_geti(e, GL_OPERAND1_ALPHA) == GL_SRC_ALPHA &&
         cmb_geti(e, GL_OPERAND2_ALPHA) == GL_SRC_ALPHA && cmb_geti(e, GL_RGB_SCALE) == 1 &&
         cmb_geti(e, GL_ALPHA_SCALE) == 1;
    say(e, ok, "the initial state", "modulate of texture and previous, the constant's alpha third, scales 1");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_ADD_SIGNED);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_ONE_MINUS_SRC_ALPHA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, GL_PREVIOUS);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->TexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 4.0f);
    g->TexEnvi(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 2);
    g->GetTexEnvfv(GL_TEXTURE_ENV, GL_RGB_SCALE, &f);
    ok = cmb_geti(e, GL_TEXTURE_ENV_MODE) == GL_COMBINE && cmb_geti(e, GL_COMBINE_RGB) == GL_INTERPOLATE &&
         cmb_geti(e, GL_COMBINE_ALPHA) == GL_ADD_SIGNED && cmb_geti(e, GL_SOURCE1_RGB) == GL_PRIMARY_COLOR &&
         cmb_geti(e, GL_OPERAND1_RGB) == GL_ONE_MINUS_SRC_ALPHA && cmb_geti(e, GL_SOURCE2_ALPHA) == GL_PREVIOUS &&
         cmb_geti(e, GL_OPERAND0_ALPHA) == GL_ONE_MINUS_SRC_ALPHA && f == 4.0f && cmb_geti(e, GL_ALPHA_SCALE) == 2;
    say(e, ok, "set and read back", "the mode, two functions, two sources, two operands, the scales");
    expect_error(e, GL_NO_ERROR, "setting and reading the state");
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        ok = cmb_geti(e, GL_TEXTURE_ENV_MODE) == GL_MODULATE && cmb_geti(e, GL_COMBINE_RGB) == GL_MODULATE &&
             cmb_geti(e, GL_RGB_SCALE) == 1 && cmb_geti(e, GL_SOURCE1_RGB) == GL_PREVIOUS;
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        say(e, ok && cmb_geti(e, GL_COMBINE_RGB) == GL_INTERPOLATE, "each unit its own", "unit 1 at its initial state");
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->TexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 3.0f);
    expect_error(e, GL_INVALID_VALUE, "a scale of 3");
    g->TexEnvf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 0.5f);
    expect_error(e, GL_INVALID_VALUE, "a scale of 0.5");
    g->TexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DECAL);
    expect_error(e, GL_INVALID_ENUM, "GL_DECAL as a function");
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE_2D);
    expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_2D as a source");
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_COLOR);
    expect_error(e, GL_INVALID_ENUM, "GL_SRC_COLOR as an alpha operand");
    ok = cmb_geti(e, GL_RGB_SCALE) == 4 && cmb_geti(e, GL_ALPHA_SCALE) == 2 && cmb_geti(e, GL_COMBINE_RGB) == GL_INTERPOLATE &&
         cmb_geti(e, GL_SOURCE0_RGB) == GL_TEXTURE && cmb_geti(e, GL_OPERAND0_ALPHA) == GL_ONE_MINUS_SRC_ALPHA;
    say(e, ok, "the errors leave the state", "as it was");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    expect_error(e, GL_NO_ERROR, "the state");
}

/* ------------------------------------------------------------ combine4 (G18) */

/* GL_NV_texture_env_combine4's GL_ADD and GL_ADD_SIGNED of four arguments
 * on two units, with GL_ZERO and the other unit's texture as sources:
 * Unreal Tournament's fog map (previous times one minus the texture's
 * alpha plus the texture), a sum of two products at twice, the signed sum
 * of the two textures' product and the constant, and each unit replacing
 * with the other's texture */
static void s_combine4_add(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { GLint internal; int base; } b[3] = { { GL_RGBA, MB_RGBA }, { GL_LUMINANCE_ALPHA, MB_LA },
                                                               { GL_INTENSITY, MB_I } };
    unsigned v, i, k;
    int pass;
    if (!cmb_given(e, GL_COMBINE4_NV, "GL_COMBINE4_NV") || !mtex_entries(e)) return;
    for (pass = 0; pass < 2; pass++) {
        cmb_blend(e, pass);
        cmb_colours(e);
        k = 0;
        for (v = 0; v < 5; v++)
            for (i = 0; i < 3; i++) {
                struct cmb u0, u1;
                int x, y;
                if (!cmb_at(e, k++, &x, &y)) continue;
                e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                tex2x2d(e, &mtex, 940 + i, b[i].base, b[i].internal, (int)i, 2);
                g->Enable(GL_TEXTURE_2D);
                e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
                tex2x2d(e, &mtex1, 945 + i, b[(i + 1) % 3].base, b[(i + 1) % 3].internal, (int)i + 5, 2);
                g->Enable(GL_TEXTURE_2D);
                e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
                cmb_init(&u0, 0);
                cmb_init(&u1, GL_COMBINE4_NV);
                switch (v) {
                case 0:                 /* Cp (1 - At) + Ct 1; alpha 0 Ap + Ap 1 */
                    u1.func[0] = u1.func[1] = GL_ADD;
                    u1.src[0][0] = GL_PREVIOUS; u1.op[0][0] = GL_SRC_COLOR;
                    u1.src[0][1] = GL_TEXTURE; u1.op[0][1] = GL_ONE_MINUS_SRC_ALPHA;
                    u1.src[0][2] = GL_TEXTURE; u1.op[0][2] = GL_SRC_COLOR;
                    u1.src[1][0] = GL_ZERO; u1.src[1][1] = GL_PREVIOUS; u1.src[1][2] = GL_PREVIOUS;
                    break;
                case 1:                 /* (Ct Cc + Cp Af) 2; alpha At (1 - Ac) + Ap Af */
                    u1.func[0] = u1.func[1] = GL_ADD;
                    u1.src[0][1] = GL_CONSTANT;
                    u1.src[0][2] = GL_PREVIOUS; u1.op[0][2] = GL_SRC_COLOR;
                    u1.src[0][3] = GL_PRIMARY_COLOR; u1.op[0][3] = GL_SRC_ALPHA;
                    u1.src[1][1] = GL_CONSTANT; u1.op[1][1] = GL_ONE_MINUS_SRC_ALPHA;
                    u1.src[1][2] = GL_PREVIOUS;
                    u1.src[1][3] = GL_PRIMARY_COLOR; u1.op[1][3] = GL_SRC_ALPHA;
                    u1.scale[0] = 2;
                    break;
                case 2:                 /* (Ct0 Ct1 + 1 Cc - 0.5) 2 on unit 1, unit 0 passing the fragment */
                    u0.mode = GL_COMBINE;
                    u0.func[0] = u0.func[1] = GL_REPLACE;
                    u0.src[0][0] = u0.src[1][0] = GL_PREVIOUS;
                    u1.func[0] = u1.func[1] = GL_ADD_SIGNED;
                    u1.src[0][0] = GL_TEXTURE0_ARB; u1.src[0][1] = GL_TEXTURE1_ARB;
                    u1.src[0][2] = GL_ZERO; u1.op[0][2] = GL_ONE_MINUS_SRC_COLOR;
                    u1.src[0][3] = GL_CONSTANT; u1.op[0][3] = GL_SRC_COLOR;
                    u1.src[1][0] = GL_TEXTURE0_ARB; u1.src[1][1] = GL_PREVIOUS;
                    u1.src[1][2] = GL_ZERO; u1.op[1][2] = GL_ONE_MINUS_SRC_ALPHA;
                    u1.src[1][3] = GL_CONSTANT; u1.op[1][3] = GL_SRC_ALPHA;
                    u1.scale[0] = 2;
                    break;
                case 3:                 /* unit 0 takes unit 1's texture, unit 1 unit 0's times the previous */
                    u0.mode = GL_COMBINE4_NV;
                    u0.func[0] = u0.func[1] = GL_REPLACE;
                    u0.src[0][0] = u0.src[1][0] = GL_TEXTURE1_ARB;
                    u1.func[0] = u1.func[1] = GL_MODULATE;
                    u1.src[0][0] = u1.src[1][0] = GL_TEXTURE0_ARB;
                    break;
                default:                /* combine4's other functions are combine's: an interpolation at four */
                    u1.func[0] = GL_INTERPOLATE; u1.func[1] = GL_REPLACE;
                    u1.src[0][1] = GL_ZERO;
                    u1.src[0][2] = GL_TEXTURE0_ARB; u1.op[0][2] = GL_ONE_MINUS_SRC_COLOR;
                    u1.src[1][0] = GL_ZERO; u1.op[1][0] = GL_ONE_MINUS_SRC_ALPHA;
                    u1.scale[0] = 4;
                    break;
                }
                cmb_cell(e, x, y, 4, &u0, &u1, pass ? bg_c : NULL, NULL, 0);
            }
        cmb_off(e);
        check(e, pass ? "five combine4 environments on 3 base format pairs, blended by their alpha"
                      : "five combine4 environments on 3 base format pairs");
    }
    for (i = 0; i < 3; i++) {
        GLuint t[2];
        t[0] = 940 + i;
        t[1] = 945 + i;
        g->DeleteTextures(2, t);
    }
}

static void s_combine4_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int ok;
    if (!cmb_given(e, GL_COMBINE4_NV, "GL_COMBINE4_NV")) return;
    ok = cmb_geti(e, GL_SOURCE3_RGB_NV) == GL_ZERO && cmb_geti(e, GL_SOURCE3_ALPHA_NV) == GL_ZERO &&
         cmb_geti(e, GL_OPERAND3_RGB_NV) == GL_ONE_MINUS_SRC_COLOR &&
         cmb_geti(e, GL_OPERAND3_ALPHA_NV) == GL_ONE_MINUS_SRC_ALPHA;
    say(e, ok, "the initial state", "the fourth argument is zero's complement");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE4_NV);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE3_RGB_NV, GL_CONSTANT);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND3_RGB_NV, GL_SRC_ALPHA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE3_ALPHA_NV, GL_PRIMARY_COLOR);
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND3_ALPHA_NV, GL_SRC_ALPHA);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_ZERO);
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_TEXTURE0_ARB);
    ok = cmb_geti(e, GL_TEXTURE_ENV_MODE) == GL_COMBINE4_NV && cmb_geti(e, GL_SOURCE3_RGB_NV) == GL_CONSTANT &&
         cmb_geti(e, GL_OPERAND3_RGB_NV) == GL_SRC_ALPHA && cmb_geti(e, GL_SOURCE3_ALPHA_NV) == GL_PRIMARY_COLOR &&
         cmb_geti(e, GL_OPERAND3_ALPHA_NV) == GL_SRC_ALPHA && cmb_geti(e, GL_SOURCE0_RGB) == GL_ZERO &&
         cmb_geti(e, GL_SOURCE1_ALPHA) == GL_TEXTURE0_ARB;
    say(e, ok, "set and read back", "the mode, the fourth source and operand, GL_ZERO and GL_TEXTURE0_ARB as sources");
    expect_error(e, GL_NO_ERROR, "setting and reading the state");
    g->TexEnvi(GL_TEXTURE_ENV, GL_OPERAND3_ALPHA_NV, GL_SRC_COLOR);
    expect_error(e, GL_INVALID_ENUM, "GL_SRC_COLOR as the fourth alpha operand");
    g->TexEnvi(GL_TEXTURE_ENV, GL_SOURCE3_RGB_NV, GL_TEXTURE0_ARB + 30);
    expect_error(e, GL_INVALID_ENUM, "a unit that is not there as a source");
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    expect_error(e, GL_NO_ERROR, "the state");
}

/* ------------------------------------------------------------ lodbias (G18) */

/* the largest bias, or 0 (said) when the extension is not given */
static double lodbias_max(struct gls *e)
{
    GLfloat m = 0;
    GLenum err;
    e->gl.GetFloatv(GL_MAX_TEXTURE_LOD_BIAS_EXT, &m);
    err = e->gl.GetError();
    if (err == GL_NO_ERROR) return m;
    say(e, 0, "GL_MAX_TEXTURE_LOD_BIAS_EXT", "refused (%x): GL_EXT_texture_lod_bias neither reported nor pending "
        "(GL_OPT_EXT_TEST)", err);
    return 0;
}

static void lodbias_set(struct gls *e, double b)
{
    e->gl.TexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, (GLfloat)b);
}

/* A band of `rows` rows over the whole width at y0 of aniso_tex's texture
 * with r texels a pixel both ways under the active unit's bias `bias`
 * (the effective one: clamped to the largest). Model: the extension adds
 * the bias to the level of detail log2(r) before the level is chosen;
 * GL_LINEAR_MIPMAP_NEAREST takes the nearest level (3.8.7; at or below 0
 * the magnification filter, level 0). `tq`: the quad through unit `unit`'s
 * coordinates (1: glMultiTexCoord of unit 1) */
static void lodbias_band(struct gls *e, int y0, int rows, double r, double bias, int unit)
{
    double lambda = m_log2(r) + bias, col[4];
    int d = lambda <= 0.5 ? 0 : (int)ffloor(lambda + 0.5), x, y;
    if (d > 6) d = 6;
    if (unit) {
        gl_pfn_MultiTexCoord2fARB mt2 = e->ext.MultiTexCoord2fARB;
        GLfloat s = (GLfloat)(r * e->w / 64.0), t = (GLfloat)(r * rows / 64.0);
        e->gl.Begin(GL_QUADS);
        mt2(GL_TEXTURE1_ARB, 0, 0); vtx(e, 0, y0);
        mt2(GL_TEXTURE1_ARB, s, 0); vtx(e, e->w, y0);
        mt2(GL_TEXTURE1_ARB, s, t); vtx(e, e->w, y0 + rows);
        mt2(GL_TEXTURE1_ARB, 0, t); vtx(e, 0, y0 + rows);
        e->gl.End();
    } else {
        tquad(e, 0, y0, e->w, y0 + rows, 0, 0, r * e->w / 64.0, r * rows / 64.0);
    }
    col[0] = lvl_c[d][0] / 255.0; col[1] = lvl_c[d][1] / 255.0; col[2] = lvl_c[d][2] / 255.0; col[3] = 1;
    for (y = y0; y < y0 + rows; y++)
        for (x = 0; x < e->w; x++) m_set(e, x, y, col, 2);
}

/* GL_MAX_TEXTURE_LOD_BIAS_EXT (caps.c's limit names this scene): at least
 * 4 (the extension's minimum), and at the largest in both directions the
 * chain's last level from a 1:1 footprint and its first from 64:1 */
static void s_lodbias_max(struct gls *e)
{
    double m = lodbias_max(e);
    int rows = (e->h - 3) / 2;
    if (m == 0) return;
    say(e, m >= 4.0, "", "GL_MAX_TEXTURE_LOD_BIAS_EXT %d", (int)m);
    if (rows > 8) rows = 8;
    clear_to(e, 0, 0, 0, 255);
    aniso_tex(e, 950, GL_LINEAR_MIPMAP_NEAREST);
    e->gl.Enable(GL_TEXTURE_2D);
    lodbias_set(e, m);
    lodbias_band(e, 1, rows, 1.0, m, 0);
    lodbias_set(e, -m);
    lodbias_band(e, 2 + rows, rows, 64.0, -m, 0);
    lodbias_set(e, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "the largest bias: the last level at 1:1, the first at 64:1");
    {
        GLuint t = 950;
        e->gl.DeleteTextures(1, &t);
    }
}

/* the level a 2:1 and a 4:1 footprint sample under biases between -2 and
 * +2 (a quarter away from where the nearest level changes), and a bias
 * beyond the largest taken as the largest */
static void s_lodbias_levels(struct gls *e)
{
    static const struct { double r, bias; } b[10] = { { 2, 0 }, { 2, 1 }, { 2, -1 }, { 2, 0.25 }, { 2, 0.75 },
        { 2, -0.75 }, { 2, 2 }, { 4, -2 }, { 4, 1.25 }, { 4, 1000 } };
    double m = lodbias_max(e);
    int k, rows = (e->h - 11) / 10;
    if (m == 0) return;
    if (rows > 4) rows = 4;
    if (rows < 1) rows = 1;
    clear_to(e, 0, 0, 0, 255);
    aniso_tex(e, 951, GL_LINEAR_MIPMAP_NEAREST);
    e->gl.Enable(GL_TEXTURE_2D);
    for (k = 0; k < 10; k++) {
        lodbias_set(e, b[k].bias);
        lodbias_band(e, 1 + k * (rows + 1), rows, b[k].r, b[k].bias > m ? m : b[k].bias, 0);
    }
    lodbias_set(e, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "the level sampled at 2:1 and 4:1 under ten biases");
    {
        GLuint t = 951;
        e->gl.DeleteTextures(1, &t);
    }
}

/* the bias is the unit's, not the texture's: one texture on both units,
 * unit 0 at +1 and unit 1 at -1, each drawn alone; then both changed */
static void s_lodbias_units(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double m = lodbias_max(e);
    int rows = (e->h - 5) / 4;
    if (m == 0 || !mtex_entries(e)) return;
    if (rows > 6) rows = 6;
    clear_to(e, 0, 0, 0, 255);
    aniso_tex(e, 952, GL_LINEAR_MIPMAP_NEAREST);
    lodbias_set(e, 1);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    aniso_tex(e, 952, GL_LINEAR_MIPMAP_NEAREST);
    lodbias_set(e, -1);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Enable(GL_TEXTURE_2D);
    lodbias_band(e, 1, rows, 2.0, 1, 0);
    g->Disable(GL_TEXTURE_2D);
    e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->Enable(GL_TEXTURE_2D);
    lodbias_band(e, 2 + rows, rows, 2.0, -1, 1);
    lodbias_set(e, 2);
    lodbias_band(e, 3 + 2 * rows, rows, 2.0, 2, 1);
    g->Disable(GL_TEXTURE_2D);
    lodbias_set(e, 0);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Enable(GL_TEXTURE_2D);
    lodbias_band(e, 4 + 3 * rows, rows, 2.0, 1, 0);     /* unit 0's stayed */
    g->Disable(GL_TEXTURE_2D);
    lodbias_set(e, 0);
    check(e, "each unit's own bias on one texture");
    {
        GLuint t = 952;
        g->DeleteTextures(1, &t);
    }
}

static void s_lodbias_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat v = 9, w = 9;
    double m = lodbias_max(e);
    if (m == 0) return;
    g->GetTexEnvfv(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &v);
    say(e, v == 0.0f, "", "0 at first (%d / 100)", (int)(v * 100));
    lodbias_set(e, -1.5);
    g->GetTexEnvfv(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &v);
    say(e, v == -1.5f, "", "set and read back (%d / 100)", (int)(v * 100));
    if (e->ext.ActiveTextureARB) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->GetTexEnvfv(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &w);
        lodbias_set(e, 0.5);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        g->GetTexEnvfv(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &v);
        say(e, w == 0.0f && v == -1.5f, "", "each unit its own (%d and %d / 100)", (int)(v * 100), (int)(w * 100));
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        lodbias_set(e, 0);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    expect_error(e, GL_NO_ERROR, "the bias");
    g->TexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_ENV_MODE, 1.0f);
    expect_error(e, GL_INVALID_ENUM, "another parameter of the filter control target");
    lodbias_set(e, 0);
}

/* ------------------------------------------------------------ edge (G18) */

/* GL_EXT_texture_edge_clamp's GL_CLAMP_TO_EDGE (GL 1.2's): the edge texels
 * whatever the border colour is, also where GL_CLAMP is taken to GL 1.1's
 * letter (clamp_spec); on s, on t, on both, NEAREST and LINEAR, and its
 * state. Unreal Tournament's renderer sets it without asking. */
static void s_edge_clamp(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum w[3][2] = { { GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE }, { GL_REPEAT, GL_CLAMP_TO_EDGE },
                                    { GL_CLAMP_TO_EDGE, GL_REPEAT } };
    unsigned i;
    g->BindTexture(GL_TEXTURE_2D, 970);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    if (g->GetError() != GL_NO_ERROR) {
        say(e, 0, "GL_CLAMP_TO_EDGE", "refused: GL_EXT_texture_edge_clamp neither reported nor pending (GL_OPT_EXT_TEST)");
        return;
    }
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    set_frag(e);
    mt_init(&mtex, 4, 4, MB_RGB);
    mt_pattern(&mtex, 4, 4, 5);
    mtex.border[0] = 1;
    mtex.border[2] = 1;
    mtex.border[3] = 1;
    tex_upload(e, &mtex, 0, GL_RGB, GL_RGB);
    for (i = 0; i < 6; i++) {
        int x = 1 + (int)(i % 3) * 21, y = 1 + (int)(i / 3) * 21;
        if (x + 20 > e->w || y + 20 > e->h) continue;
        mtex.ws = w[i % 3][0];
        mtex.wt = w[i % 3][1];
        mtex.minf = mtex.magf = i < 3 ? GL_NEAREST : GL_LINEAR;
        tex_params(e, &mtex);
        tquad(e, x, y, x + 20, y + 20, -0.75, -0.75, 1.75, 1.75);
        m_tquad(e, &mtex, x, y, x + 20, y + 20, -0.75, -0.75, 1.75, 1.75, -2, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_CLAMP_TO_EDGE on s and t, on t, on s; NEAREST and LINEAR, s and t from -0.75 to 1.75");
    {
        GLfloat f = 0;
        GLuint t = 970;
        g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &f);
        say(e, f == (GLfloat)GL_CLAMP_TO_EDGE, "read back", "GL_TEXTURE_WRAP_S %x", (unsigned)f);
        g->DeleteTextures(1, &t);
    }
    expect_error(e, GL_NO_ERROR, "the edge clamp");
}

/* ------------------------------------------------------------ texlod (G18) */

/* is GL_SGIS_texture_lod there (its parameters taken); FAIL when not */
static int texlod_given(struct gls *e)
{
    GLenum err;
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1000);
    err = e->gl.GetError();
    if (err == GL_NO_ERROR) return 1;
    say(e, 0, "GL_TEXTURE_MAX_LEVEL", "refused (%x): GL_SGIS_texture_lod neither reported nor pending (GL_OPT_EXT_TEST)",
        err);
    return 0;
}

/* aniso_tex's texture (a 64 x 64 chain, each level one colour) with only
 * levels lo .. hi given */
static void texlod_tex(struct gls *e, GLuint name, int lo, int hi)
{
    static unsigned char img[64 * 64 * 4];
    int l, i;
    e->gl.BindTexture(GL_TEXTURE_2D, name);
    for (l = lo; l <= hi; l++) {
        int n = 64 >> l;
        for (i = 0; i < n * n; i++) {
            img[i * 4] = lvl_c[l][0];
            img[i * 4 + 1] = lvl_c[l][1];
            img[i * 4 + 2] = lvl_c[l][2];
            img[i * 4 + 3] = 255;
        }
        e->gl.TexImage2D(GL_TEXTURE_2D, l, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    e->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    e->gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

/* A band of `rows` rows at y0 with r of level 0's texels a pixel both
 * ways. Model (GL 1.2 3.8.8 as GL_SGIS_texture_lod has it): the level of
 * detail counts from the base level, log2(r) - base, clamped to minlod ..
 * maxlod; GL_LINEAR_MIPMAP_NEAREST takes base + the nearest level, at most
 * the last (the maximum level or the chain's last, 6). complete 0: the
 * texture is incomplete, the unit as if off: the fragment's colour */
static void texlod_band(struct gls *e, int y0, int rows, double r, int base, int last, double minlod, double maxlod,
                        int complete)
{
    double lambda = m_log2(r) - base, col[4];
    int d, x, y;
    if (lambda < minlod) lambda = minlod;
    if (lambda > maxlod) lambda = maxlod;
    d = base + (lambda <= 0.5 ? 0 : (int)ffloor(lambda + 0.5));
    if (d > last) d = last;
    tquad(e, 0, y0, e->w, y0 + rows, 0, 0, r * e->w / 64.0, r * rows / 64.0);
    if (complete) { col[0] = lvl_c[d][0] / 255.0; col[1] = lvl_c[d][1] / 255.0; col[2] = lvl_c[d][2] / 255.0; col[3] = 1; }
    else { col[0] = frag_c[0]; col[1] = frag_c[1]; col[2] = frag_c[2]; col[3] = frag_c[3]; }
    for (y = y0; y < y0 + rows; y++)
        for (x = 0; x < e->w; x++) m_set(e, x, y, col, 2);
}

/* GL_TEXTURE_MAX_LEVEL: a chain with only levels 0 to 3 (Unreal
 * Tournament's textures end before 1 x 1) is incomplete without it and
 * complete with a maximum level of 3 or less; the level of detail stops at
 * the maximum level */
static void s_texlod_max_level(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int rows = (e->h - 7) / 6;
    if (!texlod_given(e)) return;
    if (rows > 6) rows = 6;
    clear_to(e, 0, 0, 0, 255);
    set_frag(e);
    texlod_tex(e, 960, 0, 3);
    g->Enable(GL_TEXTURE_2D);
    texlod_band(e, 1, rows, 2.0, 0, 6, -1000, 1000, 0);                 /* levels 4 to 6 are missing */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    texlod_band(e, 2 + rows, rows, 2.0, 0, 3, -1000, 1000, 1);
    texlod_band(e, 3 + 2 * rows, rows, 32.0, 0, 3, -1000, 1000, 1);     /* level 5 asked: level 3 */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1);
    texlod_band(e, 4 + 3 * rows, rows, 8.0, 0, 1, -1000, 1000, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    texlod_band(e, 5 + 4 * rows, rows, 8.0, 0, 0, -1000, 1000, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 4);
    texlod_band(e, 6 + 5 * rows, rows, 2.0, 0, 4, -1000, 1000, 0);      /* level 4 is missing */
    g->Disable(GL_TEXTURE_2D);
    check(e, "levels 0 to 3 only: incomplete, complete under a maximum level of 3, 1 and 0, incomplete under 4");
    {
        GLuint t = 960;
        g->DeleteTextures(1, &t);
    }
}

/* GL_TEXTURE_BASE_LEVEL: the whole chain sampled from level 2 (a 1:1
 * footprint magnifies level 2; 16:1 is two levels above it), a base level
 * with a maximum level, and a texture that has no level below 2 */
static void s_texlod_base_level(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int rows = (e->h - 7) / 6;
    if (!texlod_given(e)) return;
    if (rows > 6) rows = 6;
    clear_to(e, 0, 0, 0, 255);
    set_frag(e);
    texlod_tex(e, 961, 0, 6);
    g->Enable(GL_TEXTURE_2D);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 2);
    texlod_band(e, 1, rows, 1.0, 2, 6, -1000, 1000, 1);
    texlod_band(e, 2 + rows, rows, 16.0, 2, 6, -1000, 1000, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    texlod_band(e, 3 + 2 * rows, rows, 64.0, 2, 3, -1000, 1000, 1);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 4);         /* above the maximum level: incomplete */
    texlod_band(e, 4 + 3 * rows, rows, 2.0, 4, 3, -1000, 1000, 0);
    texlod_tex(e, 962, 2, 6);
    texlod_band(e, 5 + 4 * rows, rows, 2.0, 0, 6, -1000, 1000, 0);      /* no level 0 */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 2);
    texlod_band(e, 6 + 5 * rows, rows, 8.0, 2, 6, -1000, 1000, 1);
    g->Disable(GL_TEXTURE_2D);
    check(e, "a base level of 2, with a maximum level, above it, and on a texture without levels 0 and 1");
    {
        GLuint t[2] = { 961, 962 };
        g->DeleteTextures(2, t);
    }
}

/* GL_TEXTURE_MIN_LOD and GL_TEXTURE_MAX_LOD clamp the level of detail,
 * counted from the base level */
static void s_texlod_clamp(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const struct { double r, lo, hi; int base; } b[6] = { { 1, 2, 1000, 0 }, { 16, -1000, 1, 0 }, { 4, 0.75, 3, 0 },
        { 4, 3, 5, 0 }, { 2, 2, 1000, 1 }, { 64, -1000, 1.25, 2 } };
    int k, rows = (e->h - 7) / 6;
    if (!texlod_given(e)) return;
    if (rows > 6) rows = 6;
    clear_to(e, 0, 0, 0, 255);
    texlod_tex(e, 963, 0, 6);
    g->Enable(GL_TEXTURE_2D);
    for (k = 0; k < 6; k++) {
        GLfloat lo = (GLfloat)b[k].lo, hi = (GLfloat)b[k].hi;
        g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &lo);
        g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, &hi);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, b[k].base);
        texlod_band(e, 1 + k * (rows + 1), rows, b[k].r, b[k].base, 6, b[k].lo, b[k].hi, 1);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "a least and a largest level of detail, alone, together and above a base level");
    {
        GLuint t = 963;
        g->DeleteTextures(1, &t);
    }
}

static void s_texlod_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat v[4] = { 9, 9, 9, 9 }, f;
    GLuint t[2] = { 964, 965 };
    if (!texlod_given(e)) return;
    g->BindTexture(GL_TEXTURE_2D, t[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &v[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &v[1]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &v[2]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, &v[3]);
    say(e, v[0] == 0.0f && v[1] == 1000.0f && v[2] == -1000.0f && v[3] == 1000.0f, "the initial state",
        "levels %d to %d, level of detail %d to %d", (int)v[0], (int)v[1], (int)v[2], (int)v[3]);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 3);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 5);
    f = -0.5f;
    g->TexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &f);
    g->TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 2.25f);
    g->BindTexture(GL_TEXTURE_2D, t[1]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &v[1]);
    g->BindTexture(GL_TEXTURE_2D, t[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &v[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &v[2]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, &v[3]);
    say(e, v[0] == 3.0f && v[1] == 1000.0f && v[2] == -0.5f && v[3] == 2.25f, "set and read back, a texture's own",
        "base level %d, the other texture's maximum level %d, level of detail %d / 100 to %d / 100", (int)v[0], (int)v[1],
        (int)(v[2] * 100), (int)(v[3] * 100));
    expect_error(e, GL_NO_ERROR, "setting and reading the state");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, -1);
    expect_error(e, GL_INVALID_VALUE, "a negative base level");
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, -1);
    expect_error(e, GL_INVALID_VALUE, "a negative maximum level");
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &v[0]);
    g->GetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &v[1]);
    say(e, v[0] == 3.0f && v[1] == 5.0f, "the errors leave the state", "levels %d to %d", (int)v[0], (int)v[1]);
    g->DeleteTextures(2, t);
    expect_error(e, GL_NO_ERROR, "the state");
}

/* ------------------------------------------------------------ light, material (G21) */

/* the lighting model's state: scenes_int.h struct mlit */

static double m_powi(double x, int n)
{
    double r = 1;
    while (n-- > 0) r *= x;             /* 0^0 = 1, as GL's (n (.) h)^0 */
    return r;
}

static double m_dot3(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static void m_unit3(double *v)
{
    double l = m_sqrt(m_dot3(v, v));
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

static void m4(double *d, double a, double b, double c, double w)
{
    d[0] = a; d[1] = b; d[2] = c; d[3] = w;
}

static void mlit_init(struct mlit *s)
{
    int i;
    for (i = 0; i < 8; i++) {
        struct mlight *l = &s->l[i];
        l->on = 0;
        m4(l->amb, 0, 0, 0, 1);
        m4(l->dif, 0, 0, 0, 1);
        m4(l->spc, 0, 0, 0, 1);
        m4(l->pos, 0, 0, 1, 0);
        l->dir[0] = 0; l->dir[1] = 0; l->dir[2] = -1;
        l->exponent = 0;
        l->cutoff = 180;
        l->cos_cutoff = -1;
        l->att[0] = 1; l->att[1] = 0; l->att[2] = 0;
    }
    m4(s->mamb, 0.2, 0.2, 0.2, 1);
    m4(s->mdif, 0.8, 0.8, 0.8, 1);
    m4(s->mspc, 0, 0, 0, 1);
    m4(s->memi, 0, 0, 0, 1);
    s->shin = 0;
    m4(s->lm_amb, 0.2, 0.2, 0.2, 1);
    s->local = s->normalize = s->cm = 0;
    s->cm_mode = GL_AMBIENT_AND_DIFFUSE;
    mat_id(s->mv);
}

/* the lit colour of a vertex: object position p, normal n, colour col,
 * under s->mv (2.10.3: n' = n M^-1 of the upper-left 3x3), clamped (2.13.9) */
static void m_lit(const struct mlit *s, const double *p, const double *n, const double *col, double *out)
{
    const double *mv = s->mv;
    double V[3], N[3], a[3][3], inv[3][3], det, acm[4], dcm[4], scm[4], ecm[4], c[3];
    int r, k, i;
    for (r = 0; r < 3; r++) V[r] = mv[r] * p[0] + mv[4 + r] * p[1] + mv[8 + r] * p[2] + mv[12 + r];
    for (r = 0; r < 3; r++)
        for (k = 0; k < 3; k++) a[r][k] = mv[k * 4 + r];
    inv[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    inv[0][1] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    inv[0][2] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    inv[1][0] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    inv[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    inv[1][2] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    inv[2][0] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    inv[2][1] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    inv[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    det = a[0][0] * inv[0][0] + a[0][1] * inv[1][0] + a[0][2] * inv[2][0];
    for (k = 0; k < 3; k++) N[k] = (n[0] * inv[0][k] + n[1] * inv[1][k] + n[2] * inv[2][k]) / det;
    if (s->normalize == 1) m_unit3(N);
    if (s->normalize == 2) {            /* GL_EXT_rescale_normal: f = 1 / |third row of M^-1| */
        double q = m_sqrt(inv[2][0] * inv[2][0] + inv[2][1] * inv[2][1] + inv[2][2] * inv[2][2]) / (det < 0 ? -det : det);
        if (q > 0) { N[0] /= q; N[1] /= q; N[2] /= q; }
    }
    for (k = 0; k < 4; k++) { acm[k] = s->mamb[k]; dcm[k] = s->mdif[k]; scm[k] = s->mspc[k]; ecm[k] = s->memi[k]; }
    if (s->cm) {
        for (k = 0; k < 4; k++) {
            if (s->cm_mode == GL_AMBIENT || s->cm_mode == GL_AMBIENT_AND_DIFFUSE) acm[k] = col[k];
            if (s->cm_mode == GL_DIFFUSE || s->cm_mode == GL_AMBIENT_AND_DIFFUSE) dcm[k] = col[k];
            if (s->cm_mode == GL_SPECULAR) scm[k] = col[k];
            if (s->cm_mode == GL_EMISSION) ecm[k] = col[k];
        }
    }
    for (k = 0; k < 3; k++) c[k] = ecm[k] + acm[k] * s->lm_amb[k];
    for (i = 0; i < 8; i++) {
        const struct mlight *l = &s->l[i];
        double VP[3], h[3], att = 1, spot = 1, nvp, nh;
        if (!l->on) continue;
        if (l->pos[3] != 0) {
            double d;
            for (k = 0; k < 3; k++) VP[k] = l->pos[k] / l->pos[3] - V[k];
            d = m_sqrt(m_dot3(VP, VP));
            att = 1.0 / (l->att[0] + l->att[1] * d + l->att[2] * d * d);
        } else {
            for (k = 0; k < 3; k++) VP[k] = l->pos[k];
        }
        m_unit3(VP);
        if (l->cutoff != 180) {
            double sd[3], rho;
            for (k = 0; k < 3; k++) sd[k] = l->dir[k];
            m_unit3(sd);
            rho = -m_dot3(VP, sd);
            spot = rho >= l->cos_cutoff ? m_powi(rho > 0 ? rho : 0, l->exponent) : 0;
        }
        if (s->local) {
            double ev[3];
            for (k = 0; k < 3; k++) ev[k] = -V[k];
            m_unit3(ev);
            for (k = 0; k < 3; k++) h[k] = VP[k] + ev[k];
        } else {
            h[0] = VP[0]; h[1] = VP[1]; h[2] = VP[2] + 1;
        }
        m_unit3(h);
        nvp = m_dot3(N, VP);
        nh = m_dot3(N, h);
        for (k = 0; k < 3; k++)
            c[k] += att * spot * (acm[k] * l->amb[k] + (nvp > 0 ? nvp : 0) * dcm[k] * l->dif[k] +
                                  (nvp > 0 ? m_powi(nh > 0 ? nh : 0, s->shin) : 0) * scm[k] * l->spc[k]);
    }
    for (k = 0; k < 3; k++) out[k] = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];
    out[3] = dcm[3] < 0 ? 0 : dcm[3] > 1 ? 1 : dcm[3];
}

/* how near a vertex is to a spot light's cone edge (the card and the
 * model may take a vertex on the edge either way): the least |rho -
 * cos(cutoff)| over the lights with a cutoff */
static double m_spot_margin(const struct mlit *s, const double *p)
{
    double V[3], best = 1e9;
    int r, i, k;
    for (r = 0; r < 3; r++) V[r] = s->mv[r] * p[0] + s->mv[4 + r] * p[1] + s->mv[8 + r] * p[2] + s->mv[12 + r];
    for (i = 0; i < 8; i++) {
        const struct mlight *l = &s->l[i];
        double VP[3], sd[3], d;
        if (!l->on || l->cutoff == 180) continue;
        for (k = 0; k < 3; k++) VP[k] = l->pos[3] != 0 ? l->pos[k] / l->pos[3] - V[k] : l->pos[k];
        m_unit3(VP);
        for (k = 0; k < 3; k++) sd[k] = l->dir[k];
        m_unit3(sd);
        d = -m_dot3(VP, sd) - l->cos_cutoff;
        if (d < 0) d = -d;
        if (d < best) best = d;
    }
    return best;
}

/* the scene's lighting into GL (the lights under the identity modelview,
 * then s->mv loaded for the drawing) */
static void mlit_apply(struct gls *e, const struct mlit *s)
{
    const struct gls_gl *g = &e->gl;
    GLfloat f[16];
    int i, k;
    g->MatrixMode(GL_MODELVIEW);
    g->LoadIdentity();
    for (i = 0; i < 8; i++) {
        const struct mlight *l = &s->l[i];
        GLenum li = GL_LIGHT0 + (GLenum)i;
        if (!l->on) {
            g->Disable(li);
            continue;
        }
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->amb[k];
        g->Lightfv(li, GL_AMBIENT, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->dif[k];
        g->Lightfv(li, GL_DIFFUSE, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->spc[k];
        g->Lightfv(li, GL_SPECULAR, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->pos[k];
        g->Lightfv(li, GL_POSITION, f);
        for (k = 0; k < 3; k++) f[k] = (GLfloat)l->dir[k];
        g->Lightfv(li, GL_SPOT_DIRECTION, f);
        g->Lightf(li, GL_SPOT_EXPONENT, (GLfloat)l->exponent);
        g->Lightf(li, GL_SPOT_CUTOFF, (GLfloat)l->cutoff);
        g->Lightf(li, GL_CONSTANT_ATTENUATION, (GLfloat)l->att[0]);
        g->Lightf(li, GL_LINEAR_ATTENUATION, (GLfloat)l->att[1]);
        g->Lightf(li, GL_QUADRATIC_ATTENUATION, (GLfloat)l->att[2]);
        g->Enable(li);
    }
    g->Disable(GL_COLOR_MATERIAL);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mamb[k];
    g->Materialfv(GL_FRONT_AND_BACK, GL_AMBIENT, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mdif[k];
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mspc[k];
    g->Materialfv(GL_FRONT_AND_BACK, GL_SPECULAR, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->memi[k];
    g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, f);
    g->Materialf(GL_FRONT_AND_BACK, GL_SHININESS, (GLfloat)s->shin);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->lm_amb[k];
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, f);
    g->LightModeli(GL_LIGHT_MODEL_LOCAL_VIEWER, s->local);
    if (s->normalize == 1) g->Enable(GL_NORMALIZE);
    else g->Disable(GL_NORMALIZE);
    if (s->normalize == 2) g->Enable(GL_RESCALE_NORMAL_EXT);    /* (s_light_rescale alone, which turns it off) */
    if (s->cm) {
        g->ColorMaterial(GL_FRONT_AND_BACK, s->cm_mode);
        g->Enable(GL_COLOR_MATERIAL);
    }
    for (k = 0; k < 16; k++) f[k] = (GLfloat)s->mv[k];
    g->LoadMatrixf(f);
    g->Enable(GL_LIGHTING);
}

/* eye coordinates centred on the drawable: glOrtho(-w/2, w/2, -h/2, h/2,
 * -100, 100), eye x, y in pixels from the middle */
static void lit_ortho(struct gls *e)
{
    e->gl.MatrixMode(GL_PROJECTION);
    e->gl.LoadIdentity();
    e->gl.Ortho(-e->w * 0.5, e->w * 0.5, -e->h * 0.5, e->h * 0.5, -100.0, 100.0);
    e->gl.MatrixMode(GL_MODELVIEW);
}

/* the window position of a vertex drawn under lit_ortho and s->mv */
static void lit_window(const struct gls *e, const struct mlit *s, const double *p, struct mv *o)
{
    double ex = s->mv[0] * p[0] + s->mv[4] * p[1] + s->mv[8] * p[2] + s->mv[12];
    double ey = s->mv[1] * p[0] + s->mv[5] * p[1] + s->mv[9] * p[2] + s->mv[13];
    o->x = ex + e->w * 0.5;
    o->y = ey + e->h * 0.5;
    o->z = 0;
    o->w = 1;
}

/* a normal field over the grid */
typedef void (*nfield)(double x, double y, double *n);

static void n_up(double x, double y, double *n) { (void)x; (void)y; n[0] = 0; n[1] = 0; n[2] = 1; }

static void n_bump(double x, double y, double *n)     /* a dome: tilting out towards the edges */
{
    n[0] = x / 50.0;
    n[1] = y / 40.0;
    n[2] = 1;
    m_unit3(n);
}

/* An nx x ny grid over object x0..x1, y0..y1 at z, each cell two
 * triangles, the vertices' normals from nf and colours from col_at (NULL:
 * the current colour, `cur`); drawn in immediate mode (arrays 0), or by
 * glDrawElements over float (1) or byte (2) normal arrays. The model:
 * each vertex lit, the triangles interpolated; a triangle with a vertex
 * within 2e-3 of a spot cone's edge is not judged */
#define GRID_MAX 12
static GLfloat gpos[(GRID_MAX + 1) * (GRID_MAX + 1)][3], gnrm[(GRID_MAX + 1) * (GRID_MAX + 1)][3];
static GLbyte gnrmb[(GRID_MAX + 1) * (GRID_MAX + 1)][4];
static GLubyte gcol[(GRID_MAX + 1) * (GRID_MAX + 1)][4];
static GLushort gidx[GRID_MAX * GRID_MAX * 6];

static void lit_grid(struct gls *e, const struct mlit *s, double x0, double y0, double x1, double y1, double z, int nx,
                     int ny, nfield nf, void (*col_at)(int i, GLubyte *b), int arrays)
{
    const struct gls_gl *g = &e->gl;
    double lit[(GRID_MAX + 1) * (GRID_MAX + 1)][4], margin[(GRID_MAX + 1) * (GRID_MAX + 1)];
    int i, j, k, n = 0;
    GLubyte cur[4] = { 255, 255, 255, 255 };
    for (j = 0; j <= ny; j++)
        for (i = 0; i <= nx; i++) {
            int v = j * (nx + 1) + i;
            double p[3], nn[3], c[4];
            p[0] = x0 + (x1 - x0) * i / nx;
            p[1] = y0 + (y1 - y0) * j / ny;
            p[2] = z;
            nf(p[0], p[1], nn);
            for (k = 0; k < 3; k++) {
                gpos[v][k] = (GLfloat)p[k];
                gnrm[v][k] = (GLfloat)nn[k];
                gnrmb[v][k] = (GLbyte)(nn[k] * 127.0 + (nn[k] < 0 ? -0.5 : 0.5) - 0.5);
            }
            if (col_at) col_at(v, gcol[v]);
            else for (k = 0; k < 4; k++) gcol[v][k] = cur[k];
            for (k = 0; k < 4; k++) c[k] = gcol[v][k] / 255.0;
            if (arrays == 2)            /* the normal the card gets from the bytes (table 2.6) */
                for (k = 0; k < 3; k++) nn[k] = (2.0 * gnrmb[v][k] + 1) / 255.0;
            m_lit(s, p, nn, c, lit[v]);
            margin[v] = m_spot_margin(s, p);
        }
    for (j = 0; j < ny; j++)
        for (i = 0; i < nx; i++) {
            int a = j * (nx + 1) + i, b = a + 1, cc = a + nx + 1, d = cc + 1, t;
            int tri[2][3];
            tri[0][0] = a; tri[0][1] = b; tri[0][2] = d;
            tri[1][0] = a; tri[1][1] = d; tri[1][2] = cc;
            for (t = 0; t < 2; t++) {
                struct mv m[3];
                int q, edge = 0;
                for (q = 0; q < 3; q++) {
                    double p[3];
                    int v = tri[t][q];
                    p[0] = gpos[v][0]; p[1] = gpos[v][1]; p[2] = gpos[v][2];
                    lit_window(e, s, p, &m[q]);
                    for (k = 0; k < 4; k++) m[q].c[k] = lit[v][k];
                    if (margin[v] < 2e-3) edge = 1;
                    gidx[n++] = (GLushort)v;
                }
                if (edge) {
                    struct mv dc[3];
                    for (q = 0; q < 3; q++) dc[q] = m[q];
                    m_tri(e, &dc[0], &dc[1], &dc[2], NULL);
                    m_tri_dc(e, &dc[0], &dc[1], &dc[2]);
                } else {
                    m_tri(e, &m[0], &m[1], &m[2], NULL);
                }
            }
        }
    if (!arrays) {
        g->Begin(GL_TRIANGLES);
        for (k = 0; k < n; k++) {
            int v = gidx[k];
            g->Color4ub(gcol[v][0], gcol[v][1], gcol[v][2], gcol[v][3]);
            g->Normal3f(gnrm[v][0], gnrm[v][1], gnrm[v][2]);
            g->Vertex3f(gpos[v][0], gpos[v][1], gpos[v][2]);
        }
        g->End();
        return;
    }
    g->VertexPointer(3, GL_FLOAT, 0, gpos);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, gcol);
    if (arrays == 2) g->NormalPointer(GL_BYTE, 4, gnrmb);
    else g->NormalPointer(GL_FLOAT, 0, gnrm);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    g->EnableClientState(GL_NORMAL_ARRAY);
    g->DrawElements(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, gidx);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_COLOR_ARRAY);
    g->DisableClientState(GL_NORMAL_ARRAY);
}

/* a quad with one normal over the window rectangle x0..x1, y0..y1 (in
 * lit_ortho's eye coordinates: from the middle) and its flat model */
static void lit_quad(struct gls *e, const struct mlit *s, double x0, double y0, double x1, double y1, double z,
                     const double *n)
{
    const struct gls_gl *g = &e->gl;
    double p[3], c[4] = { 1, 1, 1, 1 }, o[4];
    g->Normal3f((GLfloat)n[0], (GLfloat)n[1], (GLfloat)n[2]);
    g->Begin(GL_QUADS);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, (GLfloat)z);
    g->Vertex3f((GLfloat)x0, (GLfloat)y1, (GLfloat)z);
    g->End();
    p[0] = (x0 + x1) * 0.5;
    p[1] = (y0 + y1) * 0.5;
    p[2] = z;
    m_lit(s, p, n, c, o);
    m_rect_how(e, x0 + e->w * 0.5, y0 + e->h * 0.5, x1 + e->w * 0.5, y1 + e->h * 0.5, o, 2);
}

/* lit_quad in object coordinates under s->mv (a scale and a translation:
 * the window rectangle of its corners) */
static void lit_quad_mv(struct gls *e, const struct mlit *s, double x0, double y0, double x1, double y1, double z,
                        const double *n)
{
    const struct gls_gl *g = &e->gl;
    double p[3], c[4] = { 1, 1, 1, 1 }, o[4];
    struct mv a, b;
    g->Normal3f((GLfloat)n[0], (GLfloat)n[1], (GLfloat)n[2]);
    g->Begin(GL_QUADS);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, (GLfloat)z);
    g->Vertex3f((GLfloat)x0, (GLfloat)y1, (GLfloat)z);
    g->End();
    p[0] = x0; p[1] = y0; p[2] = z;
    lit_window(e, s, p, &a);
    p[0] = x1; p[1] = y1;
    lit_window(e, s, p, &b);
    p[0] = (x0 + x1) * 0.5;
    p[1] = (y0 + y1) * 0.5;
    m_lit(s, p, n, c, o);
    m_rect_how(e, a.x, a.y, b.x, b.y, o, 2);
}

static void lit_off(struct gls *e)
{
    e->gl.Disable(GL_LIGHTING);
    e->gl.LoadIdentity();
}

/* a directional light (diffuse, ambient), the global ambient, an
 * emission: a cell for each of twelve normals, one facing away (ambient
 * and emission only); each cell one colour (no viewer term) */
static void s_light_directional(struct gls *e)
{
    static const double nrm[12][3] = { { 0, 0, 1 }, { 0.6, 0, 0.8 }, { 0, 0.6, 0.8 }, { -0.6, 0, 0.8 },
                                       { 0, -0.6, 0.8 }, { 0.48, 0.6, 0.64 }, { 1, 0, 0 }, { 0, 1, 0 },
                                       { 0, 0, -1 }, { -0.36, -0.48, 0.8 }, { 0.8, -0.6, 0 }, { 0, 0.28, 0.96 } };
    struct mlit s;
    int k, cw = (e->w - 2) / 4, ch = (e->h - 2) / 3;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0.3, 0.4, 1.0, 0.0);
    m4(s.l[0].dif, 0.9, 0.7, 0.5, 1);
    m4(s.l[0].amb, 0.1, 0.05, 0.15, 1);
    m4(s.mdif, 0.8, 0.9, 0.6, 1);
    m4(s.mamb, 0.5, 0.4, 0.7, 1);
    m4(s.memi, 0.05, 0.1, 0.0, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    for (k = 0; k < 12; k++) {
        double x0 = 1 + (k % 4) * cw - e->w * 0.5, y0 = 1 + (k / 4) * ch - e->h * 0.5;
        lit_quad(e, &s, x0, y0, x0 + cw - 1, y0 + ch - 1, -20.0, nrm[k]);
    }
    lit_off(e);
    check(e, "a directional light on twelve normals");
}

/* two point lights with attenuation over a grid facing the eye: the
 * colour per vertex by each vertex's distance, interpolated */
static void s_light_point(struct gls *e)
{
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, -hw * 0.4, hh * 0.3, -8.0, 1.0);
    m4(s.l[0].dif, 1.0, 0.6, 0.2, 1);
    m4(s.l[0].amb, 0.05, 0.05, 0.05, 1);
    s.l[0].att[0] = 0.5; s.l[0].att[1] = 0.02; s.l[0].att[2] = 0.0004;
    s.l[1].on = 1;
    m4(s.l[1].pos, hw * 0.8, -hh * 0.6, -24.0, 2.0);   /* (0.4 w, -0.3 h, -12) */
    m4(s.l[1].dif, 0.1, 0.5, 0.9, 1);
    s.l[1].att[0] = 1.0; s.l[1].att[1] = 0.0; s.l[1].att[2] = 0.001;
    m4(s.lm_amb, 0.1, 0.1, 0.1, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    lit_grid(e, &s, -hw, -hh, hw, hh, -20.0, 8, 6, n_up, NULL, 0);
    lit_off(e);
    check(e, "two point lights with attenuation, per vertex");
}

/* a spot light (cutoff 30, exponent 4) and one of cutoff 60, exponent 0,
 * over a fine grid: in the cones rho^exponent, outside nothing; the
 * triangles at the cones' edges are not judged */
static void s_light_spot(struct gls *e)
{
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    lit_ortho(e);
    mlit_init(&s);
    s.l[2].on = 1;
    m4(s.l[2].pos, -hw * 0.3, 0.0, 10.0, 1.0);
    s.l[2].dir[0] = 0.15; s.l[2].dir[1] = 0.1; s.l[2].dir[2] = -1;
    s.l[2].cutoff = 30; s.l[2].cos_cutoff = m_sqrt(0.75);
    s.l[2].exponent = 4;
    m4(s.l[2].dif, 1.0, 0.9, 0.3, 1);
    m4(s.l[2].amb, 0.1, 0.1, 0.0, 1);
    s.l[5].on = 1;
    m4(s.l[5].pos, hw * 0.5, -hh * 0.2, 4.0, 1.0);
    s.l[5].dir[0] = 0; s.l[5].dir[1] = 0.2; s.l[5].dir[2] = -1;
    s.l[5].cutoff = 60; s.l[5].cos_cutoff = 0.5;
    m4(s.l[5].dif, 0.2, 0.4, 1.0, 1);
    m4(s.lm_amb, 0.05, 0.05, 0.05, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    lit_grid(e, &s, -hw, -hh, hw, hh, -20.0, 12, 10, n_up, NULL, 0);
    lit_off(e);
    check(e, "spot lights: cutoff 30 exponent 4, cutoff 60 exponent 0");
}

/* the specular term with the half vector: a dome of normals under a
 * directional light, shininess 16, the infinite viewer on the left half
 * and the local viewer (the eye at the origin) on the right */
static void s_light_specular(struct gls *e)
{
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, -0.2, 0.3, 1.0, 0.0);
    m4(s.l[0].dif, 0.3, 0.3, 0.4, 1);
    m4(s.l[0].spc, 1.0, 0.9, 0.7, 1);
    m4(s.mspc, 0.8, 0.8, 0.8, 1);
    m4(s.mdif, 0.5, 0.5, 0.5, 1);
    s.shin = 16;
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    lit_grid(e, &s, -hw, -hh, -1.0, hh, -20.0, 6, 8, n_bump, NULL, 0);
    s.local = 1;
    e->gl.LightModeli(GL_LIGHT_MODEL_LOCAL_VIEWER, 1);
    lit_grid(e, &s, 1.0, -hh, hw, hh, -20.0, 6, 8, n_bump, NULL, 0);
    lit_off(e);
    check(e, "specular: half vector, shininess 16, infinite and local viewer");
}

/* GL_NORMALIZE: a modelview that scales x by 2 and y by 0.5 bends and
 * lengthens the normals; off (left) the normals keep the length the
 * matrix gives them, N.L above 1 lighting more (not clamped at 1), on
 * (right) unit normals */
static void s_light_normalize(struct gls *e)
{
    static const double nrm[4][3] = { { 0, 0, 2 }, { 0.5, 0, 0.5 }, { 0, 0.5, 0.5 }, { 0.3, -0.2, 0.9 } };
    struct mlit s;
    int k, side, cw = (e->w - 4) / 8, ch = e->h - 4;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0.0, 0.0, 1.0, 0.0);
    m4(s.l[0].dif, 0.3, 0.25, 0.2, 1);
    m4(s.lm_amb, 0, 0, 0, 1);
    m4(s.mdif, 1, 1, 1, 1);
    s.mv[0] = 2.0;
    s.mv[5] = 0.5;
    clear_to(e, 0, 0, 0, 255);
    for (side = 0; side < 2; side++) {
        s.normalize = side;
        mlit_apply(e, &s);
        for (k = 0; k < 4; k++) {
            /* object x0..x1 is window 2 x0 .. 2 x1 under the scaling */
            double wx0 = 2 + (side * 4 + k) * cw - e->w * 0.5, wy0 = 2 - e->h * 0.5;
            lit_quad_mv(e, &s, wx0 / 2.0, wy0 / 0.5, (wx0 + cw - 1) / 2.0, (wy0 + ch) / 0.5, -20.0, nrm[k]);
        }
    }
    lit_off(e);
    check(e, "GL_NORMALIZE off and on under a scaling modelview, N.L above 1");
}

/* GL_EXT_rescale_normal (GL 1.2 2.10.3): the normals times 1 / the length
 * of the inverse modelview's third row. Left: a modelview that scales
 * every axis by 2 halves the normals, rescaling makes them unit again
 * (cells 0..3 off: N.L halved, 4..7 on). Right: under a scale of (2, 0.5,
 * 0.5) the normal (x, y, z) becomes (x / 2, 2 y, 2 z) and, rescaled by
 * the factor 1/2, (x / 4, y, z): neither as transformed nor of unit
 * length, as GL_NORMALIZE would make it */
static void s_light_rescale(struct gls *e)
{
    static const double nrm[4][3] = { { 0, 0, 1 }, { 0.6, 0, 0.8 }, { 0, 0.6, 0.8 }, { 0.48, -0.6, 0.64 } };
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    int k, side, cw = (e->w - 4) / 16, ch = e->h - 4;
    g->Enable(GL_RESCALE_NORMAL_EXT);
    if (g->GetError() != GL_NO_ERROR) {
        note(e, "GL_EXT_rescale_normal is neither reported (caps.c) nor pending under GL_OPT_EXT_TEST: not run");
        return;
    }
    say(e, g->IsEnabled(GL_RESCALE_NORMAL_EXT) == GL_TRUE, "glIsEnabled(GL_RESCALE_NORMAL_EXT)", "after glEnable");
    g->Disable(GL_RESCALE_NORMAL_EXT);
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0.3, 0.2, 1.0, 0.0);
    m4(s.l[0].dif, 0.9, 0.75, 0.6, 1);
    m4(s.lm_amb, 0, 0, 0, 1);
    m4(s.mdif, 1, 1, 1, 1);
    clear_to(e, 0, 0, 0, 255);
    for (side = 0; side < 4; side++) {
        double sx = 2.0, sy = side < 2 ? 2.0 : 0.5, sz = side < 2 ? 2.0 : 0.5;
        s.mv[0] = sx; s.mv[5] = sy; s.mv[10] = sz;
        s.normalize = (side & 1) ? 2 : 0;
        mlit_apply(e, &s);
        for (k = 0; k < 4; k++) {
            double wx0 = 2 + (side * 4 + k) * cw - e->w * 0.5, wy0 = 2 - e->h * 0.5;
            lit_quad_mv(e, &s, wx0 / sx, wy0 / sy, (wx0 + cw - 1) / sx, (wy0 + ch) / sy, -20.0 / sz, nrm[k]);
        }
        g->Disable(GL_RESCALE_NORMAL_EXT);
    }
    lit_off(e);
    check(e, "GL_RESCALE_NORMAL_EXT off and on under a uniform scale of 2 and under a scale of (2, 0.5, 0.5)");
}

/* eight lights at once, every type, colours apart (GL_MAX_LIGHTS) */
static void s_light_eight(struct gls *e)
{
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    int i;
    lit_ortho(e);
    mlit_init(&s);
    for (i = 0; i < 8; i++) {
        struct mlight *l = &s.l[i];
        l->on = 1;
        m4(l->dif, (i & 1) * 0.12 + 0.02, ((i >> 1) & 1) * 0.12 + 0.02, ((i >> 2) & 1) * 0.12 + 0.02, 1);
        m4(l->amb, 0.01 * i, 0.0, 0.01 * (7 - i), 1);
        if (i % 3 == 0) {               /* directional */
            m4(l->pos, 0.1 * i - 0.3, 0.2 - 0.05 * i, 1.0, 0.0);
        } else {                        /* point, or a spot of cutoff 60 */
            m4(l->pos, hw * (0.25 * (i % 4) - 0.4), hh * (0.2 * (i % 3) - 0.2), -10.0, 1.0);
            l->att[1] = 0.01;
            if (i % 3 == 2) {
                l->dir[0] = 0.1; l->dir[1] = -0.1; l->dir[2] = -1;
                l->cutoff = 60; l->cos_cutoff = 0.5;
                l->exponent = 1;
            }
        }
    }
    m4(s.mdif, 1, 1, 1, 1);
    m4(s.lm_amb, 0.05, 0.05, 0.05, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    lit_grid(e, &s, -hw, -hh, hw, hh, -20.0, 8, 6, n_bump, NULL, 0);
    lit_off(e);
    {
        GLint n = 0;
        e->gl.GetIntegerv(GL_MAX_LIGHTS, &n);
        if (e->gl.GetError() != GL_NO_ERROR) note(e, "GL_MAX_LIGHTS not reported yet (caps.c pending)");
        else say(e, n >= 8, "GL_MAX_LIGHTS", "%d", n);
    }
    check(e, "eight lights at once");
}

/* the point lights' grid through glDrawElements with a normal array of
 * floats, then of bytes (table 2.6), and colours from a colour array
 * through GL_COLOR_MATERIAL's default (ambient and diffuse) */
static void grid_col(int i, GLubyte *b)
{
    b[0] = (GLubyte)(64 + (i * 37) % 192);
    b[1] = (GLubyte)(255 - (i * 23) % 160);
    b[2] = (GLubyte)(32 + (i * 11) % 200);
    b[3] = 255;
}

static void s_light_arrays(struct gls *e)
{
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    int a;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, -hw * 0.2, hh * 0.1, -6.0, 1.0);
    m4(s.l[0].dif, 0.9, 0.9, 0.9, 1);
    s.l[0].att[1] = 0.015;
    s.l[1].on = 1;
    m4(s.l[1].pos, 0.4, -0.3, 1.0, 0.0);
    m4(s.l[1].dif, 0.3, 0.2, 0.1, 1);
    s.cm = 1;
    s.cm_mode = GL_AMBIENT_AND_DIFFUSE;
    for (a = 1; a <= 2; a++) {
        clear_to(e, 0, 0, 0, 255);
        mlit_apply(e, &s);
        lit_grid(e, &s, -hw, -hh, hw, hh, -20.0, 8, 6, n_bump, grid_col, a);
        lit_off(e);
        e->gl.Disable(GL_COLOR_MATERIAL);
        check(e, a == 1 ? "glDrawElements with normals as floats, colour material" :
                          "glDrawElements with normals as bytes (table 2.6), colour material");
    }
}

/* a light given under a rotation and a translation stays where it was
 * given (2.13.2: eye coordinates at glLight), whatever the modelview later */
static void s_light_position(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    GLfloat f[4];
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    /* given as (0, 10, -10, 1) under Translate(5, -4, 0) Rotate(90 about z):
     * (x, y) -> (-y, x) then + (5, -4): eye (-5, -4, -10) */
    m4(s.l[0].pos, -5.0, -4.0, -10.0, 1.0);
    m4(s.l[0].dif, 0.8, 0.8, 0.3, 1);
    s.l[0].att[2] = 0.002;
    /* a directional one given as (1, 0, 1, 0) under the same matrix: (0, 1, 1, 0) */
    s.l[1].on = 1;
    m4(s.l[1].pos, 0.0, 1.0, 1.0, 0.0);
    m4(s.l[1].dif, 0.0, 0.3, 0.6, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    g->LoadIdentity();
    g->Translatef(5.0f, -4.0f, 0.0f);
    g->Rotatef(90.0f, 0.0f, 0.0f, 1.0f);
    f[0] = 0; f[1] = 10; f[2] = -10; f[3] = 1;
    g->Lightfv(GL_LIGHT0, GL_POSITION, f);
    f[0] = 1; f[1] = 0; f[2] = 1; f[3] = 0;
    g->Lightfv(GL_LIGHT0 + 1, GL_POSITION, f);
    g->LoadIdentity();
    g->Rotatef(-30.0f, 1.0f, 0.0f, 0.0f);      /* the drawing's modelview: no effect on the lights */
    g->LoadIdentity();
    lit_grid(e, &s, -hw, -hh, hw, hh, -20.0, 8, 6, n_up, NULL, 0);
    lit_off(e);
    check(e, "lights given under a modelview stay in eye coordinates");
}

/* GL_COLOR_MATERIAL's five modes, a column each, the vertex colours
 * varying over the grid; a point light, a directional one, specular */
static void s_material_colour(struct gls *e)
{
    static const GLenum modes[5] = { GL_AMBIENT_AND_DIFFUSE, GL_DIFFUSE, GL_AMBIENT, GL_EMISSION, GL_SPECULAR };
    struct mlit s;
    double hh = e->h * 0.5 - 1, cw = (e->w - 2) / 5.0;
    int m;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0.0, 0.0, -5.0, 1.0);
    m4(s.l[0].dif, 0.7, 0.7, 0.7, 1);
    m4(s.l[0].amb, 0.3, 0.3, 0.3, 1);
    m4(s.l[0].spc, 0.6, 0.6, 0.6, 1);
    s.l[0].att[1] = 0.02;
    s.l[1].on = 1;
    m4(s.l[1].pos, 0.5, 0.5, 1.0, 0.0);
    m4(s.l[1].dif, 0.2, 0.1, 0.3, 1);
    m4(s.mspc, 0.3, 0.3, 0.3, 1);
    m4(s.mdif, 0.4, 0.5, 0.6, 1);
    m4(s.mamb, 0.3, 0.2, 0.1, 1);
    m4(s.memi, 0.05, 0.05, 0.1, 1);
    s.shin = 8;
    s.cm = 1;
    clear_to(e, 0, 0, 0, 255);
    for (m = 0; m < 5; m++) {
        double x0 = 1 + m * cw - e->w * 0.5;
        s.cm_mode = modes[m];
        mlit_apply(e, &s);
        lit_grid(e, &s, x0, -hh, x0 + cw - 1, hh, -20.0, 2, 6, n_bump, grid_col, 0);
    }
    lit_off(e);
    e->gl.Disable(GL_COLOR_MATERIAL);
    check(e, "GL_COLOR_MATERIAL: AMBIENT_AND_DIFFUSE, DIFFUSE, AMBIENT, EMISSION, SPECULAR");
}

/* no light: emission + material ambient x the light model's ambient, for
 * six materials; and a light that is enabled but black */
static void s_material_emission(struct gls *e)
{
    struct mlit s;
    int k, cw = (e->w - 2) / 3, ch = (e->h - 2) / 2;
    lit_ortho(e);
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 6; k++) {
        double x0 = 1 + (k % 3) * cw - e->w * 0.5, y0 = 1 + (k / 3) * ch - e->h * 0.5, n[3] = { 0, 0, 1 };
        mlit_init(&s);
        m4(s.memi, 0.1 * k, 0.5 - 0.05 * k, 0.2, 1);
        m4(s.mamb, 0.9 - 0.1 * k, 0.3, 0.1 * k, 1);
        m4(s.lm_amb, 0.4, 0.6, 0.5, 1);
        if (k == 5) s.l[3].on = 1;      /* black: nothing */
        mlit_apply(e, &s);
        lit_quad(e, &s, x0, y0, x0 + cw - 1, y0 + ch - 1, -20.0, n);
    }
    lit_off(e);
    check(e, "emission and the global ambient, no light");
}

/* the shininess: 0 (where N.L > 0 the whole specular colour, also where
 * N.H < 0), 1, 8 and 128, a quarter each */
static void s_material_shininess(struct gls *e)
{
    static const int shin[4] = { 0, 1, 8, 128 };
    struct mlit s;
    double hh = e->h * 0.5 - 1, cw = (e->w - 2) / 4.0;
    int k;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0.3, 0.1, 1.0, 0.0);
    m4(s.l[0].dif, 0.2, 0.2, 0.2, 1);
    m4(s.l[0].spc, 0.9, 0.8, 0.6, 1);
    m4(s.mspc, 1, 1, 1, 1);
    m4(s.mdif, 0.6, 0.6, 0.6, 1);
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 4; k++) {
        double x0 = 1 + k * cw - e->w * 0.5;
        s.shin = shin[k];
        mlit_apply(e, &s);
        lit_grid(e, &s, x0, -hh, x0 + cw - 1, hh, -20.0, 3, 6, n_bump, NULL, 0);
    }
    lit_off(e);
    check(e, "shininess 0, 1, 8, 128");
}

/* the lit alpha is the diffuse material's (the vertex colour's with the
 * colour material on): blended over a grey background */
static void s_material_alpha(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1, bg[4] = { 128 / 255.0, 128 / 255.0, 128 / 255.0, 1 };
    double n[3] = { 0, 0, 1 }, p[3] = { 0, 0, -20 }, c[4] = { 1, 1, 1, 1 }, o[4], blend[4];
    int k;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0, 0, 1, 0);
    m4(s.l[0].dif, 0.8, 0.8, 0.8, 1);
    m4(s.mdif, 1.0, 0.25, 0.0, 0.25);
    clear_to(e, 128, 128, 128, 255);
    mlit_apply(e, &s);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->Normal3f(0, 0, 1);
    g->Begin(GL_QUADS);
    g->Vertex3f((GLfloat)-hw, (GLfloat)-hh, -20.0f);
    g->Vertex3f(-1.0f, (GLfloat)-hh, -20.0f);
    g->Vertex3f(-1.0f, (GLfloat)hh, -20.0f);
    g->Vertex3f((GLfloat)-hw, (GLfloat)hh, -20.0f);
    g->End();
    m_lit(&s, p, n, c, o);
    for (k = 0; k < 3; k++) blend[k] = o[k] * o[3] + bg[k] * (1 - o[3]);
    blend[3] = o[3] * o[3] + 1 * (1 - o[3]);
    m_rect_how(e, -hw + e->w * 0.5, -hh + e->h * 0.5, -1.0 + e->w * 0.5, hh + e->h * 0.5, blend, 2);
    /* the colour material: the vertex colour's alpha 0.75 */
    s.cm = 1;
    s.cm_mode = GL_DIFFUSE;
    g->ColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
    g->Enable(GL_COLOR_MATERIAL);
    g->Color4ub(64, 255, 128, 192);
    g->Begin(GL_QUADS);
    g->Vertex3f(1.0f, (GLfloat)-hh, -20.0f);
    g->Vertex3f((GLfloat)hw, (GLfloat)-hh, -20.0f);
    g->Vertex3f((GLfloat)hw, (GLfloat)hh, -20.0f);
    g->Vertex3f(1.0f, (GLfloat)hh, -20.0f);
    g->End();
    c[0] = 64 / 255.0; c[1] = 1; c[2] = 128 / 255.0; c[3] = 192 / 255.0;
    m_lit(&s, p, n, c, o);
    for (k = 0; k < 3; k++) blend[k] = o[k] * o[3] + bg[k] * (1 - o[3]);
    blend[3] = o[3] * o[3] + 1 * (1 - o[3]);
    m_rect_how(e, 1.0 + e->w * 0.5, -hh + e->h * 0.5, hw + e->w * 0.5, hh + e->h * 0.5, blend, 2);
    g->Disable(GL_BLEND);
    g->Disable(GL_COLOR_MATERIAL);
    lit_off(e);
    check(e, "the lit alpha: the diffuse material's, the vertex colour's with the colour material");
}

/* the colour material's tracking (2.13.3): the diffuse follows glColor
 * while on, keeps the last colour when it goes off; glMaterial does not
 * change a tracked component */
static void s_material_track(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct mlit s;
    double n[3] = { 0, 0, 1 }, hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    GLfloat f[4], got[4];
    int ok;
    lit_ortho(e);
    mlit_init(&s);
    s.l[0].on = 1;
    m4(s.l[0].pos, 0, 0, 1, 0);
    m4(s.l[0].dif, 1, 1, 1, 1);
    m4(s.lm_amb, 0, 0, 0, 1);
    clear_to(e, 0, 0, 0, 255);
    mlit_apply(e, &s);
    g->ColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
    g->Enable(GL_COLOR_MATERIAL);
    g->Color4ub(255, 128, 64, 255);
    f[0] = 0; f[1] = 1; f[2] = 0; f[3] = 1;
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, f);    /* tracked: no effect */
    g->Color4ub(32, 96, 255, 255);
    g->GetMaterialfv(GL_FRONT, GL_DIFFUSE, got);
    ok = got[0] > 0.12f && got[0] < 0.13f && got[2] == 1.0f;
    say(e, ok, "glGetMaterial while tracking", "%d %d %d", (int)(got[0] * 255), (int)(got[1] * 255), (int)(got[2] * 255));
    g->Disable(GL_COLOR_MATERIAL);                         /* the material keeps (32, 96, 255) */
    g->Color4ub(255, 255, 255, 255);
    m4(s.mdif, 32 / 255.0, 96 / 255.0, 1.0, 1);
    lit_quad(e, &s, -hw, -hh, -1.0, hh, -20.0, n);
    f[0] = 1; f[1] = 0.5f; f[2] = 0; f[3] = 1;
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, f);    /* not tracked any more */
    m4(s.mdif, 1, 0.5, 0, 1);
    lit_quad(e, &s, 1.0, -hh, hw, hh, -20.0, n);
    lit_off(e);
    check(e, "the colour material keeps the last colour when it goes off");
}

/* ------------------------------------------------------------ texgen, texmat, cube (G21) */

/* A 4 x 4 texture of sixteen colours apart, GL_NEAREST, GL_REPEAT, under
 * GL_REPLACE: a pixel's colour names the texel GL picked. Texel (i, j) is
 * (pal[i], pal[j], pal[5 - (i + j) % 4], 255) */
static void tg_colour(int i, int j, double *c)
{
    c[0] = pal[i] / 255.0;
    c[1] = pal[j] / 255.0;
    c[2] = pal[5 - (i + j) % 4] / 255.0;
    c[3] = 1.0;
}

static void tg_tex(struct gls *e, GLuint name)
{
    static GLubyte px[4 * 4 * 4];
    const struct gls_gl *g = &e->gl;
    int i, j, k;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double c[4];
            tg_colour(i, j, c);
            for (k = 0; k < 4; k++) px[(j * 4 + i) * 4 + k] = (GLubyte)(c[k] * 255.0 + 0.5);
        }
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
}

static double m_floor(double v)
{
    double f = (double)(long)v;
    return f > v ? f - 1 : f;
}

/* the texel GL_NEAREST and GL_REPEAT pick at (s, t) of a 4 x 4 texture
 * into c; 0 when (s, t) lies within 0.05 texel of a texel's edge (the
 * card's coordinates and the model's may fall either way) */
static int m_tg_texel(double s, double t, double *c)
{
    double fs = s * 4 - m_floor(s * 4), ft = t * 4 - m_floor(t * 4);
    int i = ((int)m_floor(s * 4) % 4 + 4) % 4, j = ((int)m_floor(t * 4) % 4 + 4) % 4;
    if (fs < 0.05 || fs > 0.95 || ft < 0.05 || ft > 0.95) return 0;
    tg_colour(i, j, c);
    return 1;
}

/* 2 x 2 cube map faces of 24 colours apart: face f's texel (i, j) is
 * (pal[f], pal[2 j + i], 255, 255) */
static void cube_colour(int f, int i, int j, double *c)
{
    c[0] = pal[f] / 255.0;
    c[1] = pal[2 * j + i] / 255.0;
    c[2] = 1.0;
    c[3] = 1.0;
}

static int cube_given(struct gls *e)
{
    GLint b = -1;
    e->gl.GetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP_ARB, &b);
    if (e->gl.GetError() != GL_NO_ERROR || b < 0) {
        say(e, 0, "GL_ARB_texture_cube_map", "not given (caps.c: neither reported nor pending)");
        return 0;
    }
    return 1;
}

/* a cube map of 2 x 2 faces (GL_NEAREST, no mipmaps) bound to `name` and enabled */
static void cube_tex(struct gls *e, GLuint name)
{
    static GLubyte px[6][2 * 2 * 4];
    const struct gls_gl *g = &e->gl;
    int f, i, j, k;
    for (f = 0; f < 6; f++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                double c[4];
                cube_colour(f, i, j, c);
                for (k = 0; k < 4; k++) px[f][(j * 2 + i) * 4 + k] = (GLubyte)(c[k] * 255.0 + 0.5);
            }
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, name);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (f = 0; f < 6; f++)
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      px[f]);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_CUBE_MAP_ARB);
}

/* ARB_texture_cube_map 3.8.6: the face of direction r (major axis; ties
 * excluded by the margin) and (s, t) in it; the face's texel of a 2 x 2
 * face into c. 0 when the direction lies within 0.03 of a tie of axes or
 * of a texel's edge (s or t at 0.5) */
static int m_cube(const double *r, double *c)
{
    double ax = r[0] < 0 ? -r[0] : r[0], ay = r[1] < 0 ? -r[1] : r[1], az = r[2] < 0 ? -r[2] : r[2];
    double sc, tc, ma, s, t, second;
    int f;
    if (ax >= ay && ax >= az) {
        ma = ax; f = r[0] > 0 ? 0 : 1;
        sc = r[0] > 0 ? -r[2] : r[2];
        tc = -r[1];
        second = ay > az ? ay : az;
    } else if (ay >= az) {
        ma = ay; f = r[1] > 0 ? 2 : 3;
        sc = r[0];
        tc = r[1] > 0 ? r[2] : -r[2];
        second = ax > az ? ax : az;
    } else {
        ma = az; f = r[2] > 0 ? 4 : 5;
        sc = r[2] > 0 ? r[0] : -r[0];
        tc = -r[1];
        second = ax > ay ? ax : ay;
    }
    if (ma - second < 0.03 * ma) return 0;
    s = (sc / ma + 1) / 2;
    t = (tc / ma + 1) / 2;
    if ((s > 0.47 && s < 0.53) || (t > 0.47 && t < 0.53)) return 0;
    cube_colour(f, s < 0.5 ? 0 : 1, t < 0.5 ? 0 : 1, c);
    return 1;
}

/* A triangle (window coordinates; w = 1 under an orthographic
 * projection, so its outputs interpolate linearly in the window) with
 * each vertex's texture coordinates (s, t, r, q): every pixel inside gets
 * the texel of its interpolated coordinates, through s/q, t/q into the 4
 * x 4 texture (cube 0) or through the direction (s, t, r) into the cube
 * map (cube 1); pixels near the edges and texel boundaries not judged */
static void m_tri_tex(struct gls *e, const double (*p)[2], const double (*tc)[4], int cube)
{
    double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    struct mv v[3];
    int x, y, k;
    if (area == 0) return;
    for (k = 0; k < 3; k++) {
        v[k].x = p[k][0];
        v[k].y = p[k][1];
        v[k].z = 0;
        v[k].w = 1;
    }
    m_tri_dc(e, &v[0], &v[1], &v[2]);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double px = x + 0.5, py = y + 0.5, l[3], o[4], c[4];
            l[0] = ((p[1][0] - px) * (p[2][1] - py) - (p[2][0] - px) * (p[1][1] - py)) / area;
            l[1] = ((p[2][0] - px) * (p[0][1] - py) - (p[0][0] - px) * (p[2][1] - py)) / area;
            l[2] = 1 - l[0] - l[1];
            if (l[0] < 0.02 || l[1] < 0.02 || l[2] < 0.02) continue;      /* edges: m_tri_dc's */
            if (ms_n > 1) {             /* forced FSAA: a pixel whose samples reach past an edge stays unjudged */
                int q, out = 0;
                for (q = 0; q < ms_n; q++) {
                    double qx = x + ms_off[q][0], qy = y + ms_off[q][1], a, b;
                    a = ((p[1][0] - qx) * (p[2][1] - qy) - (p[2][0] - qx) * (p[1][1] - qy)) / area;
                    b = ((p[2][0] - qx) * (p[0][1] - qy) - (p[0][0] - qx) * (p[2][1] - qy)) / area;
                    if (a < 0.02 || b < 0.02 || 1 - a - b < 0.02) out = 1;
                }
                if (out) continue;
            }
            for (k = 0; k < 4; k++) o[k] = l[0] * tc[0][k] + l[1] * tc[1][k] + l[2] * tc[2][k];
            if (cube ? m_cube(o, c) : m_tg_texel(o[0] / o[3], o[1] / o[3], c)) m_set(e, x, y, c, 1);
        }
}

/* a quad over window x0..x1, y0..y1 as two triangles, drawn at object
 * coordinates window - (ox, oy) (reset's projection: window = eye
 * coordinates; the modelview a translation by (ox, oy)), the corners'
 * coordinates given from given_at (object x, y; NULL: none, the current
 * ones); its model samples at model_at (window x, y: what generation and
 * the texture matrix make of them) */
static void tg_quad_at(struct gls *e, double x0, double y0, double x1, double y1, double ox, double oy,
                       void (*given_at)(double x, double y, double *tc), void (*model_at)(double x, double y, double *tc),
                       int cube)
{
    const struct gls_gl *g = &e->gl;
    static const int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    double cp[4][2], ct[4][4];
    int k, t, q;
    cp[0][0] = x0; cp[0][1] = y0;
    cp[1][0] = x1; cp[1][1] = y0;
    cp[2][0] = x1; cp[2][1] = y1;
    cp[3][0] = x0; cp[3][1] = y1;
    for (k = 0; k < 4; k++) model_at(cp[k][0], cp[k][1], ct[k]);
    g->Begin(GL_QUADS);
    for (k = 0; k < 4; k++) {
        if (given_at) {
            double gt[4];
            given_at(cp[k][0] - ox, cp[k][1] - oy, gt);
            g->TexCoord4f((GLfloat)gt[0], (GLfloat)gt[1], (GLfloat)gt[2], (GLfloat)gt[3]);
        }
        g->Vertex2f((GLfloat)(cp[k][0] - ox), (GLfloat)(cp[k][1] - oy));
    }
    g->End();
    for (t = 0; t < 2; t++) {
        double p[3][2], c[3][4];
        for (q = 0; q < 3; q++) {
            p[q][0] = cp[tri[t][q]][0];
            p[q][1] = cp[tri[t][q]][1];
            for (k = 0; k < 4; k++) c[q][k] = ct[tri[t][q]][k];
        }
        m_tri_tex(e, (const double (*)[2])p, (const double (*)[4])c, cube);
    }
}

/* ------------------------------------------------------------ texgen */

static double tg_plane[4][4];           /* the planes of the coordinates under test (the model's) */
static void tc_planes(double x, double y, double *tc)
{
    int k;
    for (k = 0; k < 4; k++) tc[k] = tg_plane[k][0] * x + tg_plane[k][1] * y + tg_plane[k][3];
}

static void tg_planes(struct gls *e, GLenum mode, GLenum pname, int ncomp)
{
    static const GLenum coords[4] = { GL_S, GL_T, GL_R, GL_Q };
    int k, j;
    for (k = 0; k < ncomp; k++) {
        GLfloat f[4];
        for (j = 0; j < 4; j++) f[j] = (GLfloat)tg_plane[k][j];
        e->gl.TexGeni(coords[k], GL_TEXTURE_GEN_MODE, (GLint)mode);
        e->gl.TexGenfv(coords[k], pname, f);
        e->gl.Enable(GL_TEXTURE_GEN_S + (GLenum)k);
    }
}

static void tg_set(int k, double a, double b, double c, double d)
{
    tg_plane[k][0] = a; tg_plane[k][1] = b; tg_plane[k][2] = c; tg_plane[k][3] = d;
}

/* GL_OBJECT_LINEAR on s and t: a slanted plane each, the texture
 * repeating across the quad */
static void s_texgen_object(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 901);
    tg_set(0, 0.031, 0.007, 0, 0.11);
    tg_set(1, -0.006, 0.027, 0, 0.23);
    tg_set(2, 0, 0, 0, 0);
    tg_set(3, 0, 0, 0, 1);
    tg_planes(e, GL_OBJECT_LINEAR, GL_OBJECT_PLANE, 2);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, NULL, tc_planes, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "GL_OBJECT_LINEAR s and t");
}

/* GL_EYE_LINEAR: the planes given under Translate(5, 3, 0) Scale(2, 2, 1)
 * are p M^-1 (2.10.4); the quad drawn under Translate(-4, 2, 0): a pixel's
 * eye position is its window position (reset's projection), its
 * coordinate the kept plane there, whatever the drawing's modelview */
static void s_texgen_eye(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double given[2][4] = { { 0.05, 0.012, 0, 0.3 }, { -0.01, 0.06, 0, 0.1 } };
    int k;
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 902);
    g->Translatef(5.0f, 3.0f, 0.0f);
    g->Scalef(2.0f, 2.0f, 1.0f);
    for (k = 0; k < 2; k++) tg_set(k, given[k][0], given[k][1], given[k][2], given[k][3]);
    tg_planes(e, GL_EYE_LINEAR, GL_EYE_PLANE, 2);
    g->LoadIdentity();
    g->Translatef(-4.0f, 2.0f, 0.0f);
    /* the kept plane: p M^-1, M^-1 = Scale(0.5, 0.5, 1) Translate(-5, -3, 0):
     * (a, b, c, d) -> (a/2, b/2, c, d - 5a/2 - 3b/2), at the eye (= window) position */
    for (k = 0; k < 2; k++) {
        double a = given[k][0], b = given[k][1], d = given[k][3];
        tg_set(k, a / 2, b / 2, 0, d - 2.5 * a - 1.5 * b);
    }
    tg_set(2, 0, 0, 0, 0);
    tg_set(3, 0, 0, 0, 1);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, -4.0, 2.0, NULL, tc_planes, 0);
    g->LoadIdentity();
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_EYE_LINEAR planes given under one modelview, drawn under another");
}

/* projected: s, t and q each GL_OBJECT_LINEAR, q from 0.6 to 1.9 across
 * the quad: each pixel samples at s/q, t/q of its own (s, t, q) */
static void s_texgen_q(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 903);
    tg_set(0, 0.04, 0.01, 0, 0.1);
    tg_set(1, 0.005, 0.045, 0, 0.2);
    tg_set(2, 0, 0, 0, 0);
    tg_set(3, 1.3 / e->w, 0.0, 0, 0.6);
    tg_planes(e, GL_OBJECT_LINEAR, GL_OBJECT_PLANE, 4);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, NULL, tc_planes, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "GL_OBJECT_LINEAR q: s/q and t/q per pixel");
}

/* s generated, t as given (glTexCoord): a mixture per component */
static double tg_t_given[4];
static void tc_given_t(double x, double y, double *tc)
{
    tc[0] = 0.75;                       /* replaced by the generated s */
    tc[1] = tg_t_given[0] + tg_t_given[1] * x + tg_t_given[2] * y;
    tc[2] = 0;
    tc[3] = 1;
}

static void tc_mixed(double x, double y, double *tc)
{
    tc_planes(x, y, tc);
    tc[1] = tg_t_given[0] + tg_t_given[1] * x + tg_t_given[2] * y;   /* the given t (affine) */
}

static void s_texgen_mixed(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 904);
    tg_set(0, 0.035, -0.01, 0, 0.4);
    tg_set(1, 0, 0, 0, 0);
    tg_set(2, 0, 0, 0, 0);
    tg_set(3, 0, 0, 0, 1);
    tg_planes(e, GL_OBJECT_LINEAR, GL_OBJECT_PLANE, 1);
    tg_t_given[0] = 0.15; tg_t_given[1] = 0.012; tg_t_given[2] = 0.03;
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, tc_given_t, tc_mixed, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "s generated, t given");
}

/* GL_SPHERE_MAP over a grid of normals (a dome), lit_ortho's eye space:
 * per vertex r = u - 2 (n.u) n, (s, t) = r.xy / (2 |r + (0, 0, 1)|) + 0.5,
 * interpolated over each triangle */
static void s_texgen_sphere(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    int nx = 6, ny = 4, i, j, k;
    clear_to(e, 0, 0, 0, 255);
    lit_ortho(e);
    tg_tex(e, 905);
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
    g->Enable(GL_TEXTURE_GEN_S);
    g->Enable(GL_TEXTURE_GEN_T);
    for (j = 0; j < ny; j++)
        for (i = 0; i < nx; i++) {
            static const int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
            double cp[4][3], ct[4][4];
            int t, q;
            for (k = 0; k < 4; k++) {
                double n[3], u[3], r[3], m, d;
                cp[k][0] = -hw + 2 * hw * (i + (k == 1 || k == 2)) / nx;
                cp[k][1] = -hh + 2 * hh * (j + (k >= 2)) / ny;
                cp[k][2] = -20.0;
                n[0] = cp[k][0] / 40.0;
                n[1] = cp[k][1] / 30.0;
                n[2] = 1;
                m_unit3(n);
                u[0] = cp[k][0]; u[1] = cp[k][1]; u[2] = cp[k][2];
                m_unit3(u);
                d = m_dot3(n, u);
                for (q = 0; q < 3; q++) r[q] = u[q] - 2 * d * n[q];
                m = 2 * m_sqrt(r[0] * r[0] + r[1] * r[1] + (r[2] + 1) * (r[2] + 1));
                ct[k][0] = r[0] / m + 0.5;
                ct[k][1] = r[1] / m + 0.5;
                ct[k][2] = 0;
                ct[k][3] = 1;
            }
            g->Begin(GL_QUADS);
            for (k = 0; k < 4; k++) {
                double n[3];
                n[0] = cp[k][0] / 40.0; n[1] = cp[k][1] / 30.0; n[2] = 1;
                m_unit3(n);
                g->Normal3f((GLfloat)n[0], (GLfloat)n[1], (GLfloat)n[2]);
                g->Vertex3f((GLfloat)cp[k][0], (GLfloat)cp[k][1], (GLfloat)cp[k][2]);
            }
            g->End();
            for (t = 0; t < 2; t++) {
                double p[3][2], c[3][4];
                for (q = 0; q < 3; q++) {
                    p[q][0] = cp[tri[t][q]][0] + e->w * 0.5;
                    p[q][1] = cp[tri[t][q]][1] + e->h * 0.5;
                    for (k = 0; k < 4; k++) c[q][k] = ct[tri[t][q]][k];
                }
                m_tri_tex(e, (const double (*)[2])p, (const double (*)[4])c, 0);
            }
        }
    g->Disable(GL_TEXTURE_GEN_S);
    g->Disable(GL_TEXTURE_GEN_T);
    g->Disable(GL_TEXTURE_2D);
    check(e, "GL_SPHERE_MAP over a dome of normals");
}

/* ------------------------------------------------------------ texmat */

static double tm_m[16];                 /* the texture matrix (column-major) */
static double tm_given[3][3];           /* the given (s, t, q) as affine functions of x, y */
static void tc_matrix(double x, double y, double *tc)
{
    double a[4];
    int r;
    a[0] = tm_given[0][0] + tm_given[0][1] * x + tm_given[0][2] * y;
    a[1] = tm_given[1][0] + tm_given[1][1] * x + tm_given[1][2] * y;
    a[2] = 0;
    a[3] = tm_given[2][0] + tm_given[2][1] * x + tm_given[2][2] * y;
    for (r = 0; r < 4; r++) tc[r] = tm_m[r] * a[0] + tm_m[4 + r] * a[1] + tm_m[8 + r] * a[2] + tm_m[12 + r] * a[3];
}

/* the coordinates given at object (x, y): (s, t, 0, q) */
static void tc_given(double x, double y, double *tc)
{
    tc[0] = tm_given[0][0] + tm_given[0][1] * x + tm_given[0][2] * y;
    tc[1] = tm_given[1][0] + tm_given[1][1] * x + tm_given[1][2] * y;
    tc[2] = 0;
    tc[3] = tm_given[2][0] + tm_given[2][1] * x + tm_given[2][2] * y;
}

static void tm_load(struct gls *e)
{
    GLfloat f[16];
    int k;
    for (k = 0; k < 16; k++) f[k] = (GLfloat)tm_m[k];
    e->gl.MatrixMode(GL_TEXTURE);
    e->gl.LoadMatrixf(f);
    e->gl.MatrixMode(GL_MODELVIEW);
}

static void tm_given_set(double s0, double sx, double sy, double t0, double tx, double ty, double q0, double qx, double qy)
{
    tm_given[0][0] = s0; tm_given[0][1] = sx; tm_given[0][2] = sy;
    tm_given[1][0] = t0; tm_given[1][1] = tx; tm_given[1][2] = ty;
    tm_given[2][0] = q0; tm_given[2][1] = qx; tm_given[2][2] = qy;
}

/* an affine texture matrix (rotation, scale, translation) on the given (s, t) */
static void s_texmat_affine(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 911);
    mat_id(tm_m);
    tm_m[0] = 1.6; tm_m[1] = 0.5; tm_m[4] = -0.7; tm_m[5] = 1.4; tm_m[12] = 0.3; tm_m[13] = -0.45;
    tm_load(e);
    tm_given_set(0, 1.0 / e->w, 0, 0, 0, 1.0 / e->h, 1, 0, 0);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, tc_given, tc_matrix, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "an affine texture matrix");
}

/* a projective texture matrix (row 3 not (0, 0, 0, 1)): q per pixel */
static void s_texmat_projective(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 912);
    mat_id(tm_m);
    tm_m[0] = 1.5; tm_m[5] = 1.2; tm_m[12] = 0.1;
    tm_m[3] = 0.9; tm_m[7] = 0.2; tm_m[15] = 0.7;      /* q' = 0.9 s + 0.2 t + 0.7 q */
    tm_load(e);
    tm_given_set(0, 1.0 / e->w, 0, 0, 0, 1.0 / e->h, 1, 0, 0);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, tc_given, tc_matrix, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "a projective texture matrix: s/q, t/q per pixel");
}

/* glTexCoord4 with q from 0.5 to 2 at the corners, no matrix: the
 * projected texture's classic; each pixel s/q, t/q of its interpolated
 * (s, t, q), not the interpolation of s/q */
static void s_texmat_q(struct gls *e)
{
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 913);
    mat_id(tm_m);
    tm_given_set(0.1, 2.0 / e->w, 0.0, 0.2, 0.0, 1.5 / e->h, 0.5, 1.5 / e->w, 0.0);
    tg_quad_at(e, 1, 1, e->w - 1, e->h - 1, 0, 0, tc_given, tc_matrix, 0);
    e->gl.Disable(GL_TEXTURE_2D);
    check(e, "glTexCoord4 with q: projected per pixel");
}

/* the stack: a matrix pushed and popped is undone; unit 1's is its own
 * (the left half through unit 0's popped stack, the right half through a
 * matrix on unit 1 with unit 0 off) */
static void s_texmat_stack(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint depth = 0;
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 914);
    mat_id(tm_m);
    tm_m[0] = 2.0; tm_m[12] = 0.25;
    tm_load(e);
    g->MatrixMode(GL_TEXTURE);
    g->PushMatrix();
    g->Rotatef(33.0f, 0.0f, 0.0f, 1.0f);
    g->Scalef(3.0f, 3.0f, 1.0f);
    g->GetIntegerv(GL_TEXTURE_STACK_DEPTH, &depth);
    say(e, depth == 2, "GL_TEXTURE_STACK_DEPTH after a push", "%d", depth);
    g->PopMatrix();
    g->MatrixMode(GL_MODELVIEW);
    tm_given_set(0, 1.0 / e->w, 0, 0, 0, 1.0 / e->h, 1, 0, 0);
    tg_quad_at(e, 1, 1, e->w / 2 - 1, e->h - 1, 0, 0, tc_given, tc_matrix, 0);
    if (mtex_entries(e)) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        tg_tex(e, 915);
        mat_id(tm_m);
        tm_m[5] = -1.0; tm_m[13] = 0.6;
        tm_load(e);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
        g->Disable(GL_TEXTURE_2D);
        g->Begin(GL_QUADS);
        {
            double cx[4], cy[4];
            int k;
            cx[0] = e->w / 2 + 1; cy[0] = 1;
            cx[1] = e->w - 1; cy[1] = 1;
            cx[2] = e->w - 1; cy[2] = e->h - 1;
            cx[3] = e->w / 2 + 1; cy[3] = e->h - 1;
            for (k = 0; k < 4; k++) {
                e->ext.MultiTexCoord2fARB(GL_TEXTURE1_ARB, (GLfloat)(cx[k] / e->w), (GLfloat)(cy[k] / e->h));
                g->Vertex2f((GLfloat)cx[k], (GLfloat)cy[k]);
            }
        }
        g->End();
        {   /* its model: the same through tm_m */
            double p[2][3][2], c[2][3][4];
            int t, q;
            static const int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
            double cp[4][2];
            cp[0][0] = e->w / 2 + 1; cp[0][1] = 1;
            cp[1][0] = e->w - 1; cp[1][1] = 1;
            cp[2][0] = e->w - 1; cp[2][1] = e->h - 1;
            cp[3][0] = e->w / 2 + 1; cp[3][1] = e->h - 1;
            for (t = 0; t < 2; t++) {
                for (q = 0; q < 3; q++) {
                    p[t][q][0] = cp[tri[t][q]][0];
                    p[t][q][1] = cp[tri[t][q]][1];
                    tc_matrix(cp[tri[t][q]][0], cp[tri[t][q]][1], c[t][q]);
                }
                m_tri_tex(e, (const double (*)[2])p[t], (const double (*)[4])c[t], 0);
            }
        }
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->Disable(GL_TEXTURE_2D);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "the texture stack popped; unit 1's matrix its own");
}

/* a texture coordinate array of four components (q varying) through
 * glDrawArrays, under an affine texture matrix */
static void s_texmat_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat vp[4][2], tcv[4][4];
    double cp[4][2], ct[4][4];
    static const int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    int k, t, q;
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 916);
    mat_id(tm_m);
    tm_m[0] = 1.25; tm_m[13] = 0.15;
    tm_load(e);
    tm_given_set(0.05, 1.8 / e->w, 0.2 / e->h, 0.1, 0.1 / e->w, 1.4 / e->h, 0.6, 1.1 / e->w, 0.3 / e->h);
    cp[0][0] = 1; cp[0][1] = 1;
    cp[1][0] = e->w - 1; cp[1][1] = 1;
    cp[2][0] = e->w - 1; cp[2][1] = e->h - 1;
    cp[3][0] = 1; cp[3][1] = e->h - 1;
    for (k = 0; k < 4; k++) {
        double x = cp[k][0], y = cp[k][1];
        vp[k][0] = (GLfloat)x; vp[k][1] = (GLfloat)y;
        tcv[k][0] = (GLfloat)(tm_given[0][0] + tm_given[0][1] * x + tm_given[0][2] * y);
        tcv[k][1] = (GLfloat)(tm_given[1][0] + tm_given[1][1] * x + tm_given[1][2] * y);
        tcv[k][2] = 0.0f;
        tcv[k][3] = (GLfloat)(tm_given[2][0] + tm_given[2][1] * x + tm_given[2][2] * y);
        tc_matrix(x, y, ct[k]);
    }
    g->VertexPointer(2, GL_FLOAT, 0, vp);
    g->TexCoordPointer(4, GL_FLOAT, 0, tcv);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_TEXTURE_COORD_ARRAY);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_TEXTURE_COORD_ARRAY);
    for (t = 0; t < 2; t++) {
        double p[3][2], c[3][4];
        for (q = 0; q < 3; q++) {
            p[q][0] = cp[tri[t][q]][0];
            p[q][1] = cp[tri[t][q]][1];
            for (k = 0; k < 4; k++) c[q][k] = ct[tri[t][q]][k];
        }
        m_tri_tex(e, (const double (*)[2])p, (const double (*)[4])c, 0);
    }
    g->Disable(GL_TEXTURE_2D);
    check(e, "an array of (s, t, r, q) under a texture matrix");
}

/* ------------------------------------------------------------ cube */

/* every face and every texel of each by a quad of one direction each
 * (glTexCoord3f): the face the major axis picks, the texel its (sc, tc)
 * picks (ARB_texture_cube_map's table) */
static void s_cube_faces(struct gls *e)
{
    static const double sgn[2] = { -0.5, 0.5 };
    const struct gls_gl *g = &e->gl;
    int f, i, j, n = 0, cw = (e->w - 2) / 6, ch = (e->h - 2) / 4;
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    cube_tex(e, 921);
    for (f = 0; f < 6; f++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                double r[3], s = sgn[i], t = sgn[j], x0 = 1 + f * cw, y0 = 1 + (j * 2 + i) * ch, c[4];
                int ax = f / 2, pos = !(f & 1);
                /* the direction whose (s, t) in face f is (0.5 +- 0.25): invert the table */
                switch (f) {
                case 0: r[0] = 1; r[2] = -s; r[1] = -t; break;
                case 1: r[0] = -1; r[2] = s; r[1] = -t; break;
                case 2: r[1] = 1; r[0] = s; r[2] = t; break;
                case 3: r[1] = -1; r[0] = s; r[2] = -t; break;
                case 4: r[2] = 1; r[0] = s; r[1] = -t; break;
                default: r[2] = -1; r[0] = -s; r[1] = -t; break;
                }
                (void)ax; (void)pos;
                g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
                g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + cw - 1), (GLfloat)(y0 + ch - 1));
                if (m_cube(r, c)) m_rect(e, x0, y0, x0 + cw - 1, y0 + ch - 1, c);
                n++;
            }
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "24 directions: each face, each texel");
}

/* GL_NORMAL_MAP_ARB (s, t, r the eye-space normal) and
 * GL_REFLECTION_MAP_ARB (r = u - 2 (n.u) n) over a dome of normals, the
 * directions interpolated over each triangle (the major axis of the
 * interpolated vector picks the face) */
static void cube_gen(struct gls *e, GLenum mode)
{
    const struct gls_gl *g = &e->gl;
    double hw = e->w * 0.5 - 1, hh = e->h * 0.5 - 1;
    int nx = 6, ny = 4, i, j, k, q;
    lit_ortho(e);
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, (GLint)mode);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, (GLint)mode);
    g->TexGeni(GL_R, GL_TEXTURE_GEN_MODE, (GLint)mode);
    g->Enable(GL_TEXTURE_GEN_S);
    g->Enable(GL_TEXTURE_GEN_T);
    g->Enable(GL_TEXTURE_GEN_R);
    for (j = 0; j < ny; j++)
        for (i = 0; i < nx; i++) {
            static const int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
            double cp[4][3], cn[4][3], ct[4][4];
            int t;
            for (k = 0; k < 4; k++) {
                double u[3], d;
                cp[k][0] = -hw + 2 * hw * (i + (k == 1 || k == 2)) / nx;
                cp[k][1] = -hh + 2 * hh * (j + (k >= 2)) / ny;
                cp[k][2] = -10.0;
                cn[k][0] = cp[k][0] / 18.0;
                cn[k][1] = cp[k][1] / 14.0;
                cn[k][2] = 1;
                m_unit3(cn[k]);
                if (mode == GL_NORMAL_MAP_ARB) {
                    for (q = 0; q < 3; q++) ct[k][q] = cn[k][q];
                } else {
                    u[0] = cp[k][0]; u[1] = cp[k][1]; u[2] = cp[k][2];
                    m_unit3(u);
                    d = m_dot3(cn[k], u);
                    for (q = 0; q < 3; q++) ct[k][q] = u[q] - 2 * d * cn[k][q];
                }
                ct[k][3] = 1;
            }
            g->Begin(GL_QUADS);
            for (k = 0; k < 4; k++) {
                g->Normal3f((GLfloat)cn[k][0], (GLfloat)cn[k][1], (GLfloat)cn[k][2]);
                g->Vertex3f((GLfloat)cp[k][0], (GLfloat)cp[k][1], (GLfloat)cp[k][2]);
            }
            g->End();
            for (t = 0; t < 2; t++) {
                double p[3][2], c[3][4];
                for (q = 0; q < 3; q++) {
                    p[q][0] = cp[tri[t][q]][0] + e->w * 0.5;
                    p[q][1] = cp[tri[t][q]][1] + e->h * 0.5;
                    for (k = 0; k < 4; k++) c[q][k] = ct[tri[t][q]][k];
                }
                m_tri_tex(e, (const double (*)[2])p, (const double (*)[4])c, 1);
            }
        }
    g->Disable(GL_TEXTURE_GEN_S);
    g->Disable(GL_TEXTURE_GEN_T);
    g->Disable(GL_TEXTURE_GEN_R);
}

static void s_cube_normal(struct gls *e)
{
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    cube_tex(e, 922);
    cube_gen(e, GL_NORMAL_MAP_ARB);
    e->gl.Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "GL_NORMAL_MAP_ARB over a dome of normals");
}

static void s_cube_reflection(struct gls *e)
{
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    cube_tex(e, 923);
    cube_gen(e, GL_REFLECTION_MAP_ARB);
    e->gl.Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "GL_REFLECTION_MAP_ARB over a dome of normals");
}

/* the cube map's enable wins over GL_TEXTURE_2D; with it off the 2D
 * texture samples */
static void s_cube_precedence(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double r[3] = { 0.3, -0.2, 1.0 }, c[4];
    int half = e->w / 2;
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 924);
    cube_tex(e, 925);
    g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
    g->Rectf(1.0f, 1.0f, (GLfloat)(half - 1), (GLfloat)(e->h - 1));
    m_cube(r, c);
    m_rect(e, 1, 1, half - 1, e->h - 1, c);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->TexCoord3f(0.1f, 0.1f, 0.0f);    /* 2D: texel (0, 0) */
    g->Rectf((GLfloat)(half + 1), 1.0f, (GLfloat)(e->w - 1), (GLfloat)(e->h - 1));
    tg_colour(0, 0, c);
    m_rect(e, half + 1, 1, e->w - 1, e->h - 1, c);
    g->Disable(GL_TEXTURE_2D);
    check(e, "the cube map before 2D; 2D without it");
}

/* GL_TEXTURE_WRAP_R on a cube map (GL 1.2's parameter, taken with the
 * extension: Unreal Tournament 2003 sets it on its cube maps): no error,
 * answered, and the picture is the one without it */
static void s_cube_wrap_r(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double r[3] = { -0.4, 1.0, 0.25 }, c[4];
    GLfloat v = 0.0f;
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    cube_tex(e, 928);
    expect_error(e, GL_NO_ERROR, "before");
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, GL_CLAMP);
    expect_error(e, GL_NO_ERROR, "glTexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, GL_CLAMP)");
    g->GetTexParameterfv(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, &v);
    say(e, v == (GLfloat)GL_CLAMP, "GL_TEXTURE_WRAP_R of the cube map", "0x%x", (unsigned)v);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, GL_LINEAR);
    expect_error(e, GL_INVALID_ENUM, "GL_TEXTURE_WRAP_R, GL_LINEAR");
    g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
    g->Rectf(1.0f, 1.0f, (GLfloat)(e->w - 1), (GLfloat)(e->h - 1));
    m_cube(r, c);
    m_rect(e, 1, 1, e->w - 1, e->h - 1, c);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "a cube map sampled with GL_TEXTURE_WRAP_R set");
}

/* a cube map with a face of another size is not complete: the unit is as
 * if it were off (GL 1.1 3.8.9, the extension's cube completeness) and
 * the fragment keeps its colour; with2d: GL_TEXTURE_2D on too, and a
 * complete 2D texture bound (GL 1.3 3.8.10 and 3.8.15: the cube map is
 * the unit's texture, and it is not complete) */
static void cube_incomplete(struct gls *e, int with2d)
{
    const struct gls_gl *g = &e->gl;
    double r[3] = { 0.3, -0.2, 1.0 }, w[4] = { 128 / 255.0, 1, 64 / 255.0, 1 };
    if (!cube_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    tg_tex(e, 926);
    if (!with2d) g->Disable(GL_TEXTURE_2D);
    cube_tex(e, 927);
    {
        static const GLubyte one[4] = { 255, 0, 0, 255 };
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z_ARB, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->Color4ub(128, 255, 64, 255);
    g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
    g->Rectf(1.0f, 1.0f, (GLfloat)(e->w - 1), (GLfloat)(e->h - 1));
    m_rect(e, 1, 1, e->w - 1, e->h - 1, w);
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    g->Disable(GL_TEXTURE_2D);
    check(e, with2d ? "an incomplete cube map before a complete 2D texture: no texture" : "an incomplete cube map: no texture");
}

static void s_cube_incomplete(struct gls *e) { cube_incomplete(e, 0); }
static void s_cube_incomplete_2d(struct gls *e) { cube_incomplete(e, 1); }

/* GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB: a cube map of GL_CUBE_MAX (2048)
 * faces, each face's four corner texels and middle one given one colour
 * each (glTexSubImage2D into faces given without texels), each sampled
 * through a direction at its centre */
static void s_cube_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const int n = 2048;
    static const int at[5][2] = { { 0, 0 }, { 2047, 0 }, { 0, 2047 }, { 2047, 2047 }, { 1024, 1024 } };
    GLint max = 0;
    int f, k, cw = (e->w - 2) / 6, ch = (e->h - 2) / 5;
    if (!cube_given(e)) return;
    g->GetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB, &max);
    if (g->GetError() != GL_NO_ERROR) note(e, "GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB not reported yet (caps.c pending)");
    else say(e, max >= n, "GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB", "%d", max);
    clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 930);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (f = 0; f < 6; f++) {
        g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, 0, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        for (k = 0; k < 5; k++) {
            GLubyte px[4];
            px[0] = pal[f]; px[1] = pal[k]; px[2] = 255; px[3] = 255;
            g->TexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, 0, at[k][0], at[k][1], 1, 1, GL_RGBA,
                             GL_UNSIGNED_BYTE, px);
        }
    }
    {
        GLenum ge = g->GetError();
        if (ge != GL_NO_ERROR) {
            say(e, 0, "a cube map of 2048 x 2048 faces", "glGetError %x", ge);
            return;
        }
    }
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_CUBE_MAP_ARB);
    for (f = 0; f < 6; f++)
        for (k = 0; k < 5; k++) {
            /* the texel's centre (s, t) and the direction the table maps it from */
            double s = (at[k][0] + 0.5) / n, t = (at[k][1] + 0.5) / n, sc = 2 * s - 1, tc = 2 * t - 1, r[3], c[4];
            int x0 = 1 + f * cw, y0 = 1 + k * ch;
            switch (f) {
            case 0: r[0] = 1; r[2] = -sc; r[1] = -tc; break;
            case 1: r[0] = -1; r[2] = sc; r[1] = -tc; break;
            case 2: r[1] = 1; r[0] = sc; r[2] = tc; break;
            case 3: r[1] = -1; r[0] = sc; r[2] = -tc; break;
            case 4: r[2] = 1; r[0] = sc; r[1] = -tc; break;
            default: r[2] = -1; r[0] = -sc; r[1] = -tc; break;
            }
            g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
            g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)(x0 + cw - 1), (GLfloat)(y0 + ch - 1));
            c[0] = pal[f] / 255.0; c[1] = pal[k] / 255.0; c[2] = 1; c[3] = 1;
            m_rect(e, x0, y0, x0 + cw - 1, y0 + ch - 1, c);
        }
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "a cube map of 2048 x 2048 faces: corners and middles");
    {
        GLuint name = 930;
        g->DeleteTextures(1, &name);
    }
}

/* the colour of every texel of face f's level l in cube/mip-levels */
static void cube_mip_colour(int f, int l, double *c)
{
    c[0] = pal[f] / 255.0;
    c[1] = (l * 32) / 255.0;
    c[2] = (255 - l * 32) / 255.0;
    c[3] = 1.0;
}

/* A mipmapped cube map (faces of 128 x 128, all eight levels, each level
 * of each face one colour: cube_mip_colour) under
 * GL_NEAREST_MIPMAP_NEAREST, sampled on each face by a cell whose
 * direction moves by r of level 0's texels a pixel both ways (the major
 * axis at 1, so the face's s and t move linearly; GL 1.2 3.8.8 with
 * ARB_texture_cube_map 3.8.6: the level of detail log2(r) counts from the
 * base level and stops at the maximum level). Rows: r 2 and 4 (levels 1
 * and 2), a base level of 2 at r 8 (level 3), a maximum level of 1 at r 8
 * (level 1), base and maximum level 4 with one direction for the whole
 * cell (magnified: level 4) */
static void s_cube_mip(struct gls *e)
{
    static const struct { double r; int base, max; } row[5] = { { 2, 0, 1000 }, { 4, 0, 1000 }, { 8, 2, 1000 },
        { 8, 0, 1 }, { 0, 4, 4 } };
    static GLubyte px[128 * 128 * 4];
    const struct gls_gl *g = &e->gl;
    int f, l, k, i, cw = (e->w - 2) / 6, ch = (e->h - 2) / 5;
    if (!cube_given(e) || !texlod_given(e)) return;
    clear_to(e, 0, 0, 0, 255);
    g->BindTexture(GL_TEXTURE_CUBE_MAP_ARB, 931);
    for (f = 0; f < 6; f++)
        for (l = 0; l < 8; l++) {
            int n = 128 >> l;
            double c[4];
            cube_mip_colour(f, l, c);
            for (i = 0; i < n * n; i++)
                for (k = 0; k < 4; k++) px[i * 4 + k] = (GLubyte)(c[k] * 255.0 + 0.5);
            g->TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + (GLenum)f, l, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                          px);
        }
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_CUBE_MAP_ARB);
    expect_error(e, GL_NO_ERROR, "a cube map of six 128 x 128 chains");
    for (k = 0; k < 5; k++) {
        double lambda;
        int d;
        g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_BASE_LEVEL, row[k].base);
        g->TexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAX_LEVEL, row[k].max);
        /* the level GL_NEAREST_MIPMAP_NEAREST takes (c 0: lambda <= 0 magnifies the base level) */
        if (row[k].r > 0) {
            lambda = m_log2(row[k].r) - row[k].base;
            d = row[k].base + (lambda <= 0.5 ? 0 : (int)ffloor(lambda + 0.5));
        } else {
            d = row[k].base;
        }
        if (d > row[k].max) d = row[k].max;
        if (d > 7) d = 7;
        for (f = 0; f < 6; f++) {
            /* corners x0 .. x1, y0 .. y1; sc and tc of a corner its distance from the
             * cell's middle times r / 64 (128 texels over sc's 2) */
            double x0 = 1 + f * cw, y0 = 1 + k * ch, x1 = x0 + cw - 1, y1 = y0 + ch - 1, c[4];
            double mx = (x0 + x1) / 2, my = (y0 + y1) / 2, step = row[k].r / 64.0;
            static const int cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 };
            g->Begin(GL_QUADS);
            for (i = 0; i < 4; i++) {
                double x = cx[i] ? x1 : x0, y = cy[i] ? y1 : y0, sc = (x - mx) * step, tc = (y - my) * step, r[3];
                switch (f) {
                case 0: r[0] = 1; r[2] = -sc; r[1] = -tc; break;
                case 1: r[0] = -1; r[2] = sc; r[1] = -tc; break;
                case 2: r[1] = 1; r[0] = sc; r[2] = tc; break;
                case 3: r[1] = -1; r[0] = sc; r[2] = -tc; break;
                case 4: r[2] = 1; r[0] = sc; r[1] = -tc; break;
                default: r[2] = -1; r[0] = -sc; r[1] = -tc; break;
                }
                g->TexCoord3f((GLfloat)r[0], (GLfloat)r[1], (GLfloat)r[2]);
                g->Vertex2f((GLfloat)x, (GLfloat)y);
            }
            g->End();
            cube_mip_colour(f, d, c);
            m_rect(e, x0, y0, x1, y1, c);
        }
    }
    g->Disable(GL_TEXTURE_CUBE_MAP_ARB);
    check(e, "a mipmapped cube map: levels 1 and 2 by the footprint, a base level, a maximum level, base = maximum");
    {
        GLuint name = 931;
        g->DeleteTextures(1, &name);
    }
}

/* ------------------------------------------------------------ G11: forced FSAA */

/* Forced multisampling (docs/history/plans/opengl-plan.md G11; the driver
 * tab's fsaa, gls.ms): the application's GL is unchanged, the picture is drawn
 * at 2, 4 or 8 samples a pixel and resolved. The scenes judge the edges
 * against core/msaa.h's model as d3d8test's fsaa scenes do for Direct3D's
 * forced level (nv50_ms_tri_cover: the samples of each pixel inside a
 * triangle given in 1/16 pixel on the stored, top-down grid), so the two
 * APIs are held to one model; with one sample (no forcing) the same
 * scenes see binary edges by the centre rule. */
#define FS_ANY 0xffffffffu

static const unsigned char fs_bg[4] = { 32, 64, 96, 255 }, fs_fg[4] = { 224, 160, 32, 255 },
                           fs_rc[4] = { 64, 192, 64, 255 };

/* the scene's right triangle, GL window coordinates on the 1/16 grid: its
 * hypotenuse crosses the pixels at a slope of 33/40, so the edge pixels
 * see every count of samples */
static const double fs_tri[3][2] = { { 4.0625, 3.5 }, { 44.5625, 3.5 }, { 4.0625, 36.5 } };

/* samples of GL pixel (x, y) inside the triangle (*edge: one lies on it,
 * where the fill rule decides): the samples at gls.pos's positions
 * (ms_off), the pixel's centre with one sample. On a grid of 1/256 pixel,
 * exact for the triangle's 1/16 and every position measured or reported
 * so far (the card's 1/16, Mesa's eighths); core/msaa.h's
 * nv50_ms_tri_cover is the same rule at the card's positions */
static unsigned fs_cover(const struct gls *e, int x, int y, int *edge)
{
    s64 v[3][2];
    int k, s;
    unsigned n = 0;
    (void)e;
    *edge = 0;
    for (k = 0; k < 3; k++) {
        v[k][0] = (s32)(fs_tri[k][0] * 256.0 + 0.5);      /* through s32: no __fixdfdi in gltest */
        v[k][1] = (s32)(fs_tri[k][1] * 256.0 + 0.5);
    }
    for (s = 0; s < ms_n; s++) {
        s64 sx = (s64)(x * 256 + (s32)((ms_n > 1 ? ms_off[s][0] : 0.5) * 256.0 + 0.5));
        s64 sy = (s64)(y * 256 + (s32)((ms_n > 1 ? ms_off[s][1] : 0.5) * 256.0 + 0.5));
        s64 e0 = (v[1][0] - v[0][0]) * (sy - v[0][1]) - (v[1][1] - v[0][1]) * (sx - v[0][0]);
        s64 e1 = (v[2][0] - v[1][0]) * (sy - v[1][1]) - (v[2][1] - v[1][1]) * (sx - v[1][0]);
        s64 e2 = (v[0][0] - v[2][0]) * (sy - v[2][1]) - (v[0][1] - v[2][1]) * (sx - v[2][0]);
        int pos = e0 > 0 || e1 > 0 || e2 > 0, neg = e0 < 0 || e1 < 0 || e2 < 0;
        if (pos && neg) continue;       /* outside */
        if (e0 == 0 || e1 == 0 || e2 == 0) {
            *edge = 1;
            continue;
        }
        n++;
    }
    return n;
}

/* the stored value (as read back) of byte channel value v, and the
 * resolve's mean of k samples of f and n - k of b */
static int fs_mix(const struct gls *e, int ch, int b, int f, unsigned k)
{
    int qb = qdraw(b / 255.0, bits_of(e, ch)), qf = qdraw(f / 255.0, bits_of(e, ch));
    return (qb * (ms_n - (int)k) + qf * (int)k + ms_n / 2) / ms_n;
}

/* GL pixel (x, y) against the mix of `k` samples of f over b. A pixel
 * whose mix lies apart from both ends by more than twice the tolerance in
 * a channel counts in *apart, and in *aa if it is apart from both (an
 * antialiased edge, told from b and f) */
static int fs_judge(const struct gls *e, int x, int y, const unsigned char *b, const unsigned char *f, unsigned k,
                    int *aa, int *apart)
{
    const GLubyte *p = &got[(y * e->w + x) * 4];
    int c, ok = 1, near_b = 1, near_f = 1, far = 0;
    for (c = 0; c < 3; c++) {
        int bits = bits_of(e, c), t = bits < 8 ? 255 / ((1 << bits) - 1) + 2 : (ms_n >= 8 ? 3 : 2);
        int qb = qdraw(b[c] / 255.0, bits), qf = qdraw(f[c] / 255.0, bits);
        int want_c = fs_mix(e, c, b[c], f[c], k), d = (int)p[c] - want_c;
        int db = (int)p[c] - qb, df = (int)p[c] - qf;
        if (d < -t || d > t) ok = 0;
        if (db < -t || db > t) near_b = 0;
        if (df < -t || df > t) near_f = 0;
        if ((want_c - qb > 2 * t || qb - want_c > 2 * t) && (want_c - qf > 2 * t || qf - want_c > 2 * t)) far = 1;
    }
    if (k > 0 && k < (unsigned)ms_n && far) {
        (*apart)++;
        if (!near_b && !near_f) (*aa)++;
    }
    return ok;
}

/* the triangle in f (flat; blended over the background when `blend`),
 * the rectangle on pixel edges in fs_rc; the picture against the model */
static void fs_scene(struct gls *e, const unsigned char *f, int blend, const char *what)
{
    const struct gls_gl *g = &e->gl;
    unsigned char mixc[4];
    int x, y, k, bad = 0, judged = 0, aa = 0, partial = 0, bx = -1, by = -1, gotv = 0, wantv = 0;
    clear_to(e, fs_bg[0], fs_bg[1], fs_bg[2], fs_bg[3]);
    g->ShadeModel(GL_FLAT);
    if (blend) {                        /* f at alpha 1/2 over the background */
        g->Enable(GL_BLEND);
        g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        g->Color4ub(f[0], f[1], f[2], 128);
        for (k = 0; k < 3; k++) mixc[k] = (unsigned char)((fs_bg[k] * 127 + f[k] * 128 + 127) / 255);
        mixc[3] = 255;
    } else {
        g->Color4ub(f[0], f[1], f[2], 255);
        for (k = 0; k < 4; k++) mixc[k] = f[k];
    }
    g->Begin(GL_TRIANGLES);
    for (k = 0; k < 3; k++) vtx(e, fs_tri[k][0], fs_tri[k][1]);
    g->End();
    g->Disable(GL_BLEND);
    g->Color4ub(fs_rc[0], fs_rc[1], fs_rc[2], 255);
    g->Rectf(48.0f, 10.0f, 60.0f, 30.0f);   /* on pixel edges: every sample in or out at every level */
    read_all(e);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int edge, ok;
            unsigned n;
            if (x >= 48 && x < 60 && y >= 10 && y < 30) {
                ok = fs_judge(e, x, y, fs_bg, fs_rc, (unsigned)ms_n, &aa, &partial);
            } else {
                n = fs_cover(e, x, y, &edge);
                if (edge) continue;     /* the fill rule decides */
                ok = fs_judge(e, x, y, fs_bg, mixc, n, &aa, &partial);
            }
            judged++;
            if (!ok) {
                if (bad == 0) {
                    bx = x;
                    by = y;
                    gotv = got[(y * e->w + x) * 4] << 16 | got[(y * e->w + x) * 4 + 1] << 8 | got[(y * e->w + x) * 4 + 2];
                    n = fs_cover(e, x, y, &edge);
                    wantv = fs_mix(e, 0, fs_bg[0], mixc[0], n) << 16 | fs_mix(e, 1, fs_bg[1], mixc[1], n) << 8 |
                            fs_mix(e, 2, fs_bg[2], mixc[2], n);
                }
                bad++;
            }
        }
    say(e, bad == 0, what, "%d of %d pixels off the sample model at %dx (first %d,%d: %x, want %x)", bad, judged, ms_n,
        bx, by, gotv, wantv);
    if (ms_n > 1)
        say(e, aa == partial && partial > 0, "edges blended", "%d of %d pixels the samples cover in part (and whose mix "
            "is told from both colours) are blended", aa, partial);
    else
        say(e, aa == 0 && partial == 0, "edges binary (no forcing)", "%d blended", aa);
}

static void s_fsaa_edges(struct gls *e)
{
    fs_scene(e, fs_fg, 0, "a triangle's edges, a rectangle on pixel edges");
}

static void s_fsaa_blend(struct gls *e)
{
    fs_scene(e, fs_fg, 1, "blended at alpha 1/2");
}

/* the depth read-back under forced FSAA: the mean of the pixel's samples
 * (gl/fb.c), so a plane reads its depth at the pixel's centre as at 1x,
 * and a pixel a quad's edge crosses reads the covered samples' share of
 * the quad's depth and the rest of the clear depth */
#define FS_EDGE_X (20.0 + 9.0 / 32.0)  /* off the 1/16 grid: no sample on it */
static void s_fsaa_depth(struct gls *e)
{
    static GLfloat zb[GLS_MAX_W * GLS_MAX_H];
    const struct gls_gl *g = &e->gl;
    int x, y, s, k = 0, bad = 0, n = e->w * e->h, bx = 0, by = 0;
    double tol = 1e-5, z0 = 0.25, gotz = 0, wantz = 0;
    char d1[24], d2[24];
    if (!e->dbits) {
        note(e, "no depth buffer");
        return;
    }
    for (s = 0; s < ms_n; s++) if ((ms_n > 1 ? ms_off[s][0] : 0.5) < 9.0 / 32.0) k++;
    zs_projection(e);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_ALWAYS);
    g->Begin(GL_QUADS);                 /* window depth z0 left of the edge */
    g->Vertex3f(0.0f, 0.0f, (GLfloat)(2.0 * z0 - 1.0));
    g->Vertex3f((GLfloat)FS_EDGE_X, 0.0f, (GLfloat)(2.0 * z0 - 1.0));
    g->Vertex3f((GLfloat)FS_EDGE_X, (GLfloat)e->h, (GLfloat)(2.0 * z0 - 1.0));
    g->Vertex3f(0.0f, (GLfloat)e->h, (GLfloat)(2.0 * z0 - 1.0));
    g->End();
    /* a plane sloped in x and y right of x = 30: its depth at the centres */
    g->Begin(GL_QUADS);
    g->Vertex3f(30.0f, 0.0f, -0.6f);
    g->Vertex3f((GLfloat)e->w, 0.0f, 0.2f);
    g->Vertex3f((GLfloat)e->w, (GLfloat)e->h, 0.6f);
    g->Vertex3f(30.0f, (GLfloat)e->h, -0.2f);
    g->End();
    for (s = 0; s < n; s++) zb[s] = -7.0f;
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->ReadPixels(0, 0, e->w, e->h, GL_DEPTH_COMPONENT, GL_FLOAT, zb);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double want, d;
            if (x < 20) want = z0;
            else if (x == 20) want = (k * z0 + (ms_n - k) * 1.0) / ms_n;
            else if (x < 30) want = 1.0;
            else {                      /* bilinear over the quad = the plane z(x, y) at the centre */
                double u = (x + 0.5 - 30.0) / (e->w - 30.0), v = (y + 0.5) / e->h;
                double zo = -0.6 + u * 0.8 + v * 0.4;
                want = (zo + 1.0) / 2.0;
            }
            d = zb[y * e->w + x] - want;
            if (d < -tol || d > tol) {
                if (!bad) { bx = x; by = y; gotz = zb[y * e->w + x]; wantz = want; }
                bad++;
            }
        }
    say(e, bad == 0, "the mean of the samples", "%d of %d depths off (%d of %d samples left of the edge; first %d,%d: %s, "
        "want %s)", bad, n, k, ms_n, bx, by, dec7(d1, gotz), dec7(d2, wantz));
}

/* the stencil read-back under forced FSAA: the centremost sample's index
 * (the nearest the pixel's centre, the lowest-numbered of the nearest:
 * sample 0 at 2x and 4x, 3 at 8x) */
static void s_fsaa_stencil(struct gls *e)
{
    static GLubyte sb[GLS_MAX_W * GLS_MAX_H];
    const struct gls_gl *g = &e->gl;
    int x, y, s, cs = 0, bad = 0, n = e->w * e->h, want20, bx = 0, by = 0;
    double best = 9.0;
    if (!e->sbits) {
        note(e, "no stencil buffer");
        return;
    }
    for (s = 0; s < ms_n; s++) {
        double ox = ms_n > 1 ? ms_off[s][0] : 0.5, oy = ms_n > 1 ? ms_off[s][1] : 0.5;
        double d = (ox - 0.5) * (ox - 0.5) + (oy - 0.5) * (oy - 0.5);
        if (d < best - 1e-9) { best = d; cs = s; }
    }
    want20 = (ms_n > 1 ? ms_off[cs][0] : 0.5) < 9.0 / 32.0;
    g->ClearStencil(0);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_STENCIL_TEST);
    g->StencilFunc(GL_ALWAYS, 1, 0xff);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->Rectf(0.0f, 0.0f, (GLfloat)FS_EDGE_X, (GLfloat)e->h);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->Disable(GL_STENCIL_TEST);
    for (s = 0; s < n; s++) sb[s] = 0xcd;
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sb);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int want = x < 20 ? 1 : x == 20 ? want20 : 0;
            if (sb[y * e->w + x] != want) {
                if (!bad) { bx = x; by = y; }
                bad++;
            }
        }
    say(e, bad == 0, "the centremost sample", "%d of %d indices off (sample %d of %d, %s the edge in column 20; first %d,%d)",
        bad, n, cs, ms_n, want20 ? "left of" : "right of", bx, by);
}

const struct gls_scene gls_scenes[] = {
    { "basic", "fresh", s_fresh },      /* first: judged only on a new drawable */
    { "basic", "clear", s_clear },
    { "basic", "clear-scissor", s_clear_scissor },
    { "basic", "viewport", s_viewport },
    { "basic", "scissor", s_scissor },
    { "basic", "points", s_points },
    { "basic", "lines", s_lines },
    { "basic", "polygons", s_polygons },
    { "basic", "smooth", s_smooth },
    { "basic", "flat", s_flat },
    { "basic", "flat-clip", s_flat_clip },
    { "basic", "cull", s_cull },
    { "basic", "centres", s_centres },
    { "basic", "fill", s_fill },
    { "basic", "dither", s_dither },
    { "basic", "errors", s_errors },
    { "xform", "ortho", s_ortho },
    { "xform", "frustum", s_frustum },
    { "xform", "transforms", s_transforms },
    { "xform", "stacks", s_stacks },
    { "xform", "depth-range", s_depth_range },
    { "xform", "clip", s_clip },
    { "xform", "viewport-max", s_viewport_max },
    { "xform", "offset", s_offset },
    { "raster", "alpha", s_alpha },
    { "raster", "blend", s_blend },
    { "raster", "depth", s_depth },
    { "raster", "colormask", s_colormask },
    { "raster", "stencil", s_stencil },
    { "raster", "polymode", s_polymode },
    { "read", "full", s_read_full },
    { "read", "formats", s_read_formats },
    { "read", "clip", s_read_clip },
    { "read", "depth", s_read_depth },
    { "read", "stencil", s_read_stencil },
    { "lists", "undefined", s_lists_undefined },
    { "compat", "unit-numbers", s_compat_unit_numbers },
    { "tex", "formats", s_tex_formats },
    { "tex", "env", s_tex_env },
    { "tex", "filter", s_tex_filter },
    { "tex", "mipmap", s_tex_mipmap },
    { "tex", "wrap", s_tex_wrap },
    { "tex", "subimage", s_tex_subimage },
    { "tex", "stream", s_tex_stream },
    { "tex", "names", s_tex_names },
    { "tex", "incomplete", s_tex_incomplete },
    { "tex", "respec", s_tex_respec },
    { "tex", "max-size", s_tex_max },
    { "arrays", "draw-arrays", s_arr_draw },
    { "arrays", "elements", s_arr_elements },
    { "arrays", "formats", s_arr_formats },
    { "arrays", "array-element", s_arr_element },
    { "arrays", "interleaved", s_arr_interleaved },
    { "arrays", "current", s_arr_current },
    { "arrays", "texcoord", s_arr_texcoord },
    { "arrays", "range", s_arr_range },
    { "cva", "same", s_cva_same },
    { "cva", "after-lock", s_cva_after },
    { "cva", "respecify", s_cva_respecify },
    { "cva", "repoint", s_cva_repoint },
    { "cva", "errors", s_cva_errors },
    { "mtex", "units", s_mtex_units },
    { "mtex", "env", s_mtex_env },
    { "mtex", "unit1", s_mtex_unit1 },
    { "mtex", "arrays", s_mtex_arrays },
    { "mtex", "state", s_mtex_state },
    { "envadd", "add", s_envadd },
    { "clip", "six", s_clip_six },
    { "clip", "eye", s_clip_eye },
    { "clip", "depth", s_clip_depth },
    { "stencil", "shadow", s_st_shadow },
    { "stencil", "clear", s_st_clear },
    { "stencil", "mask", s_st_mask },
    { "bgra", "tex", s_bgra_tex },
    { "bgra", "read", s_bgra_read },
    { "fog", "modes", s_fog_modes },
    { "fog", "depth", s_fog_depth },
    { "fog", "across", s_fog_across },
    { "fog", "floor", s_fog_floor },
    { "fog", "units", s_fog_units },
    { "fog", "alpha", s_fog_alpha },
    { "fog", "state", s_fog_state },
    { "fogdist", "state", s_fogdist_state },
    { "fogdist", "radial", s_fogdist_radial },
    { "fogdist", "plane", s_fogdist_plane },
    { "aniso", "max", s_aniso_max },
    { "aniso", "state", s_aniso_state },
    { "aniso", "levels", s_aniso_levels },
    { "aniso", "forced", s_aniso_forced },
    { "combine", "functions", s_combine_functions },
    { "combine", "sources", s_combine_sources },
    { "combine", "units", s_combine_units },
    { "combine", "fog", s_combine_fog },
    { "combine", "state", s_combine_state },
    { "combine4", "add", s_combine4_add },
    { "combine4", "state", s_combine4_state },
    { "lodbias", "max", s_lodbias_max },
    { "lodbias", "levels", s_lodbias_levels },
    { "lodbias", "units", s_lodbias_units },
    { "lodbias", "state", s_lodbias_state },
    { "edge", "clamp", s_edge_clamp },
    { "texlod", "max-level", s_texlod_max_level },
    { "texlod", "base-level", s_texlod_base_level },
    { "texlod", "clamp", s_texlod_clamp },
    { "texlod", "state", s_texlod_state },
    { "light", "directional", s_light_directional },
    { "light", "point", s_light_point },
    { "light", "spot", s_light_spot },
    { "light", "specular", s_light_specular },
    { "light", "normalize", s_light_normalize },
    { "light", "rescale", s_light_rescale },
    { "light", "eight", s_light_eight },
    { "light", "arrays", s_light_arrays },
    { "light", "position", s_light_position },
    { "material", "colour", s_material_colour },
    { "material", "emission", s_material_emission },
    { "material", "shininess", s_material_shininess },
    { "material", "alpha", s_material_alpha },
    { "material", "track", s_material_track },
    { "texgen", "object", s_texgen_object },
    { "texgen", "eye", s_texgen_eye },
    { "texgen", "q", s_texgen_q },
    { "texgen", "mixed", s_texgen_mixed },
    { "texgen", "sphere", s_texgen_sphere },
    { "texmat", "affine", s_texmat_affine },
    { "texmat", "projective", s_texmat_projective },
    { "texmat", "q", s_texmat_q },
    { "texmat", "stack", s_texmat_stack },
    { "texmat", "arrays", s_texmat_arrays },
    { "cube", "faces", s_cube_faces },
    { "cube", "normal", s_cube_normal },
    { "cube", "reflection", s_cube_reflection },
    { "cube", "precedence", s_cube_precedence },
    { "cube", "wrap-r", s_cube_wrap_r },
    { "cube", "incomplete", s_cube_incomplete },
    { "cube", "incomplete-2d", s_cube_incomplete_2d },
    { "cube", "max-size", s_cube_max },
    { "cube", "mip-levels", s_cube_mip },
    { "swap", "interval", s_swap_interval },
    { "fsaa", "edges", s_fsaa_edges },
    { "fsaa", "blend", s_fsaa_blend },
    { "fsaa", "depth", s_fsaa_depth },
    { "fsaa", "stencil", s_fsaa_stencil },
    { NULL, NULL, NULL },
};

/* ------------------------------------------------------------ for the packages' scene files (scenes_int.h) */

GLubyte *const gls_got = got;
GLubyte *const gls_want = want;
unsigned char *const gls_care = care;
double (*const gls_ms_off)[2] = ms_off;
const unsigned char *const gls_pal = pal;

int gls_ms_n(void)
{
    return ms_n;
}

void gls_say(struct gls *e, int ok, const char *what, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsay(e, ok, what, fmt, ap);
    va_end(ap);
}

void gls_note(struct gls *e, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vnote(e, fmt, ap);
    va_end(ap);
}

void gls_info(struct gls *e, const char *name, const char *fmt, ...)
{
    char line[400];
    unsigned n = 0;
    const char *pre = "info ";
    va_list ap;
    while (*pre) put(line, sizeof line, &n, *pre++);
    while (*name) put(line, sizeof line, &n, *name++);
    put(line, sizeof line, &n, ':');
    put(line, sizeof line, &n, ' ');
    va_start(ap, fmt);
    vfmt(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    e->print(e->ctx, line);
}

int gls_check(struct gls *e, const char *what)
{
    return check(e, what);
}

void gls_expect_error(struct gls *e, GLenum wanted, const char *what)
{
    expect_error(e, wanted, what);
}

void gls_read_all(struct gls *e)
{
    read_all(e);
}

int gls_pixel_ok(const struct gls *e, int i)
{
    return pixel_ok(e, i);
}

int gls_qdraw(double c, int bits)
{
    return qdraw(c, bits);
}

int gls_expand(int q, int bits)
{
    return expand(q, bits);
}

int gls_bits_of(const struct gls *e, int ch)
{
    return bits_of(e, ch);
}

void gls_m_set(struct gls *e, int x, int y, const double c[4], int how)
{
    m_set(e, x, y, c, how);
}

void gls_m_dc(struct gls *e, int x, int y)
{
    m_dc(e, x, y);
}

void gls_m_cover(struct gls *e, int x, int y, const double *d, const double c[4], int how)
{
    m_cover(e, x, y, d, c, how);
}

void gls_m_fill(struct gls *e, const double c[4])
{
    m_fill(e, c);
}

void gls_m_rect(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    m_rect(e, x0, y0, x1, y1, c);
}

void gls_m_rect_exact(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    m_rect_exact(e, x0, y0, x1, y1, c);
}

void gls_m_tri(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c, const double *flat)
{
    m_tri(e, a, b, c, flat);
}

void gls_m_tri_dc(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c)
{
    m_tri_dc(e, a, b, c);
}

void gls_m_line(struct gls *e, double x0, double y0, double x1, double y1, const double *c)
{
    m_line(e, x0, y0, x1, y1, c);
}

void gls_project(const double *mvp, const double *vp, const double *v, struct mv *o)
{
    project(mvp, vp, v, o);
}

void gls_mat_mul(double *r, const double *a, const double *b)
{
    mat_mul(r, a, b);
}

void gls_mat_id(double *m)
{
    mat_id(m);
}

void gls_mat_ortho(double *m, double l, double r, double b, double t, double n, double f)
{
    mat_ortho(m, l, r, b, t, n, f);
}

void gls_colour_of(int i, double c[4], GLubyte b[4])
{
    colour_of(i, c, b);
}

void gls_clear_to(struct gls *e, int r, int g, int b, int a)
{
    clear_to(e, r, g, b, a);
}

void gls_vtx(struct gls *e, double x, double y)
{
    vtx(e, x, y);
}

void gls_col(struct gls *e, const GLubyte b[4])
{
    col(e, b);
}

struct mv gls_wv(double x, double y, const double *c)
{
    return wv(x, y, c);
}

unsigned gls_decompose(GLenum prim, unsigned n, unsigned tri[][3], unsigned *prov)
{
    return decompose(prim, n, tri, prov);
}

const char *gls_prim_name(GLenum p)
{
    return prim_name(p);
}

void gls_mt_init(struct mt *t, int w, int h, int base)
{
    mt_init(t, w, h, base);
}

void gls_mt_texel(const struct mt *t, int l, int i, int j, double o[4])
{
    mt_texel(t, l, i, j, o);
}

void gls_mt_level(const struct gls *e, const struct mt *t, int l, double s, double tt, GLenum f, double o[4])
{
    mt_level(e, t, l, s, tt, f, o);
}

void gls_mt_sample(const struct gls *e, const struct mt *t, double s, double tt, double lambda, double o[4])
{
    mt_sample(e, t, s, tt, lambda, o);
}

void gls_mt_pattern(struct mt *t, int w, int h, int seed)
{
    mt_pattern(t, w, h, seed);
}

void gls_m_env(GLenum mode, int base, const double *f, const double *t, const double *c, double *o)
{
    m_env(mode, base, f, t, c, o);
}

void gls_m_over(const struct gls *e, const double *c, const int *bg, double *o)
{
    m_over(e, c, bg, o);
}

void gls_tquad(struct gls *e, double x0, double y0, double x1, double y1, double s0, double t0, double s1,
               double t1)
{
    tquad(e, x0, y0, x1, y1, s0, t0, s1, t1);
}

void gls_m_tquad(struct gls *e, const struct mt *t, int x0, int y0, int x1, int y1, double s0, double t0,
                 double s1, double t1, double lambda, GLenum mode, const double *f, const double *cc, const int *blend_bg, int how)
{
    m_tquad(e, t, x0, y0, x1, y1, s0, t0, s1, t1, lambda, mode, f, cc, blend_bg, how);
}

void gls_tex_upload(struct gls *e, const struct mt *t, int l, GLint internal, GLenum fmt)
{
    tex_upload(e, t, l, internal, fmt);
}

void gls_tex_params(struct gls *e, const struct mt *t)
{
    tex_params(e, t);
}

double gls_zstep(const struct gls *e)
{
    return zstep(e);
}

void gls_zs_clear(struct gls *e, int x0, int y0, int x1, int y1, double z, int st, GLbitfield what)
{
    zs_clear(e, x0, y0, x1, y1, z, st, what);
}

void gls_zquad(struct gls *e, int x0, int y0, int x1, int y1, double z0, double z1)
{
    zquad(e, x0, y0, x1, y1, z0, z1);
}

void gls_zs_projection(struct gls *e)
{
    zs_projection(e);
}

void gls_mlit_init(struct mlit *s)
{
    mlit_init(s);
}

void gls_m_lit(const struct mlit *s, const double *p, const double *n, const double *col, double *out)
{
    m_lit(s, p, n, col, out);
}

void gls_mlit_apply(struct gls *e, const struct mlit *s)
{
    mlit_apply(e, s);
}

void gls_lit_ortho(struct gls *e)
{
    lit_ortho(e);
}

void gls_lit_window(const struct gls *e, const struct mlit *s, const double *p, struct mv *o)
{
    lit_window(e, s, p, o);
}

void gls_lit_quad(struct gls *e, const struct mlit *s, double x0, double y0, double x1, double y1, double z,
                  const double *n)
{
    lit_quad(e, s, x0, y0, x1, y1, z, n);
}

void gls_lit_off(struct gls *e)
{
    lit_off(e);
}

/* ------------------------------------------------------------ the run */

/* the scene tables: this file's, then each package's with its reset
 * (scenes_int.h) */
static const struct {
    const struct gls_scene *scenes;
    void (*reset)(struct gls *e);
} tables[] = {
    { gls_scenes, NULL },
    { gls_scenes_list, gls_reset_list },
    { gls_scenes_attrib, gls_reset_attrib },
    { gls_scenes_pixel, gls_reset_pixel },
    { gls_scenes_teximage, gls_reset_teximage },
    { gls_scenes_raster, gls_reset_raster },
    { gls_scenes_light, gls_reset_light },
    { gls_scenes_eval, gls_reset_eval },
    { gls_scenes_select, gls_reset_select },
    { gls_scenes_get, gls_reset_get },
    /* GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.7, 5) */
    { gls_scenes_pix12, gls_reset_pix12 },
    { gls_scenes_tex3d, gls_reset_tex3d },
    { gls_scenes_spec, gls_reset_spec },
    { gls_scenes_core12, gls_reset_core12 },
    { gls_scenes_core13, gls_reset_core13 },
    { gls_scenes_tex13, gls_reset_tex13 },
    /* S3TC (docs/history/plans/s3tc-plan.md 3.7, 5) */
    { gls_scenes_s3tc, gls_reset_s3tc },
    /* multisample pixel formats (docs/history/plans/msaa-plan.md 3.6, 5) */
    { gls_scenes_msaa, gls_reset_msaa },
    /* GL 1.4 (docs/history/plans/gl14-plan.md 3.7, 5) */
    { gls_scenes_blend14, gls_reset_blend14 },
    { gls_scenes_swrap, gls_reset_swrap },
    { gls_scenes_wpos, gls_reset_wpos },
    { gls_scenes_mdraw, gls_reset_mdraw },
    { gls_scenes_tex14, gls_reset_tex14 },
    { gls_scenes_point14, gls_reset_point14 },
    { gls_scenes_scolor, gls_reset_scolor },
    { gls_scenes_fogcoord, gls_reset_fogcoord },
    { gls_scenes_genmip, gls_reset_genmip },
    { gls_scenes_depthtex, gls_reset_depthtex },
    { gls_scenes_shadow, gls_reset_shadow },
    { gls_scenes_core14, gls_reset_core14 },
    { gls_scenes_tex4, gls_reset_tex4 },    /* WP9: four texture units */
    { gls_scenes_taa, gls_reset_taa },      /* transparency antialiasing */
    { gls_scenes_pal, gls_reset_pal },      /* 8-bit paletted textures (docs/history/plans/paletted.md S7, S8) */
};

static void pkg_resets(struct gls *e)
{
    unsigned t;
    for (t = 0; t < sizeof tables / sizeof tables[0]; t++)
        if (tables[t].reset) tables[t].reset(e);
}

static int selected(const struct gls_scene *s, const char *const *only, unsigned nonly)
{
    unsigned i;
    if (!nonly) return 1;
    for (i = 0; i < nonly; i++) {
        const char *o = only[i], *g = s->group;
        while (*g && *o == *g) o++, g++;
        if (*g) continue;
        if (!*o) return 1;              /* the group */
        if (*o == '/') {                /* group/name */
            const char *n = s->name;
            o++;
            while (*n && *o == *n) o++, n++;
            if (!*n && !*o) return 1;
        }
    }
    return 0;
}

/* the version a GL_VERSION string names, as gls.core takes it: 11, 12, 13
 * or 14 (a later one is 14: the scenes know no more) */
static int version_of(const GLubyte *s)
{
    int major, minor;
    if (!s || s[0] < '0' || s[0] > '9' || s[1] != '.' || s[2] < '0' || s[2] > '9') return 11;
    major = s[0] - '0';
    minor = s[2] - '0';
    if (major > 1 || minor >= 4) return 14;
    return minor == 3 ? 13 : minor == 2 ? 12 : 11;
}

/* is `name` a word of GL_EXTENSIONS (compared as it is walked: gltest has
 * no strlen) */
/* names joined by '|' (gettab.h's GT_ROWEXT of a name either of two rows
 * brings, as glext.in's column): any of them */
int gls_has_ext(struct gls *e, const char *name)
{
    const char *s = (const char *)e->gl.GetString(GL_EXTENSIONS), *n;
    unsigned i;
    if (!s || !name) return 0;
    for (n = name; *n; ) {
        const char *w = s;
        while (*w) {
            while (*w == ' ') w++;
            for (i = 0; w[i] && w[i] != ' ' && n[i] && n[i] != '|' && w[i] == n[i]; i++) {
            }
            if ((!w[i] || w[i] == ' ') && (!n[i] || n[i] == '|') && i) return 1;
            while (*w && *w != ' ') w++;
        }
        while (*n && *n != '|') n++;
        if (*n == '|') n++;
    }
    return 0;
}

int gls_core(struct gls *e, int v)
{
    if (v <= e->core) return 1;
    note(e, "not offered: GL %d.%d is not in force (%d.%d)", v / 10, v % 10, e->core / 10, e->core % 10);
    return 0;
}

unsigned gls_run(struct gls *e, const char *const *only, unsigned nonly)
{
    unsigned i, t, before = e->fails;
    GLint bits;
    if (!e->core) e->core = version_of(e->gl.GetString(GL_VERSION));
    e->gl.GetIntegerv(GL_RED_BITS, &bits); e->rbits = bits;
    e->gl.GetIntegerv(GL_GREEN_BITS, &bits); e->gbits = bits;
    e->gl.GetIntegerv(GL_BLUE_BITS, &bits); e->bbits = bits;
    e->gl.GetIntegerv(GL_ALPHA_BITS, &bits); e->abits = bits;
    e->gl.GetIntegerv(GL_DEPTH_BITS, &bits); e->dbits = bits;
    e->gl.GetIntegerv(GL_STENCIL_BITS, &bits); e->sbits = bits;
    ms_n = e->ms > 1 ? (int)nv50_ms_level((u32)e->ms) : 1;
    {
        int given = 0;                          /* the caller's positions (gls.pos), else the card's */
        for (i = 0; i < (unsigned)ms_n; i++) given |= e->pos[i][0] != 0.0 || e->pos[i][1] != 0.0;
        for (i = 0; i < (unsigned)ms_n && !given; i++) {  /* core/msaa.c: 1/16 pixel from the stored pixel's top left */
            u32 x16 = 8, y16 = 8;
            nv50_ms_sample_pos((u32)ms_n, i, &x16, &y16, NULL, NULL);
            e->pos[i][0] = x16 / 16.0;
            e->pos[i][1] = 1.0 - y16 / 16.0;    /* GL's y runs up, the stored rows down */
        }
        for (i = 0; i < (unsigned)ms_n; i++) {
            ms_off[i][0] = e->pos[i][0];
            ms_off[i][1] = e->pos[i][1];
        }
    }
    for (t = 0; t < sizeof tables / sizeof tables[0]; t++)   /* every table, every scene in it */
    for (i = 0; tables[t].scenes[i].group; i++) {
        const struct gls_scene *s = &tables[t].scenes[i];
        unsigned n = 0;
        const char *p;
        int k;
        if (!selected(s, only, nonly)) continue;
        for (p = s->group; *p && n < sizeof cur_name - 2; p++) cur_name[n++] = *p;
        cur_name[n++] = '/';
        for (p = s->name; *p && n < sizeof cur_name - 1; p++) cur_name[n++] = *p;
        cur_name[n] = 0;
        for (k = 0; k < MAXPX; k++) care[k] = split[k] = 0;
        reset(e);
        s->run(e);
        e->ran++;
        e->gl.Finish();
        {
            GLenum err = e->gl.GetError();
            if (err != GL_NO_ERROR) say(e, 0, "left a GL error", "%x", err);
            while (e->gl.GetError() != GL_NO_ERROR) { }
        }
    }
    return e->fails - before;
}
