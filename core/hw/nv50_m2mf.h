/*
 * nv50_m2mf.h - NV50_M2MF (class 0x5039) methods
 *
 * GENERATED FILE, DO NOT EDIT.
 * Generator: core/hw/gen/gen_regs.py (run `make gen`; `make test` fails if stale)
 * Input:     core/hw/gen/rnndb, envytools rnndb snapshot at commit
 *            f102b82381f3f11cee113d16374c87091db039d9
 * Variant:   chipset G92, obj-class G80_M2MF
 * Offsets are method addresses (byte offsets within a subchannel).
 *
 * Naming: every macro is <P>_<rnndb full name>, <P> being this header's
 * prefix (here: NV50_M2MF). The rnndb full name is the path of element names
 * from the domain down joined with '_'; rnndb's own variant prefix (G80_,
 * G84_3D_, ...) is dropped because each header holds exactly one variant.
 *   <P>_<REG>                  offset of a register or method
 *   <P>_<REG>(i0, ...)         offset of an indexed one; <P>_<REG>__ESIZE is
 *                              the stride, <P>_<REG>__LEN the element count
 *   <P>_<REG>_<FIELD>__MASK    bitfield mask, in register position
 *   <P>_<REG>_<FIELD>__SHIFT   bitfield low bit
 *   <P>_<REG>_<FIELD>          single-bit boolean field: its mask
 *   <P>_<REG>_<FIELD>_<VALUE>  enum value, already shifted into position
 *   ..__SHR                    the field holds (value >> SHR)
 *   ..__MIN/__MAX/__ALIGN      limits recorded in rnndb
 * Values of a shared rnndb enum or bitset (one defined once and referenced
 * by many registers) are in nv50_defs.h; the comment on the field names it.
 * 16-bit code: indexed MMIO macros (prefix NV) use unsigned long constants
 * (0x...UL), so they do not overflow a 16-bit int; indexed class-method
 * macros stay plain int, and gen_regs.py fails if one could exceed 0x7fff.
 *
 * rnndb files contributing to this header:
 *   fifo/nv_object.xml
 *   nv_defs.xml
 *   graph/nv_m2mf.xml
 *
 * The rnndb these definitions come from is Copyright (C) 2006 and later
 * by the following authors (rnndb copyright.xml):
 *   Artur Huillet <arthur.huillet@free.fr> (ahuillet)
 *   Ben Skeggs (darktama, darktama_)
 *   B. R. <koala_br@users.sourceforge.net> (koala_br)
 *   Carlos Martin <carlosmn@users.sf.net> (carlosmn)
 *   Christoph Bumiller <e0425955@student.tuwien.ac.at> (calim, chrisbmr)
 *   Dawid Gajownik <gajownik@users.sf.net> (gajownik)
 *   Dmitry Baryshkov
 *   Dmitry Eremin-Solenikov <lumag@users.sf.net> (lumag)
 *   EdB <edb_@users.sf.net> (edb_)
 *   Erik Waling <erikwailing@users.sf.net> (erikwaling)
 *   Francisco Jerez <currojerez@riseup.net> (curro)
 *   Ilia Mirkin <imirkin@alum.mit.edu> (imirkin)
 *   jb17bsome <jb17bsome@bellsouth.net> (jb17bsome)
 *   Jeremy Kolb <kjeremy@users.sf.net> (kjeremy)
 *   Laurent Carlier <lordheavym@gmail.com> (lordheavy)
 *   Luca Barbieri <luca@luca-barbieri.com> (lb, lb1)
 *   Maarten Maathuis <madman2003@gmail.com> (stillunknown)
 *   Marcelina Kościelnicka <mwk@0x04.net> (mwk)
 *   Mark Carey <mark.carey@gmail.com> (careym)
 *   Matthieu Castet <matthieu.castet@parrot.com> (mat-c)
 *   nvidiaman <nvidiaman@users.sf.net> (nvidiaman)
 *   Patrice Mandin <patmandin@gmail.com> (pmandin, pmdata)
 *   Pekka Paalanen <pq@iki.fi> (pq, ppaalanen)
 *   Peter Popov <ironpeter@users.sf.net> (ironpeter)
 *   Richard Hughes <hughsient@users.sf.net> (hughsient)
 *   Rudi Cilibrasi <cilibrar@users.sf.net> (cilibrar)
 *   Serge Martin
 *   Simon Raffeiner
 *   Stephane Loeuillet <leroutier@users.sf.net> (leroutier)
 *   Stephane Marchesin <stephane.marchesin@gmail.com> (marcheu)
 *   sturmflut <sturmflut@users.sf.net> (sturmflut)
 *   Sylvain Munaut <tnt@246tNt.com>
 *   Victor Stinner <victor.stinner@haypocalc.com> (haypo)
 *   Wladmir van der Laan <laanwj@gmail.com> (miathan6)
 *   Younes Manton <younes.m@gmail.com> (ymanton)
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial
 * portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE COPYRIGHT OWNER(S) AND/OR ITS SUPPLIERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 * WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
#ifndef NV50_M2MF_H
#define NV50_M2MF_H

#include "hw/nv50_defs.h"

/* Class id of obj-class G80_M2MF (fifo/nv_object.xml); the methods below
 * are the ones rnndb lists for that class on chipset G92. */
