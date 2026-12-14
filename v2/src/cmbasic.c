/*
	cmbasic: translate a Commodore BASIC V2 program (as on the Commander
	X16) into COMMON source, for cmnc.

	usage: cmbasic [-o out.cmn] prog.bas

	The source is plain text, one numbered line per line. Each line is
	crunched as BASIC V2 does, replacing keywords wherever they appear
	outside strings, REM and DATA, so a name like TOTAL reads as TO TAL in
	both. Each BASIC line is copied into the output as a comment above the
	code for it.

	Translated: numeric variables (two significant characters) and arrays,
	LET, PRINT (?), INPUT, IF THEN/GOTO, GOTO, GO TO, GOSUB, RETURN, ON
	GOTO/GOSUB, FOR TO STEP, NEXT, DIM, READ, DATA, RESTORE, REM, END,
	STOP; + - * / ^ (POW from the library, but for .5 and whole constants
	from 0 to 32), comparisons, AND,
	OR and NOT on comparisons; SQR, INT, ABS, SGN, RND; SIN, COS, TAN,
	ATN, LOG and EXP through the COMMON library in ../lib, which the
	output includes with INC; CHR$, SPC and TAB in PRINT. The Commander
	X16's graphics statements SCREEN (a constant mode), PSET, LINE, FRAME,
	RECT, OVAL, RING and CHAR (a string literal), through S4, its sound statements
	PSGINIT, PSGFREQ, PSGNOTE, PSGVOL, PSGWAV, PSGPAN, PSGPLAY and
	PSGCHORD (a string literal), through S5, and SLEEP, through S9's TICKS.

	Not translated, by design: string variables (strings are read-only),
	and PEEK, POKE, SYS, USR and WAIT (they reach memory outside the data
	cells). Anything else not listed is an error too, so a translation is
	never partial.

	Numbers are COMMON's: three decimal places, +-2147483.647. A literal
	that loses digits gets a warning. Exit status 0 on success, 1 for
	errors (and then nothing is written).
*/

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "number.h"

#define MAX_TEXT	512	/* a source line */
#define MAX_TOKENS	512
#define MAX_NODES	256	/* expression nodes in a statement */
#define MAX_ARGS	8	/* array dimensions */
#define MAX_FOR		16	/* nested FOR loops */
#define REGISTERS	10
#define NAME		4	/* two characters, '%' for an integer, and the end */

/* Keywords in BASIC V2's order, which decides how text is crunched */
static const char *keywords[] = {
	"END", "FOR", "NEXT", "DATA", "INPUT#", "INPUT", "DIM", "READ", "LET",
	"GOTO", "RUN", "IF", "RESTORE", "GOSUB", "RETURN", "REM", "STOP", "ON",
	"WAIT", "LOAD", "SAVE", "VERIFY", "DEF", "POKE", "PRINT#", "PRINT",
	"CONT", "LIST", "CLR", "CMD", "SYS", "OPEN", "CLOSE", "GET", "NEW",
	"TAB(", "TO", "FN", "SPC(", "THEN", "NOT", "STEP", "+", "-", "*", "/",
	"^", "AND", "OR", ">", "=", "<", "SGN", "INT", "ABS", "USR", "FRE",
	"POS", "SQR", "RND", "LOG", "EXP", "COS", "SIN", "TAN", "ATN", "PEEK",
	"LEN", "STR$", "VAL", "ASC", "CHR$", "LEFT$", "RIGHT$", "MID$", "GO",
	/* the Commander X16's graphics and sound statements, crunched after
	   BASIC V2's as the X16 does; its other keywords are left out */
	"SCREEN", "PSET", "LINE", "FRAME", "RECT", "CHAR", "OVAL", "RING",
	"PSGINIT", "PSGFREQ", "PSGNOTE", "PSGVOL", "PSGWAV", "PSGPAN", "PSGPLAY",
	"PSGCHORD", "SLEEP"
};
#define KEYWORDS	((int)(sizeof(keywords) / sizeof(keywords[0])))

/* Tokens: characters below 256, keywords from 256 */
enum {
	K_END = 256, K_FOR, K_NEXT, K_DATA, K_INPUTN, K_INPUT, K_DIM, K_READ,
	K_LET, K_GOTO, K_RUN, K_IF, K_RESTORE, K_GOSUB, K_RETURN, K_REM,
	K_STOP, K_ON, K_WAIT, K_LOAD, K_SAVE, K_VERIFY, K_DEF, K_POKE,
	K_PRINTN, K_PRINT, K_CONT, K_LIST, K_CLR, K_CMD, K_SYS, K_OPEN,
	K_CLOSE, K_GET, K_NEW, K_TAB, K_TO, K_FN, K_SPC, K_THEN, K_NOT,
	K_STEP, K_PLUS, K_MINUS, K_MUL, K_DIV, K_POW, K_AND, K_OR, K_GT,
	K_EQ, K_LT, K_SGN, K_INT, K_ABS, K_USR, K_FRE, K_POS, K_SQR, K_RND,
	K_LOG, K_EXP, K_COS, K_SIN, K_TAN, K_ATN, K_PEEK, K_LEN, K_STR,
	K_VAL, K_ASC, K_CHR, K_LEFT, K_RIGHT, K_MID, K_GO,
	K_SCREEN, K_PSET, K_LINE, K_FRAME, K_RECT, K_CHAR, K_OVAL, K_RING,
	K_PSGINIT, K_PSGFREQ, K_PSGNOTE, K_PSGVOL, K_PSGWAV, K_PSGPAN, K_PSGPLAY,
	K_PSGCHORD, K_SLEEP,
	T_END = -1
};

typedef struct {
	uint32_t number;
	int source_line;
	char *text;
	int *tokens;
	int count;
} LINE;

/* Expression nodes */
enum { N_NUM, N_VAR, N_ARR, N_NEG, N_NOT, N_BNOT, N_BIN, N_FN, N_CALL, N_PARAM };
enum { O_ADD, O_SUB, O_MUL, O_DIV, O_POW, O_AND, O_OR, O_EQ, O_NE, O_LT, O_GT, O_LE, O_GE };

typedef struct NODE {
	int kind, op;
	int reg;		/* N_CALL: the register holding its argument */
	int32_t value;
	char name[NAME];
	int nargs;
	struct NODE *a, *b, *args[MAX_ARGS];
} NODE;

/* DEF FNname(param)=body: the body's tokens are in lines[line] */
typedef struct {
	char name[NAME], param[NAME];
	int line, start, end;
} FUNCTION;

/*
	The calls being expanded, innermost last. A parameter is found here by
	name from the innermost call out, so a function called from another
	sees its caller's parameter, as in BASIC V2, which sets the variable
	itself while the call lasts.
*/
#define MAX_CALLS	8
typedef struct {
	const FUNCTION *f;
	struct NODE *call;
} BINDING;

typedef struct {
	char name[NAME];
	int dims, size[MAX_ARGS];	/* largest subscript of each dimension */
	int declared;
} ARRAY;

typedef struct {
	char name[NAME];
	int id, step_kind;		/* 0 constant, 1 in a cell */
	int32_t step;
	int limit_const;
	int32_t limit;
} FOR_LOOP;

static const char *source;
static LINE *lines;
static int nlines, errors, warnings;
static int current;		/* index of the line being translated */
static jmp_buf bail;

static int *tok, ntok, pos;	/* the statement being parsed */
static NODE nodes[MAX_NODES];
static int nnodes;

static char **scalars;
static int nscalars;
static ARRAY *arrays;
static int narrays;
static int32_t *data;
static int ndata;
static FUNCTION *functions;
static int nfunctions;
static BINDING bindings[MAX_CALLS];
static int nbindings;
static FOR_LOOP loops[MAX_FOR];
#define MAX_FOR_IDS	1024
static char limit_cell[MAX_FOR_IDS + 1], step_cell[MAX_FOR_IDS + 1];
static int nloops, for_ids, labels;
static int used_read, used_badsub, used_shrbad, used_illegal, used_psg, used_sleep, used_oval;
static int used_ring;
/* PSGPLAY strings, as cells (see play_statement), one string after another */
static int32_t *play;
static int nplay, play_strings;

/* The library file for each of LOG, EXP, COS, SIN, TAN and ATN, and
   whether it is needed */
static const char *const library[] = {"log", "exp", "sin", "sin", "sin", "atn"};
static int used_library[6], used_power;
static char *out;
static size_t out_len, out_cap;

/* Messages */

static void message(const char *kind, const char *fmt, va_list ap)
{
	if (current >= 0 && current < nlines)
		fprintf(stderr, "%s:%d: line %lu: %s", source, lines[current].source_line,
			(unsigned long)lines[current].number, kind);
	else
		fprintf(stderr, "%s: %s", source, kind);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
}

/* An error ends the translation of the current line */
static void fail(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	message("", fmt, ap);
	va_end(ap);
	++errors;
	longjmp(bail, 1);
}

static void warn(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	message("warning: ", fmt, ap);
	va_end(ap);
	++warnings;
}

static void *must(void *p)
{
	if (!p) {
		fprintf(stderr, "cmbasic: out of memory\n");
		exit(1);
	}
	return p;
}

/* Output */

static void emit_text(const char *s)
{
	size_t len = strlen(s);

	if (out_len + len + 1 > out_cap) {
		out_cap = (out_len + len + 1) * 2;
		out = (char *)must(realloc(out, out_cap));
	}
	memcpy(out + out_len, s, len + 1);
	out_len += len;
}

static void emit(const char *fmt, ...)
{
	char buf[MAX_TEXT * 2];
	va_list ap;

	va_start(ap, fmt);
	vsprintf(buf, fmt, ap);
	va_end(ap);
	emit_text(buf);
}

static int new_label(void)
{
	return ++labels;
}

static void place(int label)
{
	emit("_%d\n", label);
}

static const char *number_text(int32_t v)
{
	static char buf[CMN_FORMAT_LEN];

	cmn_format(v, buf);
	return buf;
}

/* Append s to a COMMON string literal being built in buf */
static void quote(char *buf, size_t cap, const char *s, size_t n)
{
	size_t len = strlen(buf);

	for (; n; --n, ++s) {
		if (len + 3 >= cap)
			fail("text too long");
		if (*s == '\'' || *s == '\\')
			buf[len++] = '\\';
		buf[len++] = *s;
	}
	buf[len] = '\0';
}

/* Crunching */

