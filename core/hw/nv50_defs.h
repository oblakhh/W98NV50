/*
 * nv50_defs.h - shared G80-family enums, bitsets and in-memory structures
 *
 * GENERATED FILE, DO NOT EDIT.
 * Generator: core/hw/gen/gen_regs.py (run `make gen`; `make test` fails if stale)
 * Input:     core/hw/gen/rnndb, envytools rnndb snapshot at commit
 *            f102b82381f3f11cee113d16374c87091db039d9
 * Variant:   chipset G92
 * Contents:  IB_ENTRY, G80_RAMFC, G80_QUERY, G80_DMAOBJ, G80_PDE, G80_PTE, G80_VM_ENGINE, G80_VM_CLIENT, G80_VM_FAULT, G80_VSTATUS, TIC, TSC,
 *            plus every shared enum/bitset the other generated headers name.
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
 *   g80_defs.xml
 *   memory/g80_vm.xml
 *   fifo/g80_pfifo.xml
 *   nv_defs.xml
 *   graph/nv_3ddefs.xml
 *   graph/g80_texture.xml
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
#ifndef NV50_DEFS_H
#define NV50_DEFS_H

/* bitset IB_ENTRY (fifo/g80_pfifo.xml) */
#define NV_IB_ENTRY_ADDRESS__MASK                       0x000000fffffffffcULL
#define NV_IB_ENTRY_ADDRESS__SHIFT                      2
#define NV_IB_ENTRY_ADDRESS__SHR                        2
#define NV_IB_ENTRY_UNK40                               0x0000010000000000ULL
#define NV_IB_ENTRY_NON_MAIN                            0x0000020000000000ULL
#define NV_IB_ENTRY_SIZE__MASK                          0xfffffc0000000000ULL
#define NV_IB_ENTRY_SIZE__SHIFT                         42
#define NV_IB_ENTRY_SIZE__SHR                           2

/* domain G80_RAMFC (fifo/g80_pfifo.xml) */
#define NV_G80_RAMFC_IB_PUT                             0x00000000

#define NV_G80_RAMFC_IB_GET                             0x00000004

#define NV_G80_RAMFC_DMA_PUT                            0x00000008

#define NV_G80_RAMFC_DMA_PUT_HIGH                       0x0000000c

#define NV_G80_RAMFC_DMA_GET                            0x00000010

#define NV_G80_RAMFC_DMA_GET_HIGH                       0x00000014

#define NV_G80_RAMFC_DMA_MGET                           0x00000018

#define NV_G80_RAMFC_DMA_MGET_HIGH                      0x0000001c

#define NV_G80_RAMFC_DMA_GET_HIGH_RDSHADOW              0x00000020

#define NV_G80_RAMFC_DMA_PUT_HIGH_RDSHADOW              0x00000024

#define NV_G80_RAMFC_DMA_PUT_HIGH_WRSHADOW              0x00000028

#define NV_G80_RAMFC_DMA_MGET_HIGH_RDSHADOW             0x0000002c

#define NV_G80_RAMFC_DMA_STATE                          0x00000030

#define NV_G80_RAMFC_METHOD_COUNT                       0x00000034

#define NV_G80_RAMFC_DMA_DCOUNT_SHADOW                  0x00000038

#define NV_G80_RAMFC_DMA_FETCH                          0x0000003c

#define NV_G80_RAMFC_SUBROUTINE                         0x00000040

#define NV_G80_RAMFC_DMA_TIMESLICE                      0x00000044

#define NV_G80_RAMFC_DMA_INSTANCE                       0x00000048

#define NV_G80_RAMFC_DMA_LIMIT                          0x0000004c

#define NV_G80_RAMFC_IB_ADDRESS_LOW                     0x00000050

#define NV_G80_RAMFC_IB_CONFIG                          0x00000054

#define NV_G80_RAMFC_ENGINE                             0x00000058

#define NV_G80_RAMFC_PULL1                              0x0000005c

#define NV_G80_RAMFC_ACQUIRE_TIMEOUT                    0x00000060

#define NV_G80_RAMFC_ACQUIRE_TIMESTAMP                  0x00000064

#define NV_G80_RAMFC_ACQUIRE_VALUE                      0x00000068

#define NV_G80_RAMFC_SEMAPHORE                          0x0000006c

#define NV_G80_RAMFC_UNK0E4                             0x00000070

#define NV_G80_RAMFC_REF                                0x00000074

#define NV_G80_RAMFC_UNK88                              0x00000078

#define NV_G80_RAMFC_SLI                                0x0000007c

#define NV_G80_RAMFC_RAMHT                              0x00000080

#define NV_G80_RAMFC_CACHE_CNT                          0x00000084

#define NV_G80_RAMFC_CACHE_INST                         0x00000088

#define NV_G80_RAMFC_SEMAPHORE_ADDRESS_HIGH             0x0000008c

#define NV_G80_RAMFC_SEMAPHORE_ADDRESS_LOW              0x00000090

#define NV_G80_RAMFC_SEMAPHORE_SEQUENCE                 0x00000094

#define NV_G80_RAMFC_CHAN_INST                          0x00000098

#define NV_G80_RAMFC_MTHD_UNK28                         0x0000009c

#define NV_G80_RAMFC_UNK304                             0x000000a0

/* domain G80_QUERY (g80_defs.xml) */
#define NV_G80_QUERY__SIZE                              0x00000010
#define NV_G80_QUERY_COUNTER                            0x00000000

#define NV_G80_QUERY_RES                                0x00000004

#define NV_G80_QUERY_TIME                               0x00000008

/* domain G80_DMAOBJ (memory/g80_vm.xml) */
#define NV_G80_DMAOBJ__SIZE                             0x00000018
#define NV_G80_DMAOBJ_FLAGS                             0x00000000
#define NV_G80_DMAOBJ_FLAGS_CLASS__MASK                 0x0000ffff
#define NV_G80_DMAOBJ_FLAGS_CLASS__SHIFT                0
#define NV_G80_DMAOBJ_FLAGS_TARGET__MASK                0x00030000
#define NV_G80_DMAOBJ_FLAGS_TARGET__SHIFT               16
#define NV_G80_DMAOBJ_FLAGS_TARGET_VM                   0x00000000
#define NV_G80_DMAOBJ_FLAGS_TARGET_VRAM                 0x00010000
#define NV_G80_DMAOBJ_FLAGS_TARGET_SYSRAM               0x00020000
#define NV_G80_DMAOBJ_FLAGS_TARGET_SYSRAM_NO_SNOOP      0x00030000
#define NV_G80_DMAOBJ_FLAGS_ACCESSRW__MASK              0x000c0000
#define NV_G80_DMAOBJ_FLAGS_ACCESSRW__SHIFT             18
#define NV_G80_DMAOBJ_FLAGS_ACCESSRW_USEVM              0x00000000
#define NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_ONLY          0x00040000
#define NV_G80_DMAOBJ_FLAGS_ACCESSRW_READ_WRITE         0x00080000
#define NV_G80_DMAOBJ_FLAGS_ACCESSUS__MASK              0x00300000
#define NV_G80_DMAOBJ_FLAGS_ACCESSUS__SHIFT             20
#define NV_G80_DMAOBJ_FLAGS_ACCESSUS_USEVM              0x00000000
#define NV_G80_DMAOBJ_FLAGS_ACCESSUS_USER_SUPERVISOR    0x00100000
#define NV_G80_DMAOBJ_FLAGS_ACCESSUS_SUPERVISOR_ONLY    0x00200000
#define NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__MASK          0x1fc00000  /* enum G80_STORAGE_TYPE: NV_G80_STORAGE_TYPE_* in nv50_defs.h */
#define NV_G80_DMAOBJ_FLAGS_STORAGE_TYPE__SHIFT         22
#define NV_G80_DMAOBJ_FLAGS_COMPRESSION__MASK           0x60000000  /* enum G80_COMPRESSION: NV_G80_COMPRESSION_* in nv50_defs.h */
#define NV_G80_DMAOBJ_FLAGS_COMPRESSION__SHIFT          29
#define NV_G80_DMAOBJ_FLAGS_SUPERVISOR                  0x80000000

