#include <string.h>
#include "number.h"
#include "vm.h"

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

static int fetch8(CMN_VM *vm, uint8_t *b)
{
	if (vm->pc >= vm->code_len)
		return CMN_E_PC_RANGE;
	*b = vm->code[vm->pc++];
	return CMN_CONTINUE;
}

static int fetch16(CMN_VM *vm, uint16_t *w)
{
	if (vm->code_len - vm->pc < 2)
		return CMN_E_PC_RANGE;
	*w = get16(vm->code + vm->pc);
	vm->pc += 2;
	return CMN_CONTINUE;
}

/* Fetch a pq byte, both must be valid registers */
static int fetch_pq(CMN_VM *vm, uint8_t *p, uint8_t *q)
{
	uint8_t b;
	int s = fetch8(vm, &b);

	if (s)
		return s;
	*p = b >> 4;
	*q = b & 0x0F;
	return (*p < CMN_REGISTERS && *q < CMN_REGISTERS) ? CMN_CONTINUE : CMN_E_BAD_REGISTER;
}

/* Convert a number to a data cell index */
static int cell(CMN_VM *vm, int32_t v, uint16_t *i)
{
	if (v == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	v /= CMN_SCALE;
	if (v < 0 || v >= (int32_t)vm->data_len)
		return CMN_E_DATA_RANGE;
	*i = (uint16_t)v;
	return CMN_CONTINUE;
}

/* Set or clear the overflow and underflow flags from a number status */
static int arith(CMN_VM *vm, int status)
{
	vm->f &= (uint8_t)~(F_O | F_U);
	switch (status) {
		case NUM_OVERFLOW: vm->f |= F_O; break;
		case NUM_UNDERFLOW: vm->f |= F_U; break;
		case NUM_DIVZERO: return CMN_E_DIVIDE_BY_ZERO;
	}
	return CMN_CONTINUE;
}

static int branch(CMN_VM *vm, int taken)
{
	uint16_t o;
	int s = fetch16(vm, &o);

	if (!s && taken)
		vm->pc = (uint16_t)(vm->pc + o);
	return s;
}

/* Instructions with no register in the opcode: 00-0f */
static int step0(CMN_VM *vm, uint8_t op)
{
	uint8_t p, q;
	uint16_t i;
	int s;

	switch (op) {
		case OP_ESC:
			return CMN_HALT;
		case OP_RTN:
			if (!vm->csi)
				return CMN_E_CALL_UNDERFLOW;
			vm->pc = vm->cs[--vm->csi];
			return CMN_CONTINUE;
		case OP_BRS:
			if (vm->csi >= CMN_CALLS)
				return CMN_E_CALL_OVERFLOW;
			/* return address is after the two offset bytes */
			vm->cs[vm->csi++] = (uint16_t)(vm->pc + 2);
			return branch(vm, 1);
		case OP_BRI: return branch(vm, 1);
		case OP_BRE: return branch(vm, vm->f & F_E);
		case OP_BRG: return branch(vm, vm->f & F_G);
		case OP_BRL: return branch(vm, vm->f & F_L);
		case OP_BRZ: return branch(vm, vm->f & F_Z);
		case OP_BRP: return branch(vm, vm->f & F_P);
		case OP_BRN: return branch(vm, vm->f & F_N);
		case OP_BRO: return branch(vm, vm->f & F_O);
		case OP_BRU: return branch(vm, vm->f & F_U);
	}

	if ((s = fetch_pq(vm, &p, &q)) != 0)
		return s;
	switch (op) {
		case OP_CPR:
			vm->r[p] = vm->r[q];
			break;
		case OP_LDI:
			if ((s = cell(vm, vm->r[q], &i)) != 0)
				return s;
			vm->r[p] = vm->data[i];
			break;
		case OP_SVI:
			if ((s = cell(vm, vm->r[p], &i)) != 0)
				return s;
			vm->data[i] = vm->r[q];
			break;
		case OP_CMR:
			if (vm->r[p] == CMN_INVALID || vm->r[q] == CMN_INVALID)
				return CMN_E_INVALID_OPERAND;
			vm->f &= (uint8_t)~(F_E | F_G | F_L);
			vm->f |= vm->r[p] < vm->r[q] ? F_L : vm->r[p] > vm->r[q] ? F_G : F_E;
			break;
	}
	return CMN_CONTINUE;
}

/* Arithmetic on two registers: a0-e0 */
static int step_pq(CMN_VM *vm, uint8_t op, uint8_t r)
{
	uint8_t p, q;
	int32_t a, b;
	int s;

	if ((s = fetch_pq(vm, &p, &q)) != 0)
		return s;
	a = vm->r[p];
	b = vm->r[q];
	if (a == CMN_INVALID || b == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	switch (op) {
		case OP_ADD: s = cmn_add(a, b, &vm->r[r]); break;
		case OP_SUB: s = cmn_sub(a, b, &vm->r[r]); break;
		case OP_MUL: s = cmn_mul(a, b, &vm->r[r]); break;
		case OP_DIV: s = cmn_div(a, b, &vm->r[r]); break;
		default: s = cmn_mod(a, b, &vm->r[r]); break;
	}
	return arith(vm, s);
}

int cmn_step(CMN_VM *vm)
{
	uint8_t op, r;
	uint16_t w;
	int32_t v;
	int s;

	if ((s = fetch8(vm, &op)) != 0)
		return s;
	r = op & 0x0F;
	op &= 0xF0;

	if (op == 0x00)
		return step0(vm, r);

	if (op == OP_EXT) {
		if ((s = fetch16(vm, &w)) != 0)
			return s;
		if (!vm->fn[r])
			return CMN_E_NO_FUNCTION;
		if (w >= vm->strings_len)
			return CMN_E_STRING_RANGE;
		return vm->fn[r](vm, vm->strings + w);
	}

	if (r >= CMN_REGISTERS)
		return CMN_E_BAD_REGISTER;

	switch (op) {
		case OP_SET:
			if (vm->code_len - vm->pc < 4)
				return CMN_E_PC_RANGE;
			vm->r[r] = get32(vm->code + vm->pc);
			vm->pc += 4;
			break;
		case OP_LDD:
		case OP_SVD:
			if ((s = fetch16(vm, &w)) != 0)
				return s;
			if (w >= vm->data_len)
				return CMN_E_DATA_RANGE;
			if (op == OP_LDD)
				vm->r[r] = vm->data[w];
			else
				vm->data[w] = vm->r[r];
			break;
		case OP_PSH:
			if (vm->rsi >= CMN_STACK)
				return CMN_E_STACK_OVERFLOW;
			vm->rs[vm->rsi++] = vm->r[r];
			break;
		case OP_POP:
			if (!vm->rsi)
				return CMN_E_STACK_UNDERFLOW;
			vm->r[r] = vm->rs[--vm->rsi];
			break;
		case OP_EXC:
			if (!vm->rsi)
				return CMN_E_STACK_UNDERFLOW;
			v = vm->rs[vm->rsi - 1];
			vm->rs[vm->rsi - 1] = vm->r[r];
			vm->r[r] = v;
			break;
		case OP_INR:
		case OP_DCR:
			if (vm->r[r] == CMN_INVALID)
				return CMN_E_INVALID_OPERAND;
			return arith(vm, op == OP_INR ? cmn_add(vm->r[r], CMN_ONE, &vm->r[r])
				: cmn_sub(vm->r[r], CMN_ONE, &vm->r[r]));
		case OP_TST:
			v = vm->r[r];
			if (v == CMN_INVALID)
				return CMN_E_INVALID_OPERAND;
			vm->f &= (uint8_t)~(F_Z | F_P | F_N);
			vm->f |= v < 0 ? F_N : v > 0 ? F_P : F_Z;
			break;
		default:
			return step_pq(vm, op, r);
	}
	return CMN_CONTINUE;
}

int cmn_run(CMN_VM *vm)
{
	int s;

	do
		s = cmn_step(vm);
	while (s == CMN_CONTINUE);
	return s;
}

static const char *const messages[] = {
	"continue",
	"halt",
	"bad byte code file",
	"out of memory",
	"program counter out of range",
	"bad register",
	"register stack overflow",
	"register stack underflow",
	"subroutine nesting too deep",
	"return without subroutine",
	"division by zero",
	"invalid operand (after overflow)",
	"data index out of range",
	"string offset out of range",
	"undefined function",
	"bad format in string",
	"input/output error",
	"unknown operation in string",
	"abort",
	"cannot open data file",
	"cannot open log file",
	"unknown device in string",
	"device not available",
	"bad tag in string",
	"shared area full",
	"yield",
	"program too large for a job"
};

const char *cmn_error(int status)
{
	if (status < 0 || status >= (int)(sizeof(messages) / sizeof(messages[0])))
		return "unknown error";
	return messages[status];
}
