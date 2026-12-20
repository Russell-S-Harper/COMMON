/*
	cmn: load COMMON bytecode files and run each as a job.

	usage: cmn [-t] [-r] [-l log] [-d data] [-j list] job ...

	Each job is a bytecode file, or -j list, a file naming jobs one per
	line (at most 39 characters each), where blank lines and lines
	starting with ';' are ignored. On the X16 a BASIC line holds 80
	characters, so a list is the way to run more than a few jobs. (Not
	@list: cc65's sim65 and other tools expand @file arguments themselves.)

	-t	trace: after each instruction, print the program counter, flags,
		stack depths, and registers to stderr, after the job's name if
		there is more than one job; not on the Commander X16
	-r	resume: keep the shared slots an earlier run left (on the X16,
		in golden RAM, kept through a reset), so a program can carry
		on where it left off; without it they start cleared
	-l	log file for the LOG stream, default common.log
	-d	data file for the DAT stream, default common.dat

	Every job is loaded before any runs, each in its own block (a bank of
	extended memory on the Commander X16). The jobs then take turns, in
	the order given: a turn ends after CMN_SLICE instructions or at SYS
	YIELD. A job ends at ESC, at SYS ABORT or at a run-time error, which
	is reported on stderr with its name and program counter, and the
	others carry on. What a job leaves unwritten is written when it ends,
	except an unfinished log entry or VIA2 message of a job that failed.
	An abort's message is what the job wrote to ERR and hadn't yet ended
	with a newline. cmn ends when every job has.

	Exit status: 0 if every job ended at ESC, 1 for usage or file problems
	(and then no job runs), 2 if a job had a run-time error, otherwise 3
	if a job stopped with SYS ABORT.
*/

#include <stdio.h>
#include <string.h>
#include "number.h"
#include "vm.h"
#include "job.h"
#include "system.h"

#ifndef CMN_SLICE
#define CMN_SLICE	64	/* instructions in a turn */
#endif

#ifdef __CBM__
/* cc65 leaves the arguments in BASIC's input buffer, which the KERNAL
   reuses, so copy them all before any input or output */
#define ARGS_LEN	96	/* a BASIC line is at most 80 characters */
static char args_copy[ARGS_LEN];

static int keep_args(int argc, char **argv)
{
	size_t used = 0, len;
	int i;

	for (i = 1; i < argc; ++i) {
		len = strlen(argv[i]) + 1;
		if (used + len > ARGS_LEN)
			return 0;
		memcpy(args_copy + used, argv[i], len);
		argv[i] = args_copy + used;
		used += len;
	}
	return 1;
}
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

#ifndef __CX16__
/* A number as a decimal: with places, three places, else whole */
static const char *decimal(int32_t v, int places)
{
	static char buf[16];
	uint32_t m = v < 0 ? (uint32_t)0 - (uint32_t)v : (uint32_t)v;
	char *p = buf + sizeof(buf) - 1;
	int n = 0;

	*p = '\0';
	/* three places need four digits at least, as in 0.005 */
	do {
		*--p = (char)('0' + m % 10);
		m /= 10;
		if (++n == 3 && places)
			*--p = '.';
	} while (m || (places && n < 4));
	if (v < 0)
		*--p = '-';
	return p;
}

static void trace(const CMN_JOB *job, int named)
{
	const CMN_VM *vm = &job->vm;
	char reg[] = " R0=";
	int i;

	if (named)
		say(job->name, " ", 0);
	say(hex(vm->pc, 4), " F=", 0);
	say(hex(vm->f, 2), " RS=", 0);
	say(decimal(vm->rsi, 0), " CS=", 0);
	say(decimal(vm->csi, 0), 0, 0);
	for (i = 0; i < CMN_REGISTERS; ++i) {
		reg[2] = (char)('0' + i);
		say(reg, decimal(vm->r[i], 1), 0);
	}
	say(CMN_EOL, 0, 0);
}
#endif

static int jobs;

/* Load a file as the next job; 0 or a message. With copy, the name is
   kept in the job's block. */
static const char *load(const char *name, int copy)
{
	FILE *f;
	uint8_t *block, *image;
	CMN_JOB *job;
	size_t n;
	int s;

	if (jobs == cmn_job_limit())
		return "too many jobs for the memory";
	if (copy && strlen(name) >= CMN_NAME_LEN)
		return "name too long";
	if (!(block = cmn_job(jobs)))
		return cmn_error(CMN_E_NO_MEMORY);
	job = (CMN_JOB *)block;
	image = block + CMN_JOB_RESERVE;
	if (copy) {
		strcpy(job->copy, name);
		name = job->copy;
	}
	job->name = name;
	if (!(f = fopen(name, CMN_READ)))
		return "cannot read";
	/* one byte more than fits shows that the file is too large */
	n = fread(image, 1, CMN_JOB_SPACE, f);
	if (n == CMN_JOB_SPACE && getc(f) != EOF)
		n = CMN_JOB_SPACE + 1;
	fclose(f);
	if (n > CMN_JOB_SPACE)
		return cmn_error(CMN_E_TOO_LARGE);
	if ((s = cmn_load(&job->vm, image, (uint32_t)n, CMN_JOB_SPACE)) != CMN_CONTINUE)
		return cmn_error(s);
	++jobs;
	return 0;
}

