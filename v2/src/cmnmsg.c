/*
	cmnmsg: write the interpreter's messages to CMN.MSG for the
	Commander X16, whose low RAM has no room for them. The X16 build of
	cmn reads the file into a bank of its own at start-up (see job.c).

	The layout: each message in order, as a record of CMN_MESSAGE_LEN
	bytes padded with zero bytes, so message n starts at n times that.
	cmn checks the file's size, so a file from an interpreter with other
	messages is not used.
*/

#include <stdio.h>
#include <string.h>
#include "vm.h"

int main(int argc, char **argv)
{
	FILE *f;
	size_t n, len;
	int i;

	if (argc != 2) {
		fputs("usage: cmnmsg CMN.MSG\n", stderr);
		return 1;
	}
	if (!(f = fopen(argv[1], "wb"))) {
		perror(argv[1]);
		return 1;
	}
	for (i = 0; i < CMN_ERRORS; ++i) {
		if ((len = strlen(cmn_error(i))) >= CMN_MESSAGE_LEN) {
			fprintf(stderr, "cmnmsg: message %d is too long\n", i);
			fclose(f);
			remove(argv[1]);
			return 1;
		}
		for (n = 0; n < CMN_MESSAGE_LEN; ++n)
			putc(n < len ? cmn_error(i)[n] : 0, f);
	}
	if (fclose(f)) {
		perror(argv[1]);
		return 1;
	}
	return 0;
}
