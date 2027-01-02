# SPDX-License-Identifier: MIT
# Shaders of d3d8test's phase-6 scenes (d3d8test.c "vertex and pixel
# shaders"). Assembled at build time by tools/gen/d3dasm -h into
# build/win98/d3d8test/shaders.h, one DWORD array per "=== name" block;
# the test has no assembler and the target has no d3dx8.
#
# Vertex shaders take the ortho transform as c0..c3 (one row per dp4 of
# the m4x4: x in pixels -> clip space, see vs_consts() in the test).

=== vs_m4x4_const
vs_1_1
m4x4 oPos, v0, c0
mov oD0, c4

=== vs_a0rel
vs_1_1
m4x4 oPos, v0, c0
mov a0.x, v1.x
mov oD0, c[a0.x + 8]

# v0 FLOAT3 position (less the SHORT2 offset in v2), SKIP(1), v1 UBYTE4
# (x = index of the colour constant), v2 SHORT2 (pixel offset), v3
# D3DCOLOR (multiplies the constant)
=== vs_types
vs_1_1
mov r0, v0
add r0.xy, r0, v2
m4x4 oPos, r0, c0
mov a0.x, v1.x
mul oD0, v3, c[a0.x + 8]

=== vs_tex
vs_1_1
m4x4 oPos, v0, c0
mov oT0, v1
mov oD0, c4

=== vs_c5
vs_1_1
m4x4 oPos, v0, c0
mov oD0, c5

=== vs_fog
vs_1_1
m4x4 oPos, v0, c0
mov oD0, c4
mov oFog, c5.x

# points (point_tests): the size from v1.x (a FLOAT1 per vertex)
=== vs_psize
vs_1_1
m4x4 oPos, v0, c0
mov oD0, c4
mov oPts, v1.x

# user clip planes (scene_vs_clip): oPos = the ortho position times c5 =
# (2, 2, 2, 2), the same picture with w = 2, so a plane's w term counts
# with oPos.w (a dp4 with (x, y, z, 1) would cut elsewhere)
=== vs_clipw2
vs_1_1
m4x4 r0, v0, c0
mul oPos, r0, c5
mov oD0, c4

# ---------------------------------------------------------- pixel shaders

=== ps_null
ps_1_1
tex t0
tex t1
mad r0, t1.a, c0, t1

=== ps_vol2
ps_1_1
tex t0
tex t1
mul r0, t0, c0
mad r0, t1, c1, r0

=== ps_vol14
ps_1_4
texld r0, t0.xyz
texld r1, t1.xyz
mul r0, r0, c0
mad r0, r1, c1, r0

=== ps_diffuse
ps_1_1
mov r0, v0

=== ps_mod
ps_1_1
tex t0
mul r0, t0, c0

# Wine d3d9 visual.c constant_clamp_ps_test, shader_code_11 and _14
=== ps_clamp11
ps_1_1
mov r1, c1
add r0, r1, c2

=== ps_clamp14
ps_1_4
def c2, -0.5, 1.25, 2, 1
mov r1, c1
add r0, r1, c2

=== ps_bx2
ps_1_1
mov r0, v0_bx2

=== ps_bias
ps_1_1
mov r0, v0_bias

=== ps_x2
ps_1_1
mov_x2 r0, v0

=== ps_d2
ps_1_1
mov_d2 r0, v0

# the colour half reads the r0.a from before the pair, the alpha half
# writes the one the alpha test sees
=== ps_coissue
ps_1_1
mov r0.a, c0.a
mul r0.rgb, v0, r0.a
+mov r0.a, c1.a

# Wine d3d8 visual.c cnd_test, shader_code_11 and shader_code_14
=== ps_cnd11
ps_1_1
def c0, 1, 0, 0, 0
texcoord t0
mov r0, t0
dp3 r1, r0, c0
mov r0.a, r1.a
cnd r0, r0.a, c1, c2

=== ps_cnd14
ps_1_4
def c0, 0, 0, 0, 1
texcrd r0.xyz, t0
mov r0.a, c0.a
cnd r0, r0, c1, c2

=== ps_lrp
ps_1_1
lrp r0, c0, v0, c1

# Wine d3d9 visual.c texbem_test pixel_shader_code
=== ps_texbem
ps_1_1
tex t0
texbem t1, t0
mov r0, t1

=== ps_texreg2ar
ps_1_1
tex t0
texreg2ar t1, t0
mov r0, t1

=== ps_texm3x2tex
ps_1_1
tex t0
texm3x2pad t1, t0
texm3x2tex t2, t0
mov r0, t2

# Wine d3d9 visual.c texkill_test shader_code_11
=== ps_texkill
ps_1_1
def c0, 1, 0, 0, 1
texkill t0
mov r0, c0

# phase 1: the coordinate set 0 scaled by 1/8 then _x8 back, stage 2
# sampled; phase 2: stage 1 sampled through the r0 coordinates
=== ps_phase
ps_1_4
def c0, 0.125, 0.125, 0.125, 1
texcrd r0.xyz, t0
texld r2, t0
mov r0.a, c0.a
mul_x8 r0.xyz, r0, c0
phase
texld r1, r0
mul r0.rgb, r1, r2
+mov r0.a, c0.a

# Wine d3d9 visual.c texdepth_test shader_code
=== ps_texdepth
ps_1_4
def c1, 0, 0, 1, 1
mov r5, c0
phase
texdepth r5
mov r0, c1

=== ps_tex
ps_1_1
tex t0
mov r0, t0

# a signed texture (Q8W8V8U8) shown as (x + 1) / 2
=== ps_signed
ps_1_1
def c0, 0.5, 0.5, 0.5, 0.5
tex t0
mad r0, t0, c0, c0

=== ps_texm3x3tex
ps_1_1
tex t0
texm3x3pad t1, t0_bx2
texm3x3pad t2, t0_bx2
texm3x3tex t3, t0_bx2
mov r0, t3

# Wine d3d8 visual.c fog_with_shader_test pixel_shader_code
=== ps_v0
ps_1_1
mov r0, v0

=== ps_mulv0c0
ps_1_1
mul r0, v0, c0

# The water of 3DMark2001's Advanced Pixel Shader test, shortened: five
# samples, two of them through computed coordinates, lrp, and c0 read by
# the last instruction, long after the draw was launched (the
# constant-upload scene, docs/history/hardware-2026-12-13.md 2026-11-08)
=== ps_race
ps_1_4
texld r0, t0
texcrd r1.xyz, t1
texcrd r2.xyz, t2
add r1.xy, r1, r0
add r2.xy, r2, r0
phase
texld r1, r1
texld r2, r2
texld r3, t3
texld r4, t4
mul r3, r3, r4
lrp r0, r3, r2, r1
mul r0, r0, c0
