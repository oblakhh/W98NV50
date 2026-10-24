/*
 * nv50_regs.h - G92 MMIO registers (BAR0 byte offsets)
 *
 * GENERATED FILE, DO NOT EDIT.
 * Generator: core/hw/gen/gen_regs.py (run `make gen`; `make test` fails if stale)
 * Input:     core/hw/gen/rnndb, envytools rnndb snapshot at commit
 *            f102b82381f3f11cee113d16374c87091db039d9
 * Variant:   chipset G92
 * Selection: PMC, PBUS, PPEEPHOLE, PTIMER, PFB, PFIFO, PFIFO_FLUSH, USER_DMA, PGRAPH, PDISPLAY.INTR_* (rnndb NV_MMIO paths)
 *
 * Naming: every macro is <P>_<rnndb full name>, <P> being this header's
 * prefix (here: NV). The rnndb full name is the path of element names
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
 *   bus/pmc.xml
 *   nvchipsets.xml
 *   bus/pbus.xml
 *   g80_defs.xml
 *   bus/ptimer.xml
 *   fifo/g80_pfifo.xml
 *   memory/g80_pfb.xml
 *   memory/nv_pfb.xml
 *   graph/g80_pgraph/pgraph.xml
 *   graph/g80_pgraph/tpc.xml
 *   graph/g80_pgraph/mpc.xml
 *   graph/g80_pgraph/mp.xml
 *   display/g80_pdisplay.xml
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
#ifndef NV50_REGS_H
#define NV50_REGS_H

#include "hw/nv50_defs.h"

/* Chipset these registers were filtered for (nvchipsets.xml). */
#define NV_CHIPSET_G92                                  0x00000092

#define NV_PMC                                          0x00000000
#define NV_PMC__ESIZE                                   0x00001000

#define NV_PMC_ID                                       0x00000000
#define NV_PMC_ID_STEPPING__MASK                        0x000000ff
#define NV_PMC_ID_STEPPING__SHIFT                       0
#define NV_PMC_ID_DEVICE_ID__MASK                       0x000f8000
#define NV_PMC_ID_DEVICE_ID__SHIFT                      15
#define NV_PMC_ID_CHIPSET__MASK                         0x1ff00000  /* chipset id, see NV_CHIPSET_G92 */
#define NV_PMC_ID_CHIPSET__SHIFT                        20
#define NV_PMC_ID_FOUNDRY__MASK                         0xe0000000
#define NV_PMC_ID_FOUNDRY__SHIFT                        29
#define NV_PMC_ID_FOUNDRY_TSMC                          0x00000000
#define NV_PMC_ID_FOUNDRY_UMC                           0x20000000
#define NV_PMC_ID_FOUNDRY_IBM                           0x40000000

#define NV_PMC_ENDIAN                                   0x00000004

#define NV_PMC_BOOT_2                                   0x00000008

#define NV_PMC_INTR_HOST                                0x00000100
#define NV_PMC_INTR_HOST_PVPE                           0x00000001
#define NV_PMC_INTR_HOST_PMEDIA                         0x00000010
#define NV_PMC_INTR_HOST_PFIFO                          0x00000100
#define NV_PMC_INTR_HOST_PGRAPH                         0x00001000
#define NV_PMC_INTR_HOST_PCIPHER                        0x00004000
#define NV_PMC_INTR_HOST_PBSP                           0x00008000
#define NV_PMC_INTR_HOST_PVP2                           0x00020000
#define NV_PMC_INTR_HOST_PTIMER                         0x00100000
#define NV_PMC_INTR_HOST_PNVIO                          0x00200000
#define NV_PMC_INTR_HOST_PDISPLAY                       0x04000000
#define NV_PMC_INTR_HOST_PBUS                           0x10000000
#define NV_PMC_INTR_HOST_PPCI                           0x20000000
#define NV_PMC_INTR_HOST_SOFTWARE                       0x80000000

#define NV_PMC_INTR_EN_HOST                             0x00000140
#define NV_PMC_INTR_EN_HOST_HARDWARE                    0x00000001
#define NV_PMC_INTR_EN_HOST_SOFTWARE                    0x00000002

#define NV_PMC_INTR_LN_HOST                             0x00000160

#define NV_PMC_ENABLE                                   0x00000200
#define NV_PMC_ENABLE_UNK0                              0x00000001
#define NV_PMC_ENABLE_PVPE                              0x00000002
#define NV_PMC_ENABLE_PMEDIA                            0x00000010
#define NV_PMC_ENABLE_PFIFO                             0x00000100
#define NV_PMC_ENABLE_PGRAPH                            0x00001000
#define NV_PMC_ENABLE_PCIPHER                           0x00004000
#define NV_PMC_ENABLE_PBSP                              0x00008000
#define NV_PMC_ENABLE_PTIMER                            0x00010000
#define NV_PMC_ENABLE_PVP2                              0x00020000
#define NV_PMC_ENABLE_PFB                               0x00100000
#define NV_PMC_ENABLE_PGRAPH_CHSW                       0x00200000
#define NV_PMC_ENABLE_PMPEG_CHSW                        0x00400000
#define NV_PMC_ENABLE_UNUSED2_CHSW                      0x00800000
#define NV_PMC_ENABLE_PVP2_CHSW                         0x01000000
#define NV_PMC_ENABLE_PCIPHER_CHSW                      0x02000000
#define NV_PMC_ENABLE_PBSP_CHSW                         0x04000000
#define NV_PMC_ENABLE_UNK27                             0x08000000
#define NV_PMC_ENABLE_UNK28                             0x10000000
#define NV_PMC_ENABLE_PDISPLAY                          0x40000000
#define NV_PMC_ENABLE_UNK31                             0x80000000

#define NV_PMC_VRAM_HIDE_LOW                            0x00000300
#define NV_PMC_VRAM_HIDE_LOW_ADDR__MASK                 0x1fffffff
#define NV_PMC_VRAM_HIDE_LOW_ADDR__SHIFT                0
#define NV_PMC_VRAM_HIDE_LOW_ENABLE                     0x80000000

#define NV_PMC_VRAM_HIDE_HIGH                           0x00000304

#define NV_PBUS                                         0x00001000
#define NV_PBUS__ESIZE                                  0x00001000

#define NV_PBUS_DEBUG_1                                 0x00001084
#define NV_PBUS_DEBUG_1_FUSE_READOUT_ENABLE             0x00000800

#define NV_PBUS_DEBUG_6                                 0x00001098
#define NV_PBUS_DEBUG_6_HWSQ_ENABLE                     0x00000008
#define NV_PBUS_DEBUG_6_HWSQ_OVERRIDE_MODE__MASK        0x00000010
#define NV_PBUS_DEBUG_6_HWSQ_OVERRIDE_MODE__SHIFT       4
#define NV_PBUS_DEBUG_6_HWSQ_OVERRIDE_MODE_READ_NORMAL  0x00000000
#define NV_PBUS_DEBUG_6_HWSQ_OVERRIDE_MODE_READ_OVERRIDE 0x00000010
#define NV_PBUS_DEBUG_6_CLOCK_GATING_1588               0x00000020
#define NV_PBUS_DEBUG_6_CLOCK_GATING_1590               0x00000040

#define NV_PBUS_INTR                                    0x00001100
#define NV_PBUS_INTR_MMIO_FAULT                         0x00000008
#define NV_PBUS_INTR_PEEPHOLE_W_PAIR_MISMATCH           0x00001000
#define NV_PBUS_INTR_THERM_ALARM                        0x00010000
#define NV_PBUS_INTR_USER                               0x04000000

#define NV_PBUS_INTR_EN                                 0x00001140
#define NV_PBUS_INTR_EN_MMIO_FAULT                      0x00000008
#define NV_PBUS_INTR_EN_PEEPHOLE_W_PAIR_MISMATCH        0x00001000
#define NV_PBUS_INTR_EN_THERM_ALARM                     0x00010000
#define NV_PBUS_INTR_EN_USER                            0x04000000

#define NV_PBUS_INTR_USER0_TRIGGER                      0x00001150

#define NV_PBUS_INTR_USER0_SCRATCH(i0)                  (0x00001154UL + 0x4UL*(i0))
#define NV_PBUS_INTR_USER0_SCRATCH__ESIZE               0x00000004
#define NV_PBUS_INTR_USER0_SCRATCH__LEN                 0x00000004

#define NV_PBUS_HWSQ                                    0x00001300

#define NV_PBUS_HWSQ_ENTRY_POINT                        0x00001304
#define NV_PBUS_HWSQ_ENTRY_POINT_0__MASK                0x000000ff
#define NV_PBUS_HWSQ_ENTRY_POINT_0__SHIFT               0
#define NV_PBUS_HWSQ_ENTRY_POINT_1__MASK                0x0000ff00
#define NV_PBUS_HWSQ_ENTRY_POINT_1__SHIFT               8
#define NV_PBUS_HWSQ_ENTRY_POINT_2__MASK                0x00ff0000
#define NV_PBUS_HWSQ_ENTRY_POINT_2__SHIFT               16
#define NV_PBUS_HWSQ_ENTRY_POINT_3__MASK                0xff000000
#define NV_PBUS_HWSQ_ENTRY_POINT_3__SHIFT               24

#define NV_PBUS_HWSQ_STATUS                             0x00001308
#define NV_PBUS_HWSQ_STATUS_A__MASK                     0x0000ffff
#define NV_PBUS_HWSQ_STATUS_A__SHIFT                    0
#define NV_PBUS_HWSQ_STATUS_A_IP__MASK                  0x000000ff
#define NV_PBUS_HWSQ_STATUS_A_IP__SHIFT                 0
#define NV_PBUS_HWSQ_STATUS_A_ACTIVE                    0x00000100
#define NV_PBUS_HWSQ_STATUS_A_IP_HIGH                   0x00000400

#define NV_PBUS_HWSQ_TRIGGER                            0x0000130c
#define NV_PBUS_HWSQ_TRIGGER_TYPE__MASK                 0x00000001
#define NV_PBUS_HWSQ_TRIGGER_TYPE__SHIFT                0
#define NV_PBUS_HWSQ_TRIGGER_TYPE_ABORT                 0x00000000
#define NV_PBUS_HWSQ_TRIGGER_TYPE_START                 0x00000001
#define NV_PBUS_HWSQ_TRIGGER_ENTRY_POINT__MASK          0x0000000c
#define NV_PBUS_HWSQ_TRIGGER_ENTRY_POINT__SHIFT         2

#define NV_PBUS_HWSQ_FLAG_0                             0x00001310
#define NV_PBUS_HWSQ_FLAG_0_VALUE__MASK                 0x0000ffff
#define NV_PBUS_HWSQ_FLAG_0_VALUE__SHIFT                0
#define NV_PBUS_HWSQ_FLAG_0_OVERRIDE__MASK              0xffff0000
#define NV_PBUS_HWSQ_FLAG_0_OVERRIDE__SHIFT             16

#define NV_PBUS_HWSQ_FLAG_1                             0x00001314
#define NV_PBUS_HWSQ_FLAG_1_VALUE__MASK                 0x0000ffff
#define NV_PBUS_HWSQ_FLAG_1_VALUE__SHIFT                0
#define NV_PBUS_HWSQ_FLAG_1_VALUE_FB_PAUSE              0x00000001
#define NV_PBUS_HWSQ_FLAG_1_OVERRIDE__MASK              0xffff0000
#define NV_PBUS_HWSQ_FLAG_1_OVERRIDE__SHIFT             16
#define NV_PBUS_HWSQ_FLAG_1_OVERRIDE_FB_PAUSE           0x00010000

#define NV_PBUS_HWSQ_ENTRY_POINT_HIGH                   0x00001318
#define NV_PBUS_HWSQ_ENTRY_POINT_HIGH_0                 0x00000001
#define NV_PBUS_HWSQ_ENTRY_POINT_HIGH_1                 0x00000100
#define NV_PBUS_HWSQ_ENTRY_POINT_HIGH_2                 0x00010000
#define NV_PBUS_HWSQ_ENTRY_POINT_HIGH_3                 0x01000000

#define NV_PBUS_HWSQ_CODE(i0)                           (0x00001400UL + 0x1UL*(i0))
#define NV_PBUS_HWSQ_CODE__ESIZE                        0x00000001
#define NV_PBUS_HWSQ_CODE__LEN                          0x00000100

#define NV_PBUS_UNK530                                  0x00001530
#define NV_PBUS_UNK530_DYNAMIC_CLOCK_GATING             0x00000080

#define NV_PBUS_HWUNITS_0                               0x00001540
#define NV_PBUS_HWUNITS_0_TPC_MASK__MASK                0x0000ffff
#define NV_PBUS_HWUNITS_0_TPC_MASK__SHIFT               0
#define NV_PBUS_HWUNITS_0_PART_MASK__MASK               0x00ff0000
#define NV_PBUS_HWUNITS_0_PART_MASK__SHIFT              16
#define NV_PBUS_HWUNITS_0_MP_MASK__MASK                 0x0f000000
#define NV_PBUS_HWUNITS_0_MP_MASK__SHIFT                24
#define NV_PBUS_HWUNITS_0_UNK28                         0x10000000
#define NV_PBUS_HWUNITS_0_UNK29                         0x20000000
#define NV_PBUS_HWUNITS_0_VDEC                          0x40000000
#define NV_PBUS_HWUNITS_0_UNK31                         0x80000000

#define NV_PBUS_HWUNITS_1                               0x0000154c
#define NV_PBUS_HWUNITS_1_PCIE_VERSION__MASK            0x00000001
#define NV_PBUS_HWUNITS_1_PCIE_VERSION__SHIFT           0
#define NV_PBUS_HWUNITS_1_PCIE_VERSION_1                0x00000000
#define NV_PBUS_HWUNITS_1_PCIE_VERSION_2                0x00000001
#define NV_PBUS_HWUNITS_1_PCI_CLASS__MASK               0x00000002
#define NV_PBUS_HWUNITS_1_PCI_CLASS__SHIFT              1
#define NV_PBUS_HWUNITS_1_PCI_CLASS_DISPLAY             0x00000000
#define NV_PBUS_HWUNITS_1_PCI_CLASS_MULTIMEDIA          0x00000002
#define NV_PBUS_HWUNITS_1_PDISPLAY                      0x00000004
#define NV_PBUS_HWUNITS_1_UNK3__MASK                    0x00000018
#define NV_PBUS_HWUNITS_1_UNK3__SHIFT                   3
#define NV_PBUS_HWUNITS_1_PBSP                          0x00000020
#define NV_PBUS_HWUNITS_1_PCIPHER                       0x00000040
#define NV_PBUS_HWUNITS_1_PCIE_SPEED__MASK              0x00000080
#define NV_PBUS_HWUNITS_1_PCIE_SPEED__SHIFT             7
#define NV_PBUS_HWUNITS_1_PCIE_SPEED_2_5GT              0x00000000
#define NV_PBUS_HWUNITS_1_PCIE_SPEED_FULL               0x00000080
#define NV_PBUS_HWUNITS_1_UNK8                          0x00000100

#define NV_PBUS_PEEPHOLE_W_CTRL                         0x0000155c
#define NV_PBUS_PEEPHOLE_W_CTRL_PAIR_ADDR_VALID         0x00000001
#define NV_PBUS_PEEPHOLE_W_CTRL_PAIR_DATA_VALID         0x00000002
#define NV_PBUS_PEEPHOLE_W_CTRL_MODE__MASK              0x00000100
#define NV_PBUS_PEEPHOLE_W_CTRL_MODE__SHIFT             8
#define NV_PBUS_PEEPHOLE_W_CTRL_MODE_PAIR               0x00000000
#define NV_PBUS_PEEPHOLE_W_CTRL_MODE_FREEFORM           0x00000100

#define NV_PBUS_HWSQ_EVENTS                             0x00001578
#define NV_PBUS_HWSQ_EVENTS_FB_PAUSED                   0x00000001
#define NV_PBUS_HWSQ_EVENTS_HEAD0_VBLANK                0x00000002
#define NV_PBUS_HWSQ_EVENTS_HEAD0_HBLANK                0x00000004
#define NV_PBUS_HWSQ_EVENTS_HEAD1_VBLANK                0x00000008
#define NV_PBUS_HWSQ_EVENTS_HEAD1_HBLANK                0x00000010

#define NV_PBUS_CLOCK_GATING_2                          0x00001588
#define NV_PBUS_CLOCK_GATING_2_PGRAPH__MASK             0x00000003
#define NV_PBUS_CLOCK_GATING_2_PGRAPH__SHIFT            0
#define NV_PBUS_CLOCK_GATING_2_VPE__MASK                0x00000030
#define NV_PBUS_CLOCK_GATING_2_VPE__SHIFT               4

#define NV_PBUS_CLOCK_GATING_4                          0x00001590
#define NV_PBUS_CLOCK_GATING_4_PVP2__MASK               0x00000300
#define NV_PBUS_CLOCK_GATING_4_PVP2__SHIFT              8
#define NV_PBUS_CLOCK_GATING_4_PCIPHER__MASK            0x00000c00
#define NV_PBUS_CLOCK_GATING_4_PCIPHER__SHIFT           10
#define NV_PBUS_CLOCK_GATING_4_PBSP__MASK               0x00003000
#define NV_PBUS_CLOCK_GATING_4_PBSP__SHIFT              12

#define NV_PBUS_HOST_MEM                                0x00001700
#define NV_PBUS_HOST_MEM__ESIZE                         0x00000100

#define NV_PBUS_HOST_MEM_PMEM                           0x00001700
#define NV_PBUS_HOST_MEM_PMEM_OFFSET__MASK              0x00ffffff
#define NV_PBUS_HOST_MEM_PMEM_OFFSET__SHIFT             0
#define NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR               16
#define NV_PBUS_HOST_MEM_PMEM_TARGET__MASK              0x03000000
#define NV_PBUS_HOST_MEM_PMEM_TARGET__SHIFT             24
#define NV_PBUS_HOST_MEM_PMEM_TARGET_VRAM               0x00000000
#define NV_PBUS_HOST_MEM_PMEM_TARGET_SYSRAM             0x02000000
#define NV_PBUS_HOST_MEM_PMEM_TARGET_SYSRAM_NO_SNOOP    0x03000000

#define NV_PBUS_HOST_MEM_CHAN                           0x00001704
#define NV_PBUS_HOST_MEM_CHAN_CHAN__MASK                0x3fffffff
#define NV_PBUS_HOST_MEM_CHAN_CHAN__SHIFT               0
#define NV_PBUS_HOST_MEM_CHAN_CHAN_ADDRESS__MASK        0x0fffffff
#define NV_PBUS_HOST_MEM_CHAN_CHAN_ADDRESS__SHIFT       0
#define NV_PBUS_HOST_MEM_CHAN_CHAN_ADDRESS__SHR         12
#define NV_PBUS_HOST_MEM_CHAN_CHAN_TARGET__MASK         0x30000000
#define NV_PBUS_HOST_MEM_CHAN_CHAN_TARGET__SHIFT        28
#define NV_PBUS_HOST_MEM_CHAN_CHAN_TARGET_VRAM          0x00000000
#define NV_PBUS_HOST_MEM_CHAN_CHAN_TARGET_SYSRAM        0x20000000
#define NV_PBUS_HOST_MEM_CHAN_CHAN_TARGET_SYSRAM_NO_SNOOP 0x30000000
#define NV_PBUS_HOST_MEM_CHAN_WHICH__MASK               0x40000000
#define NV_PBUS_HOST_MEM_CHAN_WHICH__SHIFT              30
#define NV_PBUS_HOST_MEM_CHAN_WHICH_PEEPHOLE            0x00000000
#define NV_PBUS_HOST_MEM_CHAN_WHICH_BAR                 0x40000000

