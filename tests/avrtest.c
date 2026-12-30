/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/avr.h"

#include <stdio.h>
#include <string.h>

// avrtest: every instruction's result, flags and cycles against the AVR Instruction Set Manual
// (DS40002198), on a bare CPU. The flags are worked out here as the manual writes them, bit by bit; the
// core works them out another way.
// avrtest ops: a line for each opcode with its instruction, for tests/decode.sh to compare with
// binutils' disassembler.

struct Bare {
	struct Avr cpu;
	uint8_t data[0x500];
	uint8_t flash[0x10000];
	struct AvrCode code[0x8000];
	uint64_t readAt, writeAt;
	unsigned writes;
	bool tricky;
};

static uint8_t ioRead(struct Bare* m, uint16_t a) {
	m->readAt = m->cpu.cycles;
	return m->data[a];
}

static void ioWrite(struct Bare* m, uint16_t a, uint8_t v) {
	m->writeAt = m->cpu.cycles;
	m->writes++;
	m->data[a] = v;
	if (m->tricky && !(a & 7)) {
		m->cpu.irq |= 1ull << (1 + (v & 15));
	} else if (m->tricky && !(a & 3) && m->cpu.until > m->cpu.cycles + 5) {
		m->cpu.until = m->cpu.cycles + 5;
	}
}

#define AVR_NAME(x) bare##x
#define AVR_MACHINE struct Bare
#define AVR_CPU(m) ((m)->cpu)
#define AVR_DATA(m) ((m)->data)
#define AVR_DATA_END 0x500
#define AVR_FLASH(m) ((m)->flash)
#define AVR_CODE(m) ((m)->code)
#define AVR_FLASH_MASK 0xFFFF
#define AVR_IO_READ(m, a) ioRead(m, a)
#define AVR_IO_WRITE(m, a, v) ioWrite(m, a, v)
#define AVR_IO_BIT(m, a, b, s) ioWrite(m, a, (uint8_t) ((s) ? (m)->data[a] | (b) : (m)->data[a] & ~(b)))
#define AVR_TAKEN(m, vector) ((m)->cpu.irq &= ~(1ull << (vector)))
#define AVR_SLEEP(m) true
#define AVR_WDR(m) ((void) 0)
#define AVR_SPM(m) ((void) 0)
#include "avr/avr.inc"

static struct Bare b;
static unsigned failed, checks;
static uint32_t seed = 1;

static uint32_t rnd(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}

static void check(bool ok, const char* what, unsigned x, unsigned y) {
	checks++;
	if (!ok && failed++ < 40) {
		printf("FAIL %s (%02X, %02X)\n", what, x, y);
	}
}

static void put(unsigned word, unsigned op) {
	b.flash[word * 2] = (uint8_t) op;
	b.flash[word * 2 + 1] = (uint8_t) (op >> 8);
	// Of the flash, the eight words around it: the rest is as it was
	avrDecode(b.code + (word & ~7u), b.flash + (word & ~7u) * 2, 15);
}

// Runs one instruction at word 0x100, and gives its cycles
static unsigned run(unsigned op) {
	put(0x100, op);
	b.cpu.pc = 0x100;
	b.cpu.cycles = 1000;
	struct bareLocal local = { .cpu = b.cpu };
	bareStep(&b, &local.cpu);
	b.cpu = local.cpu;
	return (unsigned) (b.cpu.cycles - 1000);
}

// The encodings, from the manual's 16-bit opcodes
static unsigned two(unsigned base, unsigned d, unsigned r) {
	return base | d << 4 | (r & 15) | (r & 16) << 5;
}

static unsigned imm(unsigned base, unsigned d, unsigned k) {
	return base | (d - 16) << 4 | (k & 15) | (k & 0xF0) << 4;
}

#define BIT(v, n) ((v) >> (n) & 1)
#define NOT(v, n) (~(v) >> (n) & 1)

static uint8_t flags(unsigned c, unsigned z, unsigned n, unsigned v, unsigned h, uint8_t rest) {
	return (uint8_t) (c | z << 1 | n << 2 | v << 3 | (n ^ v) << 4 | h << 5 | (rest & 0xC0));
}

