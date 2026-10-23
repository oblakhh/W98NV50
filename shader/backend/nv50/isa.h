/*
 * isa.h - NV50 (Tesla) instruction encoding.
 *
 * Phase 4. Sources, in order of authority:
 *   envytools docs: docs/hw/graph/tesla/cuda/isa.rst (long/short forms, opcodes)
 *   Mesa: src/gallium/drivers/nouveau/codegen/nv50_ir_emit_nv50.cpp (a working emitter)
 *   envydis -m nv50 for disassembly of every test program (CLAUDE.md direction 16)
 * Long form: 64 bits, opcode in bits 28..31 of the first word and 29..31 (etc.)
 * of the second; short form 32 bits. Emit long form only at first.
 */
#ifndef NV50_ISA_H
#define NV50_ISA_H
#include "nv50core/types.h"
#endif
