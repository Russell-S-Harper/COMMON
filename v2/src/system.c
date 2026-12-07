/*
	Standard system functions, called with EXT(Sn, string).

	Strings are read only. A function's string mixes text with register
	references: the escape character (written \e in source), optional
	modifiers, a letter, and a register digit:

		\e [,] [width] [.places] letter digit

	Each function is also called with vm == 0 to check a string without
	running it; the compiler does this for every EXT of a system function.

	Every function's string starts with an operation name, then a space
	and the rest of the string.

	S0	input: reads one line, and sets each register in order from the
		numbers on it, which are separated by spaces, tabs or commas.
		Clears O and U on success; sets U at end of input, or O if the
		line does not hold exactly one valid number per reference.
		Registers are only changed on success.

		CON [prompt] \eDn ...	from the console; the text before the
					first reference is a prompt, then only
					\eDn references separated by spaces
		DAT \eDn ...		from the data file, opened on first use
					(common.dat, or set by the host)

	S1	output: the text, replacing register references:

		\e[,][width][.places]Dn  Rn in decimal: places 0-3 (default 3,
			rounded half to even), ',' between thousands, right
			aligned in width; an invalid value prints as '?'
		\e[width]Cn  the character with Unicode code point int(Rn),
			in UTF-8, right aligned in width. Control characters
			other than tab, newline and carriage return, surrogates,
			values out of range and invalid values print as U+FFFD,
			so a program cannot send terminal control sequences.

		CON text		to the console
		LOG text		one entry in the log file, opened on first
					use for appending (common.log, or set by
					the host): a UTC timestamp, a space, the
					text, and a newline. The text must not hold
					a newline or carriage return, and \eC gives
					U+FFFD for them, so an entry is one line.

	S2	math: an operation name, then \eRn references separated by
		spaces; the first is the result. Clears O and U, or sets O and
		stores the invalid value if there is no result.

		SQRT \eRr \eRa		square root, rounded to nearest; O if Ra < 0
		INT[.p] \eRr \eRa	round toward zero to p places (default 0)
		FLOOR[.p] \eRr \eRa	round toward minus infinity
		CEIL[.p] \eRr \eRa	round toward plus infinity
		ROUND[.p] \eRr \eRa	round to nearest, halfway cases to even
		FRAC \eRr \eRa		fractional part, Ra - INT(Ra)

	S3	data cells: an operation name, then three \eRn references.
		Indices and counts are int() of the register. A range must lie
		inside the data, or it is a run-time error; a count of zero
		does nothing.

		COPY \eRt \eRf \eRn	copy Rn cells from index Rf to index Rt;
					overlapping ranges are copied correctly
		FILL \eRt \eRv \eRn	set Rn cells from index Rt to Rv
		SUM \eRr \eRf \eRn	Rr <- sum of Rn cells from index Rf;
					clears O and U, or sets O and stores the
					invalid value on overflow; an invalid cell
					is a run-time error

		COPY and FILL leave the flags unchanged.

	S9	control:

		ABORT [message]		stop the program with CMN_ABORT; the
					message follows the rules for S1 and is
					left in vm->message for the host to print
					with cmn_print
*/

#include <stdio.h>
#include <string.h>
#ifndef CMN_NO_CLOCK
#include <time.h>
#endif
#include "number.h"
#include "vm.h"
#include "system.h"

#define INPUT_LINE	128
#define TIMESTAMP_LEN	21	/* 2026-12-07T21:15:04Z plus terminator */

static const char *log_name = "common.log", *data_name = "common.dat";
static FILE *log_file, *data_file;

void cmn_files(const char *log, const char *data)
{
	if (log)
		log_name = log;
	if (data)
		data_name = data;
}

void cmn_close_files(void)
{
	if (log_file)
		fclose(log_file);
	if (data_file)
		fclose(data_file);
	log_file = data_file = 0;
}

/* If s starts with the operation name, followed by the end or a space,
   return what follows the space, else 0 */
static const char *command(const char *s, const char *name)
{
	size_t len = strlen(name);

	if (strncmp(s, name, len) || (s[len] && s[len] != ' '))
		return 0;
	return s[len] ? s + len + 1 : s + len;
}

int cmn_reference(const char **sp, CMN_REF *ref)
{
	const char *s = *sp + 1;

	ref->comma = 0;
	ref->width = 0;
	ref->places = CMN_NO_PLACES;
	if (*s == ',') {
		ref->comma = 1;
		++s;
	}
	while (*s >= '0' && *s <= '9') {
		if (ref->width >= 10)
			return CMN_E_BAD_FORMAT;
		ref->width = (uint8_t)(ref->width * 10 + (*s++ - '0'));
	}
	if (*s == '.') {
		if (s[1] < '0' || s[1] > '3')
			return CMN_E_BAD_FORMAT;
		ref->places = (uint8_t)(s[1] - '0');
		s += 2;
	}
	if (*s < 'A' || *s > 'Z' || s[1] < '0' || s[1] > '9')
		return CMN_E_BAD_FORMAT;
	ref->letter = (uint8_t)*s;
	ref->reg = (uint8_t)(s[1] - '0');
	*sp = s + 2;
	return CMN_CONTINUE;
}

