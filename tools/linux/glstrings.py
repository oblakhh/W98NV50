#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""glstrings.py - what OpenGL a Windows program asks for, read from its PE files.

Phase 8 step G15 (docs/history/plans/opengl-plan.md 5.3). Host only, standard
library only, strictly read-only on its inputs: files are opened for
reading, nothing is written but the report on stdout, nothing is run.

Usage:

  glstrings.py [options] PATH...

PATH is a PE file (EXE, DLL, any extension: found by its MZ and PE
signatures), a directory (searched recursively, symbolic links skipped),
or with --archives a zip file (.zip, .pk3, a WinZip self-extractor) whose
PE members are read in memory.

  --aggregate     one report per PATH (a game directory), the names grouped
                  by the set of files they were found in; also reads the
                  GL settings in .ini and .cfg files (an .ini's sections
                  named like OpenGL and its other lines naming OpenGL; of
                  an .ini whose name contains "opengl", a renderer's
                  hardware table, the section names and the first
                  section; a .cfg's lines with the GL settings of (e)).
                  Several PATHs get an overview table first. Default: one
                  report per PE file.
  --title NAME    the title of the report of a single aggregated PATH
  --archives      also read the PE, .ini and .cfg members of zip archives
  --overlay       also scan the data appended after a PE's last section
                  (an installer's payload, debug data); skipped by default
  --all           list PE files without OpenGL evidence too
  --json          JSON instead of Markdown
  --baseline F    names already covered (one per line, '#' comments): each
                  report gets a list of the entry points and extensions
                  not in F
  --gl11 F        the GL 1.1 entry list (default: gl/gen/gl11.in of this
                  repository)

What is reported per PE file:

  (a) OpenGL imports: the import and delay-import tables' entries from
      opengl32.dll, glu32.dll and any DLL whose name looks like a GL
      driver (MODULE rule below); by-ordinal imports as #N; a bound
      import without a lookup table (old linkers: the names are gone) as
      "(bound)". Old-style (VC6) delay-import tables hold addresses and
      are read as such.
  (b) GL entry points named as strings, ASCII or UTF-16LE (the Quake and
      Serious engines bind GL with GetProcAddress by ASCII name, Unreal's
      renderers by wide name): tokens gl<Upper>..., wgl<Upper>...,
      glu<Upper>..., not preceded or followed by [A-Za-z0-9_] (so
      "qglBegin" and "_glBegin@4" are not counted). A token counts only
      if it is a GL 1.1 entry (gl/gen/gl11.in), a GL 1.2-1.5 entry, a WGL
      or GLU function (the lists below), or ends in a vendor suffix
      (ARB, EXT, NV, ATI, SGIS, ...) after a lower-case letter, a digit
      or the D of 1D/2D/3D: an extension function. Everything else
      ("glConfig", "glState", random bytes such as "glAB") is listed
      under "not counted" so that the filter can be audited.
  (c) Extension names: GL_, WGL_, GLU_ or GLX_ followed by a known vendor
      prefix, an underscore and a name that starts with a lower-case
      letter or a digit and contains a lower-case letter
      ("GL_ARB_multitexture", "GL_EXT_422_pixels"), not preceded by a
      letter or digit (an underscore is allowed: Unreal keeps
      "_GL_EXT_bgra"). Enum names such as GL_TEXTURE0_ARB or
      GL_TEXTURE_2D do not have that shape. The same name without the
      GL_ prefix ("EXT_texture_env_add": Quake III searches for that
      substring) is reported as found "bare". Tokens of the
      GL_<VENDOR>_<lower> shape with an unknown vendor are "not counted".
  (d) OpenGL modules named (MODULE rule): a token that starts with
      "opengl" ("opengl32", "OPENGL32.DLL", "OpenGLDrv",
      "OpenGLDrv.OpenGLRenderDevice") or a NAME.dll containing it
      ("nvopengl.dll"); the bare word "OpenGL" is text, and an identifier
      that only ends in it ("GLW_StartOpenGL") is not a module. A NAME.dll
      whose name starts with ogl, nvogl or atiogl, ends in gl, gl32 or gl
      and a digit, starts with glu or mesa, or is mcd32 ("3dfxvgl.dll",
      "nvoglnt.dll"); the bare names glu32, 3dfxvgl, 3dfxgl, mcd32.
      glide*.dll is Glide and sgl.dll PowerVR's SGL, not GL: both go to
      "other 3D APIs".
  (e) Hints: GDI's pixel-format functions (ChoosePixelFormat,
      DescribePixelFormat, SetPixelFormat, GetPixelFormat, SwapBuffers)
      imported or named; engine settings about the GL driver (Quake
      engines: r_gl*, r_allowSoftwareGL, r_maskMinidriver, r_ext_*,
      r_*bits, r_nv_*, r_ati_*, ...; Quake 2: gl_driver, gl_ext_*; Serious
      Engine: gap_*, ogl_*; in a file that binds or imports GL, Unreal's
      renderer properties, whole UTF-16LE strings Use*, Max*, Min*,
      LODBias, VARSize, ...); text containing "OpenGL", "pixel format",
      "minidriver", ICD, MCD, PFD_ or GL_VENDOR/RENDERER/VERSION/EXTENSIONS
      and a blank (identifiers are left to the other lists); messages
      with a blank that state a requirement or a fallback ("not
      supported", "requires", "relies on", "missing", "turning off", "not
      found", "failed", ...) about GL, pixel formats, drivers, textures,
      the display; graphics vendor and chip names (NVIDIA, RIVA, 3Dfx,
      Voodoo, ATI, Rage, Matrox, PowerVR, ...; whole words, any case) in
      the string they appear in. C++ decorated names (?...@@...) are
      symbols, not text. Vendor strings, text and messages are reported
      only for files with OpenGL evidence (a)-(d) or GL exports, where
      they are the renderer's hardware tables and messages, not a D3D
      game's.
  (f) Other 3D APIs: ddraw, d3d8, d3d9, d3dim, d3dim700, d3drm, d3dx8*,
      glide, sgl as imports or as NAME.dll strings; glide2x, glide3x
      also without .dll (Quake III-engine games load "Glide3X").
  The file's role: "OpenGL implementation" when it exports at least ten
  gl* functions or a Drv* ICD entry (an ICD, a MiniGL, an opengl32
  replacement); "imports OpenGL" with (a); "binds OpenGL by name" with at
  least five counted entry points in (b); "names OpenGL" otherwise.

Strings: ASCII is every byte run, so a name is found wherever it sits in
the file (resources and code included; the import table's names are
strings too); UTF-16LE is every run of at least four printable characters
each followed by a zero byte, at any alignment. A PE's overlay is skipped
unless --overlay, and so is a zip archive inside the image (a WinZip
self-extractor keeps it in a section): its members are files of their
own with --archives, and its compressed bytes would only give noise.

What strings cannot tell: whether a bound entry point is called. The
Quake III and Unreal engines bind all 336 GL 1.1 entries by name and call
a few; the in-guest census (docs/history/plans/opengl-plan.md 5.3, GlCensus) gives the calls.
In aggregate mode the strings of an OpenGL implementation shipped with a
game are left out of the lists, which describe what the game asks for.

The PE parsing follows the PE/COFF specification (COFF header, optional
header PE32 and PE32+, data directories 0 export, 1 import, 2 resource,
13 delay import; the version resource's VS_VERSIONINFO). Malformed files
are reported with the error and their strings still scanned.

Tests: tools/linux/tests/test_glstrings.py (in `make test`).
"""
import datetime
import io
import json
import os
import re
import struct
import sys
import zipfile
from pathlib import Path

MAX_MEMBER = 64 << 20        # largest archive member read (PE)
MAX_CONFIG = 1 << 20         # largest .ini/.cfg read

# ------------------------------------------------------------------ name lists

VENDORS = ("ARB EXT NV NVX ATI ATIX AMD SGI SGIS SGIX 3DFX S3 KTX HP IBM WIN MESA MESAX "
           "APPLE SUN SUNX INTEL PGI REND OML OES I3D 3DL INGR MS IMG GREMEDY KHR").split()
# The bare form (no GL_ prefix) only for vendors whose prefix is unlikely as a word.
BARE_VENDORS = ("ARB EXT NV NVX ATI ATIX SGI SGIS SGIX 3DFX S3 KTX HP IBM WIN MESA "
                "INTEL REND APPLE SUN I3D 3DL").split()

WGL = set("""wglCopyContext wglCreateContext wglCreateLayerContext wglDeleteContext
wglDescribeLayerPlane wglGetCurrentContext wglGetCurrentDC wglGetLayerPaletteEntries
wglGetProcAddress wglMakeCurrent wglRealizeLayerPalette wglSetLayerPaletteEntries
wglShareLists wglSwapLayerBuffers wglSwapMultipleBuffers wglUseFontBitmaps
wglUseFontBitmapsA wglUseFontBitmapsW wglUseFontOutlines wglUseFontOutlinesA
wglUseFontOutlinesW wglChoosePixelFormat wglDescribePixelFormat wglGetPixelFormat
wglSetPixelFormat wglSwapBuffers wglGetDefaultProcAddress""".split())

GLU = set("""gluBeginCurve gluBeginPolygon gluBeginSurface gluBeginTrim gluBuild1DMipmaps
gluBuild2DMipmaps gluBuild3DMipmaps gluBuild1DMipmapLevels gluBuild2DMipmapLevels
gluBuild3DMipmapLevels gluCheckExtension gluCylinder gluDeleteNurbsRenderer
gluDeleteQuadric gluDeleteTess gluDisk gluEndCurve gluEndPolygon gluEndSurface gluEndTrim
gluErrorString gluErrorUnicodeStringEXT gluGetNurbsProperty gluGetString
gluGetTessProperty gluLoadSamplingMatrices gluLookAt gluNewNurbsRenderer gluNewQuadric
gluNewTess gluNextContour gluNurbsCallback gluNurbsCallbackData gluNurbsCurve
gluNurbsProperty gluNurbsSurface gluOrtho2D gluPartialDisk gluPerspective gluPickMatrix
gluProject gluPwlCurve gluQuadricCallback gluQuadricDrawStyle gluQuadricNormals
gluQuadricOrientation gluQuadricTexture gluScaleImage gluSphere gluTessBeginContour
gluTessBeginPolygon gluTessCallback gluTessEndContour gluTessEndPolygon gluTessNormal
gluTessProperty gluTessVertex gluUnProject gluUnProject4""".split())


def _expand(stem, kinds, counts=("",), vec=True):
    out = set()
    for n in counts:
        for k in kinds:
            out.add(f"gl{stem}{n}{k}")
            if vec:
                out.add(f"gl{stem}{n}{k}v")
    return out


def gl12_15():
    """The entry points GL 1.2 to 1.5 added (without vendor suffix)."""
    s = set("""glDrawRangeElements glTexImage3D glTexSubImage3D glCopyTexSubImage3D
    glColorTable glColorTableParameterfv glColorTableParameteriv glCopyColorTable
    glGetColorTable glGetColorTableParameterfv glGetColorTableParameteriv glColorSubTable
    glCopyColorSubTable glConvolutionFilter1D glConvolutionFilter2D glConvolutionParameterf
    glConvolutionParameterfv glConvolutionParameteri glConvolutionParameteriv
    glCopyConvolutionFilter1D glCopyConvolutionFilter2D glGetConvolutionFilter
    glGetConvolutionParameterfv glGetConvolutionParameteriv glSeparableFilter2D
    glGetSeparableFilter glHistogram glResetHistogram glGetHistogram
    glGetHistogramParameterfv glGetHistogramParameteriv glMinmax glResetMinmax glGetMinmax
    glGetMinmaxParameterfv glGetMinmaxParameteriv glBlendColor glBlendEquation
    glActiveTexture glClientActiveTexture glLoadTransposeMatrixf glLoadTransposeMatrixd
    glMultTransposeMatrixf glMultTransposeMatrixd glSampleCoverage glCompressedTexImage1D
    glCompressedTexImage2D glCompressedTexImage3D glCompressedTexSubImage1D
    glCompressedTexSubImage2D glCompressedTexSubImage3D glGetCompressedTexImage
    glBlendFuncSeparate glFogCoordf glFogCoordfv glFogCoordd glFogCoorddv glFogCoordPointer
    glMultiDrawArrays glMultiDrawElements glPointParameterf glPointParameterfv
    glPointParameteri glPointParameteriv glSecondaryColorPointer glGenQueries
    glDeleteQueries glIsQuery glBeginQuery glEndQuery glGetQueryiv glGetQueryObjectiv
    glGetQueryObjectuiv glBindBuffer glDeleteBuffers glGenBuffers glIsBuffer glBufferData
    glBufferSubData glGetBufferSubData glMapBuffer glUnmapBuffer glGetBufferParameteriv
    glGetBufferPointerv""".split())
    s |= _expand("MultiTexCoord", "dfis", ("1", "2", "3", "4"))
    s |= _expand("SecondaryColor", ("b", "d", "f", "i", "s", "ub", "ui", "us"), ("3",))
    s |= _expand("WindowPos", "dfis", ("2", "3"))
    return s


GL12_15 = gl12_15()


def load_gl11(path):
    names = set()
    for ln in Path(path).read_text().splitlines():
        if not ln.strip() or ln.startswith("#"):
            continue
        f = ln.split("\t")
        if len(f) < 2:
            raise SystemExit(f"glstrings: {path}: bad line '{ln}'")
        names.add("gl" + f[1])
    return names


# ------------------------------------------------------------------ token rules

def _alt(words):
    return "|".join(sorted((re.escape(w) for w in words), key=len, reverse=True))


B = r"(?<![A-Za-z0-9_])"      # token boundaries
E = r"(?![A-Za-z0-9_])"
RE_FUNC = re.compile(B + r"(?:wgl|glu|gl)[A-Z][A-Za-z0-9]{1,63}" + E)
RE_EXTSUFFIX = re.compile(r"^(?:wgl|gl)[A-Z][A-Za-z0-9]+?[a-z0-9D](" + _alt(VENDORS) + r")$")
EXTNAME = r"_(?=[A-Za-z0-9_]*[a-z])[a-z0-9][A-Za-z0-9_]*"    # an extension's name part: has lower case
BX = r"(?<![A-Za-z0-9])"      # an extension name may follow an underscore (Unreal's "_GL_EXT_bgra")
RE_EXT = re.compile(BX + r"(?:GL|WGL|GLU|GLX)_(" + _alt(VENDORS) + r")" + EXTNAME + E)
RE_EXT_UNKNOWN = re.compile(BX + r"(?:GL|WGL)_([A-Z0-9]+)" + EXTNAME + E)
RE_EXT_BARE = re.compile(B + r"(?:" + _alt(BARE_VENDORS) + r")_[a-z][a-z0-9_]*[a-z0-9]" + E)
RE_MOD_OPENGL = re.compile(B + r"(?:(?i:opengl)[A-Za-z0-9_\-]*(?:\.[A-Za-z][A-Za-z0-9_]*)*|"
                           r"[A-Za-z0-9_\-]*(?i:opengl)[A-Za-z0-9_\-]*\.(?i:dll))" + E)
RE_MOD_DLL = re.compile(B + r"([A-Za-z0-9_\-]+)\.(?i:dll)" + E)
RE_MOD_BARE = re.compile(B + r"(?i:glu32|3dfxvgl|3dfxgl|mcd32)(?![A-Za-z0-9_.])")
RE_GL_DLLSTEM = re.compile(r"(?i)^(?!glide|sgl$)(?:(?:nv|ati)?ogl.*|.*gl\d*|glu.*|mesa.*|mcd32)$")
RE_API3D = re.compile(B + r"(?:(?i:ddraw|d3d8|d3d9|d3dim|d3dim700|d3drm|d3dx8[a-z0-9_]*|glide|sgl)\.(?i:dll)|"
                      r"(?i:glide2x|glide3x)(?:\.(?i:dll))?)" + E)
RE_PF = re.compile(B + r"(?:Choose|Describe|Set|Get)PixelFormat" + E + r"|" + B + r"SwapBuffers" + E)
RE_CVAR = re.compile(B + r"(?:(?i:r_gl[A-Za-z0-9_]+|r_allowSoftwareGL|r_maskMinidriver|r_ext_[A-Za-z0-9_]+|"
                     r"r_stencilbits|r_depthbits|r_colorbits|r_texturebits|r_ignorehwgamma|"
                     r"r_primitives|r_swapInterval|r_nv_[A-Za-z0-9_]+|r_ati_[A-Za-z0-9_]+)|"
                     r"gl_driver|gl_ext_[a-z0-9_]+|gl_allow_software|"
                     r"gap_[A-Za-z0-9_]+|ogl_[A-Za-z0-9_]+)" + E)
VENDOR_WORDS = ("nvidia geforce geforce2 geforce3 geforce4 riva tnt tnt2 quadro 3dfx voodoo "
                "voodoo2 voodoo3 voodoo4 voodoo5 banshee ati radeon rage matrox mga g200 g400 "
                "g450 parhelia permedia permedia2 permedia3 3dlabs glint wildcat powervr kyro "
                "intel i740 i810 i815 savage savage4 s3 sis trident rendition verite mesa "
                "glzicd").split() + ["gdi generic"]
RE_VENDOR = re.compile(r"(?<![A-Za-z0-9_])(?i:" + _alt(VENDOR_WORDS) + r")(?![A-Za-z0-9_])")
RE_TEXT = re.compile(r"(?i)opengl|pixel ?format|minidriver|(?<![a-z0-9])(?:icd|mcd)(?![a-z0-9])|pfd_|"
                     r"gl_(?:vendor|renderer|version|extensions)")
# Messages that state a requirement or a fallback, about the GL, its formats or the display
RE_REQ = re.compile(r"(?i)not supported|bailing|aborting|requires|required|relies on|must have|missing|"
                    r"no support|turning off|not found|could not|couldn't|can't|cannot|unable|failed")
RE_REQ_TOPIC = re.compile(r"(?i)(?<![a-z])gl|opengl|pixel|driver|render|extension|texture|s3tc|dxtc|agp|"
                          r"stencil|z-?buffer|depth|multitex|combine|display|resolution|accelerat|function|symbol")
# Unreal-engine renderer properties: whole UTF-16 strings, in a file that binds or imports GL
RE_UPROP = re.compile(r"(?:Use|Max|Min)[A-Z0-9][A-Za-z0-9]*|LODBias|DetailMax|RefreshRate|GammaOffset|"
                      r"ShareLists|AlwaysMipmap|DoPrecache|ColorDepth|DepthBits|StencilBits|VARSize|"
                      r"DetailTexMipBias|ReduceMouseLag")
RE_RUN = re.compile(r"[\x20-\x7e]{4,}")
RE_WRUN = re.compile(r"(?:[\x20-\x7e]\x00){4,}")
TEXT_MAX = 100


def gl_dll(name):
    """Whether an imported or named DLL looks like an OpenGL implementation."""
    stem = name.rsplit("\\", 1)[-1].rsplit("/", 1)[-1]
    if stem.lower().endswith(".dll"):
        stem = stem[:-4]
    return "opengl" in stem.lower() or bool(RE_GL_DLLSTEM.match(stem))


def api3d_dll(name):
    return bool(RE_API3D.fullmatch(name if name.lower().endswith(".dll") else name + ".dll"))


class Names:
    """The GL 1.1 list plus the built-in ones, and the classification of a token."""

    def __init__(self, gl11):
        self.gl11 = gl11

    def func_class(self, name):
        if name in self.gl11:
            return "GL 1.1"
        if name in GL12_15:
            return "GL 1.2-1.5"
        if name in WGL:
            return "WGL"
        if name in GLU:
            return "GLU"
        m = RE_EXTSUFFIX.match(name)
        if m:
            return "WGL extension" if name.startswith("wgl") else "extension function"
        return None


FUNC_CLASSES = ("GL 1.1", "GL 1.2-1.5", "extension function", "WGL", "WGL extension", "GLU")

# ------------------------------------------------------------------ PE parsing


class PEError(Exception):
    pass


class PE:
    """A tolerant PE reader over bytes: every accessor raises PEError on bad data."""

    def __init__(self, data):
        self.data = d = data
        try:
            if d[:2] != b"MZ":
                raise PEError("no MZ header")
            pe, = struct.unpack_from("<I", d, 0x3C)
            if d[pe:pe + 4] != b"PE\0\0":
                raise PEError("no PE signature")
            self.machine, nsec, self.timestamp = struct.unpack_from("<HHI", d, pe + 4)
            optsz, self.characteristics = struct.unpack_from("<HH", d, pe + 20)
            opt = pe + 24
            self.magic, = struct.unpack_from("<H", d, opt)
            if self.magic == 0x10B:
                self.image_base, = struct.unpack_from("<I", d, opt + 28)
                dd, self.ptr = opt + 96, 4
            elif self.magic == 0x20B:
                self.image_base, = struct.unpack_from("<Q", d, opt + 24)
                dd, self.ptr = opt + 112, 8
            else:
                raise PEError(f"unknown optional header magic {self.magic:#x}")
            self.size_of_headers, = struct.unpack_from("<I", d, opt + 60)
            ndirs, = struct.unpack_from("<I", d, dd - 4)
            self.dirs = [struct.unpack_from("<II", d, dd + 8 * i) for i in range(min(ndirs, 16))]
            self.sections = []
            for i in range(min(nsec, 96)):
                s = opt + optsz + 40 * i
                name = d[s:s + 8].rstrip(b"\0").decode("latin-1")
                vsize, va, rawsz, rawptr = struct.unpack_from("<IIII", d, s + 8)
                self.sections.append((name, va, max(vsize, rawsz), rawptr, rawsz))
        except struct.error as e:
            raise PEError(f"truncated header ({e})")

    def is_dll(self):
        return bool(self.characteristics & 0x2000)

    def image_end(self):
        """File offset of the end of the last section's raw data (the overlay starts there)."""
        end = self.size_of_headers
        for _, _, _, ptr, rawsz in self.sections:
            if rawsz:
                end = max(end, ptr + rawsz)
        return min(end, len(self.data))

    def dir(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def off(self, rva):
        for _, va, size, ptr, rawsz in self.sections:
            if va <= rva < va + size:
                if rva - va >= rawsz:
                    raise PEError(f"RVA {rva:#x} in uninitialised data")
                o = ptr + rva - va
                break
        else:
            if rva < self.size_of_headers:
                o = rva
            else:
                raise PEError(f"RVA {rva:#x} outside every section")
        if o >= len(self.data):
            raise PEError(f"RVA {rva:#x} beyond the end of the file")
        return o

    def u32(self, rva):
        try:
            return struct.unpack_from("<I", self.data, self.off(rva))[0]
        except struct.error:
            raise PEError(f"truncated at RVA {rva:#x}")

    def cstr(self, rva, limit=8192):
        o = self.off(rva)
        end = self.data.find(b"\0", o, o + limit)
        if end < 0:
            raise PEError(f"unterminated string at RVA {rva:#x}")
        return self.data[o:end].decode("latin-1")

    def _thunks(self, rva, base=0):
        """Names (or #ordinals) of a thunk table; base: subtracted from the name
        pointers, which old-style delay-import tables hold as addresses."""
        out = []
        for _ in range(65536):
            o = self.off(rva)
            try:
                t, = struct.unpack_from("<Q" if self.ptr == 8 else "<I", self.data, o)
            except struct.error:
                raise PEError(f"truncated thunk at RVA {rva:#x}")
            if t == 0:
                return out
            top = 1 << (self.ptr * 8 - 1)
            out.append(f"#{t & 0xFFFF}" if t & top else self.cstr(((t - base) & 0x7FFFFFFF) + 2))
            rva += self.ptr
        raise PEError("thunk table without end")

    def imports(self):
        """[(dll, name)] from the import and delay-import tables."""
        res = []
        rva, _ = self.dir(1)
        if rva:
            for i in range(4096):
                o = self.off(rva + 20 * i)
                try:
                    oft, _, _, name, ft = struct.unpack_from("<IIIII", self.data, o)
                except struct.error:
                    raise PEError("truncated import descriptor")
                if name == 0 and ft == 0:
                    break
                dll = self.cstr(name)
                try:
                    res += [(dll, n) for n in self._thunks(oft or ft)]
                except PEError:
                    if oft:
                        raise
                    # no lookup table and a bound IAT (addresses, not RVAs): the
                    # names are gone; the DLL is still imported
                    res.append((dll, "(bound)"))
        rva, _ = self.dir(13)
        if rva:
            for i in range(4096):
                o = self.off(rva + 32 * i)
                try:
                    attrs, name, _, _, intab = struct.unpack_from("<IIIII", self.data, o)
                except struct.error:
                    raise PEError("truncated delay-import descriptor")
                if name == 0:
                    break
                fix = 0 if attrs & 1 else self.image_base   # old-style descriptors hold VAs
                dll = self.cstr(name - fix)
                res += [(dll, n) for n in self._thunks(intab - fix, fix)]
        return res

    def exports(self):
        rva, _ = self.dir(0)
        if not rva:
            return []
        o = self.off(rva)
        try:
            nnames, = struct.unpack_from("<I", self.data, o + 24)
            anames, = struct.unpack_from("<I", self.data, o + 32)
        except struct.error:
            raise PEError("truncated export directory")
        return [self.cstr(self.u32(anames + 4 * i)) for i in range(min(nnames, 65536))]

    def version(self):
        """{key: value} from the first RT_VERSION resource: the fixed file and product
        version as 'FileVersion#'/'ProductVersion#', and the StringFileInfo strings."""
        rva, _ = self.dir(2)
        if not rva:
            return {}
        base = rva

        def entries(drva):
            o = self.off(drva)
            nnamed, nid = struct.unpack_from("<HH", self.data, o + 12)
            for i in range(min(nnamed + nid, 4096)):
                ident, target = struct.unpack_from("<II", self.data, o + 16 + 8 * i)
                yield ident, target

        def first_leaf(target, depth=0):
            while target & 0x80000000:
                if depth > 4:
                    raise PEError("resource tree too deep")
                sub = list(entries(base + (target & 0x7FFFFFFF)))
                if not sub:
                    return None
                target = sub[0][1]
                depth += 1
            return target

        try:
            for ident, target in entries(base):
                if ident == 16 and target & 0x80000000:
                    leaf = first_leaf(target)
                    if leaf is None:
                        return {}
                    drva, size = struct.unpack_from("<II", self.data, self.off(base + leaf))
                    o = self.off(drva)
                    return parse_versioninfo(self.data[o:o + min(size, 65536)])
        except struct.error:
            raise PEError("truncated resource directory")
        return {}


def parse_versioninfo(blk):
    out = {}

    def wstr(o, end):
        e = o
        while e + 1 < end and blk[e:e + 2] != b"\0\0":
            e += 2
        return blk[o:e].decode("utf-16-le", "replace"), e + 2

    def walk(o, end, path, depth):
        while o + 6 <= end and depth < 6:
            ln, vlen, typ = struct.unpack_from("<HHH", blk, o)
            if ln < 6 or o + ln > end:
                return
            key, p = wstr(o + 6, o + ln)
            p = (p + 3) & ~3
            vbytes = vlen * 2 if typ == 1 else vlen
            if key == "VS_VERSION_INFO" and vlen >= 52 and blk[p:p + 4] == b"\xbd\x04\xef\xfe":
                fms, fls, pms, pls = struct.unpack_from("<IIII", blk, p + 8)
                out["FileVersion#"] = f"{fms >> 16}.{fms & 0xFFFF}.{fls >> 16}.{fls & 0xFFFF}"
                out["ProductVersion#"] = f"{pms >> 16}.{pms & 0xFFFF}.{pls >> 16}.{pls & 0xFFFF}"
            if len(path) == 3 and path[1] == "StringFileInfo" and vlen:
                out.setdefault(key, wstr(p, o + ln)[0].strip())
            c = (p + vbytes + 3) & ~3
            if len(path) < 3:
                walk(c, o + ln, path + [key], depth + 1)
            o = (o + ln + 3) & ~3

    try:
        walk(0, len(blk), [], 0)
    except (struct.error, UnicodeDecodeError):
        pass
    return out


# ------------------------------------------------------------------ scanning


class FileScan:
    """What one PE file holds. cats: category -> {name: set of encodings}."""

    CATS = ("ext", "ext_bare", "module", "pf", "cvar", "api3d", "vendor", "text", "req", "rejected")

    def __init__(self, name, size):
        self.name, self.size = name, size
        self.error = None
        self.kind = self.linked = None
        self.version = {}
        self.imports, self.exports = [], []
        self.overlay = self.zipped = 0
        self.funcs = {}          # name -> (class, set of encodings)
        self.cats = {c: {} for c in self.CATS}

    def add(self, cat, name, enc):
        self.cats[cat].setdefault(name, set()).add(enc)

    # evidence and role
    def gl_imports(self):
        return [(d, n) for d, n in self.imports if gl_dll(d)]

    def gl_exports(self):
        return [n for n in self.exports if re.match(r"(?:wgl|gl)[A-Z]|Drv[A-Z]", n)]

    def role(self):
        ex = self.gl_exports()
        if len([n for n in ex if n.startswith("gl")]) >= 10 or any(n == "DrvSetContext" for n in ex):
            return "OpenGL implementation"
        if self.gl_imports():
            return "imports OpenGL"
        if len(self.funcs) >= 5:
            return "binds OpenGL by name"
        if self.funcs or self.cats["ext"] or self.cats["ext_bare"] or self.cats["module"]:
            return "names OpenGL"
        return None

    def has_gl(self):
        return self.role() is not None

    def api3d(self):
        s = {d.lower() for d, _ in self.imports if api3d_dll(d)}
        s |= {n.lower() for n in self.cats["api3d"]}
        return s

    def to_json(self):
        return {
            "file": self.name, "size": self.size, "kind": self.kind, "linked": self.linked,
            "version": self.version, "error": self.error, "role": self.role(),
            "overlay_skipped": self.overlay, "zip_skipped": self.zipped,
            "gl_imports": [f"{d} {n}" for d, n in self.gl_imports()],
            "gl_exports": self.gl_exports(),
            "functions": {n: {"class": c, "enc": sorted(e)} for n, (c, e) in sorted(self.funcs.items())},
            **{c: {n: sorted(e) for n, e in sorted(v.items())} for c, v in self.cats.items()},
            "api3d": sorted(self.api3d()),
        }


def scan_text(fs, text, enc, names):
    for m in RE_FUNC.finditer(text):
        n = m.group()
        cls = names.func_class(n)
        if cls:
            fs.funcs.setdefault(n, (cls, set()))[1].add(enc)
        else:
            fs.add("rejected", n, enc)
    for m in RE_EXT.finditer(text):
        fs.add("ext", m.group(), enc)
    for m in RE_EXT_UNKNOWN.finditer(text):
        if not RE_EXT.fullmatch(m.group()):
            fs.add("rejected", m.group(), enc)
    for m in RE_EXT_BARE.finditer(text):
        fs.add("ext_bare", m.group(), enc)
    for m in RE_MOD_OPENGL.finditer(text):
        if m.group().lower() != "opengl":
            fs.add("module", m.group(), enc)
    for m in RE_MOD_DLL.finditer(text):
        if gl_dll(m.group(1)) and "opengl" not in m.group().lower():
            fs.add("module", m.group(), enc)
    for m in RE_MOD_BARE.finditer(text):
        fs.add("module", m.group(), enc)
    for m in RE_API3D.finditer(text):
        fs.add("api3d", m.group(), enc)
    for m in RE_PF.finditer(text):
        fs.add("pf", m.group(), enc)
    for m in RE_CVAR.finditer(text):
        fs.add("cvar", m.group(), enc)


def scan_runs(fs, runs, enc):
    """Vendor words and GL text, reported as the string they sit in. C++ decorated
    names ("?glBegin@UOpenGLRenderDevice@@...") are symbols, not text; GL text must
    contain a blank (identifiers such as "nPixelFormat" or "OpenGL32.dll" are left
    to the other lists)."""
    for r in runs:
        s = r.strip()
        if s.startswith("?") and "@@" in s:
            continue
        for rx, cat in ((RE_VENDOR, "vendor"), (RE_TEXT, "text"), (RE_REQ, "req")):
            if cat != "vendor" and not re.search(r"\s", s):
                continue
            if cat == "req" and not RE_REQ_TOPIC.search(s):
                continue
            m = rx.search(s)
            if m:
                t = s
                if len(t) > TEXT_MAX:
                    a = max(0, min(m.start() - 30, len(t) - TEXT_MAX))
                    t = ("..." if a else "") + t[a:a + TEXT_MAX] + ("..." if a + TEXT_MAX < len(t) else "")
                fs.add(cat, t, enc)


def embedded_zip_start(data):
    """File offset of the first member of a zip archive inside or after a PE (a
    WinZip self-extractor keeps it in a section), or None."""
    try:
        bio = io.BytesIO(data)
        if not zipfile.is_zipfile(bio):
            return None
        with zipfile.ZipFile(bio) as z:
            offs = [i.header_offset for i in z.infolist()]
        return min(offs) if offs else None
    except (zipfile.BadZipFile, OSError, ValueError, EOFError):
        return None


def scan_pe_bytes(name, data, names, overlay=False):
    fs = FileScan(name, len(data))
    body = data
    try:
        pe = PE(data)
        fs.kind = ("PE32+" if pe.magic == 0x20B else "PE32") + (" DLL" if pe.is_dll() else " EXE")
        fs.linked = datetime.datetime.fromtimestamp(pe.timestamp, datetime.timezone.utc).strftime("%Y-%m-%d")
        for what, fn in (("imports", pe.imports), ("exports", pe.exports), ("version", pe.version)):
            try:
                setattr(fs, what, fn())
            except PEError as e:
                fs.error = f"{what}: {e}"
        end = pe.image_end()
        if not overlay and end < len(data):
            fs.overlay = len(data) - end
            body = data[:end]
        zs = embedded_zip_start(data)
        if zs is not None and 0 < zs < len(body):
            fs.zipped = len(body) - zs
            body = body[:zs]
    except PEError as e:
        fs.error = str(e)
    text = body.decode("latin-1")
    wruns = [m.group()[::2] for m in RE_WRUN.finditer(text)]
    wide = "\n".join(wruns)
    scan_text(fs, text, "ascii", names)
    scan_text(fs, wide, "utf16", names)
    for d, n in fs.imports:
        if RE_PF.fullmatch(n):
            fs.add("pf", f"{n} (imported from {d.lower()})", "import")
    # vendor words and text only matter in a file that is about GL
    if fs.has_gl() or fs.gl_exports():
        scan_runs(fs, (m.group() for m in RE_RUN.finditer(text)), "ascii")
        scan_runs(fs, wruns, "utf16")
    if fs.role() in ("imports OpenGL", "binds OpenGL by name"):
        for r in wruns:
            if RE_UPROP.fullmatch(r):
                fs.add("cvar", r, "utf16")
    return fs


def is_pe_head(head):
    if len(head) < 64 or head[:2] != b"MZ":
        return False
    pe, = struct.unpack_from("<I", head, 0x3C)
    return pe + 4 <= len(head) and head[pe:pe + 4] == b"PE\0\0"


CONFIG_EXT = (".ini", ".cfg")


def scan_config(name, text):
    """GL lines of an .ini (sections named like OpenGL in full, other lines naming
    OpenGL; of an .ini whose own name contains "opengl", a renderer's hardware
    table, its section names and its first section's keys) or a .cfg
    (Quake-engine GL settings)."""
    out = []
    section = ""
    first = None
    glini = name.lower().endswith(".ini") and "opengl" in name.lower().replace("\\", "/").rsplit("/", 1)[-1]
    for ln in text.splitlines():
        s = ln.strip()
        if not s or s.startswith((";", "//")):
            continue
        if s.startswith("[") and s.endswith("]"):
            section = s
            if glini:
                out.append(s)
                first = s if first is None else first
            continue
        if glini:
            if section == first or not section:
                out.append(f"{section} {s}" if section else s)
        elif name.lower().endswith(".ini"):
            if "opengl" in section.lower() or "opengl" in s.lower():
                out.append(f"{section} {s}" if section else s)
        elif RE_CVAR.search(s) or "opengl" in s.lower():
            out.append(s)
    return out


class Report:
    def __init__(self, title, root):
        self.title, self.root = title, root
        self.files = []          # FileScan
        self.configs = []        # (name, [lines])
        self.archives = []       # (name, error or None)
        self.unread = []         # (name, why)


def rel(path, root):
    try:
        r = os.path.relpath(path, root)
    except ValueError:
        r = str(path)
    return os.path.basename(str(path)) if r == "." else r


def read_archive(rep, label, opener, names, overlay):
    try:
        with zipfile.ZipFile(opener()) as z:
            members = sorted(z.infolist(), key=lambda i: i.filename.lower())
            for info in members:
                if info.is_dir():
                    continue
                mname = f"{label}!{info.filename}"
                low = info.filename.lower()
                try:
                    if low.endswith(CONFIG_EXT):
                        if info.file_size <= MAX_CONFIG:
                            lines = scan_config(low, z.read(info).decode("latin-1"))
                            if lines:
                                rep.configs.append((mname, lines))
                        continue
                    if info.file_size < 64:
                        continue
                    with z.open(info) as f:
                        head = f.read(4096)
                    if not is_pe_head(head):
                        continue
                    if info.file_size > MAX_MEMBER:
                        rep.unread.append((mname, f"{info.file_size} bytes, over the member limit"))
                        continue
                    rep.files.append(scan_pe_bytes(mname, z.read(info), names, overlay))
                except (zipfile.BadZipFile, NotImplementedError, RuntimeError, OSError, EOFError,
                        ValueError) as e:
                    rep.unread.append((mname, f"{type(e).__name__}: {e}"))
        rep.archives.append((label, None))
    except (zipfile.BadZipFile, OSError, ValueError, EOFError) as e:
        rep.archives.append((label, f"{type(e).__name__}: {e}"))


def scan_file(rep, path, label, names, opts):
    try:
        size = path.stat().st_size
        with open(path, "rb") as f:
            head = f.read(4096)
        low = path.name.lower()
        if low.endswith(CONFIG_EXT) and opts["config"]:
            if size <= MAX_CONFIG:
                lines = scan_config(low, path.read_bytes().decode("latin-1"))
                if lines:
                    rep.configs.append((label, lines))
            return
        if is_pe_head(head):
            rep.files.append(scan_pe_bytes(label, path.read_bytes(), names, opts["overlay"]))
        if opts["archives"] and (head[:4] == b"PK\x03\x04" or is_pe_head(head) or
                                 low.endswith((".zip", ".pk3"))):
            with open(path, "rb") as f:
                if zipfile.is_zipfile(f):
                    read_archive(rep, label, lambda: open(path, "rb"), names, opts["overlay"])
    except OSError as e:
        rep.unread.append((label, f"{type(e).__name__}: {e}"))


def scan_path(root, names, opts, title=None):
    root = Path(root)
    rep = Report(title or root.name or str(root), str(root))
    if root.is_dir():
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames.sort(key=str.lower)
            for fn in sorted(filenames, key=str.lower):
                p = Path(dirpath) / fn
                if p.is_symlink() or not p.is_file():
                    continue
                scan_file(rep, p, rel(p, root), names, opts)
    elif root.is_file():
        scan_file(rep, root, root.name, names, opts)
    else:
        raise SystemExit(f"glstrings: {root}: no such file or directory")
    rep.files.sort(key=lambda f: f.name.lower())
    rep.configs.sort(key=lambda c: c[0].lower())
    return rep


# ------------------------------------------------------------------ output


def bt(names):
    return ", ".join(f"`{n}`" for n in names)


def enc_of(encs):
    e = set(encs) - {"import"}
    if e == {"utf16"}:
        return "UTF-16LE"
    if e == {"ascii", "utf16"}:
        return "ASCII and UTF-16LE"
    return ""


def by_enc(d):
    """{name: encodings} -> [(label, sorted names)], the ASCII-only ones first."""
    groups = {}
    for n, e in d.items():
        groups.setdefault(enc_of(e), []).append(n)
    order = ["", "ASCII and UTF-16LE", "UTF-16LE"]
    return [(k, sorted(groups[k], key=str.lower)) for k in order if k in groups]


def md_list(label, d, out, limit=None):
    if not d:
        return
    parts = []
    for enc, ns in by_enc(d):
        shown = ns if limit is None or len(ns) <= limit else ns[:limit]
        s = ", ".join(f'"{n}"' for n in shown) if label.startswith(("Vendor", "Text", "Messages")) else bt(shown)
        if limit is not None and len(ns) > limit:
            s += f" and {len(ns) - limit} more (--json lists all)"
        parts.append((f"{enc}: " if enc else "") + s)
    out.append(f"- **{label}** ({len(d)}): " + "; ".join(parts))


def file_line(fs):
    v = fs.version
    ver = " ".join(x for x in (v.get("CompanyName"), v.get("ProductName"),
                               v.get("FileVersion") or v.get("FileVersion#")) if x)
    bits = [f"{fs.size} bytes", fs.kind or "not a readable PE", f"linked {fs.linked}" if fs.linked else None,
            f"version: {ver}" if ver else None,
            f"overlay of {fs.overlay} bytes not scanned" if fs.overlay else None,
            f"embedded zip archive of {fs.zipped} bytes not scanned as strings" if fs.zipped else None,
            f"parse error: {fs.error}" if fs.error else None]
    return "; ".join(b for b in bits if b)


def md_file(fs, out, baseline):
    out.append(f"### `{fs.name}`")
    out.append("")
    out.append(file_line(fs) + f"; role: {fs.role() or 'no OpenGL evidence'}.")
    out.append("")
    imps = {}
    for d, n in fs.gl_imports():
        imps.setdefault(d, []).append(n)
    for d in sorted(imps, key=str.lower):
        out.append(f"- **OpenGL imports from {d}** ({len(imps[d])}): {bt(sorted(imps[d], key=str.lower))}")
    ex = fs.gl_exports()
    if ex:
        out.append(f"- **GL exports** ({len(ex)}): {bt(sorted(ex, key=str.lower)[:40])}"
                   + (f" and {len(ex) - 40} more" if len(ex) > 40 else ""))
    for cls in FUNC_CLASSES:
        d = {n: e for n, (c, e) in fs.funcs.items() if c == cls}
        md_list(f"{cls} entry points named", d, out)
    md_list("Extensions", fs.cats["ext"], out)
    md_list("Extensions named without the GL_ prefix", fs.cats["ext_bare"], out)
    md_list("OpenGL modules named", fs.cats["module"], out)
    md_list("Pixel-format functions", fs.cats["pf"], out)
    md_list("GL driver settings", fs.cats["cvar"], out)
    md_list("Other 3D APIs", {n: {"ascii"} for n in fs.api3d()}, out)
    md_list("Vendor and chip strings", fs.cats["vendor"], out, limit=40)
    md_list("Text about OpenGL, pixel formats, drivers", fs.cats["text"], out, limit=40)
    md_list("Messages about requirements and fallbacks", fs.cats["req"], out, limit=40)
    if baseline is not None:
        md_beyond(set(fs.funcs) | set(fs.cats["ext"]), baseline, out)
    md_list("Not counted (filter)", fs.cats["rejected"], out, limit=60)
    out.append("")


def md_beyond(found, baseline, out):
    extra = sorted((n for n in found if n not in baseline), key=str.lower)
    out.append(f"- **Not in the baseline** ({len(extra)}): {bt(extra) if extra else 'none'}")


def grouped(name_files):
    """{name: set(files)} -> [(files tuple, sorted names)], largest file set first."""
    g = {}
    for n, fl in name_files.items():
        g.setdefault(tuple(sorted(fl, key=str.lower)), []).append(n)
    return sorted(((k, sorted(v, key=str.lower)) for k, v in g.items()),
                  key=lambda kv: (-len(kv[0]), [x.lower() for x in kv[0]]))


def md_grouped(label, name_files, out, quote=False, limit=None):
    out.append(f"**{label}** ({len(name_files)})" + ("" if name_files else ": none"))
    out.append("")
    for files, ns in grouped(name_files):
        shown = ns if limit is None or len(ns) <= limit else ns[:limit]
        s = ", ".join(f'"{n}"' for n in shown) if quote else bt(shown)
        if limit is not None and len(ns) > limit:
            s += f" and {len(ns) - limit} more (--json lists all)"
        out.append(f"- {bt(files)} ({len(ns)}): {s}")
    if name_files:
        out.append("")


def collect(files, get):
    d = {}
    for fs in files:
        for n in get(fs):
            d.setdefault(n, set()).add(fs.name)
    return d


def aggregate_json(rep, gl_files):
    def cat(get):
        return {n: sorted(f) for n, f in sorted(collect(gl_files, get).items())}
    return {
        "functions": {cls: cat(lambda fs, c=cls: [n for n, (k, _) in fs.funcs.items() if k == c])
                      for cls in FUNC_CLASSES},
        "imports": cat(lambda fs: [f"{d} {n}" for d, n in fs.gl_imports()]),
        **{c: cat(lambda fs, c=c: fs.cats[c]) for c in FileScan.CATS},
        "api3d": cat(lambda fs: fs.api3d()),
    }


def md_aggregate(rep, out, show_all, baseline):
    gl_files = [f for f in rep.files if f.has_gl()]
    out.append(f"## {rep.title}")
    out.append("")
    extra = f", {len(rep.archives)} archive(s) read" if rep.archives else ""
    out.append(f"`{rep.root}`: {len(rep.files)} PE file(s) read, {len(gl_files)} with OpenGL evidence{extra}.")
    out.append("")
    listed = rep.files if show_all else gl_files
    api3d = collect(rep.files, lambda fs: fs.api3d())
    if listed:
        out.append("| File | Bytes | Linked (UTC) | Version | Role |")
        out.append("| --- | --- | --- | --- | --- |")
        for fs in listed:
            v = fs.version
            ver = " ".join(x for x in (v.get("ProductName"), v.get("FileVersion") or v.get("FileVersion#")) if x)
            out.append(f"| `{fs.name}` | {fs.size} | {fs.linked or '-'} | {ver or '-'} | "
                       f"{fs.role() or 'no OpenGL evidence'}{'; ' + fs.error if fs.error else ''} |")
        out.append("")
    for name, why in rep.archives:
        if why:
            out.append(f"- archive `{name}` not readable: {why}")
    for name, why in rep.unread:
        out.append(f"- `{name}` not read: {why}")
    if any(w for _, w in rep.archives) or rep.unread:
        out.append("")
    if not gl_files:
        out.append("No OpenGL evidence in any PE file." + (
            f" Other 3D APIs: {bt(sorted(api3d))}." if api3d else ""))
        out.append("")
        md_configs(rep, out)
        return
    imps = {}
    for fs in gl_files:
        for d, n in fs.gl_imports():
            imps.setdefault(d.lower(), {}).setdefault(n, set()).add(fs.name)
    if not imps:
        out.append("**OpenGL imports**: none")
        out.append("")
    for d in sorted(imps):
        md_grouped(f"OpenGL imports from {d}", imps[d], out)
    impl = [fs for fs in gl_files if fs.role() == "OpenGL implementation"]
    for fs in impl:
        ex = fs.gl_exports()
        ngl = len([n for n in ex if n.startswith("gl")])
        drv = sorted(n for n in ex if n.startswith("Drv"))
        out.append(f"`{fs.name}` is an OpenGL implementation ({ngl} gl* exports, "
                   f"{len(drv)} ICD Drv* exports{': ' + bt(drv[:4]) + ' ...' if drv else ''}): its "
                   "strings are what it provides, not what the game asks for, and are left out below.")
        out.append("")
    clients = [fs for fs in gl_files if fs not in impl]
    for cls in FUNC_CLASSES:
        md_grouped(f"{cls} entry points named", collect(
            clients, lambda fs, c=cls: [n for n, (k, _) in fs.funcs.items() if k == c]), out)
    md_grouped("Extensions", collect(clients, lambda fs: fs.cats["ext"]), out)
    bare = collect(clients, lambda fs: fs.cats["ext_bare"])
    if bare:
        md_grouped("Extensions named without the GL_ prefix", bare, out)
    md_grouped("OpenGL modules named", collect(gl_files, lambda fs: fs.cats["module"]), out)
    md_grouped("Pixel-format functions (imported or named)", collect(clients, lambda fs: fs.cats["pf"]), out)
    md_grouped("GL driver settings named", collect(clients, lambda fs: fs.cats["cvar"]), out)
    md_grouped("Other 3D APIs (all PE files)", api3d, out)
    md_grouped("Vendor and chip strings", collect(clients, lambda fs: fs.cats["vendor"]), out, quote=True, limit=40)
    md_grouped("Text about OpenGL, pixel formats, drivers", collect(clients, lambda fs: fs.cats["text"]), out,
               quote=True, limit=40)
    md_grouped("Messages about requirements and fallbacks", collect(clients, lambda fs: fs.cats["req"]), out,
               quote=True, limit=40)
    if baseline is not None:
        found = set()
        for fs in clients:
            found |= set(fs.funcs) | set(fs.cats["ext"])
        md_beyond(found, baseline, out)
        out.append("")
    md_configs(rep, out)
    md_grouped("Not counted (filter)", collect(gl_files, lambda fs: fs.cats["rejected"]), out, limit=60)


def md_configs(rep, out):
    if not rep.configs:
        return
    out.append("**GL settings in configuration files**")
    out.append("")
    for name, lines in rep.configs:
        shown = lines[:60]
        more = f" and {len(lines) - 60} more lines (--json lists all)" if len(lines) > 60 else ""
        out.append(f"- `{name}`: " + "; ".join(f"`{s}`" for s in shown) + more)
    out.append("")


def md_overview(reps, out):
    out.append("| Game | PE files | With OpenGL evidence | OpenGL files (role) | Entry points | Extensions | Other 3D APIs |")
    out.append("| --- | --- | --- | --- | --- | --- | --- |")
    for rep in reps:
        gl_files = [f for f in rep.files if f.has_gl()]
        clients = [f for f in gl_files if f.role() != "OpenGL implementation"]
        funcs = set().union(*[set(f.funcs) for f in clients]) if clients else set()
        exts = set().union(*[set(f.cats["ext"]) for f in clients]) if clients else set()
        api = sorted(set().union(*[f.api3d() for f in rep.files])) if rep.files else []
        roles = ", ".join(f"`{f.name}` ({f.role()})" for f in gl_files) or "none"
        out.append(f"| {rep.title} | {len(rep.files)} | {len(gl_files)} | {roles} | {len(funcs)} | "
                   f"{len(exts)} | {', '.join(api) or '-'} |")
    out.append("")


def load_baseline(path):
    names = set()
    for ln in Path(path).read_text().splitlines():
        s = ln.split("#", 1)[0].strip()
        names.update(s.split())
    return names


def main(argv):
    opts = {"aggregate": False, "archives": False, "overlay": False, "all": False, "json": False,
            "config": False}
    title = baseline = None
    gl11 = Path(__file__).resolve().parents[2] / "gl" / "gen" / "gl11.in"
    paths = []
    it = iter(argv)
    for a in it:
        if a in ("--aggregate", "--archives", "--overlay", "--all", "--json"):
            opts[a[2:]] = True
        elif a == "--title":
            title = next(it, None)
        elif a == "--baseline":
            baseline = load_baseline(next(it, ""))
        elif a == "--gl11":
            gl11 = Path(next(it, ""))
        elif a in ("-h", "--help"):
            print(__doc__)
            return 0
        elif a.startswith("--"):
            print(f"glstrings: unknown option {a}", file=sys.stderr)
            return 2
        else:
            paths.append(a)
    if not paths:
        print(__doc__, file=sys.stderr)
        return 2
    if not gl11.is_file():
        print(f"glstrings: {gl11}: the GL 1.1 entry list is missing (--gl11)", file=sys.stderr)
        return 2
    names = Names(load_gl11(gl11))
    opts["config"] = opts["aggregate"]
    reps = [scan_path(p, names, opts, title if len(paths) == 1 else None) for p in paths]
    if opts["json"]:
        js = []
        for rep in reps:
            gl_files = [f for f in rep.files if f.has_gl()]
            r = {"title": rep.title, "root": rep.root,
                 "files": [f.to_json() for f in (rep.files if opts["all"] else gl_files)],
                 "pe_files_read": len(rep.files), "configs": dict(rep.configs),
                 "archives": dict(rep.archives), "unread": dict(rep.unread)}
            if opts["aggregate"]:
                r["aggregate"] = aggregate_json(rep, [f for f in gl_files if f.role() != "OpenGL implementation"])
            js.append(r)
        json.dump(js, sys.stdout, indent=1, sort_keys=True)
        print()
        return 0
    out = []
    if opts["aggregate"]:
        if len(reps) > 1:
            md_overview(reps, out)
        for rep in reps:
            md_aggregate(rep, out, opts["all"], baseline)
    else:
        for rep in reps:
            for fs in rep.files:
                if fs.has_gl() or opts["all"]:
                    md_file(fs, out, baseline)
            for name, why in rep.unread:
                out.append(f"- `{name}` not read: {why}")
    sys.stdout.write("\n".join(out).rstrip("\n") + "\n" if out else "")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
