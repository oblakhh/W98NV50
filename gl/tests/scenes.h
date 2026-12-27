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
 * its prefix ("gl-gpu: ") and the last line (docs/testing.md 3.1).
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
    /* the rest of GL 1.1's entries, in the table's order (docs/history/plans/gl11-plan.md
     * 3.4: the packages' scenes call any entry without changing this file) */
    gl_pfn_NewList NewList;
    gl_pfn_EndList EndList;
    gl_pfn_GenLists GenLists;
    gl_pfn_ListBase ListBase;
    gl_pfn_Bitmap Bitmap;
    gl_pfn_Color3b Color3b;
    gl_pfn_Color3bv Color3bv;
    gl_pfn_Color3d Color3d;
    gl_pfn_Color3dv Color3dv;
    gl_pfn_Color3fv Color3fv;
    gl_pfn_Color3i Color3i;
    gl_pfn_Color3iv Color3iv;
    gl_pfn_Color3s Color3s;
    gl_pfn_Color3sv Color3sv;
    gl_pfn_Color3ubv Color3ubv;
    gl_pfn_Color3ui Color3ui;
    gl_pfn_Color3uiv Color3uiv;
    gl_pfn_Color3us Color3us;
    gl_pfn_Color3usv Color3usv;
    gl_pfn_Color4b Color4b;
    gl_pfn_Color4bv Color4bv;
    gl_pfn_Color4d Color4d;
    gl_pfn_Color4dv Color4dv;
    gl_pfn_Color4fv Color4fv;
    gl_pfn_Color4i Color4i;
    gl_pfn_Color4iv Color4iv;
    gl_pfn_Color4s Color4s;
    gl_pfn_Color4sv Color4sv;
    gl_pfn_Color4ubv Color4ubv;
    gl_pfn_Color4ui Color4ui;
    gl_pfn_Color4uiv Color4uiv;
    gl_pfn_Color4us Color4us;
    gl_pfn_Color4usv Color4usv;
    gl_pfn_EdgeFlag EdgeFlag;
    gl_pfn_EdgeFlagv EdgeFlagv;
    gl_pfn_Indexd Indexd;
    gl_pfn_Indexdv Indexdv;
    gl_pfn_Indexf Indexf;
    gl_pfn_Indexfv Indexfv;
    gl_pfn_Indexi Indexi;
    gl_pfn_Indexiv Indexiv;
    gl_pfn_Indexs Indexs;
    gl_pfn_Indexsv Indexsv;
    gl_pfn_Normal3b Normal3b;
    gl_pfn_Normal3bv Normal3bv;
    gl_pfn_Normal3d Normal3d;
    gl_pfn_Normal3dv Normal3dv;
    gl_pfn_Normal3fv Normal3fv;
    gl_pfn_Normal3i Normal3i;
    gl_pfn_Normal3iv Normal3iv;
    gl_pfn_Normal3s Normal3s;
    gl_pfn_Normal3sv Normal3sv;
    gl_pfn_RasterPos2d RasterPos2d;
    gl_pfn_RasterPos2dv RasterPos2dv;
    gl_pfn_RasterPos2f RasterPos2f;
    gl_pfn_RasterPos2fv RasterPos2fv;
    gl_pfn_RasterPos2i RasterPos2i;
    gl_pfn_RasterPos2iv RasterPos2iv;
    gl_pfn_RasterPos2s RasterPos2s;
    gl_pfn_RasterPos2sv RasterPos2sv;
    gl_pfn_RasterPos3d RasterPos3d;
    gl_pfn_RasterPos3dv RasterPos3dv;
    gl_pfn_RasterPos3f RasterPos3f;
    gl_pfn_RasterPos3fv RasterPos3fv;
    gl_pfn_RasterPos3i RasterPos3i;
    gl_pfn_RasterPos3iv RasterPos3iv;
    gl_pfn_RasterPos3s RasterPos3s;
    gl_pfn_RasterPos3sv RasterPos3sv;
    gl_pfn_RasterPos4d RasterPos4d;
    gl_pfn_RasterPos4dv RasterPos4dv;
    gl_pfn_RasterPos4f RasterPos4f;
    gl_pfn_RasterPos4fv RasterPos4fv;
    gl_pfn_RasterPos4i RasterPos4i;
    gl_pfn_RasterPos4iv RasterPos4iv;
    gl_pfn_RasterPos4s RasterPos4s;
    gl_pfn_RasterPos4sv RasterPos4sv;
    gl_pfn_Rectd Rectd;
    gl_pfn_Rectdv Rectdv;
    gl_pfn_Rectfv Rectfv;
    gl_pfn_Recti Recti;
    gl_pfn_Rectiv Rectiv;
    gl_pfn_Rects Rects;
    gl_pfn_Rectsv Rectsv;
    gl_pfn_TexCoord1d TexCoord1d;
    gl_pfn_TexCoord1dv TexCoord1dv;
    gl_pfn_TexCoord1f TexCoord1f;
    gl_pfn_TexCoord1fv TexCoord1fv;
    gl_pfn_TexCoord1i TexCoord1i;
    gl_pfn_TexCoord1iv TexCoord1iv;
    gl_pfn_TexCoord1s TexCoord1s;
    gl_pfn_TexCoord1sv TexCoord1sv;
    gl_pfn_TexCoord2d TexCoord2d;
    gl_pfn_TexCoord2dv TexCoord2dv;
    gl_pfn_TexCoord2fv TexCoord2fv;
    gl_pfn_TexCoord2i TexCoord2i;
    gl_pfn_TexCoord2iv TexCoord2iv;
    gl_pfn_TexCoord2s TexCoord2s;
    gl_pfn_TexCoord2sv TexCoord2sv;
    gl_pfn_TexCoord3d TexCoord3d;
    gl_pfn_TexCoord3dv TexCoord3dv;
    gl_pfn_TexCoord3fv TexCoord3fv;
    gl_pfn_TexCoord3i TexCoord3i;
    gl_pfn_TexCoord3iv TexCoord3iv;
    gl_pfn_TexCoord3s TexCoord3s;
    gl_pfn_TexCoord3sv TexCoord3sv;
    gl_pfn_TexCoord4d TexCoord4d;
    gl_pfn_TexCoord4dv TexCoord4dv;
    gl_pfn_TexCoord4fv TexCoord4fv;
    gl_pfn_TexCoord4i TexCoord4i;
    gl_pfn_TexCoord4iv TexCoord4iv;
    gl_pfn_TexCoord4s TexCoord4s;
    gl_pfn_TexCoord4sv TexCoord4sv;
    gl_pfn_Vertex2d Vertex2d;
    gl_pfn_Vertex2dv Vertex2dv;
    gl_pfn_Vertex2fv Vertex2fv;
    gl_pfn_Vertex2i Vertex2i;
    gl_pfn_Vertex2iv Vertex2iv;
    gl_pfn_Vertex2s Vertex2s;
    gl_pfn_Vertex2sv Vertex2sv;
    gl_pfn_Vertex3d Vertex3d;
    gl_pfn_Vertex3dv Vertex3dv;
    gl_pfn_Vertex3fv Vertex3fv;
    gl_pfn_Vertex3i Vertex3i;
    gl_pfn_Vertex3iv Vertex3iv;
    gl_pfn_Vertex3s Vertex3s;
    gl_pfn_Vertex3sv Vertex3sv;
    gl_pfn_Vertex4d Vertex4d;
    gl_pfn_Vertex4dv Vertex4dv;
    gl_pfn_Vertex4fv Vertex4fv;
    gl_pfn_Vertex4i Vertex4i;
    gl_pfn_Vertex4iv Vertex4iv;
    gl_pfn_Vertex4s Vertex4s;
    gl_pfn_Vertex4sv Vertex4sv;
    gl_pfn_Fogiv Fogiv;
    gl_pfn_Lighti Lighti;
    gl_pfn_Lightiv Lightiv;
    gl_pfn_LightModelf LightModelf;
    gl_pfn_LightModeliv LightModeliv;
    gl_pfn_LineStipple LineStipple;
    gl_pfn_Materiali Materiali;
    gl_pfn_Materialiv Materialiv;
    gl_pfn_PolygonStipple PolygonStipple;
    gl_pfn_TexParameteriv TexParameteriv;
    gl_pfn_TexImage1D TexImage1D;
    gl_pfn_TexEnviv TexEnviv;
    gl_pfn_TexGend TexGend;
    gl_pfn_TexGendv TexGendv;
    gl_pfn_TexGenf TexGenf;
    gl_pfn_TexGeniv TexGeniv;
    gl_pfn_FeedbackBuffer FeedbackBuffer;
    gl_pfn_SelectBuffer SelectBuffer;
    gl_pfn_RenderMode RenderMode;
    gl_pfn_InitNames InitNames;
    gl_pfn_LoadName LoadName;
    gl_pfn_PassThrough PassThrough;
    gl_pfn_PopName PopName;
    gl_pfn_PushName PushName;
    gl_pfn_DrawBuffer DrawBuffer;
    gl_pfn_ClearAccum ClearAccum;
    gl_pfn_ClearIndex ClearIndex;
    gl_pfn_IndexMask IndexMask;
    gl_pfn_Accum Accum;
    gl_pfn_Flush Flush;
    gl_pfn_PopAttrib PopAttrib;
    gl_pfn_PushAttrib PushAttrib;
    gl_pfn_Map1d Map1d;
    gl_pfn_Map1f Map1f;
    gl_pfn_Map2d Map2d;
    gl_pfn_Map2f Map2f;
    gl_pfn_MapGrid1d MapGrid1d;
    gl_pfn_MapGrid1f MapGrid1f;
    gl_pfn_MapGrid2d MapGrid2d;
    gl_pfn_MapGrid2f MapGrid2f;
    gl_pfn_EvalCoord1d EvalCoord1d;
    gl_pfn_EvalCoord1dv EvalCoord1dv;
    gl_pfn_EvalCoord1f EvalCoord1f;
    gl_pfn_EvalCoord1fv EvalCoord1fv;
    gl_pfn_EvalCoord2d EvalCoord2d;
    gl_pfn_EvalCoord2dv EvalCoord2dv;
    gl_pfn_EvalCoord2f EvalCoord2f;
    gl_pfn_EvalCoord2fv EvalCoord2fv;
    gl_pfn_EvalMesh1 EvalMesh1;
    gl_pfn_EvalPoint1 EvalPoint1;
    gl_pfn_EvalMesh2 EvalMesh2;
    gl_pfn_EvalPoint2 EvalPoint2;
    gl_pfn_LogicOp LogicOp;
    gl_pfn_PixelZoom PixelZoom;
    gl_pfn_PixelTransferf PixelTransferf;
    gl_pfn_PixelTransferi PixelTransferi;
    gl_pfn_PixelStoref PixelStoref;
    gl_pfn_PixelMapfv PixelMapfv;
    gl_pfn_PixelMapuiv PixelMapuiv;
    gl_pfn_PixelMapusv PixelMapusv;
    gl_pfn_ReadBuffer ReadBuffer;
    gl_pfn_CopyPixels CopyPixels;
    gl_pfn_DrawPixels DrawPixels;
    gl_pfn_GetDoublev GetDoublev;
    gl_pfn_GetLightfv GetLightfv;
    gl_pfn_GetLightiv GetLightiv;
    gl_pfn_GetMapdv GetMapdv;
    gl_pfn_GetMapfv GetMapfv;
    gl_pfn_GetMapiv GetMapiv;
    gl_pfn_GetMaterialiv GetMaterialiv;
    gl_pfn_GetPixelMapfv GetPixelMapfv;
    gl_pfn_GetPixelMapuiv GetPixelMapuiv;
    gl_pfn_GetPixelMapusv GetPixelMapusv;
    gl_pfn_GetPolygonStipple GetPolygonStipple;
    gl_pfn_GetTexGendv GetTexGendv;
    gl_pfn_GetTexGenfv GetTexGenfv;
    gl_pfn_GetTexGeniv GetTexGeniv;
    gl_pfn_GetTexImage GetTexImage;
    gl_pfn_GetTexParameteriv GetTexParameteriv;
    gl_pfn_GetTexLevelParameterfv GetTexLevelParameterfv;
    gl_pfn_GetTexLevelParameteriv GetTexLevelParameteriv;
    gl_pfn_LoadMatrixd LoadMatrixd;
    gl_pfn_MultMatrixd MultMatrixd;
    gl_pfn_Rotated Rotated;
    gl_pfn_Scaled Scaled;
    gl_pfn_Translated Translated;
    gl_pfn_EdgeFlagPointer EdgeFlagPointer;
    gl_pfn_IndexPointer IndexPointer;
    gl_pfn_Indexub Indexub;
    gl_pfn_Indexubv Indexubv;
    gl_pfn_AreTexturesResident AreTexturesResident;
    gl_pfn_CopyTexImage1D CopyTexImage1D;
    gl_pfn_CopyTexImage2D CopyTexImage2D;
    gl_pfn_CopyTexSubImage1D CopyTexSubImage1D;
    gl_pfn_CopyTexSubImage2D CopyTexSubImage2D;
    gl_pfn_PrioritizeTextures PrioritizeTextures;
    gl_pfn_TexSubImage1D TexSubImage1D;
    gl_pfn_PopClientAttrib PopClientAttrib;
    gl_pfn_PushClientAttrib PushClientAttrib;
    /* GL 1.2 and 1.3's entries (docs/history/plans/gl13-plan.md 3.7): OPENGL32.DLL
     * exports none of them, so gls_bind_ext binds them from the driver's
     * lookup (wglGetProcAddress, gl_drv_get_proc, eglGetProcAddress); NULL
     * while the GL's version has none, which is no missing entry. A scene
     * asks gls_core before it uses one */
    gl_pfn_TexImage3D TexImage3D;
    gl_pfn_TexSubImage3D TexSubImage3D;
    gl_pfn_CopyTexSubImage3D CopyTexSubImage3D;
    gl_pfn_ActiveTexture ActiveTexture;
    gl_pfn_ClientActiveTexture ClientActiveTexture;
    gl_pfn_MultiTexCoord1d MultiTexCoord1d;
    gl_pfn_MultiTexCoord1dv MultiTexCoord1dv;
    gl_pfn_MultiTexCoord1f MultiTexCoord1f;
    gl_pfn_MultiTexCoord1fv MultiTexCoord1fv;
    gl_pfn_MultiTexCoord1i MultiTexCoord1i;
    gl_pfn_MultiTexCoord1iv MultiTexCoord1iv;
    gl_pfn_MultiTexCoord1s MultiTexCoord1s;
    gl_pfn_MultiTexCoord1sv MultiTexCoord1sv;
    gl_pfn_MultiTexCoord2d MultiTexCoord2d;
    gl_pfn_MultiTexCoord2dv MultiTexCoord2dv;
    gl_pfn_MultiTexCoord2f MultiTexCoord2f;
    gl_pfn_MultiTexCoord2fv MultiTexCoord2fv;
    gl_pfn_MultiTexCoord2i MultiTexCoord2i;
    gl_pfn_MultiTexCoord2iv MultiTexCoord2iv;
    gl_pfn_MultiTexCoord2s MultiTexCoord2s;
    gl_pfn_MultiTexCoord2sv MultiTexCoord2sv;
    gl_pfn_MultiTexCoord3d MultiTexCoord3d;
    gl_pfn_MultiTexCoord3dv MultiTexCoord3dv;
    gl_pfn_MultiTexCoord3f MultiTexCoord3f;
    gl_pfn_MultiTexCoord3fv MultiTexCoord3fv;
    gl_pfn_MultiTexCoord3i MultiTexCoord3i;
    gl_pfn_MultiTexCoord3iv MultiTexCoord3iv;
    gl_pfn_MultiTexCoord3s MultiTexCoord3s;
    gl_pfn_MultiTexCoord3sv MultiTexCoord3sv;
    gl_pfn_MultiTexCoord4d MultiTexCoord4d;
    gl_pfn_MultiTexCoord4dv MultiTexCoord4dv;
    gl_pfn_MultiTexCoord4f MultiTexCoord4f;
    gl_pfn_MultiTexCoord4fv MultiTexCoord4fv;
    gl_pfn_MultiTexCoord4i MultiTexCoord4i;
    gl_pfn_MultiTexCoord4iv MultiTexCoord4iv;
    gl_pfn_MultiTexCoord4s MultiTexCoord4s;
    gl_pfn_MultiTexCoord4sv MultiTexCoord4sv;
    gl_pfn_LoadTransposeMatrixf LoadTransposeMatrixf;
    gl_pfn_LoadTransposeMatrixd LoadTransposeMatrixd;
    gl_pfn_MultTransposeMatrixf MultTransposeMatrixf;
    gl_pfn_MultTransposeMatrixd MultTransposeMatrixd;
    gl_pfn_SampleCoverage SampleCoverage;
    gl_pfn_CompressedTexImage3D CompressedTexImage3D;
    gl_pfn_CompressedTexImage2D CompressedTexImage2D;
    gl_pfn_CompressedTexImage1D CompressedTexImage1D;
    gl_pfn_CompressedTexSubImage3D CompressedTexSubImage3D;
    gl_pfn_CompressedTexSubImage2D CompressedTexSubImage2D;
    gl_pfn_CompressedTexSubImage1D CompressedTexSubImage1D;
    gl_pfn_GetCompressedTexImage GetCompressedTexImage;
    /* GL_ARB_texture_compression's names of the seven (docs/history/plans/s3tc-plan.md
     * 3.7), bound the same way: NULL while the driver does not give its
     * row; s3tc/arb-names asks them */
    gl_pfn_CompressedTexImage3DARB CompressedTexImage3DARB;
    gl_pfn_CompressedTexImage2DARB CompressedTexImage2DARB;
    gl_pfn_CompressedTexImage1DARB CompressedTexImage1DARB;
    gl_pfn_CompressedTexSubImage3DARB CompressedTexSubImage3DARB;
    gl_pfn_CompressedTexSubImage2DARB CompressedTexSubImage2DARB;
    gl_pfn_CompressedTexSubImage1DARB CompressedTexSubImage1DARB;
    gl_pfn_GetCompressedTexImageARB GetCompressedTexImageARB;
    /* GL_ARB_multisample's name of glSampleCoverage (docs/history/plans/msaa-plan.md
     * 3.4), bound the same way: NULL while its row is not given */
    gl_pfn_SampleCoverageARB SampleCoverageARB;
    /* GL 1.4's 47 core entries (docs/history/plans/gl14-plan.md 3.7), bound the
     * same way: NULL while 1.4 is not in force; then its extensions' 47
     * names, NULL while the row is not given (glBlendEquationEXT: either
     * blend equation row) */
    gl_pfn_BlendFuncSeparate BlendFuncSeparate;
    gl_pfn_MultiDrawArrays MultiDrawArrays;
    gl_pfn_MultiDrawElements MultiDrawElements;
    gl_pfn_PointParameterf PointParameterf;
    gl_pfn_PointParameterfv PointParameterfv;
    gl_pfn_PointParameteri PointParameteri;
    gl_pfn_PointParameteriv PointParameteriv;
    gl_pfn_FogCoordf FogCoordf;
    gl_pfn_FogCoordfv FogCoordfv;
    gl_pfn_FogCoordd FogCoordd;
    gl_pfn_FogCoorddv FogCoorddv;
    gl_pfn_FogCoordPointer FogCoordPointer;
    gl_pfn_SecondaryColor3b SecondaryColor3b;
    gl_pfn_SecondaryColor3bv SecondaryColor3bv;
    gl_pfn_SecondaryColor3d SecondaryColor3d;
    gl_pfn_SecondaryColor3dv SecondaryColor3dv;
    gl_pfn_SecondaryColor3f SecondaryColor3f;
    gl_pfn_SecondaryColor3fv SecondaryColor3fv;
    gl_pfn_SecondaryColor3i SecondaryColor3i;
    gl_pfn_SecondaryColor3iv SecondaryColor3iv;
    gl_pfn_SecondaryColor3s SecondaryColor3s;
    gl_pfn_SecondaryColor3sv SecondaryColor3sv;
    gl_pfn_SecondaryColor3ub SecondaryColor3ub;
    gl_pfn_SecondaryColor3ubv SecondaryColor3ubv;
    gl_pfn_SecondaryColor3ui SecondaryColor3ui;
    gl_pfn_SecondaryColor3uiv SecondaryColor3uiv;
    gl_pfn_SecondaryColor3us SecondaryColor3us;
    gl_pfn_SecondaryColor3usv SecondaryColor3usv;
    gl_pfn_SecondaryColorPointer SecondaryColorPointer;
    gl_pfn_WindowPos2d WindowPos2d;
    gl_pfn_WindowPos2dv WindowPos2dv;
    gl_pfn_WindowPos2f WindowPos2f;
    gl_pfn_WindowPos2fv WindowPos2fv;
    gl_pfn_WindowPos2i WindowPos2i;
    gl_pfn_WindowPos2iv WindowPos2iv;
    gl_pfn_WindowPos2s WindowPos2s;
    gl_pfn_WindowPos2sv WindowPos2sv;
    gl_pfn_WindowPos3d WindowPos3d;
    gl_pfn_WindowPos3dv WindowPos3dv;
    gl_pfn_WindowPos3f WindowPos3f;
    gl_pfn_WindowPos3fv WindowPos3fv;
    gl_pfn_WindowPos3i WindowPos3i;
    gl_pfn_WindowPos3iv WindowPos3iv;
    gl_pfn_WindowPos3s WindowPos3s;
    gl_pfn_WindowPos3sv WindowPos3sv;
    gl_pfn_BlendColor BlendColor;
    gl_pfn_BlendEquation BlendEquation;
    gl_pfn_BlendColorEXT BlendColorEXT;
    gl_pfn_BlendEquationEXT BlendEquationEXT;
    gl_pfn_BlendFuncSeparateEXT BlendFuncSeparateEXT;
    gl_pfn_FogCoordfEXT FogCoordfEXT;
    gl_pfn_FogCoordfvEXT FogCoordfvEXT;
    gl_pfn_FogCoorddEXT FogCoorddEXT;
    gl_pfn_FogCoorddvEXT FogCoorddvEXT;
    gl_pfn_FogCoordPointerEXT FogCoordPointerEXT;
    gl_pfn_MultiDrawArraysEXT MultiDrawArraysEXT;
    gl_pfn_MultiDrawElementsEXT MultiDrawElementsEXT;
    gl_pfn_PointParameterfARB PointParameterfARB;
    gl_pfn_PointParameterfvARB PointParameterfvARB;
    gl_pfn_PointParameterfEXT PointParameterfEXT;
    gl_pfn_PointParameterfvEXT PointParameterfvEXT;
    gl_pfn_SecondaryColor3bEXT SecondaryColor3bEXT;
    gl_pfn_SecondaryColor3bvEXT SecondaryColor3bvEXT;
    gl_pfn_SecondaryColor3dEXT SecondaryColor3dEXT;
    gl_pfn_SecondaryColor3dvEXT SecondaryColor3dvEXT;
    gl_pfn_SecondaryColor3fEXT SecondaryColor3fEXT;
    gl_pfn_SecondaryColor3fvEXT SecondaryColor3fvEXT;
    gl_pfn_SecondaryColor3iEXT SecondaryColor3iEXT;
    gl_pfn_SecondaryColor3ivEXT SecondaryColor3ivEXT;
    gl_pfn_SecondaryColor3sEXT SecondaryColor3sEXT;
    gl_pfn_SecondaryColor3svEXT SecondaryColor3svEXT;
    gl_pfn_SecondaryColor3ubEXT SecondaryColor3ubEXT;
    gl_pfn_SecondaryColor3ubvEXT SecondaryColor3ubvEXT;
    gl_pfn_SecondaryColor3uiEXT SecondaryColor3uiEXT;
    gl_pfn_SecondaryColor3uivEXT SecondaryColor3uivEXT;
    gl_pfn_SecondaryColor3usEXT SecondaryColor3usEXT;
    gl_pfn_SecondaryColor3usvEXT SecondaryColor3usvEXT;
    gl_pfn_SecondaryColorPointerEXT SecondaryColorPointerEXT;
    gl_pfn_WindowPos2dARB WindowPos2dARB;
    gl_pfn_WindowPos2dvARB WindowPos2dvARB;
    gl_pfn_WindowPos2fARB WindowPos2fARB;
    gl_pfn_WindowPos2fvARB WindowPos2fvARB;
    gl_pfn_WindowPos2iARB WindowPos2iARB;
    gl_pfn_WindowPos2ivARB WindowPos2ivARB;
    gl_pfn_WindowPos2sARB WindowPos2sARB;
    gl_pfn_WindowPos2svARB WindowPos2svARB;
    gl_pfn_WindowPos3dARB WindowPos3dARB;
    gl_pfn_WindowPos3dvARB WindowPos3dvARB;
    gl_pfn_WindowPos3fARB WindowPos3fARB;
    gl_pfn_WindowPos3fvARB WindowPos3fvARB;
    gl_pfn_WindowPos3iARB WindowPos3iARB;
    gl_pfn_WindowPos3ivARB WindowPos3ivARB;
    gl_pfn_WindowPos3sARB WindowPos3sARB;
    gl_pfn_WindowPos3svARB WindowPos3svARB;
    /* GL_EXT_paletted_texture's entries (docs/history/plans/paletted.md S7): NULL while its row is not in force */
    gl_pfn_ColorTableEXT ColorTableEXT;
    gl_pfn_ColorSubTableEXT ColorSubTableEXT;
    gl_pfn_GetColorTableEXT GetColorTableEXT;
    gl_pfn_GetColorTableParameterivEXT GetColorTableParameterivEXT;
    gl_pfn_GetColorTableParameterfvEXT GetColorTableParameterfvEXT;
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
    gl_pfn_TexImage3DEXT TexImage3DEXT;             /* GL_EXT_texture3D (docs/history/plans/gl13-plan.md WP3) */
    gl_pfn_TexSubImage3DEXT TexSubImage3DEXT;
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
    /* the samples a pixel the drawable's buffers hold: the driver's forced
     * FSAA (G11: the tab's fsaa, gl32 through SETTINGS_GET; gl-gpu's forced
     * configurations) or the drawable's own sample buffers (app_ms below);
     * 0 or 1: none. The models then cover each sample at pos[] and compare
     * a pixel with the mean of its samples (the resolve), and the fsaa
     * group judges the edges by the samples each pixel has inside */
    int ms;
    /* the drawable has sample buffers GL sees (GL_SAMPLE_BUFFERS 1;
     * docs/history/plans/msaa-plan.md 3.6): gl-ref's multisample objects, a pixel
     * format with samples (the plan's WP2: gl-gpu's msaa configurations,
     * gltest's msaa windows); 0: none, or forced FSAA below GL (ms alone).
     * A scene that asserts GL 1.3 4.1.3's "no effect without a multisample
     * buffer" (core13/multisample-state) judges by it */
    int app_ms;
    /* the driver's transparency antialiasing (docs/history/plans/transparency-aa-plan.md;
     * gl32 through SETTINGS_GET, gl-gpu's taa configurations): an
     * alpha-tested draw that the decision takes covers the samples
     * core/msaa.h nv50_ms_a2c_mask gives of its sharpened alpha;
     * taa_variant is TaaVariant (core/msaa.h NV50_TAA_VARIANT_*: 0 the
     * default, 2 the plain alpha). 0: the plain alpha test.
     * The taa group and basic/alpha's model take it */
    int taa, taa_variant;
    /* sample s's position in its pixel for the per-sample models, in GL
     * window coordinates (x right, y up, 0..1; the pixel's centre 0.5,
     * 0.5), for s below ms: the implementation's (gl-ref: Mesa's, from
     * glGetMultisamplefv). All 0: gls_run takes core/msaa.h's, the card's */
    double pos[8][2];
    /* scenes gls_run has run on this gls (its drawable) so far: basic/fresh
     * judges only as the first (G10) */
    unsigned ran;
    /* the GL version the scenes may use (11, 12, 13, 14; docs/history/plans/gl13-plan.md
     * 3.7): gl-gpu and test_gl_scenes set it from gl/'s gl_caps_core (a
     * version built runs before it is reported); 0: gls_run takes it from
     * the GL_VERSION it reads (gl-ref, gltest), at most 14 */
    int core;
    /* the DXT decode the s3tc scenes' models take (docs/history/plans/s3tc-plan.md
     * 3.7; gl/tests/dxtref.h): 1 the card's (gl-gpu, gltest, test_gl_scenes
     * over the fake), 0 the extension's appendix with a tolerance of 1
     * (gl-ref: Mesa truncates its thirds) */
    int dxt_card;
};