#define NV_PBUS_HOST_MEM_BAR1                           0x00001708
#define NV_PBUS_HOST_MEM_BAR1_INST__MASK                0x0000ffff
#define NV_PBUS_HOST_MEM_BAR1_INST__SHIFT               0
#define NV_PBUS_HOST_MEM_BAR1_INST__SHR                 4
#define NV_PBUS_HOST_MEM_BAR1_MODE__MASK                0x80000000
#define NV_PBUS_HOST_MEM_BAR1_MODE__SHIFT               31
#define NV_PBUS_HOST_MEM_BAR1_MODE_VRAM                 0x00000000
#define NV_PBUS_HOST_MEM_BAR1_MODE_DMAOBJ               0x80000000

#define NV_PBUS_HOST_MEM_BAR3                           0x0000170c
#define NV_PBUS_HOST_MEM_BAR3_INST__MASK                0x0000ffff
#define NV_PBUS_HOST_MEM_BAR3_INST__SHIFT               0
#define NV_PBUS_HOST_MEM_BAR3_INST__SHR                 4
#define NV_PBUS_HOST_MEM_BAR3_MODE__MASK                0x80000000
#define NV_PBUS_HOST_MEM_BAR3_MODE__SHIFT               31
#define NV_PBUS_HOST_MEM_BAR3_MODE_VRAM                 0x00000000
#define NV_PBUS_HOST_MEM_BAR3_MODE_DMAOBJ               0x80000000

#define NV_PBUS_HOST_MEM_PEEPHOLE                       0x00001710
#define NV_PBUS_HOST_MEM_PEEPHOLE_INST__MASK            0x0000ffff
#define NV_PBUS_HOST_MEM_PEEPHOLE_INST__SHIFT           0
#define NV_PBUS_HOST_MEM_PEEPHOLE_INST__SHR             4
#define NV_PBUS_HOST_MEM_PEEPHOLE_MODE__MASK            0x80000000
#define NV_PBUS_HOST_MEM_PEEPHOLE_MODE__SHIFT           31
#define NV_PBUS_HOST_MEM_PEEPHOLE_MODE_VRAM             0x00000000
#define NV_PBUS_HOST_MEM_PEEPHOLE_MODE_DMAOBJ           0x80000000

#define NV_PBUS_P2P                                     0x00001980
#define NV_PBUS_P2P__ESIZE                              0x00000080

#define NV_PBUS_P2P_WRITE_SETUP_0(i0)                   (0x00001980UL + 0x8UL*(i0))
#define NV_PBUS_P2P_WRITE_SETUP_0__ESIZE                0x00000008
#define NV_PBUS_P2P_WRITE_SETUP_0__LEN                  0x00000003
#define NV_PBUS_P2P_WRITE_SETUP_0_ADDRESS__MASK         0xffff0000
#define NV_PBUS_P2P_WRITE_SETUP_0_ADDRESS__SHIFT        16
#define NV_PBUS_P2P_WRITE_SETUP_0_ADDRESS__SHR          16

#define NV_PBUS_P2P_WRITE_SETUP_1(i0)                   (0x00001984UL + 0x8UL*(i0))
#define NV_PBUS_P2P_WRITE_SETUP_1__ESIZE                0x00000008
#define NV_PBUS_P2P_WRITE_SETUP_1__LEN                  0x00000003
#define NV_PBUS_P2P_WRITE_SETUP_1_STORAGE_TYPE__MASK    0x0000007f  /* enum G80_STORAGE_TYPE: NV_G80_STORAGE_TYPE_* in nv50_defs.h */
#define NV_PBUS_P2P_WRITE_SETUP_1_STORAGE_TYPE__SHIFT   0
#define NV_PBUS_P2P_WRITE_SETUP_1_COMPRESSION__MASK     0x00000180  /* enum G80_COMPRESSION: NV_G80_COMPRESSION_* in nv50_defs.h */
#define NV_PBUS_P2P_WRITE_SETUP_1_COMPRESSION__SHIFT    7
#define NV_PBUS_P2P_WRITE_SETUP_1_TAG__MASK             0x001ffe00
#define NV_PBUS_P2P_WRITE_SETUP_1_TAG__SHIFT            9
#define NV_PBUS_P2P_WRITE_SETUP_1_PART_CYCLE__MASK      0x00200000
#define NV_PBUS_P2P_WRITE_SETUP_1_PART_CYCLE__SHIFT     21
#define NV_PBUS_P2P_WRITE_SETUP_1_PART_CYCLE_SHORT      0x00000000
#define NV_PBUS_P2P_WRITE_SETUP_1_PART_CYCLE_LONG       0x00200000

#define NV_PBUS_P2P_READ_REQUEST_0(i0)                  (0x000019a0UL + 0x8UL*(i0))
#define NV_PBUS_P2P_READ_REQUEST_0__ESIZE               0x00000008
#define NV_PBUS_P2P_READ_REQUEST_0__LEN                 0x00000003
#define NV_PBUS_P2P_READ_REQUEST_0_ADDRESS__MASK        0xffff0000
#define NV_PBUS_P2P_READ_REQUEST_0_ADDRESS__SHIFT       16
#define NV_PBUS_P2P_READ_REQUEST_0_ADDRESS__SHR         16

#define NV_PBUS_P2P_READ_REQUEST_1(i0)                  (0x000019a4UL + 0x8UL*(i0))
#define NV_PBUS_P2P_READ_REQUEST_1__ESIZE               0x00000008
#define NV_PBUS_P2P_READ_REQUEST_1__LEN                 0x00000003
#define NV_PBUS_P2P_READ_REQUEST_1_STORAGE_TYPE__MASK   0x0000007f  /* enum G80_STORAGE_TYPE: NV_G80_STORAGE_TYPE_* in nv50_defs.h */
#define NV_PBUS_P2P_READ_REQUEST_1_STORAGE_TYPE__SHIFT  0
#define NV_PBUS_P2P_READ_REQUEST_1_COMPRESSION__MASK    0x00000180  /* enum G80_COMPRESSION: NV_G80_COMPRESSION_* in nv50_defs.h */
#define NV_PBUS_P2P_READ_REQUEST_1_COMPRESSION__SHIFT   7
#define NV_PBUS_P2P_READ_REQUEST_1_TAG__MASK            0x001ffe00
#define NV_PBUS_P2P_READ_REQUEST_1_TAG__SHIFT           9
#define NV_PBUS_P2P_READ_REQUEST_1_PART_CYCLE__MASK     0x00200000
#define NV_PBUS_P2P_READ_REQUEST_1_PART_CYCLE__SHIFT    21
#define NV_PBUS_P2P_READ_REQUEST_1_PART_CYCLE_SHORT     0x00000000
#define NV_PBUS_P2P_READ_REQUEST_1_PART_CYCLE_LONG      0x00200000
#define NV_PBUS_P2P_READ_REQUEST_1_LENGTH__MASK         0x1fc00000
#define NV_PBUS_P2P_READ_REQUEST_1_LENGTH__SHIFT        22
#define NV_PBUS_P2P_READ_REQUEST_1_LENGTH__SHR          2

#define NV_PBUS_P2P_WRITE_WINDOW(i0)                    (0x000019e0UL + 0x4UL*(i0))
#define NV_PBUS_P2P_WRITE_WINDOW__ESIZE                 0x00000004
#define NV_PBUS_P2P_WRITE_WINDOW__LEN                   0x00000003
#define NV_PBUS_P2P_WRITE_WINDOW_DISABLE                0x00000001
#define NV_PBUS_P2P_WRITE_WINDOW_OFFSET__MASK           0xffff0000
#define NV_PBUS_P2P_WRITE_WINDOW_OFFSET__SHIFT          16

#define NV_PPEEPHOLE                                    0x00060000
#define NV_PPEEPHOLE__ESIZE                             0x00010000

#define NV_PPEEPHOLE_W_ADDR                             0x00060000

#define NV_PPEEPHOLE_W_DATA                             0x00060004

#define NV_PPEEPHOLE_RW_ADDR_LOW                        0x00060010

#define NV_PPEEPHOLE_RW_DATA                            0x00060014

#define NV_PTIMER                                       0x00009000
#define NV_PTIMER__ESIZE                                0x00001000

#define NV_PTIMER_MMIO_FAULT_ADDRESS                    0x00009084
#define NV_PTIMER_MMIO_FAULT_ADDRESS_UNK0               0x00000001
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ACCESS__MASK       0x00000002
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ACCESS__SHIFT      1
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ACCESS_READ        0x00000000
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ACCESS_WRITE       0x00000002
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ADDRESS__MASK      0xfffffffc
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ADDRESS__SHIFT     2
#define NV_PTIMER_MMIO_FAULT_ADDRESS_ADDRESS__SHR       2

#define NV_PTIMER_MMIO_FAULT_DATA                       0x00009088

#define NV_PTIMER_INTR                                  0x00009100
#define NV_PTIMER_INTR_ALARM                            0x00000001

#define NV_PTIMER_INTR_EN                               0x00009140
#define NV_PTIMER_INTR_EN_ALARM                         0x00000001

#define NV_PTIMER_CLOCK_DIV                             0x00009200

#define NV_PTIMER_CLOCK_MUL                             0x00009210

#define NV_PTIMER_CLOCK_SOURCE                          0x00009220
#define NV_PTIMER_CLOCK_SOURCE_INTERNAL_MUL__MASK       0x000000ff
#define NV_PTIMER_CLOCK_SOURCE_INTERNAL_MUL__SHIFT      0
#define NV_PTIMER_CLOCK_SOURCE_INTERNAL_DIV__MASK       0x00001f00
#define NV_PTIMER_CLOCK_SOURCE_INTERNAL_DIV__SHIFT      8
#define NV_PTIMER_CLOCK_SOURCE_SELECT__MASK             0x00010000
#define NV_PTIMER_CLOCK_SOURCE_SELECT__SHIFT            16
#define NV_PTIMER_CLOCK_SOURCE_SELECT_INTERNAL          0x00000000
#define NV_PTIMER_CLOCK_SOURCE_SELECT_EXTERNAL          0x00010000

#define NV_PTIMER_TIME_LOW                              0x00009400

#define NV_PTIMER_TIME_HIGH                             0x00009410

#define NV_PTIMER_ALARM                                 0x00009420

#define NV_PFIFO                                        0x00002000
#define NV_PFIFO__ESIZE                                 0x00002000

#define NV_PFIFO_DELAY                                  0x00002040
#define NV_PFIFO_DELAY_WAIT_RETRY__MASK                 0x000003ff
#define NV_PFIFO_DELAY_WAIT_RETRY__SHIFT                0
#define NV_PFIFO_DELAY_UNK28__MASK                      0xf0000000
#define NV_PFIFO_DELAY_UNK28__SHIFT                     28

#define NV_PFIFO_DMA_TIMESLICE                          0x00002044
#define NV_PFIFO_DMA_TIMESLICE_SELECT__MASK             0x0001ffff
#define NV_PFIFO_DMA_TIMESLICE_SELECT__SHIFT            0
#define NV_PFIFO_DMA_TIMESLICE_TIMEOUT                  0x01000000
#define NV_PFIFO_DMA_TIMESLICE_UNK28__MASK              0xf0000000
#define NV_PFIFO_DMA_TIMESLICE_UNK28__SHIFT             28

#define NV_PFIFO_C11_MIN_SLICE                          0x00002048

#define NV_PFIFO_TIMESLICE                              0x0000204c
#define NV_PFIFO_TIMESLICE_TIMER__MASK                  0x0003ffff
#define NV_PFIFO_TIMESLICE_TIMER__SHIFT                 0
#define NV_PFIFO_TIMESLICE_TIMER_EXPIRED                0x0003ffff

#define NV_PFIFO_DELAY_1                                0x00002054
#define NV_PFIFO_DELAY_1_UNK0__MASK                     0x000003ff
#define NV_PFIFO_DELAY_1_UNK0__SHIFT                    0
#define NV_PFIFO_DELAY_1_UNK28__MASK                    0xf0000000
#define NV_PFIFO_DELAY_1_UNK28__SHIFT                   28

#define NV_PFIFO_SLI                                    0x00002058
#define NV_PFIFO_SLI_MASK__MASK                         0x00000fff
#define NV_PFIFO_SLI_MASK__SHIFT                        0
#define NV_PFIFO_SLI_ACTIVE                             0x10000000
#define NV_PFIFO_SLI_ENABLE                             0x20000000

#define NV_PFIFO_PULL_FEATURE                           0x00002070

#define NV_PFIFO_DEBUG_0                                0x00002080  /* read-only */
#define NV_PFIFO_DEBUG_0_CACHE_ERROR0                   0x00000001
#define NV_PFIFO_DEBUG_0_CACHE_ERROR1                   0x00000010

#define NV_PFIFO_DEBUG_1                                0x00002084
#define NV_PFIFO_DEBUG_1_RAMHT_ALWAYS_FAIL              0x00040000

#define NV_PFIFO_DEBUG_2                                0x00002088

#define NV_PFIFO_DEBUG_3                                0x0000208c

#define NV_PFIFO_DEBUG_4                                0x00002090
#define NV_PFIFO_DEBUG_4_PGRAPH__MASK                   0x0000000f
#define NV_PFIFO_DEBUG_4_PGRAPH__SHIFT                  0
#define NV_PFIFO_DEBUG_4_PMPEG__MASK                    0x000000f0
#define NV_PFIFO_DEBUG_4_PMPEG__SHIFT                   4
#define NV_PFIFO_DEBUG_4_UNUSED2__MASK                  0x00000f00
#define NV_PFIFO_DEBUG_4_UNUSED2__SHIFT                 8
#define NV_PFIFO_DEBUG_4_PVP2__MASK                     0x0000f000
#define NV_PFIFO_DEBUG_4_PVP2__SHIFT                    12
#define NV_PFIFO_DEBUG_4_UNK16__MASK                    0x00ff0000
#define NV_PFIFO_DEBUG_4_UNK16__SHIFT                   16
#define NV_PFIFO_DEBUG_4_PCIPHER__MASK                  0x0f000000
#define NV_PFIFO_DEBUG_4_PCIPHER__SHIFT                 24
#define NV_PFIFO_DEBUG_4_PBSP__MASK                     0xf0000000
#define NV_PFIFO_DEBUG_4_PBSP__SHIFT                    28

#define NV_PFIFO_ENG_IFACE                              0x00002094

#define NV_PFIFO_DEBUG_5                                0x00002098

#define NV_PFIFO_INTR                                   0x00002100
#define NV_PFIFO_INTR_CACHE_ERROR                       0x00000001
#define NV_PFIFO_INTR_BAR_FAULT                         0x00000010
#define NV_PFIFO_INTR_PEEPHOLE_FAULT                    0x00000040
#define NV_PFIFO_INTR_PIO_ERROR                         0x00000100
#define NV_PFIFO_INTR_DMA_PUSHER                        0x00001000
#define NV_PFIFO_INTR_UNK16                             0x00010000
#define NV_PFIFO_INTR_UNK18                             0x00040000
#define NV_PFIFO_INTR_UNK19                             0x00080000
#define NV_PFIFO_INTR_SEMAPHORE                         0x00100000
#define NV_PFIFO_INTR_UNK21                             0x00200000
#define NV_PFIFO_INTR_UNK22                             0x00400000
#define NV_PFIFO_INTR_UNK23                             0x00800000
#define NV_PFIFO_INTR_UNK24                             0x01000000
#define NV_PFIFO_INTR_UNK25                             0x02000000
#define NV_PFIFO_INTR_UNK26                             0x04000000
#define NV_PFIFO_INTR_UNK27                             0x08000000
#define NV_PFIFO_INTR_UNK28                             0x10000000
#define NV_PFIFO_INTR_UNK29                             0x20000000
#define NV_PFIFO_INTR_NOTIFY                            0x40000000

#define NV_PFIFO_INTR_EN                                0x00002140
#define NV_PFIFO_INTR_EN_CACHE_ERROR                    0x00000001
#define NV_PFIFO_INTR_EN_BAR_FAULT                      0x00000010
#define NV_PFIFO_INTR_EN_PEEPHOLE_FAULT                 0x00000040
#define NV_PFIFO_INTR_EN_PIO_ERROR                      0x00000100
#define NV_PFIFO_INTR_EN_DMA_PUSHER                     0x00001000
#define NV_PFIFO_INTR_EN_UNK16                          0x00010000
#define NV_PFIFO_INTR_EN_UNK18                          0x00040000
#define NV_PFIFO_INTR_EN_UNK19                          0x00080000
#define NV_PFIFO_INTR_EN_SEMAPHORE                      0x00100000
#define NV_PFIFO_INTR_EN_UNK21                          0x00200000
#define NV_PFIFO_INTR_EN_UNK22                          0x00400000
#define NV_PFIFO_INTR_EN_UNK23                          0x00800000
#define NV_PFIFO_INTR_EN_UNK24                          0x01000000
#define NV_PFIFO_INTR_EN_UNK25                          0x02000000
#define NV_PFIFO_INTR_EN_UNK26                          0x04000000
#define NV_PFIFO_INTR_EN_UNK27                          0x08000000
#define NV_PFIFO_INTR_EN_UNK28                          0x10000000
#define NV_PFIFO_INTR_EN_UNK29                          0x20000000
#define NV_PFIFO_INTR_EN_NOTIFY                         0x40000000

#define NV_PFIFO_RAMHT                                  0x00002210
#define NV_PFIFO_RAMHT_INSTANCE__MASK                   0x0000ffff
#define NV_PFIFO_RAMHT_INSTANCE__SHIFT                  0
#define NV_PFIFO_RAMHT_INSTANCE__SHR                    4
#define NV_PFIFO_RAMHT_UNK16__MASK                      0x00ff0000
#define NV_PFIFO_RAMHT_UNK16__SHIFT                     16
#define NV_PFIFO_RAMHT_SEARCH__MASK                     0x03000000
#define NV_PFIFO_RAMHT_SEARCH__SHIFT                    24
#define NV_PFIFO_RAMHT_SEARCH_16                        0x00000000
#define NV_PFIFO_RAMHT_SEARCH_32                        0x01000000
#define NV_PFIFO_RAMHT_SEARCH_64                        0x02000000
#define NV_PFIFO_RAMHT_SEARCH_128                       0x03000000
#define NV_PFIFO_RAMHT_SEARCH_FULL                      0x04000000
#define NV_PFIFO_RAMHT_SIZE__MASK                       0x18000000
#define NV_PFIFO_RAMHT_SIZE__SHIFT                      27
#define NV_PFIFO_RAMHT_SIZE_4K                          0x00000000
#define NV_PFIFO_RAMHT_SIZE_8K                          0x08000000
#define NV_PFIFO_RAMHT_SIZE_16K                         0x10000000
#define NV_PFIFO_RAMHT_SIZE_32K                         0x18000000

#define NV_PFIFO_CACHES                                 0x00002500
#define NV_PFIFO_CACHES_REASSIGN                        0x00000001
#define NV_PFIFO_CACHES_UNK1                            0x00000002
#define NV_PFIFO_CACHES_DMA_SUSPEND_BUSY                0x00000010
#define NV_PFIFO_CACHES_UNK8                            0x00000100

#define NV_PFIFO_FREEZE                                 0x00002504
#define NV_PFIFO_FREEZE_ENABLE                          0x00000001
#define NV_PFIFO_FREEZE_FROZEN                          0x00000010

#define NV_PFIFO_CHSW_STAT                              0x00002508

#define NV_PFIFO_CHSW_DEBUG_1                           0x0000250c