static int upper(int c)
{
	return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* Replace keywords with tokens outside strings, REM and DATA, then drop
   spaces outside strings, as BASIC V2 does */
static int crunch(const char *s, int *t)
{
	int n = 0, quoted = 0, raw = 0, k, len, i;

	while (*s) {
		if (n >= MAX_TOKENS - 1)
			return -1;
		if (*s == '"')
			quoted = !quoted;
		if (quoted || raw == 2 || (raw == 1 && *s != ':')) {
			t[n++] = (unsigned char)*s++;
			continue;
		}
		if (raw == 1)
			raw = 0;
		if (*s == ' ') {
			++s;
			continue;
		}
		if (*s == '?') {
			t[n++] = K_PRINT;
			++s;
			continue;
		}
		if ((*s >= '0' && *s <= '9') || *s == ':' || *s == ';') {
			t[n++] = (unsigned char)*s++;
			continue;
		}
		for (k = 0; k < KEYWORDS; ++k) {
			len = (int)strlen(keywords[k]);
			for (i = 0; i < len && upper((unsigned char)s[i]) == keywords[k][i]; ++i)
				;
			if (i == len)
				break;
		}
		if (k < KEYWORDS) {
			t[n++] = 256 + k;
			s += strlen(keywords[k]);
			if (256 + k == K_REM)
				raw = 2;
			else if (256 + k == K_DATA)
				raw = 1;
			continue;
		}
		t[n++] = upper((unsigned char)*s++);
	}
	t[n] = T_END;
	return n;
}

/* Parsing helpers */

static int peek(void)
{
	return pos < ntok ? tok[pos] : T_END;
}

static int accept(int t)
{
	if (peek() != t)
		return 0;
	++pos;
	return 1;
}

static const char *token_name(int t)
{
	/* two, used in turn, so that one message can name two tokens */
	static char bufs[2][4];
	static int which;
	char *buf;

	if (t == T_END)
		return "end of line";
	if (t >= 256)
		return keywords[t - 256];
	buf = bufs[which ^= 1];
	buf[0] = '\'';
	buf[1] = (char)t;
	buf[2] = '\'';
	buf[3] = '\0';
	return buf;
}

static void expect(int t)
{
	if (!accept(t))
		fail("expected %s, found %s", token_name(t), token_name(peek()));
}

static int end_of_statement(void)
{
	return peek() == ':' || peek() == T_END;
}

static int is_letter(int c)
{
	return c >= 'A' && c <= 'Z';
}

static int is_digit(int c)
{
	return c >= '0' && c <= '9';
}

/* A line number after GOTO, GOSUB, THEN, ON ... GOTO */
static uint32_t line_number(void)
{
	uint32_t n = 0;
	int i;

	if (!is_digit(peek()))
		fail("expected a line number, found %s", token_name(peek()));
	while (is_digit(peek())) {
		n = n * 10 + (uint32_t)(tok[pos++] - '0');
		if (n > 63999)
			fail("line number out of range");
	}
	for (i = 0; i < nlines; ++i)
		if (lines[i].number == n)
			return n;
	fail("line %lu does not exist", (unsigned long)n);
	return 0;
}

/*
	A numeric literal: digits, '.', and an exponent (E, a sign, digits);
	or X16 BASIC's $hex and %binary. Converted exactly, then rounded to
	three places, with a warning if digits are lost.
*/
static int32_t literal(void)
{
	char digits[48], text[64], written[48];
	const char *p;
	int n = 0, point = -1, exp = 0, esign = 1, lost = 0, nonzero = 0, i, at, st, start = pos;
	int32_t v;

	if (peek() == '$' || peek() == '%') {
		text[0] = (char)tok[pos++];
		for (i = 1; i < 40 && (is_digit(peek()) || is_letter(peek()) || peek() == '.'); ++i)
			text[i] = (char)tok[pos++];
		text[i] = '\0';
		p = text;
		if ((st = cmn_parse(&p, &v)) != NUM_OK || *p)
			fail(st == NUM_OVERFLOW ? "number %s is too large" : "bad number %s", text);
		return v;
	}
	while (is_digit(peek()) || (peek() == '.' && point < 0)) {
		if (peek() == '.') {
			point = n;
			++pos;
			continue;
		}
		if (n < 40)
			digits[n++] = (char)tok[pos];
		else if (point < 0)
			fail("number too large");
		++pos;
	}
	if (point < 0)
		point = n;
	if (peek() == 'E') {
		++pos;
		if (accept(K_MINUS) || accept('-'))
			esign = -1;
		else if (!accept(K_PLUS))
			accept('+');
		while (is_digit(peek())) {
			exp = exp * 10 + (tok[pos++] - '0');
			if (exp > 99)
				fail("exponent out of range");
		}
		exp *= esign;
	}
	for (i = 0; i < n; ++i)
		nonzero |= digits[i] != '0';
	/* drop leading zeros */
	while (n && digits[0] == '0' && point > 0) {
		memmove(digits, digits + 1, (size_t)--n);
		--point;
	}
	point += exp;
	if (!nonzero)
		return 0;
	if (point > 9)
		fail("number too large for COMMON (at most 2147483.647)");
	/* the digits as int.frac, with three fraction digits */
	at = 0;
	text[at++] = '0';
	for (i = 0; i < point; ++i)
		text[at++] = i < n ? digits[i] : '0';
	text[at++] = '.';
	for (i = point; i < point + 4; ++i)
		text[at++] = i >= 0 && i < n ? digits[i] : '0';
	text[at] = '\0';
	for (i = point + 3; i < n; ++i)
		if (i >= 0 && digits[i] != '0')
			lost = 1;
	p = text;
	if ((st = cmn_parse(&p, &v)) != NUM_OK)
		fail("number too large for COMMON (at most 2147483.647)");
	if (lost || !v) {
		for (i = 0; start + i < pos && i < 40; ++i)
			written[i] = tok[start + i] == K_MINUS ? '-' : tok[start + i] == K_PLUS ? '+'
				: (char)tok[start + i];
		written[i] = '\0';
		warn("%s rounds to %s", written, number_text(v));
	}
	return v;
}

/* Variables */

static void variable_name(char *name)
{
	int c = peek();

	if (!is_letter(c))
		fail("expected a variable, found %s", token_name(c));
	name[0] = (char)tok[pos++];
	name[1] = '\0';
	name[2] = '\0';
	while (is_letter(peek()) || is_digit(peek())) {
		if (!name[1])
			name[1] = (char)peek();
		++pos;
	}
	if (peek() == '$')
		fail("string variables (%s$) are not supported: COMMON's strings are read-only", name);
	if (accept('%'))
		strcat(name, "%");
	if (!strcmp(name, "TI"))
		fail("the system variable TI is not supported");
}

/* Whether a variable or array name is an integer one, like A% */
static int integer(const char *name)
{
	return name[strlen(name) - 1] == '%';
}

/*
	The cell label of a scalar or an array: V_ and A_, or I_ and J_ for
	integer ones, since a label can't hold '%'. Four buffers, so that one
	message can use several.
*/
static const char *cell_label(int array, const char *name)
{
	static char buf[4][8];
	static int k;
	char *b = buf[k++ & 3];
	int n = (int)strlen(name), whole = integer(name);

	sprintf(b, "%s_%.*s", array ? (whole ? "J" : "A") : (whole ? "I" : "V"), n - whole, name);
	return b;
}

static void use_scalar(const char *name)
{
	int i;

	for (i = 0; i < nscalars; ++i)
		if (!strcmp(scalars[i], name))
			return;
	scalars = (char **)must(realloc(scalars, (size_t)(nscalars + 1) * sizeof(char *)));
	scalars[nscalars] = (char *)must(malloc(NAME));
	strcpy(scalars[nscalars++], name);
}

static ARRAY *find_array(const char *name)
{
	int i;

	for (i = 0; i < narrays; ++i)
		if (!strcmp(arrays[i].name, name))
			return &arrays[i];
	return 0;
}

static ARRAY *add_array(const char *name, int dims)
{
	ARRAY *a;

	arrays = (ARRAY *)must(realloc(arrays, (size_t)(narrays + 1) * sizeof(ARRAY)));
	a = &arrays[narrays++];
	memset(a, 0, sizeof(*a));
	strcpy(a->name, name);
	a->dims = dims;
	return a;
}

static int32_t array_cells(const ARRAY *a)
{
	int32_t n = 1;
	int i;

	for (i = 0; i < a->dims; ++i)
		n *= a->size[i] + 1;
	return n;
}

/* Expressions */

static NODE *node(int kind)
{
	NODE *n;

	if (nnodes == MAX_NODES)
		fail("statement too complex");
	n = &nodes[nnodes++];
	memset(n, 0, sizeof(*n));
	n->kind = kind;
	return n;
}

static NODE *binary(int op, NODE *a, NODE *b)
{
	NODE *n = node(N_BIN);

	n->op = op;
	n->a = a;
	n->b = b;
	return n;
}

static NODE *expression(void);

static NODE *call(void);

static NODE *primary(void)
{
	NODE *n;
	int t = peek(), fn, i;

	if (is_digit(t) || t == '.' || t == '$' || t == '%') {
		n = node(N_NUM);
		n->value = literal();
		return n;
	}
	if (t == '(') {
		++pos;
		n = expression();
		expect(')');
		return n;
	}
	/* pi, written in UTF-8 */
	if (t == 0xCF && pos + 1 < ntok && tok[pos + 1] == 0x80) {
		pos += 2;
		n = node(N_NUM);
		n->value = 3142;	/* 3.14159265 to three places */
		return n;
	}
	if (t == '"')
		fail("strings in expressions are not supported: COMMON's strings are read-only");
	if (t == K_SQR || t == K_INT || t == K_ABS || t == K_SGN || t == K_RND
			|| (t >= K_LOG && t <= K_ATN)) {
		fn = t;
		++pos;
		expect('(');
		n = node(N_FN);
		n->op = fn;
		n->a = expression();
		expect(')');
		return n;
	}
	if (t == K_PEEK || t == K_USR)
		fail("%s is not supported: it reaches memory outside the data cells", token_name(t));
	if (t == K_FN) {
		++pos;
		return call();
	}
	if (t >= K_SGN || t == K_TAB || t == K_SPC)
		fail("%s is not supported here", token_name(t));
	if (is_letter(t)) {
		n = node(N_VAR);
		variable_name(n->name);
		if (peek() != '(')
			for (i = nbindings - 1; i >= 0; --i)
				if (!strcmp(bindings[i].f->param, n->name)) {
					n->kind = N_PARAM;
					n->a = bindings[i].call;
					return n;
				}
		if (accept('(')) {
			n->kind = N_ARR;
			do {
				if (n->nargs == MAX_ARGS)
					fail("too many subscripts");
				n->args[n->nargs++] = expression();
			} while (accept(','));
			expect(')');
		}
		return n;
	}
	fail("expected a number, variable or '(', found %s", token_name(t));
	return 0;
}

static FUNCTION *find_function(const char *name)
{
	int i;

	for (i = 0; i < nfunctions; ++i)
		if (!strcmp(functions[i].name, name))
			return &functions[i];
	return 0;
}

/*
	FNname(argument), after FN: the body is parsed again for each call,
	with its parameter bound to the argument, which is worked out once
	into a register (see value).
*/
static NODE *call(void)
{
	char name[NAME];
	const FUNCTION *f;
	NODE *n;
	int *saved_tok, saved_ntok, saved_pos, i;

	variable_name(name);
	if (!(f = find_function(name)))
		fail("FN%s is not defined", name);
	for (i = 0; i < nbindings; ++i)
		if (bindings[i].f == f)
			fail("FN%s calls itself", name);
	if (nbindings == MAX_CALLS)
		fail("FN calls nested too deeply");
	expect('(');
	n = node(N_CALL);
	n->a = expression();
	expect(')');
	saved_tok = tok;
	saved_ntok = ntok;
	saved_pos = pos;
	tok = lines[f->line].tokens;
	ntok = f->end;
	pos = f->start;
	bindings[nbindings].f = f;
	bindings[nbindings++].call = n;
	n->b = expression();
	if (pos != ntok)
		fail("expected the end of DEF FN%s, found %s", name, token_name(peek()));
	--nbindings;
	tok = saved_tok;
	ntok = saved_ntok;
	pos = saved_pos;
	return n;
}

/* The right operand of ^: a primary, possibly negated */
static NODE *power(void)
{
	NODE *n = primary(), *e, *n2;
	int negative;

	while (accept(K_POW)) {
		negative = 0;
		while (peek() == K_MINUS || peek() == K_PLUS)
			negative ^= tok[pos++] == K_MINUS;
		e = primary();
		if (negative) {
			if (e->kind == N_NUM) {
				e->value = -e->value;
			} else {
				n2 = node(N_NUM);
				n2->value = 0;
				e = binary(O_SUB, n2, e);
			}
		}
		n = binary(O_POW, n, e);
	}
	return n;
}

static NODE *unary(void)
{
	NODE *n;

	if (accept(K_MINUS)) {
		n = unary();
		if (n->kind == N_NUM) {
			n->value = -n->value;
			return n;
		}
		{
			NODE *m = node(N_NEG);
			m->a = n;
			return m;
		}
	}
	if (accept(K_PLUS))
		return unary();
	return power();
}

static NODE *product(void)
{
	NODE *n = unary();

	for (;;) {
		if (accept(K_MUL))
			n = binary(O_MUL, n, unary());
		else if (accept(K_DIV))
			n = binary(O_DIV, n, unary());
		else
			return n;
	}
}

static NODE *sum(void)
{
	NODE *n = product();

	for (;;) {
		if (accept(K_PLUS))
			n = binary(O_ADD, n, product());
		else if (accept(K_MINUS))
			n = binary(O_SUB, n, product());
		else
			return n;
	}
}

static NODE *relation(void)
{
	NODE *n = sum();
	int lt, gt, eq, op;

	for (;;) {
		lt = gt = eq = 0;
		while (peek() == K_LT || peek() == K_GT || peek() == K_EQ) {
			if (peek() == K_LT)
				++lt;
			else if (peek() == K_GT)
				++gt;
			else
				++eq;
			++pos;
		}
		if (lt + gt + eq == 0)
			return n;
		if (lt > 1 || gt > 1 || eq > 1)
			fail("bad comparison");
		op = lt && gt ? O_NE : lt && eq ? O_LE : gt && eq ? O_GE : lt ? O_LT : gt ? O_GT : O_EQ;
		n = binary(op, n, sum());
	}
}

/* AND, OR and NOT are bitwise in BASIC V2; on comparisons (true is -1,
   false 0) that is the same as logical, so only those are accepted */
static int boolean(const NODE *n)
{
	return n->kind == N_NOT || (n->kind == N_BIN && n->op >= O_AND);
}

static NODE *negation(void)
{
	NODE *n;

	if (accept(K_NOT)) {
		n = node(N_NOT);
		n->a = negation();
		/* bitwise on a number: NOT x is -1 - INT(x), so NOT 1 is -2 */
		if (!boolean(n->a))
			n->kind = N_BNOT;
		return n;
	}
	return relation();
}

static NODE *conjunction(void)
{
	NODE *n = negation(), *b;

	while (accept(K_AND)) {
		b = negation();
		if (!boolean(n) || !boolean(b))
			fail("AND works only on comparisons here (it is bitwise on numbers in BASIC V2)");
		n = binary(O_AND, n, b);
	}
	return n;
}

static NODE *expression(void)
{
	NODE *n = conjunction(), *b;

	while (accept(K_OR)) {
		b = conjunction();
		if (!boolean(n) || !boolean(b))
			fail("OR works only on comparisons here (it is bitwise on numbers in BASIC V2)");
		n = binary(O_OR, n, b);
	}
	return n;
}

/* Code generation: a value goes to register d, using d and above */

static void check_register(int d)
{
	if (d >= REGISTERS)
		fail("expression too complex for 10 registers");
}

static void value(const NODE *n, int d);
static void condition(const NODE *n, int d, const char *label, int sense);

/* The name of an internal label */
static const char *label_name(int label, char *buf)
{
	sprintf(buf, "_%d", label);
	return buf;
}

/*
	Check the subscript in register r, from 0 to largest. A subscript that
	is multiplied must first be made whole (FLOOR); the last one is added
	to a whole number, and LDI and SVI truncate the sum, so it is checked
	as it is: 0 to just below largest + 1, which gives the same elements
	and errors, without a system call.
*/
static void bad_subscript_check(int r, int largest, int last)
{
	check_register(r + 1);
	used_badsub = 1;
	if (!last)
		emit("\tEXT(S2, 'FLOOR \\eR%d \\eR%d')\n", r, r);
	emit("\tTST(R%d)\n\tBRN(_BADSUB)\n", r);
	emit("\tSET(R%d, %d)\n\tCMR(R%d, R%d)\n\tBRG(_BADSUB)\n", r + 1,
		last ? largest + 1 : largest, r, r + 1);
	if (last)
		emit("\tBRE(_BADSUB)\n");
}

/*
	Make register r a 16-bit integer as BASIC V2 does for A% and NOT:
	INT(), from -32768 to 32767, or ?ILLEGAL QUANTITY ERROR. Uses the
	register free.
*/
static void make_integer(int r, int free)
{
	check_register(free);
	used_illegal = 1;
	emit("\tEXT(S2, 'FLOOR \\eR%d \\eR%d')\n", r, r);
	emit("\tSET(R%d, -32768)\n\tCMR(R%d, R%d)\n\tBRL(_ILLQUAN)\n", free, r, free);
	emit("\tSET(R%d, 32767)\n\tCMR(R%d, R%d)\n\tBRG(_ILLQUAN)\n", free, r, free);
}

/* The cell index of an array element in register d */
static void element(const NODE *n, int d)
{
	ARRAY *a = find_array(n->name);
	int i;

	if (!a) {
		/* not dimensioned: 0 to 10 in each dimension, as in BASIC V2 */
		a = add_array(n->name, n->nargs);
		for (i = 0; i < n->nargs; ++i)
			a->size[i] = 10;
	}
	if (a->dims != n->nargs)
		fail("%s() has %d dimension%s, not %d", n->name, a->dims, a->dims == 1 ? "" : "s",
			n->nargs);
	check_register(d + 1);
	value(n->args[0], d);
	bad_subscript_check(d, a->size[0], n->nargs == 1);
	for (i = 1; i < n->nargs; ++i) {
		emit("\tSET(R%d, %d)\n\tMUL(R%d, R%d, R%d)\n", d + 1, a->size[i] + 1, d, d, d + 1);
		value(n->args[i], d + 1);
		bad_subscript_check(d + 1, a->size[i], i == n->nargs - 1);
		emit("\tADD(R%d, R%d, R%d)\n", d, d, d + 1);
	}
	emit("\tSET(R%d, %s)\n\tADD(R%d, R%d, R%d)\n", d + 1, cell_label(1, n->name), d, d, d + 1);
}

static void value(const NODE *n, int d)
{
	static const char *ops[] = {"ADD", "SUB", "MUL", "DIV"};
	char name[16];
	int l1, l2, i;

	check_register(d);
	switch (n->kind) {
	case N_NUM:
		emit("\tSET(R%d, %s)\n", d, number_text(n->value));
		return;
	case N_VAR:
		use_scalar(n->name);
		emit("\tLDD(R%d, %s)\n", d, cell_label(0, n->name));
		return;
	case N_ARR:
		element(n, d);
		emit("\tLDI(R%d, R%d)\n", d, d);
		return;
	case N_NEG:
		check_register(d + 1);
		value(n->a, d);
		emit("\tSET(R%d, 0)\n\tSUB(R%d, R%d, R%d)\n", d + 1, d, d + 1, d);
		return;
	case N_CALL:
		/* the argument in d, which the body's parameter reads */
		check_register(d + 1);
		value(n->a, d);
		((NODE *)n)->reg = d;
		value(n->b, d + 1);
		emit("\tCPR(R%d, R%d)\n", d, d + 1);
		return;
	case N_PARAM:
		emit("\tCPR(R%d, R%d)\n", d, n->a->reg);
		return;
	case N_BNOT:
		/* the 16-bit complement of INT(x): -1 - INT(x) */
		value(n->a, d);
		make_integer(d, d + 1);
		emit("\tSET(R%d, -1)\n\tSUB(R%d, R%d, R%d)\n", d + 1, d, d + 1, d);
		return;
	case N_FN:
		value(n->a, d);
		switch (n->op) {
		case K_SQR:
			emit("\tEXT(S2, 'SQRT \\eR%d \\eR%d')\n", d, d);
			return;
		case K_INT:
			emit("\tEXT(S2, 'FLOOR \\eR%d \\eR%d')\n", d, d);
			return;
		case K_RND:
			emit("\tEXT(S2, 'RND \\eR%d \\eR%d')\n", d, d);
			return;
		case K_LOG: case K_EXP: case K_COS: case K_SIN: case K_TAN: case K_ATN:
			/* the library takes and gives R0, and keeps R1-R9 */
			used_library[n->op - K_LOG] = 1;
			if (d)
				emit("\tPSH(R0)\n\tCPR(R0, R%d)\n", d);
			emit("\tBRS(%s)\n", token_name(n->op));
			if (d)
				emit("\tCPR(R%d, R0)\n\tPOP(R0)\n", d);
			if (n->op == K_LOG) {
				/* zero or negative, as in BASIC V2 */
				emit("\tBRO(_ILLQUAN)\n");
				used_illegal = 1;
			}
			return;
		case K_ABS:
			check_register(d + 1);
			l1 = new_label();
			emit("\tTST(R%d)\n\tBRP(_%d)\n\tBRZ(_%d)\n", d, l1, l1);
			emit("\tSET(R%d, 0)\n\tSUB(R%d, R%d, R%d)\n", d + 1, d, d + 1, d);
			place(l1);
			return;
		default:	/* SGN */
			l1 = new_label();
			l2 = new_label();
			emit("\tTST(R%d)\n\tBRZ(_%d)\n\tBRN(_%d)\n", d, l2, l1);
			emit("\tSET(R%d, 1)\n\tBRI(_%d)\n", d, l2);
			place(l1);
			emit("\tSET(R%d, -1)\n", d);
			place(l2);
			return;
		}
	case N_BIN:
		if (n->op <= O_DIV) {
			check_register(d + 1);
			value(n->a, d);
			value(n->b, d + 1);
			emit("\t%s(R%d, R%d, R%d)\n", ops[n->op], d, d, d + 1);
			return;
		}
		if (n->op == O_POW) {
			if (n->b->kind == N_NUM && n->b->value == CMN_SCALE / 2) {
				value(n->a, d);
				emit("\tEXT(S2, 'SQRT \\eR%d \\eR%d')\n", d, d);
				return;
			}
			if (n->b->kind != N_NUM || n->b->value < 0 || n->b->value % CMN_SCALE
					|| n->b->value > 32 * CMN_SCALE) {
				/* any other power, through the library's POW: x in R0,
				   y in R1, the result in R0, R1-R9 kept */
				check_register(d + 1);
				value(n->a, d);
				value(n->b, d + 1);
				used_power = used_illegal = 1;
				if (d)
					emit("\tPSH(R0)\n\tPSH(R1)\n\tCPR(R0, R%d)\n\tCPR(R1, R%d)\n", d, d + 1);
				emit("\tBRS(_POWER)\n");
				if (d)
					emit("\tCPR(R%d, R0)\n\tPOP(R1)\n\tPOP(R0)\n\tCPR(R%d, R%d)\n",
						d + 1, d, d + 1);
				return;
			}
			if (!n->b->value) {
				emit("\tSET(R%d, 1)\n", d);
				return;
			}
			check_register(d + 1);
			value(n->a, d);
			if (n->b->value > CMN_SCALE)
				emit("\tCPR(R%d, R%d)\n", d + 1, d);
			for (i = 1; i < n->b->value / CMN_SCALE; ++i)
				emit("\tMUL(R%d, R%d, R%d)\n", d, d, d + 1);
			return;
		}
		/* a comparison, AND or OR: -1 or 0, below */
		/* fall through */
	default:
		l1 = new_label();
		l2 = new_label();
		condition(n, d, label_name(l1, name), 1);
		emit("\tSET(R%d, 0)\n\tBRI(_%d)\n", d, l2);
		place(l1);
		emit("\tSET(R%d, -1)\n", d);
		place(l2);
		return;
	}
}

/* Branch to label if the truth of n is sense; otherwise fall through */
static void condition(const NODE *n, int d, const char *label, int sense)
{
	/* flags for each comparison when true: E, G, L */
	static const char *when[][2] = {
		{"BRE", 0}, {"BRG", "BRL"}, {"BRL", 0}, {"BRG", 0}, {"BRL", "BRE"}, {"BRG", "BRE"}
	};
	static const char *unless[][2] = {
		{"BRG", "BRL"}, {"BRE", 0}, {"BRG", "BRE"}, {"BRL", "BRE"}, {"BRG", 0}, {"BRL", 0}
	};
	const char *(*set)[2];
	char name[16];
	int skip, c;

	if (n->kind == N_NOT) {
		condition(n->a, d, label, !sense);
		return;
	}
	if (n->kind == N_BIN && (n->op == O_AND || n->op == O_OR)) {
		if ((n->op == O_AND) == sense) {
			/* both must be: AND true, or OR false */
			skip = new_label();
			condition(n->a, d, label_name(skip, name), !sense);
			condition(n->b, d, label, sense);
			place(skip);
		} else {
			condition(n->a, d, label, sense);
			condition(n->b, d, label, sense);
		}
		return;
	}
	if (n->kind == N_BIN && n->op >= O_EQ) {
		check_register(d + 1);
		value(n->a, d);
		value(n->b, d + 1);
		emit("\tCMR(R%d, R%d)\n", d, d + 1);
		c = n->op - O_EQ;
		set = sense ? when : unless;
		emit("\t%s(%s)\n", set[c][0], label);
		if (set[c][1])
			emit("\t%s(%s)\n", set[c][1], label);
		return;
	}
	/* any other value: true if not zero */
	value(n, d);
	emit("\tTST(R%d)\n", d);
	if (sense)
		emit("\tBRP(%s)\n\tBRN(%s)\n", label, label);
	else
		emit("\tBRZ(%s)\n", label);
}

/* A label for a line number, as a branch target */
static void branch(const char *op, uint32_t line)
{
	emit("\t%s(L%lu)\n", op, (unsigned long)line);
}

/* Store register r in a variable or array element (parsed in n),
   computing an index in registers above r */
static void store(const NODE *n, int r, int free)
{
	if (integer(n->name))
		make_integer(r, free);
	if (n->kind == N_VAR) {
		use_scalar(n->name);
		emit("\tSVD(R%d, %s)\n", r, cell_label(0, n->name));
		return;
	}
	element(n, free);
	emit("\tSVI(R%d, R%d)\n", free, r);
}

static NODE *target(void)
{
	NODE *n = primary();

	if (n->kind != N_VAR && n->kind != N_ARR)
		fail("expected a variable");
	if (!strcmp(n->name, "ST") && n->kind == N_VAR)
		fail("ST is set only by FETCH");
	return n;
}

/*
	Extensions for sharing between jobs (S0/S1 SHR), in the style of V2:
	SHARE "TAG",value,...  leaves the values under the tag
	FETCH "TAG",var,...    reads them back; ST is 0 if they were read and
	                       64 if the tag isn't there yet (V2's end of file)
	A FETCH of a different number of values than were shared stops the job.
*/
static int extension(const char *word)
{
	int i;

	for (i = 0; word[i]; ++i)
		if (pos + i >= ntok || tok[pos + i] != word[i])
			return 0;
	if (pos + i >= ntok || tok[pos + i] != '"')
		return 0;
	pos += i;
	return 1;
}

static void tag(char *buf)
{
	int n = 0, c;

	expect('"');
	while (pos < ntok && tok[pos] != '"') {
		c = tok[pos++];
		if (n == 15 || !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || is_digit(c)
				|| c == '-' || c == '_' || c == '.'))
			fail("a tag is 1 to 15 letters, digits, '-', '_' or '.'");
		buf[n++] = (char)c;
	}
	buf[n] = '\0';
	expect('"');
	if (!n)
		fail("a tag is 1 to 15 letters, digits, '-', '_' or '.'");
}

