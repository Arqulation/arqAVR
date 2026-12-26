/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The AVR's instructions, included once by each machine, which defines first:
//
//   AVR_NAME(x)            the name of this copy's function x
//   AVR_MACHINE            the machine's type, given to each function as m
//   AVR_CPU(m)             its struct Avr
//   AVR_DATA(m)            its data space as an array: registers, I/O (what of it is plain memory), RAM
//   AVR_DATA_END           the address after the RAM's last
//   AVR_FLASH(m)           its flash as bytes, low byte first
//   AVR_FLASH_MASK         the flash's size less one, in bytes
//   AVR_IO_READ(m, a)      I/O at data address a (0x20 to 0xFF), except SP and SREG, which are here
//   AVR_IO_WRITE(m, a, v)
//   AVR_IO_BIT(m, a, b, s) SBI and CBI: the bits b (one of them) of a set or cleared
//   AVR_TAKEN(m, vector)   an interrupt was taken: its flag is cleared if the hardware does that
//   AVR_SLEEP(m)           SLEEP: whether it sleeps (SMCR's SE)
//   AVR_WDR(m), AVR_SPM(m)
//
// Cycles are the manual's AVRe column for a 16-bit program counter. AVR_PC_EXTRA adds the cycle that a
// third byte of return address takes: the data sheets of the ATmega32U4 and ATmega644 count it, though
// neither chip has one (docs/ROADMAP.md, Timing questions).

#ifndef AVR_PC_EXTRA
#define AVR_PC_EXTRA 0
#endif

// The CPU's state is worked on in a copy local to Run, which the compiler keeps in the host's registers: in
// the machine, each byte stored to its data space could alias it. The copy goes back before anything of the
// machine's own is called, and is taken again after.
#ifndef AVR_INLINE
#define AVR_INLINE static inline __attribute__((always_inline))
#endif

AVR_INLINE uint16_t AVR_NAME(Fetch)(AVR_MACHINE* m, uint16_t pc) {
	const uint8_t* const p = AVR_FLASH(m) + (((uint32_t) pc << 1) & AVR_FLASH_MASK);
	return (uint16_t) (p[0] | p[1] << 8);
}

AVR_INLINE uint8_t AVR_NAME(Read)(AVR_MACHINE* m, struct Avr* c, uint16_t a) {
	if (a >= 0x100 || a < 0x20) {
		return a < AVR_DATA_END ? AVR_DATA(m)[a] : 0;
	}
	switch (a) {
	case 0x5D:
		return (uint8_t) c->sp;
	case 0x5E:
		return (uint8_t) (c->sp >> 8);
	case 0x5F:
		return c->sreg;
	default: {
		AVR_CPU(m) = *c;
		uint8_t const v = AVR_IO_READ(m, a);
		*c = AVR_CPU(m);
		return v;
	}
	}
}

AVR_INLINE void AVR_NAME(SetSreg)(struct Avr* c, uint8_t v) {
	c->hold |= (v & ~c->sreg & AVR_I) != 0;
	c->sreg = v;
}

AVR_INLINE void AVR_NAME(Write)(AVR_MACHINE* m, struct Avr* c, uint16_t a, uint8_t v) {
	if (a >= 0x100 || a < 0x20) {
		if (a < AVR_DATA_END) {
			AVR_DATA(m)[a] = v;
		}
		return;
	}
	switch (a) {
	case 0x5D:
		c->sp = (uint16_t) ((c->sp & 0xFF00) | v);
		break;
	case 0x5E:
		c->sp = (uint16_t) ((c->sp & 0xFF) | v << 8);
		break;
	case 0x5F:
		AVR_NAME(SetSreg)(c, v);
		break;
	default:
		AVR_CPU(m) = *c;
		AVR_IO_WRITE(m, a, v);
		*c = AVR_CPU(m);
	}
}

AVR_INLINE void AVR_NAME(PushPc)(AVR_MACHINE* m, struct Avr* c, uint16_t pc) {
	AVR_NAME(Write)(m, c, c->sp--, (uint8_t) pc);
	AVR_NAME(Write)(m, c, c->sp--, (uint8_t) (pc >> 8));
}

