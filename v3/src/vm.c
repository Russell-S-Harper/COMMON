#include <string.h>
#include "number.h"
#include "vm.h"

uint8_t cmn_reg[7], cmn_num[3];
const char *cmn_str;

/* Each system operation's operands: see SYS_FORM in system_table.h */
static const uint8_t forms[SYS_OPERATIONS] = SYS_FORMS;

static uint16_t get16(const uint8_t *p)
{
	/* unsigned operands: with a 16-bit int, p[1] << 8 could overflow */
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int32_t get32(const uint8_t *p)
{
	return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8)
		| ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

int cmn_load(CMN_VM *vm, uint8_t *block, uint32_t size, uint32_t room)
{
	uint16_t preset, reserved, i;
	uint32_t cells, expected;
	const uint8_t *p;

	memset(vm, 0, sizeof(*vm));
	if (size < CMN_HEADER || block[0] != CMN_MAGIC0 || block[1] != CMN_MAGIC1
			|| block[2] != CMN_MAGIC2 || block[3] != CMN_VERSION)
		return CMN_E_BAD_FILE;

	vm->code_len = get16(block + 4);
	vm->pc = get16(block + 6);
	preset = get16(block + 8);
	reserved = get16(block + 10);
	vm->strings_len = get16(block + 12);

	cells = (uint32_t)preset + reserved;
	expected = CMN_HEADER + (uint32_t)vm->code_len + 4 * (uint32_t)preset + vm->strings_len;
	if (expected != size || cells > 0xFFFFUL || vm->pc >= vm->code_len
			|| (vm->strings_len && block[size - 1] != '\0'))
		return CMN_E_BAD_FILE;
	if (CMN_JOB_BYTES(size, cells) > room)
		return CMN_E_TOO_LARGE;

	vm->code = block + CMN_HEADER;
	p = vm->code + vm->code_len;
	vm->data_len = (uint16_t)cells;
	vm->data = (int32_t *)(block + CMN_ALIGN4(size));
	for (i = 0; i < preset; ++i, p += 4)
		vm->data[i] = get32(p);
	for (; i < vm->data_len; ++i)
		vm->data[i] = 0;
	vm->strings = (const char *)p;
	return CMN_CONTINUE;
}

/*
	The interpreter loop. It is written for cc65 as much as for C. One
	function runs a whole turn, with no call for each instruction or byte
	fetched. The turn's state is in static variables, which a 6502 reaches
	much faster than cc65's software stack (HOT_BEGIN, see target.h), and
	the registers in an array at a fixed address, cmn_r, which a 6502
	indexes by a byte: a turn copies them in from its vm and back out.
	Numbers are tested and copied a byte at a time, which avoids cc65's
	32-bit helpers.
*/
HOT_BEGIN

int32_t cmn_r[CMN_REGISTERS];

/* Byte j, in memory order, of the register whose number times 4 is q,
   and its byte of significance k, 0 the lowest */
#define RM(q, j)	(((uint8_t *)cmn_r + (j))[q])
#ifdef CMN_LITTLE_ENDIAN
#define RB(q, k)	RM(q, k)
#else
#define RB(q, k)	RM(q, 3 - (k))
#endif
#define R_NEGATIVE(q)	(RB(q, 3) & 0x80)
#define R_INVALID(q)	(RB(q, 3) == 0x80 && !(RB(q, 0) | RB(q, 1) | RB(q, 2)))

/* Copy a number variable from or to a register */
#define MEM(x, j)	(((uint8_t *)&(x))[j])
#define FROM_REG(x, q)	(MEM(x, 0) = RM(q, 0), MEM(x, 1) = RM(q, 1), \
			MEM(x, 2) = RM(q, 2), MEM(x, 3) = RM(q, 3))
#define TO_REG(q, x)	(RM(q, 0) = MEM(x, 0), RM(q, 1) = MEM(x, 1), \
			RM(q, 2) = MEM(x, 2), RM(q, 3) = MEM(x, 3))