// ADD, ADC, SUB, SBC, CP, CPC and their immediates: all operands, carry and Z
static void arithmetic(void) {
	static const struct { const char* name; unsigned op; bool sub, carry, store, imm; } ops[] = {
		{ "ADD", 0x0C00, 0, 0, 1, 0 }, { "ADC", 0x1C00, 0, 1, 1, 0 }, { "SUB", 0x1800, 1, 0, 1, 0 }, { "SBC", 0x0800, 1, 1, 1, 0 },
		{ "CP", 0x1400, 1, 0, 0, 0 }, { "CPC", 0x0400, 1, 1, 0, 0 }, { "CPI", 0x3000, 1, 0, 0, 1 }, { "SUBI", 0x5000, 1, 0, 1, 1 },
		{ "SBCI", 0x4000, 1, 1, 1, 1 },
	};
	for (unsigned i = 0; i < sizeof(ops) / sizeof(*ops); i++) {
		for (unsigned x = 0; x < 0x40000; x++) {
			unsigned const d = x & 255, r = x >> 8 & 255, c = x >> 16 & 1, z = x >> 17;
			unsigned const rd = 16 + rnd() % 16, rr = (rd + 1 + rnd() % 31) % 32;
			uint8_t const before = (uint8_t) (c | z << 1 | (rnd() & 0xFC));
			b.cpu.sreg = before;
			b.data[rr] = (uint8_t) r;
			b.data[rd] = (uint8_t) d;
			unsigned const cycles = run(ops[i].imm ? imm(ops[i].op, rd, r) : two(ops[i].op, rd, rr));
			unsigned const cin = ops[i].carry ? c : 0, R = (ops[i].sub ? d - r - cin : d + r + cin) & 255;
			unsigned h, v, cout;
			if (ops[i].sub) {
				h = (NOT(d, 3) & BIT(r, 3)) | (BIT(r, 3) & BIT(R, 3)) | (BIT(R, 3) & NOT(d, 3));
				v = (BIT(d, 7) & NOT(r, 7) & NOT(R, 7)) | (NOT(d, 7) & BIT(r, 7) & BIT(R, 7));
				cout = (NOT(d, 7) & BIT(r, 7)) | (BIT(r, 7) & BIT(R, 7)) | (BIT(R, 7) & NOT(d, 7));
			} else {
				h = (BIT(d, 3) & BIT(r, 3)) | (BIT(r, 3) & NOT(R, 3)) | (NOT(R, 3) & BIT(d, 3));
				v = (BIT(d, 7) & BIT(r, 7) & NOT(R, 7)) | (NOT(d, 7) & NOT(r, 7) & BIT(R, 7));
				cout = (BIT(d, 7) & BIT(r, 7)) | (BIT(r, 7) & NOT(R, 7)) | (NOT(R, 7) & BIT(d, 7));
			}
			unsigned const zout = !R && (!(ops[i].sub && ops[i].carry) || z);
			check(b.data[rd] == (ops[i].store ? R : d) && b.cpu.sreg == flags(cout, zout, BIT(R, 7), v, h, before) && cycles == 1,
				ops[i].name, d, r);
		}
	}
}

static void logic(void) {
	static const struct { const char* name; unsigned op; int how; bool imm; } ops[] = {
		{ "AND", 0x2000, 0, 0 }, { "OR", 0x2800, 1, 0 }, { "EOR", 0x2400, 2, 0 }, { "ANDI", 0x7000, 0, 1 }, { "ORI", 0x6000, 1, 1 },
	};
	for (unsigned i = 0; i < sizeof(ops) / sizeof(*ops); i++) {
		for (unsigned x = 0; x < 0x10000; x++) {
			unsigned const d = x & 255, r = x >> 8, rd = 16 + rnd() % 16, rr = (rd + 1 + rnd() % 31) % 32;
			uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
			b.data[rr] = (uint8_t) r;
			b.data[rd] = (uint8_t) d;
			unsigned const cycles = run(ops[i].imm ? imm(ops[i].op, rd, r) : two(ops[i].op, rd, rr));
			unsigned const R = ops[i].how == 0 ? d & r : ops[i].how == 1 ? d | r : d ^ r;
			check(b.data[rd] == R && b.cpu.sreg == flags(before & 1, !R, BIT(R, 7), 0, BIT(before, 5), before) && cycles == 1,
				ops[i].name, d, r);
		}
	}
}