/* A plain reference with the given letter and no modifiers */
static int plain(const char **s, uint8_t letter, uint8_t *reg)
{
	CMN_REF ref;
	int st;

	if (**s != CMN_ESCAPE)
		return CMN_E_BAD_FORMAT;
	if ((st = cmn_reference(s, &ref)) != 0)
		return st;
	if (ref.letter != letter || ref.comma || ref.width || ref.places != CMN_NO_PLACES)
		return CMN_E_BAD_FORMAT;
	*reg = ref.reg;
	return CMN_CONTINUE;
}

static void clear_flags(CMN_VM *vm)
{
	vm->f &= (uint8_t)~(F_O | F_U);
}

static int separator(char c)
{
	return c == ' ' || c == '\t' || c == ',';
}

/* Read one line of numbers from the console, or from the data file */
static int read_numbers(CMN_VM *vm, const char *s, int data)
{
	char line[INPUT_LINE];
	uint8_t regs[CMN_REGISTERS];
	int32_t values[CMN_REGISTERS];
	const char *prompt = s, *p;
	int n = 0, i, st, c;
	size_t len;
	FILE *in = stdin;

	/* only the console has a prompt */
	if (!data)
		while (*s && *s != CMN_ESCAPE)
			++s;
	len = (size_t)(s - prompt);
	while (*s) {
		if (*s == ' ') {
			++s;
			continue;
		}
		if (n == CMN_REGISTERS)
			return CMN_E_BAD_FORMAT;
		if ((st = plain(&s, 'D', &regs[n++])) != 0)
			return st;
	}
	if (!n)
		return CMN_E_BAD_FORMAT;
	if (!vm)
		return CMN_CONTINUE;

	if (data) {
		if (!data_file && !(data_file = fopen(data_name, "r")))
			return CMN_E_DATA_FILE;
		in = data_file;
	} else if ((len && fwrite(prompt, 1, len, stdout) != len) || fflush(stdout) == EOF) {
		return CMN_E_IO;
	}
	clear_flags(vm);
	if (!fgets(line, sizeof(line), in)) {
		if (ferror(in))
			return CMN_E_IO;
		vm->f |= F_U;
		return CMN_CONTINUE;
	}
	if (!strchr(line, '\n') && !feof(in)) {
		/* too long: discard the rest of the line */
		while ((c = getc(in)) != EOF && c != '\n')
			;
		vm->f |= F_O;
		return CMN_CONTINUE;
	}

	p = line;
	for (i = 0; i < n; ++i) {
		while (separator(*p))
			++p;
		if (cmn_parse(&p, &values[i]) != NUM_OK
				|| !(separator(*p) || *p == '\r' || *p == '\n' || !*p)) {
			vm->f |= F_O;
			return CMN_CONTINUE;
		}
	}
	while (separator(*p) || *p == '\r' || *p == '\n')
		++p;
	if (*p) {
		vm->f |= F_O;
		return CMN_CONTINUE;
	}
	for (i = 0; i < n; ++i)
		vm->r[regs[i]] = values[i];
	return CMN_CONTINUE;
}

static int input(CMN_VM *vm, const char *s)
{
	const char *p;

	if ((p = command(s, "CON")) != 0)
		return read_numbers(vm, p, 0);
	if ((p = command(s, "DAT")) != 0)
		return read_numbers(vm, p, 1);
	return CMN_E_BAD_OPERATION;
}

/* Encode the character for v (code point int(v)) in UTF-8, return its
   length; with one_line, newline and carriage return are replaced too */