AVR_INLINE uint16_t AVR_NAME(PopPc)(AVR_MACHINE* m, struct Avr* c) {
	uint16_t const high = AVR_NAME(Read)(m, c, ++c->sp);
	return (uint16_t) (high << 8 | AVR_NAME(Read)(m, c, ++c->sp));
}

// N, Z and S of a result whose V is known (0 or 1)
AVR_INLINE uint8_t AVR_NAME(Nzs)(uint8_t r, unsigned v) {
	unsigned const n = r >> 7;
	return (uint8_t) (n << 2 | (r == 0) << 1 | v << 3 | (n ^ v) << 4);
}

AVR_INLINE uint8_t AVR_NAME(Add)(struct Avr* c, uint8_t d, uint8_t r, unsigned carry) {
	unsigned const sum = d + r + carry;
	uint8_t const out = (uint8_t) sum;
	unsigned const v = (unsigned) (~(d ^ r) & (d ^ out)) >> 7 & 1;
	c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T)) | AVR_NAME(Nzs)(out, v) | sum >> 8 | ((d ^ r ^ out) & 0x10) << 1);
	return out;
}

AVR_INLINE uint8_t AVR_NAME(Sub)(struct Avr* c, uint8_t d, uint8_t r, unsigned carry) {
	unsigned const difference = d - r - carry;
	uint8_t const out = (uint8_t) difference;
	unsigned const v = (unsigned) ((d ^ r) & (d ^ out)) >> 7 & 1;
	c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T)) | AVR_NAME(Nzs)(out, v) | (difference >> 8 & 1) | ((d ^ r ^ out) & 0x10) << 1);
	return out;
}

// With the carry, Z stays clear if it was: a long number is zero only when all its bytes are
AVR_INLINE uint8_t AVR_NAME(SubCarry)(struct Avr* c, uint8_t d, uint8_t r) {
	uint8_t const z = c->sreg | (uint8_t) ~AVR_Z;
	uint8_t const out = AVR_NAME(Sub)(c, d, r, c->sreg & AVR_C);
	c->sreg &= z;
	return out;
}

AVR_INLINE uint8_t AVR_NAME(Logic)(struct Avr* c, uint8_t out) {
	c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T | AVR_H | AVR_C)) | AVR_NAME(Nzs)(out, 0));
	return out;
}

AVR_INLINE uint8_t AVR_NAME(Shift)(struct Avr* c, uint8_t d, unsigned top) {
	uint8_t const out = (uint8_t) (d >> 1 | top);
	unsigned const carry = d & 1;
	c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T | AVR_H)) | AVR_NAME(Nzs)(out, out >> 7 ^ carry) | carry);
	return out;
}

AVR_INLINE void AVR_NAME(Product)(AVR_MACHINE* m, struct Avr* c, uint16_t product, unsigned shift) {
	uint16_t const out = (uint16_t) (product << shift);
	AVR_DATA(m)[0] = (uint8_t) out;
	AVR_DATA(m)[1] = (uint8_t) (out >> 8);
	c->sreg = (uint8_t) ((c->sreg & ~(AVR_C | AVR_Z)) | product >> 15 | (out == 0) << 1);
	c->cycles += 2;
}

AVR_INLINE uint16_t AVR_NAME(Pair)(AVR_MACHINE* m, unsigned d) {
	return (uint16_t) (AVR_DATA(m)[d] | AVR_DATA(m)[d + 1] << 8);
}

AVR_INLINE void AVR_NAME(SetPair)(AVR_MACHINE* m, unsigned d, uint16_t v) {
	AVR_DATA(m)[d] = (uint8_t) v;
	AVR_DATA(m)[d + 1] = (uint8_t) (v >> 8);
}

// The access is in the second of an instruction's two cycles
AVR_INLINE uint8_t AVR_NAME(Load)(AVR_MACHINE* m, struct Avr* c, uint16_t a) {
	c->cycles++;
	uint8_t const v = AVR_NAME(Read)(m, c, a);
	c->cycles++;
	return v;
}