// The instructions of one register, with every value and carry
static void single(void) {
	static const char* const names[] = { "COM", "NEG", "SWAP", "INC", "", "ASR", "LSR", "ROR", "", "", "DEC" };
	for (unsigned low = 0; low < 11; low++) {
		for (unsigned x = 0; x < 0x200 && *names[low]; x++) {
			unsigned const d = x & 255, c = x >> 8, rd = rnd() % 32;
			uint8_t const before = b.cpu.sreg = (uint8_t) ((rnd() & 0xFE) | c);
			unsigned const hb = BIT(before, 5);
			b.data[rd] = (uint8_t) d;
			unsigned const cycles = run(0x9400 | rd << 4 | low);
			unsigned R = 0;
			uint8_t want = 0;
			switch (low) {
			case 0: R = 255 - d; want = flags(1, !R, BIT(R, 7), 0, hb, before); break;
			case 1: R = (0 - d) & 255; want = flags(R != 0, !R, BIT(R, 7), R == 0x80, BIT(R, 3) | BIT(d, 3), before); break;
			case 2: R = (d & 15) << 4 | d >> 4; want = before; break;
			case 3: R = (d + 1) & 255; want = flags(c, !R, BIT(R, 7), d == 0x7F, hb, before); break;
			case 5: R = d >> 1 | (d & 0x80); want = flags(d & 1, !R, BIT(R, 7), BIT(R, 7) ^ (d & 1), hb, before); break;
			case 6: R = d >> 1; want = flags(d & 1, !R, 0, d & 1, hb, before); break;
			case 7: R = d >> 1 | c << 7; want = flags(d & 1, !R, c, c ^ (d & 1), hb, before); break;
			case 10: R = (d - 1) & 255; want = flags(c, !R, BIT(R, 7), d == 0x80, hb, before); break;
			}
			check(b.data[rd] == R && b.cpu.sreg == want && cycles == 1, names[low], d, c);
		}
	}
}

static void words(void) {
	for (unsigned x = 0; x < 0x40000; x++) {
		unsigned const d = x & 0xFFFF, k = x < 0x10000 ? 1 : x < 0x20000 ? 63 : rnd() & 63, pair = rnd() & 3, r = 24 + 2 * pair;
		bool const sub = rnd() & 1;
		uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
		b.data[r] = (uint8_t) d;
		b.data[r + 1] = (uint8_t) (d >> 8);
		unsigned const cycles = run((sub ? 0x9700 : 0x9600) | (k & 0x30) << 2 | pair << 4 | (k & 15));
		unsigned const R = (sub ? d - k : d + k) & 0xFFFF, h7 = BIT(d, 15), r15 = BIT(R, 15);
		check((b.data[r] | b.data[r + 1] << 8) == (int) R && cycles == 2 && b.cpu.sreg == flags(sub ? (r15 && !h7) : (!r15 && h7), !R, r15,
			sub ? (h7 && !r15) : (!h7 && r15), BIT(before, 5), before), sub ? "SBIW" : "ADIW", d, k);
	}
}

static void multiply(void) {
	static const struct { const char* name; unsigned op; bool sd, sr, twice; } ops[] = {
		{ "MUL", 0x9C00, 0, 0, 0 }, { "MULS", 0x0200, 1, 1, 0 }, { "MULSU", 0x0300, 1, 0, 0 },
		{ "FMUL", 0x0308, 0, 0, 1 }, { "FMULS", 0x0380, 1, 1, 1 }, { "FMULSU", 0x0388, 1, 0, 1 },
	};
	for (unsigned i = 0; i < 6; i++) {
		for (unsigned x = 0; x < 0x10000; x++) {
			unsigned const d = x & 255, r = x >> 8, rd = 16 + rnd() % 8, rr = 16 + (rd - 16 + 1 + rnd() % 7) % 8;
			uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
			b.data[rd] = (uint8_t) d;
			b.data[rr] = (uint8_t) r;
			unsigned const cycles = run(i == 0 ? two(ops[i].op, rd, rr) : ops[i].op | (rd - 16) << 4 | (rr - 16));
			int const a = ops[i].sd && d > 127 ? (int) d - 256 : (int) d, e = ops[i].sr && r > 127 ? (int) r - 256 : (int) r;
			unsigned const p = (unsigned) (a * e) & 0xFFFF, R = ops[i].twice ? (p << 1) & 0xFFFF : p;
			check((b.data[0] | b.data[1] << 8) == (int) R && b.cpu.sreg == ((before & 0xFC) | BIT(p, 15) | !R << 1) && cycles == 2,
				ops[i].name, d, r);
		}
	}
}

