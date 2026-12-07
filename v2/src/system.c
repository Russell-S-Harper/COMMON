/*
	Standard system functions, called with EXT(Sn, string).

	Strings are read only. A function's string mixes literal text with
	register references: the escape character (written \e in source)
	followed by a format letter and a register digit, e.g. \eD0.

	Formats:
		D	decimal: leading '-' if negative, no padding, no thousands
			separators, '.' for the decimal point, three decimal
			places; an invalid (overflowed) value prints as '?'

	Functions:
		S1	output the string, substituting register references
*/

#include <stdio.h>
#include "number.h"
#include "vm.h"

static int output(CMN_VM *vm, const char *s)
{
	char buf[CMN_FORMAT_LEN];

	while (*s) {
		if (*s != CMN_ESCAPE) {
			if (putchar(*s++) == EOF)
				return CMN_E_IO;
			continue;
		}
		if (s[1] != 'D' || s[2] < '0' || s[2] > '9')
			return CMN_E_BAD_FORMAT;
		cmn_format(vm->r[s[2] - '0'], buf);
		if (fputs(buf, stdout) == EOF)
			return CMN_E_IO;
		s += 3;
	}
	return CMN_CONTINUE;
}

void cmn_system(CMN_VM *vm)
{
	vm->fn[1] = output;
}
