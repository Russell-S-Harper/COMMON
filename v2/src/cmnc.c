/*
	cmnc: compile COMMON source to byte code.

	usage: cmnc [-l] [-I dir]... [-o out.cbc] in.cmn

	-l	print a listing (offsets, bytes, source) to stdout
	-I	a directory to search for INC files, after the including
		file's own; ../lib next to cmnc is searched last
	-o	output file, default is the input name with .cbc

	A two pass assembler: pass 1 assigns label values, pass 2 emits.
	See ../README.md for the source syntax.
*/

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "number.h"
#include "opcodes.h"
#include "vm.h"

#define MAX_LINE	1024
#define MAX_ARGS	4
#define MAX_NAME	64
#define MAX_DEPTH	16
#define MAX_SIZE	0xFFFFUL
#define MAX_DIRS	8
#define MAX_INC		8	/* INC nesting depth */

/* Label kinds */
enum { K_CODE, K_DATA, K_RESERVED, K_STRING, K_CONST };

/* Sections and blocks */
enum { S_NONE, S_CODE, S_DATA };
enum { B_RCD, B_RDT, B_BGN };

/* Instruction forms */
enum { F_NONE, F_BR, F_PQ, F_SET, F_RD, F_R, F_RPQ, F_EXT };

typedef struct {
	char *name;
	int scope;
	int kind;
	uint32_t value;
	int line;	/* where it was defined, counting lines across files */
} LABEL;

typedef struct {
	const char *name;
	uint8_t op;
	int form;
} MNEMONIC;

static const MNEMONIC mnemonics[] = {
	{"ESC", OP_ESC, F_NONE}, {"RTN", OP_RTN, F_NONE},
	{"BRS", OP_BRS, F_BR}, {"BRI", OP_BRI, F_BR}, {"BRE", OP_BRE, F_BR},
	{"BRG", OP_BRG, F_BR}, {"BRL", OP_BRL, F_BR}, {"BRZ", OP_BRZ, F_BR},
	{"BRP", OP_BRP, F_BR}, {"BRN", OP_BRN, F_BR}, {"BRO", OP_BRO, F_BR},
	{"BRU", OP_BRU, F_BR},
	{"CPR", OP_CPR, F_PQ}, {"LDI", OP_LDI, F_PQ}, {"SVI", OP_SVI, F_PQ},
	{"CMR", OP_CMR, F_PQ},
	{"SET", OP_SET, F_SET}, {"LDD", OP_LDD, F_RD}, {"SVD", OP_SVD, F_RD},
	{"PSH", OP_PSH, F_R}, {"POP", OP_POP, F_R}, {"EXC", OP_EXC, F_R},
	{"INR", OP_INR, F_R}, {"DCR", OP_DCR, F_R}, {"TST", OP_TST, F_R},
	{"ADD", OP_ADD, F_RPQ}, {"SUB", OP_SUB, F_RPQ}, {"MUL", OP_MUL, F_RPQ},
	{"DIV", OP_DIV, F_RPQ}, {"MOD", OP_MOD, F_RPQ},
	{"EXT", OP_EXT, F_EXT},
	{0, 0, 0}
};

static const int arg_counts[] = {0, 1, 2, 2, 2, 1, 3, 2};

static LABEL *labels;
static int nlabels, alabels;

static struct {
	int type, scope;
	char name[MAX_NAME];
} blocks[MAX_DEPTH];
static int depth, next_scope, section;

static int pass, errors, line_no, order;
static const char *source;

/* INC: directories to search, files read in this pass, and the file the
   line just processed names */
static const char *dirs[MAX_DIRS];
static int ndirs, inc_depth;
static char **included;
static int nincluded, aincluded;
static char *pending;

static uint8_t *code;
static uint32_t code_len;
static int32_t *preset;
static uint32_t npreset, preset_total, nreserved, reserved_total;
static char *pool;
static uint32_t pool_len;
static long entry;

static void error(const char *fmt, ...)
{
	va_list ap;

	fprintf(stderr, "%s:%d: ", source, line_no);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	++errors;
}

