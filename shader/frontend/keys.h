/*
 * keys.h - fixed-function shader keys (DESIGN.md, "Fixed-function keys").
 * Keys are hashed byte-for-byte for the program cache, so they must be
 * fully initialised (memset 0 then fill) and contain no padding surprises:
 * every field is a u8 or u32 and the struct is packed by hand.
 */
#ifndef NV50_SH_KEYS_H
#define NV50_SH_KEYS_H

#include "nv50core/types.h"

#define FF_MAX_STAGES 8
#define FF_MAX_LIGHTS 8

struct ffvs_key {
    u8 lighting;                 /* D3DRS_LIGHTING */
    u8 light_type[FF_MAX_LIGHTS];/* 0 off, 1 point, 2 spot, 3 directional */
    u8 specular;                 /* D3DRS_SPECULARENABLE */
    u8 local_viewer;
    u8 normalize_normals;
    u8 color_vertex;
    u8 diffuse_src, specular_src, ambient_src, emissive_src;  /* D3DMCS_* */
    u8 vertex_blend;             /* D3DRS_VERTEXBLEND: 0..3 weights, 4 = tweening */
    u8 indexed_blend;
    u8 fog_mode;                 /* vertex fog: D3DFOG_* */
    u8 range_fog;
    u8 has_normal, has_diffuse, has_specular, has_psize;
    u8 xyzrhw;                   /* pre-transformed: pass-through with viewport inverse */
    u8 point_sprite, point_scale;
    u8 clip_planes;              /* bitmask */
    u8 texcoord_count;           /* in the vertex format */
    u8 texgen[FF_MAX_STAGES];    /* D3DTSS_TCI_* source per stage */
    u8 textransform[FF_MAX_STAGES]; /* D3DTTFF_* flags */
    u8 texcoord_index[FF_MAX_STAGES];
    u8 pad[1];
};

struct ffps_key {
    u8 stage_count;
    u8 color_op[FF_MAX_STAGES], color_arg1[FF_MAX_STAGES], color_arg2[FF_MAX_STAGES], color_arg0[FF_MAX_STAGES];
    u8 alpha_op[FF_MAX_STAGES], alpha_arg1[FF_MAX_STAGES], alpha_arg2[FF_MAX_STAGES], alpha_arg0[FF_MAX_STAGES];
    u8 result_arg[FF_MAX_STAGES];      /* D3DTA_CURRENT or D3DTA_TEMP */
    u8 tex_type[FF_MAX_STAGES];        /* 0 none, 1 2D, 2 cube, 3 volume */
    u8 tex_coord_src[FF_MAX_STAGES];
    u8 bump_env[FF_MAX_STAGES];        /* BUMPENVMAP / LUMINANCE on this stage */
    u8 specular_add;                   /* D3DRS_SPECULARENABLE adds specular after stages */
    u8 fog_table_mode;                 /* table fog: D3DFOG_* */
    u8 fog_enable;
    u8 alpha_test_in_shader;           /* only when hardware alpha test cannot match */
    u8 pad[3];
};

#endif /* NV50_SH_KEYS_H */