AVR_INLINE void AVR_NAME(Store)(AVR_MACHINE* m, struct Avr* c, uint16_t a, uint8_t v) {
	c->cycles++;
	AVR_NAME(Write)(m, c, a, v);
	c->cycles++;
}

AVR_INLINE uint8_t AVR_NAME(LoadFlash)(AVR_MACHINE* m, struct Avr* c, uint16_t z) {
	c->cycles += 3;
	return AVR_FLASH(m)[z & AVR_FLASH_MASK];
}

// CPSE, SBRC, SBRS, SBIC and SBIS: a cycle, and one for each word skipped
AVR_INLINE void AVR_NAME(Skip)(AVR_MACHINE* m, struct Avr* c, bool skip) {
	unsigned const words = !skip ? 0 : avrIsLong(AVR_NAME(Fetch)(m, c->pc)) ? 2 : 1;
	c->pc = (uint16_t) (c->pc + words);
	c->cycles += 1 + words;
}

AVR_INLINE void AVR_NAME(Step)(AVR_MACHINE* m, struct Avr* c) {
	uint8_t* const r = AVR_DATA(m);
	uint16_t const op = AVR_NAME(Fetch)(m, c->pc++);
	unsigned const d = op >> 4 & 31, s = (op & 15) | (op >> 5 & 16);     // Rd and Rr
	unsigned const dh = (op >> 4 & 15) | 16;                             // Rd of r16 to r31
	uint8_t const k = (uint8_t) ((op & 15) | (op >> 4 & 0xF0));          // K of 8 bits
	unsigned const q = (op & 7) | (op >> 7 & 0x18) | (op >> 8 & 0x20);   // a displacement
	unsigned const bit = 1u << (op & 7);
	enum { X = 26, Y = 28, Z = 30 };
	switch ((enum AvrOp) avrOps[op]) {
	case AVR_ADD: r[d] = AVR_NAME(Add)(c, r[d], r[s], 0); c->cycles++; break;
	case AVR_ADC: r[d] = AVR_NAME(Add)(c, r[d], r[s], c->sreg & AVR_C); c->cycles++; break;
	case AVR_SUB: r[d] = AVR_NAME(Sub)(c, r[d], r[s], 0); c->cycles++; break;
	case AVR_SUBI: r[dh] = AVR_NAME(Sub)(c, r[dh], k, 0); c->cycles++; break;
	case AVR_SBC: r[d] = AVR_NAME(SubCarry)(c, r[d], r[s]); c->cycles++; break;
	case AVR_SBCI: r[dh] = AVR_NAME(SubCarry)(c, r[dh], k); c->cycles++; break;
	case AVR_CP: AVR_NAME(Sub)(c, r[d], r[s], 0); c->cycles++; break;
	case AVR_CPI: AVR_NAME(Sub)(c, r[dh], k, 0); c->cycles++; break;
	case AVR_CPC: AVR_NAME(SubCarry)(c, r[d], r[s]); c->cycles++; break;
	case AVR_AND: r[d] = AVR_NAME(Logic)(c, r[d] & r[s]); c->cycles++; break;
	case AVR_ANDI: r[dh] = AVR_NAME(Logic)(c, r[dh] & k); c->cycles++; break;
	case AVR_OR: r[d] = AVR_NAME(Logic)(c, r[d] | r[s]); c->cycles++; break;
	case AVR_ORI: r[dh] = AVR_NAME(Logic)(c, r[dh] | k); c->cycles++; break;
	case AVR_EOR: r[d] = AVR_NAME(Logic)(c, r[d] ^ r[s]); c->cycles++; break;
	case AVR_COM: r[d] = AVR_NAME(Logic)(c, (uint8_t) ~r[d]); c->sreg |= AVR_C; c->cycles++; break;
	case AVR_NEG: r[d] = AVR_NAME(Sub)(c, 0, r[d], 0); c->cycles++; break;
	case AVR_INC:
	case AVR_DEC: {
		bool const up = avrOps[op] == AVR_INC;
		r[d] = (uint8_t) (up ? r[d] + 1 : r[d] - 1);
		c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T | AVR_H | AVR_C)) | AVR_NAME(Nzs)(r[d], r[d] == (up ? 0x80 : 0x7F)));
		c->cycles++;
		break;
	}
	case AVR_LSR: r[d] = AVR_NAME(Shift)(c, r[d], 0); c->cycles++; break;
	case AVR_ROR: r[d] = AVR_NAME(Shift)(c, r[d], (c->sreg & AVR_C) << 7); c->cycles++; break;
	case AVR_ASR: r[d] = AVR_NAME(Shift)(c, r[d], r[d] & 0x80); c->cycles++; break;
	case AVR_SWAP: r[d] = (uint8_t) (r[d] << 4 | r[d] >> 4); c->cycles++; break;
	case AVR_ADIW:
	case AVR_SBIW: {
		bool const up = avrOps[op] == AVR_ADIW;
		unsigned const pair = 24 + (op >> 3 & 6), by = (op & 15) | (op >> 2 & 0x30);
		uint16_t const was = AVR_NAME(Pair)(m, pair), out = (uint16_t) (up ? was + by : was - by);
		// The top bit rose or fell: V for the way it can't, C for the way it carries
		unsigned const rose = (unsigned) (~was & out) >> 15 & 1, fell = (unsigned) (was & ~out) >> 15 & 1;
		unsigned const v = up ? rose : fell, n = out >> 15;
		c->sreg = (uint8_t) ((c->sreg & (AVR_I | AVR_T | AVR_H)) | (up ? fell : rose) | (out == 0) << 1 | n << 2 | v << 3 | (n ^ v) << 4);
		AVR_NAME(SetPair)(m, pair, out);
		c->cycles += 2;
		break;
	}
	case AVR_MUL: AVR_NAME(Product)(m, c, (uint16_t) (r[d] * r[s]), 0); break;
	case AVR_MULS: AVR_NAME(Product)(m, c, (uint16_t) ((int8_t) r[dh] * (int8_t) r[16 | (op & 15)]), 0); break;
	case AVR_MULSU: AVR_NAME(Product)(m, c, (uint16_t) ((int8_t) r[16 | (d & 7)] * r[16 | (op & 7)]), 0); break;
	case AVR_FMUL: AVR_NAME(Product)(m, c, (uint16_t) (r[16 | (d & 7)] * r[16 | (op & 7)]), 1); break;
	case AVR_FMULS: AVR_NAME(Product)(m, c, (uint16_t) ((int8_t) r[16 | (d & 7)] * (int8_t) r[16 | (op & 7)]), 1); break;
	case AVR_FMULSU: AVR_NAME(Product)(m, c, (uint16_t) ((int8_t) r[16 | (d & 7)] * r[16 | (op & 7)]), 1); break;

	case AVR_MOV: r[d] = r[s]; c->cycles++; break;
	case AVR_MOVW: AVR_NAME(SetPair)(m, op >> 3 & 30, AVR_NAME(Pair)(m, (op & 15) << 1)); c->cycles++; break;
	case AVR_LDI: r[dh] = k; c->cycles++; break;
	case AVR_LDS: r[d] = AVR_NAME(Load)(m, c, AVR_NAME(Fetch)(m, c->pc++)); break;
	case AVR_STS: AVR_NAME(Store)(m, c, AVR_NAME(Fetch)(m, c->pc++), r[d]); break;