#define NV_G80_DMAOBJ_LIMIT                             0x00000004

#define NV_G80_DMAOBJ_START                             0x00000008

#define NV_G80_DMAOBJ_EXTRA                             0x0000000c
#define NV_G80_DMAOBJ_EXTRA_START_HIGH__MASK            0x000000ff
#define NV_G80_DMAOBJ_EXTRA_START_HIGH__SHIFT           0
#define NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__MASK            0xff000000
#define NV_G80_DMAOBJ_EXTRA_LIMIT_HIGH__SHIFT           24

#define NV_G80_DMAOBJ_COMP                              0x00000010
#define NV_G80_DMAOBJ_COMP_TAG_START__MASK              0x00000fff
#define NV_G80_DMAOBJ_COMP_TAG_START__SHIFT             0
#define NV_G80_DMAOBJ_COMP_TAG_LIMIT__MASK              0x0fff0000
#define NV_G80_DMAOBJ_COMP_TAG_LIMIT__SHIFT             16

#define NV_G80_DMAOBJ_EXTRA2                            0x00000014
#define NV_G80_DMAOBJ_EXTRA2_COMP_VRAM_START__MASK      0x0000ffff
#define NV_G80_DMAOBJ_EXTRA2_COMP_VRAM_START__SHIFT     0
#define NV_G80_DMAOBJ_EXTRA2_COMP_VRAM_START__SHR       16
#define NV_G80_DMAOBJ_EXTRA2_PART_CYCLE__MASK           0x00030000
#define NV_G80_DMAOBJ_EXTRA2_PART_CYCLE__SHIFT          16
#define NV_G80_DMAOBJ_EXTRA2_PART_CYCLE_USEVM           0x00000000
#define NV_G80_DMAOBJ_EXTRA2_PART_CYCLE_SHORT           0x00010000
#define NV_G80_DMAOBJ_EXTRA2_PART_CYCLE_LONG            0x00020000
#define NV_G80_DMAOBJ_EXTRA2_ENCRYPTED__MASK            0x000c0000
#define NV_G80_DMAOBJ_EXTRA2_ENCRYPTED__SHIFT           18
#define NV_G80_DMAOBJ_EXTRA2_ENCRYPTED_NO               0x00000000
#define NV_G80_DMAOBJ_EXTRA2_ENCRYPTED_YES              0x00040000
#define NV_G80_DMAOBJ_EXTRA2_ENCRYPTED_USEVM            0x00080000

/* bitset G80_PDE (memory/g80_vm.xml) */
#define NV_G80_PDE_PT_TYPE__MASK                        0x00000003
#define NV_G80_PDE_PT_TYPE__SHIFT                       0
#define NV_G80_PDE_PT_TYPE_NOT_PRESENT                  0x00000000
#define NV_G80_PDE_PT_TYPE_64K                          0x00000001
#define NV_G80_PDE_PT_TYPE_4K                           0x00000003
#define NV_G80_PDE_TARGET__MASK                         0x0000000c
#define NV_G80_PDE_TARGET__SHIFT                        2
#define NV_G80_PDE_TARGET_VRAM                          0x00000000
#define NV_G80_PDE_TARGET_SYSRAM                        0x00000008
#define NV_G80_PDE_TARGET_SYSRAM_NO_SNOOP               0x0000000c
#define NV_G80_PDE_PT_SIZE__MASK                        0x00000060
#define NV_G80_PDE_PT_SIZE__SHIFT                       5
#define NV_G80_PDE_PT_SIZE_FULL                         0x00000000
#define NV_G80_PDE_PT_SIZE_128M                         0x00000020
#define NV_G80_PDE_PT_SIZE_64M                          0x00000040
#define NV_G80_PDE_PT_SIZE_32M                          0x00000060
#define NV_G80_PDE_ADDRESS__MASK                        0x000000fffffff000ULL
#define NV_G80_PDE_ADDRESS__SHIFT                       12
#define NV_G80_PDE_ADDRESS__SHR                         12

/* bitset G80_PTE (memory/g80_vm.xml) */
#define NV_G80_PTE_PRESENT                              0x00000001
#define NV_G80_PTE_READ_ONLY                            0x00000008
#define NV_G80_PTE_TARGET__MASK                         0x00000030
#define NV_G80_PTE_TARGET__SHIFT                        4
#define NV_G80_PTE_TARGET_VRAM                          0x00000000
#define NV_G80_PTE_TARGET_P2P                           0x00000010
#define NV_G80_PTE_TARGET_SYSRAM                        0x00000020
#define NV_G80_PTE_TARGET_SYSRAM_NO_SNOOP               0x00000030
#define NV_G80_PTE_SUPERVISOR_ONLY                      0x00000040
#define NV_G80_PTE_CONTIG_BLOCK_LOG2__MASK              0x00000380
#define NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT             7
#define NV_G80_PTE_ADDRESS__MASK                        0x000000fffffff000ULL
#define NV_G80_PTE_ADDRESS__SHIFT                       12
#define NV_G80_PTE_ADDRESS__SHR                         12
#define NV_G80_PTE_STORAGE_TYPE__MASK                   0x00007f0000000000ULL  /* enum G80_STORAGE_TYPE: NV_G80_STORAGE_TYPE_* in nv50_defs.h */
#define NV_G80_PTE_STORAGE_TYPE__SHIFT                  40
#define NV_G80_PTE_COMPRESSION__MASK                    0x0001800000000000ULL  /* enum G80_COMPRESSION: NV_G80_COMPRESSION_* in nv50_defs.h */
#define NV_G80_PTE_COMPRESSION__SHIFT                   47
#define NV_G80_PTE_TAG__MASK                            0x1ffe000000000000ULL
#define NV_G80_PTE_TAG__SHIFT                           49
#define NV_G80_PTE_PART_CYCLE__MASK                     0x2000000000000000ULL
#define NV_G80_PTE_PART_CYCLE__SHIFT                    61
#define NV_G80_PTE_PART_CYCLE_SHORT                     0x00000000
#define NV_G80_PTE_PART_CYCLE_LONG                      0x2000000000000000ULL
#define NV_G80_PTE_ENCRYPTED                            0x4000000000000000ULL

/* enum G80_VM_ENGINE (memory/g80_vm.xml) */
#define NV_G80_VM_ENGINE_PGRAPH                         0x00000000
#define NV_G80_VM_ENGINE_PVP2                           0x00000001
#define NV_G80_VM_ENGINE_PEEPHOLE                       0x00000004
#define NV_G80_VM_ENGINE_PFIFO                          0x00000005
#define NV_G80_VM_ENGINE_BAR                            0x00000006
#define NV_G80_VM_ENGINE_PMPEG                          0x00000008
#define NV_G80_VM_ENGINE_PBSP                           0x00000009
#define NV_G80_VM_ENGINE_PCIPHER                        0x0000000a
#define NV_G80_VM_ENGINE_PCOUNTER                       0x0000000b
#define NV_G80_VM_ENGINE_SEMAPHORE_BG                   0x0000000c

/* enum G80_VM_CLIENT (memory/g80_vm.xml) */
#define NV_G80_VM_CLIENT_STRMOUT                        0x00000000
#define NV_G80_VM_CLIENT_DISPATCH                       0x00000003
#define NV_G80_VM_CLIENT_PFIFO_WRITE                    0x00000004
#define NV_G80_VM_CLIENT_CCACHE                         0x00000005
#define NV_G80_VM_CLIENT_PVPE                           0x00000006
#define NV_G80_VM_CLIENT_CLIPID                         0x00000007
#define NV_G80_VM_CLIENT_PFIFO_READ                     0x00000008
#define NV_G80_VM_CLIENT_VFETCH                         0x00000009
#define NV_G80_VM_CLIENT_TEXTURE                        0x0000000a
#define NV_G80_VM_CLIENT_PROP                           0x0000000b
#define NV_G80_VM_CLIENT_PVP2                           0x0000000c
#define NV_G80_VM_CLIENT_PBSP                           0x0000000d
#define NV_G80_VM_CLIENT_PCIPHER                        0x0000000e
#define NV_G80_VM_CLIENT_PCOUNTER                       0x0000000f