static void share_statement(void)
{
	char name[16], refs[64];
	int n = 0;

	tag(name);
	refs[0] = '\0';
	while (accept(',')) {
		if (n == REGISTERS)
			fail("SHARE of more than 10 values is not supported");
		value(expression(), n);
		sprintf(refs + strlen(refs), " \\eD%d", n++);
	}
	emit("\tEXT(S1, 'SHR %s%s')\n", name, refs);
}

static void fetch_statement(void)
{
	char name[16], refs[64];
	NODE *targets[REGISTERS];
	int n = 0, i, missing, done;

	tag(name);
	refs[0] = '\0';
	while (accept(',')) {
		if (n == REGISTERS)
			fail("FETCH of more than 10 values is not supported");
		targets[n] = target();
		sprintf(refs + strlen(refs), " \\eD%d", n++);
	}
	missing = new_label();
	done = new_label();
	used_shrbad = 1;
	use_scalar("ST");
	emit("\tEXT(S0, 'SHR %s%s')\n\tBRU(_%d)\n\tBRO(_SHRBAD)\n", name, refs, missing);
	for (i = 0; i < n; ++i)
		store(targets[i], i, n);
	emit("\tSET(R0, 0)\n\tBRI(_%d)\n", done);
	place(missing);
	emit("\tSET(R0, 64)\n");
	place(done);
	emit("\tSVD(R0, V_ST)\n");
}