#define NV_PFIFO_CUR_CTX_MAP                            0x00002510
#define NV_PFIFO_CUR_CTX_MAP_ADDRESS__MASK              0x0fffffff
#define NV_PFIFO_CUR_CTX_MAP_ADDRESS__SHIFT             0
#define NV_PFIFO_CUR_CTX_MAP_ADDRESS__SHR               12
#define NV_PFIFO_CUR_CTX_MAP_TARGET__MASK               0x30000000
#define NV_PFIFO_CUR_CTX_MAP_TARGET__SHIFT              28
#define NV_PFIFO_CUR_CTX_MAP_TARGET_VRAM                0x00000000
#define NV_PFIFO_CUR_CTX_MAP_TARGET_SYSRAM              0x20000000
#define NV_PFIFO_CUR_CTX_MAP_TARGET_SYSRAM_NO_SNOOP     0x30000000

#define NV_PFIFO_OLD_CTX_MAP                            0x00002514
#define NV_PFIFO_OLD_CTX_MAP_ADDRESS__MASK              0x0fffffff
#define NV_PFIFO_OLD_CTX_MAP_ADDRESS__SHIFT             0
#define NV_PFIFO_OLD_CTX_MAP_ADDRESS__SHR               12
#define NV_PFIFO_OLD_CTX_MAP_TARGET__MASK               0x30000000
#define NV_PFIFO_OLD_CTX_MAP_TARGET__SHIFT              28
#define NV_PFIFO_OLD_CTX_MAP_TARGET_VRAM                0x00000000
#define NV_PFIFO_OLD_CTX_MAP_TARGET_SYSRAM              0x20000000
#define NV_PFIFO_OLD_CTX_MAP_TARGET_SYSRAM_NO_SNOOP     0x30000000

#define NV_PFIFO_CHSW_DEBUG_2                           0x00002518

#define NV_PFIFO_ENGINE_IDLE                            0x0000251c
#define NV_PFIFO_ENGINE_IDLE_PGRAPH                     0x00000001
#define NV_PFIFO_ENGINE_IDLE_PMPEG                      0x00000002
#define NV_PFIFO_ENGINE_IDLE_UNUSED2                    0x00000004
#define NV_PFIFO_ENGINE_IDLE_PVP2                       0x00000008
#define NV_PFIFO_ENGINE_IDLE_PCIPHER                    0x00000010
#define NV_PFIFO_ENGINE_IDLE_PBSP                       0x00000020

#define NV_PFIFO_ENGINE_CTRL                            0x00002520
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK__MASK            0x0000ffff
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK__SHIFT           0
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_PGRAPH           0x00000001
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_PMPEG            0x00000002
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_UNUSED2          0x00000004
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_PVP2             0x00000008
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_PCIPHER          0x00000010
#define NV_PFIFO_ENGINE_CTRL_KICK_MASK_PBSP             0x00000020
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK__MASK           0xffff0000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK__SHIFT          16
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_PGRAPH          0x00010000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_PMPEG           0x00020000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_UNUSED2         0x00040000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_PVP2            0x00080000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_PCIPHER         0x00100000
#define NV_PFIFO_ENGINE_CTRL_UNK16_MASK_PBSP            0x00200000

#define NV_PFIFO_CHAN_TABLE(i0)                         (0x00002600UL + 0x4UL*(i0))
#define NV_PFIFO_CHAN_TABLE__ESIZE                      0x00000004
#define NV_PFIFO_CHAN_TABLE__LEN                        0x00000080
#define NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__MASK            0x00ffffff
#define NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__SHIFT           0
#define NV_PFIFO_CHAN_TABLE_RAMFC_ADDR__SHR             8
#define NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__MASK          0x03000000
#define NV_PFIFO_CHAN_TABLE_RAMFC_TARGET__SHIFT         24
#define NV_PFIFO_CHAN_TABLE_RAMFC_TARGET_VRAM           0x00000000
#define NV_PFIFO_CHAN_TABLE_RAMFC_TARGET_SYSRAM         0x02000000
#define NV_PFIFO_CHAN_TABLE_RAMFC_TARGET_SYSRAM_NO_SNOOP 0x03000000
#define NV_PFIFO_CHAN_TABLE_UNK26__MASK                 0x1c000000
#define NV_PFIFO_CHAN_TABLE_UNK26__SHIFT                26
#define NV_PFIFO_CHAN_TABLE_PENDING                     0x40000000
#define NV_PFIFO_CHAN_TABLE_ENABLE                      0x80000000

#define NV_PFIFO_HIPRI_CHANNEL                          0x00002800
#define NV_PFIFO_HIPRI_CHANNEL_UNK0__MASK               0x0000007f
#define NV_PFIFO_HIPRI_CHANNEL_UNK0__SHIFT              0
#define NV_PFIFO_HIPRI_CHANNEL_UNK16                    0x00010000
#define NV_PFIFO_HIPRI_CHANNEL_UNK31                    0x80000000

#define NV_PFIFO_HIPRI_GP_PUT(i0)                       (0x00002804UL + 0x4UL*(i0))
#define NV_PFIFO_HIPRI_GP_PUT__ESIZE                    0x00000004
#define NV_PFIFO_HIPRI_GP_PUT__LEN                      0x00000002

#define NV_PFIFO_EVENT_PUT(i0)                          (0x00002900UL + 0x4UL*(i0))
#define NV_PFIFO_EVENT_PUT__ESIZE                       0x00000004
#define NV_PFIFO_EVENT_PUT__LEN                         0x00000002

#define NV_PFIFO_EVENT_BASE                             0x00002908
#define NV_PFIFO_EVENT_BASE_UNK4__MASK                  0xfffffff0
#define NV_PFIFO_EVENT_BASE_UNK4__SHIFT                 4

#define NV_PFIFO_EVENT_BASE_HI                          0x0000290c
#define NV_PFIFO_EVENT_BASE_HI_UNK0__MASK               0x000000ff
#define NV_PFIFO_EVENT_BASE_HI_UNK0__SHIFT              0
#define NV_PFIFO_EVENT_BASE_HI_UNK16__MASK              0x001f0000
#define NV_PFIFO_EVENT_BASE_HI_UNK16__SHIFT             16
#define NV_PFIFO_EVENT_BASE_HI_UNK24__MASK              0x03000000
#define NV_PFIFO_EVENT_BASE_HI_UNK24__SHIFT             24

#define NV_PFIFO_EVENT_FULL_TRIG                        0x00002910
#define NV_PFIFO_EVENT_FULL_TRIG_UNK0__MASK             0x0000001f
#define NV_PFIFO_EVENT_FULL_TRIG_UNK0__SHIFT            0
#define NV_PFIFO_EVENT_FULL_TRIG_UNK16__MASK            0x001f0000
#define NV_PFIFO_EVENT_FULL_TRIG_UNK16__SHIFT           16

#define NV_PFIFO_EVENT                                  0x00002914
#define NV_PFIFO_EVENT_UNK0__MASK                       0x00000003
#define NV_PFIFO_EVENT_UNK0__SHIFT                      0
#define NV_PFIFO_EVENT_UNK4__MASK                       0x000003f0
#define NV_PFIFO_EVENT_UNK4__SHIFT                      4
#define NV_PFIFO_EVENT_UNK12__MASK                      0x00007000
#define NV_PFIFO_EVENT_UNK12__SHIFT                     12
#define NV_PFIFO_EVENT_UNK16__MASK                      0x00030000
#define NV_PFIFO_EVENT_UNK16__SHIFT                     16
#define NV_PFIFO_EVENT_UNK19__MASK                      0x00780000
#define NV_PFIFO_EVENT_UNK19__SHIFT                     19
#define NV_PFIFO_EVENT_UNK24__MASK                      0x03000000
#define NV_PFIFO_EVENT_UNK24__SHIFT                     24

#define NV_PFIFO_CACHE1                                 0x00003200
#define NV_PFIFO_CACHE1__ESIZE                          0x00000e00

#define NV_PFIFO_CACHE1_PUSH0                           0x00003200
#define NV_PFIFO_CACHE1_PUSH0_ACCESS                    0x00000001

#define NV_PFIFO_CACHE1_PUSH1                           0x00003204
#define NV_PFIFO_CACHE1_PUSH1_CHID__MASK                0x0000007f
#define NV_PFIFO_CACHE1_PUSH1_CHID__SHIFT               0
#define NV_PFIFO_CACHE1_PUSH1_MODE__MASK                0x00010000
#define NV_PFIFO_CACHE1_PUSH1_MODE__SHIFT               16
#define NV_PFIFO_CACHE1_PUSH1_MODE_PIO                  0x00000000
#define NV_PFIFO_CACHE1_PUSH1_MODE_DMA                  0x00010000

#define NV_PFIFO_CACHE1_PUT                             0x00003210

#define NV_PFIFO_CACHE1_STATUS                          0x00003214
#define NV_PFIFO_CACHE1_STATUS_RANOUT                   0x00000001
#define NV_PFIFO_CACHE1_STATUS_EMPTY                    0x00000010
#define NV_PFIFO_CACHE1_STATUS_FULL                     0x00000100

#define NV_PFIFO_CACHE1_DMA_PUSH                        0x00003220
#define NV_PFIFO_CACHE1_DMA_PUSH_ACCESS                 0x00000001
#define NV_PFIFO_CACHE1_DMA_PUSH_BUSY                   0x00000010
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK5                   0x00000020
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK6                   0x00000040
#define NV_PFIFO_CACHE1_DMA_PUSH_EMPTY                  0x00000100
#define NV_PFIFO_CACHE1_DMA_PUSH_SUSPENDED              0x00001000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK13                  0x00002000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK14                  0x00004000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK16                  0x00010000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK20                  0x00100000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK21                  0x00200000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK22                  0x00400000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK24__MASK            0xff000000
#define NV_PFIFO_CACHE1_DMA_PUSH_UNK24__SHIFT           24

#define NV_PFIFO_CACHE1_DMA_FETCH                       0x00003224
#define NV_PFIFO_CACHE1_DMA_FETCH_TRIG__MASK            0x000000f8
#define NV_PFIFO_CACHE1_DMA_FETCH_TRIG__SHIFT           3
#define NV_PFIFO_CACHE1_DMA_FETCH_SIZE__MASK            0x0000e000
#define NV_PFIFO_CACHE1_DMA_FETCH_SIZE__SHIFT           13
#define NV_PFIFO_CACHE1_DMA_FETCH_MAX_REQS__MASK        0x007f0000
#define NV_PFIFO_CACHE1_DMA_FETCH_MAX_REQS__SHIFT       16
#define NV_PFIFO_CACHE1_DMA_FETCH_IB_ENABLE             0x40000000

#define NV_PFIFO_CACHE1_DMA_STATE                       0x00003228
#define NV_PFIFO_CACHE1_DMA_STATE_NONINC                0x00000001
#define NV_PFIFO_CACHE1_DMA_STATE_UNK1                  0x00000002
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD__MASK          0x00001ffc
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD__SHIFT         2
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD__SHR           2
#define NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__MASK      0x0000e000
#define NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL__SHIFT     13
#define NV_PFIFO_CACHE1_DMA_STATE_LARGE_NONINCR_LEN_PENDING 0x00010000
#define NV_PFIFO_CACHE1_DMA_STATE_SUBROUTINE_ACTIVE     0x00020000
#define NV_PFIFO_CACHE1_DMA_STATE_NON_MAIN              0x00040000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR__MASK           0xe0000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR__SHIFT          29
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_NONE            0x00000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_CALL_SUBR_ACTIVE 0x20000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_INVALID_MTHD    0x40000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_RET_SUBR_INACTIVE 0x60000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_INVALID_CMD     0x80000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_IB_EMPTY        0xa0000000
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR_MEM_FAULT       0xc0000000

#define NV_PFIFO_CACHE1_DMA_INSTANCE                    0x0000322c
#define NV_PFIFO_CACHE1_DMA_INSTANCE__SHR               4

#define NV_PFIFO_CACHE1_DMA_LIMIT                       0x00003234

#define NV_PFIFO_CACHE1_DMA_PUT                         0x00003240

#define NV_PFIFO_CACHE1_DMA_GET                         0x00003244

#define NV_PFIFO_CACHE1_REF                             0x00003248

#define NV_PFIFO_CACHE1_SUBROUTINE                      0x0000324c
#define NV_PFIFO_CACHE1_SUBROUTINE_RETURN__MASK         0xfffffffc
#define NV_PFIFO_CACHE1_SUBROUTINE_RETURN__SHIFT        2
#define NV_PFIFO_CACHE1_SUBROUTINE_RETURN__SHR          2

#define NV_PFIFO_CACHE1_PULL0                           0x00003250
#define NV_PFIFO_CACHE1_PULL0_ACCESS                    0x00000001
#define NV_PFIFO_CACHE1_PULL0_HASH_FAILED               0x00000010
#define NV_PFIFO_CACHE1_PULL0_DEVICE_SOFTWARE           0x00000100
#define NV_PFIFO_CACHE1_PULL0_HASH_BUSY                 0x00001000
#define NV_PFIFO_CACHE1_PULL0_ACQUIRE_BUSY              0x00010000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR__MASK     0x00f00000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR__SHIFT    20
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR_NONE      0x00000000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR_ADDRESS_UNALIGNED 0x00100000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR_INVALID_STATE 0x00200000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR_ADDRESS_TOO_LARGE 0x00300000
#define NV_PFIFO_CACHE1_PULL0_SEMAPHORE_ERROR_MEM_FAULT 0x00400000
#define NV_PFIFO_CACHE1_PULL0_INVALID_ENGINE            0x01000000
#define NV_PFIFO_CACHE1_PULL0_STATUS__MASK              0xf0000000
#define NV_PFIFO_CACHE1_PULL0_STATUS__SHIFT             28

#define NV_PFIFO_CACHE1_PULL1                           0x00003254
#define NV_PFIFO_CACHE1_PULL1_ENGINE__MASK              0x0000000f
#define NV_PFIFO_CACHE1_PULL1_ENGINE__SHIFT             0
#define NV_PFIFO_CACHE1_PULL1_ENGINE_SOFTWARE           0x00000000
#define NV_PFIFO_CACHE1_PULL1_ENGINE_PGRAPH             0x00000001
#define NV_PFIFO_CACHE1_PULL1_ENGINE_PMPEG              0x00000002
#define NV_PFIFO_CACHE1_PULL1_ENGINE_PVP2               0x00000004
#define NV_PFIFO_CACHE1_PULL1_ENGINE_PCIPHER            0x00000005
#define NV_PFIFO_CACHE1_PULL1_ENGINE_PBSP               0x00000006
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_ACTIVE            0x00000010
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE__MASK      0x00000020
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE__SHIFT     5
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE_OLD        0x00000000
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_SOURCE_NEW        0x00000020
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE__MASK        0x00000080
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE__SHIFT       7
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE_EQUAL        0x00000000
#define NV_PFIFO_CACHE1_PULL1_ACQUIRE_MODE_GEQUAL       0x00000080

#define NV_PFIFO_CACHE1_HASH                            0x00003258
#define NV_PFIFO_CACHE1_HASH_INSTANCE__MASK             0x0000ffff
#define NV_PFIFO_CACHE1_HASH_INSTANCE__SHIFT            0

#define NV_PFIFO_CACHE1_ACQUIRE_TIMEOUT                 0x00003260
#define NV_PFIFO_CACHE1_ACQUIRE_TIMEOUT_TIMEOUT__MASK   0x7fffffff
#define NV_PFIFO_CACHE1_ACQUIRE_TIMEOUT_TIMEOUT__SHIFT  0
#define NV_PFIFO_CACHE1_ACQUIRE_TIMEOUT_UNK31           0x80000000

#define NV_PFIFO_CACHE1_ACQUIRE_TIMESTAMP               0x00003264

#define NV_PFIFO_CACHE1_ACQUIRE_VALUE                   0x00003268

#define NV_PFIFO_CACHE1_SEMAPHORE                       0x0000326c
#define NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__MASK          0x00003fff
#define NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__SHIFT         0
#define NV_PFIFO_CACHE1_SEMAPHORE_OFFSET__SHR           2
#define NV_PFIFO_CACHE1_SEMAPHORE_OFFSET_VALID          0x00004000
#define NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__MASK        0xffff0000
#define NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__SHIFT       16
#define NV_PFIFO_CACHE1_SEMAPHORE_DMA_INST__SHR         4

#define NV_PFIFO_CACHE1_GET                             0x00003270

#define NV_PFIFO_CACHE1_ENGINE                          0x00003280
#define NV_PFIFO_CACHE1_ENGINE_0__MASK                  0x0000000f
#define NV_PFIFO_CACHE1_ENGINE_0__SHIFT                 0
#define NV_PFIFO_CACHE1_ENGINE_0_SOFTWARE               0x00000000
#define NV_PFIFO_CACHE1_ENGINE_0_PGRAPH                 0x00000001
#define NV_PFIFO_CACHE1_ENGINE_0_PMPEG                  0x00000002
#define NV_PFIFO_CACHE1_ENGINE_0_PVP2                   0x00000004
#define NV_PFIFO_CACHE1_ENGINE_0_PCIPHER                0x00000005
#define NV_PFIFO_CACHE1_ENGINE_0_PBSP                   0x00000006
/* PFIFO_CACHE1_ENGINE_0 also at bits 7:4 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 11:8 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 15:12 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 19:16 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 23:20 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 27:24 (rnndb names all eight per-subchannel fields 0); not emitted */
/* PFIFO_CACHE1_ENGINE_0 also at bits 31:28 (rnndb names all eight per-subchannel fields 0); not emitted */

#define NV_PFIFO_CACHE1_DMA_DCOUNT_SHADOW               0x000032a0

#define NV_PFIFO_CACHE1_DMA_GET_JMP_SHADOW              0x000032a4

#define NV_PFIFO_CACHE1_DMA_RSVD_SHADOW                 0x000032a8

#define NV_PFIFO_CACHE1_DMA_DATA_SHADOW                 0x000032ac

#define NV_PFIFO_CACHE1_UNK0E4                          0x000032e4

#define NV_PFIFO_CACHE1_PLAYLIST_LEN                    0x000032ec
#define NV_PFIFO_CACHE1_PLAYLIST_LEN_LEN__MASK          0x00000fff
#define NV_PFIFO_CACHE1_PLAYLIST_LEN_LEN__SHIFT         0
#define NV_PFIFO_CACHE1_PLAYLIST_LEN_UNK8               0x00001000

#define NV_PFIFO_CACHE1_UNK0F0                          0x000032f0

#define NV_PFIFO_CACHE1_PLAYLIST                        0x000032f4
#define NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__MASK          0x0fffffff
#define NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__SHIFT         0
#define NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__SHR           12
#define NV_PFIFO_CACHE1_PLAYLIST_TARGET__MASK           0x30000000
#define NV_PFIFO_CACHE1_PLAYLIST_TARGET__SHIFT          28
#define NV_PFIFO_CACHE1_PLAYLIST_TARGET_VRAM            0x00000000
#define NV_PFIFO_CACHE1_PLAYLIST_TARGET_SYSRAM          0x20000000
#define NV_PFIFO_CACHE1_PLAYLIST_TARGET_SYSRAM_NO_SNOOP 0x30000000