/* enum G80_VM_FAULT (memory/g80_vm.xml) */
#define NV_G80_VM_FAULT_PT_NOT_PRESENT                  0x00000000
#define NV_G80_VM_FAULT_PT_TOO_SHORT                    0x00000001
#define NV_G80_VM_FAULT_PAGE_NOT_PRESENT                0x00000002
#define NV_G80_VM_FAULT_PAGE_SUPERVISOR_ONLY            0x00000003
#define NV_G80_VM_FAULT_PAGE_READ_ONLY                  0x00000004
#define NV_G80_VM_FAULT_NO_CHANNEL                      0x00000005
#define NV_G80_VM_FAULT_NULL_DMAOBJ                     0x00000006
#define NV_G80_VM_FAULT_WRONG_MEMTYPE                   0x00000007
#define NV_G80_VM_FAULT_VRAM_LIMIT                      0x0000000b
#define NV_G80_VM_FAULT_DMAOBJ_LIMIT                    0x0000000f

/* enum G80_VSTATUS (g80_defs.xml) */
#define NV_G80_VSTATUS_IDLE                             0x00000000
#define NV_G80_VSTATUS_BUSY                             0x00000001
#define NV_G80_VSTATUS_WAITING                          0x00000003
#define NV_G80_VSTATUS_BLOCKED                          0x00000005
#define NV_G80_VSTATUS_PAUSED                           0x00000007

/* domain TIC (graph/g80_texture.xml) */
#define NV_TIC__SIZE                                    0x00000020
#define NV_TIC_0                                        0x00000000
#define NV_TIC_0_PACK_COMPONENTS                        0x40000000
#define NV_TIC_0_W_SOURCE__MASK                         0x38000000  /* enum G80_TIC_SOURCE: NV_G80_TIC_SOURCE_* in nv50_defs.h */
#define NV_TIC_0_W_SOURCE__SHIFT                        27
#define NV_TIC_0_Z_SOURCE__MASK                         0x07000000  /* enum G80_TIC_SOURCE: NV_G80_TIC_SOURCE_* in nv50_defs.h */
#define NV_TIC_0_Z_SOURCE__SHIFT                        24
#define NV_TIC_0_Y_SOURCE__MASK                         0x00e00000  /* enum G80_TIC_SOURCE: NV_G80_TIC_SOURCE_* in nv50_defs.h */
#define NV_TIC_0_Y_SOURCE__SHIFT                        21
#define NV_TIC_0_X_SOURCE__MASK                         0x001c0000  /* enum G80_TIC_SOURCE: NV_G80_TIC_SOURCE_* in nv50_defs.h */
#define NV_TIC_0_X_SOURCE__SHIFT                        18
#define NV_TIC_0_A_DATA_TYPE__MASK                      0x00038000  /* enum G80_TIC_TYPE: NV_G80_TIC_TYPE_* in nv50_defs.h */
#define NV_TIC_0_A_DATA_TYPE__SHIFT                     15
#define NV_TIC_0_B_DATA_TYPE__MASK                      0x00007000  /* enum G80_TIC_TYPE: NV_G80_TIC_TYPE_* in nv50_defs.h */
#define NV_TIC_0_B_DATA_TYPE__SHIFT                     12
#define NV_TIC_0_G_DATA_TYPE__MASK                      0x00000e00  /* enum G80_TIC_TYPE: NV_G80_TIC_TYPE_* in nv50_defs.h */
#define NV_TIC_0_G_DATA_TYPE__SHIFT                     9
#define NV_TIC_0_R_DATA_TYPE__MASK                      0x000001c0  /* enum G80_TIC_TYPE: NV_G80_TIC_TYPE_* in nv50_defs.h */
#define NV_TIC_0_R_DATA_TYPE__SHIFT                     6
#define NV_TIC_0_COMPONENTS_SIZES__MASK                 0x0000003f
#define NV_TIC_0_COMPONENTS_SIZES__SHIFT                0
#define NV_TIC_0_COMPONENTS_SIZES_R32_G32_B32_A32       0x00000001
#define NV_TIC_0_COMPONENTS_SIZES_R16_G16_B16_A16       0x00000003
#define NV_TIC_0_COMPONENTS_SIZES_R32_G32               0x00000004
#define NV_TIC_0_COMPONENTS_SIZES_R32_B24G8             0x00000005
#define NV_TIC_0_COMPONENTS_SIZES_X8B8G8R8              0x00000007
#define NV_TIC_0_COMPONENTS_SIZES_A8B8G8R8              0x00000008
#define NV_TIC_0_COMPONENTS_SIZES_A2B10G10R10           0x00000009
#define NV_TIC_0_COMPONENTS_SIZES_R16_G16               0x0000000c
#define NV_TIC_0_COMPONENTS_SIZES_G8R24                 0x0000000d
#define NV_TIC_0_COMPONENTS_SIZES_G24R8                 0x0000000e
#define NV_TIC_0_COMPONENTS_SIZES_R32                   0x0000000f
#define NV_TIC_0_COMPONENTS_SIZES_A4B4G4R4              0x00000012
#define NV_TIC_0_COMPONENTS_SIZES_A5B5G5R1              0x00000013
#define NV_TIC_0_COMPONENTS_SIZES_A1B5G5R5              0x00000014
#define NV_TIC_0_COMPONENTS_SIZES_B5G6R5                0x00000015
#define NV_TIC_0_COMPONENTS_SIZES_B6G5R5                0x00000016
#define NV_TIC_0_COMPONENTS_SIZES_G8R8                  0x00000018
#define NV_TIC_0_COMPONENTS_SIZES_R16                   0x0000001b
#define NV_TIC_0_COMPONENTS_SIZES_Y8_VIDEO              0x0000001c
#define NV_TIC_0_COMPONENTS_SIZES_R8                    0x0000001d
#define NV_TIC_0_COMPONENTS_SIZES_G4R4                  0x0000001e
#define NV_TIC_0_COMPONENTS_SIZES_R1                    0x0000001f
#define NV_TIC_0_COMPONENTS_SIZES_E5B9G9R9_SHAREDEXP    0x00000020
#define NV_TIC_0_COMPONENTS_SIZES_BF10GF11RF11          0x00000021
#define NV_TIC_0_COMPONENTS_SIZES_G8B8G8R8              0x00000022
#define NV_TIC_0_COMPONENTS_SIZES_B8G8R8G8              0x00000023
#define NV_TIC_0_COMPONENTS_SIZES_DXT1                  0x00000024
#define NV_TIC_0_COMPONENTS_SIZES_DXT23                 0x00000025
#define NV_TIC_0_COMPONENTS_SIZES_DXT45                 0x00000026
#define NV_TIC_0_COMPONENTS_SIZES_DXN1                  0x00000027
#define NV_TIC_0_COMPONENTS_SIZES_DXN2                  0x00000028
#define NV_TIC_0_COMPONENTS_SIZES_Z24S8                 0x00000029
#define NV_TIC_0_COMPONENTS_SIZES_X8Z24                 0x0000002a
#define NV_TIC_0_COMPONENTS_SIZES_S8Z24                 0x0000002b
#define NV_TIC_0_COMPONENTS_SIZES_X4V4Z24__COV4R4V      0x0000002c
#define NV_TIC_0_COMPONENTS_SIZES_X4V4Z24__COV8R8V      0x0000002d
#define NV_TIC_0_COMPONENTS_SIZES_V8Z24__COV4R12V       0x0000002e
#define NV_TIC_0_COMPONENTS_SIZES_ZF32                  0x0000002f
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X24S8            0x00000030
#define NV_TIC_0_COMPONENTS_SIZES_X8Z24_X20V4S8__COV4R4V 0x00000031
#define NV_TIC_0_COMPONENTS_SIZES_X8Z24_X20V4S8__COV8R8V 0x00000032
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X20V4X8__COV4R4V 0x00000033
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X20V4X8__COV8R8V 0x00000034
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X20V4S8__COV4R4V 0x00000035
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X20V4S8__COV8R8V 0x00000036
#define NV_TIC_0_COMPONENTS_SIZES_X8Z24_X16V8S8__COV4R12V 0x00000037
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X16V8X8__COV4R12V 0x00000038
#define NV_TIC_0_COMPONENTS_SIZES_ZF32_X16V8S8__COV4R12V 0x00000039

