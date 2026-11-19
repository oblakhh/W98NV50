/* SPDX-License-Identifier: MIT */
/*
 * scenes.h - the GL conformance scenes (docs/history/plans/opengl-plan.md
 * section 6), shared by the card runner (tools/linux/gl-gpu, G1) and the guest
 * test (tools/win98/gltest, G2).
 *
 * A scene is written against the GL API only: it draws a small picture,
 * reads it back with glReadPixels and compares it with a picture it
 * computes itself from GL's rules (a model rasteriser with GL's pixel
 * centres, window coordinates with the origin at the lower left, colours
 * quantised as the drawable stores them). Pixels whose centre lies within
 * 0.05 pixel of an edge are not judged, except in the scenes that are
 * about edges (basic/centres, basic/fill). The GL entry points come
 * through `proc` (gl-gpu: gl/'s own table; gltest: OPENGL32.DLL), so the
 * file needs no OS and no C runtime beyond what the caller links.
 *
 * Output: one line a check, "ok   <group>/<name> (<config>): ..." or
 * "FAIL <group>/<name> (<config>): ...", through `print`; the caller adds
 * its prefix ("gl-gpu: ") and the last line (testing.md 3.1).
 */
#ifndef NV50_GL_SCENES_H
#define NV50_GL_SCENES_H

#include "glapi.h"
#include "gen/gl_entries.h"

#define GLS_MAX_W 128
#define GLS_MAX_H 128

/* the entries the scenes call */
struct gls_gl {
    gl_pfn_Begin Begin;
    gl_pfn_End End;
    gl_pfn_Vertex2f Vertex2f;
    gl_pfn_Vertex3f Vertex3f;
    gl_pfn_Vertex4f Vertex4f;
    gl_pfn_Color4ub Color4ub;
    gl_pfn_Color4f Color4f;
    gl_pfn_Color3f Color3f;
    gl_pfn_Rectf Rectf;
    gl_pfn_Enable Enable;
    gl_pfn_Disable Disable;
    gl_pfn_IsEnabled IsEnabled;
    gl_pfn_ClearColor ClearColor;
    gl_pfn_ClearDepth ClearDepth;
    gl_pfn_ClearStencil ClearStencil;
    gl_pfn_Clear Clear;
    gl_pfn_Viewport Viewport;
    gl_pfn_DepthRange DepthRange;
    gl_pfn_Scissor Scissor;
    gl_pfn_ShadeModel ShadeModel;
    gl_pfn_FrontFace FrontFace;
    gl_pfn_CullFace CullFace;
    gl_pfn_PolygonMode PolygonMode;
    gl_pfn_PolygonOffset PolygonOffset;
    gl_pfn_AlphaFunc AlphaFunc;
    gl_pfn_BlendFunc BlendFunc;
    gl_pfn_DepthFunc DepthFunc;
    gl_pfn_DepthMask DepthMask;
    gl_pfn_ColorMask ColorMask;
    gl_pfn_StencilFunc StencilFunc;
    gl_pfn_StencilOp StencilOp;
    gl_pfn_StencilMask StencilMask;
    gl_pfn_LineWidth LineWidth;
    gl_pfn_PointSize PointSize;
    gl_pfn_PixelStorei PixelStorei;
    gl_pfn_ReadPixels ReadPixels;
    gl_pfn_GetError GetError;
    gl_pfn_GetIntegerv GetIntegerv;
    gl_pfn_GetFloatv GetFloatv;
    gl_pfn_GetString GetString;
    gl_pfn_MatrixMode MatrixMode;
    gl_pfn_LoadIdentity LoadIdentity;
    gl_pfn_LoadMatrixf LoadMatrixf;
    gl_pfn_MultMatrixf MultMatrixf;
    gl_pfn_PushMatrix PushMatrix;
    gl_pfn_PopMatrix PopMatrix;
    gl_pfn_Translatef Translatef;
    gl_pfn_Rotatef Rotatef;
    gl_pfn_Scalef Scalef;
    gl_pfn_Ortho Ortho;
    gl_pfn_Frustum Frustum;
    gl_pfn_Finish Finish;
    /* textures (G5) */
    gl_pfn_GenTextures GenTextures;
    gl_pfn_BindTexture BindTexture;
    gl_pfn_DeleteTextures DeleteTextures;
    gl_pfn_IsTexture IsTexture;
    gl_pfn_TexImage2D TexImage2D;
    gl_pfn_TexSubImage2D TexSubImage2D;
    gl_pfn_TexParameteri TexParameteri;
    gl_pfn_TexParameterfv TexParameterfv;
    gl_pfn_TexEnvi TexEnvi;
    gl_pfn_TexEnvfv TexEnvfv;
    gl_pfn_TexCoord2f TexCoord2f;
    /* vertex arrays, clip planes (G8) */
    gl_pfn_VertexPointer VertexPointer;
    gl_pfn_ColorPointer ColorPointer;
    gl_pfn_TexCoordPointer TexCoordPointer;
    gl_pfn_NormalPointer NormalPointer;
    gl_pfn_EnableClientState EnableClientState;
    gl_pfn_DisableClientState DisableClientState;
    gl_pfn_DrawArrays DrawArrays;
    gl_pfn_DrawElements DrawElements;
    gl_pfn_ArrayElement ArrayElement;
    gl_pfn_InterleavedArrays InterleavedArrays;
    gl_pfn_GetPointerv GetPointerv;
    gl_pfn_ClipPlane ClipPlane;
    gl_pfn_GetClipPlane GetClipPlane;
    gl_pfn_GetBooleanv GetBooleanv;
    gl_pfn_TexCoord4f TexCoord4f;
    gl_pfn_Color3ub Color3ub;
    /* display lists as far as undefined ones go (G9) */
    gl_pfn_CallList CallList;
    gl_pfn_CallLists CallLists;
    gl_pfn_IsList IsList;
    gl_pfn_DeleteLists DeleteLists;
    /* fog, hints, anisotropy (G10) */
    gl_pfn_Fogf Fogf;
    gl_pfn_Fogfv Fogfv;
    gl_pfn_Fogi Fogi;
    gl_pfn_Hint Hint;
    gl_pfn_TexParameterf TexParameterf;
    gl_pfn_GetTexParameterfv GetTexParameterfv;
    /* the combine environment, the LOD bias (G18) */
    gl_pfn_TexEnvf TexEnvf;
    gl_pfn_GetTexEnvfv GetTexEnvfv;
    gl_pfn_GetTexEnviv GetTexEnviv;
    /* lighting (G21) */
    gl_pfn_Lightfv Lightfv;
    gl_pfn_Lightf Lightf;
    gl_pfn_LightModelfv LightModelfv;
    gl_pfn_LightModeli LightModeli;
    gl_pfn_Materialfv Materialfv;
    gl_pfn_Materialf Materialf;
    gl_pfn_ColorMaterial ColorMaterial;
    gl_pfn_Normal3f Normal3f;
    gl_pfn_GetMaterialfv GetMaterialfv;
    /* coordinate generation, the texture matrix, cube maps (G21) */
    gl_pfn_TexGeni TexGeni;
    gl_pfn_TexGenfv TexGenfv;
    gl_pfn_TexCoord3f TexCoord3f;
};

