/*
 * fifo.c - PFIFO and channels in IB mode.
 *
 * Phase 1. Ports of nvkm/engine/fifo/nv50.c, g84.c and chan/nv50.c, g84.c:
 *   - nv50_fifo_init: PMC_ENABLE PFIFO off/on, 0x2100/0x2140 intr, 0x3250
 *     pull enable, playlist buffer (two of them, 128 entries) in instmem
 *   - channel: RAMFC (0x100 bytes on g84) in the channel's instance block,
 *     RAMHT (4 KB) for object handles, DMA objects for the engine classes,
 *     IB base/size in RAMFC (0x50/0x54 … see g84_fifo_chan RAMFC layout),
 *     entry in the channel table 0x2600+chid*4, playlist update
 *   - submit (debug path): validate the IB entries point into the client's
 *     pushbuffer, then write IB_PUT in the user area
 */
#include "nv50core/core.h"

int nv50_fifo_init(struct nv50_core *c) { (void)c; return NV50_ERR_UNSUPP; }

int nv50_chan_create(struct nv50_core *c, const struct nv50_chan_create_in *in, u32 owner, struct nv50_chan_create_out *out)
{ (void)c; (void)in; (void)owner; (void)out; return NV50_ERR_UNSUPP; }

int nv50_chan_destroy(struct nv50_core *c, u32 chan) { (void)c; (void)chan; return NV50_ERR_UNSUPP; }

int nv50_chan_submit(struct nv50_core *c, u32 chan, u32 ib_first, u32 ib_count, u32 *fence_seq)
{ (void)c; (void)chan; (void)ib_first; (void)ib_count; (void)fence_seq; return NV50_ERR_UNSUPP; }
