/*
 * capfmt.h - the line formats of the PsDebug 0x100000 capture (capture.c
 * writes them through hal_log, which puts "nv50hal: " in front;
 * tools/gapcheck reads them, and its self-test writes them with printf).
 * Free of Windows types. Every argument is an unsigned long (DWORD); bit
 * patterns (floats, tokens, raw bytes) are hex.
 *
 * A session (one Direct3D context) is a full dump, then frame records:
 *
 *   cap begin REC draw N tick MS psdebug X skip N ctx ID      full dump
 *   cap draw REC op OP pt PT nprims N ni N istride S lo L hi H nv N rec W..
 *   cap view REC rt W H vp X Y W H z ZMIN ZMAX                when changed
 *   cap rs REC ID=V ...                                       when changed
 *   cap shader vs H serial N fvf X ps H serial N
 *   cap lay streams X vregs X decl X / cap el ... / cap strm ...
 *   cap decl N, cap declt OFF T.. ; cap vs N, cap vst ..; cap ps N, cap pst ..
 *   cap c I X Y Z W                                           all, then changed ones
 *   cap ib BYTES bytes, cap ibx OFF HEX..; cap vb S BYTES bytes, cap vbx S OFF HEX..
 *   cap sum ib X vb X..; cap end REC
 *   cap frame REC draw N tick MS same|changed..               frame record
 *     (cap draw, cap view, cap rs, cap c as above) cap fend REC
 *   cap hr REC Y:X+LEN ...; cap holes REC colour C runs N px N  at the Flip after REC
 *
 * Later draws, every DX8 draw after a ps 1.4 draw on its render target
 * until the Flip (what may cover the cracks the water leaves), K = 1, 2 ..:
 *
 *   cap blkib B bytes N istride S, cap blkibx B OFF HEX..   a data block, once
 *   cap blkvb B stream S stride X bytes N, cap blkvbx B S OFF HEX..
 *   cap vsh SERIAL decl N code N, cap vshd SERIAL OFF T.., cap vshc ..   once per serial
 *   cap later REC K vs SERIAL fvf X ps SERIAL blk B          B ~0: no data
 *   cap ldraw REC K op .. (as cap draw)
 *     (cap view, cap rs, cap c where they changed; cap ffm REC K with
 *     WORLD VIEW PROJECTION, 48 hex floats, for fixed function) cap lend REC K
 *   cap clear REC rt W H flags F colour C z Z zfmt X         every clear
 */
#ifndef NV50HAL_CAPFMT_H
#define NV50HAL_CAPFMT_H

#define CAPF_BEGIN  "cap begin %lu draw %lu tick %lu psdebug %lx skip %lu ctx %lu"
#define CAPF_FRAME  "cap frame %lu draw %lu tick %lu %s"
#define CAPF_DRAW   "cap draw %lu op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu rec %s"
#define CAPF_VIEW   "cap view %lu rt %lu %lu vp %lu %lu %lu %lu z %08lx %08lx"
#define CAPF_RS     "cap rs %lu%s"              /* " ID=V" pairs, ID decimal, V hex */
#define CAPF_SHADER "cap shader vs %lx serial %lu fvf %lx ps %lx serial %lu"
#define CAPF_STRM   "cap strm %lu stride %lu bytes %lu avail %lu handle %lu%s"
#define CAPF_CONST  "cap c %lu %08lx %08lx %08lx %08lx"
#define CAPF_TOKENS "cap %s %lu %s"             /* declt / vst / pst, the offset, hex words */
#define CAPF_BYTES  "cap %s %lu %s"             /* ibx / "vbx S", the offset, hex bytes */
#define CAPF_END    "cap end %lu"
#define CAPF_FEND   "cap fend %lu"
#define CAPF_HR     "cap hr %lu%s"              /* " Y:X+LEN" runs */
#define CAPF_HOLES  "cap holes %lu colour %06lx runs %lu px %lu%s"
#define CAPF_BLKIB  "cap blkib %lu bytes %lu istride %lu"
#define CAPF_BLKVB  "cap blkvb %lu stream %lu stride %lu bytes %lu"
#define CAPF_VSH    "cap vsh %lu decl %lu code %lu"
#define CAPF_LATER  "cap later %lu %lu vs %lu fvf %lx ps %lu blk %lu"
#define CAPF_LDRAW  "cap ldraw %lu %lu op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu rec %s"
#define CAPF_FFM    "cap ffm %lu %lu %s"
#define CAPF_LEND   "cap lend %lu %lu"
#define CAPF_CLEAR  "cap clear %lu rt %lu %lu flags %lx colour %08lx z %08lx zfmt %lx"

#endif