#define NV50_M2MF_CLASS                                 0x00005039

#define NV50_M2MF_SUBCHAN                               0x00000000

#define NV50_M2MF_SUBCHAN_OBJECT                        0x00000000

#define NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_HIGH        0x00000010

#define NV50_M2MF_SUBCHAN_SEMAPHORE_ADDRESS_LOW         0x00000014

#define NV50_M2MF_SUBCHAN_SEMAPHORE_SEQUENCE            0x00000018

#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER             0x0000001c
#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION__MASK 0x0000000f
#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION__SHIFT 0
#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_ACQUIRE_EQUAL 0x00000001
#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_RELEASE 0x00000002
#define NV50_M2MF_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_ACQUIRE_GEQUAL 0x00000004

#define NV50_M2MF_SUBCHAN_NOTIFY_INTR                   0x00000020

#define NV50_M2MF_SUBCHAN_WRCACHE_FLUSH                 0x00000024

#define NV50_M2MF_SUBCHAN_REF_CNT                       0x00000050

#define NV50_M2MF_SUBCHAN_DMA_SEMAPHORE                 0x00000060

#define NV50_M2MF_SUBCHAN_SEMAPHORE_OFFSET              0x00000064

#define NV50_M2MF_SUBCHAN_SEMAPHORE_ACQUIRE             0x00000068

#define NV50_M2MF_SUBCHAN_SEMAPHORE_RELEASE             0x0000006c

#define NV50_M2MF_SUBCHAN_YIELD                         0x00000080

#define NV50_M2MF_GRAPH                                 0x00000000

#define NV50_M2MF_GRAPH_NOP                             0x00000100

#define NV50_M2MF_GRAPH_NOTIFY                          0x00000104
#define NV50_M2MF_GRAPH_NOTIFY_WRITE                    0x00000000
#define NV50_M2MF_GRAPH_NOTIFY_WRITE_AND_AWAKEN         0x00000001

#define NV50_M2MF_GRAPH_SERIALIZE                       0x00000110

#define NV50_M2MF_GRAPH_PM_TRIGGER                      0x00000140

#define NV50_M2MF_DMA_NOTIFY                            0x00000180

#define NV50_M2MF_DMA_BUFFER_IN                         0x00000184

#define NV50_M2MF_DMA_BUFFER_OUT                        0x00000188

#define NV50_M2MF_LAYOUT_IN                             0x00000200
#define NV50_M2MF_LAYOUT_IN_BLOCKLINEAR                 0x00000000
#define NV50_M2MF_LAYOUT_IN_PITCH                       0x00000001

#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN             0x00000204
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_GOB_HEIGHT__MASK 0x0000f000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_GOB_HEIGHT__SHIFT 12
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_GOB_HEIGHT_TESLA_4 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_GOB_HEIGHT_FERMI_8 0x00001000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_DEPTH__MASK 0x00000f00
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_DEPTH__SHIFT 8
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_DEPTH__MIN  0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_DEPTH__MAX  0x00000005
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_HEIGHT__MASK 0x000000f0
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_HEIGHT__SHIFT 4
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_HEIGHT__MIN 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_HEIGHT__MAX 0x00000005
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_WIDTH__MASK 0x0000000f
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_WIDTH__SHIFT 0
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_WIDTH__MIN  0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_IN_WIDTH__MAX  0x00000001

#define NV50_M2MF_BLOCKLINEAR_PITCH_IN                  0x00000208

#define NV50_M2MF_BLOCKLINEAR_HEIGHT_IN                 0x0000020c