#define NV_TIC_1                                        0x00000004
#define NV_TIC_1_OFFSET_LOWER__MASK                     0xffffffff
#define NV_TIC_1_OFFSET_LOWER__SHIFT                    0

#define NV_TIC_2                                        0x00000008
#define NV_TIC_2_OFFSET_UPPER__MASK                     0x000000ff
#define NV_TIC_2_OFFSET_UPPER__SHIFT                    0
#define NV_TIC_2_ANISO_SPREAD_MAX_LOG2_LSB__MASK        0x00000300
#define NV_TIC_2_ANISO_SPREAD_MAX_LOG2_LSB__SHIFT       8
#define NV_TIC_2_SRGB_CONVERSION                        0x00000400
#define NV_TIC_2_ANISO_SPREAD_MAX_LOG2_MSB              0x00000800
#define NV_TIC_2_LOD_ANISO_QUALITY_2                    0x00001000
#define NV_TIC_2_COLOR_KEY_OP                           0x00002000
#define NV_TIC_2_TEXTURE_TYPE__MASK                     0x0003c000
#define NV_TIC_2_TEXTURE_TYPE__SHIFT                    14
#define NV_TIC_2_TEXTURE_TYPE_ONE_D                     0x00000000
#define NV_TIC_2_TEXTURE_TYPE_TWO_D                     0x00004000
#define NV_TIC_2_TEXTURE_TYPE_THREE_D                   0x00008000
#define NV_TIC_2_TEXTURE_TYPE_CUBEMAP                   0x0000c000
#define NV_TIC_2_TEXTURE_TYPE_ONE_D_ARRAY               0x00010000
#define NV_TIC_2_TEXTURE_TYPE_TWO_D_ARRAY               0x00014000
#define NV_TIC_2_TEXTURE_TYPE_ONE_D_BUFFER              0x00018000
#define NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP           0x0001c000
#define NV_TIC_2_TEXTURE_TYPE_CUBE_ARRAY                0x00020000
#define NV_TIC_2_LAYOUT__MASK                           0x00040000
#define NV_TIC_2_LAYOUT__SHIFT                          18
#define NV_TIC_2_LAYOUT_BLOCKLINEAR                     0x00000000
#define NV_TIC_2_LAYOUT_PITCH                           0x00040000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH__MASK             0x00380000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH__SHIFT            19
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH__MIN              0x00000000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH__MAX              0x00000000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_ONE               0x00000000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_TWO               0x00080000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_FOUR              0x00100000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_EIGHT             0x00180000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_SIXTEEN           0x00200000
#define NV_TIC_2_GOBS_PER_BLOCK_WIDTH_THIRTYTWO         0x00280000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT__MASK            0x01c00000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT__SHIFT           22
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_ONE              0x00000000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_TWO              0x00400000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_FOUR             0x00800000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_EIGHT            0x00c00000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_SIXTEEN          0x01000000
#define NV_TIC_2_GOBS_PER_BLOCK_HEIGHT_THIRTYTWO        0x01400000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH__MASK             0x0e000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH__SHIFT            25
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_ONE               0x00000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_TWO               0x02000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_FOUR              0x04000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_EIGHT             0x06000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_SIXTEEN           0x08000000
#define NV_TIC_2_GOBS_PER_BLOCK_DEPTH_THIRTYTWO         0x0a000000
#define NV_TIC_2_SECTOR_PROMOTION__MASK                 0x30000000
#define NV_TIC_2_SECTOR_PROMOTION__SHIFT                28
#define NV_TIC_2_SECTOR_PROMOTION_NO_PROMOTION          0x00000000
#define NV_TIC_2_SECTOR_PROMOTION_PROMOTE_TO_2_V        0x10000000
#define NV_TIC_2_SECTOR_PROMOTION_PROMOTE_TO_2_H        0x20000000
#define NV_TIC_2_SECTOR_PROMOTION_PROMOTE_TO_4          0x30000000
#define NV_TIC_2_BORDER_SOURCE__MASK                    0x40000000
#define NV_TIC_2_BORDER_SOURCE__SHIFT                   30
#define NV_TIC_2_BORDER_SOURCE_TEXTURE                  0x00000000
#define NV_TIC_2_BORDER_SOURCE_COLOR                    0x40000000
#define NV_TIC_2_NORMALIZED_COORDS                      0x80000000

#define NV_TIC_3                                        0x0000000c
#define NV_TIC_3_PITCH__MASK                            0x000fffff
#define NV_TIC_3_PITCH__SHIFT                           0
#define NV_TIC_3_LOD_ANISO_QUALITY__MASK                0x00100000
#define NV_TIC_3_LOD_ANISO_QUALITY__SHIFT               20
#define NV_TIC_3_LOD_ANISO_QUALITY_LOW                  0x00000000
#define NV_TIC_3_LOD_ANISO_QUALITY_HIGH                 0x00100000
#define NV_TIC_3_LOD_ISO_QUALITY__MASK                  0x00200000
#define NV_TIC_3_LOD_ISO_QUALITY__SHIFT                 21
#define NV_TIC_3_LOD_ISO_QUALITY_LOW                    0x00000000
#define NV_TIC_3_LOD_ISO_QUALITY_HIGH                   0x00200000
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER__MASK     0x00c00000
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER__SHIFT    22
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER_NONE      0x00000000
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER_CONST_ONE 0x00400000
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER_CONST_TWO 0x00800000
#define NV_TIC_3_ANISO_COARSE_SPREAD_MODIFIER_SQRT      0x00c00000
#define NV_TIC_3_ANISO_SPREAD_SCALE__MASK               0x1f000000
#define NV_TIC_3_ANISO_SPREAD_SCALE__SHIFT              24
#define NV_TIC_3_USE_HEADER_OPT_CONTROL                 0x20000000
#define NV_TIC_3_ANISO_CLAMP_AT_MAX_LOD                 0x40000000
#define NV_TIC_3_ANISO_POW2                             0x80000000

#define NV_TIC_4                                        0x00000010
#define NV_TIC_4_WIDTH__MASK                            0x3fffffff
#define NV_TIC_4_WIDTH__SHIFT                           0
#define NV_TIC_4_DEPTH_TEXTURE                          0x40000000
#define NV_TIC_4_USE_TEXTURE_HEADER_V2                  0x80000000

#define NV_TIC_5                                        0x00000014
#define NV_TIC_5_MAP_MIP_LEVEL__MASK                    0xf0000000
#define NV_TIC_5_MAP_MIP_LEVEL__SHIFT                   28
#define NV_TIC_5_DEPTH__MASK                            0x0fff0000
#define NV_TIC_5_DEPTH__SHIFT                           16
#define NV_TIC_5_HEIGHT__MASK                           0x0000ffff
#define NV_TIC_5_HEIGHT__SHIFT                          0

