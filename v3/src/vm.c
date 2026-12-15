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
	The interpreter loop. It is written for cc65 as much as for C: one
	function runs a whole turn, with the program counter and code in
	locals, and no call for each instruction or byte fetched. Its locals
	are static (HOT_BEGIN, see target.h).
*/
HOT_BEGIN

/* Copy a little-endian number from the byte code */
#ifdef CMN_LITTLE_ENDIAN
#define LOAD32(dst, src) \
	(((uint8_t *)(dst))[0] = (src)[0], ((uint8_t *)(dst))[1] = (src)[1], \
	((uint8_t *)(dst))[2] = (src)[2], ((uint8_t *)(dst))[3] = (src)[3])
#else
#define LOAD32(dst, src) (*(dst) = get32(src))
#endif

/* A little-endian 16-bit value from the byte code, without a call */
#define GET16(src)	((uint16_t)((src)[0] | ((uint16_t)(src)[1] << 8)))

/* Tests on a number variable through its bytes, which on a 6502 avoids
   cc65's 32-bit comparison helpers; byte 3 is the most significant */
#ifdef CMN_LITTLE_ENDIAN
#define BYTE(x, k)	(((const uint8_t *)&(x))[k])
#else
#define BYTE(x, k)	((uint8_t)((uint32_t)(x) >> (8 * (k))))
#endif
#define NEGATIVE(x)	(BYTE(x, 3) & 0x80)
#define ZERO(x)		(!(BYTE(x, 0) | BYTE(x, 1) | BYTE(x, 2) | BYTE(x, 3)))
#define INVALID(x)	(BYTE(x, 3) == 0x80 && !(BYTE(x, 0) | BYTE(x, 1) | BYTE(x, 2)))

/* A data cell index from a number: int(v), truncated toward zero, which
   must be in range */
static int cell(const CMN_VM *vm, int32_t v, uint16_t *i)
{
	uint16_t h, l;

	if (INVALID(v))
		return CMN_E_INVALID_OPERAND;
	if (NEGATIVE(v)) {
		if (v <= -CMN_SCALE)
			return CMN_E_DATA_RANGE;
		*i = 0;
		return CMN_CONTINUE;
	}
	/* below 2^23, int(v / 1000) without 32-bit arithmetic, slow on a
	   6502: with h bits 13-22 of v and l bits 3-12, v / 8 = 1024h + l =
	   125 * 8h + 24h + l, so v / 1000 = 8h + (24h + l) / 125, and
	   24h + l fits 16 bits */
	if (BYTE(v, 3) || BYTE(v, 2) & 0x80)
		return CMN_E_DATA_RANGE;
	h = (uint16_t)((uint16_t)BYTE(v, 2) << 3 | BYTE(v, 1) >> 5);
	l = (uint16_t)((uint16_t)(BYTE(v, 1) & 0x1F) << 5 | BYTE(v, 0) >> 3);
	h = (uint16_t)((h << 3) + (uint16_t)(24 * h + l) / 125);
	if (h >= vm->data_len)
		return CMN_E_DATA_RANGE;
	*i = h;
	return CMN_CONTINUE;
}

