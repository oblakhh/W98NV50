# Shader fixtures

Each `*.txt` file holds test cases run by `build/shader/tests/test_fixtures`
(part of `make test`): D3D assembly is assembled by `tools/gen/d3dasm.c`,
parsed by `sh_parse_tokens`, executed by the CPU interpreter, and the
outputs are compared with hand-computed values.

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
c0 = 0.5 0.5 0.5 1            ; float constant (fewer values repeat the last)
v0 = 1 0 0 1                  ; vs: v# input; ps: colour input
t1 = 0.25 0.75 0 1            ; ps: texture coordinate set 1
fog = 0.5                     ; ps: the FOG0 input of a fog epilogue (vertex fog factor); unset reads 0
pos = 0 0 0.3 0.5             ; ps: the fragment position input (window x y z, 1 / w) of table fog and dither
aux 16 = 0 1 0 1              ; an aux c-space vec4 (ir.h IR_AUX_*: 16 fog colour, 17 fog params, 18 depth select; vs 0-7 clip planes)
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
definitions (see `shader/ir/README.md` for the semantics and the sources);
the justification on each `expect` line says how. Never paste interpreter
output into an expectation without deriving it independently - the
interpreter is what these files test.