/* The X16's graphics and sound statements, through S4 and S5 */

/* SCREEN with a constant mode: $80 for graphics, a text mode from 0 to 11
   goes back to the text mode in use before */
static void screen_statement(void)
{
	NODE *e = expression();

	if (e->kind != N_NUM || (e->value != 128 * CMN_SCALE
			&& (e->value < 0 || e->value > 11 * CMN_SCALE || e->value % CMN_SCALE)))
		fail("SCREEN needs a constant mode: $80 (128) for graphics, or 0 to 11 for text");
	emit("\tSET(R0, %d)\n\tEXT(S4, 'SCREEN \\eR0')\n", e->value == 128 * CMN_SCALE);
}

/* PSET, LINE, FRAME and RECT: n expressions into R0 up, for S4's
   operation; with op "", OVAL's and RING's */
static void draw_statement(const char *op, int n)
{
	char refs[32];
	int i;

	refs[0] = '\0';
	for (i = 0; i < n; ++i) {
		if (i)
			expect(',');
		value(expression(), i);
		sprintf(refs + strlen(refs), " \\eR%d", i);
	}
	/* OVAL and RING, with no operation, call their subroutine, after */
	if (!*op) {
		used_oval = 1;
		return;
	}
	emit("\tEXT(S4, '%s%s')\n", op, refs);
}

/*
	OVAL x1,y1,x2,y2,colour: a filled oval in the box with those corners,
	in either order, drawn by _OVAL a row at a time with S4's RECT (the
	KERNAL's oval needs the carry, which C can't pass). In half pixels,
	with the box W wide and H high, the row 2y = y1 + y2 + D has the
	pixels x where (|2x - (x1 + x2)| + 1/2)^2 <= q = W^2 (H^2 - D^2) / H^2,
	and at least the middle one or two. With no SQRT, which costs more
	than all the rest: the rows are drawn in pairs, the top and bottom
	inwards, so the span m = |2x - (x1 + x2)| only grows, by 2 while
	v = (m + 2.5)^2 <= q, v going up by u = 4m + 14; E = H^2 - D^2 goes
	up by G = 4H - 8, then 8 less each pair. q is ((E / H) W / H) W, each
	division by a whole number, which is quick, and each value below
	S2's 2147483. A corner off the screen is S4's error, as for RECT.

	RING x1,y1,x2,y2,colour, through _RING (OVAL_M 1), draws the pixels
	of that oval with a neighbour above, below or beside them outside it.
	Spans widen inwards, so these are each row's ends, out to below the
	end of the row outside, whose left end is OVAL_L: from the left end to
	max(left end, OVAL_L - 1), and the same on the right. The first pair
	of rows takes OVAL_L as one past its middle span, so they are whole.
*/
static void oval_routine(void)
{
	if (used_ring)
		emit("_RING\n\tSET(R5, 1)\n\tBRI(_OVAL0)\n");
	emit("_OVAL\n\tSET(R5, 0)\n_OVAL0\n\tSVD(R5, OVAL_M)\n");
	/* corners as whole numbers, in order */
	emit("\tEXT(S2, 'FLOOR \\eR0 \\eR0')\n\tEXT(S2, 'FLOOR \\eR1 \\eR1')\n");
	emit("\tEXT(S2, 'FLOOR \\eR2 \\eR2')\n\tEXT(S2, 'FLOOR \\eR3 \\eR3')\n");
	emit("\tCMR(R0, R2)\n\tBRL(_OVAL1)\n\tCPR(R5, R0)\n\tCPR(R0, R2)\n\tCPR(R2, R5)\n");
	emit("_OVAL1\n\tCMR(R1, R3)\n\tBRL(_OVAL2)\n\tCPR(R5, R1)\n\tCPR(R1, R3)\n\tCPR(R3, R5)\n");
	/* W, and the middle one or two pixels: R5 to R6, m R9 */
	emit("_OVAL2\n\tSUB(R9, R2, R0)\n\tINR(R9)\n\tSVD(R9, OVAL_W)\n\tDCR(R9)\n");
	emit("\tSET(R8, 2)\n\tDIV(R9, R9, R8)\n\tEXT(S2, 'FLOOR \\eR9 \\eR9')\n");
	emit("\tADD(R5, R0, R9)\n\tSUB(R6, R2, R9)\n\tSUB(R9, R6, R5)\n");
	/* v = (m + 2.5)^2, u = 4m + 14 */
	emit("\tSET(R8, 2.5)\n\tADD(R7, R9, R8)\n\tMUL(R7, R7, R7)\n");
	emit("\tADD(R8, R9, R9)\n\tADD(R8, R8, R8)\n\tSET(R9, 14)\n\tADD(R8, R8, R9)\n");
	/* H, E = 2H - 1 at the top, G = 4H - 8 */
	emit("\tSUB(R2, R3, R1)\n\tINR(R2)\n\tSVD(R2, OVAL_H)\n\tADD(R0, R2, R2)\n\tDCR(R0)\n");
	emit("\tADD(R9, R0, R0)\n\tSET(R2, 6)\n\tSUB(R9, R9, R2)\n\tSVD(R9, OVAL_G)\n");
	emit("\tCPR(R9, R6)\n\tINR(R9)\n\tSVD(R9, OVAL_L)\n");
	/* each pair of rows, R1 and R3 */
	emit("_OVAL3\n\tCMR(R1, R3)\n\tBRG(_OVAL6)\n\tLDD(R9, OVAL_H)\n\tDIV(R2, R0, R9)\n");
	emit("\tLDD(R9, OVAL_W)\n\tMUL(R2, R2, R9)\n\tLDD(R9, OVAL_H)\n\tDIV(R2, R2, R9)\n");
	emit("\tLDD(R9, OVAL_W)\n\tMUL(R2, R2, R9)\n");
	emit("_OVAL4\n\tCMR(R7, R2)\n\tBRG(_OVAL5)\n\tDCR(R5)\n\tINR(R6)\n\tADD(R7, R7, R8)\n");
	emit("\tSET(R9, 8)\n\tADD(R8, R8, R9)\n\tBRI(_OVAL4)\n");
	emit("_OVAL5\n\tLDD(R9, OVAL_M)\n\tTST(R9)\n\tBRZ(_OVAL7)\n");
	/* a ring: R2 the left part's right end, R9 the right part's left */
	emit("\tLDD(R2, OVAL_L)\n\tDCR(R2)\n\tCMR(R2, R5)\n\tBRG(_OVAL8)\n\tCPR(R2, R5)\n");
	emit("_OVAL8\n\tSUB(R9, R2, R5)\n\tSUB(R9, R6, R9)\n\tSVD(R5, OVAL_L)\n");
	emit("\tEXT(S4, 'RECT \\eR5 \\eR1 \\eR2 \\eR1 \\eR4')\n\tEXT(S4, 'RECT \\eR9 \\eR1 \\eR6 \\eR1 \\eR4')\n");
	emit("\tEXT(S4, 'RECT \\eR5 \\eR3 \\eR2 \\eR3 \\eR4')\n\tEXT(S4, 'RECT \\eR9 \\eR3 \\eR6 \\eR3 \\eR4')\n");
	emit("\tBRI(_OVAL9)\n");
	emit("_OVAL7\n\tEXT(S4, 'RECT \\eR5 \\eR1 \\eR6 \\eR1 \\eR4')\n");
	emit("\tEXT(S4, 'RECT \\eR5 \\eR3 \\eR6 \\eR3 \\eR4')\n_OVAL9\n\tINR(R1)\n\tDCR(R3)\n");
	emit("\tLDD(R9, OVAL_G)\n\tADD(R0, R0, R9)\n\tSET(R2, 8)\n\tSUB(R9, R9, R2)\n");
	emit("\tSVD(R9, OVAL_G)\n\tBRI(_OVAL3)\n_OVAL6\n\tRTN\n");
}

/* CHAR x,y,colour,"text", with the text a string literal */
static void char_statement(void)
{
	char text[MAX_TEXT], raw[MAX_TEXT];
	int i;

	for (i = 0; i < 3; ++i) {
		value(expression(), i);
		expect(',');
	}
	if (!accept('"'))
		fail("CHAR needs its text as a string in quotes: there are no string variables");
	for (i = 0; pos < ntok && tok[pos] != '"' && i < MAX_TEXT - 1; ++pos)
		raw[i++] = (char)tok[pos];
	raw[i] = '\0';
	accept('"');
	text[0] = '\0';
	quote(text, sizeof(text), raw, strlen(raw));
	emit("\tEXT(S4, 'CHAR \\eR0 \\eR1 \\eR2 %s')\n", text);
}

/* PSGFREQ, PSGNOTE, PSGVOL, PSGWAV and PSGPAN: the voice in R0 and the value in
   R1, for a subroutine (see psg_routines) */
static void psg_statement(const char *routine)
{
	value(expression(), 0);
	expect(',');
	value(expression(), 1);
	used_psg = used_illegal = 1;
	emit("\tBRS(_%s)\n", routine);
}

/*
	The X16's sound statements set a voice and leave it sounding, so
	each voice's frequency and volume are kept in cells (PSG_F and PSG_V,
	volume 63 to start with, as after a reset), and each statement plays
	the voice again with S5's PLAY, without a duration; frequency 0
	releases the note, playing it at volume 0. PSGNOTE takes a
	byte: the octave, 0 to 7, times 16, plus the note, 1 (C) to 12 (B);
	0 releases the note and 13 to 15 do nothing. Its frequency is octave
	4's, from PSG_N, doubled or halved.
*/
static const char *const octave4[] = {
	"261.626", "277.183", "293.665", "311.127", "329.628", "349.228",
	"369.994", "391.995", "415.305", "440", "466.164", "493.883"
};