/* the entry points by name ("glBegin"); 0, or the number not found */
int gls_bind(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx);
/* the extension entries by name (the context must be current: wgl's
 * GetProcAddress); the number not found, which is no failure by itself.
 * It binds GL 1.2, 1.3 and 1.4's entries of struct gls_gl the same way,
 * which it does not count */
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
 * "texmat", "cube", G11's "fsaa" (forced multisampling: edges,
 * depth and stencil read-backs), and "taa" (transparency antialiasing,
 * scenes_taa.c);
 * a "group/name" runs one scene; none: all), each from GL's initial state as
 * far as the scenes use it. Returns the failures of this run. */
unsigned gls_run(struct gls *e, const char *const *only, unsigned nonly);

/* the speed of texture uploads (scenes_texspeed.c; not a scene, gls_run
 * does not run it): "info texspeed: ..." lines through e->print, nothing
 * judged. img: 2048 x 2048 x 4 bytes of the caller's (any contents); us: a
 * clock in microseconds. The context must be current, e bound */
void gls_texspeed(struct gls *e, const unsigned char *img, unsigned long long (*us)(void *ctx), void *ctx);

/* the speed of read-backs (scenes_readspeed.c; not a scene): glReadPixels
 * of depths, colours and stencil indices, glCopyTexSubImage2D, glGetTexImage
 * and the shadow-map demo's 8-bit step; "info readspeed: ..." lines,
 * nothing judged. buf: 512 x 512 x 4 bytes of the caller's; the drawable at
 * least 512 x 512 (e->w, e->h) with depth and stencil. The context must be
 * current, e bound */
void gls_readspeed(struct gls *e, unsigned char *buf, unsigned long long (*us)(void *ctx), void *ctx);

#endif /* NV50_GL_SCENES_H */
