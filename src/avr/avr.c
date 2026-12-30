/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/avr.h"

uint8_t avrOps[0x10000];

void avrMakeOps(void) {
	static const struct { uint16_t mask, value; } ops[AVR_OP_COUNT] = {
#define AVR_ROW(name, mask, value) [AVR_##name] = { mask, value },
		AVR_OPS(AVR_ROW)
#undef AVR_ROW
	};
	for (unsigned op = 0; op < 0x10000; op++) {
		avrOps[op] = AVR_RESERVED;
		for (unsigned i = 1; i < AVR_OP_COUNT; i++) {
			if ((op & ops[i].mask) == ops[i].value) {
				avrOps[op] = (uint8_t) i;
				break;
			}
		}
	}
}

// The cycles of one that doesn't
static unsigned avrTakes(enum AvrOp op) {
	switch (op) {
	case AVR_LPM: case AVR_LPMZ: case AVR_LPMZI: case AVR_ELPM: case AVR_ELPMZ: case AVR_ELPMZI:
		return 3;
	case AVR_ADIW: case AVR_SBIW: case AVR_MUL: case AVR_MULS: case AVR_MULSU: case AVR_FMUL: case AVR_FMULS: case AVR_FMULSU:
	case AVR_LDS: case AVR_LDX: case AVR_LDXI: case AVR_LDXD: case AVR_LDYI: case AVR_LDYD: case AVR_LDZI: case AVR_LDZD:
	case AVR_LDDY: case AVR_LDDZ: case AVR_STS: case AVR_STX: case AVR_STXI: case AVR_STXD: case AVR_STYI: case AVR_STYD:
	case AVR_STZI: case AVR_STZD: case AVR_STDY: case AVR_STDZ: case AVR_PUSH: case AVR_POP:
		return 2;
	default:
		return 1;
	}
}

// Finds the blocks, from the last word back, and which flags of each instruction are looked at. A block can be left
// after anything that may reach I/O, so there every flag has to be right.
static void avrBlocks(struct AvrCode* code, uint32_t words) {
	enum { FLAGS = AVR_C | AVR_Z | AVR_N | AVR_V | AVR_S | AVR_H };
	uint8_t needs[2] = { FLAGS, FLAGS };  // the flags that the next word, and the one after, look at or pass on
	uint16_t before[2] = { AVR_NO_BLOCK, AVR_NO_BLOCK };
	for (uint32_t at = words; at-- > 0;) {
		struct AvrCode* const c = &code[at];
		enum AvrOp const op = (enum AvrOp) c->op;
		bool const wide = op == AVR_LDS || op == AVR_STS;
		uint8_t need = needs[wide];
		unsigned sets = 0, quiet = 0;
		switch (op) {
#define AVR_FLAGS(name, flags) case AVR_##name: sets = flags; quiet = AVR_##name##_QUIET; break;
		AVR_FLAG_OPS(AVR_FLAGS)
#undef AVR_FLAGS
		case AVR_BCLR:
			need &= (uint8_t) ~c->a;
			break;
		case AVR_NOP: case AVR_BREAK: case AVR_RESERVED: case AVR_MOV: case AVR_MOVW: case AVR_LDI: case AVR_SWAP: case AVR_BST:
		case AVR_BLD: case AVR_LPM: case AVR_LPMZ: case AVR_LPMZI: case AVR_ELPM: case AVR_ELPMZ: case AVR_ELPMZI:
			break;
		case AVR_LDS: case AVR_STS:
			if (c->w < 0x100) {
				need = FLAGS;
			}
			break;
		default:
			need = FLAGS;
		}
		if (sets) {
			unsigned const seen = need & sets;
			if (!(seen & ~(unsigned) AVR_C)) {
				c->op = (uint8_t) (quiet + (seen != 0));
			}
			// Z after a subtraction with carry comes in part from Z before it
			bool const chained = op == AVR_SBC || op == AVR_SBCI || op == AVR_CPC;
			need = (uint8_t) ((need & ~sets) | (chained ? seen & AVR_Z : 0));
			if ((chained || op == AVR_ADC || op == AVR_ROR)) {
				need |= AVR_C;
			}
		}
		unsigned cycles = 0;
		if (!avrEnds(op)) {
			cycles = before[wide] + avrTakes(op);
			if (cycles > AVR_NO_BLOCK) {
				cycles = AVR_NO_BLOCK;
			}
		}
		c->before = (uint16_t) cycles;
		needs[1] = needs[0];
		needs[0] = need;
		before[1] = before[0];
		before[0] = c->before;
	}
}

