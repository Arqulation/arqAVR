/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVR_CPU_H
#define AVR_CPU_H

#include <stdbool.h>
#include <stdint.h>

// Atmel's 8-bit AVR, as in the megaAVR chips with up to 64K of flash (AVRe+ with a 16-bit program
// counter): its registers, and which instruction each opcode is. The instructions themselves are in
// avr.inc, which each machine includes with its bus defined. The manual is Microchip's AVR Instruction
// Set Manual, DS40002198.

enum { AVR_C = 1, AVR_Z = 2, AVR_N = 4, AVR_V = 8, AVR_S = 16, AVR_H = 32, AVR_T = 64, AVR_I = 128 };

struct Avr {
	// The clock: cycles since the machine was made. While an instruction reads or writes I/O it is the
	// cycle the access is in.
	uint64_t cycles;
	// Run stops at the first instruction that starts at or after this. The machine may bring it nearer
	// while an instruction runs.
	uint64_t until;
	// The interrupts enabled and asked for, by vector number: the lowest goes first
	uint64_t irq;
	uint16_t pc;  // in words
	uint16_t sp;
	uint8_t sreg;
	// The instruction after I is set, or after RETI, runs before any interrupt
	bool hold;
	bool asleep;
};

// name, the bits that say which instruction it is, and their value
#define AVR_OPS(X) \
	X(NOP, 0xFFFF, 0x0000) X(MOVW, 0xFF00, 0x0100) X(MULS, 0xFF00, 0x0200) X(MULSU, 0xFF88, 0x0300) \
	X(FMUL, 0xFF88, 0x0308) X(FMULS, 0xFF88, 0x0380) X(FMULSU, 0xFF88, 0x0388) X(CPC, 0xFC00, 0x0400) \
	X(SBC, 0xFC00, 0x0800) X(ADD, 0xFC00, 0x0C00) X(CPSE, 0xFC00, 0x1000) X(CP, 0xFC00, 0x1400) \
	X(SUB, 0xFC00, 0x1800) X(ADC, 0xFC00, 0x1C00) X(AND, 0xFC00, 0x2000) X(EOR, 0xFC00, 0x2400) \
	X(OR, 0xFC00, 0x2800) X(MOV, 0xFC00, 0x2C00) X(CPI, 0xF000, 0x3000) X(SBCI, 0xF000, 0x4000) \
	X(SUBI, 0xF000, 0x5000) X(ORI, 0xF000, 0x6000) X(ANDI, 0xF000, 0x7000) \
	X(LDDZ, 0xD208, 0x8000) X(LDDY, 0xD208, 0x8008) X(STDZ, 0xD208, 0x8200) X(STDY, 0xD208, 0x8208) \
	X(LDS, 0xFE0F, 0x9000) X(LDZI, 0xFE0F, 0x9001) X(LDZD, 0xFE0F, 0x9002) X(LPMZ, 0xFE0F, 0x9004) \
	X(LPMZI, 0xFE0F, 0x9005) X(ELPMZ, 0xFE0F, 0x9006) X(ELPMZI, 0xFE0F, 0x9007) X(LDYI, 0xFE0F, 0x9009) \
	X(LDYD, 0xFE0F, 0x900A) X(LDX, 0xFE0F, 0x900C) X(LDXI, 0xFE0F, 0x900D) X(LDXD, 0xFE0F, 0x900E) \
	X(POP, 0xFE0F, 0x900F) X(STS, 0xFE0F, 0x9200) X(STZI, 0xFE0F, 0x9201) X(STZD, 0xFE0F, 0x9202) \
	X(STYI, 0xFE0F, 0x9209) X(STYD, 0xFE0F, 0x920A) X(STX, 0xFE0F, 0x920C) X(STXI, 0xFE0F, 0x920D) \
	X(STXD, 0xFE0F, 0x920E) X(PUSH, 0xFE0F, 0x920F) X(COM, 0xFE0F, 0x9400) X(NEG, 0xFE0F, 0x9401) \
	X(SWAP, 0xFE0F, 0x9402) X(INC, 0xFE0F, 0x9403) X(ASR, 0xFE0F, 0x9405) X(LSR, 0xFE0F, 0x9406) \
	X(ROR, 0xFE0F, 0x9407) X(DEC, 0xFE0F, 0x940A) X(BSET, 0xFF8F, 0x9408) X(BCLR, 0xFF8F, 0x9488) \
	X(IJMP, 0xFFFF, 0x9409) X(EIJMP, 0xFFFF, 0x9419) X(JMP, 0xFE0E, 0x940C) X(CALL, 0xFE0E, 0x940E) \
	X(RET, 0xFFFF, 0x9508) X(RETI, 0xFFFF, 0x9518) X(ICALL, 0xFFFF, 0x9509) X(EICALL, 0xFFFF, 0x9519) \
	X(SLEEP, 0xFFFF, 0x9588) X(BREAK, 0xFFFF, 0x9598) X(WDR, 0xFFFF, 0x95A8) X(LPM, 0xFFFF, 0x95C8) \
	X(ELPM, 0xFFFF, 0x95D8) X(SPM, 0xFFFF, 0x95E8) X(ADIW, 0xFF00, 0x9600) X(SBIW, 0xFF00, 0x9700) \
	X(CBI, 0xFF00, 0x9800) X(SBIC, 0xFF00, 0x9900) X(SBI, 0xFF00, 0x9A00) X(SBIS, 0xFF00, 0x9B00) \
	X(MUL, 0xFC00, 0x9C00) X(IN, 0xF800, 0xB000) X(OUT, 0xF800, 0xB800) X(RJMP, 0xF000, 0xC000) \
	X(RCALL, 0xF000, 0xD000) X(LDI, 0xF000, 0xE000) X(BRBS, 0xFC00, 0xF000) X(BRBC, 0xFC00, 0xF400) \
	X(BLD, 0xFE08, 0xF800) X(BST, 0xFE08, 0xFA00) X(SBRC, 0xFE08, 0xFC00) X(SBRS, 0xFE08, 0xFE00)

