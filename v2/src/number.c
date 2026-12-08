#include "number.h"

/* Unsigned 64-bit quantity built from two 32-bit halves */
typedef struct {
	uint32_t hi, lo;
} U64;

static uint32_t magnitude(int32_t a)
{
	return a < 0 ? (uint32_t)-a : (uint32_t)a;
}

/* r = a * b */
static void mul32(uint32_t a, uint32_t b, U64 *r)
{
	uint32_t a0 = a & 0xFFFFUL, a1 = a >> 16;
	uint32_t b0 = b & 0xFFFFUL, b1 = b >> 16;
	uint32_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
	uint32_t mid = (p00 >> 16) + (p01 & 0xFFFFUL) + (p10 & 0xFFFFUL);

	r->lo = (p00 & 0xFFFFUL) | (mid << 16);
	r->hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
}

/* n = n / d, returns n % d; d must be nonzero */
static uint32_t divmod64(U64 *n, uint32_t d)
{
	uint32_t rem = 0, carry;
	int i;

	for (i = 0; i < 64; ++i) {
		carry = rem >> 31;
		rem = (rem << 1) | (n->hi >> 31);
		n->hi = (n->hi << 1) | (n->lo >> 31);
		n->lo <<= 1;
		if (carry || rem >= d) {
			rem -= d;
			n->lo |= 1;
		}
	}
	return rem;
}

/* Round q up if the remainder is more than half, or exactly half and q is odd
   (banker's rounding). twice_rem and d are compared as 2*rem vs divisor. */
static void round_even(U64 *q, uint32_t twice_rem, uint32_t d)
{
	if (twice_rem > d || (twice_rem == d && (q->lo & 1))) {
		if (++q->lo == 0)
			++q->hi;
	}
}

/* Apply sign, check range */
static int finish(const U64 *q, int negative, int nonzero_operands, int32_t *r)
{
	if (q->hi || q->lo > (uint32_t)CMN_MAX) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = negative ? -(int32_t)q->lo : (int32_t)q->lo;
	return (nonzero_operands && !q->lo) ? NUM_UNDERFLOW : NUM_OK;
}

int cmn_add(int32_t a, int32_t b, int32_t *r)
{
	if (b > 0 ? a > CMN_MAX - b : a < -CMN_MAX - b) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = a + b;
	return NUM_OK;
}

int cmn_sub(int32_t a, int32_t b, int32_t *r)
{
	if (b < 0 ? a > CMN_MAX + b : a < -CMN_MAX + b) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = a - b;
	return NUM_OK;
}

int cmn_mul(int32_t a, int32_t b, int32_t *r)
{
	U64 q;
	uint32_t rem;

	if (!a || !b) {
		*r = 0;
		return NUM_OK;
	}
	mul32(magnitude(a), magnitude(b), &q);
	rem = divmod64(&q, (uint32_t)CMN_SCALE);
	round_even(&q, rem * 2, (uint32_t)CMN_SCALE);
	return finish(&q, (a < 0) != (b < 0), 1, r);
}

int cmn_div(int32_t a, int32_t b, int32_t *r)
{
	U64 q;
	uint32_t d, rem;

	if (!b)
		return NUM_DIVZERO;
	if (!a) {
		*r = 0;
		return NUM_OK;
	}
	d = magnitude(b);
	mul32(magnitude(a), (uint32_t)CMN_SCALE, &q);
	rem = divmod64(&q, d);
	/* rem < d <= CMN_MAX, so 2 * rem cannot wrap */
	round_even(&q, rem * 2, d);
	return finish(&q, (a < 0) != (b < 0), 1, r);
}

/* Sign of the result follows the dividend, as in C: 7 % -2 = 1, -7 % 2 = -1 */
int cmn_mod(int32_t a, int32_t b, int32_t *r)
{
	uint32_t m;

	if (!b)
		return NUM_DIVZERO;
	m = magnitude(a) % magnitude(b);
	*r = a < 0 ? -(int32_t)m : (int32_t)m;
	return NUM_OK;
}

static int digit_value(char c, int base)
{
	int v;

	if (c >= '0' && c <= '9')
		v = c - '0';
	else if (c >= 'A' && c <= 'F')
		v = c - 'A' + 10;
	else if (c >= 'a' && c <= 'f')
		v = c - 'a' + 10;
	else
		return -1;
	return v < base ? v : -1;
}