#define AVR_POINTER(name, pair) \
	case AVR_LD##name##I: { uint16_t const a = AVR_NAME(Pair)(m, pair); AVR_NAME(SetPair)(m, pair, (uint16_t) (a + 1)); r[d] = AVR_NAME(Load)(m, c, a); break; } \
	case AVR_LD##name##D: { uint16_t const a = (uint16_t) (AVR_NAME(Pair)(m, pair) - 1); AVR_NAME(SetPair)(m, pair, a); r[d] = AVR_NAME(Load)(m, c, a); break; } \
	case AVR_ST##name##I: { uint16_t const a = AVR_NAME(Pair)(m, pair); uint8_t const v = r[d]; AVR_NAME(SetPair)(m, pair, (uint16_t) (a + 1)); AVR_NAME(Store)(m, c, a, v); break; } \
	case AVR_ST##name##D: { uint16_t const a = (uint16_t) (AVR_NAME(Pair)(m, pair) - 1); uint8_t const v = r[d]; AVR_NAME(SetPair)(m, pair, a); AVR_NAME(Store)(m, c, a, v); break; }
	AVR_POINTER(X, X)
	AVR_POINTER(Y, Y)
	AVR_POINTER(Z, Z)
#undef AVR_POINTER
	case AVR_LDX: r[d] = AVR_NAME(Load)(m, c, AVR_NAME(Pair)(m, X)); break;
	case AVR_STX: AVR_NAME(Store)(m, c, AVR_NAME(Pair)(m, X), r[d]); break;
	case AVR_LDDY: r[d] = AVR_NAME(Load)(m, c, (uint16_t) (AVR_NAME(Pair)(m, Y) + q)); break;
	case AVR_LDDZ: r[d] = AVR_NAME(Load)(m, c, (uint16_t) (AVR_NAME(Pair)(m, Z) + q)); break;
	case AVR_STDY: AVR_NAME(Store)(m, c, (uint16_t) (AVR_NAME(Pair)(m, Y) + q), r[d]); break;
	case AVR_STDZ: AVR_NAME(Store)(m, c, (uint16_t) (AVR_NAME(Pair)(m, Z) + q), r[d]); break;
	case AVR_PUSH: AVR_NAME(Store)(m, c, c->sp--, r[d]); break;
	case AVR_POP: r[d] = AVR_NAME(Load)(m, c, ++c->sp); break;
	// The chips have no flash past 64K, so ELPM is LPM
	case AVR_LPM:
	case AVR_ELPM: r[0] = AVR_NAME(LoadFlash)(m, c, AVR_NAME(Pair)(m, Z)); break;
	case AVR_LPMZ:
	case AVR_ELPMZ: r[d] = AVR_NAME(LoadFlash)(m, c, AVR_NAME(Pair)(m, Z)); break;
	case AVR_LPMZI:
	case AVR_ELPMZI: {
		uint16_t const a = AVR_NAME(Pair)(m, Z);
		AVR_NAME(SetPair)(m, Z, (uint16_t) (a + 1));
		r[d] = AVR_NAME(LoadFlash)(m, c, a);
		break;
	}
	case AVR_IN: r[d] = AVR_NAME(Read)(m, c, (uint16_t) (0x20 + ((op & 15) | (op >> 5 & 0x30)))); c->cycles++; break;
	case AVR_OUT: AVR_NAME(Write)(m, c, (uint16_t) (0x20 + ((op & 15) | (op >> 5 & 0x30))), r[d]); c->cycles++; break;
	case AVR_SBI: c->cycles++; AVR_CPU(m) = *c; AVR_IO_BIT(m, (uint16_t) (0x20 + (op >> 3 & 31)), bit, true); *c = AVR_CPU(m); c->cycles++; break;
	case AVR_CBI: c->cycles++; AVR_CPU(m) = *c; AVR_IO_BIT(m, (uint16_t) (0x20 + (op >> 3 & 31)), bit, false); *c = AVR_CPU(m); c->cycles++; break;
	case AVR_BST: c->sreg = (uint8_t) ((c->sreg & ~AVR_T) | (r[d] & bit ? AVR_T : 0)); c->cycles++; break;
	case AVR_BLD: r[d] = (uint8_t) ((r[d] & ~bit) | (c->sreg & AVR_T ? bit : 0)); c->cycles++; break;
	case AVR_BSET: AVR_NAME(SetSreg)(c, (uint8_t) (c->sreg | 1 << (d & 7))); c->cycles++; break;
	case AVR_BCLR: c->sreg &= (uint8_t) ~(1 << (d & 7)); c->cycles++; break;

	case AVR_RJMP: c->pc = (uint16_t) (c->pc + ((op & 0x7FF) - (op & 0x800))); c->cycles += 2; break;
	case AVR_JMP: c->pc = AVR_NAME(Fetch)(m, c->pc); c->cycles += 3; break;
	case AVR_EIJMP:
	case AVR_IJMP: c->pc = AVR_NAME(Pair)(m, Z); c->cycles += 2; break;
	case AVR_RCALL: AVR_NAME(PushPc)(m, c, c->pc); c->pc = (uint16_t) (c->pc + ((op & 0x7FF) - (op & 0x800))); c->cycles += 3 + AVR_PC_EXTRA; break;
	case AVR_CALL: AVR_NAME(PushPc)(m, c, (uint16_t) (c->pc + 1)); c->pc = AVR_NAME(Fetch)(m, c->pc); c->cycles += 4 + AVR_PC_EXTRA; break;
	case AVR_EICALL:
	case AVR_ICALL: AVR_NAME(PushPc)(m, c, c->pc); c->pc = AVR_NAME(Pair)(m, Z); c->cycles += 3 + AVR_PC_EXTRA; break;
	case AVR_RET: c->pc = AVR_NAME(PopPc)(m, c); c->cycles += 4 + AVR_PC_EXTRA; break;
	case AVR_RETI: c->pc = AVR_NAME(PopPc)(m, c); c->sreg |= AVR_I; c->hold = true; c->cycles += 4 + AVR_PC_EXTRA; break;
	case AVR_BRBS:
	case AVR_BRBC:
		c->cycles++;
		if (((c->sreg & bit) != 0) == (avrOps[op] == AVR_BRBS)) {
			c->pc = (uint16_t) (c->pc + ((op >> 3 & 0x3F) - (op >> 3 & 0x40)));
			c->cycles++;
		}
		break;
	case AVR_CPSE: AVR_NAME(Skip)(m, c, r[d] == r[s]); break;
	case AVR_SBRC: AVR_NAME(Skip)(m, c, !(r[d] & bit)); break;
	case AVR_SBRS: AVR_NAME(Skip)(m, c, r[d] & bit); break;
	case AVR_SBIC: AVR_NAME(Skip)(m, c, !(AVR_NAME(Read)(m, c, (uint16_t) (0x20 + (op >> 3 & 31))) & bit)); break;
	case AVR_SBIS: AVR_NAME(Skip)(m, c, AVR_NAME(Read)(m, c, (uint16_t) (0x20 + (op >> 3 & 31))) & bit); break;

	case AVR_SLEEP: c->asleep = AVR_SLEEP(m); c->cycles++; break;
	case AVR_WDR: AVR_CPU(m) = *c; AVR_WDR(m); *c = AVR_CPU(m); c->cycles++; break;
	case AVR_SPM: AVR_CPU(m) = *c; AVR_SPM(m); *c = AVR_CPU(m); c->cycles++; break;
	case AVR_NOP:
	case AVR_BREAK:
	case AVR_RESERVED:
	case AVR_OP_COUNT:
		c->cycles++;
		break;
	}
}

// Runs until an instruction would start at or after until.
static void AVR_NAME(Run)(AVR_MACHINE* m) {
	struct Avr local = AVR_CPU(m);
	struct Avr* const c = &local;
	while (c->cycles < c->until) {
		if (c->irq && !c->hold && (c->sreg & AVR_I)) {
			unsigned const vector = (unsigned) __builtin_ctzll(c->irq);
			c->cycles += (c->asleep ? 4 : 0) + 4 + AVR_PC_EXTRA;
			c->asleep = false;
			AVR_NAME(PushPc)(m, c, c->pc);
			c->sreg &= (uint8_t) ~AVR_I;
			c->pc = (uint16_t) (vector * 2);
			AVR_CPU(m) = *c;
			AVR_TAKEN(m, vector);
			*c = AVR_CPU(m);
			// An instruction runs before another interrupt can be taken; I is clear, so that holds
			continue;
		}
		if (c->asleep) {
			// Nothing happens before the machine's next event
			c->hold = false;
			c->cycles = c->until;
			break;
		}
		c->hold = false;
		AVR_NAME(Step)(m, c);
	}
	AVR_CPU(m) = local;
}