#define NV_TIC_6                                        0x00000018
#define NV_TIC_6_TRILIN_OPT__MASK                       0x0000001f
#define NV_TIC_6_TRILIN_OPT__SHIFT                      0
#define NV_TIC_6_MIP_LOD_BIAS__MASK                     0x0003ffe0
#define NV_TIC_6_MIP_LOD_BIAS__SHIFT                    5
#define NV_TIC_6_MIP_LOD_BIAS__RADIX                    0x00000008
#define NV_TIC_6_ANISO_BIAS__MASK                       0x00780000
#define NV_TIC_6_ANISO_BIAS__SHIFT                      19
#define NV_TIC_6_ANISO_BIAS__RADIX                      0x00000004
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC__MASK           0x01800000
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC__SHIFT          23
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC_HALF            0x00000000
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC_ONE             0x00800000
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC_TWO             0x01000000
#define NV_TIC_6_ANISO_FINE_SPREAD_FUNC_MAX             0x01800000
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC__MASK         0x06000000
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC__SHIFT        25
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC_HALF          0x00000000
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC_ONE           0x02000000
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC_TWO           0x04000000
#define NV_TIC_6_ANISO_COARSE_SPREAD_FUNC_MAX           0x06000000
#define NV_TIC_6_MAX_ANISOTROPY__MASK                   0x38000000
#define NV_TIC_6_MAX_ANISOTROPY__SHIFT                  27
#define NV_TIC_6_MAX_ANISOTROPY_1_TO_1                  0x00000000
#define NV_TIC_6_MAX_ANISOTROPY_2_TO_1                  0x08000000
#define NV_TIC_6_MAX_ANISOTROPY_4_TO_1                  0x10000000
#define NV_TIC_6_MAX_ANISOTROPY_6_TO_1                  0x18000000
#define NV_TIC_6_MAX_ANISOTROPY_8_TO_1                  0x20000000
#define NV_TIC_6_MAX_ANISOTROPY_10_TO_1                 0x28000000
#define NV_TIC_6_MAX_ANISOTROPY_12_TO_1                 0x30000000
#define NV_TIC_6_MAX_ANISOTROPY_16_TO_1                 0x38000000
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER__MASK       0xc0000000
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER__SHIFT      30
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER_NONE        0x00000000
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER_CONST_ONE   0x40000000
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER_CONST_TWO   0x80000000
#define NV_TIC_6_ANISO_FINE_SPREAD_MODIFIER_SQRT        0xc0000000

#define NV_TIC_7                                        0x0000001c
#define NV_TIC_7_RES_VIEW_MIN_MIP_LEVEL__MASK           0x0000000f
#define NV_TIC_7_RES_VIEW_MIN_MIP_LEVEL__SHIFT          0
#define NV_TIC_7_RES_VIEW_MAX_MIP_LEVEL__MASK           0x000000f0
#define NV_TIC_7_RES_VIEW_MAX_MIP_LEVEL__SHIFT          4
#define NV_TIC_7_HEIGHT_MSB                             0x00000100
#define NV_TIC_7_MULTI_SAMPLE_COUNT__MASK               0x0000f000
#define NV_TIC_7_MULTI_SAMPLE_COUNT__SHIFT              12
#define NV_TIC_7_MULTI_SAMPLE_COUNT_1X1                 0x00000000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_2X1                 0x00001000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_2X2                 0x00002000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_4X2                 0x00003000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_2X2_VC_4            0x00008000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_2X2_VC_12           0x00009000
#define NV_TIC_7_MULTI_SAMPLE_COUNT_4X2_VC_8            0x0000a000
#define NV_TIC_7_MIN_LOD_CLAMP__MASK                    0x0fff0000
#define NV_TIC_7_MIN_LOD_CLAMP__SHIFT                   16
#define NV_TIC_7_MIN_LOD_CLAMP__RADIX                   0x00000008
#define NV_TIC_7_DEPTH_MSB__MASK                        0x70000000
#define NV_TIC_7_DEPTH_MSB__SHIFT                       28

/* domain TSC (graph/g80_texture.xml) */
#define NV_TSC__SIZE                                    0x00000020
#define NV_TSC_0                                        0x00000000
#define NV_TSC_0_ADDRESS_U__MASK                        0x00000007  /* enum G80_TSC_WRAP: NV_G80_TSC_WRAP_* in nv50_defs.h */
#define NV_TSC_0_ADDRESS_U__SHIFT                       0
#define NV_TSC_0_ADDRESS_V__MASK                        0x00000038  /* enum G80_TSC_WRAP: NV_G80_TSC_WRAP_* in nv50_defs.h */
#define NV_TSC_0_ADDRESS_V__SHIFT                       3
#define NV_TSC_0_ADDRESS_P__MASK                        0x000001c0  /* enum G80_TSC_WRAP: NV_G80_TSC_WRAP_* in nv50_defs.h */
#define NV_TSC_0_ADDRESS_P__SHIFT                       6
#define NV_TSC_0_DEPTH_COMPARE                          0x00000200
#define NV_TSC_0_DEPTH_COMPARE_FUNC__MASK               0x00001c00
#define NV_TSC_0_DEPTH_COMPARE_FUNC__SHIFT              10
#define NV_TSC_0_DEPTH_COMPARE_FUNC_NEVER               0x00000000
#define NV_TSC_0_DEPTH_COMPARE_FUNC_LESS                0x00000400
#define NV_TSC_0_DEPTH_COMPARE_FUNC_EQUAL               0x00000800
#define NV_TSC_0_DEPTH_COMPARE_FUNC_LEQUAL              0x00000c00
#define NV_TSC_0_DEPTH_COMPARE_FUNC_GREATER             0x00001000
#define NV_TSC_0_DEPTH_COMPARE_FUNC_NOTEQUAL            0x00001400
#define NV_TSC_0_DEPTH_COMPARE_FUNC_GEQUAL              0x00001800
#define NV_TSC_0_DEPTH_COMPARE_FUNC_ALWAYS              0x00001c00
#define NV_TSC_0_SRGB_CONVERSION                        0x00002000
#define NV_TSC_0_FONT_FILTER_WIDTH__MASK                0x0001c000
#define NV_TSC_0_FONT_FILTER_WIDTH__SHIFT               14
#define NV_TSC_0_FONT_FILTER_HEIGHT__MASK               0x000e0000
#define NV_TSC_0_FONT_FILTER_HEIGHT__SHIFT              17
#define NV_TSC_0_MAX_ANISOTROPY__MASK                   0x00700000
#define NV_TSC_0_MAX_ANISOTROPY__SHIFT                  20
#define NV_TSC_0_MAX_ANISOTROPY_1_TO_1                  0x00000000
#define NV_TSC_0_MAX_ANISOTROPY_2_TO_1                  0x00100000
#define NV_TSC_0_MAX_ANISOTROPY_4_TO_1                  0x00200000
#define NV_TSC_0_MAX_ANISOTROPY_6_TO_1                  0x00300000
#define NV_TSC_0_MAX_ANISOTROPY_8_TO_1                  0x00400000
#define NV_TSC_0_MAX_ANISOTROPY_10_TO_1                 0x00500000
#define NV_TSC_0_MAX_ANISOTROPY_12_TO_1                 0x00600000
#define NV_TSC_0_MAX_ANISOTROPY_16_TO_1                 0x00700000

#define NV_TSC_1                                        0x00000004
#define NV_TSC_1_MAG_FILTER__MASK                       0x00000003
#define NV_TSC_1_MAG_FILTER__SHIFT                      0
#define NV_TSC_1_MAG_FILTER_NEAREST                     0x00000001
#define NV_TSC_1_MAG_FILTER_LINEAR                      0x00000002
#define NV_TSC_1_MIN_FILTER__MASK                       0x00000030
#define NV_TSC_1_MIN_FILTER__SHIFT                      4
#define NV_TSC_1_MIN_FILTER_NEAREST                     0x00000010
#define NV_TSC_1_MIN_FILTER_LINEAR                      0x00000020
#define NV_TSC_1_MIP_FILTER__MASK                       0x000000c0
#define NV_TSC_1_MIP_FILTER__SHIFT                      6
#define NV_TSC_1_MIP_FILTER_NONE                        0x00000040
#define NV_TSC_1_MIP_FILTER_NEAREST                     0x00000080
#define NV_TSC_1_MIP_FILTER_LINEAR                      0x000000c0
#define NV_TSC_1_MIP_LOD_BIAS__MASK                     0x01fff000
#define NV_TSC_1_MIP_LOD_BIAS__SHIFT                    12
#define NV_TSC_1_MIP_LOD_BIAS__RADIX                    0x00000008
#define NV_TSC_1_TRILIN_OPT__MASK                       0x7c000000
#define NV_TSC_1_TRILIN_OPT__SHIFT                      26

