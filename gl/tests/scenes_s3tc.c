/* SPDX-License-Identifier: MIT */
/*
 * scenes_s3tc.c - the scenes of S3TC (docs/plans/s3tc-plan.md section 5;
 * GL 1.3 3.8.1, 3.8.3, 6.1.3, 6.1.4, GL_EXT_texture_compression_s3tc,
 * GL_S3_s3tc, GL_ARB_texture_compression): the group `s3tc` (WP2's raw
 * scenes formats, rgb-rgba, levels, nonsquare, subimage, getcompressed,
 * getteximage, texlevel, cube, proxy, errors, filter, border, list, mixed,
 * big, arb-names; WP3's encoding scenes encode, encode-sub, copytex,
 * generic, s3-names, replaced). Written against the GL API and judged
 * against GL's rules (scenes_int.h).
 *
 * Each scene runs while its row is given: s3tc/formats and the other
 * format scenes while GL_EXT_texture_compression_s3tc is (in
 * GL_EXTENSIONS, or pending under GL_OPT_EXT_TEST in gl-gpu and
 * test_gl_scenes), s3tc/s3-names while GL_S3_s3tc is, s3tc/arb-names while
 * the seven ARB entries are given (gls_gl's CompressedTex*ARB). A scene
 * whose row is not in force prints "not offered" and judges nothing, as a
 * later version's scene does (gls_core). The decode models take
 * gl/tests/dxtref.h: the card's decode while gls.dxt_card is 1 (gl-gpu,
 * gltest, test_gl_scenes), the extension's appendix with a tolerance of 1
 * while it is 0 (gl-ref: Mesa's truncation). The table is empty until WP2
 * fills it.
 */
#include "scenes_int.h"

const struct gls_scene gls_scenes_s3tc[] = {
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_s3tc(struct gls *e)
{
    (void)e;
}