/* Extension entries, from wglGetProcAddress / gl_drv_get_proc: NULL while
 * the driver does not give them (caps.c: reported, or pending under
 * GL_OPT_EXT_TEST, gl-gpu). A scene that needs one says FAIL when it
 * is missing. */
struct gls_ext {
    gl_pfn_ActiveTextureARB ActiveTextureARB;
    gl_pfn_ClientActiveTextureARB ClientActiveTextureARB;
    gl_pfn_MultiTexCoord2fARB MultiTexCoord2fARB;
    gl_pfn_MultiTexCoord2fvARB MultiTexCoord2fvARB;
    gl_pfn_LockArraysEXT LockArraysEXT;
    gl_pfn_UnlockArraysEXT UnlockArraysEXT;
    gl_pfn_DrawRangeElements DrawRangeElements;
    gl_pfn_DrawRangeElementsEXT DrawRangeElementsEXT;
};

struct gls {
    struct gls_gl gl;
    struct gls_ext ext;             /* gls_bind_ext */
    int w, h;                       /* the drawable, at most GLS_MAX_W x GLS_MAX_H */
    const char *config;             /* printed with every line ("67x53 bgra8 d24s8") */
    void (*print)(void *ctx, const char *line);
    void *ctx;
    unsigned checks, fails;
    /* set by gls_begin from glGetIntegerv: the drawable's bits */
    int rbits, gbits, bbits, abits, dbits, sbits;
    /* the driver runs with GL_CLAMP to GL 1.1's letter (gl32's GlClampSpec,
     * gl_os GL_OPT_CLAMP_SPEC): the tex scenes' model blends the border
     * colour in at GL_CLAMP's edges; 0: GL_CLAMP is clamp-to-edge (the
     * plan's D3) */
    int clamp_spec;
    /* WGL_EXT_swap_control's functions as the driver hands them out by name
     * (gl-gpu: gl_drv_get_proc; gltest: wglGetProcAddress), NULL when it
     * does not: swap/interval. Set by the caller before gls_run. */
    int (GLAPIENTRY *SwapIntervalEXT)(int interval);
    int (GLAPIENTRY *GetSwapIntervalEXT)(void);
    /* the driver forces anisotropic filtering of at least this on linear
     * minification (the tab's aniso: gl32 through SETTINGS_GET; gl-gpu's
     * forced configuration); 0: the application's choice. aniso's models
     * take it (G10) */
    int aniso_force;
    /* the samples a pixel the driver forces on the drawable (G11: the tab's
     * fsaa, gl32 through SETTINGS_GET; gl-gpu's forced configurations); 0
     * or 1: none. The models then cover each sample at core/msaa.h's
     * positions and compare a pixel with the mean of its samples (the
     * resolve), and the fsaa group judges the edges against
     * nv50_ms_tri_cover */
    int ms;
    /* scenes gls_run has run on this gls (its drawable) so far: basic/fresh
     * judges only as the first (G10) */
    unsigned ran;
};

/* the entry points by name ("glBegin"); 0, or the number not found */
int gls_bind(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx);
/* the extension entries by name (the context must be current: wgl's
 * GetProcAddress); the number not found, which is no failure by itself */
int gls_bind_ext(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx);

struct gls_scene {
    const char *group, *name;
    void (*run)(struct gls *e);
};
extern const struct gls_scene gls_scenes[];

/* runs the scenes of the named groups ("basic", "xform", "raster", "read",
 * "tex", "swap", G8's "arrays", "cva", "mtex", "envadd", "clip",
 * "stencil", "bgra", G9's "lists" and "compat" (what a game needs
 * beyond GL: Quake III's unit numbers as glMultiTexCoordARB targets),
 * G10's "fog", "fogdist", "aniso", G18's "combine", "combine4",
 * "lodbias", "texlod", "edge", G21's "light", "material", "texgen",
 * "texmat", "cube", and G11's "fsaa" (forced multisampling: edges,
 * depth and stencil read-backs);
 * a "group/name" runs one scene; none: all), each from GL's initial state as
 * far as the scenes use it. Returns the failures of this run. */
unsigned gls_run(struct gls *e, const char *const *only, unsigned nonly);

#endif /* NV50_GL_SCENES_H */
