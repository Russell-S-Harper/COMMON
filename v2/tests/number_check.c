/*
	Host-only check of src/number.c against a 64-bit reference. This file
	is not part of the portable sources and may use 64-bit types.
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
		CMN_MAX, -CMN_MAX, CMN_MAX - 1, 46341000, -46341000, 999, 1001};
	int32_t v;

	switch (next() % 4) {
		case 0: return edges[next() % (sizeof(edges) / sizeof(edges[0]))];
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

static void check(const char *op, int32_t a, int32_t b, int s, int32_t r, int es, int32_t er)
{
	if (s != es || (s != NUM_DIVZERO && r != er)) {
		if (failures++ < 20)
			printf("%s(%d, %d): got %d/%d, expected %d/%d\n", op, a, b, s, r, es, er);
	}
}

int main(void)
{
	long i, n = 2000000;
	int32_t a, b, r, er, back;
	int64_t sum, p;
	int s, es;
	char buf[CMN_FORMAT_LEN];
	const char *cp;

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

		/* format and parse round trip */
		cmn_format(a, buf);
		cp = buf;
		s = cmn_parse(&cp, &back);
		if (s != NUM_OK || back != a || *cp) {
			if (failures++ < 20)
				printf("round trip %d: '%s' gave %d/%d\n", a, buf, s, back);
		}
	}
	printf("%ld cases, %d failures\n", n, failures);
	return failures != 0;
}
