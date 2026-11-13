<!-- Phase 6 plan, drafted 2026-11-07 by a Fable planning agent from the
code and docs at commit 80118f1, reviewed and adopted by the working
session. "V" = verified by reading, "I" = inferred. Steps P0-P7 follow the
D-step pattern: each small, done when its check passes on the card, the
result in docs/hw/STATUS.md. Caps are set last in each step (CLAUDE.md
rule 1). -->

# Phase 6 plan: vertex shaders 1.1, pixel shaders 1.1-1.4 (2026-11-07)

Scope (DESIGN.md "Scope decision", CLAUDE.md): vs 1.1 and ps 1.1-1.4, the full
DX8.1 feature level; no sm2/3. Exit (DESIGN.md phased plan): 3DMark2001 SE and
most of the game list.

"V" = verified by reading the code/docs; "I" = inferred.

## 1. What already exists (V)

Shader compiler (`shader/`):
- `shader/frontend/d3dsm.c` translates vs_1_0/1_1 and ps_1_0..1_4 completely:
  opcode table lines 59-112 holds every sm1 op incl. texbem/texbeml, texreg2ar/
  gb/rgb, texm3x2pad/tex/depth, texm3x3pad/tex/spec/vspec, texdp3/texdp3tex,
  texkill, texdepth, bem, phase, cnd, cmp, lrp; all source modifiers (bias, bx2,
  x2, dz/dw, complement, negate), result shifts _x2.._d8, _sat, co-issue, ps1
  register range (`dst.range`), ps1 constant clamp [-1,1] (line 689), a0.x with
  floor (858), relative constant reads only on c# (495), register limits
  (max_r/max_v/max_c/max_t; ps c0-c7), ps1.4 phase rules (phase2, r# as texcrd
  source only in phase 2, texdepth r5 in phase 2 only), texm3x sequences
  checked. Versions above level fail with SH_ERR_LEVEL/UNSUPPORTED.
- `sh_parse_opts` (shader.h:59): level, ps1_tex_target[8], ps1_projected,
  ps1_max_value (0 = per version: 1.0 for 1.0-1.3, 8.0 for 1.4), vs_max_const
  (0 = 256). IR README §10: a HAL advertising ps 1.4 must pass 8.0 for every 1.x
  shader (Wine cnd_test relies on it).
- Backend: sm1 straight-line code, textures 2D/cube/3D, depth output
  (`fp_depth_reg`), discard, relative addressing (16-bit address arithmetic,
  out-of-range reads 0: measured by `shader-gpu assume cbound`, STATUS 11-03).
  Constant contract backend/nv50/README.md §1: user c-space 0, aux c-space 1
  (bump-env), `sh_nv50_build_user_cb` patches defs and clamps.
- Tests: fixtures 01-09 (26+25+14+43+35+47+34+8+5 cases), all 160 fixture
  programs match bit-for-bit on the card (`make hw-test`, phase 4 gate
  2026-11-03); 08_real.txt has BumpWaves-style texbem, DotProduct3, ps_1_4
  per-pixel lighting, texm3x3spec BumpEarth style, two-bone skinning with
  a0, lit/expp/logp. `tools/gen/d3dasm.c` assembles D3D text to tokens
  (Linux only; portable C).

HAL (`hal32/d3d/`):
- DX8-level driver: GetDriverInfo2 answers DXVERSION, GETD3DCAPS8, format
  list (init.c:253-299); `caps8()` has no shader versions (VertexShaderVersion /
  PixelShaderVersion 0, nothing set).
- dp2.c execute8 (645-747): CREATEVERTEXSHADER -> decl_create (393): parses
  the declaration into D3DVLAYOUT; `dwCodeSize != 0` -> "has shader code (no
  vertex shaders advertised)" and the handle is marked not ok. CREATEPIXELSHADER
  only logged (note8). SETPIXELSHADER with a handle: note8. *SHADERCONST and
  DELETEPIXELSHADER: default branch, nothing. decl8 table: 512 entries, shared
  data, keyed (ctx id, handle).
- draw.c `d3d_parse_decl` (307): all D3DVSDT types mapped to NV50 attribute
  formats (FLOAT1-4, D3DCOLOR, UBYTE4 USCALED, SHORT2/4 SSCALED), SKIP
  advances the offset, CONSTMEM skipped (4*count DWORDs), EXT skipped,
  tessellator refused. Elements are placed by *fixed-function semantic*
  (D3DVSDE_POSITION.. TEXCOORD7), not by v#.