int cmn_parse(const char **sp, int32_t *r)
{
	const char *s = *sp;
	int negative = 0, base = 10, d, digits;
	uint32_t ip = 0, frac = 0, num = 0, den = 1;

	if (*s == '-' || *s == '+')
		negative = *s++ == '-';
	switch (*s) {
		case '$': base = 16; ++s; break;
		case '&': base = 8; ++s; break;
		case '%': base = 2; ++s; break;
	}

	/* Integer part */
	for (digits = 0; (d = digit_value(*s, base)) >= 0; ++s, ++digits) {
		if (ip > ((uint32_t)(CMN_MAX / CMN_SCALE) - (uint32_t)d) / (uint32_t)base)
			return NUM_OVERFLOW;
		ip = ip * (uint32_t)base + (uint32_t)d;
	}
	if (!digits)
		return NUM_SYNTAX;

	/* Fraction part */
	if (*s == '.') {
		++s;
		if (digit_value(*s, base) < 0)
			return NUM_SYNTAX;
		if (base == 10) {
			/* Three digits, then round half away from zero on the fourth */
			for (digits = 0; (d = digit_value(*s, base)) >= 0; ++s, ++digits) {
				if (digits < 3)
					frac = frac * 10 + (uint32_t)d;
				else if (digits == 3 && d >= 5)
					++frac;
			}
			for (; digits < 3; ++digits)
				frac *= 10;
		} else {
			/* Exact fraction num / den, rounded half away from zero */
			for (; (d = digit_value(*s, base)) >= 0; ++s) {
				if (den > 4294967UL / (uint32_t)base)
					return NUM_PRECISION;
				num = num * (uint32_t)base + (uint32_t)d;
				den *= (uint32_t)base;
			}
			frac = (num * (uint32_t)CMN_SCALE + den / 2) / den;
		}
	}

	/* Range check, ip <= 2147483 so ip * 1000 + frac cannot wrap */
	ip = ip * (uint32_t)CMN_SCALE + frac;
	if (ip > (uint32_t)CMN_MAX)
		return NUM_OVERFLOW;
	*r = negative ? -(int32_t)ip : (int32_t)ip;
	*sp = s;
	return NUM_OK;
}

/* Divisors to keep places decimal places of a number scaled by 1000 */
static const uint32_t divisors[] = {1000, 100, 10, 1};

int cmn_round(int32_t v, int places, int mode, int32_t *r)
{
	uint32_t d = divisors[places], m = magnitude(v), q = m / d, rem = m % d;

	if (rem) {
		switch (mode) {
			case ROUND_FLOOR: q += v < 0; break;
			case ROUND_CEIL: q += v > 0; break;
			case ROUND_EVEN: q += (2 * rem > d || (2 * rem == d && (q & 1))); break;
		}
	}
	/* q <= 2147484 when places is 0, so q * d cannot wrap */
	q *= d;
	if (q > (uint32_t)CMN_MAX) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = v < 0 ? -(int32_t)q : (int32_t)q;
	return NUM_OK;
}

int cmn_sqrt(int32_t v, int32_t *r)
{
	U64 n, sq;
	uint32_t s = 0, c, bit;

	if (v < 0) {
		*r = CMN_INVALID;
		return NUM_DOMAIN;
	}
	/* sqrt(v / 1000) * 1000 = sqrt(v * 1000), which is below 2^21 */
	mul32((uint32_t)v, (uint32_t)CMN_SCALE, &n);
	for (bit = 1UL << 20; bit; bit >>= 1) {
		c = s | bit;
		mul32(c, c, &sq);
		if (sq.hi < n.hi || (sq.hi == n.hi && sq.lo <= n.lo))
			s = c;
	}
	/* Round to nearest: up when n - s^2 > s; n - s^2 <= 2s fits in 32 bits.
	   An exact half is impossible for integers. */
	mul32(s, s, &sq);
	if (n.lo - sq.lo > s)
		++s;
	*r = (int32_t)s;
	return NUM_OK;
}

void cmn_format(int32_t v, char *buf)
{
	cmn_format_places(v, 3, 0, buf);
}

void cmn_format_places(int32_t v, int places, int comma, char *buf)
{
	char tmp[CMN_FORMAT_LEN];
	uint32_t d = divisors[places], m, q, rem;
	int i = 0, n;

	if (v == CMN_INVALID) {
		buf[0] = '?';
		buf[1] = '\0';
		return;
	}
	m = magnitude(v);
	q = m / d;
	rem = m % d;
	if (2 * rem > d || (2 * rem == d && (q & 1)))
		++q;

	/* Build in reverse: fraction digits, point, integer digits */
	if (q && v < 0)
		*buf++ = '-';
	for (n = 0; n < places; ++n) {
		tmp[i++] = (char)('0' + q % 10);
		q /= 10;
	}
	if (places)
		tmp[i++] = '.';
	n = 0;
	do {
		if (comma && n && !(n % 3))
			tmp[i++] = ',';
		tmp[i++] = (char)('0' + q % 10);
		q /= 10;
		++n;
	} while (q);
	while (i)
		*buf++ = tmp[--i];
	*buf = '\0';
}

void cmn_format_basic(int32_t v, char *buf)
{
	char digits[11];
	uint32_t a, ip, fp;
	int n = 0, i;

	if (v == CMN_INVALID) {
		buf[0] = '?';
		buf[1] = '\0';
		return;
	}
	*buf++ = v < 0 ? '-' : ' ';
	a = v < 0 ? (uint32_t)0 - (uint32_t)v : (uint32_t)v;
	if (a >= 1000000000UL)
		a = (a + 5) / 10 * 10;
	if (a && a < 10) {
		/* below .01: one digit, as 1E-03 to 9E-03 */
		*buf++ = (char)('0' + a);
		*buf++ = 'E';
		*buf++ = '-';
		*buf++ = '0';
		*buf++ = '3';
		*buf++ = ' ';
		*buf = '\0';
		return;
	}
	ip = a / CMN_SCALE;
	fp = a % CMN_SCALE;
	if (ip || !fp) {
		do {
			digits[n++] = (char)('0' + ip % 10);
			ip /= 10;
		} while (ip);
		while (n)
			*buf++ = digits[--n];
	}
	if (fp) {
		*buf++ = '.';
		for (i = 100; fp; i /= 10) {
			*buf++ = (char)('0' + fp / (uint32_t)i);
			fp %= (uint32_t)i;
		}
	}
	*buf++ = ' ';
	*buf = '\0';
}
