/*
 * capfmt.h - the line formats of the PsDebug 0x100000 capture (capture.c
 * writes them through hal_log, which puts "nv50hal: " in front;
 * tools/gapcheck reads them, and its self-test writes them with printf).
 * Free of Windows types. Every argument is an unsigned long (DWORD); bit
 * patterns (floats, tokens, raw bytes) are hex.
 *
 * A session (one Direct3D context, from "cap: capture on") is records, one
 * per ps 1.4 draw: a full record for each distinct (indices, vertices),
 * frame records for the rest:
 *
 *   cap clear REC rt W H flags F colour C z Z zfmt X   the target's clears since the record before
 *   cap begin REC draw N tick MS psdebug X skip N ctx ID      full record
 *   cap draw REC op OP pt PT nprims N ni N istride S lo L hi H nv N rec W..
 *   cap view REC rt W H vp X Y W H z ZMIN ZMAX                when changed
 *   cap rs REC ID=V ...                                       when changed
 *   cap shader vs H serial N fvf X ps H serial N
 *   cap lay streams X vregs X decl X / cap el ... / cap strm ...
 *   cap decl N, cap declt OFF T.. ; cap vs N, cap vst ..; cap ps N, cap pst ..
 *   cap c I X Y Z W                                           all, then changed ones
 *   cap ib BYTES bytes, cap ibx OFF HEX..; cap vb S BYTES bytes, cap vbx S OFF HEX..
 *     or, the data kept for later: cap kept BYTES bytes
 *   cap sum ib X vb X..; cap end REC
 *   cap frame REC draw N tick MS sum IB VB..                  frame record
 *     (cap draw, cap view, cap rs, cap c as above) cap fend REC
 *   cap hr REC Y:X+LEN ...; cap holes REC colour C runs N px N, N px scaled   at the Flip after REC
 *
 * Later draws, every DX8 draw after a ps 1.4 draw on its render target
 * until the Flip (what may cover the cracks the water leaves), K = 1, 2 ..;
 * a data block B is named by the FNV-1a sums of its indices and vertices,
 * IB.VB in hex:
 *
 *   cap vsh SERIAL decl N code N, cap vshd SERIAL OFF T.., cap vshc ..   once per serial
 *   cap later REC K vs SERIAL fvf X ps SERIAL blk B
 *   cap ldraw REC K op .. (as cap draw)
 *     (cap view, cap rs, cap c where they changed; cap ffm REC K with
 *     WORLD VIEW PROJECTION, 48 hex floats, for fixed function) cap lend REC K
 *
 * A later draw with the alpha test on also says what decides its alpha
 * (before its cap lend):
 *
 *   cap psh SERIAL code N, cap pshc SERIAL OFF T..       its pixel shader, once per serial
 *   cap pc REC K I X Y Z W                               pixel shader c0..c7 where changed
 *   cap ltex REC K S handle H slot T fmt F w W h H lv N chain M sys 0|1
 *                                    each stage it samples: the texture, our levels, DirectDraw's
 *   cap ltexstop REC K S level L w W h H why ..          the first level of the chain not taken
 *   cap ltic REC K S TIC0..7 TSC0..7                      what the sampler gets, hex
 *   cap lts REC K S ID=V ..                               the stage's states as the runtime sent them
 *
 * and each such texture's levels go with the data (cap texl H.T L w W h H
 * fmt F row R rows N, cap texx H.T L OFF HEX..), or cap texnodata H.T.
 *
 * The data, once each, when the context goes (or CapDataMs after the first
 * record; from then on as seen, inside the full record and before the
 * later draw that first uses a block):
 *
 *   cap flush N copies N bytes
 *   cap data REC, (cap ib .. cap vbx .. as above), cap dend REC   a full record's
 *   cap blkib B bytes N istride S, cap blkibx B OFF HEX..           a block's
 *   cap blkvb B stream S stride X bytes N, cap blkvbx B S OFF HEX..
 *   cap flend MS ms
 *
 * Logs before 2026-11-09 evening: the data inside the full record, blocks
 * numbered and logged as seen, "cap frame ... same|changed", every clear
 * logged with the record before it; gapcheck reads both.
 */
