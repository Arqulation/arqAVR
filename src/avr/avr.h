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

enum AvrOp {
	AVR_RESERVED,
#define AVR_ENUM(name, mask, value) AVR_##name,
	AVR_OPS(AVR_ENUM)
#undef AVR_ENUM
	AVR_OP_COUNT
};

// Which instruction each opcode is (enum AvrOp), once avrMakeOps has run
extern uint8_t avrOps[0x10000];
void avrMakeOps(void);

// A word of flash taken apart, as the instruction that starts there: picking the fields out of an opcode as it
// runs took longer than most instructions. Which fields an instruction has is in avrDecode.
struct AvrCode {
	uint8_t op;  // enum AvrOp
	uint8_t a;   // Rd, a pair's low register, an I/O register's data address, or the bits of SREG
	union {
		struct {
			uint8_t b;     // Rr, a constant, a displacement, an I/O register's data address, or a bit's mask
			uint8_t skip;  // the words a skip passes over
		};
		uint16_t w;        // an address, or how far a jump goes from the word after it
	};
};

// Takes the flash apart, count words from first, once avrMakeOps has run. mask is the flash's size less one, in
// bytes. A change to a word also changes what the one before it is.
void avrDecode(struct AvrCode* code, const uint8_t* flash, uint32_t mask, uint32_t first, uint32_t count);

// Whether the instruction is two words long
static inline bool avrIsLong(uint16_t op) {
	return (op & 0xFC0F) == 0x9000 || (op & 0xFE0C) == 0x940C;
}

#endif
