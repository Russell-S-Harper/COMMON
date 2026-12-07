#ifndef NUMBER_H
#define NUMBER_H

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

/* Longest formatted number: "-2147483.647" plus terminator */
#define CMN_FORMAT_LEN	13

int cmn_add(int32_t a, int32_t b, int32_t *r);
int cmn_sub(int32_t a, int32_t b, int32_t *r);
int cmn_mul(int32_t a, int32_t b, int32_t *r);
int cmn_div(int32_t a, int32_t b, int32_t *r);
int cmn_mod(int32_t a, int32_t b, int32_t *r);

/* Parse a literal: [+-] (digits | $hex | &octal | %binary) [. fraction digits].
   Advances *s past the literal. */
int cmn_parse(const char **s, int32_t *r);

/* Format as decimal: leading '-' if negative, three decimal places */
void cmn_format(int32_t v, char *buf);

#endif /* NUMBER_H */