static void psg_routines(void)
{
	/* the voice, in R0: a whole number from 0 to 15 */
	emit("_PSGVOICE\n\tEXT(S2, 'FLOOR \\eR0 \\eR0')\n\tTST(R0)\n\tBRN(_ILLQUAN)\n");
	emit("\tSET(R2, 15)\n\tCMR(R0, R2)\n\tBRG(_ILLQUAN)\n\tRTN\n");
	/* R1 a whole number from 0 to R2 */
	emit("_PSGRANGE\n\tEXT(S2, 'FLOOR \\eR1 \\eR1')\n\tTST(R1)\n\tBRN(_ILLQUAN)\n");
	emit("\tCMR(R1, R2)\n\tBRG(_ILLQUAN)\n\tRTN\n");
	emit("_PSGFREQ\n\tBRS(_PSGVOICE)\n\tSET(R2, PSG_F)\n\tADD(R2, R2, R0)\n\tSVI(R2, R1)\n");
	emit("\tSET(R2, PSG_V)\n\tADD(R2, R2, R0)\n\tLDI(R2, R2)\n\tSET(R3, 0)\n");
	/* frequency 0 releases the note: silent, at volume 0 */
	emit("\tTST(R1)\n\tBRZ(_PSGFREQ1)\n\tCPR(R3, R2)\n_PSGFREQ1\n\tSET(R4, 0)\n");
	emit("\tEXT(S5, 'PLAY \\eR0 \\eR1 \\eR3 \\eR4')\n\tRTN\n");
	emit("_PSGVOL\n\tBRS(_PSGVOICE)\n\tSET(R2, 63)\n\tBRS(_PSGRANGE)\n");
	emit("\tSET(R2, PSG_V)\n\tADD(R2, R2, R0)\n\tSVI(R2, R1)\n");
	emit("\tSET(R2, PSG_F)\n\tADD(R2, R2, R0)\n\tLDI(R2, R2)\n\tSET(R3, 0)\n");
	emit("\tEXT(S5, 'PLAY \\eR0 \\eR2 \\eR1 \\eR3')\n\tRTN\n");
	/* 0-63 pulse, with that width; 64-127 sawtooth, 128-191 triangle and
	   192-255 noise, all with width 63, as the X16 does */
	emit("_PSGWAV\n\tBRS(_PSGVOICE)\n\tSET(R2, 255)\n\tBRS(_PSGRANGE)\n");
	emit("\tSET(R2, 64)\n\tMOD(R3, R1, R2)\n\tSUB(R1, R1, R3)\n\tDIV(R1, R1, R2)\n");
	emit("\tTST(R1)\n\tBRZ(_PSGWAV1)\n\tSET(R3, 63)\n");
	emit("_PSGWAV1\n\tEXT(S5, 'TONE \\eR0 \\eR1 \\eR3')\n\tRTN\n");
	/* 1 left, 2 right, 3 both; S5's PAN applies from the next PLAY, so
	   the voice is played again */
	emit("_PSGPAN\n\tBRS(_PSGVOICE)\n\tSET(R2, 3)\n\tBRS(_PSGRANGE)\n\tTST(R1)\n");
	emit("\tBRZ(_ILLQUAN)\n\tEXT(S5, 'PAN \\eR0 \\eR1')\n\tSET(R2, PSG_F)\n");
	emit("\tADD(R2, R2, R0)\n\tLDI(R1, R2)\n\tBRI(_PSGFREQ)\n");
	emit("_PSGNOTE\n\tBRS(_PSGVOICE)\n\tSET(R2, 127)\n\tBRS(_PSGRANGE)\n");
	emit("\tSET(R2, 16)\n\tMOD(R3, R1, R2)\n\tSUB(R1, R1, R3)\n\tDIV(R1, R1, R2)\n");
	emit("\tTST(R3)\n\tBRZ(_PSGNOTE3)\n\tSET(R2, 12)\n\tCMR(R3, R2)\n\tBRG(_PSGNOTE4)\n");
	emit("\tSET(R2, PSG_N - 1)\n\tADD(R2, R2, R3)\n\tLDI(R3, R2)\n\tSET(R2, 4)\n");
	emit("_PSGNOTE1\n\tCMR(R1, R2)\n\tBRE(_PSGNOTE3)\n\tBRL(_PSGNOTE2)\n");
	emit("\tADD(R3, R3, R3)\n\tDCR(R1)\n\tBRI(_PSGNOTE1)\n");
	emit("_PSGNOTE2\n\tSET(R4, 2)\n\tDIV(R3, R3, R4)\n\tINR(R1)\n\tBRI(_PSGNOTE1)\n");
	emit("_PSGNOTE3\n\tCPR(R1, R3)\n\tBRI(_PSGFREQ)\n_PSGNOTE4\n\tRTN\n");
	/* every voice silent, a square wave, on both sides, at volume 63 */
	emit("_PSGINIT\n\tSET(R0, 15)\n\tSET(R1, 0)\n\tSET(R2, 63)\n\tSET(R4, 3)\n");
	emit("_PSGINIT1\n\tEXT(S5, 'TONE \\eR0 \\eR1 \\eR2')\n\tEXT(S5, 'PAN \\eR0 \\eR4')\n");
	emit("\tEXT(S5, 'PLAY \\eR0 \\eR1 \\eR1 \\eR1')\n");
	emit("\tSET(R3, PSG_F)\n\tADD(R3, R3, R0)\n\tSVI(R3, R1)\n");
	emit("\tSET(R3, PSG_V)\n\tADD(R3, R3, R0)\n\tSVI(R3, R2)\n");
	emit("\tDCR(R0)\n\tTST(R0)\n\tBRP(_PSGINIT1)\n\tBRZ(_PSGINIT1)\n");
	/* and PSGPLAY's settings, as at the start */
	if (play_strings)
		emit("\tSET(R0, 4)\n\tSVD(R0, PLAY_O)\n\tSVD(R0, PLAY_L)\n\tSET(R0, 120)\n"
			"\tSVD(R0, PLAY_T)\n\tSET(R0, 1)\n\tSVD(R0, PLAY_S)\n\tSET(R0, 0)\n"
			"\tSVD(R0, PLAY_D)\n");
	emit("\tRTN\n");
}

/*
	PSGPLAY voice,"string": the string's tokens become cells, one each,
	read at run time by _PLAY (see play_routines). A note or rest is
	1 + pitch + 16 * dots + 64 * length, where the pitch is 1 (C) to 12
	(B), 0 for C- and 13 for B+, 14 for a rest; the length 0 is the
	default, and dots 3 the default dots too. A setting is -(1024 * op +
	argument). The string ends with 0.
*/
static const char *play_name;	/* PSGPLAY or PSGCHORD, for messages */
enum { PLAY_O = 1, PLAY_UP, PLAY_DOWN, PLAY_T, PLAY_S, PLAY_V, PLAY_I, PLAY_L, PLAY_PAN };
#define PLAY_START	(-0x40000000L)	/* not a cell: where a string starts */

static void play_cell(int32_t v)
{
	if (!(nplay & 255))
		play = must(realloc(play, (size_t)(nplay + 256) * sizeof(*play)));
	play[nplay++] = v;
}

/* A number in the string, or -1 if there is none */
static int play_number(const char *t, int *i)
{
	int n = -1;

	while (t[*i] >= '0' && t[*i] <= '9') {
		n = (n < 0 ? 0 : n * 10) + (t[*i] - '0');
		if (n > 255)
			fail("%s: a number above 255", play_name);
		++*i;
	}
	return n;
}

static int play_dots(const char *t, int *i)
{
	int dots = 0;

	while (t[*i] == '.') {
		if (++dots > 2)
			fail("%s: at most two dots", play_name);
		++*i;
	}
	return dots;
}

static void play_setting(int op, int arg, int low, int high, const char *what)
{
	if (arg < low || arg > high)
		fail("%s: %s needs %d to %d", play_name, what, low, high);
	play_cell(-(1024 * op + arg));
}

/* PSGPLAY, or with chord PSGCHORD */
static void play_statement(int chord)
{
	const char *name = play_name = chord ? "PSGCHORD" : "PSGPLAY";
	static const int pitch[] = {10, 12, 1, 3, 5, 6, 8};	/* A to G */
	char t[MAX_TEXT];
	int n = 0, i, c, p, len, dots, had;

	value(expression(), 0);
	expect(',');
	if (!accept('"'))
		fail("%s needs its notes as a string in quotes: there are no string variables", name);
	while (pos < ntok && tok[pos] != '"' && n < MAX_TEXT - 1)
		t[n++] = (char)upper(tok[pos++]);
	t[n] = '\0';
	accept('"');
	emit("\tSET(R1, PLAY%d)\n\tBRS(%s)\n", play_strings++, chord ? "_CHORD" : "_PLAY");
	/* mark where this string starts: write_data labels the cell after */
	play_cell(PLAY_START);
	for (i = 0; t[i]; ) {
		c = t[i++];
		if ((c >= 'A' && c <= 'G') || c == 'R') {
			p = c == 'R' ? 14 : pitch[c - 'A'];
			if (c != 'R' && t[i] == '+') {
				++p;
				++i;
			} else if (c != 'R' && t[i] == '-') {
				--p;
				++i;
			}
			len = play_number(t, &i);
			if (!len)
				fail("%s: a length needs 1 to 255", play_name);
			dots = play_dots(t, &i);
			had = len > 0 || dots;
			play_cell(1 + p + 16 * (had ? dots : 3) + 64 * (len > 0 ? len : 0));
			continue;
		}
		switch (c) {
		case 'O':
			play_setting(PLAY_O, play_number(t, &i), 0, 7, "O");
			break;
		case '>':
			play_cell(-(1024 * PLAY_UP));
			break;
		case '<':
			play_cell(-(1024 * PLAY_DOWN));
			break;
		case 'T':
			play_setting(PLAY_T, play_number(t, &i), 1, 255, "T");
			break;
		case 'S':
			play_setting(PLAY_S, play_number(t, &i), 0, 7, "S");
			break;
		case 'V':
			play_setting(PLAY_V, play_number(t, &i), 0, 63, "V");
			break;
		case 'I':
			play_setting(PLAY_I, play_number(t, &i), 0, 255, "I");
			break;
		case 'L':
			len = play_number(t, &i);
			if (!len)
				fail("%s: a length needs 1 to 255", play_name);
			dots = play_dots(t, &i);
			play_cell(-(1024 * PLAY_L + 4 * (len > 0 ? len : 0) + dots));
			break;
		case 'P':
			play_setting(PLAY_PAN, play_number(t, &i), 1, 3, "P");
			break;
		default:
			/* K retriggers FM notes only; anything else is ignored, as
			   on the X16 */
			break;
		}
	}
	play_cell(0);
	used_psg = used_illegal = 1;
}