#define NV_PFIFO_CACHE1_KICK_CHANNEL                    0x000032fc
#define NV_PFIFO_CACHE1_KICK_CHANNEL_ADDRESS__MASK      0x0fffffff
#define NV_PFIFO_CACHE1_KICK_CHANNEL_ADDRESS__SHIFT     0
#define NV_PFIFO_CACHE1_KICK_CHANNEL_ADDRESS__SHR       12
#define NV_PFIFO_CACHE1_KICK_CHANNEL_TARGET__MASK       0x30000000
#define NV_PFIFO_CACHE1_KICK_CHANNEL_TARGET__SHIFT      28
#define NV_PFIFO_CACHE1_KICK_CHANNEL_TARGET_VRAM        0x00000000
#define NV_PFIFO_CACHE1_KICK_CHANNEL_TARGET_SYSRAM      0x20000000
#define NV_PFIFO_CACHE1_KICK_CHANNEL_TARGET_SYSRAM_NO_SNOOP 0x30000000

#define NV_PFIFO_CACHE1_UNK100                          0x00003300

#define NV_PFIFO_CACHE1_UNK104                          0x00003304

#define NV_PFIFO_CACHE1_UNK108                          0x00003308

#define NV_PFIFO_CACHE1_UNK110                          0x00003310

#define NV_PFIFO_CACHE1_FIFO_ENDIAN                     0x00003314
#define NV_PFIFO_CACHE1_FIFO_ENDIAN_PMC_OVERRIDE_ENABLE 0x00000001
#define NV_PFIFO_CACHE1_FIFO_ENDIAN_PMC_OVERRIDE_MODE__MASK 0x00000002
#define NV_PFIFO_CACHE1_FIFO_ENDIAN_PMC_OVERRIDE_MODE__SHIFT 1
#define NV_PFIFO_CACHE1_FIFO_ENDIAN_PMC_OVERRIDE_MODE_LITTLE 0x00000000
#define NV_PFIFO_CACHE1_FIFO_ENDIAN_PMC_OVERRIDE_MODE_BIG 0x00000002

#define NV_PFIFO_CACHE1_UNK118                          0x00003318

#define NV_PFIFO_CACHE1_DMA_PUT_HIGH                    0x00003320

#define NV_PFIFO_CACHE1_DMA_GET_HIGH                    0x00003328

#define NV_PFIFO_CACHE1_IB_PUT                          0x00003330

#define NV_PFIFO_CACHE1_IB_GET                          0x00003334

#define NV_PFIFO_CACHE1_IB_ADDRESS_LOW                  0x00003340

#define NV_PFIFO_CACHE1_IB_CONFIG                       0x00003344
#define NV_PFIFO_CACHE1_IB_CONFIG_ADDRESS_HIGH__MASK    0x000000ff
#define NV_PFIFO_CACHE1_IB_CONFIG_ADDRESS_HIGH__SHIFT   0
#define NV_PFIFO_CACHE1_IB_CONFIG_UNK8__MASK            0x0000ff00
#define NV_PFIFO_CACHE1_IB_CONFIG_UNK8__SHIFT           8
#define NV_PFIFO_CACHE1_IB_CONFIG_ORDER__MASK           0xffff0000
#define NV_PFIFO_CACHE1_IB_CONFIG_ORDER__SHIFT          16

#define NV_PFIFO_CACHE1_METHOD_COUNT                    0x00003364

#define NV_PFIFO_CACHE1_DMA_MGET                        0x00003368

#define NV_PFIFO_CACHE1_DMA_MGET_HIGH                   0x0000336c
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_ADDR_HIGH__MASK   0x000000ff
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_ADDR_HIGH__SHIFT  0
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_VALID             0x80000000

#define NV_PFIFO_CACHE1_DMA_GET_HIGH_RDSHADOW           0x00003370

#define NV_PFIFO_CACHE1_DMA_PUT_HIGH_RDSHADOW           0x00003374

#define NV_PFIFO_CACHE1_DMA_PUT_HIGH_WRSHADOW           0x00003378

#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_RDSHADOW          0x0000337c
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_RDSHADOW_ADDR_HIGH__MASK 0x000000ff
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_RDSHADOW_ADDR_HIGH__SHIFT 0
#define NV_PFIFO_CACHE1_DMA_MGET_HIGH_RDSHADOW_VALID    0x80000000

#define NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_HIGH          0x00003400

#define NV_PFIFO_CACHE1_SEMAPHORE_ADDRESS_LOW           0x00003404

#define NV_PFIFO_CACHE1_SEMAPHORE_SEQUENCE              0x00003408

#define NV_PFIFO_CACHE1_CACHE_INST                      0x0000340c
#define NV_PFIFO_CACHE1_CACHE_INST_ADDRESS__MASK        0x3fffffff
#define NV_PFIFO_CACHE1_CACHE_INST_ADDRESS__SHIFT       0
#define NV_PFIFO_CACHE1_CACHE_INST_ADDRESS__SHR         10
#define NV_PFIFO_CACHE1_CACHE_INST_TARGET__MASK         0xc0000000
#define NV_PFIFO_CACHE1_CACHE_INST_TARGET__SHIFT        30
#define NV_PFIFO_CACHE1_CACHE_INST_TARGET_VRAM          0x00000000
#define NV_PFIFO_CACHE1_CACHE_INST_TARGET_SYSRAM        0x80000000
#define NV_PFIFO_CACHE1_CACHE_INST_TARGET_SYSRAM_NO_SNOOP 0xc0000000

#define NV_PFIFO_CACHE1_CHAN_INST                       0x00003410
#define NV_PFIFO_CACHE1_CHAN_INST_ADDRESS__MASK         0x0fffffff
#define NV_PFIFO_CACHE1_CHAN_INST_ADDRESS__SHIFT        0
#define NV_PFIFO_CACHE1_CHAN_INST_ADDRESS__SHR          12
#define NV_PFIFO_CACHE1_CHAN_INST_TARGET__MASK          0x30000000
#define NV_PFIFO_CACHE1_CHAN_INST_TARGET__SHIFT         28
#define NV_PFIFO_CACHE1_CHAN_INST_TARGET_VRAM           0x00000000
#define NV_PFIFO_CACHE1_CHAN_INST_TARGET_SYSRAM         0x20000000
#define NV_PFIFO_CACHE1_CHAN_INST_TARGET_SYSRAM_NO_SNOOP 0x30000000

#define NV_PFIFO_FLUSH                                  0x00070000
#define NV_PFIFO_FLUSH__ESIZE                           0x00001000

#define NV_PFIFO_FLUSH_FLUSH_CTRL                       0x00070000
#define NV_PFIFO_FLUSH_FLUSH_CTRL_TRIGGER               0x00000001
#define NV_PFIFO_FLUSH_FLUSH_CTRL_BUSY                  0x00000002

#define NV_USER_DMA(i0)                                 (0x00c00000UL + 0x2000UL*(i0))
#define NV_USER_DMA__ESIZE                              0x00002000
#define NV_USER_DMA__LEN                                0x00000080

#define NV_USER_DMA_DMA_PUT(i0)                         (0x00c00040UL + 0x2000UL*(i0))

#define NV_USER_DMA_DMA_GET(i0)                         (0x00c00044UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_REF(i0)                             (0x00c00048UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_DMA_PUT_HIGH(i0)                    (0x00c0004cUL + 0x2000UL*(i0))

#define NV_USER_DMA_DMA_CGET(i0)                        (0x00c00054UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_DMA_MGET(i0)                        (0x00c00058UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_DMA_MGET_HIGH(i0)                   (0x00c0005cUL + 0x2000UL*(i0))  /* read-only */
#define NV_USER_DMA_DMA_MGET_HIGH_ADDR_HIGH__MASK       0x000000ff
#define NV_USER_DMA_DMA_MGET_HIGH_ADDR_HIGH__SHIFT      0
#define NV_USER_DMA_DMA_MGET_HIGH_VALID                 0x80000000

#define NV_USER_DMA_DMA_GET_HIGH(i0)                    (0x00c00060UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_IB_GET(i0)                          (0x00c00088UL + 0x2000UL*(i0))  /* read-only */

#define NV_USER_DMA_IB_PUT(i0)                          (0x00c0008cUL + 0x2000UL*(i0))

#define NV_PFB                                          0x00100000
#define NV_PFB__ESIZE                                   0x00001000

#define NV_PFB_UNK1_CG                                  0x00100000  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_UNK3_CG                                  0x00100004  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_UNK6_CG                                  0x00100008  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_PM_CG_SEL                                0x00100020
#define NV_PFB_PM_CG_SEL_UNK0                           0x00000000
#define NV_PFB_PM_CG_SEL_UNK1                           0x00000001
#define NV_PFB_PM_CG_SEL_UNK2                           0x00000002
#define NV_PFB_PM_CG_SEL_UNK3                           0x00000003
#define NV_PFB_PM_CG_SEL_UNK4                           0x00000004
#define NV_PFB_PM_CG_SEL_UNK5                           0x00000005

#define NV_PFB_UNK7_CG                                  0x00100030  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_PART_PM_SEL(i0)                          (0x00100034UL + 0x4UL*(i0))
#define NV_PFB_PART_PM_SEL__ESIZE                       0x00000004
#define NV_PFB_PART_PM_SEL__LEN                         0x00000008
#define NV_PFB_PART_PM_SEL_CLIENT__MASK                 0x0000001f
#define NV_PFB_PART_PM_SEL_CLIENT__SHIFT                0
#define NV_PFB_PART_PM_SEL_CLIENT_PFIFO_READ            0x00000000
#define NV_PFB_PART_PM_SEL_CLIENT_DISPATCH_READ         0x00000005
#define NV_PFB_PART_PM_SEL_CLIENT_DISPATCH_WRITE        0x00000006
#define NV_PFB_PART_PM_SEL_CLIENT_PFIFO_WRITE           0x0000001c
#define NV_PFB_PART_PM_SEL_ENABLE                       0x00000020

#define NV_PFB_CFG0                                     0x00100200
#define NV_PFB_CFG0_RANKS__MASK                         0x00000004
#define NV_PFB_CFG0_RANKS__SHIFT                        2
#define NV_PFB_CFG0_RANKS_A                             0x00000000
#define NV_PFB_CFG0_RANKS_AB                            0x00000004

#define NV_PFB_CFG1                                     0x00100204
#define NV_PFB_CFG1_COLBITS__MASK                       0x0000f000
#define NV_PFB_CFG1_COLBITS__SHIFT                      12
#define NV_PFB_CFG1_ROWBITSA__MASK                      0x000f0000
#define NV_PFB_CFG1_ROWBITSA__SHIFT                     16
#define NV_PFB_CFG1_ROWBITSB__MASK                      0x00f00000
#define NV_PFB_CFG1_ROWBITSB__SHIFT                     20
#define NV_PFB_CFG1_BANKBITS                            0x01000000

#define NV_PFB_DBI                                      0x00100208
#define NV_PFB_DBI_WR_ENABLE                            0x00000001
#define NV_PFB_DBI_WR_MODE__MASK                        0x00000002
#define NV_PFB_DBI_WR_MODE__SHIFT                       1
#define NV_PFB_DBI_WR_MODE_MIN_ZERO                     0x00000000
#define NV_PFB_DBI_WR_MODE_MIN_TRANS                    0x00000002
#define NV_PFB_DBI_RD_ENABLE                            0x00000100

#define NV_PFB_MEM_AMOUNT                               0x0010020c
#define NV_PFB_MEM_AMOUNT_HIGH__MASK                    0x00000001
#define NV_PFB_MEM_AMOUNT_HIGH__SHIFT                   0
#define NV_PFB_MEM_AMOUNT_HIGH__SHR                     32
#define NV_PFB_MEM_AMOUNT_LOW__MASK                     0xfffff000
#define NV_PFB_MEM_AMOUNT_LOW__SHIFT                    12
#define NV_PFB_MEM_AMOUNT_LOW__SHR                      12

#define NV_PFB_REFCTRL                                  0x00100210
#define NV_PFB_REFCTRL_PUT__MASK                        0x000000ff
#define NV_PFB_REFCTRL_PUT__SHIFT                       0
#define NV_PFB_REFCTRL_GET__MASK                        0x0000ff00
#define NV_PFB_REFCTRL_GET__SHIFT                       8
#define NV_PFB_REFCTRL_AUTO_REFRESH                     0x80000000

#define NV_PFB_MEM_TIMINGS_0                            0x00100220
#define NV_PFB_MEM_TIMINGS_0_RC__MASK                   0x000000ff
#define NV_PFB_MEM_TIMINGS_0_RC__SHIFT                  0
#define NV_PFB_MEM_TIMINGS_0_RFC__MASK                  0x0000ff00
#define NV_PFB_MEM_TIMINGS_0_RFC__SHIFT                 8
#define NV_PFB_MEM_TIMINGS_0_tRAS__MASK                 0x00ff0000
#define NV_PFB_MEM_TIMINGS_0_tRAS__SHIFT                16
/* PFB_MEM_TIMINGS_0_RC also at bits 31:24 (rnndb names both 7:0 and 31:24 RC); not emitted */

#define NV_PFB_MEM_TIMINGS_1                            0x00100224
#define NV_PFB_MEM_TIMINGS_1_tcW2P__MASK                0xff000000
#define NV_PFB_MEM_TIMINGS_1_tcW2P__SHIFT               24
#define NV_PFB_MEM_TIMINGS_1_tcW2R__MASK                0x03ffff00
#define NV_PFB_MEM_TIMINGS_1_tcW2R__SHIFT               8

#define NV_PFB_MEM_TIMINGS_2                            0x00100228
#define NV_PFB_MEM_TIMINGS_2_UNK28__MASK                0xf0000000
#define NV_PFB_MEM_TIMINGS_2_UNK28__SHIFT               28
#define NV_PFB_MEM_TIMINGS_2_tCWL__MASK                 0x0f000000
#define NV_PFB_MEM_TIMINGS_2_tCWL__SHIFT                24
#define NV_PFB_MEM_TIMINGS_2_UNK20__MASK                0x00f00000
#define NV_PFB_MEM_TIMINGS_2_UNK20__SHIFT               20

#define NV_PFB_MEM_TIMINGS_3                            0x0010022c

#define NV_PFB_MEM_TIMINGS_4                            0x00100230

#define NV_PFB_MEM_TIMINGS_5                            0x00100234

#define NV_PFB_MEM_TIMINGS_6                            0x00100238

#define NV_PFB_MEM_TIMINGS_7                            0x0010023c

#define NV_PFB_MEM_TIMINGS_8                            0x00100240

#define NV_PFB_MEM_TIMINGS_REFRESH                      0x00100244
#define NV_PFB_MEM_TIMINGS_REFRESH_LO__MASK             0x0000001f
#define NV_PFB_MEM_TIMINGS_REFRESH_LO__SHIFT            0
#define NV_PFB_MEM_TIMINGS_REFRESH_VAL__MASK            0x0000ffe0
#define NV_PFB_MEM_TIMINGS_REFRESH_VAL__SHIFT           5

#define NV_PFB_BANKCFG                                  0x00100250
#define NV_PFB_BANKCFG_REORDER_SIMPLE                   0x00000000
#define NV_PFB_BANKCFG_REORDER_TIMES3                   0x00000001

#define NV_PFB_RAMCHIP_CFG                              0x001002c0
#define NV_PFB_RAMCHIP_CFG__ESIZE                       0x00000030

#define NV_PFB_RAMCHIP_CFG_BANK0_MR                     0x001002c0

#define NV_PFB_RAMCHIP_CFG_BANK0_EMR1                   0x001002c4

#define NV_PFB_RAMCHIP_CFG_BANK0_EMR2                   0x001002e0

#define NV_PFB_RAMCHIP_CFG_BANK0_EMR3                   0x001002e4

#define NV_PFB_RAMCHIP_CFG_BANK1_MR                     0x001002c8

#define NV_PFB_RAMCHIP_CFG_BANK1_EMR1                   0x001002cc

#define NV_PFB_RAMCHIP_CFG_BANK1_EMR2                   0x001002e8

#define NV_PFB_RAMCHIP_CFG_BANK1_EMR3                   0x001002ec

#define NV_PFB_RAMCHIP_CFG_REFRESH                      0x001002d0
#define NV_PFB_RAMCHIP_CFG_REFRESH_TRIGGER              0x00000001

#define NV_PFB_RAMCHIP_CFG_PRECHARGE                    0x001002d4
#define NV_PFB_RAMCHIP_CFG_PRECHARGE_TRIGGER            0x00000001

#define NV_PFB_RAMCHIP_CFG_UNK2D8                       0x001002d8
#define NV_PFB_RAMCHIP_CFG_UNK2D8_TRIGGER               0x00000001

#define NV_PFB_RAMCHIP_CFG_SELF_REFRESH                 0x001002dc
#define NV_PFB_RAMCHIP_CFG_SELF_REFRESH_ENABLE          0x00000001

#define NV_PFB_COMP_MAX_TAG                             0x00100320

#define NV_PFB_UNK5_CG                                  0x00100b78  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_NISO                                     0x00100c00
#define NV_PFB_NISO__ESIZE                              0x00000080

#define NV_PFB_NISO_UNK08_SYSRAM_ADDR                   0x00100c08
#define NV_PFB_NISO_UNK08_SYSRAM_ADDR__SHR              8

#define NV_PFB_NISO_UNK4_CG                             0x00100c0c  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_NISO_PM                                  0x00100c10
#define NV_PFB_NISO_PM_CLIENT__MASK                     0x0000001f
#define NV_PFB_NISO_PM_CLIENT__SHIFT                    0
#define NV_PFB_NISO_PM_CLIENT_PFIFO_READ                0x00000000
#define NV_PFB_NISO_PM_CLIENT_PFIFO_WRITE               0x00000001
#define NV_PFB_NISO_PM_CLIENT_PVPE                      0x00000002
#define NV_PFB_NISO_PM_CLIENT_PDISPLAY_UNK0B            0x0000000b
#define NV_PFB_NISO_PM_CLIENT_PDISPLAY_UNK0C            0x0000000c
#define NV_PFB_NISO_PM_CLIENT_PVP2                      0x0000000d
#define NV_PFB_NISO_PM_CLIENT_PBSP                      0x0000000e
#define NV_PFB_NISO_PM_CLIENT_PCIPHER                   0x0000000f
#define NV_PFB_NISO_PM_CLIENT_PCOUNTER                  0x00000010

#define NV_PFB_MMU                                      0x00100c80
#define NV_PFB_MMU__ESIZE                               0x00000080

#define NV_PFB_MMU_TLB_FLUSH                            0x00100c80
#define NV_PFB_MMU_TLB_FLUSH_ENGINE__MASK               0x000f0000  /* enum G80_VM_ENGINE: NV_G80_VM_ENGINE_* in nv50_defs.h */
#define NV_PFB_MMU_TLB_FLUSH_ENGINE__SHIFT              16
#define NV_PFB_MMU_TLB_FLUSH_TRIGGER                    0x00000001

#define NV_PFB_MMU_VM_FAULT                             0x00100c90
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK0                 0x00000001
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK1                 0x00000002
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK2                 0x00000004
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK3                 0x00000008
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK4                 0x00000010
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK5                 0x00000020
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK6                 0x00000040
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK7                 0x00000080
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK8                 0x00000100
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK9                 0x00000200
#define NV_PFB_MMU_VM_FAULT_PGRAPH_UNK10                0x00000400
#define NV_PFB_MMU_VM_FAULT_PVP2_ENABLE                 0x00010000
#define NV_PFB_MMU_VM_FAULT_PMPEG_ENABLE                0x00040000
#define NV_PFB_MMU_VM_FAULT_PBSP_ENABLE                 0x00080000
#define NV_PFB_MMU_VM_FAULT_PCIPHER_ENABLE              0x00100000
#define NV_PFB_MMU_VM_FAULT_PCOUNTER_ENABLE             0x00200000
#define NV_PFB_MMU_VM_FAULT_INDEX__MASK                 0x07000000
#define NV_PFB_MMU_VM_FAULT_INDEX__SHIFT                24
#define NV_PFB_MMU_VM_FAULT_PENDING                     0x80000000