static void setPair(unsigned r, unsigned v) {
	b.data[r] = (uint8_t) v;
	b.data[r + 1] = (uint8_t) (v >> 8);
}

static unsigned pairOf(unsigned r) {
	return b.data[r] | b.data[r + 1] << 8;
}

static void memory(void) {
	static const struct { const char* name; unsigned op, pair; int before, after; } ops[] = {
		{ "X", 0x900C, 26, 0, 0 }, { "X+", 0x900D, 26, 0, 1 }, { "-X", 0x900E, 26, -1, 0 }, { "Y+", 0x9009, 28, 0, 1 },
		{ "-Y", 0x900A, 28, -1, 0 }, { "Z+", 0x9001, 30, 0, 1 }, { "-Z", 0x9002, 30, -1, 0 },
	};
	for (unsigned n = 0; n < 4000; n++) {
		uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
		unsigned const a = 0x110 + rnd() % 0x300, v = rnd() & 255, r = rnd() % 26, i = rnd() % 7;
		setPair(ops[i].pair, a);
		b.data[a + ops[i].before] = (uint8_t) v;
		b.data[r] = (uint8_t) ~v;
		unsigned cycles = run(ops[i].op | r << 4);
		check(b.data[r] == v && pairOf(ops[i].pair) == a + ops[i].before + ops[i].after && cycles == 2, ops[i].name, a, v);
		setPair(ops[i].pair, a);
		b.data[a + ops[i].before] = (uint8_t) ~v;
		cycles = run(ops[i].op | 0x200 | r << 4);
		check(b.data[a + ops[i].before] == v && pairOf(ops[i].pair) == a + ops[i].before + ops[i].after && cycles == 2, ops[i].name, a, v);
		// Displacements
		unsigned const q = rnd() & 63, y = rnd() & 1, qs = (q & 7) | (q & 0x18) << 7 | (q & 0x20) << 8 | y << 3;
		setPair(y ? 28 : 30, a);
		b.data[a + q] = (uint8_t) v;
		b.data[r] = (uint8_t) ~v;
		cycles = run(0x8000 | qs | r << 4);
		check(b.data[r] == v && cycles == 2, "LDD", q, v);
		b.data[a + q] = (uint8_t) ~v;
		cycles = run(0x8200 | qs | r << 4);
		check(b.data[a + q] == v && cycles == 2, "STD", q, v);
		// Direct
		put(0x101, a);
		b.data[r] = (uint8_t) ~v;
		b.data[a] = (uint8_t) v;
		cycles = run(0x9000 | r << 4);
		check(b.data[r] == v && cycles == 2 && b.cpu.pc == 0x102, "LDS", a, v);
		b.data[a] = (uint8_t) ~v;
		cycles = run(0x9200 | r << 4);
		check(b.data[a] == v && cycles == 2 && b.cpu.pc == 0x102, "STS", a, v);
		// The stack: the byte goes where SP is, then SP falls
		b.cpu.sp = (uint16_t) a;
		b.data[a] = (uint8_t) ~v;
		cycles = run(0x920F | r << 4);
		check(b.data[a] == v && b.cpu.sp == a - 1 && cycles == 2, "PUSH", a, v);
		b.data[r] = (uint8_t) ~v;
		cycles = run(0x900F | r << 4);
		check(b.data[r] == v && b.cpu.sp == a && cycles == 2, "POP", a, v);
		// Flash
		unsigned const f = 0x1000 + rnd() % 0xE000;
		b.flash[f] = (uint8_t) v;
		setPair(30, f);
		cycles = run(0x95C8);
		check(b.data[0] == v && cycles == 3 && pairOf(30) == f, "LPM", f, v);
		cycles = run(0x9005 | r << 4);
		check(b.data[r] == v && cycles == 3 && pairOf(30) == f + 1, "LPM Z+", f, v);
		// Moves
		b.data[r] = (uint8_t) v;
		unsigned const r2 = (r + 1 + rnd() % 31) % 32;
		cycles = run(two(0x2C00, r2, r));
		check(b.data[r2] == v && cycles == 1, "MOV", r2, r);
		cycles = run(imm(0xE000, 16 + (r & 15), v));
		check(b.data[16 + (r & 15)] == v && cycles == 1, "LDI", r, v);
		unsigned const from = rnd() & 30, to = rnd() & 30, was = pairOf(from);
		cycles = run(0x0100 | to << 3 | from >> 1);
		check(pairOf(to) == was && cycles == 1, "MOVW", to, from);
		check(b.cpu.sreg == before, "moves leave the flags", before, b.cpu.sreg);
	}
}

