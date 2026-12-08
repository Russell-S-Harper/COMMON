#ifndef TARGET_H
#define TARGET_H

/*
	Byte code strings are ASCII (UTF-8). cc65 normally translates
	character and string literals to PETSCII on Commodore targets, which
	would make names like "CON" and the file magic differ from the bytes
	in a .cbc file, so compile every literal as plain ASCII.

	The cc65 library itself was compiled for PETSCII, so its fopen() mode
	letters are PETSCII and its console ends lines with CR. Hex escapes
	are not translated, which is how these are spelled.
*/
#ifdef __CC65__
#include <ascii_charmap.h>
#endif

#ifdef __CBM__
#define CMN_READ	"\x52"	/* PETSCII r */
#define CMN_WRITE	"\x57"	/* PETSCII w */
#define CMN_APPEND	"\x41"	/* PETSCII a */
#define CMN_EOL		"\x0D"	/* the console's end of line */
#else
#define CMN_READ	"rb"
#define CMN_WRITE	"w"
#define CMN_APPEND	"a"
#define CMN_EOL		"\n"
#endif

#endif /* TARGET_H */
