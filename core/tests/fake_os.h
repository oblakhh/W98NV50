/* SPDX-License-Identifier: MIT */
/*
 * fake_os.h - os.h for unit tests and trace recording: an array-backed
 * BAR0 with just enough register behaviour for the core's polls to finish,
 * host-memory BAR1 and BAR3 (plain buffers, no VM translation), virtual time.
 *
 * This is deliberately NOT a device model (that is tools/simgpu, written
 * independently): no page-table walks, no PFIFO, no PGRAPH. Registers are
 * plain storage except:
 *   0x000000 PMC_ID       cfg.boot0
 *   0x001540 HWUNITS_0    cfg.units
 *   0x10020c MEM_AMOUNT   cfg.vram_mb, nouveau's encoding
 *   0x070000 FLUSH_CTRL   reads back with TRIGGER and BUSY clear
 *   0x100c80 TLB_FLUSH    reads back with TRIGGER clear
 *   0x0032ec PLAYLIST_LEN reads back with bit 8 (nouveau's "pending") clear
 *   0x610020/24 PDISPLAY INTR_0/1  write-one-to-clear (the acks)
 *   0x610030 SUPERVISOR   a write with bit 31 (the ack) clears the register
 *   0x610200 core channel a write with bits 1:0 clear also clears bit 31 (busy)
 *   0x61a004/0x61c004/0x61e004 (+ 0x800 per OR) the IOR power words: the
 *                         pending bit 31 clears on the write (the change is
 *                         done at once)
 *   0x700000+ PMEM        the fake VRAM at (0x1700 << 16) + offset
 * Built with NV50_OS_MMIO_FUNCS like the core objects it links with.
 */
#ifndef NV50_FAKE_OS_H
#define NV50_FAKE_OS_H

#include "nv50core/types.h"
#include <stdio.h>

struct fake_cfg {
    u32 boot0;      /* default 0x092a00a2: chipset 0x92 (test value, not from a card) */
    u32 units;      /* default 0x030f00ff, the ctxprog's expected mask */
    u32 vram_mb;    /* default 64 */
    u32 bar1_mb;    /* default 256 */
    u32 bar3_mb;    /* default 32 */
    int irq;        /* os_irq_hook succeeds (stores the handler) */
};

void fake_configure(const struct fake_cfg *cfg);   /* NULL = defaults; before nv50_core_open */
/* A configuration-space dword os_pci_read32 gives (the PCI IDs at 0 and
 * 0x2c); every dword reads 0 until set, fake_configure clears them */
void fake_set_pci(u32 offset, u32 v);
void fake_preset(u32 off, u32 v);             /* after fake_configure: register off reads v when the device opens (up to 8) */
u8  *fake_vram(u64 *size);
u8  *fake_bar1(u64 *size);
u8  *fake_bar3(u64 *size);
/* BAR3 accesses go to fake VRAM at vram_addr + offset from now on (the test
 * tells the fake where the core put instance memory; nothing is decoded). */
void fake_bar3_alias(u64 vram_addr);
/* The end of the highest BAR3 word os_rd32/os_wr32 touched since the device
 * opened: what the core needs of BAR3's CPU view. */
u64  fake_bar3_high(void);
u32  fake_reg(u32 off);                       /* raw register storage */
void fake_set_reg(u32 off, u32 v);
u32  fake_reg_writes(u32 off);                /* how many times the core wrote off */
u32  fake_reg_write_seq(u32 off);             /* global sequence number of the last write to off (order checks) */
u32  fake_reg_write_lock_depth(u32 off);      /* os_lock depth at the last write to off; ~0 if never written */
void fake_trace_open(FILE *f);                /* record every access from now on */
void fake_trace_close(void);
void fake_trace_note(const char *what);       /* "# what" line */
void fake_log_quiet(int quiet);              /* NV50_TEST_LOG=1 in the environment overrides it (every line up to INFO) */
u32  fake_lock_depth(void);                    /* os_lock nesting now */
u32  fake_lock_count(void);                    /* os_lock calls so far */
u64  fake_lock_hold_take(void);                /* the longest outermost hold since the last call (the fake's microseconds) */
/* Bits of a register that writes do not clear (a register that never
 * answers): set bits in `mask` stay set whatever the core writes (the
 * write-one-to-clear acks and the fake's own rules above included). Mask 0
 * removes the entry; os_device_open removes them all. */
void fake_reg_sticky(u32 off, u32 mask);
/* Every line os_log is given (any level but DBG, quiet or not) is kept
 * from os_device_open or fake_log_clear on: how many contain `substr`. */
u32  fake_log_count(const char *substr);
void fake_log_clear(void);
/* PMC_INTR_HOST's PDISPLAY bit (0x04000000) follows the engine: set while
 * INTR_0 & INTR_EN_0 or INTR_1 & INTR_EN_1 (0x610020/28, 0x610024/2c) has
 * a bit, as the card's line does; the stored value is ORed in. Off by
 * default (0x100 is plain storage). */
void fake_pmc_disp_follow(int on);
/* The supervisor ack (a write of bit 31 to 0x610030) also ends the core
 * channel's busy state (0x610200 bit 31), as an engine that moves on after
 * a lost request's ack would. Off by default. */
void fake_disp_ack_idles(int on);
/* A write to PTHERM_INPUT (0xe1f4) sets FSRM_STATUS (0x20048) as the
 * GeForce 8800 GT's divider: 00011800 while 0x20004 enables input 1 and
 * STATE_1 (bit 5) differs from NEG_1 (bit 4), 000000ff otherwise. A test
 * sets the line's level in STATE_1. Off by default. */
void fake_ptherm_follow(int on);

#endif