void avrDecode(struct AvrCode* code, const uint8_t* flash, uint32_t mask) {
	for (uint32_t at = 0; at <= mask >> 1; at++) {
		uint32_t const i = at << 1 & mask, after = (i + 2) & mask;
		uint16_t const op = (uint16_t) (flash[i] | flash[i + 1] << 8), next = (uint16_t) (flash[after] | flash[after + 1] << 8);
		struct AvrCode* const c = &code[i >> 1];
		uint8_t const kind = avrOps[op], bit = (uint8_t) (1u << (op & 7));
		*c = (struct AvrCode) { .op = kind, .a = op >> 4 & 31, .b = (uint8_t) ((op & 15) | (op >> 5 & 16)) };
		switch ((enum AvrOp) kind) {
		case AVR_SUBI: case AVR_SBCI: case AVR_CPI: case AVR_ANDI: case AVR_ORI: case AVR_LDI:
			c->a = (op >> 4 & 15) | 16;
			c->b = (uint8_t) ((op & 15) | (op >> 4 & 0xF0));
			break;
		case AVR_ADIW: case AVR_SBIW:
			c->a = 24 + (op >> 3 & 6);
			c->b = (op & 15) | (op >> 2 & 0x30);
			break;
		case AVR_MOVW:
			c->a = op >> 3 & 30;
			c->b = (uint8_t) ((op & 15) << 1);
			break;
		case AVR_MULS:
			c->a = (op >> 4 & 15) | 16;
			c->b = (op & 15) | 16;
			break;
		case AVR_MULSU: case AVR_FMUL: case AVR_FMULS: case AVR_FMULSU:
			c->a = (op >> 4 & 7) | 16;
			c->b = (op & 7) | 16;
			break;
		case AVR_LDDY: case AVR_LDDZ: case AVR_STDY: case AVR_STDZ:
			c->b = (op & 7) | (op >> 7 & 0x18) | (op >> 8 & 0x20);
			break;
		case AVR_LDS: case AVR_STS: case AVR_JMP: case AVR_CALL:
			c->w = next;
			break;
		case AVR_IN: case AVR_OUT:
			c->b = 0x20 + ((op & 15) | (op >> 5 & 0x30));
			break;
		case AVR_SBI: case AVR_CBI: case AVR_SBIC: case AVR_SBIS:
			c->a = 0x20 + (op >> 3 & 31);
			c->b = bit;
			break;
		case AVR_BST: case AVR_BLD: case AVR_SBRC: case AVR_SBRS:
			c->b = bit;
			break;
		case AVR_BSET: case AVR_BCLR:
			c->a = (uint8_t) (1u << (op >> 4 & 7));
			break;
		case AVR_RJMP: case AVR_RCALL:
			c->w = (uint16_t) ((op & 0x7FF) - (op & 0x800));
			break;
		case AVR_BRBS: case AVR_BRBC:
			c->a = bit;
			c->w = (uint16_t) ((op >> 3 & 0x3F) - (op >> 3 & 0x40));
			break;
		default:
			break;
		}
		if (kind == AVR_CPSE || kind == AVR_SBRC || kind == AVR_SBRS || kind == AVR_SBIC || kind == AVR_SBIS) {
			c->skip = avrIsLong(next) ? 2 : 1;
		}
	}
	avrBlocks(code, (mask >> 1) + 1);
}
