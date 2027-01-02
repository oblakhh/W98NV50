# Shader fixtures

Here you find the shader compiler's semantic test cases, the fixtures:
D3D assembly with inputs and hand-derived expected outputs. Each `*.txt` file
holds test cases run by `build/shader/tests/test_fixtures` (part of
`make test`): D3D assembly is assembled by `tools/gen/d3dasm.c`, parsed
by `sh_parse_tokens`, executed by the CPU interpreter, and the outputs
are compared with hand-computed values. The same cases run through the
NV50 backend on the ISA simulator (`test_nv50_fixtures`) and on the card
(`build/shader-gpu fixtures`, `make hw-test`, `shader/tests/gpu/README.md`).

| File | Cases |
| --- | --- |
| `00_smoke.txt` | one shader end to end |
| `01_ps_arith.txt` | ps 1.x arithmetic, one behaviour a case |
| `02_ps_modifiers.txt` | source and result modifiers |
| `03_ps_coissue.txt` | co-issue and its parallel reads |
| `04_ps_tex13.txt` | ps 1.0-1.3 texture addressing (`tex`, `texbem`, the `texm3x*` family, ...) |
| `05_ps_tex14.txt` | ps_1_4: `texld`, `texcrd`, `texkill`, `texdepth`, `bem`, `phase` |
| `06_vs.txt` | vs_1_0 / vs_1_1 instructions |
| `07_errors.txt` | the token-level and version errors the parser has to report |
| `08_real.txt` | shaders in the style of DX8-era games and the DX8.1 SDK samples |
| `09_ir.txt` | the golden printed IR for representative shaders |
| `10_epilogue.txt` | the stages appended behind a shader: fog, clip planes, point size, dither, sharpened alpha |

The format:

```
# comment
=== name of the test case
asm:
    ps_1_1                    ; D3D asm, see tools/gen/d3dasm.h
    tex t0
    mul r0, t0, c0
.                             ; a line with a single '.' ends a block
opt projected 0               ; ps 1.0-1.3 D3DTTFF_PROJECTED on stage 0
opt textype 3 cube            ; texture type bound to ps 1.x stage 3 (2d, cube, 3d)
opt maxvalue 8                ; ps 1.x register range (PixelShader1xMaxValue)
opt level 2                   ; accepted shader model level
opt vsconst 96                ; vs float constants available
opt fog linear                ; ps 1.x fog epilogue: none, factor, specalpha, linear, exp, exp2 (sh_parse_opts.ps_fog)
opt clip 0x5                  ; vs 1.x clip-plane epilogue: D3DRS_CLIPPLANEENABLE bits (sh_parse_opts.vs_clip_mask)
opt dither 565                ; ps 1.x 16-bpp dither epilogue: none, 565, 555, 444 (sh_parse_opts.ps_dither)
opt dblend srcalpha           ; with opt dither: its form for a blended draw, none or srcalpha (sh_parse_opts.ps_dblend)
opt a2c 4 128                 ; ps 1.x sharpened alpha epilogue: width (1..254, deriv), the smallest 8-bit alpha the test passes (sh_parse_opts.ps_a2c)
opt psize 1                   ; vs 1.x point size clamp epilogue (sh_parse_opts.vs_psize_clamp; range in aux 8)
c0 = 0.5 0.5 0.5 1            ; float constant (fewer values repeat the last)
v0 = 1 0 0 1                  ; vs: v# input; ps: colour input
t1 = 0.25 0.75 0 1            ; ps: texture coordinate set 1
fog = 0.5                     ; ps: the FOG0 input of a fog epilogue (vertex fog factor); unset reads 0
pos = 0 0 0.3 0.5             ; ps: the fragment position input (window x y z, 1 / w) of table fog and dither
aux 16 = 0 1 0 1              ; an aux c-space vec4 (ir.h IR_AUX_*: 16 fog colour, 17 fog params, 18 depth select; vs 0-7 clip planes, 8 point size range)
tex 0 2d 2x2 point wrap = r g b a | r g b a | ...     texels, x fastest
tex 3 cube 1x1 point clamp = +X | -X | +Y | -Y | +Z | -Z
bumpenv 1 = m00 m01 m10 m11 [lscale loffset]
tol 1e-4                      ; comparison tolerance (default 1e-5 abs/rel)
expect oC0 = 0.25 0.5 0 1     ; justification after ';' is mandatory
expect oT0.xy = 0.5 1         ; masked comparison
expect oDepth.x = 0.5
expect discard | nodiscard
expect error RULE "substring" ; parse must fail with SH_ERR_RULE and this text
expect ir                     ; exact printed IR follows, until '.'
    ; ir v1 ...
.
```

Outputs: `oPos oD0 oD1 oT0..oT7 oFog oPts oClip0..oClip7` (vs), `oC0 oDepth` (ps).
Values accept `inf`, `-inf`, `nan` and fractions like `1/3`.

Every expected value is derived by hand from the D3D instruction
definitions (see `shader/ir/design.md` for the semantics and the
sources), and the justification on each `expect` line says how.
Interpreter output goes into an expectation only once it is derived
independently, since the interpreter is what these files test.