- draw.c prepare (757): always builds FF keys (`vs_is_ff = ps_is_ff = 1`),
  get_prog (169) compiles FF keys into a 160-entry PROG cache keyed by FF key
  bytes (key[] sized to the FF keys), code in 512 KB segments per stage
  (G3D_SEG_SIZE), cache_reset when full. bind_streams (393) matches
  `vp->info.in[k].sem/sem_index` to layout elements (`elem_for`), attribute =
  `in[k].hw`; missing inputs get (0,0,0,1) / diffuse white.
- vs_constants (464): FF constant image (screen scale, ambient, fog, points,
  T&L); ps_constants (495): TEXTUREFACTOR, FOGCOLOR, fog params; bump-env aux
  buffer 2 when `bumpenv_mask`.
- Texture binding: only stages up to the first COLOROP DISABLE get
  `tex_target` (prepare, 778-780) and samplers bound by `fp->info.sampler_mask`.
- State blocks (dp2.c 861-1115): raw token copies, CAPTURE rewrites RS, TSS,
  viewport, zrange, material, transforms, lights, clip planes, SETVERTEXSHADER,
  streams, indices; shaders' constants and SETPIXELSHADER "as recorded"
  (1047). One recording at a time, arena 1 MB.
- `ff_d3d_state` (keys.h:296) has vs_is_ff, ps_is_ff, vs_writes_fog;
  ffkeys.c build_ps 215-220: with a programmable VS, table fog is dropped
  (`FF_UNSUP_TABLE_FOG_VS`), vertex fog uses oFog if `vs_writes_fog`;
  build_vs 259: with a programmable PS the FF VS outputs every declared
  texcoord set (and generated ones). So FF-VS + user PS and user VS + FF PS
  are already designed for in the key builder (V), untested in the HAL (I).

IR / sh_nv50 I/O:
- vs inputs: with dcl (DX9-style vs_1_1) semantic = dcl usage; without dcl
  (DX8 vs_1_1) semantic = IR_SEM_GENERIC, index = v# (d3dsm.c 484-485).
  `struct ir_io` keeps d3d_reg/d3d_index (ir.h:294), but `sh_nv50_varying`
  (shader.h:94) exposes only sem/sem_index/hw. The HAL binds by semantic, so a
  dcl'd shader cannot be bound by v# today -> add d3d_index to the varying
  (SH_NV50_INFO_VERSION bump).
- Backend README §2: "Position x/y/z, VPOS and VFACE inputs are not
  translated yet" -> no fragment depth for table fog behind a VS / after a PS
  (FF.md §8 gaps).

DDI structures (hal32/ddi/d3dhal9x.h 727-794): D3DHAL_DP2CREATEVERTEXSHADER
{dwHandle, dwDeclSize, dwCodeSize} + decl + code; D3DHAL_DP2VERTEXSHADER
{dwHandle} for SET/DELETE (bit 0 clear = FVF); D3DHAL_DP2SETVERTEXSHADERCONST
{dwRegister, dwCount} + dwCount float4; CREATEPIXELSHADER {dwHandle,
dwCodeSize} + code; DP2PIXELSHADER {dwHandle}; SETPIXELSHADERCONST same as vs.
The walker (dp2.c 87-118) already sizes all of them.