static void bitsAndIo(void) {
	for (unsigned n = 0; n < 4000; n++) {
		unsigned const bit = rnd() & 7, r = rnd() % 32, v = rnd() & 255, low = rnd() & 31, io = rnd() % 0x3D;
		uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
		b.data[r] = (uint8_t) v;
		unsigned cycles = run(0xB800 | (io & 0x30) << 5 | r << 4 | (io & 15));
		check(b.data[0x20 + io] == v && cycles == 1 && b.writeAt == 1000, "OUT", io, v);
		b.data[r] = 0;
		cycles = run(0xB000 | (io & 0x30) << 5 | r << 4 | (io & 15));
		check(b.data[r] == v && cycles == 1 && b.readAt == 1000, "IN", io, v);
		b.data[0x20 + low] = (uint8_t) v;
		cycles = run(0x9A00 | low << 3 | bit);
		check(b.data[0x20 + low] == (v | 1u << bit) && cycles == 2 && b.writeAt == 1001, "SBI", low, bit);
		b.data[0x20 + low] = (uint8_t) v;
		cycles = run(0x9800 | low << 3 | bit);
		check(b.data[0x20 + low] == (v & ~(1u << bit)) && cycles == 2, "CBI", low, bit);
		check(b.cpu.sreg == before, "I/O leaves the flags", before, b.cpu.sreg);
		b.data[r] = (uint8_t) v;
		cycles = run(0xFA00 | r << 4 | bit);
		check(b.cpu.sreg == ((before & ~AVR_T) | BIT(v, bit) << 6) && cycles == 1, "BST", v, bit);
		b.data[r] = (uint8_t) ~v;
		cycles = run(0xF800 | r << 4 | bit);
		check(b.data[r] == ((~v & 255 & ~(1u << bit)) | (v & 1u << bit)) && cycles == 1, "BLD", v, bit);
		b.cpu.sreg = before;
		cycles = run(0x9408 | bit << 4);
		check(b.cpu.sreg == (before | 1u << bit) && cycles == 1, "BSET", before, bit);
		b.cpu.sreg = before;
		cycles = run(0x9488 | bit << 4);
		check(b.cpu.sreg == (before & ~(1u << bit)) && cycles == 1, "BCLR", before, bit);
	}
	// SREG and SP through I/O
	b.data[5] = 0xA5;
	run(0xBE00 | 5 << 4 | 15);
	check(b.cpu.sreg == 0xA5, "OUT SREG", b.cpu.sreg, 0xA5);
	run(0xBE00 | 5 << 4 | 13);
	run(0xBE00 | 5 << 4 | 14);
	check(b.cpu.sp == 0xA5A5, "OUT SP", b.cpu.sp >> 8, b.cpu.sp & 255);
}