/* Load each job named in a list file; 0 or a message, with *bad set to
   the name it concerns */
static const char *load_list(const char *list, const char **bad)
{
	static char line[CMN_NAME_LEN + 1];
	const char *problem = 0;
	FILE *f;
	size_t len;
	int c, over;

	*bad = list;
	if (!(f = fopen(list, CMN_READ)))
		return "cannot read";
	do {
		len = over = 0;
		while ((c = getc(f)) != EOF && c != '\n' && c != '\r') {
			if (len < CMN_NAME_LEN)
				line[len++] = (char)c;
			else
				over = 1;
		}
		line[len] = '\0';
		while (len && (line[len - 1] == ' ' || line[len - 1] == '\t'))
			line[--len] = '\0';
		if (!len || line[0] == ';')
			continue;
		*bad = line;
		if (over)
			problem = "name too long";
		else
			problem = load(line, 1);
	} while (!problem && c != EOF);
	fclose(f);
	return problem;
}

int main(int argc, char **argv)
{
	static uint8_t running[CMN_JOBS];
	CMN_JOB *job;
	uint16_t pc;
	int tracing = 0, live, status = 0, s, i, j;
	const char *log = 0, *data = 0, *problem = 0, *bad;
	uint8_t n;
#ifndef __CX16__
	int k;
#endif

#ifdef __CBM__
	if (!keep_args(argc, argv)) {
		say("arguments too long", CMN_EOL, 0);
		return 1;
	}
#endif

	for (i = 1; i < argc - 1; ++i) {
		if (option(argv[i], 't'))
			tracing = 1;
		else if (option(argv[i], 'l') && i + 2 < argc)
			log = argv[++i];
		else if (option(argv[i], 'd') && i + 2 < argc)
			data = argv[++i];
		else if (option(argv[i], 'r'))
			cmn_resume = 1;
		else
			break;
	}
	if (i >= argc || (argv[i][0] == '-' && !(option(argv[i], 'j') && i + 1 < argc))) {
		say("usage: cmn [-t] [-r] [-l log] [-d data] [-j list] job ...", CMN_EOL, 0);
		return 1;
	}
	cmn_files(log, data);
#ifdef __CX16__
	/* ISO mode: the screen shows ASCII as is */
	putchar(0x0F);
	(void)tracing;
#endif

	for (; i < argc && !problem; ++i) {
		bad = argv[i];
		if (option(argv[i], 'j') && i + 1 < argc)
			problem = load_list(argv[++i], &bad);
		else
			problem = load(argv[i], 0);
	}
	if (problem) {
		say(bad, ": ", problem);
		say(CMN_EOL, 0, 0);
		cmn_job_release();
		return 1;
	}
	for (j = 0; j < jobs; ++j)
		running[j] = 1;

	for (live = jobs; live; ) {
		for (j = 0; j < jobs; ++j) {
			if (!running[j])
				continue;
			cmn_sound(0);
			job = (CMN_JOB *)cmn_job(j);
			cmn_turn = (uint8_t)(j + 1);
#ifndef __CX16__
			if (tracing) {
				s = CMN_CONTINUE;
				for (k = 0; k < CMN_SLICE && s == CMN_CONTINUE; ++k) {
					s = cmn_step(&job->vm);
					trace(job, jobs > 1);
				}
			} else
#endif
				s = cmn_slice(&job->vm, CMN_SLICE);
			pc = job->vm.at;
			if (s == CMN_CONTINUE || s == CMN_YIELD)
				continue;

			/* the job has ended; report while its block is selected */
			running[j] = 0;
			--live;
			/* an abort's message: what the job wrote to ERR */
			n = s == CMN_ABORT && job->vm.out_stream == STREAM_ERR ? job->vm.out_len : 0;
			job->vm.out_len = (uint8_t)(job->vm.out_len - n);
			/* a job that failed sends no unfinished log entry or message */
			if (s != CMN_HALT && (job->vm.out_stream == STREAM_LOG
					|| job->vm.out_stream == STREAM_VIA2))
				job->vm.out_len = 0;
			cmn_finish(&job->vm);
			fflush(stdout);
			if (s == CMN_ABORT) {
				say(job->name, ": abort at ", hex(pc, 4));
				say(": ", 0, 0);
				fwrite(job->vm.out, 1, n, stderr);
				say(CMN_EOL, 0, 0);
				if (!status)
					status = 3;
			} else if (s != CMN_HALT) {
				say(job->name, ": error at ", hex(pc, 4));
				say(": ", cmn_error(s), CMN_EOL);
				status = 2;
			}
		}
	}
	fflush(stdout);

	cmn_sound(1);
	cmn_close_files();
	cmn_job_release();
	return status;
}