/*
	The player: R0 the voice, R1 the index of the string's first cell.
	Settings are kept in cells PLAY_O, PLAY_T, PLAY_L, PLAY_D (dots) and
	PLAY_S, which carry over from one PSGPLAY to the next, as on the X16.
	Each note's end is added to PLAY_TARGET, in ticks of S9's clock from
	the start, and _PLAYWAIT yields until PLAY_PASSED, the ticks counted
	so far, reaches it, so the notes keep time however long the work
	between them takes.
*/
static void play_routines(void)
{
	/* PLAY_C is 1 for a chord: each note starts on the next voice, and
	   is left playing, an R releasing its voice, with no waiting */
	emit("_CHORD\n\tSET(R3, 1)\n\tBRI(_PLAY0)\n_PLAY\n\tSET(R3, 0)\n");
	emit("_PLAY0\n\tSVD(R3, PLAY_C)\n\tBRS(_PSGVOICE)\n\tSVD(R0, PLAY_V)\n\tSVD(R1, PLAY_P)\n");
	emit("\tEXT(S9, 'TICKS \\eR0')\n\tSVD(R0, PLAY_LAST)\n\tSET(R0, 0)\n");
	emit("\tSVD(R0, PLAY_PASSED)\n\tSVD(R0, PLAY_TARGET)\n");
	/* the next cell */
	emit("_PLAY1\n\tLDD(R1, PLAY_P)\n\tLDI(R0, R1)\n\tINR(R1)\n\tSVD(R1, PLAY_P)\n");
	emit("\tTST(R0)\n\tBRZ(_PLAYEND)\n\tBRP(_PLAYNOTE)\n");
	/* a setting: R0 the op, R1 its argument */
	emit("\tSET(R1, 0)\n\tSUB(R0, R1, R0)\n\tSET(R2, 1024)\n\tMOD(R1, R0, R2)\n");
	emit("\tSUB(R0, R0, R1)\n\tDIV(R0, R0, R2)\n");
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYO)\n", PLAY_O);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYUP)\n", PLAY_UP);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYDOWN)\n", PLAY_DOWN);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYT)\n", PLAY_T);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYS)\n", PLAY_S);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYV)\n", PLAY_V);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYI)\n", PLAY_I);
	emit("\tSET(R2, %d)\n\tCMR(R0, R2)\n\tBRE(_PLAYPAN)\n", PLAY_PAN);
	/* L: 4 * length + dots, length 0 keeping the length */
	emit("\tSET(R2, 4)\n\tMOD(R3, R1, R2)\n\tSVD(R3, PLAY_D)\n\tSUB(R1, R1, R3)\n");
	emit("\tDIV(R1, R1, R2)\n\tTST(R1)\n\tBRZ(_PLAY1)\n\tSVD(R1, PLAY_L)\n\tBRI(_PLAY1)\n");
	emit("_PLAYO\n\tSVD(R1, PLAY_O)\n\tBRI(_PLAY1)\n");
	emit("_PLAYUP\n\tLDD(R1, PLAY_O)\n\tSET(R2, 7)\n\tCMR(R1, R2)\n\tBRE(_PLAY1)\n");
	emit("\tINR(R1)\n\tSVD(R1, PLAY_O)\n\tBRI(_PLAY1)\n");
	emit("_PLAYDOWN\n\tLDD(R1, PLAY_O)\n\tTST(R1)\n\tBRZ(_PLAY1)\n");
	emit("\tDCR(R1)\n\tSVD(R1, PLAY_O)\n\tBRI(_PLAY1)\n");
	emit("_PLAYT\n\tSVD(R1, PLAY_T)\n\tBRI(_PLAY1)\n");
	emit("_PLAYS\n\tSVD(R1, PLAY_S)\n\tBRI(_PLAY1)\n");
	emit("_PLAYV\n\tLDD(R0, PLAY_V)\n\tBRS(_PSGVOL)\n\tBRI(_PLAY1)\n");
	emit("_PLAYI\n\tLDD(R0, PLAY_V)\n\tBRS(_PSGWAV)\n\tBRI(_PLAY1)\n");
	emit("_PLAYPAN\n\tLDD(R0, PLAY_V)\n\tBRS(_PSGPAN)\n\tBRI(_PLAY1)\n");
	/* a note: R1 the pitch, R3 the dots, R0 the length */
	emit("_PLAYNOTE\n\tDCR(R0)\n\tSET(R2, 16)\n\tMOD(R1, R0, R2)\n\tSUB(R0, R0, R1)\n");
	emit("\tDIV(R0, R0, R2)\n\tSET(R2, 4)\n\tMOD(R3, R0, R2)\n\tSUB(R0, R0, R3)\n");
	emit("\tDIV(R0, R0, R2)\n\tTST(R0)\n\tBRP(_PLAYN1)\n\tLDD(R0, PLAY_L)\n");
	emit("_PLAYN1\n\tSET(R2, 3)\n\tCMR(R3, R2)\n\tBRL(_PLAYN2)\n\tLDD(R3, PLAY_D)\n");
	/* its length in ticks, R2: 14400 / (length * tempo), plus half of
	   that for a dot and a quarter more for a second */
	emit("_PLAYN2\n\tLDD(R2, PLAY_C)\n\tTST(R2)\n\tBRZ(_PLAYN3A)\n\tBRI(_PLAYSOUND)\n");
	emit("_PLAYN3A\n\tSET(R2, 14400)\n\tDIV(R2, R2, R0)\n\tLDD(R4, PLAY_T)\n");
	emit("\tDIV(R2, R2, R4)\n\tCPR(R4, R2)\n\tSET(R5, 2)\n");
	emit("_PLAYN3\n\tTST(R3)\n\tBRZ(_PLAYN4)\n\tDIV(R4, R4, R5)\n\tADD(R2, R2, R4)\n");
	emit("\tDCR(R3)\n\tBRI(_PLAYN3)\n");
	/* sounding for (8 - S) / 8 of it: PLAY_ON; then PLAY_TARGET */
	emit("_PLAYN4\n\tLDD(R4, PLAY_S)\n\tSET(R5, 8)\n\tSUB(R4, R5, R4)\n");
	emit("\tMUL(R4, R2, R4)\n\tDIV(R4, R4, R5)\n\tLDD(R5, PLAY_TARGET)\n");
	emit("\tADD(R4, R4, R5)\n\tSVD(R4, PLAY_ON)\n\tADD(R5, R5, R2)\n\tSVD(R5, PLAY_TARGET)\n");
	/* a rest, or a note beyond octaves 0 to 7, is silent */
	emit("_PLAYSOUND\n\tSET(R2, 14)\n\tCMR(R1, R2)\n\tBRE(_PLAYN7)\n\tLDD(R0, PLAY_O)\n");
	emit("\tTST(R1)\n\tBRP(_PLAYN5)\n\tSET(R1, 12)\n\tDCR(R0)\n\tTST(R0)\n\tBRN(_PLAYN7)\n");
	emit("_PLAYN5\n\tSET(R2, 13)\n\tCMR(R1, R2)\n\tBRL(_PLAYN6)\n\tSET(R1, 1)\n");
	emit("\tINR(R0)\n\tSET(R2, 7)\n\tCMR(R0, R2)\n\tBRG(_PLAYN7)\n");
	emit("_PLAYN6\n\tSET(R2, 16)\n\tMUL(R0, R0, R2)\n\tADD(R1, R1, R0)\n");
	emit("\tLDD(R0, PLAY_V)\n\tBRS(_PSGNOTE)\n");
	emit("\tLDD(R0, PLAY_C)\n\tTST(R0)\n\tBRZ(_PLAYN8)\n\tBRI(_PLAYNEXT)\n_PLAYN8\n");
	/* released for the rest of its length, but with S0 */
	emit("\tLDD(R0, PLAY_S)\n\tTST(R0)\n\tBRZ(_PLAYN7)\n\tLDD(R0, PLAY_ON)\n");
	emit("\tBRS(_PLAYWAIT)\n\tLDD(R0, PLAY_V)\n\tSET(R1, 0)\n\tBRS(_PSGFREQ)\n");
	emit("_PLAYN7\n\tLDD(R0, PLAY_C)\n\tTST(R0)\n\tBRZ(_PLAYN9)\n");
	/* in a chord, a rest (or a silent note) releases its voice */
	emit("\tLDD(R0, PLAY_V)\n\tSET(R1, 0)\n\tBRS(_PSGFREQ)\n");
	emit("_PLAYNEXT\n\tLDD(R0, PLAY_V)\n\tINR(R0)\n\tSET(R1, 16)\n\tMOD(R0, R0, R1)\n");
	emit("\tSVD(R0, PLAY_V)\n\tBRI(_PLAY1)\n");
	emit("_PLAYN9\n\tLDD(R0, PLAY_TARGET)\n\tBRS(_PLAYWAIT)\n\tBRI(_PLAY1)\n");
	/* the end: the voice released, after S0 too */
	emit("_PLAYEND\n\tLDD(R0, PLAY_C)\n\tTST(R0)\n\tBRZ(_PLAYE1)\n\tRTN\n");
	emit("_PLAYE1\n\tLDD(R0, PLAY_V)\n\tSET(R1, 0)\n\tBRI(_PSGFREQ)\n");
	/* until PLAY_PASSED reaches R0, yielding to other jobs */
	emit("_PLAYWAIT\n\tLDD(R1, PLAY_PASSED)\n\tCMR(R1, R0)\n\tBRL(_PLAYW1)\n\tRTN\n");
	emit("_PLAYW1\n\tEXT(S9, 'YIELD')\n\tEXT(S9, 'TICKS \\eR2')\n\tLDD(R3, PLAY_LAST)\n");
	emit("\tSVD(R2, PLAY_LAST)\n\tSUB(R4, R2, R3)\n\tTST(R4)\n\tBRP(_PLAYW2)\n");
	emit("\tBRZ(_PLAYW2)\n\tSET(R5, 65536)\n\tADD(R4, R4, R5)\n");
	emit("_PLAYW2\n\tADD(R1, R1, R4)\n\tSVD(R1, PLAY_PASSED)\n\tBRI(_PLAYWAIT)\n");
}

/* Statements */

static void statement(int next_label);

static void print_statement(void)
{
	char text[MAX_TEXT];
	int k = 0, newline = 1, n, i;
	NODE *e;

	text[0] = '\0';
	while (!end_of_statement()) {
		newline = 1;
		if (accept(';')) {
			newline = 0;
			continue;
		}
		if (accept('"')) {
			for (n = pos; pos < ntok && tok[pos] != '"'; ++pos)
				;
			{
				char raw[MAX_TEXT];
				for (i = 0; n + i < pos && i < MAX_TEXT - 1; ++i)
					raw[i] = (char)tok[n + i];
				raw[i] = '\0';
				quote(text, sizeof(text), raw, strlen(raw));
			}
			accept('"');
			continue;
		}
		if (accept(K_SPC)) {
			e = expression();
			expect(')');
			if (e->kind != N_NUM || e->value < 0 || e->value % CMN_SCALE || e->value > 255 * CMN_SCALE)
				fail("SPC( needs a whole number constant from 0 to 255");
			for (i = 0; i < e->value / CMN_SCALE; ++i)
				quote(text, sizeof(text), " ", 1);
			/* as in BASIC V2, a PRINT ending with SPC(, TAB( or ',' does
			   not end the line */
			newline = 0;
			continue;
		}
		if (k == REGISTERS - 4) {
			emit("\tEXT(S1, 'CON %s')\n", text);
			text[0] = '\0';
			k = 0;
		}
		if (accept(',')) {
			/* the next tab zone of 10 columns */
			emit("\tSET(R%d, 10)\n", k);
			sprintf(text + strlen(text), "\\eZ%d", k++);
			newline = 0;
			continue;
		}
		if (accept(K_TAB)) {
			/* TAB( takes INT() of its argument, from 0 to 255 */
			value(expression(), k);
			expect(')');
			used_illegal = 1;
			emit("\tEXT(S2, 'FLOOR \\eR%d \\eR%d')\n\tTST(R%d)\n\tBRN(_ILLQUAN)\n", k, k, k);
			emit("\tSET(R%d, 255)\n\tCMR(R%d, R%d)\n\tBRG(_ILLQUAN)\n", k + 1, k, k + 1);
			sprintf(text + strlen(text), "\\eT%d", k++);
			newline = 0;
			continue;
		}
		if (accept(K_CHR)) {
			expect('(');
			value(expression(), k);
			expect(')');
			sprintf(text + strlen(text), "\\eC%d", k++);
			continue;
		}
		value(expression(), k);
		sprintf(text + strlen(text), "\\eB%d", k++);
	}
	if (newline)
		strcat(text, "\\n");
	if (*text)
		emit("\tEXT(S1, 'CON %s')\n", text);
}

static void input_statement(void)
{
	char prompt[MAX_TEXT], refs[64];
	NODE *targets[REGISTERS];
	int n = 0, i, start, again, ok;

	prompt[0] = '\0';
	if (accept('"')) {
		for (start = pos; pos < ntok && tok[pos] != '"'; ++pos)
			;
		{
			char raw[MAX_TEXT];
			for (i = 0; start + i < pos && i < MAX_TEXT - 1; ++i)
				raw[i] = (char)tok[start + i];
			raw[i] = '\0';
			quote(prompt, sizeof(prompt), raw, strlen(raw));
		}
		expect('"');
		expect(';');
	}
	strcat(prompt, "? ");
	refs[0] = '\0';
	do {
		if (n == REGISTERS)
			fail("INPUT of more than 10 values is not supported");
		targets[n] = target();
		sprintf(refs + strlen(refs), "%s\\eD%d", n ? " " : "", n);
		++n;
	} while (accept(','));
	if (!end_of_statement())
		fail("expected ':' or the end of the line, found %s", token_name(peek()));

	start = new_label();
	again = new_label();
	ok = new_label();
	place(start);
	emit("\tEXT(S0, 'CON %s%s')\n", prompt, refs);
	emit("\tBRU(_END)\n\tBRO(_%d)\n\tBRI(_%d)\n", again, ok);
	place(again);
	emit("\tEXT(S1, 'CON ?REDO FROM START\\n')\n\tBRI(_%d)\n", start);
	place(ok);
	for (i = 0; i < n; ++i)
		store(targets[i], i, n);
}