#define NV_PFB_MMU_VM_FAULT_DATA                        0x00100c94

#define NV_PFB_MMU_CG                                   0x00100c98  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_MMU_PD_OFFSET                            0x00100c9c

#define NV_PFB_UNK2_CG                                  0x00100d04  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_UNK0_CG                                  0x00100e0c  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PFB_SYSIF                                    0x00100f00
#define NV_PFB_SYSIF__ESIZE                             0x00000080

#define NV_PFB_SYSIF_SYSRAM_ADDR_HIGH                   0x00100f04
#define NV_PFB_SYSIF_SYSRAM_ADDR_HIGH__SHR              40

#define NV_PGRAPH                                       0x00400000
#define NV_PGRAPH__ESIZE                                0x00010000

#define NV_PGRAPH_DISABLE                               0x00400040
#define NV_PGRAPH_DISABLE_DISPATCH                      0x00000001
#define NV_PGRAPH_DISABLE_M2MF                          0x00000002
#define NV_PGRAPH_DISABLE_VFETCH                        0x00000004
#define NV_PGRAPH_DISABLE_CCACHE                        0x00000008
#define NV_PGRAPH_DISABLE_PREGEOM                       0x00000010
#define NV_PGRAPH_DISABLE_POSTGEOM                      0x00000020
#define NV_PGRAPH_DISABLE_VATTR                         0x00000040
#define NV_PGRAPH_DISABLE_STRMOUT                       0x00000080
#define NV_PGRAPH_DISABLE_VCLIP                         0x00000100
#define NV_PGRAPH_DISABLE_TPC_RAST                      0x00000200
#define NV_PGRAPH_DISABLE_TPC_PROP                      0x00000400
#define NV_PGRAPH_DISABLE_TPC_TEX                       0x00000800
#define NV_PGRAPH_DISABLE_TPC_GEOM                      0x00001000
#define NV_PGRAPH_DISABLE_TPC_MP                        0x00002000
#define NV_PGRAPH_DISABLE_RATTR                         0x00004000
#define NV_PGRAPH_DISABLE_APLANE                        0x00008000
#define NV_PGRAPH_DISABLE_TRAST                         0x00010000
#define NV_PGRAPH_DISABLE_CLIPID                        0x00020000
#define NV_PGRAPH_DISABLE_ZCULL                         0x00040000
#define NV_PGRAPH_DISABLE_ENG2D                         0x00080000
#define NV_PGRAPH_DISABLE_RMASK                         0x00100000
#define NV_PGRAPH_DISABLE_ROP                           0x00200000
#define NV_PGRAPH_DISABLE_TPC_CTRL                      0x00400000

#define NV_PGRAPH_UNK60                                 0x00400060

#define NV_PGRAPH_DEBUG_0                               0x00400080
#define NV_PGRAPH_DEBUG_0_INVALID_OBJECT_CHECK          0x00000010
#define NV_PGRAPH_DEBUG_0_INVALID_STATE_CHECK           0x00000040
#define NV_PGRAPH_DEBUG_0_INVALID_COMMAND_CHECK         0x00000080
#define NV_PGRAPH_DEBUG_0_INVALID_BITFIELD_CHECK        0x00000100
#define NV_PGRAPH_DEBUG_0_UNK9                          0x00000200

#define NV_PGRAPH_DEBUG_1                               0x00400084
#define NV_PGRAPH_DEBUG_1_PM_TRIGGER                    0x00000020

#define NV_PGRAPH_DEBUG_2                               0x00400088

#define NV_PGRAPH_DEBUG_3                               0x0040008c
#define NV_PGRAPH_DEBUG_3_HW_CONTEXT_SWITCH             0x00000004
#define NV_PGRAPH_DEBUG_3_SINGLE_STEP                   0x00000100

#define NV_PGRAPH_INTR                                  0x00400100
#define NV_PGRAPH_INTR_NOTIFY                           0x00000001
#define NV_PGRAPH_INTR_QUERY                            0x00000002
#define NV_PGRAPH_INTR_SYNC                             0x00000004
#define NV_PGRAPH_INTR_ILLEGAL_MTHD                     0x00000010
#define NV_PGRAPH_INTR_ILLEGAL_CLASS                    0x00000020
#define NV_PGRAPH_INTR_DOUBLE_NOTIFY                    0x00000040
#define NV_PGRAPH_INTR_CONTEXT_SWITCH                   0x00001000
#define NV_PGRAPH_INTR_BUFFER_NOTIFY                    0x00010000
#define NV_PGRAPH_INTR_DATA_ERROR                       0x00100000
#define NV_PGRAPH_INTR_TRAP                             0x00200000
#define NV_PGRAPH_INTR_UNK22                            0x00400000
#define NV_PGRAPH_INTR_SINGLE_STEP                      0x01000000
#define NV_PGRAPH_INTR_CTXPROG_SINGLE_STEP              0x02000000

#define NV_PGRAPH_TRAP                                  0x00400108
#define NV_PGRAPH_TRAP_DISPATCH                         0x00000001
#define NV_PGRAPH_TRAP_M2MF                             0x00000002
#define NV_PGRAPH_TRAP_VFETCH                           0x00000004
#define NV_PGRAPH_TRAP_STRMOUT                          0x00000008
#define NV_PGRAPH_TRAP_CCACHE                           0x00000010
#define NV_PGRAPH_TRAP_CLIPID                           0x00000020
#define NV_PGRAPH_TRAP_TEX                              0x00000040
#define NV_PGRAPH_TRAP_MP                               0x00000080
#define NV_PGRAPH_TRAP_PROP                             0x00000100

#define NV_PGRAPH_DATA_ERROR                            0x00400110  /* enum G80_PGRAPH_DATA_ERROR: NV_G80_PGRAPH_DATA_ERROR_* in nv50_defs.h */

#define NV_PGRAPH_TRAP_EN                               0x00400138
#define NV_PGRAPH_TRAP_EN_DISPATCH                      0x00000001
#define NV_PGRAPH_TRAP_EN_M2MF                          0x00000002
#define NV_PGRAPH_TRAP_EN_VFETCH                        0x00000004
#define NV_PGRAPH_TRAP_EN_STRMOUT                       0x00000008
#define NV_PGRAPH_TRAP_EN_CCACHE                        0x00000010
#define NV_PGRAPH_TRAP_EN_CLIPID                        0x00000020
#define NV_PGRAPH_TRAP_EN_TEX                           0x00000040
#define NV_PGRAPH_TRAP_EN_MP                            0x00000080
#define NV_PGRAPH_TRAP_EN_PROP                          0x00000100

#define NV_PGRAPH_INTR_EN                               0x0040013c
#define NV_PGRAPH_INTR_EN_NOTIFY                        0x00000001
#define NV_PGRAPH_INTR_EN_QUERY                         0x00000002
#define NV_PGRAPH_INTR_EN_SYNC                          0x00000004
#define NV_PGRAPH_INTR_EN_ILLEGAL_MTHD                  0x00000010
#define NV_PGRAPH_INTR_EN_ILLEGAL_CLASS                 0x00000020
#define NV_PGRAPH_INTR_EN_DOUBLE_NOTIFY                 0x00000040
#define NV_PGRAPH_INTR_EN_CONTEXT_SWITCH                0x00001000
#define NV_PGRAPH_INTR_EN_BUFFER_NOTIFY                 0x00010000
#define NV_PGRAPH_INTR_EN_DATA_ERROR                    0x00100000
#define NV_PGRAPH_INTR_EN_TRAP                          0x00200000
#define NV_PGRAPH_INTR_EN_UNK22                         0x00400000
#define NV_PGRAPH_INTR_EN_SINGLE_STEP                   0x01000000
#define NV_PGRAPH_INTR_EN_CTXCTL_SINGLE_STEP            0x02000000

#define NV_PGRAPH_ICMD_CMD                              0x00400200

#define NV_PGRAPH_ICMD_DATA                             0x00400204

#define NV_PGRAPH_CTXCTL_STATUS                         0x00400300
#define NV_PGRAPH_CTXCTL_STATUS_RUNNING                 0x00000001
#define NV_PGRAPH_CTXCTL_STATUS_DISPATCH_FREE           0x00000002
#define NV_PGRAPH_CTXCTL_STATUS_STATE__MASK             0x00000030
#define NV_PGRAPH_CTXCTL_STATUS_STATE__SHIFT            4
#define NV_PGRAPH_CTXCTL_STATUS_STATE_IDLE              0x00000000
#define NV_PGRAPH_CTXCTL_STATUS_STATE_FETCH             0x00000010
#define NV_PGRAPH_CTXCTL_STATUS_STATE_EXECUTE           0x00000020
#define NV_PGRAPH_CTXCTL_STATUS_STATE_SINGLE_STEP_WAIT  0x00000030
#define NV_PGRAPH_CTXCTL_STATUS_NEXTDIFFERS             0x00000100
#define NV_PGRAPH_CTXCTL_STATUS_TIMER__MASK             0xfffff000
#define NV_PGRAPH_CTXCTL_STATUS_TIMER__SHIFT            12

#define NV_PGRAPH_CTXCTL_CONTROL                        0x00400304
#define NV_PGRAPH_CTXCTL_CONTROL_RUN                    0x00000001
#define NV_PGRAPH_CTXCTL_CONTROL_RESET_EXECUTE          0x00000002
#define NV_PGRAPH_CTXCTL_CONTROL_RESET_PC               0x00000004
#define NV_PGRAPH_CTXCTL_CONTROL_RESET_FLAGS            0x00000008
#define NV_PGRAPH_CTXCTL_CONTROL_SINGLE_STEP_ENABLE     0x00000010

#define NV_PGRAPH_CTXCTL_OPCODE                         0x00400308

#define NV_PGRAPH_CTXCTL_PC_RD                          0x0040030c  /* read-only */

#define NV_PGRAPH_CTXCTL_PC                             0x00400310

#define NV_PGRAPH_CTXCTL_SCRATCH                        0x0040031c

#define NV_PGRAPH_CTXCTL_CMD                            0x00400320  /* write-only */
#define NV_PGRAPH_CTXCTL_CMD_NEWCTXDMA                  0x00000004
#define NV_PGRAPH_CTXCTL_CMD_NEXT_TO_SWAP               0x00000005
#define NV_PGRAPH_CTXCTL_CMD_SET_REG_POINTER            0x00000006
#define NV_PGRAPH_CTXCTL_CMD_SET_XFER_POINTER           0x00000007
#define NV_PGRAPH_CTXCTL_CMD_TIMER_START                0x00000008
#define NV_PGRAPH_CTXCTL_CMD_ENABLE                     0x00000009
#define NV_PGRAPH_CTXCTL_CMD_UNK0A                      0x0000000a
#define NV_PGRAPH_CTXCTL_CMD_UNK0B                      0x0000000b
#define NV_PGRAPH_CTXCTL_CMD_END                        0x0000000c
#define NV_PGRAPH_CTXCTL_CMD_NEXT_TO_CURRENT            0x0000000d
#define NV_PGRAPH_CTXCTL_CMD_SINGLE_STEP                0x0000000e
#define NV_PGRAPH_CTXCTL_CMD_UNK0F                      0x0000000f
#define NV_PGRAPH_CTXCTL_CMD_UNK11                      0x00000011
#define NV_PGRAPH_CTXCTL_CMD_UNK12                      0x00000012
#define NV_PGRAPH_CTXCTL_CMD_UNK16                      0x00000016

#define NV_PGRAPH_CTXCTL_INDEX                          0x00400324  /* write-only */

#define NV_PGRAPH_CTXCTL_DATA                           0x00400328  /* write-only */

#define NV_PGRAPH_CTXCTL_CUR                            0x0040032c
#define NV_PGRAPH_CTXCTL_CUR_CHAN__MASK                 0x3fffffff
#define NV_PGRAPH_CTXCTL_CUR_CHAN__SHIFT                0
#define NV_PGRAPH_CTXCTL_CUR_CHAN_ADDRESS__MASK         0x0fffffff
#define NV_PGRAPH_CTXCTL_CUR_CHAN_ADDRESS__SHIFT        0
#define NV_PGRAPH_CTXCTL_CUR_CHAN_ADDRESS__SHR          12
#define NV_PGRAPH_CTXCTL_CUR_CHAN_TARGET__MASK          0x30000000
#define NV_PGRAPH_CTXCTL_CUR_CHAN_TARGET__SHIFT         28
#define NV_PGRAPH_CTXCTL_CUR_CHAN_TARGET_VRAM           0x00000000
#define NV_PGRAPH_CTXCTL_CUR_CHAN_TARGET_SYSRAM         0x20000000
#define NV_PGRAPH_CTXCTL_CUR_CHAN_TARGET_SYSRAM_NO_SNOOP 0x30000000
#define NV_PGRAPH_CTXCTL_CUR_VALID                      0x80000000

#define NV_PGRAPH_CTXCTL_NEXT                           0x00400330
#define NV_PGRAPH_CTXCTL_NEXT_CHAN__MASK                0x3fffffff
#define NV_PGRAPH_CTXCTL_NEXT_CHAN__SHIFT               0
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_ADDRESS__MASK        0x0fffffff
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_ADDRESS__SHIFT       0
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_ADDRESS__SHR         12
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_TARGET__MASK         0x30000000
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_TARGET__SHIFT        28
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_TARGET_VRAM          0x00000000
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_TARGET_SYSRAM        0x20000000
#define NV_PGRAPH_CTXCTL_NEXT_CHAN_TARGET_SYSRAM_NO_SNOOP 0x30000000
#define NV_PGRAPH_CTXCTL_NEXT_VALID                     0x80000000

#define NV_PGRAPH_CTXCTL_PTR_REG                        0x00400334

#define NV_PGRAPH_CTXCTL_SCRATCH2                       0x00400338

#define NV_PGRAPH_CTXCTL_PTR_XFER                       0x0040033c

#define NV_PGRAPH_VSTATUS_0                             0x00400380
#define NV_PGRAPH_VSTATUS_0_VFETCH__MASK                0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_VFETCH__SHIFT               0
#define NV_PGRAPH_VSTATUS_0_CCACHE__MASK                0x00000038  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_CCACHE__SHIFT               3
#define NV_PGRAPH_VSTATUS_0_PREGEOM__MASK               0x000001c0  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_PREGEOM__SHIFT              6
#define NV_PGRAPH_VSTATUS_0_POSTGEOM__MASK              0x00000e00  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_POSTGEOM__SHIFT             9
#define NV_PGRAPH_VSTATUS_0_VATTR__MASK                 0x00007000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_VATTR__SHIFT                12
#define NV_PGRAPH_VSTATUS_0_STRMOUT__MASK               0x00038000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_STRMOUT__SHIFT              15
#define NV_PGRAPH_VSTATUS_0_VCLIP__MASK                 0x001c0000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_0_VCLIP__SHIFT                18

#define NV_PGRAPH_VSTATUS_1                             0x00400384
#define NV_PGRAPH_VSTATUS_1_TPC_RAST__MASK              0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_1_TPC_RAST__SHIFT             0
#define NV_PGRAPH_VSTATUS_1_TPC_PROP__MASK              0x00000038  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_1_TPC_PROP__SHIFT             3
#define NV_PGRAPH_VSTATUS_1_TPC_TEX__MASK               0x000001c0  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_1_TPC_TEX__SHIFT              6
#define NV_PGRAPH_VSTATUS_1_TPC_GEOM__MASK              0x00000e00  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_1_TPC_GEOM__SHIFT             9
#define NV_PGRAPH_VSTATUS_1_TPC_MP__MASK                0x00007000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_1_TPC_MP__SHIFT               12

#define NV_PGRAPH_VSTATUS_2                             0x00400388
#define NV_PGRAPH_VSTATUS_2_RATTR__MASK                 0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_RATTR__SHIFT                0
#define NV_PGRAPH_VSTATUS_2_APLANE__MASK                0x00000038  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_APLANE__SHIFT               3
#define NV_PGRAPH_VSTATUS_2_TRAST__MASK                 0x000001c0  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_TRAST__SHIFT                6
#define NV_PGRAPH_VSTATUS_2_CLIPID__MASK                0x00000e00  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_CLIPID__SHIFT               9
#define NV_PGRAPH_VSTATUS_2_ZCULL__MASK                 0x00007000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_ZCULL__SHIFT                12
#define NV_PGRAPH_VSTATUS_2_ENG2D__MASK                 0x00038000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_ENG2D__SHIFT                15
#define NV_PGRAPH_VSTATUS_2_RMASK__MASK                 0x001c0000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_RMASK__SHIFT                18
#define NV_PGRAPH_VSTATUS_2_ROP__MASK                   0x00e00000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_VSTATUS_2_ROP__SHIFT                  21

#define NV_PGRAPH_STRAND                                0x00400400

#define NV_PGRAPH_STRAND_BUSY                           0x00400400  /* read-only */

#define NV_PGRAPH_STRAND_CTRL                           0x00400404
#define NV_PGRAPH_STRAND_CTRL_CNT__MASK                 0x0000001f
#define NV_PGRAPH_STRAND_CTRL_CNT__SHIFT                0
#define NV_PGRAPH_STRAND_CTRL_STRAND_IDX__MASK          0x00000700
#define NV_PGRAPH_STRAND_CTRL_STRAND_IDX__SHIFT         8
#define NV_PGRAPH_STRAND_CTRL_AREA_SELECT               0x00001000
#define NV_PGRAPH_STRAND_CTRL_UNK14                     0x00004000
#define NV_PGRAPH_STRAND_CTRL_UNK15                     0x00008000
#define NV_PGRAPH_STRAND_CTRL_DIR__MASK                 0x00010000
#define NV_PGRAPH_STRAND_CTRL_DIR__SHIFT                16
#define NV_PGRAPH_STRAND_CTRL_DIR_READ                  0x00000000
#define NV_PGRAPH_STRAND_CTRL_DIR_WRITE                 0x00010000
#define NV_PGRAPH_STRAND_CTRL_TRIGGER                   0x00020000

#define NV_PGRAPH_STRAND_ADDR                           0x00400408
#define NV_PGRAPH_STRAND_ADDR_SUBIDX__MASK              0x00000fff
#define NV_PGRAPH_STRAND_ADDR_SUBIDX__SHIFT             0
#define NV_PGRAPH_STRAND_ADDR_UNK12__MASK               0x0000f000
#define NV_PGRAPH_STRAND_ADDR_UNK12__SHIFT              12
#define NV_PGRAPH_STRAND_ADDR_SEEKPOINT__MASK           0x3fff0000
#define NV_PGRAPH_STRAND_ADDR_SEEKPOINT__SHIFT          16

#define NV_PGRAPH_STRAND_DATA(i0)                       (0x00400420UL + 0x4UL*(i0))
#define NV_PGRAPH_STRAND_DATA__ESIZE                    0x00000004
#define NV_PGRAPH_STRAND_DATA__LEN                      0x00000014

#define NV_PGRAPH_FIFO                                  0x00400500

#define NV_PGRAPH_FIFO_CONTROL                          0x00400500
#define NV_PGRAPH_FIFO_CONTROL_PULL                     0x00000001
#define NV_PGRAPH_FIFO_CONTROL_UNK8                     0x00000100
#define NV_PGRAPH_FIFO_CONTROL_UNK16                    0x00010000
#define NV_PGRAPH_FIFO_CONTROL_LIMIT__MASK              0x1ff00000
#define NV_PGRAPH_FIFO_CONTROL_LIMIT__SHIFT             20

