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
	FILE *f = fopen(name, "rb");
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

static void trace(const CMN_VM *vm)
{
	char buf[CMN_FORMAT_LEN];
	int i;

	fprintf(stderr, "%04X F=%02X RS=%u CS=%u", vm->pc, vm->f, vm->rsi, vm->csi);
	for (i = 0; i < CMN_REGISTERS; ++i) {
		cmn_format(vm->r[i], buf);
		fprintf(stderr, " R%d=%s", i, buf);
	}
	fputc('\n', stderr);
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
		if (!strcmp(argv[i], "-t"))
			tracing = 1;
		else if (!strcmp(argv[i], "-l") && i + 2 < argc)
			log = argv[++i];
		else if (!strcmp(argv[i], "-d") && i + 2 < argc)
			data = argv[++i];
		else
			break;
	}
	if (i != argc - 1 || argv[i][0] == '-') {
		fprintf(stderr, "usage: %s [-t] [-l log] [-d data] file.cbc\n", argv[0]);
		return 1;
	}
	name = argv[i];
	cmn_files(log, data);

	image = read_file(name, &size);
	if (!image) {
		fprintf(stderr, "%s: cannot read\n", name);
		return 1;
	}
	vm = (CMN_VM *)malloc(sizeof(CMN_VM));
	if (!vm) {
		fprintf(stderr, "%s\n", cmn_error(CMN_E_NO_MEMORY));
		return 1;
	}
	if ((s = cmn_load(vm, image, size)) != CMN_CONTINUE) {
		fprintf(stderr, "%s: %s\n", name, cmn_error(s));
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
		fprintf(stderr, "%s: abort at %04X: ", name, pc);
		cmn_print(vm, vm->message, stderr);
		fputc('\n', stderr);
	} else if (s != CMN_HALT) {
		fprintf(stderr, "%s: error at %04X: %s\n", name, pc, cmn_error(s));
	}

	cmn_close_files();
	cmn_unload(vm);
	free(vm);
	free(image);
	return s == CMN_HALT ? 0 : s == CMN_ABORT ? 3 : 2;
}