static void for_statement(void)
{
	FOR_LOOP *f;
	NODE *start, *limit, *step = 0;
	char name[NAME];
	int i;

	variable_name(name);
	if (peek() == '(')
		fail("a FOR variable can't be an array element");
	if (integer(name))
		fail("a FOR variable can't be an integer variable (%s)", name);
	for (i = 0; i < nloops; ++i)
		if (!strcmp(loops[i].name, name))
			fail("FOR %s inside a FOR %s loop", name, name);
	if (nloops == MAX_FOR)
		fail("FOR loops nested too deeply");
	expect(K_EQ);
	start = expression();
	expect(K_TO);
	limit = expression();
	if (accept(K_STEP))
		step = expression();

	f = &loops[nloops++];
	memset(f, 0, sizeof(*f));
	strcpy(f->name, name);
	if (for_ids == MAX_FOR_IDS)
		fail("too many FOR statements");
	f->id = ++for_ids;
	use_scalar(name);
	value(start, 0);
	emit("\tSVD(R0, %s)\n", cell_label(0, name));
	if (limit->kind == N_NUM) {
		f->limit_const = 1;
		f->limit = limit->value;
	} else {
		value(limit, 0);
		emit("\tSVD(R0, F%d_LIMIT)\n", f->id);
		limit_cell[f->id] = 1;
	}
	if (!step) {
		f->step = CMN_SCALE;
	} else if (step->kind == N_NUM) {
		f->step = step->value;
	} else {
		f->step_kind = 1;
		value(step, 0);
		emit("\tSVD(R0, F%d_STEP)\n", f->id);
		step_cell[f->id] = 1;
	}
	emit("F%d_BODY\n", f->id);
}

static void next_one(const char *name)
{
	FOR_LOOP *f;
	int neg, done;

	if (!nloops)
		fail("NEXT without FOR");
	f = &loops[nloops - 1];
	if (name && strcmp(name, f->name))
		fail("NEXT %s, but the open loop is FOR %s", name, f->name);
	--nloops;

	emit("\tLDD(R0, %s)\n", cell_label(0, f->name));
	if (f->step_kind) {
		emit("\tLDD(R2, F%d_STEP)\n\tADD(R0, R0, R2)\n", f->id);
	} else if (f->step == CMN_SCALE) {
		emit("\tINR(R0)\n");
	} else {
		emit("\tSET(R2, %s)\n\tADD(R0, R0, R2)\n", number_text(f->step));
	}
	emit("\tSVD(R0, %s)\n", cell_label(0, f->name));
	if (f->limit_const)
		emit("\tSET(R1, %s)\n", number_text(f->limit));
	else
		emit("\tLDD(R1, F%d_LIMIT)\n", f->id);

	if (f->step_kind) {
		neg = new_label();
		done = new_label();
		emit("\tTST(R2)\n\tBRN(_%d)\n", neg);
		emit("\tCMR(R0, R1)\n\tBRL(F%d_BODY)\n\tBRE(F%d_BODY)\n\tBRI(_%d)\n", f->id, f->id, done);
		place(neg);
		emit("\tCMR(R0, R1)\n\tBRG(F%d_BODY)\n\tBRE(F%d_BODY)\n", f->id, f->id);
		place(done);
	} else if (f->step > 0) {
		emit("\tCMR(R0, R1)\n\tBRL(F%d_BODY)\n\tBRE(F%d_BODY)\n", f->id, f->id);
	} else if (f->step < 0) {
		emit("\tCMR(R0, R1)\n\tBRG(F%d_BODY)\n\tBRE(F%d_BODY)\n", f->id, f->id);
	} else {
		/* STEP 0 never ends in BASIC V2 */
		emit("\tBRI(F%d_BODY)\n", f->id);
	}
}

static void next_statement(void)
{
	char name[NAME];

	if (end_of_statement()) {
		next_one(0);
		return;
	}
	do {
		variable_name(name);
		next_one(name);
	} while (accept(','));
}

static void on_statement(void)
{
	uint32_t targets[64];
	int n = 0, gosub, i, end;
	int calls[64];

	value(expression(), 0);
	if (accept(K_GOSUB))
		gosub = 1;
	else if (accept(K_GOTO))
		gosub = 0;
	else if (accept(K_GO) && accept(K_TO))
		gosub = 0;
	else
		fail("expected GOTO or GOSUB after ON");
	do {
		if (n == 64)
			fail("too many line numbers after ON");
		targets[n++] = line_number();
	} while (accept(','));

	emit("\tEXT(S2, 'FLOOR \\eR0 \\eR0')\n");
	for (i = 0; i < n; ++i) {
		emit("\tSET(R1, %d)\n\tCMR(R0, R1)\n", i + 1);
		if (gosub) {
			calls[i] = new_label();
			emit("\tBRE(_%d)\n", calls[i]);
		} else {
			branch("BRE", targets[i]);
		}
	}
	if (gosub) {
		end = new_label();
		emit("\tBRI(_%d)\n", end);
		for (i = 0; i < n; ++i) {
			place(calls[i]);
			branch("BRS", targets[i]);
			emit("\tBRI(_%d)\n", end);
		}
		place(end);
	}
}

static void if_statement(int next_label)
{
	NODE *c = expression();
	char name[16];
	int go = 0;

	if (accept(K_GOTO)) {
		go = 1;
	} else if (accept(K_GO)) {
		expect(K_TO);
		go = 1;
	} else {
		expect(K_THEN);
	}
	if (go || is_digit(peek())) {
		/* IF ... THEN n, IF ... GOTO n */
		sprintf(name, "L%lu", (unsigned long)line_number());
		condition(c, 0, name, 1);
		return;
	}
	/* the rest of the line runs only if the condition holds */
	condition(c, 0, label_name(next_label, name), 0);
	statement(next_label);
}

static void skip_to_end_of_statement(void)
{
	int quoted = 0;

	while (pos < ntok && (quoted || tok[pos] != ':')) {
		if (tok[pos] == '"')
			quoted = !quoted;
		++pos;
	}
}

/* One statement, and those after it separated by ':' */
static void statement(int next_label)
{
	NODE *n;
	int t;

	for (;;) {
		while (accept(':'))
			;
		if (peek() == T_END)
			return;
		nnodes = 0;
		t = peek();
		if (t >= 256)
			++pos;
		switch (t) {
		case K_REM:
			pos = ntok;
			return;
		case K_DATA:
		case K_DIM:
		case K_DEF:
			/* handled before translating */
			skip_to_end_of_statement();
			break;
		case K_PRINT:
			print_statement();
			break;
		case K_INPUT:
			input_statement();
			break;
		case K_IF:
			if_statement(next_label);
			return;
		case K_GOTO:
			branch("BRI", line_number());
			break;
		case K_GO:
			expect(K_TO);
			branch("BRI", line_number());
			break;
		case K_GOSUB:
			branch("BRS", line_number());
			break;
		case K_RETURN:
			emit("\tRTN\n");
			break;
		case K_ON:
			on_statement();
			break;
		case K_FOR:
			for_statement();
			break;
		case K_NEXT:
			next_statement();
			break;
		case K_READ:
			if (!ndata)
				fail("READ, but the program has no DATA");
			used_read = 1;
			do {
				n = target();
				emit("\tBRS(_READ)\n");
				store(n, 1, 2);
			} while (accept(','));
			break;
		case K_RESTORE:
			if (!ndata)
				fail("RESTORE, but the program has no DATA");
			emit("\tSET(R0, D_0)\n\tSVD(R0, DATAPTR)\n");
			break;
		case K_END:
		case K_STOP:
			emit("\tESC\n");
			break;
		case K_POKE:
		case K_SYS:
		case K_WAIT:
			fail("%s is not supported: it reaches memory outside the data cells", token_name(t));
			break;
		case K_SCREEN:
			screen_statement();
			break;
		case K_PSET:
			draw_statement("PSET", 3);
			break;
		case K_LINE:
			draw_statement("LINE", 5);
			break;
		case K_FRAME:
			draw_statement("FRAME", 5);
			break;
		case K_RECT:
			draw_statement("RECT", 5);
			break;
		case K_CHAR:
			char_statement();
			break;
		case K_PSGINIT:
			used_psg = used_illegal = 1;
			emit("\tBRS(_PSGINIT)\n");
			break;
		case K_PSGFREQ:
			psg_statement("PSGFREQ");
			break;
		case K_PSGNOTE:
			psg_statement("PSGNOTE");
			break;
		case K_PSGVOL:
			psg_statement("PSGVOL");
			break;
		case K_PSGWAV:
			psg_statement("PSGWAV");
			break;
		case K_SLEEP:
			/* SLEEP alone is SLEEP 0 */
			if (end_of_statement())
				emit("\tSET(R0, 0)\n");
			else
				value(expression(), 0);
			used_sleep = used_illegal = 1;
			emit("\tBRS(_SLEEP)\n");
			break;
		case K_PSGPLAY:
			play_statement(0);
			break;
		case K_PSGCHORD:
			play_statement(1);
			break;
		case K_PSGPAN:
			psg_statement("PSGPAN");
			break;
		case K_OVAL:
			draw_statement("", 5);
			emit("\tBRS(_OVAL)\n");
			break;
		case K_RING:
			draw_statement("", 5);
			used_ring = 1;
			emit("\tBRS(_RING)\n");
			break;
		case K_LET:
			t = peek();
			/* fall through */
		default:
			if (extension("SHARE")) {
				share_statement();
				break;
			}
			if (extension("FETCH")) {
				fetch_statement();
				break;
			}
			if (!is_letter(t)) {
				if (t >= 256 && t < K_TAB)
					fail("%s is not supported", token_name(t));
				if (t >= 256)
					fail("expected a statement, found %s (BASIC V2 finds keywords inside names)",
						token_name(t));
				fail("expected a statement, found %s", token_name(t));
			}
			n = target();
			expect(K_EQ);
			value(expression(), 0);
			store(n, 0, 1);
			break;
		}
		if (!end_of_statement())
			fail("expected ':' or the end of the line, found %s", token_name(peek()));
	}
}

/* Before translating: DIM sizes and DATA values, anywhere in the program */

static void collect_dim(void)
{
	char name[NAME];
	NODE *e;
	ARRAY *a;
	int dims, size[MAX_ARGS], i;

	do {
		variable_name(name);
		expect('(');
		dims = 0;
		do {
			if (dims == MAX_ARGS)
				fail("too many dimensions");
			nnodes = 0;
			e = expression();
			if (e->kind != N_NUM || e->value < 0 || e->value % CMN_SCALE)
				fail("DIM needs whole number constants");
			size[dims++] = (int)(e->value / CMN_SCALE);
		} while (accept(','));
		expect(')');
		if (find_array(name))
			fail("%s() is dimensioned twice", name);
		a = add_array(name, dims);
		a->declared = 1;
		for (i = 0; i < dims; ++i)
			a->size[i] = size[i];
		if (array_cells(a) > 1664)
			fail("%s() has %ld elements, more than a job can hold", name, (long)array_cells(a));
	} while (accept(','));
}

static void collect_def(int line)
{
	FUNCTION *f;
	char name[NAME], param[NAME];
	int start;

	expect(K_FN);
	variable_name(name);
	if (integer(name))
		fail("FN%s can't be an integer function", name);
	if (find_function(name))
		fail("FN%s is defined twice", name);
	expect('(');
	variable_name(param);
	if (integer(param) || peek() != ')')
		fail("the parameter of FN%s must be a simple variable", name);
	expect(')');
	expect(K_EQ);
	start = pos;
	skip_to_end_of_statement();
	if (pos == start)
		fail("DEF FN%s has no expression", name);
	functions = (FUNCTION *)must(realloc(functions, (size_t)(nfunctions + 1) * sizeof(FUNCTION)));
	f = &functions[nfunctions++];
	strcpy(f->name, name);
	strcpy(f->param, param);
	f->line = line;
	f->start = start;
	f->end = pos;
}

/* Check a function's body by parsing it once, after all are collected,
   since one may call another defined later */
static void check_function(const FUNCTION *f)
{
	NODE *argument;

	tok = lines[f->line].tokens;
	ntok = f->end;
	pos = f->start;
	nnodes = 0;
	nbindings = 0;
	argument = node(N_NUM);
	bindings[nbindings].f = f;
	bindings[nbindings++].call = argument;
	expression();
	if (pos != ntok)
		fail("expected the end of DEF FN%s, found %s", f->name, token_name(peek()));
	nbindings = 0;
}

static void collect_data(void)
{
	int negative, start;
	int32_t v;

	do {
		negative = 0;
		start = pos;
		if (accept(K_MINUS) || accept('-'))
			negative = 1;
		else if (!accept(K_PLUS))
			accept('+');
		if (peek() == ',' || peek() == ':' || peek() == T_END) {
			v = 0;	/* an empty item reads as 0 */
		} else if (peek() == '"' || (!is_digit(peek()) && peek() != '.' && peek() != '$'
				&& peek() != '%')) {
			fail("DATA may hold only numbers here");
			v = 0;
		} else {
			v = literal();
		}
		(void)start;
		data = (int32_t *)must(realloc(data, (size_t)(ndata + 1) * sizeof(int32_t)));
		data[ndata++] = negative ? -v : v;
	} while (accept(','));
	if (!end_of_statement())
		fail("DATA may hold only numbers here");
}

