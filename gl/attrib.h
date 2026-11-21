/* SPDX-License-Identifier: MIT */
/*
 * attrib.h - what attrib.c (docs/history/plans/gl11-plan.md WP2) tells its host
 * test about the attribute groups: the field table of struct gl_state and
 * the group of each enable. test_gl_attrib.c checks with them that every
 * field of struct gl_state has exactly one group (or is an enable word,
 * restored bit by bit), so a field added without a row fails `make test`.
 */
#ifndef NV50_GL_ATTRIB_H
#define NV50_GL_ATTRIB_H

#include "gl_int.h"

/* a field of struct gl_state and the glPushAttrib group it belongs to
 * (GL 1.1 tables 6.5-6.33, the Attribute column); group 0: an enable word
 * (en, unit_en, eval_en), restored a bit at a time by gl_attrib_cap_group */
struct gl_attrib_field {
    u16 off, size;
    u8 align;
    u32 group;
    const char *name;
};
extern const struct gl_attrib_field gl_attrib_fields[];
extern const u32 gl_attrib_nfields;

/* the group of enable `cap` (enum gl_cap) besides GL_ENABLE_BIT; 0: none */
u32 gl_attrib_cap_group(int cap);

#endif /* NV50_GL_ATTRIB_H */