#define NV_TSC_2                                        0x00000008
#define NV_TSC_2_MIN_LOD_CLAMP__MASK                    0x00000fff
#define NV_TSC_2_MIN_LOD_CLAMP__SHIFT                   0
#define NV_TSC_2_MIN_LOD_CLAMP__RADIX                   0x00000008
#define NV_TSC_2_MAX_LOD_CLAMP__MASK                    0x00fff000
#define NV_TSC_2_MAX_LOD_CLAMP__SHIFT                   12
#define NV_TSC_2_MAX_LOD_CLAMP__RADIX                   0x00000008
#define NV_TSC_2_SRGB_BORDER_COLOR_R__MASK              0xff000000
#define NV_TSC_2_SRGB_BORDER_COLOR_R__SHIFT             24

#define NV_TSC_3                                        0x0000000c
#define NV_TSC_3_SRGB_BORDER_COLOR_G__MASK              0x000ff000
#define NV_TSC_3_SRGB_BORDER_COLOR_G__SHIFT             12
#define NV_TSC_3_SRGB_BORDER_COLOR_B__MASK              0x0ff00000
#define NV_TSC_3_SRGB_BORDER_COLOR_B__SHIFT             20

#define NV_TSC_4                                        0x00000010
#define NV_TSC_4_BORDER_COLOR_R__MASK                   0xffffffff
#define NV_TSC_4_BORDER_COLOR_R__SHIFT                  0

#define NV_TSC_5                                        0x00000014
#define NV_TSC_5_BORDER_COLOR_G__MASK                   0xffffffff
#define NV_TSC_5_BORDER_COLOR_G__SHIFT                  0

#define NV_TSC_6                                        0x00000018
#define NV_TSC_6_BORDER_COLOR_B__MASK                   0xffffffff
#define NV_TSC_6_BORDER_COLOR_B__SHIFT                  0

#define NV_TSC_7                                        0x0000001c
#define NV_TSC_7_BORDER_COLOR_A__MASK                   0xffffffff
#define NV_TSC_7_BORDER_COLOR_A__SHIFT                  0

/* enum G80_STORAGE_TYPE (memory/g80_vm.xml) */
#define NV_G80_STORAGE_TYPE_PITCH                       0x00000000
#define NV_G80_STORAGE_TYPE_S8_Z24_MS1                  0x00000010
#define NV_G80_STORAGE_TYPE_S8_Z24_MS2                  0x00000011
#define NV_G80_STORAGE_TYPE_S8_Z24_MS4                  0x00000012
#define NV_G80_STORAGE_TYPE_S8_Z24_MS8                  0x00000013
#define NV_G80_STORAGE_TYPE_S8_Z24_LSR_MS1              0x00000018
#define NV_G80_STORAGE_TYPE_S8_Z24_LSR_MS2              0x00000019
#define NV_G80_STORAGE_TYPE_S8_Z24_LSR_MS4              0x0000001a
#define NV_G80_STORAGE_TYPE_S8_Z24_LSR_MS8              0x0000001b
#define NV_G80_STORAGE_TYPE_Z24_S8_MS1                  0x00000020
#define NV_G80_STORAGE_TYPE_Z24_S8_MS2                  0x00000021
#define NV_G80_STORAGE_TYPE_Z24_S8_MS4                  0x00000022
#define NV_G80_STORAGE_TYPE_Z24_S8_MS8                  0x00000023
#define NV_G80_STORAGE_TYPE_Z24_C8_MS4_CS4              0x00000024
#define NV_G80_STORAGE_TYPE_Z24_C8_MS4_CS12             0x00000025
#define NV_G80_STORAGE_TYPE_Z24_C8_MS8_CS8              0x00000026
#define NV_G80_STORAGE_TYPE_Z24_S8_MS1_LSR              0x00000028
#define NV_G80_STORAGE_TYPE_Z24_S8_MS2_LSR              0x00000029
#define NV_G80_STORAGE_TYPE_Z24_S8_MS4_LSR              0x0000002a
#define NV_G80_STORAGE_TYPE_Z24_S8_MS8_LSR              0x0000002b
#define NV_G80_STORAGE_TYPE_Z24_C8_MS4_CS4_LSR          0x0000002c
#define NV_G80_STORAGE_TYPE_Z24_C8_MS4_CS12_LSR         0x0000002d
#define NV_G80_STORAGE_TYPE_Z24_C8_MS8_CS8_LSR          0x0000002e
#define NV_G80_STORAGE_TYPE_Z32_MS1                     0x00000040
#define NV_G80_STORAGE_TYPE_Z32_MS2                     0x00000041
#define NV_G80_STORAGE_TYPE_Z32_MS4                     0x00000042
#define NV_G80_STORAGE_TYPE_Z32_MS8                     0x00000043
#define NV_G80_STORAGE_TYPE_Z32_MS1_LSR                 0x00000047
#define NV_G80_STORAGE_TYPE_Z32_MS2_LSR                 0x00000048
#define NV_G80_STORAGE_TYPE_Z32_MS4_LSR                 0x00000049
#define NV_G80_STORAGE_TYPE_Z32_MS8_LSR                 0x0000004a
#define NV_G80_STORAGE_TYPE_Z24_X8_S8_C8_X16_MS4_CS4    0x00000054
#define NV_G80_STORAGE_TYPE_Z24_X8_S8_C8_X16_MS4_CS12   0x00000055
#define NV_G80_STORAGE_TYPE_Z24_X8_S8_C8_X16_MS8_CS8    0x00000056
#define NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1              0x00000060
#define NV_G80_STORAGE_TYPE_Z32_S8_X24_MS2              0x00000061
#define NV_G80_STORAGE_TYPE_Z32_S8_X24_MS4              0x00000062
#define NV_G80_STORAGE_TYPE_Z32_S8_X24_MS8              0x00000063
#define NV_G80_STORAGE_TYPE_Z32_S8_C8_X16_MS4_CS4       0x00000064
#define NV_G80_STORAGE_TYPE_Z32_S8_C8_X16_MS4_CS12      0x00000065
#define NV_G80_STORAGE_TYPE_Z32_S8_C8_X16_MS8_CS8       0x00000066
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR                 0x00000070
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_LSR             0x00000072
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_128             0x00000074
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_128_LSR         0x00000076
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS4          0x00000078
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS8          0x00000079
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS4_LSR      0x0000007a
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS8_LSR      0x0000007b
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_64_MS4          0x0000007c
#define NV_G80_STORAGE_TYPE_BLOCKLINEAR_64_MS8          0x0000007d
#define NV_G80_STORAGE_TYPE_USEVM                       0x0000007f

/* enum G80_COMPRESSION (memory/g80_vm.xml) */
#define NV_G80_COMPRESSION_NONE                         0x00000000
#define NV_G80_COMPRESSION_SINGLE                       0x00000001
#define NV_G80_COMPRESSION_DOUBLE                       0x00000002
#define NV_G80_COMPRESSION_USEVM                        0x00000003

/* bitset G80_CG (g80_defs.xml) */
#define NV_G80_CG_IDLE_TIMEOUT__MASK                    0x0000003f
#define NV_G80_CG_IDLE_TIMEOUT__SHIFT                   0
#define NV_G80_CG_IDLE_TIMEOUT_ENABLE                   0x00000040
#define NV_G80_CG_INTERFACE_REENABLE_TIME__MASK         0x000f0000
#define NV_G80_CG_INTERFACE_REENABLE_TIME__SHIFT        16
#define NV_G80_CG_THROTTLE_DUTY_M1__MASK                0x00f00000
#define NV_G80_CG_THROTTLE_DUTY_M1__SHIFT               20
#define NV_G80_CG_DELAY__MASK                           0x0f000000
#define NV_G80_CG_DELAY__SHIFT                          24
#define NV_G80_CG_CLOCK_THROTTLE_ENABLE                 0x10000000
#define NV_G80_CG_THROTTLE_MODE__MASK                   0x20000000
#define NV_G80_CG_THROTTLE_MODE__SHIFT                  29
#define NV_G80_CG_THROTTLE_MODE_AUTO                    0x00000000
#define NV_G80_CG_THROTTLE_MODE_MANUAL                  0x20000000
#define NV_G80_CG_INTERFACE_THROTTLE_ENABLE             0x40000000