/* DATA items are not crunched: spaces are kept, so drop them here */
static void collect(int i)
{
	int quoted = 0, k, j;

	tok = lines[i].tokens;
	ntok = lines[i].count;
	for (pos = 0; pos < ntok; ) {
		if (tok[pos] == '"')
			quoted = !quoted;
		if (quoted) {
			++pos;
			continue;
		}
		if (tok[pos] == K_REM)
			return;
		if (tok[pos] == K_DIM) {
			++pos;
			collect_dim();
			continue;
		}
		if (tok[pos] == K_DEF) {
			++pos;
			collect_def(i);
			continue;
		}
		if (tok[pos] == K_DATA) {
			++pos;
			/* remove spaces up to the end of the statement */
			for (k = j = pos; k < ntok && tok[k] != ':'; ++k)
				if (tok[k] != ' ')
					tok[j++] = tok[k];
			memmove(tok + j, tok + k, (size_t)(ntok - k + 1) * sizeof(int));
			ntok -= k - j;
			lines[i].count = ntok;
			/* uppercase letters in DATA, as in numbers like 1E3 */
			for (k = pos; k < ntok && tok[k] != ':'; ++k)
				tok[k] = upper(tok[k]);
			collect_data();
			continue;
		}
		++pos;
	}
}

/* Reading the source */

static void read_source(FILE *in)
{
	char text[MAX_TEXT + 2];
	int source_line = 0, t[MAX_TOKENS], n;
	const char *s;
	uint32_t number;
	size_t len;
	LINE *l;

	while (fgets(text, sizeof(text), in)) {
		++source_line;
		len = strlen(text);
		if (len && text[len - 1] != '\n' && !feof(in)) {
			fprintf(stderr, "%s:%d: line too long\n", source, source_line);
			++errors;
			return;
		}
		while (len && (text[len - 1] == '\n' || text[len - 1] == '\r'))
			text[--len] = '\0';
		for (s = text; *s == ' ' || *s == '\t'; ++s)
			;
		if (!*s)
			continue;
		if (!is_digit(*s)) {
			fprintf(stderr, "%s:%d: a BASIC line must start with its number\n", source,
				source_line);
			++errors;
			continue;
		}
		for (number = 0; is_digit(*s); ++s) {
			number = number * 10 + (uint32_t)(*s - '0');
			if (number > 63999)
				break;
		}
		if (number > 63999) {
			fprintf(stderr, "%s:%d: line number out of range\n", source, source_line);
			++errors;
			continue;
		}
		if (nlines && number <= lines[nlines - 1].number) {
			fprintf(stderr, "%s:%d: line %lu is not after line %lu\n", source, source_line,
				(unsigned long)number, (unsigned long)lines[nlines - 1].number);
			++errors;
			continue;
		}
		if ((n = crunch(s, t)) < 0) {
			fprintf(stderr, "%s:%d: line too long\n", source, source_line);
			++errors;
			continue;
		}
		lines = (LINE *)must(realloc(lines, (size_t)(nlines + 1) * sizeof(LINE)));
		l = &lines[nlines++];
		l->number = number;
		l->source_line = source_line;
		l->text = (char *)must(malloc(strlen(text) + 1));
		strcpy(l->text, text);
		l->count = n;
		l->tokens = (int *)must(malloc((size_t)(n + 1) * sizeof(int)));
		memcpy(l->tokens, t, (size_t)(n + 1) * sizeof(int));
	}
}

static void write_data(FILE *f)
{
	int i, j;

	fprintf(f, "\nRDT(VARIABLES)\n");
	if (ndata) {
		fprintf(f, "\tDEF(DATAPTR, D_0)\n");
		for (i = 0; i < ndata; ++i)
			fprintf(f, "\tDEF(D_%d, %s)\n", i, number_text(data[i]));
	}
	if (used_psg) {
		/* octave 4 from C, each voice's volume, then frequency */
		for (i = 0; i < 12; ++i)
			fprintf(f, "\tDEF(PSG_N%s%.0d, %s)\n", i ? "_" : "", i, octave4[i]);
		for (i = 0; i < 16; ++i)
			fprintf(f, "\tDEF(PSG_V%s%.0d, 63)\n", i ? "_" : "", i);
		fprintf(f, "PSG_F\tRES(16)\n");
	}
	if (used_oval)
		fprintf(f, "OVAL_W\tRES(1)\nOVAL_H\tRES(1)\nOVAL_G\tRES(1)\nOVAL_M\tRES(1)\nOVAL_L\tRES(1)\n");
	if (play_strings) {
		/* the player's settings, as after PSGINIT, then the strings */
		fprintf(f, "\tDEF(PLAY_O, 4)\n\tDEF(PLAY_T, 120)\n\tDEF(PLAY_L, 4)\n");
		fprintf(f, "\tDEF(PLAY_D, 0)\n\tDEF(PLAY_S, 1)\n");
		for (i = 0, j = 0; i < nplay; ++i) {
			if (play[i] == PLAY_START) {
				fprintf(f, "\tDEF(PLAY%d, %ld)\n", j++, (long)play[++i]);
				continue;
			}
			fprintf(f, "\tDEF(PLAY%d_%d, %ld)\n", j - 1, i, (long)play[i]);
		}
		fprintf(f, "PLAY_V\tRES(1)\nPLAY_P\tRES(1)\nPLAY_LAST\tRES(1)\n");
		fprintf(f, "PLAY_PASSED\tRES(1)\nPLAY_TARGET\tRES(1)\nPLAY_ON\tRES(1)\nPLAY_C\tRES(1)\n");
	}
	for (i = 0; i < nscalars; ++i)
		fprintf(f, "%s\tRES(1)%s%s\n", cell_label(0, scalars[i]),
			integer(scalars[i]) ? "\t\t; " : "", integer(scalars[i]) ? scalars[i] : "");
	for (i = 0; i < narrays; ++i) {
		fprintf(f, "%s\tRES(%ld)\t\t; %s(", cell_label(1, arrays[i].name),
			(long)array_cells(&arrays[i]), arrays[i].name);
		for (j = 0; j < arrays[i].dims; ++j)
			fprintf(f, "%s%d", j ? "," : "", arrays[i].size[j]);
		fprintf(f, ")\n");
	}
	for (i = 1; i <= for_ids; ++i) {
		if (limit_cell[i])
			fprintf(f, "F%d_LIMIT\tRES(1)\n", i);
		if (step_cell[i])
			fprintf(f, "F%d_STEP\tRES(1)\n", i);
	}
	fprintf(f, "END(VARIABLES)\n");
}

int main(int argc, char **argv)
{
	static const char *output;
	static char *made;
	static int checked;
	char *dot;
	FILE *in, *f;
	int i, next;

	for (i = 1; i < argc - 1; ++i) {
		if (!strcmp(argv[i], "-o") && i + 2 < argc)
			output = argv[++i];
		else
			break;
	}
	if (i != argc - 1 || argv[i][0] == '-') {
		fprintf(stderr, "usage: cmbasic [-o out.cmn] prog.bas\n");
		return 1;
	}
	source = argv[i];
	if (!output) {
		made = (char *)must(malloc(strlen(source) + 5));
		strcpy(made, source);
		dot = strrchr(made, '.');
		if (dot && !strchr(dot, '/'))
			*dot = '\0';
		strcat(made, ".cmn");
		output = made;
	}
	if (!(in = fopen(source, "r"))) {
		fprintf(stderr, "%s: cannot read\n", source);
		return 1;
	}
	current = -1;
	read_source(in);
	fclose(in);

	for (current = 0; current < nlines; ++current)
		if (!setjmp(bail))
			collect(current);
	/* static, so that longjmp from fail() leaves it as it was */
	for (checked = 0; checked < nfunctions; ++checked) {
		current = functions[checked].line;
		if (!setjmp(bail))
			check_function(&functions[checked]);
	}

	emit("; Translated from %s by cmbasic. Each BASIC line is followed by its code.\n\n",
		source);
	emit("RCD(BASIC)\n");
	for (current = 0; current < nlines; ++current) {
		emit("; %s\nL%lu\n", lines[current].text, (unsigned long)lines[current].number);
		tok = lines[current].tokens;
		ntok = lines[current].count;
		pos = 0;
		nbindings = 0;
		next = new_label();
		if (!setjmp(bail))
			statement(next);
		emit("_%d\n", next);
	}
	current = -1;
	for (i = 0; i < nloops; ++i) {
		fprintf(stderr, "%s: FOR %s has no NEXT\n", source, loops[i].name);
		++errors;
	}
	emit("_END\n\tESC\n");
	if (used_shrbad)
		emit("_SHRBAD\n\tEXT(S9, 'ABORT ?FETCH MISMATCH ERROR')\n");
	if (used_badsub)
		emit("_BADSUB\n\tEXT(S9, 'ABORT ?BAD SUBSCRIPT ERROR')\n");
	if (used_power) {
		/* a negative number to a fractional power, as in BASIC V2 */
		emit("_POWER\n\tTST(R0)\n\tBRP(_POWER1)\n\tBRZ(_POWER1)\n\tPSH(R2)\n\tSET(R2, 1)\n");
		emit("\tMOD(R2, R1, R2)\n\tTST(R2)\n\tPOP(R2)\n\tBRZ(_POWER1)\n\tBRI(_ILLQUAN)\n");
		emit("_POWER1\n\tBRI(POW)\n");
	}
	if (used_psg)
		psg_routines();
	if (play_strings)
		play_routines();
	if (used_oval)
		oval_routine();
	if (used_sleep) {
		/*
			SLEEP n, from 0 to 65535, waits for n + 1 ticks of S9's clock,
			which counts sixtieths to 65535 and starts again, so the ticks
			between reads are added up; YIELD lets other jobs run meanwhile
		*/
		emit("_SLEEP\n\tEXT(S2, 'FLOOR \\eR0 \\eR0')\n\tTST(R0)\n\tBRN(_ILLQUAN)\n");
		emit("\tSET(R1, 65535)\n\tCMR(R0, R1)\n\tBRG(_ILLQUAN)\n");
		emit("\tEXT(S9, 'TICKS \\eR1')\n\tSET(R2, 0)\n");
		emit("_SLEEP1\n\tEXT(S9, 'YIELD')\n\tEXT(S9, 'TICKS \\eR3')\n\tSUB(R4, R3, R1)\n");
		emit("\tTST(R4)\n\tBRP(_SLEEP2)\n\tBRZ(_SLEEP2)\n\tSET(R5, 65536)\n\tADD(R4, R4, R5)\n");
		emit("_SLEEP2\n\tADD(R2, R2, R4)\n\tCPR(R1, R3)\n\tCMR(R2, R0)\n");
		emit("\tBRL(_SLEEP1)\n\tBRE(_SLEEP1)\n\tRTN\n");
	}
	if (used_illegal)
		emit("_ILLQUAN\n\tEXT(S9, 'ABORT ?ILLEGAL QUANTITY ERROR')\n");
	if (used_read) {
		emit("_READ\n\tLDD(R0, DATAPTR)\n\tSET(R1, D_0 + %d)\n\tCMR(R0, R1)\n\tBRL(_READ1)\n",
			ndata);
		emit("\tEXT(S9, 'ABORT ?OUT OF DATA ERROR')\n");
		emit("_READ1\n\tLDI(R1, R0)\n\tINR(R0)\n\tSVD(R0, DATAPTR)\n\tRTN\n");
	}
	emit("END(BASIC)\n");
	/* each file once: COS, SIN and TAN share one */
	for (i = 0; i < 6; ++i)
		if (used_library[i] && !(i > 2 && i < 5 && (used_library[2] || (i == 4 && used_library[3]))))
			emit("INC('%s.cmn')\n", library[i]);
	if (used_power)
		emit("INC('pow.cmn')\n");

	if (errors) {
		fprintf(stderr, "%d error%s\n", errors, errors == 1 ? "" : "s");
		return 1;
	}
	if (!(f = fopen(output, "w"))) {
		fprintf(stderr, "%s: cannot write\n", output);
		return 1;
	}
	fputs(out, f);
	write_data(f);
	if (fclose(f)) {
		fprintf(stderr, "%s: write failed\n", output);
		remove(output);
		return 1;
	}
	free(made);
	return 0;
}