Targets available:
- DX8.1 SDK binaries: the DX8.1 SDK install (not in the repository), DXF/DXSDK/samples/Multimedia/
  Direct3D/bin/*.exe; shader sources ../Media/*.vsh/*.psh (V): all vs.1.0/1.1
  with mov/mul/add/mad/dp3/dp4/m4x4/m3x3/min/max/rsq/rcp/frc (Ripple, Blend,
  DolphinTween*, SeaFloor*, bumpshader*, fogshader*); ps.1.1 only:
  fogpixshader.psh (def, tex, sub, mad, dp3), shadowbumpshader.psh (tex, add).
  MFCPixelShader embeds six ps.1.0 effects (tex, mov, add, mul, mad, lrp).
  No ps 1.2-1.4 anywhere in the SDK samples: 1.4 coverage must come from
  3DMark2001's Advanced Pixel Shader test and our own tests.
- tests/sdk/README.md D7 table: BumpSelfShadow, MFCPixelShader, VolumeFog need
  pixel shaders; VertexShader (sw vp), DolphinVS, SkinnedMesh (mixed) run
  through the runtime's software VP today.
- 3DMark2001 SE: Nature, Pixel Shader, Advanced Pixel Shader "not supported";
  Vertex Shader test runs through the runtime's software shader (58.2 fps).
- UT2003 demo: software vertex processing today.
- Wine references in ref/: dlls/d3d8/tests/visual.c (fog_with_shader_test
  1430, cnd_test 1741, test_vshader_input 8184, test_specular_shaders 12251),
  dlls/d3d9/tests/visual.c (texbem_test 3440, texdepth_test 5242, texkill_test
  5465, constant_clamp_ps_test 6379, cnd_test 6675, fog_with_shader_test 2972,
  test_table_fog_zw 20324), dlls/wined3d/shader_sm1.c, glsl_shader.c.

## 2. Steps (each: what / done when)

P0 Compiler side, on Linux, then `make hw-test` (card on vfio-pci, VM off)
  a. `sh_nv50_varying.d3d_index` (+ d3d_reg) from ir_io; bump
     SH_NV50_INFO_VERSION; test_nv50 checks it.
  b. ps epilogue option: `sh_parse_opts.ps_fog` {mode, table?} appends the FF
     fog blend (FF.md §5 formulas, FOG0 input as factor or, with the FP
     position input of (c), depth) to a ps_1_x module; `vs_writes_fog` stays
     the FF-PS path. **Done 2026-11-07** (shader/frontend/fog.c, constants
     in the aux c-space IR_AUX_FOG*, fixtures 10_epilogue.txt; the mode
     comes from `ff_fog_mode`, shared with the FF pixel key).
  c. Backend: fragment position z/w input (Mesa nv50_fragprog_assign_slots,
     interpolant 0 is position.w already) -> IR_SEM_POSITION input in FP; the
     FF PS table-fog depth source and (b) use it; closes FF_UNSUP_TABLE_FOG_VS.
     **Done on Linux 2026-11-07** (backend README §2; FF key `fog_pos`,
     test_ff `test_fog_behind_vs`); **card check pending**: `make hw-test`
     runs the 10_epilogue fixtures (position z at w = 1; the runner skips
     1/w != 1) and the FF suite.
  d. vs epilogue for user clip planes: CLIPDIST k = dp4(oPos, plane k) (D3D8:
     planes are in clip space when a VS is bound; V: Wine stateblock.c keeps
     them untransformed with a vs, glsl_shader.c dots them with gl_Position).
     **Done 2026-11-07** (`sh_parse_opts.vs_clip_mask`, planes in the vertex
     aux c-space; fixtures 10_epilogue.txt).
  e. Fixtures: the 14 SDK .vsh/.psh as 08_real cases (hand-derived
     expectations), a ps_1_1 + fog epilogue case, a table-fog-behind-VS case,
     a dcl'd vs_1_1 case bound by v#.
  Done when: make test and make hw-test pass with the new cases on the card.

P1 HAL vertex shaders
  - New shader table `vsh8[]` (ctx, handle): layout by v# (16 D3DVELEM, SKIP
    and every D3DVSDT type allowed), CONSTMEM constants (apply at
    SETVERTEXSHADER into ctx->vs_const), token copy or compiled PROG. Extend
    PROG key to a token hash (sha/FNV of tokens + opts) with a `kind` field;
    raise MAX_PROGS / eviction policy later when the log shows resets.
  - SETVERTEXSHADER handle with code: ctx->vs_prog, ff.vs_is_ff = 0,
    ff.vs_writes_fog from info.out; prepare(): use the user VP, still build the
    FF PS key; bind_streams by d3d_index (GENERIC v#).
  - SETVERTEXSHADERCONST: ctx->vs_const[256][4], dirty VSCONST;
    vs_constants(): for a user VS upload the app constants through
    sh_nv50_build_user_cb (defs patched; const_rel -> 256 vec4).
  - Caps last: VertexShaderVersion D3DVS_VERSION(1,1), MaxVertexShaderConst
    256 (CB is 64 KB; the fixtures address c255; DX8 minimum is 96).
  - d3d8test: token arrays generated at build time by tools/gen/d3dasm into a
    header (the test links only kernel32/user32; no d3dx8): scenes for m4x4
    transform + constant colour, a0.x relative read, SKIP + UBYTE4/SHORT2
    inputs, D3DVSD_CONST, oD0 saturation, oFog + vertex fog, shader + FF PS
    texturing, DeleteVertexShader and handle reuse, pure decl handle still
    working. CPU-exact rectangles as today.
  Done when: d3d8test vs scenes 0 failures; VertexShader.exe, DolphinVS,
  SkinnedMesh (hw vp) right in fbdump; 3DMark2001 Vertex Shader test runs on
  the card (score moves from the software path).

P2 HAL pixel shaders
  - CREATEPIXELSHADER: copy tokens (cap e.g. 4 KB) per (ctx, handle); compile
    at draw with opts {ps1_tex_target from bound textures, ps1_projected from
    TTFF per stage, ps1_max_value 8.0}; cache key = tokens hash + opts.
  - SETPIXELSHADER: ff.ps_is_ff = 0; prepare(): bind textures for every
    sampler in sampler_mask regardless of COLOROP DISABLE (today the loop
    stops at the first disabled stage); FF VS key picks texcoord outputs from
    the declaration (ffkeys 259).
  - SETPIXELSHADERCONST: ctx->ps_const[8][4] -> buffer 1 via
    sh_nv50_build_user_cb (clamped). Bump-env aux buffer as now.
  - Fog epilogue (P0b) when FOGENABLE; specular add: D3D does NOT add
    specular after a pixel shader (I; check Wine wined3d state.c /
    glsl_shader.c and d3d8 test_specular_shaders before relying on it).
  - Caps last: PixelShaderVersion D3DPS_VERSION(1,4), MaxPixelShaderValue
    8.0.
  - d3d8test: ps_1_1 modulate (tex t0, mul r0,t0,c0), constant clamp (c0=2 ->
    1), _bx2/_bias/_x2/_d2, co-issue, cnd, lrp, texbem with BUMPENVMAT,
    texreg2ar, texm3x2tex, texkill (discard rectangle), ps_1_4 phase with
    texld r# / texcrd / _x8, texdepth and texm3x2depth against Z compare,
    projected tex (TTFF COUNT3|PROJECTED) for 1.0-1.3, cube target type
    change recompile, fog after ps. Expectations exact (texel centres).
  Done when: d3d8test ps scenes 0 failures; MFCPixelShader's six effects,
  BumpSelfShadow, VolumeFog right (fbdump); 3DMark2001 Pixel Shader and
  Advanced Pixel Shader run and look right.

P3 State blocks and lifetime
  - sb_capture rewrites SETVERTEXSHADERCONST / SETPIXELSHADERCONST /
    SETPIXELSHADER from the context arrays (today "as recorded");
    SETVERTEXSHADER already captured.
  - DELETE while bound (keep PROG until the next SET), handles per context,
    forget on ContextDestroy (d3d_decl_forget), table-full logging.
  - d3d8test: D3DSBT_ALL capture of constants and shader handles; a block
    recorded with shaders and applied.
  Done when: d3d8test passes; OPENPOINTS §2 "shader constants not refreshed
  by CAPTURE" removed.

P4 Fog/depth completion on the card
  - P0c on the HAL: table fog behind a user VS (DX8 games), fog after ps.
    HAL side done 2026-11-07 (draw.c: `ps_fog` / `vs_clip_mask` in UKEY,
    fog constants for both program kinds, aux buffers 2 (pixel) and 3
    (vertex clip planes)); the depth select follows the projection matrix
    and the depth range as for the FF path.
  - d3d8test fog scenes: FOGTABLEMODE LINEAR with a vs_1_1; FOGVERTEXMODE with
    oFog; fog with ps_1_1 (port of Wine fog_with_shader_test cases).
  Done when: scenes pass; FF.md §8 entries closed.

P5 Targets
  - 3DMark2001 SE: enable all tests (Nature, Vertex Shader, Pixel Shader,
    Advanced Pixel Shader); default benchmark completes; frames by fbdump,
    owner watches on the monitor; score in tests/games.md.
  - UT2003 demo switches to hardware VP (caps); Max Payne 2 (games disk);
    the DX8 titles "to choose" with the owner.
  Done when: 3DMark2001 complete with all tests right; the game list entries
  updated.

P6 DX9 interface check (decide, small)
  - A d3d9 build of a d3d8test scene with a vs_1_1/ps_1_1 on the 9.0c
    runtime: which tokens arrive at the DX8-level driver (CREATEVERTEXSHADER
    with decl+code, or nothing / failure)? If DX9 apps' shaders do not reach
    a DX8-level driver, decide with the owner whether GETD3DCAPS9 + the DX9
    tokens (CREATEVERTEXSHADERDECL/FUNC, SETVERTEXSHADERDECL/FUNC, D3DVERTEXELEMENT9
    parsing: hal32/ddi/d3dhal9x.h 870-879) are in phase 6 or later
    ("DX9 applications run on the DX8-level device", DESIGN.md).
  Done when: the answer is in docs/ddi/open-questions.md and docs/open-points.md.

P7 Gate: STATUS.md entry, owner sign-off; DESIGN/OPENPOINTS/README updates.

## 3. Risks and open questions

1. Runtime behaviour change once VertexShaderVersion != 0: hardware VP
   devices stop getting software-transformed vertices for shaders; MIXED
   devices switch per D3DRS_SOFTWAREVERTEXPROCESSING; does the runtime still
   refuse SKIP / non-FVF declaration types for fixed-function use? Settle:
   d3d8test probes on the card (as the 2026-11-07 probe did).
2. DX9 applications on a DX8-level driver (P6): unknown token path. Settle:
   experiment with a d3d9 test program + HAL token log.
3. Program cache: 160 PROG entries, 512 KB code per stage, FF keys and shader
   programs sharing; games create hundreds of shaders (UT2003). Settle: count
   in the HAL log; LRU over the code heap if resets show up during play.
4. Specular add and fog with pixel shaders (semantics). Settled 2026-11-07
   from Wine (Windows-recorded data): no specular add after a pixel shader
   (d3d8 test_specular_shaders: vs + ps + SPECULARENABLE = 0x7f00), the FF
   pixel program behind a vs does add it (0x7f3f); fog after a ps < 3.0 is
   the FF stage (glsl_shader.c ps epilogue, fog_with_shader_test: oFog is
   the factor as is, table mode wins with the fragment depth, no oFog =
   fully fogged). d3d8test cases still to write (P4).
5. ps 1.x range: 1.1 shaders get [-8,8] when 1.4 is advertised (IR README
   §10, Wine cnd_test); confirmed behaviour of real hardware only through
   Wine's measurements. Accept.
6. Table-fog depth: fragment position input not translated (backend README
   §2). Settle in P0c with a fixture on the card.
7. Clip planes with a user VS: plane space (clip space in DX8 when a VS is
   bound; V: Wine stateblock.c / glsl_shader.c, 2026-11-07) and the VS
   epilogue (done, P0d). Still to test: a ClipMirror-like scene with a VS
   on the card.
8. Point sprites / point size with a user VS (oPts): MaxPointSize 1 until
   2026-11-09, the runtime emulates for software VP only (I). Implemented
   2026-11-09 (hal32/README.md "Design decisions taken for points"): VP
   point size with the oPts clamp epilogue, sprite rasterization and the
   sprite coordinate replacement; d3d8test `points:` scenes. Settle in the
   VM: those scenes, then PointSprites.exe with hardware VP and 3DMark2001's
   Point Sprites test.
9. Vertex attribute formats for UBYTE4 (USCALED) and D3DCOLOR in shader
   inputs: formats exist in the decl parser; never fetched on the card for
   vertex shaders. Settle: d3d8test skinning-index scene.
10. Shader tables are shared across processes and freed only at
    ContextDestroy (same as decl8; OPENPOINTS §2 lifetime items).
11. Wine d3d8 visual tests cannot run on Win98 as is; port individual cases
    into d3d8test (CPU expectations from the tests' documented values).
12. dcl'd vs_1_1 code inside DX8 CREATEVERTEXSHADER (DX9 apps converted by
    the runtime): binding by v# needs P0a; also whether the runtime strips
    dcl tokens. Settle with P6's experiment.