/* enum G80_PGRAPH_DATA_ERROR (g80_defs.xml) */
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_OPERATION      0x00000003
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_VALUE          0x00000004
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_ENUM           0x00000005
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_OBJECT         0x00000008
#define NV_G80_PGRAPH_DATA_ERROR_READ_ONLY_OBJECT       0x00000009
#define NV_G80_PGRAPH_DATA_ERROR_SUPERVISOR_OBJECT      0x0000000a
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_ADDRESS_ALIGNMENT 0x0000000b
#define NV_G80_PGRAPH_DATA_ERROR_INVALID_BITFIELD       0x0000000c
#define NV_G80_PGRAPH_DATA_ERROR_BEGIN_END_ACTIVE       0x0000000d
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_COLOR_BACK_OVER_LIMIT 0x0000000e
#define NV_G80_PGRAPH_DATA_ERROR_VIEWPORT_ID_NEEDS_GP   0x0000000f
#define NV_G80_PGRAPH_DATA_ERROR_RT_DOUBLE_BIND         0x00000010
#define NV_G80_PGRAPH_DATA_ERROR_RT_TYPES_MISMATCH      0x00000011
#define NV_G80_PGRAPH_DATA_ERROR_RT_PITCH_WITH_ZETA     0x00000012
#define NV_G80_PGRAPH_DATA_ERROR_FP_TOO_FEW_REGS        0x00000015
#define NV_G80_PGRAPH_DATA_ERROR_ZETA_FORMAT_CSAA_MISMATCH 0x00000016
#define NV_G80_PGRAPH_DATA_ERROR_RT_PITCH_WITH_MSAA     0x00000017
#define NV_G80_PGRAPH_DATA_ERROR_FP_INTERPOLANT_START_OVER_LIMIT 0x00000018
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_LAYER_OVER_LIMIT 0x00000019
#define NV_G80_PGRAPH_DATA_ERROR_RT_INVALID_ALIGNMENT   0x0000001a
#define NV_G80_PGRAPH_DATA_ERROR_SAMPLER_OVER_LIMIT     0x0000001b
#define NV_G80_PGRAPH_DATA_ERROR_TEXTURE_OVER_LIMIT     0x0000001c
#define NV_G80_PGRAPH_DATA_ERROR_GP_TOO_MANY_OUTPUTS    0x0000001e
#define NV_G80_PGRAPH_DATA_ERROR_RT_BPP128_WITH_MS8     0x0000001f
#define NV_G80_PGRAPH_DATA_ERROR_Z_OUT_OF_BOUNDS        0x00000021
#define NV_G80_PGRAPH_DATA_ERROR_XY_OUT_OF_BOUNDS       0x00000023
#define NV_G80_PGRAPH_DATA_ERROR_VP_ZERO_INPUTS         0x00000024
#define NV_G80_PGRAPH_DATA_ERROR_CP_MORE_PARAMS_THAN_SHARED 0x00000027
#define NV_G80_PGRAPH_DATA_ERROR_CP_NO_REG_SPACE_STRIPED 0x00000028
#define NV_G80_PGRAPH_DATA_ERROR_CP_NO_REG_SPACE_PACKED 0x00000029
#define NV_G80_PGRAPH_DATA_ERROR_CP_NOT_ENOUGH_WARPS    0x0000002a
#define NV_G80_PGRAPH_DATA_ERROR_CP_BLOCK_SIZE_MISMATCH 0x0000002b
#define NV_G80_PGRAPH_DATA_ERROR_CP_NOT_ENOUGH_LOCAL_WARPS 0x0000002c
#define NV_G80_PGRAPH_DATA_ERROR_CP_NOT_ENOUGH_STACK_WARPS 0x0000002d
#define NV_G80_PGRAPH_DATA_ERROR_CP_NO_BLOCKDIM_LATCH   0x0000002e
#define NV_G80_PGRAPH_DATA_ERROR_ENG2D_FORMAT_MISMATCH  0x00000031
#define NV_G80_PGRAPH_DATA_ERROR_ENG2D_OPERATION_ILLEGAL_FOR_DST_FORMAT 0x00000033
#define NV_G80_PGRAPH_DATA_ERROR_ENG2D_FORMAT_MISMATCH_B 0x00000034
#define NV_G80_PGRAPH_DATA_ERROR_PRIMITIVE_ID_NEEDS_GP  0x0000003f
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_VIEWPORT_OVER_LIMIT 0x00000044
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_COLOR_FRONT_OVER_LIMIT 0x00000045
#define NV_G80_PGRAPH_DATA_ERROR_LAYER_ID_NEEDS_GP      0x00000046
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_CLIP_OVER_LIMIT 0x00000047
#define NV_G80_PGRAPH_DATA_ERROR_SEMANTIC_PTSZ_OVER_LIMIT 0x00000048
#define NV_G80_PGRAPH_DATA_ERROR_M2MF_LINE_LENGTH_EXCEEDS_PITCH_IN 0x00000051
#define NV_G80_PGRAPH_DATA_ERROR_M2MF_LINE_LENGTH_EXCEEDS_PITCH_OUT 0x00000053
#define NV_G80_PGRAPH_DATA_ERROR_RT_PITCH_WITH_ZETA_GF100 0x00000098
#define NV_G80_PGRAPH_DATA_ERROR_ENG2D_UNALIGNED_PITCH_GF100 0x000000a5

