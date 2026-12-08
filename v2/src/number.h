#ifndef NUMBER_H
#define NUMBER_H

#include "target.h"

/*
	COMMON numbers are fixed decimal: a signed 32-bit integer holding the
	value times 1000, e.g. 32889 represents 32.889.

	Valid range is -2147483.647 to +2147483.647. The one remaining bit
	pattern, INT32_MIN, is reserved as CMN_INVALID: the result of an
	overflow. Using an invalid value as an arithmetic operand is an error.

	Only integer types up to 32 bits are used, so this code can be ported
	to cc65 or oscar64.
*/

#include <stdint.h>

#define CMN_SCALE	1000L
#define CMN_ONE		CMN_SCALE
#define CMN_MAX		2147483647L
#define CMN_INVALID	(-CMN_MAX - 1L)

/* Status results from the arithmetic and parsing functions */
#define NUM_OK		0
#define NUM_OVERFLOW	1	/* result too large, result is CMN_INVALID */
#define NUM_UNDERFLOW	2	/* nonzero operands gave a zero result */
#define NUM_DIVZERO	3	/* division or modulus by zero */
#define NUM_SYNTAX	4	/* parsing: not a valid literal */
#define NUM_PRECISION	5	/* parsing: too many fraction digits for the base */
#define NUM_DOMAIN	6	/* no result, e.g. square root of a negative; result is CMN_INVALID */

/* Rounding modes for cmn_round */
#define ROUND_TRUNC	0	/* toward zero */
#define ROUND_FLOOR	1	/* toward minus infinity */
#define ROUND_CEIL	2	/* toward plus infinity */
#define ROUND_EVEN	3	/* to nearest, halfway cases to even */

/* Longest formatted number: "-2,147,483.647" plus terminator */
#define CMN_FORMAT_LEN	15

int cmn_add(int32_t a, int32_t b, int32_t *r);
int cmn_sub(int32_t a, int32_t b, int32_t *r);
int cmn_mul(int32_t a, int32_t b, int32_t *r);
int cmn_div(int32_t a, int32_t b, int32_t *r);
int cmn_mod(int32_t a, int32_t b, int32_t *r);

/* Parse a literal: [+-] (digits | $hex | &octal | %binary) [. fraction digits].
   Advances *s past the literal. */
int cmn_parse(const char **s, int32_t *r);

/* Round to places (0-3) decimal places */
int cmn_round(int32_t v, int places, int mode, int32_t *r);

/* Square root, rounded to nearest */
int cmn_sqrt(int32_t v, int32_t *r);

/* Format as decimal: leading '-' if negative, three decimal places */
void cmn_format(int32_t v, char *buf);

/* Format with places (0-3) decimal places, rounded half to even, and
   optionally a ',' between thousands; '-' is omitted if the result is zero */
void cmn_format_places(int32_t v, int places, int comma, char *buf);

/* Format as Commodore BASIC V2 prints a number: a space or '-', at most
   9 significant digits (so two places from 1000000 up, rounded half away
   from zero), no trailing zeros, no 0 before the point, 1E-03 to 9E-03
   for values below .01, then a space; '?' for an invalid value. At most
   CMN_FORMAT_LEN bytes with the terminator. */
void cmn_format_basic(int32_t v, char *buf);

#endif /* NUMBER_H */