static void *must_alloc(void *p)
{
	if (!p) {
		fprintf(stderr, "cmnc: out of memory\n");
		exit(1);
	}
	return p;
}

static int ident_start(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int ident_char(char c)
{
	return ident_start(c) || (c >= '0' && c <= '9');
}

static char *skip_ws(char *s)
{
	while (*s == ' ' || *s == '\t')
		++s;
	return s;
}

/* Copy an identifier into name, return pointer past it, or 0 if too long */
static char *read_ident(char *s, char *name)
{
	int i = 0;

	while (ident_char(*s)) {
		if (i == MAX_NAME - 1) {
			error("name too long");
			return 0;
		}
		name[i++] = *s++;
	}
	name[i] = '\0';
	return s;
}

static int is_ident(const char *s)
{
	if (!ident_start(*s))
		return 0;
	while (ident_char(*s))
		++s;
	return !*s;
}

/* Labels */

static int current_scope(void)
{
	return depth ? blocks[depth - 1].scope : 0;
}

static LABEL *find(const char *name, int scope)
{
	int i;

	for (i = 0; i < nlabels; ++i)
		if (labels[i].scope == scope && !strcmp(labels[i].name, name))
			return &labels[i];
	return 0;
}

/* Names starting with _ are local to the innermost block; search outwards */
static LABEL *lookup(const char *name)
{
	LABEL *l;
	int d;

	if (name[0] == '_')
		for (d = depth - 1; d >= 0; --d)
			if ((l = find(name, blocks[d].scope)) != 0)
				return l;
	return find(name, 0);
}

static void define(const char *name, int kind, uint32_t value)
{
	int scope = name[0] == '_' ? current_scope() : 0;
	LABEL *l = find(name, scope);

	if (pass == 2)
		return;
	if (l) {
		error("'%s' is already defined", name);
		return;
	}
	if (nlabels == alabels) {
		alabels = alabels ? alabels * 2 : 64;
		labels = (LABEL *)must_alloc(realloc(labels, alabels * sizeof(LABEL)));
	}
	l = &labels[nlabels++];
	l->name = (char *)must_alloc(malloc(strlen(name) + 1));
	strcpy(l->name, name);
	l->scope = scope;
	l->kind = kind;
	l->value = value;
	l->line = order;
}

/* Resolve a label of the wanted kind; 0 is returned during pass 1 for
   labels not yet defined */
static int resolve(const char *name, int kind, uint32_t *value)
{
	static const char *const kinds[] = {"code", "data", "data", "string", "constant"};
	LABEL *l;

	*value = 0;
	if (!is_ident(name)) {
		error("expected a %s label, found '%s'", kinds[kind], name);
		return 0;
	}
	l = lookup(name);
	if (!l) {
		if (pass == 2) {
			error("'%s' is not defined", name);
			return 0;
		}
		return 1;
	}
	if (l->kind == K_RESERVED) {
		if (kind != K_DATA) {
			error("'%s' is not a %s label", name, kinds[kind]);
			return 0;
		}
		*value = preset_total + l->value;
		return 1;
	}
	if (l->kind != kind) {
		error("'%s' is not a %s label", name, kinds[kind]);
		return 0;
	}
	*value = l->value;
	return 1;
}

/* Operands */

static int reg(const char *s)
{
	if (s[0] == 'R' && s[1] >= '0' && s[1] <= '9' && !s[2])
		return s[1] - '0';
	error("expected a register R0-R9, found '%s'", s);
	return 0;
}

/* System functions S0-S9, as documented; S10-S15 are accepted, kept in
   reserve. There are no user functions, so that every program uses
   only the functions built into the interpreter */
static int function(const char *s)
{
	int n = -1;

	if (s[0] == 'S' && s[1] >= '0' && s[1] <= '9' && !s[2])
		n = s[1] - '0';
	else if (s[0] == 'S' && s[1] == '1' && s[2] >= '0' && s[2] <= '5' && !s[3])
		n = 10 + s[2] - '0';
	if (n < 0) {
		error("expected a system function S0-S9, found '%s'", s);
		return 0;
	}
	if (!cmn_functions[n]) {
		error("there is no system function %s", s);
		return 0;
	}
	return n;
}

/*
	Expressions: + - * / % with the usual precedence, unary - and +,
	parentheses, number literals, constants, and data labels (their cell
	index). Arithmetic is the interpreter's own, so a constant expression
	gives exactly what the same calculation would at run time. A % or &
	where an operand is expected starts a binary or octal literal.
*/

static const char *ep, *etext;	/* cursor and whole expression */
static int ebad;		/* an error was reported for this expression */
static int econst;		/* only numbers and earlier constants allowed */

static void eerror(const char *fmt, const char *name)
{
	char msg[MAX_LINE];

	if (ebad)
		return;
	ebad = 1;
	sprintf(msg, fmt, name);
	error("%s in expression '%s'", msg, etext);
}

static void ews(void)
{
	while (*ep == ' ' || *ep == '\t')
		++ep;
}

/* Check the status of an arithmetic operation */
static int32_t result(int status, int32_t r)
{
	switch (status) {
		case NUM_OVERFLOW: eerror("overflow%s", ""); return 0;
		case NUM_UNDERFLOW: eerror("result rounds to zero%s", ""); return 0;
		case NUM_DIVZERO: eerror("division by zero%s", ""); return 0;
	}
	return r;
}

static int32_t expr(void);

static int32_t primary(void)
{
	char name[MAX_NAME];
	const char *p;
	LABEL *l;
	uint32_t v;
	int32_t r = 0;
	int i = 0;

	ews();
	if (*ep == '(') {
		++ep;
		r = expr();
		ews();
		if (*ep != ')') {
			eerror("missing ')'%s", "");
			return 0;
		}
		++ep;
		return r;
	}
	if ((*ep >= '0' && *ep <= '9') || *ep == '$' || *ep == '&' || *ep == '%') {
		p = ep;
		switch (cmn_parse(&p, &r)) {
			case NUM_OK: ep = p; return r;
			case NUM_OVERFLOW: eerror("number out of range%s", ""); return 0;
			case NUM_PRECISION: eerror("too many fraction digits%s", ""); return 0;
		}
		eerror("bad number%s", "");
		return 0;
	}
	if (!ident_start(*ep)) {
		eerror("expected a number%s", "");
		return 0;
	}
	while (ident_char(*ep)) {
		if (i == MAX_NAME - 1) {
			eerror("name too long%s", "");
			return 0;
		}
		name[i++] = *ep++;
	}
	name[i] = '\0';

	l = lookup(name);
	if (l && l->kind == K_CONST) {
		/* constants must be defined before they are used */
		if (l->line >= order) {
			eerror("'%s' is used before its definition", name);
			return 0;
		}
		return (int32_t)l->value;
	}
	if (econst) {
		eerror(l ? "'%s' is not a constant; only numbers and constants defined earlier are allowed"
			: "'%s' is not a constant defined earlier", name);
		return 0;
	}
	if (!l) {
		if (pass == 2)
			eerror("'%s' is not defined", name);
		return 0;
	}
	if (l->kind != K_DATA && l->kind != K_RESERVED) {
		eerror("'%s' is not a number, constant or data label", name);
		return 0;
	}
	resolve(name, K_DATA, &v);
	return (int32_t)v * CMN_SCALE;
}

static int32_t unary(void)
{
	ews();
	if (*ep == '-') {
		++ep;
		return -unary();
	}
	if (*ep == '+') {
		++ep;
		return unary();
	}
	return primary();
}

static int32_t term(void)
{
	int32_t r = unary(), b, t = 0;
	int st;
	char op;

	for (;;) {
		ews();
		op = *ep;
		if (op != '*' && op != '/' && op != '%')
			return r;
		++ep;
		b = unary();
		if (ebad)
			return 0;
		/* separate statements: t must be set before result reads it */
		st = op == '*' ? cmn_mul(r, b, &t) : op == '/' ? cmn_div(r, b, &t) : cmn_mod(r, b, &t);
		r = result(st, t);
	}
}

static int32_t expr(void)
{
	int32_t r = term(), b, t = 0;
	int st;
	char op;

	for (;;) {
		ews();
		op = *ep;
		if (op != '+' && op != '-')
			return r;
		++ep;
		b = term();
		if (ebad)
			return 0;
		st = op == '+' ? cmn_add(r, b, &t) : cmn_sub(r, b, &t);
		r = result(st, t);
	}
}

/* Evaluate an expression; with constant_only, data labels are not allowed */
static int32_t value(const char *s, int constant_only)
{
	int32_t r;

	ep = etext = s;
	ebad = 0;
	econst = constant_only;
	r = expr();
	ews();
	if (*ep)
		eerror(*ep == ')' ? "unbalanced ')'%s" : "unexpected text%s", "");
	return ebad ? 0 : r;
}

/* Add a quoted string to the pool, returning its offset */
static uint32_t string(const char *s)
{
	uint32_t start = pool_len;
	char quote = *s++, c;
	const char *p;
	CMN_REF ref;

	if (pass == 1)
		pool = (char *)must_alloc(realloc(pool, pool_len + strlen(s) + 1));
	for (; *s && *s != quote; ++s) {
		c = *s;
		if (c == '\\') {
			switch (*++s) {
				case 'n': c = '\n'; break;
				case 't': c = '\t'; break;
				case 'r': c = '\r'; break;
				case 'e': c = CMN_ESCAPE; break;
				case '\\': case '\'': case '"': c = *s; break;
				default:
					error("unknown escape '\\%c'", *s);
					return start;
			}
		} else if (c == CMN_ESCAPE) {
			error("use \\e for the escape character");
			return start;
		}
		pool[pool_len++] = c;
	}
	if (*s != quote || s[1]) {
		error("badly quoted string");
		return start;
	}
	pool[pool_len++] = '\0';

	/* Register references: \e [,] [width] [.places] letter digit */
	for (p = pool + start; *p; )
		if (*p != CMN_ESCAPE)
			++p;
		else if (cmn_reference(&p, &ref)) {
			error("\\e must be followed by [,][width][.places], a letter, and a register digit");
			break;
		}
	return start;
}

static int quoted(const char *s)
{
	return *s == '\'' || *s == '"';
}

/* Emitting */

static void emit(uint32_t b)
{
	if (code_len >= MAX_SIZE) {
		if (code_len++ == MAX_SIZE)
			error("code too large");
		return;
	}
	if (pass == 2)
		code[code_len] = (uint8_t)b;
	++code_len;
}

static void emit16(uint32_t w)
{
	emit(w & 0xFF);
	emit((w >> 8) & 0xFF);
}

static void instruction(const MNEMONIC *m, char **args, int nargs)
{
	uint32_t start = code_len, v;
	int32_t n;
	long offset;

	if (nargs != arg_counts[m->form]) {
		error("%s takes %d argument%s", m->name, arg_counts[m->form],
			arg_counts[m->form] == 1 ? "" : "s");
		return;
	}
	switch (m->form) {
		case F_NONE:
			emit(m->op);
			break;
		case F_BR:
			emit(m->op);
			resolve(args[0], K_CODE, &v);
			offset = (long)v - (long)(start + 3);
			if (pass == 2 && (offset < -32768L || offset > 32767L))
				error("branch to '%s' is too far", args[0]);
			emit16((uint32_t)offset & 0xFFFF);
			break;
		case F_PQ:
			emit(m->op);
			emit(reg(args[0]) * 16 + reg(args[1]));
			break;
		case F_SET:
			emit(m->op + reg(args[0]));
			n = value(args[1], 0);
			emit16((uint32_t)n & 0xFFFF);
			emit16(((uint32_t)n >> 16) & 0xFFFF);
			break;
		case F_RD:
			/* a data label, or an expression giving a cell index */
			emit(m->op + reg(args[0]));
			n = value(args[1], 0);
			if (n < 0 || n % CMN_SCALE)
				error("data index must be a whole number, not negative");
			else if (pass == 2 && (uint32_t)(n / CMN_SCALE) >= preset_total + reserved_total)
				error("data index %ld is out of range", (long)(n / CMN_SCALE));
			emit16((uint32_t)(n / CMN_SCALE));
			break;
		case F_R:
			emit(m->op + reg(args[0]));
			break;
		case F_RPQ:
			emit(m->op + reg(args[0]));
			emit(reg(args[1]) * 16 + reg(args[2]));
			break;
		case F_EXT:
			n = function(args[0]);
			emit(m->op + (uint32_t)n);
			if (quoted(args[1]))
				v = string(args[1]);
			else
				resolve(args[1], K_STRING, &v);
			emit16(v);
			/* Check the string by calling the function without a vm */
			if (pass == 2 && !errors && (n = cmn_functions[n](0, pool + v)) != 0)
				error("%s for %s", cmn_error(n), args[0]);
			break;
	}
}

/* Directives */

static void open_block(int type, const char *name)
{
	if (!is_ident(name)) {
		error("expected a block name, found '%s'", name);
		return;
	}
	if (depth == MAX_DEPTH) {
		error("blocks nested too deeply");
		return;
	}
	/* A block named _ or _x defined at the top level is anonymous */
	if (!(name[0] == '_' && !depth))
		define(name, section == S_DATA ? K_DATA : K_CODE,
			section == S_DATA ? npreset : code_len);
	blocks[depth].type = type;
	blocks[depth].scope = ++next_scope;
	strcpy(blocks[depth].name, name);
	++depth;
}

static void directive(const char *d, const char *label, char **args, int nargs)
{
	int32_t n;

	if (nargs != ((strcmp(d, "DEF") && strcmp(d, "EQU")) ? 1 : 2)) {
		error("wrong number of arguments for %s", d);
		return;
	}
	if (!strcmp(d, "RCD") || !strcmp(d, "RDT")) {
		if (depth) {
			error("%s must not be inside another block", d);
			return;
		}
		section = d[2] == 'D' ? S_CODE : S_DATA;
		if (section == S_CODE && entry < 0)
			entry = (long)code_len;
		open_block(section == S_CODE ? B_RCD : B_RDT, args[0]);
	} else if (!strcmp(d, "BGN")) {
		if (!depth)
			error("BGN must be inside RCD or RDT");
		else
			open_block(B_BGN, args[0]);
	} else if (!strcmp(d, "END")) {
		if (!depth || strcmp(blocks[depth - 1].name, args[0]))
			error("END(%s) does not match the open block", args[0]);
		else if (--depth == 0)
			section = S_NONE;
	} else if (!strcmp(d, "EQU")) {
		/* defined even after an error, to avoid more errors later */
		if (!is_ident(args[0]))
			error("expected a constant name, found '%s'", args[0]);
		else
			define(args[0], K_CONST, (uint32_t)value(args[1], 1));
	} else if (section != S_DATA) {
		error("%s must be inside RDT", d);
	} else if (!strcmp(d, "DEF")) {
		if (!is_ident(args[0])) {
			error("expected a label, found '%s'", args[0]);
		} else if (quoted(args[1])) {
			define(args[0], K_STRING, string(args[1]));
		} else {
			n = value(args[1], 0);
			if (pass == 2)
				preset[npreset] = n;
			define(args[0], K_DATA, npreset);
			++npreset;
		}
	} else {
		n = value(args[0], 1);
		if (n <= 0 || n % CMN_SCALE) {
			error("RES needs a positive whole number of cells");
			return;
		}
		if (*label)
			define(label, K_RESERVED, nreserved);
		nreserved += (uint32_t)(n / CMN_SCALE);
	}
}

/* Split "a, b, c)" in place into args; returns pointer past ')' */
static char *split(char *s, char **args, int *nargs)
{
	char *start = skip_ws(s), *end, quote = 0;
	int nested = 0;

	*nargs = 0;
	if (*start == ')')
		return start + 1;
	for (s = start; *s; ++s) {
		if (quote) {
			if (*s == '\\' && s[1])
				++s;
			else if (*s == quote)
				quote = 0;
			continue;
		}
		if (*s == '\'' || *s == '"') {
			quote = *s;
		} else if (*s == '(') {
			++nested;
		} else if (*s == ')' && nested) {
			--nested;
		} else if ((*s == ',' && !nested) || *s == ')') {
			if (*nargs == MAX_ARGS) {
				error("too many arguments");
				return 0;
			}
			for (end = s; end > start && (end[-1] == ' ' || end[-1] == '\t'); --end)
				;
			args[(*nargs)++] = start;
			if (*s == ')') {
				*end = '\0';
				return s + 1;
			}
			*end = '\0';
			start = skip_ws(s + 1);
			s = start - 1;
		}
	}
	error("missing ')'");
	return 0;
}

/* INC('file'): find the file, to be read once the INC line is done */
static void include(const char *label, char **args, int nargs)
{
	const char *base = strrchr(source, '/');
	size_t n, length;
	char *path;
	FILE *f;
	int i;

	if (*label) {
		error("label '%s' is not allowed before INC", label);
		return;
	}
	if (nargs != 1 || !quoted(args[0])) {
		error("INC needs a file name in quotes");
		return;
	}
	n = strlen(args[0]);
	if (n < 3 || args[0][n - 1] != args[0][0] || strpbrk(args[0] + 1, "\\'\"") != args[0] + n - 1) {
		error("INC needs a file name in quotes");
		return;
	}
	if (depth) {
		error("INC must not be inside a block");
		return;
	}
	if (inc_depth == MAX_INC) {
		error("INC nested too deeply");
		return;
	}
	length = n - 2;
	/* the including file's directory, then each -I directory */
	for (i = -1; i < ndirs; ++i) {
		if (args[0][1] == '/' && i >= 0)
			break;
		if (args[0][1] == '/') {
			path = (char *)must_alloc(malloc(length + 1));
			*path = '\0';
		} else if (i < 0) {
			n = base ? (size_t)(base - source) + 1 : 0;
			path = (char *)must_alloc(malloc(n + length + 1));
			memcpy(path, source, n);
			path[n] = '\0';
		} else {
			path = (char *)must_alloc(malloc(strlen(dirs[i]) + length + 2));
			strcpy(path, dirs[i]);
			strcat(path, "/");
		}
		strncat(path, args[0] + 1, length);
		if ((f = fopen(path, "r")) != 0) {
			fclose(f);
			/* a file is read once, however often it is included */
			for (i = 0; i < nincluded; ++i)
				if (!strcmp(included[i], path)) {
					free(path);
					return;
				}
			if (nincluded == aincluded) {
				aincluded = aincluded ? aincluded * 2 : 8;
				included = (char **)must_alloc(realloc(included, aincluded * sizeof(char *)));
			}
			included[nincluded++] = path;
			pending = path;
			return;
		}
		free(path);
	}
	error("cannot find %s", args[0]);
}

static void process(char *line)
{
	char label[MAX_NAME] = "", name[MAX_NAME] = "", *args[MAX_ARGS], *s = line;
	const MNEMONIC *m;
	int nargs = 0;

	/* A name in column 0 is a label, unless it is directly followed by '('
	   as in RCD(NAME) */
	if (ident_start(*s)) {
		if (!(s = read_ident(s, label)))
			return;
		if (*s == '(') {
			s = line;
			*label = '\0';
		} else if (*s == ':') {
			++s;
		}
	} else if (*s && *s != ' ' && *s != '\t' && *s != ';') {
		error("unexpected '%c'", *s);
		return;
	}
	s = skip_ws(s);
	if (*s && *s != ';') {
		if (!ident_start(*s)) {
			error("expected an instruction");
			return;
		}
		if (!(s = read_ident(s, name)))
			return;
		s = skip_ws(s);
		if (*s == '(' && !(s = split(s + 1, args, &nargs)))
			return;
		s = skip_ws(s);
		if (*s && *s != ';') {
			error("unexpected text '%s'", s);
			return;
		}
	}

	if (!*name) {
		if (*label) {
			if (section == S_CODE)
				define(label, K_CODE, code_len);
			else
				error("label '%s' must be in code, or on the same line as RES", label);
		}
		return;
	}

	for (m = mnemonics; m->name; ++m)
		if (!strcmp(m->name, name))
			break;
	if (m->name) {
		if (section != S_CODE) {
			error("%s must be inside RCD", name);
			return;
		}
		if (*label)
			define(label, K_CODE, code_len);
		instruction(m, args, nargs);
		return;
	}
	if (!strcmp(name, "INC")) {
		include(label, args, nargs);
		return;
	}
	if (strcmp(name, "RCD") && strcmp(name, "RDT") && strcmp(name, "BGN")
			&& strcmp(name, "END") && strcmp(name, "DEF") && strcmp(name, "RES")
			&& strcmp(name, "EQU")) {
		error("unknown instruction '%s'", name);
		return;
	}
	if (*label && strcmp(name, "RES")) {
		error("label '%s' is not allowed before %s", label, name);
		return;
	}
	directive(name, label, args, nargs);
}

static void list(const char *line, uint32_t c0, uint32_t d0, uint32_t s0)
{
	char prefix[32] = "";
	uint32_t i;
	int n = 0;

	if (code_len > c0) {
		n = sprintf(prefix, "%04lX ", (unsigned long)c0);
		for (i = c0; i < code_len && i < c0 + 5; ++i)
			n += sprintf(prefix + n, " %02X", code[i]);
	} else if (npreset > d0) {
		sprintf(prefix, "D%04lu  %08lX", (unsigned long)d0, (unsigned long)(uint32_t)preset[d0]);
	} else if (pool_len > s0) {
		sprintf(prefix, "S%04lX", (unsigned long)s0);
	}
	printf("%-21s %s\n", prefix, line);
}

/* Process a source file, and the files it includes in turn */
static void read_source(const char *path, int listing)
{
	char line[MAX_LINE + 2], copy[MAX_LINE + 2];
	const char *outer = source;
	int outer_line = line_no;
	uint32_t c0, d0, s0;
	size_t n;
	FILE *in = fopen(path, "r");

	if (!in) {
		error("cannot read %s", path);
		return;
	}
	source = path;
	line_no = 0;
	++inc_depth;
	while (fgets(line, sizeof(line), in)) {
		++line_no;
		++order;
		n = strlen(line);
		if (n > MAX_LINE) {
			error("line too long");
			while (n && line[n - 1] != '\n' && fgets(line, sizeof(line), in))
				n = strlen(line);
			continue;
		}
		while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
			line[--n] = '\0';
		strcpy(copy, line);
		c0 = code_len;
		d0 = npreset;
		s0 = pool_len;
		process(line);
		if (listing)
			list(copy, c0, d0, s0);
		if (pending) {
			path = pending;
			pending = 0;
			read_source(path, listing);
		}
	}
	fclose(in);
	/* back in the including file; the top file keeps its last line for
	   the errors found at the end */
	if (--inc_depth) {
		source = outer;
		line_no = outer_line;
	}
}

static void run_pass(const char *path, int listing)
{
	int i;

	line_no = order = depth = next_scope = 0;
	section = S_NONE;
	code_len = npreset = nreserved = pool_len = 0;
	entry = -1;
	for (i = 0; i < nincluded; ++i)
		free(included[i]);
	/* the top file counts as included, so it can't include itself */
	if (!aincluded) {
		aincluded = 8;
		included = (char **)must_alloc(malloc(aincluded * sizeof(char *)));
	}
	included[0] = (char *)must_alloc(malloc(strlen(path) + 1));
	strcpy(included[0], path);
	nincluded = 1;

	read_source(path, listing);

	if (depth)
		error("missing END(%s)", blocks[depth - 1].name);
	if (entry < 0)
		error("no RCD block");
	else if ((uint32_t)entry >= code_len)
		error("the first RCD block has no code");
	if (npreset + nreserved > MAX_SIZE)
		error("too much data");
	if (pool_len > MAX_SIZE)
		error("too many strings");
}

static int write_output(const char *name)
{
	uint8_t header[CMN_HEADER];
	FILE *out = fopen(name, "wb");
	uint32_t i, v;
	int ok;

	if (!out) {
		fprintf(stderr, "%s: cannot write\n", name);
		return 0;
	}
	memset(header, 0, sizeof(header));
	header[0] = CMN_MAGIC0;
	header[1] = CMN_MAGIC1;
	header[2] = CMN_MAGIC2;
	header[3] = CMN_VERSION;
#define PUT16(o, w)	(header[o] = (uint8_t)((w) & 0xFF), header[(o) + 1] = (uint8_t)(((w) >> 8) & 0xFF))
	PUT16(4, code_len);
	PUT16(6, (uint32_t)entry);
	PUT16(8, npreset);
	PUT16(10, nreserved);
	PUT16(12, pool_len);
	ok = fwrite(header, 1, sizeof(header), out) == sizeof(header);
	ok = ok && fwrite(code, 1, code_len, out) == code_len;
	for (i = 0; ok && i < npreset; ++i) {
		v = (uint32_t)preset[i];
		ok = putc((int)(v & 0xFF), out) != EOF && putc((int)((v >> 8) & 0xFF), out) != EOF
			&& putc((int)((v >> 16) & 0xFF), out) != EOF && putc((int)(v >> 24), out) != EOF;
	}
	ok = ok && fwrite(pool, 1, pool_len, out) == pool_len;
	ok = (fclose(out) == 0) && ok;
	if (!ok) {
		fprintf(stderr, "%s: write failed\n", name);
		remove(name);
	}
	return ok;
}

int main(int argc, char **argv)
{
	const char *output = 0;
	char *made = 0, *dot, *lib = 0;
	int listing = 0, i;
	uint32_t bytes;
	FILE *in;

	for (i = 1; i < argc - 1; ++i) {
		if (!strcmp(argv[i], "-l"))
			listing = 1;
		else if (!strcmp(argv[i], "-o") && i + 2 < argc)
			output = argv[++i];
		else if (!strcmp(argv[i], "-I") && i + 2 < argc && ndirs < MAX_DIRS - 1)
			dirs[ndirs++] = argv[++i];
		else
			break;
	}
	if (i != argc - 1 || argv[i][0] == '-') {
		fprintf(stderr, "usage: %s [-l] [-I dir]... [-o out.cbc] in.cmn\n", argv[0]);
		return 1;
	}
	/* the library next to cmnc: bin/cmnc searches bin/../lib */
	if ((dot = strrchr(argv[0], '/')) != 0) {
		lib = (char *)must_alloc(malloc((size_t)(dot - argv[0]) + 8));
		memcpy(lib, argv[0], (size_t)(dot - argv[0]) + 1);
		strcpy(lib + (dot - argv[0]) + 1, "../lib");
		dirs[ndirs++] = lib;
	}
	source = argv[i];
	if (!output) {
		made = (char *)must_alloc(malloc(strlen(source) + 5));
		strcpy(made, source);
		dot = strrchr(made, '.');
		if (dot && !strchr(dot, '/'))
			*dot = '\0';
		strcat(made, ".cbc");
		output = made;
	}

	in = fopen(source, "r");
	if (!in) {
		fprintf(stderr, "%s: cannot read\n", source);
		return 1;
	}
	fclose(in);
	code = (uint8_t *)must_alloc(malloc(MAX_SIZE));

	pass = 1;
	run_pass(source, 0);
	if (!errors) {
		preset_total = npreset;
		reserved_total = nreserved;
		preset = (int32_t *)must_alloc(malloc((npreset ? npreset : 1) * sizeof(int32_t)));
		pass = 2;
		run_pass(source, listing);
	}

	/* the program must fit in a job: see CMN_JOB_BYTES in opcodes.h */
	if (!errors) {
		bytes = CMN_JOB_BYTES(CMN_HEADER + code_len + 4 * (uint32_t)npreset + pool_len,
			(uint32_t)npreset + nreserved);
		if (listing)
			printf("job: %lu of %lu bytes\n", (unsigned long)bytes, (unsigned long)CMN_JOB_SPACE);
		if (bytes > CMN_JOB_SPACE) {
			fprintf(stderr, "%s: program too large for a job: it needs %lu bytes, a job holds %lu\n",
				source, (unsigned long)bytes, (unsigned long)CMN_JOB_SPACE);
			++errors;
		}
	}

	if (errors || !write_output(output)) {
		if (errors)
			fprintf(stderr, "%d error%s\n", errors, errors == 1 ? "" : "s");
		return 1;
	}
	free(made);
	free(lib);
	return 0;
}