static void flow(void) {
	for (unsigned n = 0; n < 4000; n++) {
		uint8_t const before = b.cpu.sreg = (uint8_t) rnd();
		int const k = (int) (rnd() & 0xFFF) - 0x800;
		unsigned const sp = b.cpu.sp = (uint16_t) (0x200 + rnd() % 0x200), bit = rnd() & 7, to = rnd() & 0xFFFF;
		unsigned cycles = run(0xC000 | (k & 0xFFF));
		check(b.cpu.pc == ((0x101 + k) & 0xFFFF) && cycles == 2, "RJMP", (unsigned) k & 0xFFF, 0);
		cycles = run(0xD000 | (k & 0xFFF));
		check(b.cpu.pc == ((0x101 + k) & 0xFFFF) && cycles == 3 && b.cpu.sp == sp - 2 && b.data[sp] == 0x01 && b.data[sp - 1] == 0x01,
			"RCALL", (unsigned) k & 0xFFF, 0);
		cycles = run(0x9508);
		check(b.cpu.pc == 0x101 && cycles == 4 && b.cpu.sp == sp, "RET", 0, 0);
		put(0x101, to);
		cycles = run(0x940C);
		check(b.cpu.pc == to && cycles == 3, "JMP", to, 0);
		cycles = run(0x940E);
		check(b.cpu.pc == to && cycles == 4 && b.data[sp] == 0x02 && b.data[sp - 1] == 0x01, "CALL", to, 0);
		check(b.cpu.sreg == before, "jumps leave the flags", before, b.cpu.sreg);
		cycles = run(0x9518);
		check(b.cpu.pc == 0x102 && cycles == 4 && b.cpu.sreg == (before | AVR_I) && b.cpu.hold, "RETI", 0, 0);
		b.cpu.hold = false;
		b.cpu.sreg = before;
		setPair(30, to);
		cycles = run(0x9409);
		check(b.cpu.pc == to && cycles == 2, "IJMP", to, 0);
		cycles = run(0x9509);
		check(b.cpu.pc == to && cycles == 3 && b.data[sp] == 0x01, "ICALL", to, 0);
		int const near = (int) (rnd() & 0x7F) - 0x40;
		for (unsigned clear = 0; clear < 2; clear++) {
			bool const taken = BIT(before, bit) != clear;
			cycles = run((clear ? 0xF400 : 0xF000) | (near & 0x7F) << 3 | bit);
			check(b.cpu.pc == (taken ? (0x101 + near) & 0xFFFF : 0x101) && cycles == (taken ? 2u : 1u), clear ? "BRBC" : "BRBS", before, bit);
		}
		// Skips over an instruction of one word and of two
		static const unsigned next[] = { 0x0000, 0x9000, 0x9200, 0x940C, 0x940E, 0x95FF & 0x940D };
		unsigned const at = rnd() % 6, r = rnd() % 32, v = rnd() & 255, low = rnd() & 31, words = at ? 2 : 1;
		put(0x101, next[at] | (at && at < 3 ? (rnd() & 31) << 4 : 0));
		b.data[r] = (uint8_t) v;
		b.data[0x20 + low] = (uint8_t) v;
		for (unsigned set = 0; set < 2; set++) {
			unsigned const skipped = BIT(v, bit) == set ? words : 0;
			cycles = run(0xFC00 | set << 9 | r << 4 | bit);
			check(b.cpu.pc == 0x101 + skipped && cycles == 1 + skipped, set ? "SBRS" : "SBRC", v, bit);
			cycles = run(0x9900 | set << 9 | low << 3 | bit);
			check(b.cpu.pc == 0x101 + skipped && cycles == 1 + skipped, set ? "SBIS" : "SBIC", v, bit);
		}
		unsigned const r2 = rnd() % 32, skipped = b.data[r] == b.data[r2] ? words : 0;
		cycles = run(two(0x1000, r, r2));
		check(b.cpu.pc == 0x101 + skipped && cycles == 1 + skipped, "CPSE", r, r2);
	}
}

static void interrupts(void) {
	memset(b.flash, 0, sizeof(b.flash));
	avrDecode(b.code, b.flash, AVR_FLASH_MASK);
	put(0x100, 0x9478);  // SEI, then NOPs
	put(2 * 5, 0x9518);  // vector 5: RETI
	b.cpu = (struct Avr) { .pc = 0x100, .sp = 0x4FF, .irq = 1ull << 9 | 1ull << 5, .until = 2 };
	bareRun(&b);
	check(b.cpu.pc == 0x102 && b.cpu.cycles == 2, "the instruction after SEI runs first", b.cpu.pc, 0);
	b.cpu.until = 3;
	bareRun(&b);
	check(b.cpu.pc == 10 && b.cpu.cycles == 6 && !(b.cpu.sreg & AVR_I), "the lowest vector, 4 cycles", b.cpu.pc, 0);
	b.cpu.until = 7;
	bareRun(&b);
	check(b.cpu.pc == 0x102 && b.cpu.cycles == 10, "RETI", b.cpu.pc, 0);
	b.cpu.until = 11;
	bareRun(&b);
	check(b.cpu.pc == 0x103, "an instruction runs after RETI", b.cpu.pc, 0);
	b.cpu.until = 12;
	bareRun(&b);
	check(b.cpu.pc == 18, "then the next interrupt", b.cpu.pc, 0);
	b.cpu = (struct Avr) { .pc = 0x100, .sp = 0x4FF, .sreg = AVR_I, .until = 50 };
	put(0x100, 0x9588);
	bareRun(&b);
	check(b.cpu.asleep && b.cpu.cycles == 50 && b.cpu.pc == 0x101, "SLEEP waits", b.cpu.pc, 0);
	b.cpu.irq = 1ull << 5;
	b.cpu.until = 51;
	bareRun(&b);
	check(!b.cpu.asleep && b.cpu.cycles == 58 && b.cpu.pc == 10, "waking takes 4 more", b.cpu.pc, 0);
}

