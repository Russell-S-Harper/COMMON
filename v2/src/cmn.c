/*
	cmn: load and run a COMMON byte code file.

	usage: cmn [-t] [-l log] [-d data] file.cbc

	-t	trace: after each instruction, print the program counter, flags,
		stack depths, and registers to stderr
	-l	log file for S1 LOG, default common.log
	-d	data file for S0 DAT, default common.dat

	Exit status: 0 after ESC, 1 for usage or file problems, 2 for a
	run-time error, 3 after S9 ABORT. Errors and abort messages are
	reported on stderr with the program counter.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "number.h"
#include "vm.h"
#include "system.h"

static uint8_t *read_file(const char *name, uint32_t *size)
{
	FILE *f = fopen(name, CMN_READ);
	uint8_t *buf = 0, *tmp;
	uint32_t len = 0, cap = 0;
	size_t n;

	if (!f)
		return 0;
	for (;;) {
		if (len == cap) {
			cap = cap ? cap * 2 : 4096;
			tmp = (uint8_t *)realloc(buf, cap);
			if (!tmp) {
				free(buf);
				fclose(f);
				return 0;
			}
			buf = tmp;
		}
		n = fread(buf + len, 1, cap - len, f);
		if (!n)
			break;
		len += (uint32_t)n;
	}
	fclose(f);
	*size = len;
	return buf;
}

#ifdef __CBM__
/* cc65 leaves the arguments in BASIC's input buffer, which the KERNAL
   reuses, so keep copies */
#define ARG_LEN		64
static char arg_copy[3][ARG_LEN];

static const char *keep(const char *arg, int n)
{
	if (!arg)
		return 0;
	strncpy(arg_copy[n], arg, ARG_LEN - 1);
	return arg_copy[n];
}
#else
#define keep(arg, n)	(arg)
#endif

/*
	Messages are written with fputs rather than printf: on Commodore
	targets cc65's printf reads its conversion letters as PETSCII.
*/
static void say(const char *a, const char *b, const char *c)
{
	fputs(a, stderr);
	if (b)
		fputs(b, stderr);
	if (c)
		fputs(c, stderr);
}

/* The value in hex, with digits digits */
static const char *hex(uint16_t v, int digits)
{
	static char buf[5];

	buf[digits] = '\0';
	while (digits--) {
		buf[digits] = "0123456789ABCDEF"[v & 15];
		v >>= 4;
	}
	return buf;
}

/* "-x" or, as typed on a Commodore keyboard, "-X" */
static int option(const char *arg, char x)
{
	return arg[0] == '-' && (arg[1] == x || arg[1] == x - 'a' + 'A') && !arg[2];
}

static void trace(const CMN_VM *vm)
{
	char buf[CMN_FORMAT_LEN];
	char reg[] = " R0=";
	int i;

	say(hex(vm->pc, 4), " F=", 0);
	say(hex(vm->f, 2), " RS=", 0);
	cmn_format((int32_t)vm->rsi * CMN_SCALE, buf);
	*strchr(buf, '.') = '\0';
	say(buf, " CS=", 0);
	cmn_format((int32_t)vm->csi * CMN_SCALE, buf);
	*strchr(buf, '.') = '\0';
	say(buf, 0, 0);
	for (i = 0; i < CMN_REGISTERS; ++i) {
		reg[2] = (char)('0' + i);
		cmn_format(vm->r[i], buf);
		say(reg, buf, 0);
	}
	say(CMN_EOL, 0, 0);
}

int main(int argc, char **argv)
{
	CMN_VM *vm;
	uint8_t *image;
	uint32_t size;
	uint16_t pc;
	int tracing = 0, s, i;
	const char *name, *log = 0, *data = 0;

	for (i = 1; i < argc - 1; ++i) {
		if (option(argv[i], 't'))
			tracing = 1;
		else if (option(argv[i], 'l') && i + 2 < argc)
			log = argv[++i];
		else if (option(argv[i], 'd') && i + 2 < argc)
			data = argv[++i];
		else
			break;
	}
	if (i != argc - 1 || argv[i][0] == '-') {
		say("usage: cmn [-t] [-l log] [-d data] file.cbc", CMN_EOL, 0);
		return 1;
	}
	name = keep(argv[i], 0);
	log = keep(log, 1);
	data = keep(data, 2);
	cmn_files(log, data);
#ifdef __CX16__
	/* ISO mode: the screen shows ASCII as is */
	putchar(0x0F);
#endif

	image = read_file(name, &size);
	if (!image) {
		say(name, ": cannot read", CMN_EOL);
		return 1;
	}
	vm = (CMN_VM *)malloc(sizeof(CMN_VM));
	if (!vm) {
		say(cmn_error(CMN_E_NO_MEMORY), CMN_EOL, 0);
		return 1;
	}
	if ((s = cmn_load(vm, image, size)) != CMN_CONTINUE) {
		say(name, ": ", cmn_error(s));
		say(CMN_EOL, 0, 0);
		return 1;
	}
	cmn_system(vm);

	do {
		pc = vm->pc;
		s = cmn_step(vm);
		if (tracing)
			trace(vm);
	} while (s == CMN_CONTINUE);
	fflush(stdout);

	if (s == CMN_ABORT) {
		say(name, ": abort at ", hex(pc, 4));
		say(": ", 0, 0);
		cmn_print(vm, vm->message, stderr);
		fputs(CMN_EOL, stderr);
	} else if (s != CMN_HALT) {
		say(name, ": error at ", hex(pc, 4));
		say(": ", cmn_error(s), CMN_EOL);
	}

	cmn_close_files();
	cmn_unload(vm);
	free(vm);
	free(image);
	return s == CMN_HALT ? 0 : s == CMN_ABORT ? 3 : 2;
}