/* enum G80_SURFACE_FORMAT (g80_defs.xml) */
#define NV_G80_SURFACE_FORMAT_BITMAP                    0x0000001c
#define NV_G80_SURFACE_FORMAT_UNK1D                     0x0000001d
#define NV_G80_SURFACE_FORMAT_RGBA32_FLOAT              0x000000c0
#define NV_G80_SURFACE_FORMAT_RGBA32_SINT               0x000000c1
#define NV_G80_SURFACE_FORMAT_RGBA32_UINT               0x000000c2
#define NV_G80_SURFACE_FORMAT_RGBX32_FLOAT              0x000000c3
#define NV_G80_SURFACE_FORMAT_RGBX32_SINT               0x000000c4
#define NV_G80_SURFACE_FORMAT_RGBX32_UINT               0x000000c5
#define NV_G80_SURFACE_FORMAT_RGBA16_UNORM              0x000000c6
#define NV_G80_SURFACE_FORMAT_RGBA16_SNORM              0x000000c7
#define NV_G80_SURFACE_FORMAT_RGBA16_SINT               0x000000c8
#define NV_G80_SURFACE_FORMAT_RGBA16_UINT               0x000000c9
#define NV_G80_SURFACE_FORMAT_RGBA16_FLOAT              0x000000ca
#define NV_G80_SURFACE_FORMAT_RG32_FLOAT                0x000000cb
#define NV_G80_SURFACE_FORMAT_RG32_SINT                 0x000000cc
#define NV_G80_SURFACE_FORMAT_RG32_UINT                 0x000000cd
#define NV_G80_SURFACE_FORMAT_RGBX16_FLOAT              0x000000ce
#define NV_G80_SURFACE_FORMAT_BGRA8_UNORM               0x000000cf
#define NV_G80_SURFACE_FORMAT_BGRA8_SRGB                0x000000d0
#define NV_G80_SURFACE_FORMAT_RGB10_A2_UNORM            0x000000d1
#define NV_G80_SURFACE_FORMAT_RGB10_A2_UINT             0x000000d2
#define NV_G80_SURFACE_FORMAT_RGBA8_UNORM               0x000000d5
#define NV_G80_SURFACE_FORMAT_RGBA8_SRGB                0x000000d6
#define NV_G80_SURFACE_FORMAT_RGBA8_SNORM               0x000000d7
#define NV_G80_SURFACE_FORMAT_RGBA8_SINT                0x000000d8
#define NV_G80_SURFACE_FORMAT_RGBA8_UINT                0x000000d9
#define NV_G80_SURFACE_FORMAT_RG16_UNORM                0x000000da
#define NV_G80_SURFACE_FORMAT_RG16_SNORM                0x000000db
#define NV_G80_SURFACE_FORMAT_RG16_SINT                 0x000000dc
#define NV_G80_SURFACE_FORMAT_RG16_UINT                 0x000000dd
#define NV_G80_SURFACE_FORMAT_RG16_FLOAT                0x000000de
#define NV_G80_SURFACE_FORMAT_BGR10_A2_UNORM            0x000000df
#define NV_G80_SURFACE_FORMAT_R11G11B10_FLOAT           0x000000e0
#define NV_G80_SURFACE_FORMAT_R32_SINT                  0x000000e3
#define NV_G80_SURFACE_FORMAT_R32_UINT                  0x000000e4
#define NV_G80_SURFACE_FORMAT_R32_FLOAT                 0x000000e5
#define NV_G80_SURFACE_FORMAT_BGRX8_UNORM               0x000000e6
#define NV_G80_SURFACE_FORMAT_BGRX8_SRGB                0x000000e7
#define NV_G80_SURFACE_FORMAT_B5G6R5_UNORM              0x000000e8
#define NV_G80_SURFACE_FORMAT_BGR5_A1_UNORM             0x000000e9
#define NV_G80_SURFACE_FORMAT_RG8_UNORM                 0x000000ea
#define NV_G80_SURFACE_FORMAT_RG8_SNORM                 0x000000eb
#define NV_G80_SURFACE_FORMAT_RG8_SINT                  0x000000ec
#define NV_G80_SURFACE_FORMAT_RG8_UINT                  0x000000ed
#define NV_G80_SURFACE_FORMAT_R16_UNORM                 0x000000ee
#define NV_G80_SURFACE_FORMAT_R16_SNORM                 0x000000ef
#define NV_G80_SURFACE_FORMAT_R16_SINT                  0x000000f0
#define NV_G80_SURFACE_FORMAT_R16_UINT                  0x000000f1
#define NV_G80_SURFACE_FORMAT_R16_FLOAT                 0x000000f2
#define NV_G80_SURFACE_FORMAT_R8_UNORM                  0x000000f3
#define NV_G80_SURFACE_FORMAT_R8_SNORM                  0x000000f4
#define NV_G80_SURFACE_FORMAT_R8_SINT                   0x000000f5
#define NV_G80_SURFACE_FORMAT_R8_UINT                   0x000000f6
#define NV_G80_SURFACE_FORMAT_A8_UNORM                  0x000000f7
#define NV_G80_SURFACE_FORMAT_BGR5_X1_UNORM             0x000000f8
#define NV_G80_SURFACE_FORMAT_RGBX8_UNORM               0x000000f9
#define NV_G80_SURFACE_FORMAT_RGBX8_SRGB                0x000000fa
#define NV_G80_SURFACE_FORMAT_BGR5_X1_UNORM_UNKFB       0x000000fb
#define NV_G80_SURFACE_FORMAT_BGR5_X1_UNORM_UNKFC       0x000000fc
#define NV_G80_SURFACE_FORMAT_BGRX8_UNORM_UNKFD         0x000000fd
#define NV_G80_SURFACE_FORMAT_BGRX8_UNORM_UNKFE         0x000000fe
#define NV_G80_SURFACE_FORMAT_Y32_UINT_UNKFF            0x000000ff

/* enum G80_ZETA_FORMAT (g80_defs.xml) */
#define NV_G80_ZETA_FORMAT_Z32_FLOAT                    0x0000000a
#define NV_G80_ZETA_FORMAT_S8_Z24_UNORM                 0x00000014
#define NV_G80_ZETA_FORMAT_Z24_X8_UNORM                 0x00000015
#define NV_G80_ZETA_FORMAT_Z24_S8_UNORM                 0x00000016
#define NV_G80_ZETA_FORMAT_Z24_C8_UNORM                 0x00000018
#define NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT             0x00000019
#define NV_G80_ZETA_FORMAT_Z24_X8_S8_C8_X16_UNORM       0x0000001d
#define NV_G80_ZETA_FORMAT_Z32_X8_C8_X16_FLOAT          0x0000001e
#define NV_G80_ZETA_FORMAT_Z32_S8_C8_X16_FLOAT          0x0000001f

/* enum G80_BLEND_FACTOR (graph/nv_3ddefs.xml) */
#define NV_G80_BLEND_FACTOR_ZERO                        0x00004000
#define NV_G80_BLEND_FACTOR_ONE                         0x00004001
#define NV_G80_BLEND_FACTOR_SRC_COLOR                   0x00004300
#define NV_G80_BLEND_FACTOR_ONE_MINUS_SRC_COLOR         0x00004301
#define NV_G80_BLEND_FACTOR_SRC_ALPHA                   0x00004302
#define NV_G80_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA         0x00004303
#define NV_G80_BLEND_FACTOR_DST_ALPHA                   0x00004304
#define NV_G80_BLEND_FACTOR_ONE_MINUS_DST_ALPHA         0x00004305
#define NV_G80_BLEND_FACTOR_DST_COLOR                   0x00004306
#define NV_G80_BLEND_FACTOR_ONE_MINUS_DST_COLOR         0x00004307
#define NV_G80_BLEND_FACTOR_SRC_ALPHA_SATURATE          0x00004308
#define NV_G80_BLEND_FACTOR_CONSTANT_COLOR              0x0000c001
#define NV_G80_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR    0x0000c002
#define NV_G80_BLEND_FACTOR_CONSTANT_ALPHA              0x0000c003
#define NV_G80_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA    0x0000c004
#define NV_G80_BLEND_FACTOR_SRC1_COLOR                  0x0000c900
#define NV_G80_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR        0x0000c901
#define NV_G80_BLEND_FACTOR_SRC1_ALPHA                  0x0000c902
#define NV_G80_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA        0x0000c903

/* enum G80_TIC_SOURCE (g80_defs.xml) */
#define NV_G80_TIC_SOURCE_ZERO                          0x00000000
#define NV_G80_TIC_SOURCE_R                             0x00000002
#define NV_G80_TIC_SOURCE_G                             0x00000003
#define NV_G80_TIC_SOURCE_B                             0x00000004
#define NV_G80_TIC_SOURCE_A                             0x00000005
#define NV_G80_TIC_SOURCE_ONE_INT                       0x00000006
#define NV_G80_TIC_SOURCE_ONE_FLOAT                     0x00000007

/* enum G80_TIC_TYPE (g80_defs.xml) */
#define NV_G80_TIC_TYPE_SNORM                           0x00000001
#define NV_G80_TIC_TYPE_UNORM                           0x00000002
#define NV_G80_TIC_TYPE_SINT                            0x00000003
#define NV_G80_TIC_TYPE_UINT                            0x00000004
#define NV_G80_TIC_TYPE_SNORM_FORCE_FP16                0x00000005
#define NV_G80_TIC_TYPE_UNORM_FORCE_FP16                0x00000006
#define NV_G80_TIC_TYPE_FLOAT                           0x00000007

/* enum G80_TSC_WRAP (graph/g80_texture.xml) */
#define NV_G80_TSC_WRAP_WRAP                            0x00000000
#define NV_G80_TSC_WRAP_MIRROR                          0x00000001
#define NV_G80_TSC_WRAP_CLAMP_TO_EDGE                   0x00000002
#define NV_G80_TSC_WRAP_BORDER                          0x00000003
#define NV_G80_TSC_WRAP_CLAMP_OGL                       0x00000004
#define NV_G80_TSC_WRAP_MIRROR_ONCE_CLAMP_TO_EDGE       0x00000005
#define NV_G80_TSC_WRAP_MIRROR_ONCE_BORDER              0x00000006
#define NV_G80_TSC_WRAP_MIRROR_ONCE_CLAMP_OGL           0x00000007

#endif /* NV50_DEFS_H */