// Random programs, run in blocks and then one instruction at a time: all of it has to end the same. Some writes to
// I/O ask for an interrupt or bring the next stop nearer, as a machine's do.
static void blocks(void) {
	static struct Bare start, whole;
	static bool seen[0x100];
	for (unsigned round = 0; round < 3000; round++) {
		memset(&b, 0, sizeof(b));
		for (unsigned i = 0; i < sizeof(b.flash); i += 2) {
			// Mostly what sets and reads flags, with some of everything
			unsigned const kind = rnd() % 8, op = kind < 5 ? rnd() % 0x8000 : kind < 6 ? 0x9400 | (rnd() & 0x1FF) : rnd() & 0xFFFF;
			b.flash[i] = (uint8_t) op;
			b.flash[i + 1] = (uint8_t) (op >> 8);
		}
		avrDecode(b.code, b.flash, AVR_FLASH_MASK);
		for (unsigned i = 0; i < 0x500; i++) {
			b.data[i] = (uint8_t) rnd();
		}
		b.cpu = (struct Avr) { .pc = (uint16_t) rnd(), .sp = (uint16_t) (0x100 + rnd() % 0x400), .sreg = (uint8_t) rnd() };
		b.tricky = true;
		start = b;
		for (unsigned way = 0; way < 2; way++) {
			b = start;
			for (unsigned i = 0; way && i < 0x8000; i++) {
				b.code[i].before = AVR_NO_BLOCK;
			}
			uint32_t const was = seed;
			seed = round + 1;
			for (unsigned stop = 0; stop < 40; stop++) {
				b.cpu.until = b.cpu.cycles + 1 + rnd() % 90;
				if (!(rnd() % 4)) {
					b.cpu.irq |= 1ull << (1 + rnd() % 20);
				}
				bareRun(&b);
			}
			seed = was;
			if (!way) {
				whole = b;
			}
		}
		check(!memcmp(&b.cpu, &whole.cpu, sizeof(b.cpu)) && !memcmp(b.data, whole.data, sizeof(b.data)) && b.readAt == whole.readAt
		      && b.writeAt == whole.writeAt && b.writes == whole.writes, "blocks", round, b.cpu.pc);
		for (unsigned i = 0; i < 0x8000; i++) {
			seen[start.code[i].op] = true;
		}
	}
	for (unsigned i = 1; i < AVR_OP_COUNT; i++) {
		check(seen[i], "every instruction was in a program", i, 0);
	}
#define FORMS(name, flags) check(seen[AVR_##name##_QUIET] && (seen[AVR_##name##_CARRY] || !((flags) & AVR_C)), "both forms of " #name, 0, 0);
	AVR_FLAG_OPS(FORMS)
#undef FORMS
}

int main(int argc, char** argv) {
	avrMakeOps();
	if (argc > 1 && !strcmp(argv[1], "ops")) {
		static const char* const names[] = { "RESERVED",
#define NAME(name, mask, value) #name,
			AVR_OPS(NAME)
		};
		for (unsigned op = 0; op < 0x10000; op++) {
			printf("%04x %s\n", op, names[avrOps[op]]);
		}
		return 0;
	}
	arithmetic();
	logic();
	single();
	words();
	multiply();
	memory();
	bitsAndIo();
	flow();
	interrupts();
	blocks();
	printf("%u checks, %u failed\n", checks, failed);
	return failed != 0;
}