#define NV50_M2MF_BLOCKLINEAR_DEPTH_IN                  0x00000210

#define NV50_M2MF_BLOCKLINEAR_POSITION_IN_Z             0x00000214

#define NV50_M2MF_BLOCKLINEAR_POSITION_IN               0x00000218
#define NV50_M2MF_BLOCKLINEAR_POSITION_IN_X__MASK       0x0000ffff
#define NV50_M2MF_BLOCKLINEAR_POSITION_IN_X__SHIFT      0
#define NV50_M2MF_BLOCKLINEAR_POSITION_IN_Y__MASK       0xffff0000
#define NV50_M2MF_BLOCKLINEAR_POSITION_IN_Y__SHIFT      16

#define NV50_M2MF_LAYOUT_OUT                            0x0000021c
#define NV50_M2MF_LAYOUT_OUT_BLOCKLINEAR                0x00000000
#define NV50_M2MF_LAYOUT_OUT_PITCH                      0x00000001

#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT            0x00000220
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_GOB_HEIGHT__MASK 0x0000f000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_GOB_HEIGHT__SHIFT 12
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_GOB_HEIGHT_TESLA_4 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_GOB_HEIGHT_FERMI_8 0x00001000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_DEPTH__MASK 0x00000f00
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_DEPTH__SHIFT 8
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_DEPTH__MIN 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_DEPTH__MAX 0x00000005
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_HEIGHT__MASK 0x000000f0
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_HEIGHT__SHIFT 4
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_HEIGHT__MIN 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_HEIGHT__MAX 0x00000005
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_WIDTH__MASK 0x0000000f
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_WIDTH__SHIFT 0
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_WIDTH__MIN 0x00000000
#define NV50_M2MF_BLOCKLINEAR_DIMENSIONS_OUT_WIDTH__MAX 0x00000001

#define NV50_M2MF_BLOCKLINEAR_PITCH_OUT                 0x00000224

#define NV50_M2MF_BLOCKLINEAR_HEIGHT_OUT                0x00000228

#define NV50_M2MF_BLOCKLINEAR_DEPTH_OUT                 0x0000022c

#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT_Z            0x00000230

#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT              0x00000234
#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT_X__MASK      0x0000ffff
#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT_X__SHIFT     0
#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT_Y__MASK      0xffff0000
#define NV50_M2MF_BLOCKLINEAR_POSITION_OUT_Y__SHIFT     16

#define NV50_M2MF_OFFSET_IN_HIGH                        0x00000238

#define NV50_M2MF_OFFSET_OUT_HIGH                       0x0000023c

#define NV50_M2MF_OFFSET_IN                             0x0000030c

#define NV50_M2MF_OFFSET_OUT                            0x00000310

#define NV50_M2MF_PITCH_IN                              0x00000314

#define NV50_M2MF_PITCH_OUT                             0x00000318

#define NV50_M2MF_LINE_LENGTH_IN                        0x0000031c

#define NV50_M2MF_LINE_COUNT                            0x00000320

#define NV50_M2MF_FORMAT                                0x00000324
#define NV50_M2MF_FORMAT_INPUT_INC__MASK                0x000000ff
#define NV50_M2MF_FORMAT_INPUT_INC__SHIFT               0
#define NV50_M2MF_FORMAT_INPUT_INC_1                    0x00000001
#define NV50_M2MF_FORMAT_INPUT_INC_2                    0x00000002
#define NV50_M2MF_FORMAT_INPUT_INC_4                    0x00000004
#define NV50_M2MF_FORMAT_INPUT_INC_8                    0x00000008
#define NV50_M2MF_FORMAT_INPUT_INC_16                   0x00000010
#define NV50_M2MF_FORMAT_OUTPUT_INC__MASK               0x0000ff00
#define NV50_M2MF_FORMAT_OUTPUT_INC__SHIFT              8
#define NV50_M2MF_FORMAT_OUTPUT_INC_1                   0x00000100
#define NV50_M2MF_FORMAT_OUTPUT_INC_2                   0x00000200
#define NV50_M2MF_FORMAT_OUTPUT_INC_4                   0x00000400
#define NV50_M2MF_FORMAT_OUTPUT_INC_8                   0x00000800
#define NV50_M2MF_FORMAT_OUTPUT_INC_16                  0x00001000

#define NV50_M2MF_BUF_NOTIFY                            0x00000328

#endif /* NV50_M2MF_H */