static size_t utf8(int32_t v, char *buf, int one_line)
{
	uint32_t c = 0xFFFDUL;

	if (v != CMN_INVALID && v >= 0) {
		c = (uint32_t)(v / CMN_SCALE);
		if (!(c == '\t' || (!one_line && (c == '\n' || c == '\r')) || (c >= 0x20 && c < 0x7F)
				|| (c >= 0xA0 && c < 0xD800UL) || (c >= 0xE000UL && c <= 0x10FFFFUL)))
			c = 0xFFFDUL;
	}
	if (c < 0x80) {
		buf[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		buf[0] = (char)(0xC0 | (c >> 6));
		buf[1] = (char)(0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000UL) {
		buf[0] = (char)(0xE0 | (c >> 12));
		buf[1] = (char)(0x80 | ((c >> 6) & 0x3F));
		buf[2] = (char)(0x80 | (c & 0x3F));
		return 3;
	}
	buf[0] = (char)(0xF0 | (c >> 18));
	buf[1] = (char)(0x80 | ((c >> 12) & 0x3F));
	buf[2] = (char)(0x80 | ((c >> 6) & 0x3F));
	buf[3] = (char)(0x80 | (c & 0x3F));
	return 4;
}

static int pad(size_t len, uint8_t width, FILE *f)
{
	for (; len < width; ++len)
		if (putc(' ', f) == EOF)
			return CMN_E_IO;
	return CMN_CONTINUE;
}

/* Print, or with vm == 0 only check; with one_line, the text must not
   hold a newline or carriage return */
static int print(CMN_VM *vm, const char *s, FILE *f, int one_line)
{
	char buf[CMN_FORMAT_LEN];
	CMN_REF ref;
	size_t len;
	int st;

	while (*s) {
		if (*s != CMN_ESCAPE) {
			if (one_line && (*s == '\n' || *s == '\r'))
				return CMN_E_BAD_FORMAT;
			if (vm && putc(*s, f) == EOF)
				return CMN_E_IO;
			++s;
			continue;
		}
		if ((st = cmn_reference(&s, &ref)) != 0)
			return st;
		if (ref.letter == 'C') {
			if (ref.comma || ref.places != CMN_NO_PLACES)
				return CMN_E_BAD_FORMAT;
			if (!vm)
				continue;
			len = utf8(vm->r[ref.reg], buf, one_line);
			/* one character, however many bytes */
			if ((st = pad(1, ref.width, f)) != 0)
				return st;
			if (fwrite(buf, 1, len, f) != len)
				return CMN_E_IO;
			continue;
		}
		if (ref.letter != 'D')
			return CMN_E_BAD_FORMAT;
		if (!vm)
			continue;
		cmn_format_places(vm->r[ref.reg], ref.places == CMN_NO_PLACES ? 3 : ref.places,
			ref.comma, buf);
		if ((st = pad(strlen(buf), ref.width, f)) != 0)
			return st;
		if (fputs(buf, f) == EOF)
			return CMN_E_IO;
	}
	return CMN_CONTINUE;
}

int cmn_print(CMN_VM *vm, const char *s, FILE *f)
{
	return print(vm, s, f, 0);
}

/* The current time in UTC, ISO 8601, to the second; all zeroes if the
   time is not known, or if built with CMN_NO_CLOCK for targets without a
   clock */
static void timestamp(char *buf)
{
#ifndef CMN_NO_CLOCK
	time_t t = time(0);
	struct tm *tm = t == (time_t)-1 ? 0 : gmtime(&t);

	if (tm && strftime(buf, TIMESTAMP_LEN, "%Y-%m-%dT%H:%M:%SZ", tm) == TIMESTAMP_LEN - 1)
		return;
#endif
	strcpy(buf, "0000-00-00T00:00:00Z");
}

static int output(CMN_VM *vm, const char *s)
{
	char stamp[TIMESTAMP_LEN];
	const char *p;
	int st;

	if ((p = command(s, "CON")) != 0)
		return print(vm, p, stdout, 0);
	if (!(p = command(s, "LOG")))
		return CMN_E_BAD_OPERATION;
	/* check first, so a bad entry writes nothing */
	if ((st = print(0, p, 0, 1)) != 0 || !vm)
		return st;
	if (!log_file && !(log_file = fopen(log_name, "a")))
		return CMN_E_LOG_FILE;
	timestamp(stamp);
	if (fputs(stamp, log_file) == EOF || putc(' ', log_file) == EOF)
		return CMN_E_IO;
	if ((st = print(vm, p, log_file, 1)) != 0)
		return st;
	if (putc('\n', log_file) == EOF || fflush(log_file) == EOF)
		return CMN_E_IO;
	return CMN_CONTINUE;
}

/* Operations named in S2 and S3 strings */
typedef struct {
	const char *name;
	int places;	/* whether .places is allowed */
	int args;	/* number of \eRn references */
	int code;
} OPERATION;

/* Parse "NAME[.p] \eRa \eRb ...", setting *op, *places and regs */
static int operation(const char *s, const OPERATION *table, const OPERATION **op,
	int *places, uint8_t *regs)
{
	const char *name = s;
	size_t len;
	int i, st;

	while (*s >= 'A' && *s <= 'Z')
		++s;
	len = (size_t)(s - name);
	for (*op = table; (*op)->name; ++*op)
		if (strlen((*op)->name) == len && !strncmp((*op)->name, name, len))
			break;
	if (!(*op)->name)
		return CMN_E_BAD_OPERATION;
	*places = 0;
	if (*s == '.') {
		if (!(*op)->places || s[1] < '0' || s[1] > '3')
			return CMN_E_BAD_FORMAT;
		*places = s[1] - '0';
		s += 2;
	}
	for (i = 0; i < (*op)->args; ++i) {
		if (*s++ != ' ')
			return CMN_E_BAD_FORMAT;
		while (*s == ' ')
			++s;
		if ((st = plain(&s, 'R', &regs[i])) != 0)
			return st;
	}
	return *s ? CMN_E_BAD_FORMAT : CMN_CONTINUE;
}

#define OP_SQRT		-1
#define OP_FRAC		-2

static const OPERATION math_operations[] = {
	{"SQRT", 0, 2, OP_SQRT},
	{"FRAC", 0, 2, OP_FRAC},
	{"INT", 1, 2, ROUND_TRUNC},
	{"FLOOR", 1, 2, ROUND_FLOOR},
	{"CEIL", 1, 2, ROUND_CEIL},
	{"ROUND", 1, 2, ROUND_EVEN},
	{0, 0, 0, 0}
};

static int math(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	uint8_t regs[2];
	int places, st;
	int32_t v;

	if ((st = operation(s, math_operations, &op, &places, regs)) != 0 || !vm)
		return st;

	v = vm->r[regs[1]];
	if (v == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	switch (op->code) {
		case OP_SQRT: st = cmn_sqrt(v, &vm->r[regs[0]]); break;
		case OP_FRAC: st = cmn_mod(v, CMN_SCALE, &vm->r[regs[0]]); break;
		default: st = cmn_round(v, places, op->code, &vm->r[regs[0]]); break;
	}
	clear_flags(vm);
	if (st != NUM_OK)
		vm->f |= F_O;
	return CMN_CONTINUE;
}

#define OP_COPY		0
#define OP_FILL		1
#define OP_SUM		2

static const OPERATION data_operations[] = {
	{"COPY", 0, 3, OP_COPY},
	{"FILL", 0, 3, OP_FILL},
	{"SUM", 0, 3, OP_SUM},
	{0, 0, 0, 0}
};

/* Convert a start index and count to a range of cells, which must lie
   inside the data; a count of zero is allowed anywhere up to the end */
static int range(CMN_VM *vm, int32_t start, int32_t count, uint16_t *first, uint16_t *n)
{
	if (start == CMN_INVALID || count == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	start /= CMN_SCALE;
	count /= CMN_SCALE;
	if (start < 0 || count < 0 || start > (int32_t)vm->data_len
			|| count > (int32_t)vm->data_len - start)
		return CMN_E_DATA_RANGE;
	*first = (uint16_t)start;
	*n = (uint16_t)count;
	return CMN_CONTINUE;
}

static int data(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	uint8_t regs[3];
	uint16_t to, from, n, i;
	int places, st;
	int32_t sum, v;

	if ((st = operation(s, data_operations, &op, &places, regs)) != 0 || !vm)
		return st;

	switch (op->code) {
		case OP_COPY:
			if ((st = range(vm, vm->r[regs[0]], vm->r[regs[2]], &to, &n)) != 0
					|| (st = range(vm, vm->r[regs[1]], vm->r[regs[2]], &from, &n)) != 0)
				return st;
			if (n)
				memmove(vm->data + to, vm->data + from, (size_t)n * sizeof(int32_t));
			break;
		case OP_FILL:
			if ((st = range(vm, vm->r[regs[0]], vm->r[regs[2]], &to, &n)) != 0)
				return st;
			v = vm->r[regs[1]];
			for (i = 0; i < n; ++i)
				vm->data[to + i] = v;
			break;
		case OP_SUM:
			if ((st = range(vm, vm->r[regs[1]], vm->r[regs[2]], &from, &n)) != 0)
				return st;
			sum = 0;
			st = NUM_OK;
			for (i = 0; i < n && st == NUM_OK; ++i) {
				v = vm->data[from + i];
				if (v == CMN_INVALID)
					return CMN_E_INVALID_OPERAND;
				st = cmn_add(sum, v, &sum);
			}
			vm->r[regs[0]] = sum;
			clear_flags(vm);
			if (st != NUM_OK)
				vm->f |= F_O;
			break;
	}
	return CMN_CONTINUE;
}

/* S9 control: ABORT, optionally followed by a space and a message */
static int control(CMN_VM *vm, const char *s)
{
	int st;

	if (!(s = command(s, "ABORT")))
		return CMN_E_BAD_OPERATION;
	/* the message follows the rules for S1 output */
	if ((st = cmn_print(0, s, 0)) != 0 || !vm)
		return st;
	vm->message = s;
	return CMN_ABORT;
}

const CMN_FUNCTION cmn_functions[CMN_FUNCTIONS] = {
	input, output, math, data, 0, 0, 0, 0, 0, control
};

void cmn_system(CMN_VM *vm)
{
	memcpy(vm->fn, cmn_functions, sizeof(vm->fn));
}