/* Tests on a number variable through its bytes; byte 3 is the most
   significant */
#ifdef CMN_LITTLE_ENDIAN
#define BYTE(x, k)	(((const uint8_t *)&(x))[k])
#else
#define BYTE(x, k)	((uint8_t)((uint32_t)(x) >> (8 * (k))))
#endif
#define NEGATIVE(x)	(BYTE(x, 3) & 0x80)
#define INVALID(x)	(BYTE(x, 3) == 0x80 && !(BYTE(x, 0) | BYTE(x, 1) | BYTE(x, 2)))

/* The flag each conditional branch tests */
static const uint8_t when[OP_CPR] = {0, 0, 0, 0, F_E, F_G, F_L, F_Z, F_P, F_N, F_O, F_U};

/* The turn's state */
static CMN_VM *vm;
static const uint8_t *at, *start, *end;	/* code: instruction, bounds */
static uint16_t len;
static int32_t *data;
static uint16_t cells;
static int32_t *top, *bottom, *full;	/* the register stack: next free, bounds */
static uint16_t *cs;	/* the call stack */
static uint8_t csi, f;
typedef char calls_index_by_byte[CMN_CALLS <= 255 ? 1 : -1];
static int32_t a, b, c;
static uint16_t w;
static uint8_t x;

/* The register stack's depth: a difference of bytes, shifted, as cc65
   divides a difference of int32_t pointers */
#define DEPTH()	((uint16_t)((uint16_t)((const uint8_t *)top - (const uint8_t *)bottom) >> 2))

/* The data cell named by register x (times 4), in w: int(Rx), truncated
   toward zero, which must be in range */
static uint8_t cell(void)
{
	uint16_t h, l;

	if (R_INVALID(x))
		return CMN_E_INVALID_OPERAND;
	if (R_NEGATIVE(x)) {
		/* above -1.000 (0xFFFFFC18) int() is 0; otherwise out of range */
		if (RB(x, 3) != 0xFF || RB(x, 2) != 0xFF
				|| (uint16_t)((uint16_t)RB(x, 1) << 8 | RB(x, 0)) <= 0xFC18)
			return CMN_E_DATA_RANGE;
		w = 0;
		return CMN_CONTINUE;
	}
	/* below 2^23, int(v / 1000) without 32-bit arithmetic, slow on a
	   6502: with h bits 13-22 of v and l bits 3-12, v / 8 = 1024h + l =
	   125 * 8h + 24h + l, so v / 1000 = 8h + (24h + l) / 125, and
	   24h + l fits 16 bits */
	if (RB(x, 3) || RB(x, 2) & 0x80)
		return CMN_E_DATA_RANGE;
	h = (uint16_t)((uint16_t)RB(x, 2) << 3 | RB(x, 1) >> 5);
	l = (uint16_t)((uint16_t)(RB(x, 1) & 0x1F) << 5 | RB(x, 0) >> 3);
	w = (uint16_t)((h << 3) + cmn_per125((uint16_t)((h << 4) + (h << 3) + l)));
	return w < cells ? CMN_CONTINUE : CMN_E_DATA_RANGE;
}

/* The code pointer, which the loop reads every byte through, goes in
   zero page on a 6502, where cc65 reaches it fastest */
#ifdef __CC65__
#pragma register-vars (push, on)
#endif

