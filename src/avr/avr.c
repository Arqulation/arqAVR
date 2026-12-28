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

void avrDecode(struct AvrCode* code, const uint8_t* flash, uint32_t mask, uint32_t first, uint32_t count) {
	for (uint32_t at = first; at < first + count; at++) {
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
}
