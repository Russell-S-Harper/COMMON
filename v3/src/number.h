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

/* Status results from the arithmetic functions */
#define NUM_OK		0
#define NUM_OVERFLOW	1	/* result too large, result is CMN_INVALID */
#define NUM_UNDERFLOW	2	/* nonzero operands gave a zero result */
#define NUM_DIVZERO	3	/* division or modulus by zero */
#define NUM_DOMAIN	4	/* no result, e.g. square root of a negative; result is CMN_INVALID */

int cmn_add(int32_t a, int32_t b, int32_t *r);
int cmn_sub(int32_t a, int32_t b, int32_t *r);
int cmn_mul(int32_t a, int32_t b, int32_t *r);
int cmn_div(int32_t a, int32_t b, int32_t *r);
int cmn_mod(int32_t a, int32_t b, int32_t *r);

/* t / 125, for any 16-bit t, without a division */
uint16_t cmn_per125(uint16_t t);

/* Square root, rounded to nearest */
int cmn_sqrt(int32_t v, int32_t *r);

#endif /* NUMBER_H */