int cmn_slice(CMN_VM *machine, uint16_t n)
{
	register const uint8_t *ip;
	uint16_t count;
	uint8_t op, r, p, q, k, form, st;

	vm = machine;
	count = n;
	start = vm->code;
	len = vm->code_len;
	end = start + len;
	ip = at = start + vm->pc;
	data = vm->data;
	cells = vm->data_len;
	bottom = vm->rs;
	top = bottom + vm->rsi;
	full = bottom + CMN_STACK;
	cs = vm->cs;
	csi = (uint8_t)vm->csi;
	f = vm->f;
	memcpy(cmn_r, vm->r, sizeof(cmn_r));
	st = CMN_CONTINUE;

	for (; count; --count) {
		at = ip;
		if (ip >= end) {
			st = CMN_E_PC_RANGE;
			goto stop;
		}
		op = *ip;
		++ip;

		/* 10-90: one register, in the opcode. These are most of what
		   runs, so they are found first, and then the commonest of them,
		   by tests in that order (cc65 tests a switch's cases in the
		   order of their values). */
		r = op & 0x0F;
		if (op >= OP_SET && op < OP_ADD) {
			if (r >= CMN_REGISTERS) {
				st = CMN_E_BAD_REGISTER;
				goto stop;
			}
			q = (uint8_t)(r << 2);
			op &= 0xF0;
			if (op == OP_SET) {
				if ((uint16_t)(end - ip) < 4) {
					st = CMN_E_PC_RANGE;
					goto stop;
				}
				/* little-endian in the byte code */
				RB(q, 0) = *ip;
				++ip;
				RB(q, 1) = *ip;
				++ip;
				RB(q, 2) = *ip;
				++ip;
				RB(q, 3) = *ip;
				++ip;
				continue;
			}
			if (op == OP_LDD || op == OP_SVD) {
				if ((uint16_t)(end - ip) < 2) {
					st = CMN_E_PC_RANGE;
					goto stop;
				}
				w = *ip;
				++ip;
				w |= (uint16_t)*ip << 8;
				++ip;
				if (w >= cells) {
					st = CMN_E_DATA_RANGE;
					goto stop;
				}
				if (op == OP_LDD) {
					a = data[w];
					TO_REG(q, a);
				} else {
					FROM_REG(a, q);
					data[w] = a;
				}
				continue;
			}
			if (op == OP_TST) {
				/* the invalid value sets none of them, which is how
				   the library tells it apart */
				f &= (uint8_t)~(F_Z | F_P | F_N);
				if ((k = RB(q, 3)) & 0x80) {
					if (k != 0x80 || RB(q, 2) | RB(q, 1) | RB(q, 0))
						f |= F_N;
				} else if (k | RB(q, 2) | RB(q, 1) | RB(q, 0)) {
					f |= F_P;
				} else {
					f |= F_Z;
				}
				continue;
			}
			if (op == OP_POP) {
				if (top == bottom) {
					st = CMN_E_STACK_UNDERFLOW;
					goto stop;
				}
				--top;
				a = *top;
				TO_REG(q, a);
				continue;
			}
			if (op == OP_PSH) {
				if (top == full) {
					st = CMN_E_STACK_OVERFLOW;
					goto stop;
				}
				FROM_REG(a, q);
				*top = a;
				++top;
				continue;
			}
			if (op == OP_EXC) {
				if (top == bottom) {
					st = CMN_E_STACK_UNDERFLOW;
					goto stop;
				}
				a = top[-1];
				FROM_REG(b, q);
				top[-1] = b;
				TO_REG(q, a);
				continue;
			}
			/* OP_INR, OP_DCR */
			if (R_INVALID(q)) {
				st = CMN_E_INVALID_OPERAND;
				goto stop;
			}
			FROM_REG(a, q);
			b = op == OP_INR ? CMN_ONE : -CMN_ONE;
		add:
			/* Rq = a + b, the same as cmn_add: wrap in 32 bits, then
			   overflow if the sign is wrong or the result is invalid */
			c = (int32_t)((uint32_t)a + (uint32_t)b);
			f &= (uint8_t)~(F_O | F_U);
			if ((NEGATIVE(a) == NEGATIVE(b) && NEGATIVE(a) != NEGATIVE(c)) || INVALID(c)) {
				f |= F_O;
				c = CMN_INVALID;
			}
			TO_REG(q, c);
			continue;
		}

		/* 00-0b: control, with no register */
		if (op < OP_CPR) {
			if (op >= OP_BRE) {
				k = f & when[op];
			} else if (op == OP_BRI) {
				k = 1;
			} else if (op == OP_BRS) {
				if (csi >= CMN_CALLS) {
					st = CMN_E_CALL_OVERFLOW;
					goto stop;
				}
				k = 1;
			} else if (op == OP_RTN) {
				if (!csi) {
					st = CMN_E_CALL_UNDERFLOW;
					goto stop;
				}
				ip = start + cs[--csi];
				continue;
			} else {
				st = CMN_HALT;
				goto stop;
			}
			if ((uint16_t)(end - ip) < 2) {
				st = CMN_E_PC_RANGE;
				goto stop;
			}
			if (!k) {
				ip += 2;
				continue;
			}
			/* the offset is from after its two bytes, as is a
			   subroutine's return */
			w = *ip;
			++ip;
			w |= (uint16_t)*ip << 8;
			++ip;
			if (op == OP_BRS)
				cs[csi++] = (uint16_t)(ip - start);
			w += (uint16_t)(ip - start);
			if (w >= len) {
				st = CMN_E_PC_RANGE;
				goto beyond;
			}
			ip = start + w;
			continue;
		}

		/* SYS: a system operation, its operands following */
		if (op >= OP_SYS) {
			if (op != OP_SYS) {
				st = CMN_E_BAD_INSTRUCTION;
				goto stop;
			}
			if (ip >= end) {
				st = CMN_E_PC_RANGE;
				goto stop;
			}
			op = *ip;
			++ip;
			if (op >= SYS_OPERATIONS) {
				st = CMN_E_BAD_OPERATION;
				goto stop;
			}
			form = forms[op];
			/* the operands' length: register bytes, numbers, string
			   (shifts, not division, which cc65 does slowly) */
			r = SYS_FORM_REGISTERS(form);
			q = SYS_FORM_NUMBERS(form);
			k = (uint8_t)(((uint8_t)(r + 1) >> 1) + q + (SYS_FORM_STRINGS(form) << 1));
			if ((uint16_t)(end - ip) < k) {
				st = CMN_E_PC_RANGE;
				goto stop;
			}
			/* two registers a byte, the first in the high nibble; an odd
			   count leaves the last low nibble unused */
			for (k = 0; k < r; k += 2) {
				p = *ip;
				++ip;
				if ((cmn_reg[k] = (uint8_t)(p >> 4)) >= CMN_REGISTERS)
					st = CMN_E_BAD_REGISTER;
				if ((uint8_t)(k + 1) < r && (cmn_reg[k + 1] = (uint8_t)(p & 0x0F)) >= CMN_REGISTERS)
					st = CMN_E_BAD_REGISTER;
			}
			for (k = 0; k < q; ++k) {
				cmn_num[k] = *ip;
				++ip;
			}
			if (SYS_FORM_STRINGS(form)) {
				w = *ip;
				++ip;
				w |= (uint16_t)*ip << 8;
				++ip;
				if (w >= vm->strings_len)
					st = CMN_E_STRING_RANGE;
				cmn_str = vm->strings + w;
			}
			if (st != CMN_CONTINUE)
				goto stop;
			/* a system operation may read and set the flags and the
			   register stack; it doesn't use the rest of the state */
			vm->f = f;
			vm->rsi = DEPTH();
			st = (uint8_t)cmn_system(vm, op);
			f = vm->f;
			top = bottom + vm->rsi;
			if (st != CMN_CONTINUE)
				goto stop;
			continue;
		}

		/* the rest, 0c-0f and a0-e0: a byte of two registers, p and q */
		if (op >= OP_ADD && r >= CMN_REGISTERS) {
			st = CMN_E_BAD_REGISTER;
			goto stop;
		}
		if (ip >= end) {
			st = CMN_E_PC_RANGE;
			goto stop;
		}
		p = *ip >> 4;
		q = *ip & 0x0F;
		++ip;
		if (p >= CMN_REGISTERS || q >= CMN_REGISTERS) {
			st = CMN_E_BAD_REGISTER;
			goto stop;
		}
		p <<= 2;
		q <<= 2;
		switch (op) {
			case OP_CPR:
				RM(p, 0) = RM(q, 0);
				RM(p, 1) = RM(q, 1);
				RM(p, 2) = RM(q, 2);
				RM(p, 3) = RM(q, 3);
				continue;
			case OP_LDI:
				x = q;
				if ((st = cell()) != CMN_CONTINUE)
					goto stop;
				a = data[w];
				TO_REG(p, a);
				continue;
			case OP_SVI:
				x = p;
				if ((st = cell()) != CMN_CONTINUE)
					goto stop;
				FROM_REG(a, q);
				data[w] = a;
				continue;
		}
		if (R_INVALID(p) || R_INVALID(q)) {
			st = CMN_E_INVALID_OPERAND;
			goto stop;
		}
		if (op == OP_CMR) {
			f &= (uint8_t)~(F_E | F_G | F_L);
			if (R_NEGATIVE(p) != R_NEGATIVE(q)) {
				/* the negative one is smaller */
				f |= R_NEGATIVE(p) ? F_L : F_G;
			} else if ((k = RB(p, 3)) == (r = RB(q, 3))
					&& (k = RB(p, 2)) == (r = RB(q, 2))
					&& (k = RB(p, 1)) == (r = RB(q, 1))
					&& (k = RB(p, 0)) == (r = RB(q, 0))) {
				f |= F_E;
			} else {
				/* the same sign: the first byte that differs,
				   from the top, unsigned, decides */
				f |= k < r ? F_L : F_G;
			}
			continue;
		}
		FROM_REG(a, p);
		FROM_REG(b, q);
		q = (uint8_t)(r << 2);
		switch (op & 0xF0) {
			case OP_SUB:
				/* b is valid, so -b is too */
				b = (int32_t)(0UL - (uint32_t)b);
				/* fall through */
			case OP_ADD:
				goto add;
			case OP_MUL: k = (uint8_t)cmn_mul(a, b, &c); break;
			case OP_DIV: k = (uint8_t)cmn_div(a, b, &c); break;
			default: k = (uint8_t)cmn_mod(a, b, &c); break;
		}
		TO_REG(q, c);
		/* overflow and underflow set flags; division by zero is an error */
		f &= (uint8_t)~(F_O | F_U);
		if (k == NUM_OVERFLOW)
			f |= F_O;
		else if (k == NUM_UNDERFLOW)
			f |= F_U;
		else if (k == NUM_DIVZERO) {
			st = CMN_E_DIVIDE_BY_ZERO;
			goto stop;
		}
		continue;
	}
stop:
	vm->pc = (uint16_t)(ip - start);
	vm->at = (uint16_t)(at - start);
	goto park;
beyond:
	/* a branch out of the code stops at its target, as if it had been
	   fetched there */
	vm->pc = vm->at = w;
park:
	vm->f = f;
	vm->rsi = DEPTH();
	vm->csi = csi;
	memcpy(vm->r, cmn_r, sizeof(cmn_r));
	return st;
}

#ifdef __CC65__
#pragma register-vars (pop)
#endif

int cmn_step(CMN_VM *vm)
{
	return cmn_slice(vm, 1);
}

int cmn_run(CMN_VM *vm)
{
	int s;

	do
		s = cmn_slice(vm, 0xFFFF);
	while (s == CMN_CONTINUE);
	return s;
}

HOT_END

static const char *const messages[] = CMN_MESSAGES;

typedef char one_message_each[sizeof(messages) / sizeof(messages[0]) == CMN_RESULTS ? 1 : -1];

const char *cmn_error(int status)
{
	if (status < 0 || status >= CMN_RESULTS)
		return "unknown error";
	return messages[status];
}