#define NV_PGRAPH_FIFO_STATUS                           0x00400504  /* read-only */
#define NV_PGRAPH_FIFO_STATUS_EMPTY                     0x00000001
#define NV_PGRAPH_FIFO_STATUS_FULL                      0x00000002
#define NV_PGRAPH_FIFO_STATUS_OCCUPIED__MASK            0x0000fff0
#define NV_PGRAPH_FIFO_STATUS_OCCUPIED__SHIFT           4
#define NV_PGRAPH_FIFO_STATUS_GET__MASK                 0x00ff0000
#define NV_PGRAPH_FIFO_STATUS_GET__SHIFT                16
#define NV_PGRAPH_FIFO_STATUS_PUT__MASK                 0xff000000
#define NV_PGRAPH_FIFO_STATUS_PUT__SHIFT                24

#define NV_PGRAPH_STATUS                                0x00400700  /* read-only */
#define NV_PGRAPH_STATUS_ALL                            0x00000001
#define NV_PGRAPH_STATUS_DISPATCH                       0x00000002
#define NV_PGRAPH_STATUS_UNK2                           0x00000004
#define NV_PGRAPH_STATUS_UNK3                           0x00000008
#define NV_PGRAPH_STATUS_UNK4                           0x00000010
#define NV_PGRAPH_STATUS_UNK5                           0x00000020
#define NV_PGRAPH_STATUS_M2MF                           0x00000040
#define NV_PGRAPH_STATUS_UNK7                           0x00000080
#define NV_PGRAPH_STATUS_CTXPROG                        0x00000100
#define NV_PGRAPH_STATUS_VFETCH                         0x00000200
#define NV_PGRAPH_STATUS_CCACHE_PREGEOM                 0x00000400
#define NV_PGRAPH_STATUS_STRMOUT_VATTR_POSTGEOM         0x00000800
#define NV_PGRAPH_STATUS_VCLIP                          0x00001000
#define NV_PGRAPH_STATUS_RATTR_APLANE                   0x00002000
#define NV_PGRAPH_STATUS_TRAST                          0x00004000
#define NV_PGRAPH_STATUS_CLIPID                         0x00008000
#define NV_PGRAPH_STATUS_ZCULL                          0x00010000
#define NV_PGRAPH_STATUS_ENG2D                          0x00020000
#define NV_PGRAPH_STATUS_RMASK                          0x00040000
#define NV_PGRAPH_STATUS_TPC_RAST                       0x00080000
#define NV_PGRAPH_STATUS_TPC_PROP                       0x00100000
#define NV_PGRAPH_STATUS_TPC_TEX                        0x00200000
#define NV_PGRAPH_STATUS_TPC_GEOM                       0x00400000
#define NV_PGRAPH_STATUS_TPC_MP                         0x00800000
#define NV_PGRAPH_STATUS_ROP                            0x01000000

#define NV_PGRAPH_TRAPPED_ADDR                          0x00400704
#define NV_PGRAPH_TRAPPED_ADDR_MTHD__MASK               0x00001ffc
#define NV_PGRAPH_TRAPPED_ADDR_MTHD__SHIFT              2
#define NV_PGRAPH_TRAPPED_ADDR_MTHD__SHR                2
#define NV_PGRAPH_TRAPPED_ADDR_SUBCH__MASK              0x00070000
#define NV_PGRAPH_TRAPPED_ADDR_SUBCH__SHIFT             16
#define NV_PGRAPH_TRAPPED_ADDR_UNK28                    0x01000000
#define NV_PGRAPH_TRAPPED_ADDR_UNK                      0x80000000

#define NV_PGRAPH_TRAPPED_DATA_LOW                      0x00400708

#define NV_PGRAPH_TRAPPED_DATA_HIGH                     0x0040070c

#define NV_PGRAPH_UNK748                                0x00400748

#define NV_PGRAPH_CTXCTL_SWAP                           0x00400784
#define NV_PGRAPH_CTXCTL_SWAP_ADDRESS__MASK             0x0fffffff
#define NV_PGRAPH_CTXCTL_SWAP_ADDRESS__SHIFT            0
#define NV_PGRAPH_CTXCTL_SWAP_ADDRESS__SHR              12
#define NV_PGRAPH_CTXCTL_SWAP_TARGET__MASK              0x30000000
#define NV_PGRAPH_CTXCTL_SWAP_TARGET__SHIFT             28
#define NV_PGRAPH_CTXCTL_SWAP_TARGET_VRAM               0x00000000
#define NV_PGRAPH_CTXCTL_SWAP_TARGET_SYSRAM             0x20000000
#define NV_PGRAPH_CTXCTL_SWAP_TARGET_SYSRAM_NO_SNOOP    0x30000000

#define NV_PGRAPH_DISPATCH                              0x00400800
#define NV_PGRAPH_DISPATCH__ESIZE                       0x00000400

#define NV_PGRAPH_DISPATCH_TRAP                         0x00400804
#define NV_PGRAPH_DISPATCH_TRAP_FAULT                   0x00000001
#define NV_PGRAPH_DISPATCH_TRAP_QUERY                   0x00000002
#define NV_PGRAPH_DISPATCH_TRAP_GRCTX_FAULT_MMIO        0x00000004
#define NV_PGRAPH_DISPATCH_TRAP_GRCTX_FAULT_XFER1       0x00000008
#define NV_PGRAPH_DISPATCH_TRAP_GRCTX_FAULT_XFER2       0x00000010
#define NV_PGRAPH_DISPATCH_TRAP_CLEAR                   0x40000000
#define NV_PGRAPH_DISPATCH_TRAP_ENABLE                  0x80000000

#define NV_PGRAPH_DISPATCH_CMD_ADDR                     0x00400808
#define NV_PGRAPH_DISPATCH_CMD_ADDR_MTHD__MASK          0x00001ffc
#define NV_PGRAPH_DISPATCH_CMD_ADDR_MTHD__SHIFT         2
#define NV_PGRAPH_DISPATCH_CMD_ADDR_MTHD__SHR           2
#define NV_PGRAPH_DISPATCH_CMD_ADDR_SUBCH__MASK         0x00070000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_SUBCH__SHIFT        16
#define NV_PGRAPH_DISPATCH_CMD_ADDR_NONINCR             0x00100000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_UNK1                0x00200000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_SINGLE_STEP_DONE    0x00400000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_UNK3__MASK          0x01800000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_UNK3__SHIFT         23
#define NV_PGRAPH_DISPATCH_CMD_ADDR_DOUBLE              0x02000000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_UNK2                0x10000000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_CURRENT_SUBCH       0x20000000
#define NV_PGRAPH_DISPATCH_CMD_ADDR_VALID               0x80000000

#define NV_PGRAPH_DISPATCH_CMD_DATA_LOW                 0x0040080c

#define NV_PGRAPH_DISPATCH_CMD_DATA_HIGH                0x00400810

#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1                 0x00400814
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_CLASS__MASK     0x0000ffff
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_CLASS__SHIFT    0
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_COLOR_KEY       0x00010000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_USER_CLIP       0x00020000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_UNK19__MASK     0xfff80000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_1_UNK19__SHIFT    19

#define NV_PGRAPH_DISPATCH_CTX_SWITCH_2                 0x00400818
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_2_NOTIFY_INSTANCE__MASK 0x0000ffff
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_2_NOTIFY_INSTANCE__SHIFT 0
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_2_UNK24__MASK     0xff000000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_2_UNK24__SHIFT    24

#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3                 0x0040081c
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_DMA_INSTANCE__MASK 0x0000ffff
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_DMA_INSTANCE__SHIFT 0
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_ENDIAN__MASK    0x01000000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_ENDIAN__SHIFT   24
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_ENDIAN_LITTLE   0x00000000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_ENDIAN_BIG      0x01000000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_3_SINGLE_STEP     0x04000000

#define NV_PGRAPH_DISPATCH_CTX_SWITCH_4                 0x00400820
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_4_MY_INSTANCE__MASK 0xffff0000
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_4_MY_INSTANCE__SHIFT 16
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_4_COND_INSTANCE__MASK 0x0000ffff
#define NV_PGRAPH_DISPATCH_CTX_SWITCH_4_COND_INSTANCE__SHIFT 0

#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0               0x00400824
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_SWAP_DIRECTION__MASK 0x00000001
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_SWAP_DIRECTION__SHIFT 0
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_SWAP_DIRECTION_LOAD 0x00000000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_SWAP_DIRECTION_SAVE 0x00000001
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_UNK1          0x00000002
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_DISPATCH_DROP 0x00000008
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_XFER_ENABLE   0x00004000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_PM0           0x10000000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_PM1           0x20000000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_PM2           0x40000000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_0_PM3           0x80000000

#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_1               0x00400828
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_1_UNK0          0x00000001

#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2               0x0040082c
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_IDLE          0x00000001
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_UNK1          0x00000002
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_AUTO_SAVE     0x00000010
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_AUTO_LOAD     0x00000020
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_UNK9          0x00000200
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_NEWCTX_DONE   0x00000400
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_XFER_BUSY     0x00000800
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_TIMER_ZERO    0x00001000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_ALWAYS_TRUE   0x00002000
#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_2_INTR_PENDING  0x00008000

#define NV_PGRAPH_DISPATCH_CTXCTL_FLAGS_3               0x00400830

#define NV_PGRAPH_DISPATCH_UNK044                       0x00400844
#define NV_PGRAPH_DISPATCH_UNK044_UNK0                  0x00000001
#define NV_PGRAPH_DISPATCH_UNK044_SUBCH__MASK           0x0000e000
#define NV_PGRAPH_DISPATCH_UNK044_SUBCH__SHIFT          13
#define NV_PGRAPH_DISPATCH_UNK044_UNK31                 0x80000000

#define NV_PGRAPH_DISPATCH_MISC                         0x00400848
#define NV_PGRAPH_DISPATCH_MISC_NOTIFY_FAULT            0x00000001
#define NV_PGRAPH_DISPATCH_MISC_COND_FAULT              0x00000008
#define NV_PGRAPH_DISPATCH_MISC_NOTIFY_PENDING          0x00000100
#define NV_PGRAPH_DISPATCH_MISC_NOTIFY_AWAKEN           0x00010000

#define NV_PGRAPH_DISPATCH_ST2_ADDR                     0x0040084c
#define NV_PGRAPH_DISPATCH_ST2_ADDR_MTHD__MASK          0x00001ffc
#define NV_PGRAPH_DISPATCH_ST2_ADDR_MTHD__SHIFT         2
#define NV_PGRAPH_DISPATCH_ST2_ADDR_MTHD__SHR           2
#define NV_PGRAPH_DISPATCH_ST2_ADDR_UNK28               0x10000000
#define NV_PGRAPH_DISPATCH_ST2_ADDR_ILLEGAL_CLASS       0x20000000
#define NV_PGRAPH_DISPATCH_ST2_ADDR_ILLEGAL_MTHD        0x40000000
#define NV_PGRAPH_DISPATCH_ST2_ADDR_VALID               0x80000000

#define NV_PGRAPH_DISPATCH_ST2_DATA_LOW                 0x0040085c

#define NV_PGRAPH_DISPATCH_ST2_DATA_HIGH                0x00400860

#define NV_PGRAPH_DISPATCH_ST2_DATA_ERROR               0x00400868
#define NV_PGRAPH_DISPATCH_ST2_DATA_ERROR_TYPE__MASK    0x0000ffff  /* enum G80_PGRAPH_DATA_ERROR: NV_G80_PGRAPH_DATA_ERROR_* in nv50_defs.h */
#define NV_PGRAPH_DISPATCH_ST2_DATA_ERROR_TYPE__SHIFT   0
#define NV_PGRAPH_DISPATCH_ST2_DATA_ERROR_VALID         0x00010000

#define NV_PGRAPH_DISPATCH_ST3_ADDR                     0x0040086c
#define NV_PGRAPH_DISPATCH_ST3_ADDR_MTHD__MASK          0x00001ffc
#define NV_PGRAPH_DISPATCH_ST3_ADDR_MTHD__SHIFT         2
#define NV_PGRAPH_DISPATCH_ST3_ADDR_MTHD__SHR           2
#define NV_PGRAPH_DISPATCH_ST3_ADDR_UNK28               0x10000000
#define NV_PGRAPH_DISPATCH_ST3_ADDR_VALID               0x80000000

#define NV_PGRAPH_DISPATCH_ST3_DATA_LOW                 0x00400874

#define NV_PGRAPH_DISPATCH_ST3_DATA_HIGH                0x00400878

#define NV_PGRAPH_DISPATCH_ST4_DATA_ERROR               0x0040087c
#define NV_PGRAPH_DISPATCH_ST4_DATA_ERROR_TYPE__MASK    0x0000ffff  /* enum G80_PGRAPH_DATA_ERROR: NV_G80_PGRAPH_DATA_ERROR_* in nv50_defs.h */
#define NV_PGRAPH_DISPATCH_ST4_DATA_ERROR_TYPE__SHIFT   0
#define NV_PGRAPH_DISPATCH_ST4_DATA_ERROR_VALID         0x80000000

#define NV_PGRAPH_DISPATCH_ST5_ADDR                     0x00400884
#define NV_PGRAPH_DISPATCH_ST5_ADDR_INDEX__MASK         0x0003ffff
#define NV_PGRAPH_DISPATCH_ST5_ADDR_INDEX__SHIFT        0
#define NV_PGRAPH_DISPATCH_ST5_ADDR_UNK1__MASK          0x00300000
#define NV_PGRAPH_DISPATCH_ST5_ADDR_UNK1__SHIFT         20
#define NV_PGRAPH_DISPATCH_ST5_ADDR_VALID               0x80000000

#define NV_PGRAPH_DISPATCH_ST5_DATA                     0x00400888

#define NV_PGRAPH_DISPATCH_ST6_DATA                     0x00400898

#define NV_PGRAPH_DISPATCH_ST6_ADDR                     0x0040089c

#define NV_PGRAPH_DISPATCH_COND_ADDRESS_HIGH            0x004008dc
#define NV_PGRAPH_DISPATCH_COND_ADDRESS_HIGH_3D__MASK   0x000000ff
#define NV_PGRAPH_DISPATCH_COND_ADDRESS_HIGH_3D__SHIFT  0
#define NV_PGRAPH_DISPATCH_COND_ADDRESS_HIGH_2D__MASK   0x0000ff00
#define NV_PGRAPH_DISPATCH_COND_ADDRESS_HIGH_2D__SHIFT  8

#define NV_PGRAPH_DISPATCH_COND_ADDRESS_LOW_3D          0x004008e0

#define NV_PGRAPH_DISPATCH_COND_ADDRESS_LOW_2D          0x004008e4

#define NV_PGRAPH_DISPATCH_COND                         0x004008e8
#define NV_PGRAPH_DISPATCH_COND_3D                      0x00000001
#define NV_PGRAPH_DISPATCH_COND_2D                      0x00000002
#define NV_PGRAPH_DISPATCH_COND_UNK6                    0x00000040

#define NV_PGRAPH_DISPATCH_CLOCK                        0x004008f8

#define NV_PGRAPH_DISPATCH_UNITS                        0x004008fc
#define NV_PGRAPH_DISPATCH_UNITS_TPC_MASK__MASK         0x0000ffff
#define NV_PGRAPH_DISPATCH_UNITS_TPC_MASK__SHIFT        0
#define NV_PGRAPH_DISPATCH_UNITS_ROP_MASK__MASK         0x003f0000
#define NV_PGRAPH_DISPATCH_UNITS_ROP_MASK__SHIFT        16
#define NV_PGRAPH_DISPATCH_UNITS_MP_MASK__MASK          0x00c00000
#define NV_PGRAPH_DISPATCH_UNITS_MP_MASK__SHIFT         22

#define NV_PGRAPH_VFETCH                                0x00400c00
#define NV_PGRAPH_VFETCH__ESIZE                         0x00000400

#define NV_PGRAPH_VFETCH_CG                             0x00400c00  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_VFETCH_TRAP                           0x00400c04
#define NV_PGRAPH_VFETCH_TRAP_FAULT                     0x00000001
#define NV_PGRAPH_VFETCH_TRAP_CLEAR                     0x40000000
#define NV_PGRAPH_VFETCH_TRAP_ENABLE                    0x80000000

#define NV_PGRAPH_VFETCH_UNK0C                          0x00400c0c
#define NV_PGRAPH_VFETCH_UNK0C_PM_MUX__MASK             0x00000003
#define NV_PGRAPH_VFETCH_UNK0C_PM_MUX__SHIFT            0
#define NV_PGRAPH_VFETCH_UNK0C_PM_MUX_UNK0              0x00000000
#define NV_PGRAPH_VFETCH_UNK0C_PM_MUX_UNK1              0x00000001
#define NV_PGRAPH_VFETCH_UNK0C_PM_MUX_UNK2              0x00000002
#define NV_PGRAPH_VFETCH_UNK0C_UNK4__MASK               0x00000070
#define NV_PGRAPH_VFETCH_UNK0C_UNK4__SHIFT              4

#define NV_PGRAPH_VATTR                                 0x00401000
#define NV_PGRAPH_VATTR__ESIZE                          0x00000400

#define NV_PGRAPH_VATTR_CG                              0x00401000  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_VCLIP                                 0x00401400
#define NV_PGRAPH_VCLIP__ESIZE                          0x00000400

#define NV_PGRAPH_VCLIP_CG                              0x00401530  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_STRMOUT                               0x00401800
#define NV_PGRAPH_STRMOUT__ESIZE                        0x00000400

#define NV_PGRAPH_STRMOUT_TRAP                          0x00401800
#define NV_PGRAPH_STRMOUT_TRAP_FAULT                    0x00000001
#define NV_PGRAPH_STRMOUT_TRAP_CLEAR                    0x40000000
#define NV_PGRAPH_STRMOUT_TRAP_ENABLE                   0x80000000

#define NV_PGRAPH_STRMOUT_TRAPPED_STATUS                0x00401804

#define NV_PGRAPH_STRMOUT_TRAPPED_ADDRESS_LOW           0x00401808

#define NV_PGRAPH_STRMOUT_TRAPPED_ADDRESS_HIGH          0x0040180c

#define NV_PGRAPH_STRMOUT_TRAPPED_DMA                   0x00401810

#define NV_PGRAPH_STRMOUT_CG                            0x00401818  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TRAST                                 0x00401c00
#define NV_PGRAPH_TRAST__ESIZE                          0x00000400

#define NV_PGRAPH_TRAST_CG                              0x00401c04  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_CLIPID                                0x00402000
#define NV_PGRAPH_CLIPID__ESIZE                         0x00000400

#define NV_PGRAPH_CLIPID_TRAP                           0x00402000
#define NV_PGRAPH_CLIPID_TRAP_FAULT                     0x00000001
#define NV_PGRAPH_CLIPID_TRAP_CLEAR                     0x40000000
#define NV_PGRAPH_CLIPID_TRAP_ENABLE                    0x80000000

#define NV_PGRAPH_RATTR                                 0x00402400
#define NV_PGRAPH_RATTR__ESIZE                          0x00000400

#define NV_PGRAPH_RATTR_CG                              0x00402404  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_APLANE                                0x00402800
#define NV_PGRAPH_APLANE__ESIZE                         0x00000400

#define NV_PGRAPH_APLANE_CG                             0x00402804  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_ZCULL                                 0x00402c00
#define NV_PGRAPH_ZCULL__ESIZE                          0x00000400

#define NV_PGRAPH_ZCULL_UNK18                           0x00402c18

#define NV_PGRAPH_ZCULL_REGION(i0)                      (0x00402c20UL + 0x10UL*(i0))
#define NV_PGRAPH_ZCULL_REGION__ESIZE                   0x00000010
#define NV_PGRAPH_ZCULL_REGION__LEN                     0x00000008