// The instructions that do nothing to SREG but set some of C, Z, N, V, S and H, and which of them. Each has two more
// forms, for where the program sets those again before anything can look: one that leaves them all alone, and one
// that sets only C.
#define AVR_FLAG_OPS(X) \
	X(ADD, 0x3F) X(ADC, 0x3F) X(SUB, 0x3F) X(SUBI, 0x3F) X(SBC, 0x3F) X(SBCI, 0x3F) X(CP, 0x3F) X(CPI, 0x3F) X(CPC, 0x3F) \
	X(NEG, 0x3F) X(AND, 0x1E) X(ANDI, 0x1E) X(OR, 0x1E) X(ORI, 0x1E) X(EOR, 0x1E) X(INC, 0x1E) X(DEC, 0x1E) X(COM, 0x1F) \
	X(LSR, 0x1F) X(ROR, 0x1F) X(ASR, 0x1F) X(ADIW, 0x1F) X(SBIW, 0x1F) X(MUL, 0x03) X(MULS, 0x03) X(MULSU, 0x03) \
	X(FMUL, 0x03) X(FMULS, 0x03) X(FMULSU, 0x03)

enum AvrOp {
	AVR_RESERVED,
#define AVR_ENUM(name, mask, value) AVR_##name,
	AVR_OPS(AVR_ENUM)
#undef AVR_ENUM
	AVR_OP_COUNT,
#define AVR_ENUM(name, flags) AVR_##name##_QUIET, AVR_##name##_CARRY,
	AVR_FLAG_OPS(AVR_ENUM)
#undef AVR_ENUM
	AVR_FORM_COUNT
};

// Which instruction each opcode is (enum AvrOp), once avrMakeOps has run
extern uint8_t avrOps[0x10000];
void avrMakeOps(void);

// A word of flash taken apart, as the instruction that starts there: picking the fields out of an opcode as it
// runs took longer than most instructions. Which fields an instruction has is in avrDecode.
struct AvrCode {
	uint8_t op;  // enum AvrOp, in the form that serves when its block runs whole
	uint8_t a;   // Rd, a pair's low register, an I/O register's data address, or the bits of SREG
	union {
		struct {
			uint8_t b;     // Rr, a constant, a displacement, an I/O register's data address, or a bit's mask
			uint8_t skip;  // the words a skip passes over
		};
		uint16_t w;        // an address, or how far a jump goes from the word after it
	};
	// The cycles from here to the start of its block's last instruction, or AVR_NO_BLOCK. A block is a straight
	// line of instructions up to one that can go elsewhere, sleep, or let an interrupt in.
	uint16_t before;
};
enum { AVR_NO_BLOCK = 0xFFFF };

// Takes the flash apart, once avrMakeOps has run. mask is its size less one, in bytes.
void avrDecode(struct AvrCode* code, const uint8_t* flash, uint32_t mask);

// The instructions that end a block
static inline bool avrEnds(enum AvrOp op) {
	switch (op) {
	case AVR_RJMP: case AVR_JMP: case AVR_IJMP: case AVR_EIJMP: case AVR_RCALL: case AVR_CALL: case AVR_ICALL: case AVR_EICALL:
	case AVR_RET: case AVR_RETI: case AVR_BRBS: case AVR_BRBC: case AVR_CPSE: case AVR_SBRC: case AVR_SBRS: case AVR_SBIC:
	case AVR_SBIS: case AVR_SBI: case AVR_CBI: case AVR_SLEEP: case AVR_WDR: case AVR_SPM:
		return true;
	default:
		return false;
	}
}

// Whether the instruction is two words long
static inline bool avrIsLong(uint16_t op) {
	return (op & 0xFC0F) == 0x9000 || (op & 0xFE0C) == 0x940C;
}

#endif
