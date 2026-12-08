/*
	Check src/number.c as compiled by cc65, in sim65, against cases with
	reference results written by number_check -w: on the 6502, products
	and quotients use cc65's assembly helpers, which number_check (a host
	program) can't reach. Uses only 32-bit types, like src/.

	usage: number6502 cases.bin
*/
#include <stdio.h>
#include "../src/number.h"

static int32_t get32(const unsigned char *p)
{
	return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
		| ((uint32_t)p[3] << 24));
}

int main(int argc, char **argv)
{
	unsigned char rec[14];
	FILE *f;
	long cases = 0, failures = 0;
	int32_t a, b, er, r;
	int es, s;

	if (argc != 2 || !(f = fopen(argv[1], "rb"))) {
		fputs("usage: number6502 cases.bin\n", stderr);
		return 2;
	}
	while (fread(rec, 1, sizeof(rec), f) == sizeof(rec)) {
		a = get32(rec + 1);
		b = get32(rec + 5);
		es = rec[9];
		er = get32(rec + 10);
		r = 0;
		switch (rec[0]) {
			case 'a': s = cmn_add(a, b, &r); break;
			case 's': s = cmn_sub(a, b, &r); break;
			case 'm': s = cmn_mul(a, b, &r); break;
			case 'd': s = cmn_div(a, b, &r); break;
			case '%': s = cmn_mod(a, b, &r); break;
			case 'q': s = cmn_sqrt(a, &r); break;
			case 'r': s = cmn_round(a, (int)(b % 4), (int)(b / 4), &r); break;
			default: continue;
		}
		++cases;
		if (s != es || (s != NUM_DIVZERO && r != er)) {
			if (failures++ < 10)
				printf("%c %ld %ld: got %d/%ld, expected %d/%ld\n", rec[0], (long)a,
					(long)b, s, (long)r, es, (long)er);
		}
	}
	fclose(f);
	printf("%ld 6502 cases, %ld failures\n", cases, failures);
	return failures != 0;
}