#define NV_PGRAPH_ZCULL_REGION_UNK0(i0)                 (0x00402c20UL + 0x10UL*(i0))

#define NV_PGRAPH_ZCULL_REGION_SIZE(i0)                 (0x00402c24UL + 0x10UL*(i0))
#define NV_PGRAPH_ZCULL_REGION_SIZE_HEIGHT__MASK        0x0000ffff
#define NV_PGRAPH_ZCULL_REGION_SIZE_HEIGHT__SHIFT       0
#define NV_PGRAPH_ZCULL_REGION_SIZE_WIDTH__MASK         0xffff0000
#define NV_PGRAPH_ZCULL_REGION_SIZE_WIDTH__SHIFT        16

#define NV_PGRAPH_ZCULL_REGION_BASE(i0)                 (0x00402c28UL + 0x10UL*(i0))

#define NV_PGRAPH_ZCULL_REGION_UNK3(i0)                 (0x00402c2cUL + 0x10UL*(i0))

#define NV_PGRAPH_ZCULL_CG                              0x00402cbc  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_ZCULL_PM_UNKA4                        0x00402ca4

#define NV_PGRAPH_ENG2D                                 0x00403000
#define NV_PGRAPH_ENG2D__ESIZE                          0x00000400

#define NV_PGRAPH_ENG2D_CG                              0x00403000  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_RMASK                                 0x00403400
#define NV_PGRAPH_RMASK__ESIZE                          0x00000400

#define NV_PGRAPH_TPC_CTRL                              0x00404c00
#define NV_PGRAPH_TPC_CTRL__ESIZE                       0x00000400

#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS(i0)              (0x00404e00UL + 0x4UL*(i0))  /* read-only */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS__ESIZE           0x00000004
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS__LEN             0x00000010
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_RAST__MASK       0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_RAST__SHIFT      0
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_PROP__MASK       0x00000038  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_PROP__SHIFT      3
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_TEX__MASK        0x000001c0  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_TEX__SHIFT       6
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_GEOM__MASK       0x00000e00  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_GEOM__SHIFT      9
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_MP__MASK         0x00007000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_MP__SHIFT        12
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_PREGEOM__MASK    0x00038000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_PREGEOM__SHIFT   15
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_POSTGEOM__MASK   0x001c0000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_TPC_VSTATUS_POSTGEOM__SHIFT  18

#define NV_PGRAPH_TPC_CTRL_VSTATUS                      0x00404f00  /* read-only */
#define NV_PGRAPH_TPC_CTRL_VSTATUS_TPC__MASK            0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_VSTATUS_TPC__SHIFT           0
#define NV_PGRAPH_TPC_CTRL_VSTATUS_PREGEOM__MASK        0x00000038  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_VSTATUS_PREGEOM__SHIFT       3
#define NV_PGRAPH_TPC_CTRL_VSTATUS_POSTGEOM__MASK       0x000001c0  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_CTRL_VSTATUS_POSTGEOM__SHIFT      6

#define NV_PGRAPH_CCACHE                                0x00405000
#define NV_PGRAPH_CCACHE__ESIZE                         0x00000400

#define NV_PGRAPH_CCACHE_UNK04(i0)                      (0x00405004UL + 0x8UL*(i0))
#define NV_PGRAPH_CCACHE_UNK04__ESIZE                   0x00000008
#define NV_PGRAPH_CCACHE_UNK04__LEN                     0x00000002

#define NV_PGRAPH_CCACHE_UNK04_UNK0(i0)                 (0x00405004UL + 0x8UL*(i0))

#define NV_PGRAPH_CCACHE_UNK04_UNK1(i0)                 (0x00405008UL + 0x8UL*(i0))

#define NV_PGRAPH_CCACHE_TRAP                           0x00405018
#define NV_PGRAPH_CCACHE_TRAP_FAULT                     0x00000001
#define NV_PGRAPH_CCACHE_TRAP_UNK1                      0x00000002
#define NV_PGRAPH_CCACHE_TRAP_UNK2                      0x00000004
#define NV_PGRAPH_CCACHE_TRAP_CLEAR                     0x40000000
#define NV_PGRAPH_CCACHE_TRAP_ENABLE                    0x80000000

#define NV_PGRAPH_CCACHE_CG                             0x00405028  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_M2MF                                  0x00406800
#define NV_PGRAPH_M2MF__ESIZE                           0x00000400

#define NV_PGRAPH_M2MF_TRAP                             0x00406800
#define NV_PGRAPH_M2MF_TRAP_NOTIFY                      0x00000001
#define NV_PGRAPH_M2MF_TRAP_IN                          0x00000002
#define NV_PGRAPH_M2MF_TRAP_OUT                         0x00000004
#define NV_PGRAPH_M2MF_TRAP_CLEAR                       0x40000000
#define NV_PGRAPH_M2MF_TRAP_ENABLE                      0x80000000

#define NV_PGRAPH_M2MF_OFFSET_IN_0_HIGH                 0x0040684c

#define NV_PGRAPH_M2MF_OFFSET_IN_0_LOW                  0x00406850

#define NV_PGRAPH_M2MF_OFFSET_IN_1_HIGH                 0x00406854

#define NV_PGRAPH_M2MF_OFFSET_IN_1_LOW                  0x00406858

#define NV_PGRAPH_M2MF_OFFSET_OUT_0_HIGH                0x00406888

#define NV_PGRAPH_M2MF_OFFSET_OUT_0_LOW                 0x0040688c

#define NV_PGRAPH_M2MF_OFFSET_OUT_1_HIGH                0x00406890

#define NV_PGRAPH_M2MF_OFFSET_OUT_1_LOW                 0x00406894

#define NV_PGRAPH_UNK_CHANINST(i0)                      (0x00406ff0UL + 0x4UL*(i0))
#define NV_PGRAPH_UNK_CHANINST__ESIZE                   0x00000004
#define NV_PGRAPH_UNK_CHANINST__LEN                     0x00000003

#define NV_PGRAPH_ROP(i0)                               (0x00407000UL + 0x100UL*(i0))
#define NV_PGRAPH_ROP__ESIZE                            0x00000100
#define NV_PGRAPH_ROP__LEN                              0x00000008

#define NV_PGRAPH_ROP_CROP(i0)                          (0x00407000UL + 0x100UL*(i0))
#define NV_PGRAPH_ROP_CROP__ESIZE                       0x00000080

#define NV_PGRAPH_ROP_CROP_PM_MUX(i0)                   (0x00407008UL + 0x100UL*(i0))
#define NV_PGRAPH_ROP_CROP_PM_MUX_SEL0__MASK            0x0000000f
#define NV_PGRAPH_ROP_CROP_PM_MUX_SEL0__SHIFT           0
#define NV_PGRAPH_ROP_CROP_PM_MUX_SEL1__MASK            0x00070000
#define NV_PGRAPH_ROP_CROP_PM_MUX_SEL1__SHIFT           16
#define NV_PGRAPH_ROP_CROP_PM_MUX_ENABLE                0x80000000

#define NV_PGRAPH_ROP_CROP_CG(i0)                       (0x0040700cUL + 0x100UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_ROP_CROP_BANKCFG(i0)                  (0x00407010UL + 0x100UL*(i0))

#define NV_PGRAPH_ROP_ZROP(i0)                          (0x00407080UL + 0x100UL*(i0))
#define NV_PGRAPH_ROP_ZROP__ESIZE                       0x00000080

#define NV_PGRAPH_ROP_ZROP_PM_MUX(i0)                   (0x0040708cUL + 0x100UL*(i0))
#define NV_PGRAPH_ROP_ZROP_PM_MUX_SEL0__MASK            0x0000000f
#define NV_PGRAPH_ROP_ZROP_PM_MUX_SEL0__SHIFT           0
#define NV_PGRAPH_ROP_ZROP_PM_MUX_SEL1__MASK            0x000f0000
#define NV_PGRAPH_ROP_ZROP_PM_MUX_SEL1__SHIFT           16
#define NV_PGRAPH_ROP_ZROP_PM_MUX_ENABLE                0x80000000

#define NV_PGRAPH_ROP_ZROP_CG(i0)                       (0x00407090UL + 0x100UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_ROP_ZROP_BANKCFG(i0)                  (0x00407094UL + 0x100UL*(i0))

#define NV_PGRAPH_ZBAR                                  0x00407c00
#define NV_PGRAPH_ZBAR__ESIZE                           0x00000100

#define NV_PGRAPH_ZBAR_PM                               0x00407c04
#define NV_PGRAPH_ZBAR_PM_PM_SEL_0__MASK                0x000000ff
#define NV_PGRAPH_ZBAR_PM_PM_SEL_0__SHIFT               0
#define NV_PGRAPH_ZBAR_PM_PM_SEL_1__MASK                0x0000ff00
#define NV_PGRAPH_ZBAR_PM_PM_SEL_1__SHIFT               8
#define NV_PGRAPH_ZBAR_PM_PM_SEL_2__MASK                0x00ff0000
#define NV_PGRAPH_ZBAR_PM_PM_SEL_2__SHIFT               16
#define NV_PGRAPH_ZBAR_PM_PM_SEL_3__MASK                0xff000000
#define NV_PGRAPH_ZBAR_PM_PM_SEL_3__SHIFT               24

#define NV_PGRAPH_CBAR                                  0x00407d00
#define NV_PGRAPH_CBAR__ESIZE                           0x00000100

#define NV_PGRAPH_CBAR_SAMPLECNT                        0x00407d00

#define NV_PGRAPH_CBAR_PM_0                             0x00407d10
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_0__MASK              0x000000ff
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_0__SHIFT             0
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_1__MASK              0x0000ff00
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_1__SHIFT             8
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_2__MASK              0x00ff0000
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_2__SHIFT             16
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_3__MASK              0xff000000
#define NV_PGRAPH_CBAR_PM_0_PM_SEL_3__SHIFT             24

#define NV_PGRAPH_CBAR_PM_1                             0x00407d14
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_0__MASK              0x000000ff
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_0__SHIFT             0
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_1__MASK              0x0000ff00
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_1__SHIFT             8
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_2__MASK              0x00ff0000
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_2__SHIFT             16
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_3__MASK              0xff000000
#define NV_PGRAPH_CBAR_PM_1_PM_SEL_3__SHIFT             24

#define NV_PGRAPH_CBAR_BANKCFG                          0x00407d20

#define NV_PGRAPH_TPC(i0)                               (0x00408000UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC__ESIZE                            0x00001000
#define NV_PGRAPH_TPC__LEN                              0x00000008

#define NV_PGRAPH_TPC_MP(i0, i1)                        (0x00408200UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP__ESIZE                         0x00000080
#define NV_PGRAPH_TPC_MP__LEN                           0x00000002

#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0(i0, i1)          (0x00408200UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_FP_START_ID__MASK 0x003fffff
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_FP_START_ID__SHIFT 0
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_FP_START_ID__SHR 2
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_FP_CALL_LIMIT_LOG__MASK 0x03c00000
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_FP_CALL_LIMIT_LOG__SHIFT 22
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_VP_START_ID__MASK 0x0000fffffc000000ULL
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_VP_START_ID__SHIFT 26
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_VP_START_ID__SHR 2
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_VP_CALL_LIMIT_LOG__MASK 0x000f000000000000ULL
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_0_VP_CALL_LIMIT_LOG__SHIFT 48

#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1(i0, i1)          (0x00408208UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_GP_START_ID__MASK 0x003fffff
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_GP_START_ID__SHIFT 0
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_GP_START_ID__SHR 2
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_GP_CALL_LIMIT_LOG__MASK 0x03c00000
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_GP_CALL_LIMIT_LOG__SHIFT 22
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_UNK1568_UNK02B0__MASK 0x03fffffffc000000ULL
#define NV_PGRAPH_TPC_MP_CODE_CONFIG_1_UNK1568_UNK02B0__SHIFT 26

#define NV_PGRAPH_TPC_MP_PM_SIG(i0, i1)                 (0x00408210UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_PM_SIG_0__MASK                 0x000000ff
#define NV_PGRAPH_TPC_MP_PM_SIG_0__SHIFT                0
#define NV_PGRAPH_TPC_MP_PM_SIG_1__MASK                 0x0000ff00
#define NV_PGRAPH_TPC_MP_PM_SIG_1__SHIFT                8
#define NV_PGRAPH_TPC_MP_PM_SIG_2__MASK                 0x00ff0000
#define NV_PGRAPH_TPC_MP_PM_SIG_2__SHIFT                16
#define NV_PGRAPH_TPC_MP_PM_SIG_3__MASK                 0xff000000
#define NV_PGRAPH_TPC_MP_PM_SIG_3__SHIFT                24

#define NV_PGRAPH_TPC_MP_ERROR_CODE(i0, i1)             (0x00408214UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_ERROR_CODE_STACK_UNDERFLOW     0x00000001
#define NV_PGRAPH_TPC_MP_ERROR_CODE_STACK_MISMATCH      0x00000002
#define NV_PGRAPH_TPC_MP_ERROR_CODE_QUADON_ACTIVE       0x00000004
#define NV_PGRAPH_TPC_MP_ERROR_CODE_TIMEOUT             0x00000008
#define NV_PGRAPH_TPC_MP_ERROR_CODE_DECODE_ERROR        0x00000010
#define NV_PGRAPH_TPC_MP_ERROR_CODE_PM_OVERFLOW         0x00000020
#define NV_PGRAPH_TPC_MP_ERROR_CODE_BREAKPOINT          0x00000040
#define NV_PGRAPH_TPC_MP_ERROR_CODE_UNK16               0x00010000
#define NV_PGRAPH_TPC_MP_ERROR_CODE_UNK17               0x00020000

#define NV_PGRAPH_TPC_MP_UNK18(i0, i1)                  (0x00408218UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_UNK18_UNK12A8_UNK0228_UNK12__MASK 0x000000ff
#define NV_PGRAPH_TPC_MP_UNK18_UNK12A8_UNK0228_UNK12__SHIFT 0
#define NV_PGRAPH_TPC_MP_UNK18_UNK12A8_UNK0228_UNK0     0x00000100
#define NV_PGRAPH_TPC_MP_UNK18_UNK12A8_UNK0228_UNK4__MASK 0x0001fe00
#define NV_PGRAPH_TPC_MP_UNK18_UNK12A8_UNK0228_UNK4__SHIFT 9
#define NV_PGRAPH_TPC_MP_UNK18_UNK12AC_UNK0290          0x00020000
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_0__MASK     0x03fc0000
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_0__SHIFT    18
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_1__MASK     0x00000003fc000000ULL
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_1__SHIFT    26
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_2__MASK     0x000003fc00000000ULL
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_2__SHIFT    34
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_3__MASK     0x0003fc0000000000ULL
#define NV_PGRAPH_TPC_MP_UNK18_PM_SIG_UNIT1_3__SHIFT    42
#define NV_PGRAPH_TPC_MP_UNK18_UNK50__MASK              0x03fc000000000000ULL
#define NV_PGRAPH_TPC_MP_UNK18_UNK50__SHIFT             50
#define NV_PGRAPH_TPC_MP_UNK18_UNK60                    0x1000000000000000ULL

#define NV_PGRAPH_TPC_MP_DECODE_ERROR(i0, i1)           (0x00408220UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_TRAP_INSTRUCTION  0x00000001
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ILLEGAL_OPCODE    0x00000002
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK2              0x00000004
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK3              0x00000008
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK4              0x00000010
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK5              0x00000020
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK6              0x00000040
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK7              0x00000080
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNALIGNED_LONG_INSTRUCTION 0x00000100
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ILLEGAL_POSTINCR  0x00000200
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_LD_A_ST_O_NON_VP_GP 0x00000400
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK11             0x00000800
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK12             0x00001000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK13             0x00002000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_INTERP_NON_FP     0x00004000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_EMIT_NON_GP       0x00008000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK16             0x00010000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK17             0x00020000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK18             0x00040000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK19             0x00080000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK20             0x00100000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK21             0x00200000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK22             0x00400000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ILLEGAL_MEMORY_BYTE 0x00800000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ILLEGAL_MEMORY_SIGN 0x01000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ILLEGAL_MEMORY_SIZE 0x02000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK26             0x04000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK27             0x08000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK28             0x10000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_UNK29             0x20000000
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ADDR__MASK        0x00ffffff00000000ULL
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_ADDR__SHIFT       32
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_WARP__MASK        0x1f00000000000000ULL
#define NV_PGRAPH_TPC_MP_DECODE_ERROR_WARP__SHIFT       56

#define NV_PGRAPH_TPC_MP_PM_COUNTER(i0, i1, i2)         (0x00408228UL + 0x1000UL*(i0) + 0x80UL*(i1) + 0x8UL*(i2))
#define NV_PGRAPH_TPC_MP_PM_COUNTER__ESIZE              0x00000008
#define NV_PGRAPH_TPC_MP_PM_COUNTER__LEN                0x00000004

#define NV_PGRAPH_TPC_MP_PM_FUNC(i0, i1)                (0x00408238UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_PM_FUNC_0__MASK                0x0000ffff
#define NV_PGRAPH_TPC_MP_PM_FUNC_0__SHIFT               0
#define NV_PGRAPH_TPC_MP_PM_FUNC_1__MASK                0xffff0000
#define NV_PGRAPH_TPC_MP_PM_FUNC_1__SHIFT               16
#define NV_PGRAPH_TPC_MP_PM_FUNC_2__MASK                0x0000ffff00000000ULL
#define NV_PGRAPH_TPC_MP_PM_FUNC_2__SHIFT               32
#define NV_PGRAPH_TPC_MP_PM_FUNC_3__MASK                0xffff000000000000ULL
#define NV_PGRAPH_TPC_MP_PM_FUNC_3__SHIFT               48

#define NV_PGRAPH_TPC_MP_REG_ALLOC(i0, i1)              (0x00408240UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_REG_ALLOC_GP_TEMP__MASK        0x000000ff
#define NV_PGRAPH_TPC_MP_REG_ALLOC_GP_TEMP__SHIFT       0
#define NV_PGRAPH_TPC_MP_REG_ALLOC_FP_TEMP__MASK        0x0000ff00
#define NV_PGRAPH_TPC_MP_REG_ALLOC_FP_TEMP__SHIFT       8
#define NV_PGRAPH_TPC_MP_REG_ALLOC_VP_TEMP__MASK        0x00ff0000
#define NV_PGRAPH_TPC_MP_REG_ALLOC_VP_TEMP__SHIFT       16
#define NV_PGRAPH_TPC_MP_REG_ALLOC_UNK24__MASK          0x7f000000
#define NV_PGRAPH_TPC_MP_REG_ALLOC_UNK24__SHIFT         24

#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0(i0, i1)           (0x00408244UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_0__MASK           0x000000ff
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_0__SHIFT          0
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_1__MASK           0x0000ff00
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_1__SHIFT          8
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_2__MASK           0x00ff0000
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_2__SHIFT          16
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_3__MASK           0xff000000
#define NV_PGRAPH_TPC_MP_PM_SIG_UNIT0_3__SHIFT          24

#define NV_PGRAPH_TPC_MP_UNK48(i0, i1)                  (0x00408248UL + 0x1000UL*(i0) + 0x80UL*(i1))

#define NV_PGRAPH_TPC_MP_UNK50(i0, i1)                  (0x00408250UL + 0x1000UL*(i0) + 0x80UL*(i1))

