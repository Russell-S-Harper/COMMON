/*
	Host-only check of src/number.c against a 64-bit reference. This file
	is not part of the portable sources and may use 64-bit types.

	With -w file, it also writes the first cases with their reference
	results, for tests/number6502.c to check the 6502 build: records of
	an operation letter, a and b (4 bytes each, little-endian), the
	status and the result.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/number.h"

static uint64_t seed = 88172645463325252ULL;

static uint32_t next(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return (uint32_t)seed;
}

/* Random valid numbers, biased towards interesting magnitudes */
static int32_t pick(void)
{
	static const int32_t edges[] = {0, 1, -1, 500, -500, 1000, -1000, 1500, 2500,
		CMN_MAX, -CMN_MAX, CMN_MAX - 1, 46341000, -46341000, 999, 1001,
		32767, -32767, 32768, -32768, 65535, -65535, 65536, -65536};
	int32_t v;

	switch (next() % 5) {
		case 0: return edges[next() % (sizeof(edges) / sizeof(edges[0]))];
		case 4:
			/* whole numbers, for MUL and DIV's fast path: small, or of
			   any magnitude */
			v = (int32_t)(next() % (next() % 2 ? 21 : 2147484)) * CMN_SCALE;
			v = v > CMN_MAX ? CMN_MAX - CMN_MAX % CMN_SCALE : v;
			return next() % 2 ? -v : v;
		case 1: v = (int32_t)(next() % 2001) - 1000; break;
		case 2: v = (int32_t)(next() % 2000001) - 1000000; break;
		default: v = (int32_t)next(); break;
	}
	return v == CMN_INVALID ? 0 : v;
}

/* Divide a nonnegative 64-bit value, rounding half to even */
static int64_t round_div(int64_t n, int64_t d)
{
	int64_t q = n / d, r = n % d;

	if (2 * r > d || (2 * r == d && (q & 1)))
		++q;
	return q;
}

static int expect(int64_t q, int negative, int nonzero, int32_t *r)
{
	if (q > CMN_MAX) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = (int32_t)(negative ? -q : q);
	return nonzero && !q ? NUM_UNDERFLOW : NUM_OK;
}

static int failures;

/* Reference rounding of v to places using 64-bit arithmetic */
static int ref_sqrt(int32_t v, int32_t *r)
{
	uint64_t n, s, lo, hi;

	if (v < 0) {
		*r = CMN_INVALID;
		return NUM_DOMAIN;
	}
	n = (uint64_t)v * 1000;
	for (lo = 0, hi = 1 << 22; lo < hi; ) {	/* largest s with s*s <= n */
		s = (lo + hi + 1) / 2;
		if (s * s <= n) lo = s; else hi = s - 1;
	}
	s = lo;
	/* nearest: compare n with (s + 0.5)^2 = s*s + s + 0.25 */
	if (n > s * s + s)
		++s;
	*r = (int32_t)s;
	return NUM_OK;
}

static FILE *cases;
static long written;
#define WRITE_CASES	4000

static void put32(int32_t v)
{
	uint32_t u = (uint32_t)v;

	fputc((int)(u & 0xFF), cases);
	fputc((int)((u >> 8) & 0xFF), cases);
	fputc((int)((u >> 16) & 0xFF), cases);
	fputc((int)(u >> 24), cases);
}

static void check(const char *op, int32_t a, int32_t b, int s, int32_t r, int es, int32_t er)
{
	if (cases && written < WRITE_CASES * 22) {
		/* add sub mul div, % for mod, q for sqrt */
		fputc(op[0] == 'm' && op[1] == 'o' ? '%' : op[0] == 's' && op[1] == 'q' ? 'q' : op[0],
			cases);
		put32(a);
		put32(b);
		fputc(es, cases);
		put32(er);
		++written;
	}
	if (s != es || (s != NUM_DIVZERO && r != er)) {
		if (failures++ < 20)
			printf("%s(%d, %d): got %d/%d, expected %d/%d\n", op, a, b, s, r, es, er);
	}
}

int main(int argc, char **argv)
{
	long i, n = 2000000;
	int32_t a, b, r, er;
	int64_t sum, p;
	int s, es;

	if (argc == 3 && !strcmp(argv[1], "-w") && !(cases = fopen(argv[2], "wb"))) {
		perror(argv[2]);
		return 1;
	}
	for (i = 0; i < n; ++i) {
		a = pick();
		b = pick();

		sum = (int64_t)a + b;
		s = cmn_add(a, b, &r);
		es = (sum > CMN_MAX || sum < -CMN_MAX) ? NUM_OVERFLOW : NUM_OK;
		check("add", a, b, s, r, es, es ? CMN_INVALID : (int32_t)sum);

		sum = (int64_t)a - b;
		s = cmn_sub(a, b, &r);
		es = (sum > CMN_MAX || sum < -CMN_MAX) ? NUM_OVERFLOW : NUM_OK;
		check("sub", a, b, s, r, es, es ? CMN_INVALID : (int32_t)sum);

		p = (int64_t)a * b;
		s = cmn_mul(a, b, &r);
		es = expect(round_div(p < 0 ? -p : p, 1000), p < 0, a && b, &er);
		check("mul", a, b, s, r, es, er);

		s = cmn_div(a, b, &r);
		if (!b)
			es = NUM_DIVZERO, er = 0;
		else
			es = expect(round_div(llabs((int64_t)a) * 1000, llabs((int64_t)b)),
				(a < 0) != (b < 0), a != 0, &er);
		check("div", a, b, s, r, es, er);

		s = cmn_mod(a, b, &r);
		if (!b)
			es = NUM_DIVZERO, er = 0;
		else
			es = NUM_OK, er = a % b;
		check("mod", a, b, s, r, es, er);

		s = cmn_sqrt(a, &r);
		es = ref_sqrt(a, &er);
		check("sqrt", a, 0, s, r, es, er);
	}
	if (cases)
		fclose(cases);
	printf("%ld cases, %d failures\n", n, failures);
	return failures != 0;
}
