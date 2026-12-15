#ifndef OPCODES_H
#define OPCODES_H

/*
	Instruction encoding, shared with the assembler (tools/cmn/bytecode.py):
	change both together.

	Rr, Rp, Rq are registers R0-R9. Branch offsets are signed 16-bit,
	little-endian, relative to the address after the branch instruction.
	Data operands are 16-bit cell indices; string operands are 16-bit
	offsets into the string pool. Nothing in the byte code is an absolute
	address, so it is fully relocatable.

	SET r v		1r dd cc bb aa	Rr <- aabbccdd		set register
	LDD r i		2r ii ii	Rr <- D[i]		load register from data cell
	SVD r i		3r ii ii	D[i] <- Rr		save register to data cell
	PSH r		4r		RS <- Rr		push onto register stack
	POP r		5r		Rr <- RS		pop from register stack
	EXC r		6r		Rr <-> RS		exchange Rr with top of stack
	INR r		7r		Rr <- Rr + 1.000	increment register
	DCR r		8r		Rr <- Rr - 1.000	decrement register
	TST r		9r		F <- Rr <=> 0		test register; for the
							invalid value Z, P and
							N are all clear
	ADD r pq	ar pq		Rr <- Rp + Rq		addition
	SUB r pq	br pq		Rr <- Rp - Rq		subtraction
	MUL r pq	cr pq		Rr <- Rp * Rq		multiplication
	DIV r pq	dr pq		Rr <- Rp / Rq		division
	MOD r pq	er pq		Rr <- Rp % Rq		modulus
	SYS o ...	f0 oo ...			system operation o, its
							operands following (see
							tools/cmn/system.py)
	ESC		00				stop, return to the host
	RTN		01				return from subroutine
	BRS o		02 oo oo	PC <- PC + o		branch to subroutine
	BRI o		03 oo oo	PC <- PC + o		branch invariably
	BRE o		04 oo oo			branch if Rp = Rq (after CMR)
	BRG o		05 oo oo			branch if Rp > Rq (after CMR)
	BRL o		06 oo oo			branch if Rp < Rq (after CMR)
	BRZ o		07 oo oo			branch if Rr = 0 (after TST)
	BRP o		08 oo oo			branch if Rr > 0 (after TST)
	BRN o		09 oo oo			branch if Rr < 0 (after TST)
	BRO o		0a oo oo			branch if overflow (after arithmetic)
	BRU o		0b oo oo			branch if underflow (after arithmetic)
	CPR pq		0c pq		Rp <- Rq		copy register
	LDI pq		0d pq		Rp <- D[int(Rq)]	load indirect from data
	SVI pq		0e pq		D[int(Rp)] <- Rq	save indirect to data
	CMR pq		0f pq		F <- Rp <=> Rq		compare registers

	f1-ff are not instructions.
*/

#define OP_ESC	0x00
#define OP_RTN	0x01
#define OP_BRS	0x02
#define OP_BRI	0x03
#define OP_BRE	0x04
#define OP_BRG	0x05
#define OP_BRL	0x06
#define OP_BRZ	0x07
#define OP_BRP	0x08
#define OP_BRN	0x09
#define OP_BRO	0x0a
#define OP_BRU	0x0b
#define OP_CPR	0x0c
#define OP_LDI	0x0d
#define OP_SVI	0x0e
#define OP_CMR	0x0f

#define OP_SET	0x10
#define OP_LDD	0x20
#define OP_SVD	0x30
#define OP_PSH	0x40
#define OP_POP	0x50
#define OP_EXC	0x60
#define OP_INR	0x70
#define OP_DCR	0x80
#define OP_TST	0x90
#define OP_ADD	0xa0
#define OP_SUB	0xb0
#define OP_MUL	0xc0
#define OP_DIV	0xd0
#define OP_MOD	0xe0
#define OP_SYS	0xf0

/* Flags F: UONPZLGE */
#define F_E	0x01	/* Rp = Rq (after CMR) */
#define F_G	0x02	/* Rp > Rq (after CMR) */
#define F_L	0x04	/* Rp < Rq (after CMR) */
#define F_Z	0x08	/* Rr = 0 (after TST) */
#define F_P	0x10	/* Rr > 0 (after TST) */
#define F_N	0x20	/* Rr < 0 (after TST) */
#define F_O	0x40	/* overflow (after arithmetic) */
#define F_U	0x80	/* underflow (after arithmetic) */

#define CMN_REGISTERS	10

/*
	Byte code file layout, all 16-bit values little-endian:

	 0  4	magic 'C' 'M' 'N' 0x03
	 4  2	code length in bytes
	 6  2	entry point, offset into code
	 8  2	preset data cells
	10  2	reserved (zeroed) data cells
	12  2	string pool length in bytes
	14  2	zero (reserved for future use)
	16	code, then preset cells (4 bytes each), then string pool

	Data cells are numbered from 0: the preset cells first, then the
	reserved cells. Every string in the pool is NUL terminated.
*/

#define CMN_HEADER	16
#define CMN_MAGIC0	'C'
#define CMN_MAGIC1	'M'
#define CMN_MAGIC2	'N'
#define CMN_VERSION	0x03

/*
	Jobs. Each program runs as a job in a block of CMN_BANK bytes: on the
	Commander X16 one bank of extended memory. The first CMN_JOB_RESERVE
	bytes hold the interpreter's state for the job, and the rest the
	program's image followed by its data cells, which start at a
	multiple of 4. A program fits in a job if CMN_JOB_BYTES(file size,
	preset + reserved cells) is at most CMN_JOB_SPACE.
*/
#define CMN_BANK		8192
#define CMN_JOB_RESERVE		1536
#define CMN_JOB_SPACE		(CMN_BANK - CMN_JOB_RESERVE)
#define CMN_ALIGN4(n)		(((n) + 3UL) & ~3UL)
#define CMN_JOB_BYTES(size, cells)	(CMN_ALIGN4((uint32_t)(size)) + 4UL * (uint32_t)(cells))

#endif /* OPCODES_H */