#define NV_PGRAPH_TPC_MP_CONTROL(i0, i1)                (0x00408258UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_COUNT_NONFLAT__MASK 0x000000ff
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_COUNT_NONFLAT__SHIFT 0
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_COUNT__MASK 0x0000ff00
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_COUNT__SHIFT 8
#define NV_PGRAPH_TPC_MP_CONTROL_WATCHDOG__MASK         0x001f0000
#define NV_PGRAPH_TPC_MP_CONTROL_WATCHDOG__SHIFT        16
#define NV_PGRAPH_TPC_MP_CONTROL_KILL                   0x00200000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_ENABLE_0 0x00400000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_ENABLE_1 0x00800000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_ENABLE_2 0x01000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_ENABLE_3 0x02000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0__MASK        0x1c000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0__SHIFT       26
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK0         0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK1         0x04000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK2         0x08000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK3         0x0c000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK4         0x10000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_0_UNK5         0x14000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1__MASK        0xe0000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1__SHIFT       29
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK0         0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK1         0x20000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK2         0x40000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK3         0x60000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK4         0x80000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_1_UNK5         0xa0000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2__MASK        0x0000000700000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2__SHIFT       32
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK0         0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK1         0x0000000100000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK2         0x0000000200000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK3         0x0000000300000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK4         0x0000000400000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_2_UNK5         0x0000000500000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3__MASK        0x0000003800000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3__SHIFT       35
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK0         0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK1         0x0000000800000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK2         0x0000001000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK3         0x0000001800000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK4         0x0000002000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_UNIT_3_UNK5         0x0000002800000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_UNK28   0x0000004000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_UMASK_W 0x0000008000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_UMASK_Z 0x0000010000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_UMASK_Y 0x0000020000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_FP_INTERPOLANT_UMASK_X 0x0000040000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK1690_UNK8           0x0000080000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK1690_UNK4           0x0000100000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK1690_UNK0           0x0000200000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_0__MASK        0x0000400000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_0__SHIFT       46
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_0_LOGOP        0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_0_LOGOP_PULSE  0x0000400000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_1__MASK        0x0000800000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_1__SHIFT       47
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_1_LOGOP        0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_1_LOGOP_PULSE  0x0000800000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_2__MASK        0x0001000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_2__SHIFT       48
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_2_LOGOP        0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_2_LOGOP_PULSE  0x0001000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_3__MASK        0x0002000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_3__SHIFT       49
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_3_LOGOP        0x00000000
#define NV_PGRAPH_TPC_MP_CONTROL_PM_MODE_3_LOGOP_PULSE  0x0002000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK50__MASK            0x003c000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK50__SHIFT           50
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_0     0x0040000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_1     0x0080000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_2     0x0100000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_PM_OVERFLOW_TRAP_3     0x0200000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK58__MASK            0x0c00000000000000ULL
#define NV_PGRAPH_TPC_MP_CONTROL_UNK58__SHIFT           58

#define NV_PGRAPH_TPC_MP_UNK60(i0, i1)                  (0x00408260UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_UNK60_ISA_FLAGS_NONFP_DERIV__MASK 0x00000001
#define NV_PGRAPH_TPC_MP_UNK60_ISA_FLAGS_NONFP_DERIV__SHIFT 0
#define NV_PGRAPH_TPC_MP_UNK60_ISA_FLAGS_NONFP_DERIV_ZERO 0x00000000
#define NV_PGRAPH_TPC_MP_UNK60_ISA_FLAGS_NONFP_DERIV_INF 0x00000001
#define NV_PGRAPH_TPC_MP_UNK60_ISA_FLAGS_MUL_ZERO_WINS  0x00000002
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_0__MASK     0x0000003c
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_0__SHIFT    2
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_1__MASK     0x000003c0
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_1__SHIFT    6
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_2__MASK     0x00003c00
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_2__SHIFT    10
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_3__MASK     0x0003c000
#define NV_PGRAPH_TPC_MP_UNK60_PM_SIG_UNIT2_3__SHIFT    14

#define NV_PGRAPH_TPC_MP_OPCODE(i0, i1)                 (0x00408270UL + 0x1000UL*(i0) + 0x80UL*(i1))

#define NV_PGRAPH_TPC_MP_PC_PREVIOUS(i0, i1)            (0x00408278UL + 0x1000UL*(i0) + 0x80UL*(i1))
#define NV_PGRAPH_TPC_MP_PC_PREVIOUS_ADDR__MASK         0x00ffffff
#define NV_PGRAPH_TPC_MP_PC_PREVIOUS_ADDR__SHIFT        0
#define NV_PGRAPH_TPC_MP_PC_PREVIOUS_WARP__MASK         0x1f000000
#define NV_PGRAPH_TPC_MP_PC_PREVIOUS_WARP__SHIFT        24

#define NV_PGRAPH_TPC_MPC(i0)                           (0x00408300UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC__ESIZE                        0x00000100

#define NV_PGRAPH_TPC_MPC_CONFIG(i0)                    (0x00408304UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_CONFIG_MP_DEBUG_DISABLE       0x00002000

#define NV_PGRAPH_TPC_MPC_CG(i0)                        (0x00408310UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_MPC_TRAP(i0)                      (0x00408314UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP__MASK               0x7fffffff
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP__SHIFT              0
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_LOCAL_LIMIT_READ    0x00000001
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_LOCAL_LIMIT_WRITE   0x00000010
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_STACK_LIMIT         0x00000040
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_GLOBAL_LIMIT_READ   0x00000100
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_GLOBAL_LIMIT_WRITE  0x00001000
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_MP0                 0x00010000
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_MP1                 0x00020000
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_GLOBAL_LIMIT_RED    0x00040000
#define NV_PGRAPH_TPC_MPC_TRAP_TRAP_GLOBAL_LIMIT_ATOM   0x00400000
#define NV_PGRAPH_TPC_MPC_TRAP_CLEAR                    0x40000000
#define NV_PGRAPH_TPC_MPC_TRAP_ENABLE                   0x80000000

#define NV_PGRAPH_TPC_MPC_TRAP_EN(i0)                   (0x00408318UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_TRAP_EN_LOCAL_LIMIT_READ      0x00000001
#define NV_PGRAPH_TPC_MPC_TRAP_EN_LOCAL_LIMIT_WRITE     0x00000010
#define NV_PGRAPH_TPC_MPC_TRAP_EN_STACK_LIMIT           0x00000040
#define NV_PGRAPH_TPC_MPC_TRAP_EN_GLOBAL_LIMIT_READ     0x00000100
#define NV_PGRAPH_TPC_MPC_TRAP_EN_GLOBAL_LIMIT_WRITE    0x00001000
#define NV_PGRAPH_TPC_MPC_TRAP_EN_MP0                   0x00010000
#define NV_PGRAPH_TPC_MPC_TRAP_EN_MP1                   0x00020000
#define NV_PGRAPH_TPC_MPC_TRAP_EN_GLOBAL_LIMIT_RED      0x00040000
#define NV_PGRAPH_TPC_MPC_TRAP_EN_GLOBAL_LIMIT_ATOM     0x00400000

#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL(i0)              (0x00408330UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_0__MASK          0x000000ff
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_0__SHIFT         0
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_0_MP0_FUNC       0x00000000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_0_MP1_FUNC       0x00000001
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_1__MASK          0x0000ff00
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_1__SHIFT         8
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_1_MP0_FUNC       0x00000000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_1_MP1_FUNC       0x00000100
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_2__MASK          0x00ff0000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_2__SHIFT         16
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_2_MP0_FUNC       0x00000000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_2_MP1_FUNC       0x00010000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_3__MASK          0xff000000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_3__SHIFT         24
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_3_MP0_FUNC       0x00000000
#define NV_PGRAPH_TPC_MPC_PM_GROUP_SEL_3_MP1_FUNC       0x01000000

#define NV_PGRAPH_TPC_MPC_PM_OUT_ENABLE(i0)             (0x0040833cUL + 0x1000UL*(i0))

#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT(i0)          (0x004083b0UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_MP__MASK     0x00000003
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_MP__SHIFT    0
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE__MASK  0x0000003c
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE__SHIFT 2
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_MP_MAIN 0x00000000
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_MISC1  0x00000004
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK2   0x00000008
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_MISC3  0x0000000c
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK4   0x00000010
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK6   0x00000014
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK7   0x00000018
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK9   0x00000020
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK10  0x00000024
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_UNK11  0x00000028
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_SPACE_SFU_LUT 0x0000002c
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_INDEX__MASK  0xffffffc0
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_SELECT_INDEX__SHIFT 6

#define NV_PGRAPH_TPC_MPC_MPC_SMALL_DATA(i0, i1)        (0x004083b4UL + 0x1000UL*(i0) + 0x8UL*(i1))
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_DATA__ESIZE         0x00000008
#define NV_PGRAPH_TPC_MPC_MPC_SMALL_DATA__LEN           0x00000002

#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT(i0)          (0x004083bcUL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_MP__MASK     0x00000003
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_MP__SHIFT    0
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_SPACE__MASK  0x00000004
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_SPACE__SHIFT 2
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_SPACE_REGS   0x00000000
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_SPACE_SHARED 0x00000004
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_RINDEX__MASK 0x00000018
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_RINDEX__SHIFT 3
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_GROUP__MASK  0x00001fe0
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_SELECT_GROUP__SHIFT 5

#define NV_PGRAPH_TPC_MPC_MPC_LARGE_DATA(i0, i1)        (0x004083c0UL + 0x1000UL*(i0) + 0x4UL*(i1))
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_DATA__ESIZE         0x00000004
#define NV_PGRAPH_TPC_MPC_MPC_LARGE_DATA__LEN           0x00000010

#define NV_PGRAPH_TPC_GEOM(i0)                          (0x00408400UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_GEOM__ESIZE                       0x00000400

#define NV_PGRAPH_TPC_GEOM_PM_0(i0)                     (0x0040840cUL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_0__MASK          0x0000003f
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_0__SHIFT         0
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_0_CG_IFACE_DISABLE 0x0000002d
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_1__MASK          0x00003f00
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_1__SHIFT         8
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_1_CG_IFACE_DISABLE 0x00002d00
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_2__MASK          0x003f0000
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_2__SHIFT         16
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_2_CG_IFACE_DISABLE 0x002d0000
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_3__MASK          0x3f000000
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_3__SHIFT         24
#define NV_PGRAPH_TPC_GEOM_PM_0_PM_SEL_3_CG_IFACE_DISABLE 0x2d000000

#define NV_PGRAPH_TPC_GEOM_PM_1(i0)                     (0x00408410UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_4__MASK          0x0000003f
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_4__SHIFT         0
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_4_CG_IFACE_DISABLE 0x0000002d
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_5__MASK          0x00003f00
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_5__SHIFT         8
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_5_CG_IFACE_DISABLE 0x00002d00
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_6__MASK          0x003f0000
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_6__SHIFT         16
#define NV_PGRAPH_TPC_GEOM_PM_1_PM_SEL_6_CG_IFACE_DISABLE 0x002d0000
#define NV_PGRAPH_TPC_GEOM_PM_1_ENABLE                  0x01000000

#define NV_PGRAPH_TPC_GEOM_CG(i0)                       (0x00408414UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX(i0)                           (0x00408800UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_TEX__ESIZE                        0x00000400

#define NV_PGRAPH_TPC_TEX_UNK08(i0)                     (0x00408808UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_TEX_UNK08_PM_ENABLE               0x00000800

#define NV_PGRAPH_TPC_TEX_UNK0_CG(i0)                   (0x00408824UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK1_CG(i0)                   (0x0040882cUL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK2_CG(i0)                   (0x00408830UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK3_CG(i0)                   (0x00408834UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK4_CG(i0)                   (0x00408838UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK5_CG(i0)                   (0x0040883cUL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK6_CG(i0)                   (0x00408840UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK7_CG(i0)                   (0x00408844UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_UNK8_CG(i0)                   (0x00408848UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_TEX_TRAP(i0)                      (0x00408900UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_TEX_TRAP_ANY                      0x00000001
#define NV_PGRAPH_TPC_TEX_TRAP_FAULT                    0x00000002
#define NV_PGRAPH_TPC_TEX_TRAP_STORAGE_TYPE_MISMATCH    0x00000004
#define NV_PGRAPH_TPC_TEX_TRAP_LAYOUT_MISMATCH          0x00000008
#define NV_PGRAPH_TPC_TEX_TRAP_WRONG_MEMTYPE            0x00000020
#define NV_PGRAPH_TPC_TEX_TRAP_CLEAR                    0x40000000
#define NV_PGRAPH_TPC_TEX_TRAP_ENABLE                   0x80000000

#define NV_PGRAPH_TPC_TEX_VSTATUS(i0, i1)               (0x00408914UL + 0x1000UL*(i0) + 0x4UL*(i1))  /* read-only */
#define NV_PGRAPH_TPC_TEX_VSTATUS__ESIZE                0x00000004
#define NV_PGRAPH_TPC_TEX_VSTATUS__LEN                  0x00000002
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK0__MASK            0x00000007  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK0__SHIFT           0
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK1__MASK            0x00000070  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK1__SHIFT           4
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK2__MASK            0x00000700  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK2__SHIFT           8
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK3__MASK            0x00003800  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK3__SHIFT           11
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK4__MASK            0x0001c000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK4__SHIFT           14
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK5__MASK            0x000e0000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK5__SHIFT           17
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK6__MASK            0x00700000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK6__SHIFT           20
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK7__MASK            0x03800000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK7__SHIFT           23
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK8__MASK            0x1c000000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK8__SHIFT           26
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK9__MASK            0xe0000000  /* enum G80_VSTATUS: NV_G80_VSTATUS_* in nv50_defs.h */
#define NV_PGRAPH_TPC_TEX_VSTATUS_UNK9__SHIFT           29

#define NV_PGRAPH_TPC_RAST(i0)                          (0x00408c00UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_RAST__ESIZE                       0x00000200

#define NV_PGRAPH_TPC_RAST_CG(i0)                       (0x00408c04UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_RAST_PM_ENABLE(i0)                (0x00408c08UL + 0x1000UL*(i0))

#define NV_PGRAPH_TPC_PROP(i0)                          (0x00408e00UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_PROP__ESIZE                       0x00000200

#define NV_PGRAPH_TPC_PROP_TRAP(i0)                     (0x00408e08UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_PROP_TRAP_SURF_WIDTH_OVERRUN      0x00000004
#define NV_PGRAPH_TPC_PROP_TRAP_SURF_HEIGHT_OVERRUN     0x00000008
#define NV_PGRAPH_TPC_PROP_TRAP_DST2D_FAULT             0x00000010
#define NV_PGRAPH_TPC_PROP_TRAP_ZETA_FAULT              0x00000020
#define NV_PGRAPH_TPC_PROP_TRAP_RT_FAULT                0x00000040
#define NV_PGRAPH_TPC_PROP_TRAP_CUDA_FAULT              0x00000080
#define NV_PGRAPH_TPC_PROP_TRAP_DST2D_STORAGE_TYPE_MISMATCH 0x00000100
#define NV_PGRAPH_TPC_PROP_TRAP_ZETA_STORAGE_TYPE_MISMATCH 0x00000200
#define NV_PGRAPH_TPC_PROP_TRAP_RT_STORAGE_TYPE_MISMATCH 0x00000400
#define NV_PGRAPH_TPC_PROP_TRAP_DST2D_LAYOUT_MISMATCH   0x00000800
#define NV_PGRAPH_TPC_PROP_TRAP_RT_LAYOUT_MISMATCH      0x00001000
#define NV_PGRAPH_TPC_PROP_TRAP_CLEAR                   0x40000000
#define NV_PGRAPH_TPC_PROP_TRAP_ENABLE                  0x80000000

#define NV_PGRAPH_TPC_PROP_CG(i0)                       (0x00408e28UL + 0x1000UL*(i0))  /* bitset G80_CG: NV_G80_CG_* in nv50_defs.h */

#define NV_PGRAPH_TPC_PROP_PM_MUX(i0)                   (0x00408e50UL + 0x1000UL*(i0))
#define NV_PGRAPH_TPC_PROP_PM_MUX_SEL__MASK             0x0000001f
#define NV_PGRAPH_TPC_PROP_PM_MUX_SEL__SHIFT            0
#define NV_PGRAPH_TPC_PROP_PM_MUX_ENABLE                0x80000000

#define NV_PDISPLAY_INTR_0                              0x00610020
#define NV_PDISPLAY_INTR_0_UNK0                         0x00000001
#define NV_PDISPLAY_INTR_0_UNK1                         0x00000002
#define NV_PDISPLAY_INTR_0_UNK2                         0x00000004
#define NV_PDISPLAY_INTR_0_UNK3                         0x00000008
#define NV_PDISPLAY_INTR_0_UNK4                         0x00000010
#define NV_PDISPLAY_INTR_0_UNK5                         0x00000020
#define NV_PDISPLAY_INTR_0_UNK6                         0x00000040
#define NV_PDISPLAY_INTR_0_FIFO_ERR_MASTER              0x00010000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_FLIP_0              0x00020000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_FLIP_1              0x00040000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_OVERLAY_0           0x00080000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_OVERLAY_1           0x00100000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_OVPOS_0             0x00200000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_OVPOS_1             0x00400000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_CURSOR_0            0x00800000
#define NV_PDISPLAY_INTR_0_FIFO_ERR_CURSOR_1            0x01000000

#define NV_PDISPLAY_INTR_1                              0x00610024
#define NV_PDISPLAY_INTR_1_VBLANK_HEAD_0                0x00000004
#define NV_PDISPLAY_INTR_1_VBLANK_HEAD_1                0x00000008
#define NV_PDISPLAY_INTR_1_CLK_UNK0                     0x00000010
#define NV_PDISPLAY_INTR_1_CLK_UNK1                     0x00000020
#define NV_PDISPLAY_INTR_1_CLK_UNK2                     0x00000040
#define NV_PDISPLAY_INTR_1_UNK8                         0x00000100
#define NV_PDISPLAY_INTR_1_UNK9                         0x00000200

#define NV_PDISPLAY_INTR_EN_0                           0x00610028
#define NV_PDISPLAY_INTR_EN_0_UNK0                      0x00000001
#define NV_PDISPLAY_INTR_EN_0_UNK1                      0x00000002
#define NV_PDISPLAY_INTR_EN_0_UNK2                      0x00000004
#define NV_PDISPLAY_INTR_EN_0_UNK3                      0x00000008
#define NV_PDISPLAY_INTR_EN_0_UNK4                      0x00000010
#define NV_PDISPLAY_INTR_EN_0_UNK5                      0x00000020
#define NV_PDISPLAY_INTR_EN_0_UNK6                      0x00000040
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_MASTER           0x00010000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_FLIP_0           0x00020000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_FLIP_1           0x00040000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_OVERLAY_0        0x00080000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_OVERLAY_1        0x00100000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_OVPOS_0          0x00200000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_OVPOS_1          0x00400000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_CURSOR_0         0x00800000
#define NV_PDISPLAY_INTR_EN_0_FIFO_ERR_CURSOR_1         0x01000000

#define NV_PDISPLAY_INTR_EN_1                           0x0061002c
#define NV_PDISPLAY_INTR_EN_1_VBLANK_HEAD_0             0x00000004
#define NV_PDISPLAY_INTR_EN_1_VBLANK_HEAD_1             0x00000008
#define NV_PDISPLAY_INTR_EN_1_CLK_UNK0                  0x00000010
#define NV_PDISPLAY_INTR_EN_1_CLK_UNK1                  0x00000020
#define NV_PDISPLAY_INTR_EN_1_CLK_UNK2                  0x00000040
#define NV_PDISPLAY_INTR_EN_1_UNK8                      0x00000100
#define NV_PDISPLAY_INTR_EN_1_UNK9                      0x00000200

#endif /* NV50_REGS_H */