#ifndef NV50HAL_CAPFMT_H
#define NV50HAL_CAPFMT_H

#define CAPF_BEGIN  "cap begin %lu draw %lu tick %lu psdebug %lx skip %lu ctx %lu"
#define CAPF_FRAME  "cap frame %lu draw %lu tick %lu %s"               /* until 2026-11-09 evening */
#define CAPF_FRAMESUM "cap frame %lu draw %lu tick %lu sum %08lx %s"   /* the index sum, the vertex sums per stream */
#define CAPF_DRAW   "cap draw %lu op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu rec %s"
#define CAPF_VIEW   "cap view %lu rt %lu %lu vp %lu %lu %lu %lu z %08lx %08lx"
#define CAPF_RS     "cap rs %lu%s"              /* " ID=V" pairs, ID decimal, V hex */
#define CAPF_SHADER "cap shader vs %lx serial %lu fvf %lx ps %lx serial %lu"
#define CAPF_STRM   "cap strm %lu stride %lu bytes %lu avail %lu handle %lu%s"
#define CAPF_CONST  "cap c %lu %08lx %08lx %08lx %08lx"
#define CAPF_TOKENS "cap %s %lu %s"             /* declt / vst / pst, the offset, hex words */
#define CAPF_BYTES  "cap %s %lu %s"             /* ibx / "vbx S", the offset, hex bytes */
#define CAPF_KEPT   "cap kept %lu bytes"        /* a full record's data, logged later (cap data) */
#define CAPF_END    "cap end %lu"
#define CAPF_FEND   "cap fend %lu"
#define CAPF_HR     "cap hr %lu%s"              /* " Y:X+LEN" runs */
#define CAPF_HOLES  "cap holes %lu colour %06lx runs %lu px %lu%s"
#define CAPF_BLKIB  "cap blkib %08lx.%08lx bytes %lu istride %lu"      /* a block is named by its sums */
#define CAPF_BLKVB  "cap blkvb %08lx.%08lx stream %lu stride %lu bytes %lu"
#define CAPF_BLKNODATA "cap blknodata %08lx.%08lx bytes %lu"           /* not kept, not logged */
#define CAPF_VSH    "cap vsh %lu decl %lu code %lu"
#define CAPF_LATER  "cap later %lu %lu vs %lu fvf %lx ps %lu blk %08lx.%08lx"
#define CAPF_LDRAW  "cap ldraw %lu %lu op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu rec %s"
#define CAPF_FFM    "cap ffm %lu %lu %s"
#define CAPF_LEND   "cap lend %lu %lu"
#define CAPF_CLEAR  "cap clear %lu rt %lu %lu flags %lx colour %08lx z %08lx zfmt %lx"
#define CAPF_FLUSH  "cap flush %lu copies %lu bytes"
#define CAPF_DATA   "cap data %lu"              /* the full record REC's ib / vb lines follow */
#define CAPF_DEND   "cap dend %lu"
#define CAPF_FLEND  "cap flend %lu ms"
#define CAPF_PSH    "cap psh %lu code %lu"
#define CAPF_PC     "cap pc %lu %lu %lu %08lx %08lx %08lx %08lx"
#define CAPF_LTEX   "cap ltex %lu %lu %lu handle %lu slot %lu fmt %s w %lu h %lu lv %lu chain %lu sys %lu"
#define CAPF_LSTOP  "cap ltexstop %lu %lu %lu level %lu w %lu h %lu why %s"
#define CAPF_LTIC   "cap ltic %lu %lu %lu %s"   /* the 8 TIC words, then the 8 TSC words */
#define CAPF_LTS    "cap lts %lu %lu %lu%s"     /* " ID=V" pairs, ID decimal, V hex */
#define CAPF_TEXL   "cap texl %lu.%lu %lu w %lu h %lu fmt %s row %lu rows %lu"
#define CAPF_TEXNODATA "cap texnodata %lu.%lu bytes %lu"

#endif