int cmn_slice(CMN_VM *machine, uint16_t n)
{
	/* static copies of the parameters: cc65 reaches parameters slowly */
	CMN_VM *vm = machine;
	uint16_t count = n;
	const uint8_t *code = vm->code;
	uint16_t len = vm->code_len, pc = vm->pc, at = pc, w;
	int32_t *reg = vm->r, *d;
	/* fixed for the turn: system functions don't move the data */
	int32_t *data = vm->data;
	uint16_t data_len = vm->data_len;
	int32_t a, b, c;
	uint8_t op, r, p, q, taken, negative, f = vm->f, form, k;
	uint16_t i;
	int s = CMN_CONTINUE, status;

	for (; count && s == CMN_CONTINUE; --count) {
		at = pc;
		if (pc >= len) {
			s = CMN_E_PC_RANGE;
			break;
		}
		op = code[pc++];
		r = op & 0x0F;

		/* 00-0b: control, with no register */
		if (op < OP_CPR) {
			switch (op) {
				case OP_ESC:
					s = CMN_HALT;
					continue;
				case OP_RTN:
					if (!vm->csi)
						s = CMN_E_CALL_UNDERFLOW;
					else
						pc = vm->cs[--vm->csi];
					continue;
				case OP_BRS:
					if (vm->csi >= CMN_CALLS) {
						s = CMN_E_CALL_OVERFLOW;
						continue;
					}
					/* return address is after the two offset bytes */
					vm->cs[vm->csi++] = (uint16_t)(pc + 2);
					/* fall through */
				case OP_BRI: taken = 1; break;
				case OP_BRE: taken = f & F_E; break;
				case OP_BRG: taken = f & F_G; break;
				case OP_BRL: taken = f & F_L; break;
				case OP_BRZ: taken = f & F_Z; break;
				case OP_BRP: taken = f & F_P; break;
				case OP_BRN: taken = f & F_N; break;
				case OP_BRO: taken = f & F_O; break;
				default: taken = f & F_U; break;
			}
			if (len - pc < 2) {
				s = CMN_E_PC_RANGE;
				continue;
			}
			if (taken)
				pc = (uint16_t)(pc + 2 + GET16(code + pc));
			else
				pc += 2;
			continue;
		}

		/* SYS: a system operation, its operands following */
		if (op >= OP_SYS) {
			if (op != OP_SYS) {
				s = CMN_E_BAD_INSTRUCTION;
				continue;
			}
			if (pc >= len) {
				s = CMN_E_PC_RANGE;
				continue;
			}
			op = code[pc++];
			if (op >= SYS_OPERATIONS) {
				s = CMN_E_BAD_OPERATION;
				continue;
			}
			form = forms[op];
			/* the operands' length: register bytes, numbers, string
			   (shifts, not division, which cc65 does slowly) */
			r = SYS_FORM_REGISTERS(form);
			q = SYS_FORM_NUMBERS(form);
			k = (uint8_t)(((uint8_t)(r + 1) >> 1) + q + (SYS_FORM_STRINGS(form) << 1));
			if (len - pc < k) {
				s = CMN_E_PC_RANGE;
				continue;
			}
			/* two registers a byte, the first in the high nibble; an odd
			   count leaves the last low nibble unused */
			for (k = 0; k < r; k += 2) {
				p = code[pc++];
				if ((cmn_reg[k] = (uint8_t)(p >> 4)) >= CMN_REGISTERS)
					s = CMN_E_BAD_REGISTER;
				if ((uint8_t)(k + 1) < r && (cmn_reg[k + 1] = (uint8_t)(p & 0x0F)) >= CMN_REGISTERS)
					s = CMN_E_BAD_REGISTER;
			}
			for (k = 0; k < q; ++k)
				cmn_num[k] = code[pc++];
			if (SYS_FORM_STRINGS(form)) {
				w = GET16(code + pc);
				pc += 2;
				if (w >= vm->strings_len)
					s = CMN_E_STRING_RANGE;
				cmn_str = vm->strings + w;
			}
			if (s != CMN_CONTINUE)
				continue;
			/* a system operation may read and set the flags */
			vm->pc = pc;
			vm->at = at;
			vm->f = f;
			s = cmn_system(vm, op);
			f = vm->f;
			continue;
		}

		/* 0c-0f and a0-e0: a byte of two registers, p and q */
		if (op < OP_SET || op >= OP_ADD) {
			if (op >= OP_ADD && r >= CMN_REGISTERS) {
				s = CMN_E_BAD_REGISTER;
				continue;
			}
			if (pc >= len) {
				s = CMN_E_PC_RANGE;
				continue;
			}
			p = code[pc] >> 4;
			q = code[pc++] & 0x0F;
			if (p >= CMN_REGISTERS || q >= CMN_REGISTERS) {
				s = CMN_E_BAD_REGISTER;
				continue;
			}
			switch (op) {
				case OP_CPR:
					reg[p] = reg[q];
					continue;
				case OP_LDI:
					if ((s = cell(vm, reg[q], &i)) == 0)
						reg[p] = vm->data[i];
					continue;
				case OP_SVI:
					if ((s = cell(vm, reg[p], &i)) == 0)
						vm->data[i] = reg[q];
					continue;
			}
			a = reg[p];
			b = reg[q];
			if (INVALID(a) || INVALID(b)) {
				s = CMN_E_INVALID_OPERAND;
				continue;
			}
			if (op == OP_CMR) {
				f &= (uint8_t)~(F_E | F_G | F_L);
				if (NEGATIVE(a) != NEGATIVE(b)) {
					/* the negative one is smaller */
					f |= NEGATIVE(a) ? F_L : F_G;
				} else {
					/* the same sign, so a - b can't overflow */
					c = (int32_t)((uint32_t)a - (uint32_t)b);
					f |= NEGATIVE(c) ? F_L : ZERO(c) ? F_E : F_G;
				}
				continue;
			}
			d = &reg[r];
			switch (op & 0xF0) {
				case OP_SUB:
					/* b is valid, so -b is too */
					b = (int32_t)(0UL - (uint32_t)b);
					/* fall through */
				case OP_ADD:
					goto add;
				case OP_MUL: status = cmn_mul(a, b, d); break;
				case OP_DIV: status = cmn_div(a, b, d); break;
				default: status = cmn_mod(a, b, d); break;
			}
			/* overflow and underflow set flags; division by zero is an error */
			f &= (uint8_t)~(F_O | F_U);
			if (status == NUM_OVERFLOW)
				f |= F_O;
			else if (status == NUM_UNDERFLOW)
				f |= F_U;
			else if (status == NUM_DIVZERO)
				s = CMN_E_DIVIDE_BY_ZERO;
			continue;
		}

		/* 10-90: one register, in the opcode */
		if (r >= CMN_REGISTERS) {
			s = CMN_E_BAD_REGISTER;
			continue;
		}
		d = &reg[r];
		switch (op & 0xF0) {
			case OP_SET:
				if (len - pc < 4) {
					s = CMN_E_PC_RANGE;
					continue;
				}
				LOAD32(d, code + pc);
				pc += 4;
				break;
			case OP_LDD:
			case OP_SVD:
				if (len - pc < 2) {
					s = CMN_E_PC_RANGE;
					continue;
				}
				w = GET16(code + pc);
				pc += 2;
				if (w >= data_len)
					s = CMN_E_DATA_RANGE;
				else if (op < OP_SVD)
					*d = data[w];
				else
					data[w] = *d;
				break;
			case OP_PSH:
				if (vm->rsi >= CMN_STACK)
					s = CMN_E_STACK_OVERFLOW;
				else
					vm->rs[vm->rsi++] = *d;
				break;
			case OP_POP:
				if (!vm->rsi)
					s = CMN_E_STACK_UNDERFLOW;
				else
					*d = vm->rs[--vm->rsi];
				break;
			case OP_EXC:
				if (!vm->rsi) {
					s = CMN_E_STACK_UNDERFLOW;
				} else {
					a = vm->rs[vm->rsi - 1];
					vm->rs[vm->rsi - 1] = *d;
					*d = a;
				}
				break;
			case OP_INR:
			case OP_DCR:
				a = *d;
				if (INVALID(a)) {
					s = CMN_E_INVALID_OPERAND;
					continue;
				}
				b = op < OP_DCR ? CMN_ONE : -CMN_ONE;
			add:
				/* Rr = a + b, the same as cmn_add: wrap in 32 bits, then
				   overflow if the sign is wrong or the result is invalid */
				c = (int32_t)((uint32_t)a + (uint32_t)b);
				negative = NEGATIVE(a);
				f &= (uint8_t)~(F_O | F_U);
				if ((negative == NEGATIVE(b) && negative != NEGATIVE(c)) || INVALID(c)) {
					f |= F_O;
					c = CMN_INVALID;
				}
				*d = c;
				break;
			default:	/* OP_TST */
				/* the invalid value sets none of them, which is how
				   the library tells it apart */
				a = *d;
				f &= (uint8_t)~(F_Z | F_P | F_N);
				if (!INVALID(a))
					f |= NEGATIVE(a) ? F_N : ZERO(a) ? F_Z : F_P;
				break;
		}
	}
	vm->pc = pc;
	vm->at = at;
	vm->f = f;
	return s;
}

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
