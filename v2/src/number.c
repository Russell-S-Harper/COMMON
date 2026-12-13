#include "number.h"

/*
	Multiplication and division are built from 16-bit pieces. On cc65 the
	pieces use its assembly helpers, much faster than its general 32-bit
	multiply and divide, and the hot functions are marked with HOT_BEGIN
	and HOT_END (see target.h). Elsewhere they are plain C.
*/
#ifdef __CC65__
#include <cc65.h>
#define MUL16(a, b)	umul16x16r32((unsigned)(a), (unsigned)(b))
#else
#define MUL16(a, b)	((uint32_t)(uint16_t)(a) * (uint16_t)(b))
#endif

HOT_BEGIN

/* q = n / d and returns n % d, where d < 32768 and n < d * 65536: cc65's
   udiv32by16r16 gives wrong results for larger divisors */
static uint16_t div16(uint32_t n, uint16_t d, uint16_t *q)
{
	uint16_t w;
#ifdef __CC65__
	uint32_t t;
#endif

	/* below 65536, and often below d, 16-bit arithmetic is enough */
	if (!(uint16_t)(n >> 16)) {
		w = (uint16_t)n;
		if (w < d) {
			*q = 0;
			return w;
		}
		*q = w / d;
		return (uint16_t)(w - *q * d);
	}
#ifdef __CC65__
	t = udiv32by16r16(n, d);
	*q = (uint16_t)t;
	return (uint16_t)(t >> 16);
#else
	*q = (uint16_t)(n / d);
	return (uint16_t)(n % d);
#endif
}

/* Returns m / d and sets *rem = m % d, for d < 32768: two 16-bit steps */
static uint32_t divmod32(uint32_t m, uint16_t d, uint16_t *rem)
{
	uint16_t hi, lo;

	/* a high half of 0, the usual case, needs only one step */
	if (!(uint16_t)(m >> 16)) {
		*rem = div16(m, d, &lo);
		return lo;
	}
	*rem = div16(m >> 16, d, &hi);
	*rem = div16(((uint32_t)*rem << 16) | (uint16_t)m, d, &lo);
	return ((uint32_t)hi << 16) | lo;
}

/* q * d, for a product that fits in 32 bits */
static uint32_t mul32x16(uint32_t q, uint16_t d)
{
	return MUL16((uint16_t)q, d) + (MUL16((uint16_t)(q >> 16), d) << 16);
}

/* The top bit of a 32-bit value, without shifting it 31 places */
#define TOP(x)	((uint8_t)((x) >> 24) & 0x80)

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
	uint16_t a0 = (uint16_t)a, a1 = (uint16_t)(a >> 16);
	uint16_t b0 = (uint16_t)b, b1 = (uint16_t)(b >> 16);
	/* a high half is often 0, and then so are its products */
	uint32_t p00 = MUL16(a0, b0), p01 = b1 ? MUL16(a0, b1) : 0;
	uint32_t p10 = a1 ? MUL16(a1, b0) : 0, p11 = a1 && b1 ? MUL16(a1, b1) : 0;
	uint32_t mid = (p00 >> 16) + (uint16_t)p01 + (uint16_t)p10;

	r->lo = (uint16_t)p00 | (mid << 16);
	r->hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
}

/* n = n / d, returns n % d; d must be nonzero */
static uint32_t divmod64(U64 *n, uint32_t d)
{
	uint16_t digit[4], rem16, k;
	uint32_t rem, carry;
	uint8_t i;

	if (d < 0x8000UL) {
		/* long division in four 16-bit digits, most significant first:
		   each step divides less than d * 65536 by d */
		digit[0] = (uint16_t)(n->hi >> 16);
		digit[1] = (uint16_t)n->hi;
		digit[2] = (uint16_t)(n->lo >> 16);
		digit[3] = (uint16_t)n->lo;
		rem16 = 0;
		for (k = 0; k < 4; ++k)
			rem16 = div16(((uint32_t)rem16 << 16) | digit[k], (uint16_t)d, &digit[k]);
		n->hi = ((uint32_t)digit[0] << 16) | digit[1];
		n->lo = ((uint32_t)digit[2] << 16) | digit[3];
		return rem16;
	}

	/* bit by bit: n shifts left into rem, and the quotient bits shift
	   in behind it. When the high half is below d, as it always is for
	   cmn_div, it is the first remainder, the quotient's high half is 0,
	   and half the steps are saved. */
	if (n->hi < d) {
		rem = n->hi;
		n->hi = 0;
		for (i = 32; i; --i) {
			carry = TOP(rem);
			rem = (rem << 1) | (TOP(n->lo) ? 1 : 0);
			n->lo <<= 1;
			if (carry || rem >= d) {
				rem -= d;
				n->lo |= 1;
			}
		}
		return rem;
	}
	rem = 0;
	for (i = 64; i; --i) {
		carry = TOP(rem);
		rem = (rem << 1) | (TOP(n->hi) ? 1 : 0);
		n->hi = (n->hi << 1) | (TOP(n->lo) ? 1 : 0);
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

/*
	If m is a whole number (a multiple of CMN_SCALE), return m / CMN_SCALE,
	else 0. A multiple of 1000 is 8 times a multiple of 125: the low bits
	rule out most fractions, and dividing m / 8 by 125 stays in 16 bits,
	the fast case, for whole numbers up to 524.
*/
static uint32_t whole(uint32_t m)
{
	uint16_t rem;
	uint32_t k;

	if ((uint8_t)m & 7)
		return 0;
	k = divmod32(m >> 3, (uint16_t)(CMN_SCALE / 8), &rem);
	return rem ? 0 : k;
}

/*
	MUL and DIV by a whole number k need no division by CMN_SCALE:
	a * (k * 1000) / 1000 is a * k exactly, and a * 1000 / (k * 1000) is
	a / k, with the same remainder test for rounding. Most BASIC
	arithmetic is on whole numbers. The results are the same as the
	general path, bit for bit.
*/
int cmn_mul(int32_t a, int32_t b, int32_t *r)
{
	U64 q;
	uint32_t rem, ma, mb, k;

	if (!a || !b) {
		*r = 0;
		return NUM_OK;
	}
	ma = magnitude(a);
	mb = magnitude(b);
	if ((k = whole(mb)) != 0) {
		mul32(ma, k, &q);
		return finish(&q, (a < 0) != (b < 0), 1, r);
	}
	if ((k = whole(ma)) != 0) {
		mul32(mb, k, &q);
		return finish(&q, (a < 0) != (b < 0), 1, r);
	}
	mul32(ma, mb, &q);
	rem = divmod64(&q, (uint32_t)CMN_SCALE);
	round_even(&q, rem * 2, (uint32_t)CMN_SCALE);
	return finish(&q, (a < 0) != (b < 0), 1, r);
}

int cmn_div(int32_t a, int32_t b, int32_t *r)
{
	U64 q;
	uint32_t d, rem, k;
	uint16_t rem16;

	if (!b)
		return NUM_DIVZERO;
	if (!a) {
		*r = 0;
		return NUM_OK;
	}
	d = magnitude(b);
	/* divmod32 needs k below 32768 */
	if ((k = whole(d)) != 0 && k < 0x8000UL) {
		q.hi = 0;
		q.lo = divmod32(magnitude(a), (uint16_t)k, &rem16);
		round_even(&q, (uint32_t)rem16 * 2, k);
		return finish(&q, (a < 0) != (b < 0), 1, r);
	}
	mul32(magnitude(a), (uint32_t)CMN_SCALE, &q);
	rem = divmod64(&q, d);
	/* rem < d <= CMN_MAX, so 2 * rem cannot wrap */
	round_even(&q, rem * 2, d);
	return finish(&q, (a < 0) != (b < 0), 1, r);
}

HOT_END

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
static const uint16_t divisors[] = {1000, 100, 10, 1};

HOT_BEGIN
/*
	The rounded magnitude is q * d, where q = m / d, but that is m less
	the remainder, so it needs no multiply; rounding up adds d. Three
	places keep every digit.
*/
int cmn_round(int32_t v, int places, int mode, int32_t *r)
{
	uint16_t d = divisors[places], rem;
	uint32_t m, q;

	if (places == 3) {
		*r = v;
		return NUM_OK;
	}
	m = magnitude(v);
	q = divmod32(m, d, &rem);
	if (rem) {
		/* m <= CMN_MAX, so m - rem + d cannot wrap */
		m -= rem;
		switch (mode) {
			case ROUND_FLOOR: if (v < 0) m += d; break;
			case ROUND_CEIL: if (v > 0) m += d; break;
			case ROUND_EVEN: if (2 * rem > d || (2 * rem == d && (q & 1))) m += d; break;
		}
	}
	if (m > (uint32_t)CMN_MAX) {
		*r = CMN_INVALID;
		return NUM_OVERFLOW;
	}
	*r = v < 0 ? -(int32_t)m : (int32_t)m;
	return NUM_OK;
}
HOT_END

HOT_BEGIN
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
HOT_END

void cmn_format(int32_t v, char *buf)
{
	cmn_format_places(v, 3, 0, buf);
}

void cmn_format_places(int32_t v, int places, int comma, char *buf)
{
	char tmp[CMN_FORMAT_LEN];
	uint16_t d = divisors[places], rem, digit;
	uint32_t q;
	int i = 0, n;

	if (v == CMN_INVALID) {
		buf[0] = '?';
		buf[1] = '\0';
		return;
	}
	q = divmod32(magnitude(v), d, &rem);
	if (2 * rem > d || (2 * rem == d && (q & 1)))
		++q;

	/* Build in reverse: fraction digits, point, integer digits */
	if (q && v < 0)
		*buf++ = '-';
	for (n = 0; n < places; ++n) {
		q = divmod32(q, 10, &digit);
		tmp[i++] = (char)('0' + digit);
	}
	if (places)
		tmp[i++] = '.';
	n = 0;
	do {
		if (comma && n && !(n % 3))
			tmp[i++] = ',';
		q = divmod32(q, 10, &digit);
		tmp[i++] = (char)('0' + digit);
		++n;
	} while (q);
	while (i)
		*buf++ = tmp[--i];
	*buf = '\0';
}

void cmn_format_basic(int32_t v, char *buf)
{
	char digits[11];
	uint32_t a, ip;
	uint16_t fp, digit;
	int n = 0, i;

	if (v == CMN_INVALID) {
		buf[0] = '?';
		buf[1] = '\0';
		return;
	}
	*buf++ = v < 0 ? '-' : ' ';
	a = v < 0 ? (uint32_t)0 - (uint32_t)v : (uint32_t)v;
	if (a >= 1000000000UL)
		a = mul32x16(divmod32(a + 5, 10, &digit), 10);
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
	ip = divmod32(a, CMN_SCALE, &fp);
	if (ip || !fp) {
		do {
			ip = divmod32(ip, 10, &digit);
			digits[n++] = (char)('0' + digit);
		} while (ip);
		while (n)
			*buf++ = digits[--n];
	}
	if (fp) {
		*buf++ = '.';
		for (i = 100; fp; i /= 10) {
			*buf++ = (char)('0' + fp / (uint16_t)i);
			fp %= (uint16_t)i;
		}
	}
	*buf++ = ' ';
	*buf = '\0';
}
