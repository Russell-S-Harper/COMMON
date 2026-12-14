/*
	Standard system functions, called with EXT(Sn, string).

	Strings are read only. A function's string mixes text with register
	references: the escape character (written \e in source), optional
	modifiers, a letter, and a register digit:

		\e [,] [width] [.places] letter digit

	Each function is also called with vm == 0 to check a string without
	running it; the compiler does this for every EXT of a system function.

	Every function's string starts with an operation name, then a space
	and the rest of the string.

	S0	input: reads one line, and sets each register in order from the
		numbers on it, which are separated by spaces, tabs or commas.
		Clears O and U on success; sets U at end of input, or O if the
		line does not hold exactly one valid number per reference.
		Registers are only changed on success.

		CON [prompt] \eDn ...	from the console; the text before the
					first reference is a prompt, then only
					\eDn references separated by spaces
		DAT \eDn ...		from the data file, opened on first use
					(common.dat, or set by the host)
		DEV name \eDn ...	from a device, without waiting: U is
					set until a whole line has arrived
		SHR tag [\eDn ...]	from the shared area: the numbers left
					under the tag, in order; U if the tag is
					not there, O if it holds another count

		A line ends with LF, CR or CR LF; a device line ends with a 0
		byte.

	S1	output: the text, replacing register references:

		\e[,][width][.places]Dn  Rn in decimal: places 0-3 (default 3,
			rounded half to even), ',' between thousands, right
			aligned in width; an invalid value prints as '?'
		\eBn	Rn as Commodore BASIC V2 prints a number: a space or
			'-', no trailing zeros, no 0 before the point, 5E-03 for
			values below .01, then a space
		\eTn	to the console only: spaces up to column int(Rn), as
			BASIC's TAB(; none if the column is already past it
		\eZn	to the console only: spaces up to the next multiple
			of int(Rn) columns, at least one, as BASIC's comma
			with Rn = 10. The console's column counts characters
			since the last newline, carriage return or line read
			from the console, by any job, since they share it.
		\e[width]Cn  the character with Unicode code point int(Rn),
			in UTF-8, right aligned in width. Control characters
			other than tab, newline and carriage return, surrogates,
			values out of range and invalid values print as U+FFFD,
			so a program cannot send terminal control sequences.

		CON text		to the console
		LOG text		one entry in the log file, opened on first
					use for appending (common.log, or set by
					the host): a local timestamp, a space, the
					text, and a newline. The text must not hold
					a newline or carriage return, and \eC gives
					U+FFFD for them, so an entry is one line.
		DEV name text		one message to a device: the text and a
					0 byte
		SHR tag [\eDn ...]	leave the registers' values in the shared
					area under the tag, replacing what was
					there; a run-time error if they don't fit.
					Tags are 1-15 letters, digits, '-', '_'
					and '.', case sensitive.

	Devices: VIA2, the Commander X16's VIA2 expansion at $9F10 (as the
	x16emu -via2 socket provides). On other targets a device is
	unavailable and using it is a run-time error. Device names are
	checked at compile time.

	S2	math: an operation name, then \eRn references separated by
		spaces; the first is the result. Clears O and U, or sets O and
		stores the invalid value if there is no result.

		SQRT \eRr \eRa		square root, rounded to nearest; O if Ra < 0
		INT[.p] \eRr \eRa	round toward zero to p places (default 0)
		FLOOR[.p] \eRr \eRa	round toward minus infinity
		CEIL[.p] \eRr \eRa	round toward plus infinity
		ROUND[.p] \eRr \eRa	round to nearest, halfway cases to even
		FRAC \eRr \eRa		fractional part, Ra - INT(Ra)
		RND \eRr \eRa		a pseudo-random number from 0 to .999,
					as BASIC's RND: Ra > 0 gives the next,
					Ra < 0 seeds from Ra and gives the first,
					Ra = 0 gives one from two more draws.
					Each job has its own sequence, the same
					from one run to the next.

	S3	data cells: an operation name, then three \eRn references.
		Indices and counts are int() of the register. A range must lie
		inside the data, or it is a run-time error; a count of zero
		does nothing.

		COPY \eRt \eRf \eRn	copy Rn cells from index Rf to index Rt;
					overlapping ranges are copied correctly
		FILL \eRt \eRv \eRn	set Rn cells from index Rt to Rv
		SUM \eRr \eRf \eRn	Rr <- sum of Rn cells from index Rf;
					clears O and U, or sets O and stores the
					invalid value on overflow; an invalid cell
					is a run-time error

		COPY and FILL leave the flags unchanged.

	S4	graphics, on a 320 x 240 screen of 256 colours that every job
		shares: an operation name, then \eRn references. Each is int()
		of the register: x from 0 to 319, y from 0 to 239 (0 at the
		top), colours and palette entries from 0 to 255. A value out of
		range is a run-time error, as is drawing before SCREEN 1. Each
		operation takes its colour, so no job depends on another's
		settings. The console's text stays on its own layer, above.
		Targets without graphics check the arguments and draw nothing.

		SCREEN \eRn		1: the graphics screen, cleared to white
					(colour 1); 0: back to the text mode
					in use before
		PSET \eRx \eRy \eRc	a pixel
		LINE \eRx \eRy \eRx \eRy \eRc	a line between two points
		FRAME \eRx \eRy \eRx \eRy \eRc	a rectangle's outline, given two
					opposite corners
		RECT \eRx \eRy \eRx \eRy \eRc	a filled rectangle
		PALETTE \eRi \eRr \eRg \eRb	set palette entry Ri to red, green
					and blue from 0 to 15 each
		CHAR \eRx \eRy \eRc text	text, formatted as for S1, with its
					baseline at y; a character other than
					printable ASCII shows as '?'

	S5	sound, on the 16 voices of the X16's programmable sound generator
		(VERA's PSG), which every job shares: an operation name, then
		\eRn references, as for S4. Voices are 0 to 15. A value out of
		range is a run-time error. Targets without sound check the
		arguments and play nothing.

		TONE \eRv \eRw \eRp	voice Rv's waveform: 0 pulse, 1 sawtooth,
					2 triangle, 3 noise; and pulse width,
					0 to 63 (63 is a square wave)
		PLAY \eRv \eRf \eRl \eRd	play Rf Hz (0 to 24414, with fractions)
					at volume Rl (0 to 63) for Rd seconds
					(0 to 1000, rounded up to sixtieths),
					returning at once; 0 seconds plays
					until the next PLAY on the voice,
					volume 0 is silence
		BUSY \eRr \eRv	Rr = 1 while voice Rv plays a note with a
					duration, else 0; always 0 without sound

	S9	control:

		ABORT [message]		stop the job with CMN_ABORT; the
					message follows the rules for S1 and is
					left in vm->message for the host to print
					with cmn_print
		YIELD			end the job's turn: return CMN_YIELD,
					and the job carries on at the next
					instruction in its next turn
		TICKS \eRn		Rn = the clock in sixtieths of a second,
					0 to 65535, then 0 again: the X16's
					KERNAL clock; elsewhere a simulated
					one that each read moves on by one
*/

#include <stdio.h>
#include <string.h>
#ifndef CMN_NO_CLOCK
#include <time.h>
#endif
#ifdef __CX16__
#include <cx16.h>
#include <time.h>
#endif
#include "number.h"
#include "vm.h"
#include "system.h"

#define INPUT_LINE	128
#define TIMESTAMP_LEN	20	/* 2026-12-07T21:15:04 plus terminator */

static const char *log_name = "common.log", *data_name = "common.dat";
static FILE *log_file, *data_file;

/* The console's column, for \eT and \eZ: characters since the last
   newline or carriage return, not counting UTF-8 continuation bytes */
static uint16_t column;

void cmn_files(const char *log, const char *data)
{
	if (log)
		log_name = log;
	if (data)
		data_name = data;
}

void cmn_close_files(void)
{
	if (log_file)
		fclose(log_file);
	if (data_file)
		fclose(data_file);
	log_file = data_file = 0;
}

HOT_BEGIN
/* If s starts with the operation name, followed by the end or a space,
   return what follows the space, else 0. Compared a character at a
   time: on cc65, strlen and strncmp cost more than the comparison. */
static const char *command(const char *s, const char *name)
{
	/* static locals (see HOT_BEGIN) are faster than the parameters */
	const char *t = s, *n = name;

	while (*n)
		if (*t++ != *n++)
			return 0;
	if (*t == ' ')
		return t + 1;
	return *t ? 0 : t;
}

/* command(), after a check of the first letter that rules out most
   names without a call */
#define COMMAND(s, name)	(*(s) == *(name) ? command(s, name) : 0)

int cmn_reference(const char **sp, CMN_REF *ref)
{
	const char *s = *sp + 1;

	ref->comma = 0;
	ref->width = 0;
	ref->places = CMN_NO_PLACES;
	if (*s == ',') {
		ref->comma = 1;
		++s;
	}
	while (*s >= '0' && *s <= '9') {
		if (ref->width >= 10)
			return CMN_E_BAD_FORMAT;
		ref->width = (uint8_t)(ref->width * 10 + (*s++ - '0'));
	}
	if (*s == '.') {
		if (s[1] < '0' || s[1] > '3')
			return CMN_E_BAD_FORMAT;
		ref->places = (uint8_t)(s[1] - '0');
		s += 2;
	}
	if (*s < 'A' || *s > 'Z' || s[1] < '0' || s[1] > '9')
		return CMN_E_BAD_FORMAT;
	ref->letter = (uint8_t)*s;
	ref->reg = (uint8_t)(s[1] - '0');
	*sp = s + 2;
	return CMN_CONTINUE;
}

/* A plain reference with the given letter and no modifiers */
static int plain(const char **s, uint8_t letter, uint8_t *reg)
{
	CMN_REF ref;
	int st;

	if (**s != CMN_ESCAPE)
		return CMN_E_BAD_FORMAT;
	if ((st = cmn_reference(s, &ref)) != 0)
		return st;
	if (ref.letter != letter || ref.comma || ref.width || ref.places != CMN_NO_PLACES)
		return CMN_E_BAD_FORMAT;
	*reg = ref.reg;
	return CMN_CONTINUE;
}

#define clear_flags(vm)	((vm)->f &= (uint8_t)~(F_O | F_U))

/* Whether t starts with the escape, the letter and a digit: a plain
   reference with no comma, width or places, the usual case, which
   callers take without calling plain() */
#define QUICK(t, letter)	((t)[0] == CMN_ESCAPE && (t)[1] == (letter) \
	&& (t)[2] >= '0' && (t)[2] <= '9')

static int separator(char c)
{
	return c == ' ' || c == '\t' || c == ',';
}
HOT_END

/*
	Devices for S0 and S1 DEV: a byte at a time, each message ending with
	a 0 byte. A device a target lacks has no functions, and using it is a
	run-time error.
*/
typedef struct {
	const char *name;
	int (*put)(uint8_t b);	/* send a byte: CMN_CONTINUE or CMN_E_IO */
	int (*get)(void);	/* a received byte, or -1 if none yet */
} DEVICE;

#ifdef __CX16__
/* VIA2 expansion at $9F10; reading $FF means no data yet */
#define VIA2_DATA	(*(volatile uint8_t *)0x9F10)

static int via2_put(uint8_t b)
{
	VIA2_DATA = b;
	return CMN_CONTINUE;
}

static int via2_get(void)
{
	uint8_t b = VIA2_DATA;

	return b == 0xFF ? -1 : (int)b;
}
#else
#define via2_put	0
#define via2_get	0
#endif

#define DEVICES		1
static const DEVICE devices[DEVICES] = {
	{"VIA2", via2_put, via2_get}
};

/* Part of a line received from each device, kept between calls */
static char device_line[DEVICES][INPUT_LINE];
static uint8_t device_len[DEVICES], device_over[DEVICES];

HOT_BEGIN
/* Parse "NAME" and the space after it, setting *d and returning the rest */
static int device(const char *s, int *d, const char **rest)
{
	const char *name = s;
	size_t len;

	while ((*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9'))
		++s;
	len = (size_t)(s - name);
	for (*d = 0; *d < DEVICES; ++*d)
		if (strlen(devices[*d].name) == len && !strncmp(devices[*d].name, name, len))
			break;
	if (*d == DEVICES)
		return CMN_E_BAD_DEVICE;
	if (*s && *s != ' ')
		return CMN_E_BAD_FORMAT;
	*rest = *s ? s + 1 : s;
	return CMN_CONTINUE;
}

/* Parse the \eDn references of an input string; with prompt, text before
   the first reference is a prompt of *len characters */
static int references(const char *s, int prompt, uint8_t *regs, int *n, size_t *len)
{
	/* worked on in static locals (see HOT_BEGIN), which are faster
	   than the parameters */
	const char *t = s;
	int k = 0, st;

	if (prompt)
		while (*t && *t != CMN_ESCAPE)
			++t;
	*len = (size_t)(t - s);
	*n = 0;
	while (*t) {
		if (*t == ' ') {
			++t;
			continue;
		}
		if (k == CMN_REGISTERS)
			return CMN_E_BAD_FORMAT;
		if (QUICK(t, 'D')) {
			regs[k++] = (uint8_t)(t[2] - '0');
			t += 3;
		} else if ((st = plain(&t, 'D', &regs[k++])) != 0)
			return st;
		*n = k;
	}
	return CMN_CONTINUE;
}
HOT_END

/* Set the registers from the numbers on a line, or set O */
static int parse_line(CMN_VM *vm, const char *p, const uint8_t *regs, int n)
{
	int32_t values[CMN_REGISTERS];
	int i;

	for (i = 0; i < n; ++i) {
		while (separator(*p))
			++p;
		if (cmn_parse(&p, &values[i]) != NUM_OK
				|| !(separator(*p) || *p == '\r' || *p == '\n' || !*p)) {
			vm->f |= F_O;
			return CMN_CONTINUE;
		}
	}
	while (separator(*p) || *p == '\r' || *p == '\n')
		++p;
	if (*p) {
		vm->f |= F_O;
		return CMN_CONTINUE;
	}
	for (i = 0; i < n; ++i)
		vm->r[regs[i]] = values[i];
	return CMN_CONTINUE;
}

/* Whether the last line read from the console [0] or the data file [1]
   ended with CR, so that a LF right after it belongs to that line */
static uint8_t after_cr[2];

/*
	Read a line ending with LF, CR or CR LF into line. Return 1 if one
	was read, 0 at end of file or -1 for an error, and set *over if the
	line was too long. A CR is never followed by a read ahead, so a
	console line is complete when its end arrives.
*/
static int read_line(FILE *in, uint8_t *cr, char *line, int *over)
{
	size_t len = 0;
	int c;

	*over = 0;
	for (;;) {
		c = getc(in);
		if (c == '\n' && *cr) {
			*cr = 0;
			continue;
		}
		*cr = c == '\r';
		if (c == EOF) {
			if (ferror(in))
				return -1;
			if (!len && !*over)
				return 0;
			break;
		}
		if (c == '\n' || c == '\r')
			break;
		if (len < INPUT_LINE - 1)
			line[len++] = (char)c;
		else
			*over = 1;
	}
	line[len] = '\0';
	return 1;
}

/* Read one line from the console (with a prompt) or the data file */
static int read_file(CMN_VM *vm, const char *s, int data)
{
	char line[INPUT_LINE];
	uint8_t regs[CMN_REGISTERS];
	int n, st, over;
	size_t len;
	FILE *in = stdin;

	if ((st = references(s, !data, regs, &n, &len)) != 0)
		return st;
	if (!n)
		return CMN_E_BAD_FORMAT;
	if (!vm)
		return CMN_CONTINUE;

	if (data) {
		if (!data_file && !(data_file = fopen(data_name, CMN_READ)))
			return CMN_E_DATA_FILE;
		in = data_file;
	} else if ((len && fwrite(s, 1, len, stdout) != len) || fflush(stdout) == EOF) {
		return CMN_E_IO;
	}
	clear_flags(vm);
	if (!data)
		column = 0;	/* the line typed ends with a newline */
	if ((st = read_line(in, &after_cr[data], line, &over)) < 0)
		return CMN_E_IO;
	if (!st) {
		vm->f |= F_U;
		return CMN_CONTINUE;
	}
	if (over) {
		vm->f |= F_O;
		return CMN_CONTINUE;
	}
	return parse_line(vm, line, regs, n);
}

/* Read from a device without waiting: U if no complete line has arrived */
static int read_device(CMN_VM *vm, const char *s)
{
	uint8_t regs[CMN_REGISTERS];
	int d, n, st, c, over;
	size_t len;

	if ((st = device(s, &d, &s)) != 0 || (st = references(s, 0, regs, &n, &len)) != 0)
		return st;
	if (!n)
		return CMN_E_BAD_FORMAT;
	if (!vm)
		return CMN_CONTINUE;
	if (!devices[d].get)
		return CMN_E_NO_DEVICE;

	clear_flags(vm);
	for (;;) {
		if ((c = devices[d].get()) < 0) {
			vm->f |= F_U;
			return CMN_CONTINUE;
		}
		if (!c)
			break;
		if (device_len[d] < INPUT_LINE - 1)
			device_line[d][device_len[d]++] = (char)c;
		else
			device_over[d] = 1;
	}
	device_line[d][device_len[d]] = '\0';
	over = device_over[d];
	device_len[d] = device_over[d] = 0;
	if (over) {
		vm->f |= F_O;
		return CMN_CONTINUE;
	}
	return parse_line(vm, device_line[d], regs, n);
}

/*
	The shared area, where S1 SHR leaves numbers under a tag for S0 SHR
	to read, in this program or a later one. On the Commander X16 it is
	golden RAM, $0400-$07FF, which keeps its contents from one run of the
	interpreter to the next; elsewhere it lasts for one run.

	Layout: "SHR" and a version byte, then entries, then a 0 byte. An
	entry is the tag's length, the tag, the count of numbers, and the
	numbers, 4 bytes each, least significant first. A tag is written
	again by removing its entry and adding the new one at the end. If
	the area does not hold a valid layout, as at power on, it is
	cleared on first use.
*/
#define SHARE_SIZE	1024
#define SHARE_HEAD	4
#define TAG_MAX		15

#ifdef __CX16__
#define share		((uint8_t *)0x0400)
#else
static uint8_t share[SHARE_SIZE];
#endif

HOT_BEGIN
/* The offset of the end marker, after making the layout valid */
static uint16_t share_end(void)
{
	uint16_t p = SHARE_HEAD;

	if (share[0] == 'S' && share[1] == 'H' && share[2] == 'R' && share[3] == 1) {
		while (p < SHARE_SIZE && share[p]) {
			if (share[p] > TAG_MAX)
				break;
			p += 1 + share[p];
			if (p >= SHARE_SIZE || share[p] > CMN_REGISTERS)
				break;
			p += 1 + 4 * share[p];
		}
		if (p < SHARE_SIZE && !share[p])
			return p;
	}
	share[0] = 'S';
	share[1] = 'H';
	share[2] = 'R';
	share[3] = 1;
	share[SHARE_HEAD] = 0;
	return SHARE_HEAD;
}

/* The offset of the entry for the tag, or 0 */
static uint16_t share_find(const char *tag, uint8_t len, uint16_t end)
{
	uint16_t p = SHARE_HEAD;

	while (p < end) {
		if (share[p] == len && !memcmp(share + p + 1, tag, len))
			return p;
		p += 1 + share[p];
		p += 1 + 4 * share[p];
	}
	return 0;
}

/* Parse "TAG" and the space after it: letters, digits, '-', '_' and '.' */
static int share_tag(const char *s, uint8_t *len, const char **rest)
{
	const char *t = s;	/* a static local, faster than s */

	while ((*t >= 'A' && *t <= 'Z') || (*t >= 'a' && *t <= 'z') || (*t >= '0' && *t <= '9')
			|| *t == '-' || *t == '_' || *t == '.')
		++t;
	if (t == s || t - s > TAG_MAX || (*t && *t != ' '))
		return CMN_E_BAD_TAG;
	*len = (uint8_t)(t - s);
	*rest = *t ? t + 1 : t;
	return CMN_CONTINUE;
}

/* S0 SHR: U if the tag is not there, O if it holds another count */
static int share_read(CMN_VM *vm, const char *s)
{
	uint8_t regs[CMN_REGISTERS], len;
	const char *rest;
	uint16_t end, p;
#ifdef CMN_LITTLE_ENDIAN
	uint8_t *d;
#else
	uint32_t v;
	int j;
#endif
	int n, i, st;
	size_t plen;

	if ((st = share_tag(s, &len, &rest)) != 0 || (st = references(rest, 0, regs, &n, &plen)) != 0
			|| !vm)
		return st;
	clear_flags(vm);
	end = share_end();
	if (!(p = share_find(s, len, end))) {
		vm->f |= F_U;
		return CMN_CONTINUE;
	}
	p += 1 + len;
	if (share[p++] != n) {
		vm->f |= F_O;
		return CMN_CONTINUE;
	}
	for (i = 0; i < n; ++i, p += 4) {
#ifdef CMN_LITTLE_ENDIAN
		/* the area is little-endian too: copy the bytes */
		d = (uint8_t *)&vm->r[regs[i]];
		d[0] = share[p];
		d[1] = share[p + 1];
		d[2] = share[p + 2];
		d[3] = share[p + 3];
#else
		v = 0;
		for (j = 3; j >= 0; --j)
			v = v << 8 | share[p + j];
		vm->r[regs[i]] = (int32_t)v;
#endif
	}
	return CMN_CONTINUE;
}

/* S1 SHR: replace the tag's entry; a run-time error if it does not fit */
static int share_write(CMN_VM *vm, const char *s)
{
	uint8_t regs[CMN_REGISTERS], len;
	const char *rest;
	uint16_t end, p, old = 0, size;
#ifdef CMN_LITTLE_ENDIAN
	const uint8_t *d;
#else
	uint32_t v;
	int j;
#endif
	int n, i, st;
	size_t plen;

	if ((st = share_tag(s, &len, &rest)) != 0 || (st = references(rest, 0, regs, &n, &plen)) != 0
			|| !vm)
		return st;
	end = share_end();
	size = (uint16_t)(2 + len + 4 * n);
	if ((p = share_find(s, len, end)) != 0)
		old = (uint16_t)(2 + len + 4 * share[p + 1 + len]);
	if ((uint32_t)end - old + size >= SHARE_SIZE)
		return CMN_E_SHARE_FULL;
	if (old) {
		memmove(share + p, share + p + old, (size_t)(end + 1 - (p + old)));
		end -= old;
	}
	share[end++] = len;
	memcpy(share + end, s, len);
	end += len;
	share[end++] = (uint8_t)n;
	for (i = 0; i < n; ++i) {
#ifdef CMN_LITTLE_ENDIAN
		d = (const uint8_t *)&vm->r[regs[i]];
		share[end++] = d[0];
		share[end++] = d[1];
		share[end++] = d[2];
		share[end++] = d[3];
#else
		v = (uint32_t)vm->r[regs[i]];
		for (j = 0; j < 4; ++j, v >>= 8)
			share[end++] = (uint8_t)(v & 0xFF);
#endif
	}
	share[end] = 0;
	return CMN_CONTINUE;
}

static int input(CMN_VM *vm, const char *s)
{
	const char *p;

	if ((p = COMMAND(s, "CON")) != 0)
		return read_file(vm, p, 0);
	if ((p = COMMAND(s, "DAT")) != 0)
		return read_file(vm, p, 1);
	if ((p = COMMAND(s, "DEV")) != 0)
		return read_device(vm, p);
	if ((p = COMMAND(s, "SHR")) != 0)
		return share_read(vm, p);
	return CMN_E_BAD_OPERATION;
}
HOT_END

HOT_BEGIN
/* Encode the character for v (code point int(v)) in UTF-8, return its
   length; with one_line, newline and carriage return are replaced too */
static size_t utf8(int32_t v, char *buf, int one_line)
{
	uint32_t c = 0xFFFDUL;

	if (v != CMN_INVALID && v >= 0) {
		c = (uint32_t)(v / CMN_SCALE);
		if (!(c == '\t' || (!one_line && (c == '\n' || c == '\r')) || (c >= 0x20 && c < 0x7F)
				|| (c >= 0xA0 && c < 0xD800UL) || (c >= 0xE000UL && c <= 0x10FFFFUL)))
			c = 0xFFFDUL;
	}
	if (c < 0x80) {
		buf[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		buf[0] = (char)(0xC0 | (c >> 6));
		buf[1] = (char)(0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000UL) {
		buf[0] = (char)(0xE0 | (c >> 12));
		buf[1] = (char)(0x80 | ((c >> 6) & 0x3F));
		buf[2] = (char)(0x80 | (c & 0x3F));
		return 3;
	}
	buf[0] = (char)(0xF0 | (c >> 18));
	buf[1] = (char)(0x80 | ((c >> 12) & 0x3F));
	buf[2] = (char)(0x80 | ((c >> 6) & 0x3F));
	buf[3] = (char)(0x80 | (c & 0x3F));
	return 4;
}

/* Where print writes: a file, or if that is 0, a device */
static FILE *sink;
static const DEVICE *sink_device;

static int put(const char *p, size_t n)
{
	int st;

	for (; n; --n, ++p) {
		if (sink) {
#ifdef __CBM__
			/* the console ends lines with CR */
			if (*p == '\n' && (sink == stdout || sink == stderr)) {
				if (putc('\r', sink) == EOF)
					return CMN_E_IO;
				if (sink == stdout)
					column = 0;
				continue;
			}
#endif
			if (putc(*p, sink) == EOF)
				return CMN_E_IO;
			if (sink == stdout) {
				if (*p == '\n' || *p == '\r')
					column = 0;
				else if (((uint8_t)*p & 0xC0) != 0x80)
					++column;
			}
		} else if ((st = sink_device->put((uint8_t)*p)) != 0) {
			return st;
		}
	}
	return CMN_CONTINUE;
}

/* Spaces up to column int(v) of the console, or with zone to the next
   multiple of int(v) columns, at least one. Columns stop at 255, as in
   BASIC's TAB(. */
static int tab(int32_t v, int zone)
{
	uint16_t to;
	int st;

	/* the invalid value is negative too; below 255, v / 8 fits 16 bits */
	to = v < 0 ? 0 : v >= 255 * CMN_SCALE ? 255 : (uint16_t)((uint16_t)((uint32_t)v >> 3) / 125);
	if (zone) {
		if (!to)
			return CMN_CONTINUE;
		to = (uint16_t)(column + to - column % to);
	}
	while (column < to)
		if ((st = put(" ", 1)) != 0)
			return st;
	return CMN_CONTINUE;
}

static int pad(size_t len, uint8_t width)
{
	int st;

	for (; len < width; ++len)
		if ((st = put(" ", 1)) != 0)
			return st;
	return CMN_CONTINUE;
}

/* Print to f, or if f is 0 to device d, or with vm == 0 only check; with
   one_line, the text must not hold a newline or carriage return */
static int print(CMN_VM *vm, const char *s, FILE *f, const DEVICE *d, int one_line)
{
	char buf[CMN_FORMAT_LEN];
	CMN_REF ref;
	size_t len;
	int st;

	sink = f;
	sink_device = d;
	while (*s) {
		if (*s != CMN_ESCAPE) {
			if (one_line && (*s == '\n' || *s == '\r'))
				return CMN_E_BAD_FORMAT;
			if (vm && (st = put(s, 1)) != 0)
				return st;
			++s;
			continue;
		}
		if ((st = cmn_reference(&s, &ref)) != 0)
			return st;
		if (ref.letter == 'C') {
			if (ref.comma || ref.places != CMN_NO_PLACES)
				return CMN_E_BAD_FORMAT;
			if (!vm)
				continue;
			len = utf8(vm->r[ref.reg], buf, one_line);
			/* one character, however many bytes */
			if ((st = pad(1, ref.width)) != 0 || (st = put(buf, len)) != 0)
				return st;
			continue;
		}
		if (ref.letter == 'T' || ref.letter == 'Z') {
			/* a column of the console, which only it keeps */
			if (f != stdout || ref.comma || ref.width || ref.places != CMN_NO_PLACES)
				return CMN_E_BAD_FORMAT;
			if (!vm)
				continue;
			if ((st = tab(vm->r[ref.reg], ref.letter == 'Z')) != 0)
				return st;
			continue;
		}
		if (ref.letter == 'B') {
			/* as Commodore BASIC prints a number */
			if (ref.comma || ref.width || ref.places != CMN_NO_PLACES)
				return CMN_E_BAD_FORMAT;
			if (!vm)
				continue;
			cmn_format_basic(vm->r[ref.reg], buf);
			if ((st = put(buf, strlen(buf))) != 0)
				return st;
			continue;
		}
		if (ref.letter != 'D')
			return CMN_E_BAD_FORMAT;
		if (!vm)
			continue;
		cmn_format_places(vm->r[ref.reg], ref.places == CMN_NO_PLACES ? 3 : ref.places,
			ref.comma, buf);
		len = strlen(buf);
		if ((st = pad(len, ref.width)) != 0 || (st = put(buf, len)) != 0)
			return st;
	}
	return CMN_CONTINUE;
}

int cmn_print(CMN_VM *vm, const char *s, FILE *f)
{
	return print(vm, s, f, 0, 0);
}
HOT_END

/* The current local time, ISO 8601 with no time zone, to the second;
   all zeroes if the time is not known, or if built with CMN_NO_CLOCK for
   targets without a clock */
#ifndef CMN_NO_CLOCK
static void two(char *p, int v)
{
	p[0] = (char)('0' + v / 10 % 10);
	p[1] = (char)('0' + v % 10);
}
#endif

static void timestamp(char *buf)
{
#ifndef CMN_NO_CLOCK
	/* not strftime: on Commodore targets cc65 reads its conversion
	   letters as PETSCII */
	time_t t = time(0);
	struct tm *tm = t == (time_t)-1 ? 0 : localtime(&t);
	int32_t year;

	if (tm && tm->tm_year >= 0 && tm->tm_year <= 8099) {
		year = (int32_t)tm->tm_year + 1900;
		strcpy(buf, "0000-00-00T00:00:00");
		buf[0] = (char)('0' + year / 1000);
		buf[1] = (char)('0' + year / 100 % 10);
		buf[2] = (char)('0' + year / 10 % 10);
		buf[3] = (char)('0' + year % 10);
		two(buf + 5, tm->tm_mon + 1);
		two(buf + 8, tm->tm_mday);
		two(buf + 11, tm->tm_hour);
		two(buf + 14, tm->tm_min);
		two(buf + 17, tm->tm_sec);
		return;
	}
#endif
	strcpy(buf, "0000-00-00T00:00:00");
}

HOT_BEGIN
static int output(CMN_VM *vm, const char *s)
{
	char stamp[TIMESTAMP_LEN];
	const char *p;
	int st, d;

	if ((p = COMMAND(s, "CON")) != 0)
		return print(vm, p, stdout, 0, 0);
	if ((p = COMMAND(s, "DEV")) != 0) {
		/* check first, so a bad message sends nothing */
		if ((st = device(p, &d, &p)) != 0 || (st = print(0, p, 0, 0, 0)) != 0 || !vm)
			return st;
		if (!devices[d].put)
			return CMN_E_NO_DEVICE;
		if ((st = print(vm, p, 0, &devices[d], 0)) != 0)
			return st;
		return devices[d].put(0);
	}
	if ((p = COMMAND(s, "SHR")) != 0)
		return share_write(vm, p);
	if (!(p = COMMAND(s, "LOG")))
		return CMN_E_BAD_OPERATION;
	/* check first, so a bad entry writes nothing */
	if ((st = print(0, p, 0, 0, 1)) != 0 || !vm)
		return st;
	/* CBM DOS appends only to a file that exists, so create it if need be */
	if (!log_file && !(log_file = fopen(log_name, CMN_APPEND))
			&& !(log_file = fopen(log_name, CMN_WRITE)))
		return CMN_E_LOG_FILE;
	timestamp(stamp);
	if (fputs(stamp, log_file) == EOF || putc(' ', log_file) == EOF)
		return CMN_E_IO;
	if ((st = print(vm, p, log_file, 0, 1)) != 0)
		return st;
	if (putc('\n', log_file) == EOF || fflush(log_file) == EOF)
		return CMN_E_IO;
	return CMN_CONTINUE;
}

/* Operations named in S2 and S3 strings */
typedef struct {
	const char *name;
	int places;	/* whether .places is allowed */
	int args;	/* number of \eRn references */
	int code;
} OPERATION;


/* Parse "NAME[.p] \eRa \eRb ...", setting *op, *places and regs; with
   rest, text may follow after a space, and *rest is set to it, or to 0 */
static int operation(const char *s, const OPERATION *table, const OPERATION **op,
	int *places, uint8_t *regs, const char **rest)
{
	const char *name = s, *n, *t;
	const OPERATION *o;
	size_t len, k;
	int i, st;

	while (*s >= 'A' && *s <= 'Z')
		++s;
	len = (size_t)(s - name);
	/* compared here, not in a function: cc65 keeps parameters on its
	   slow stack, and this function's locals are static */
	for (o = table; o->name; ++o) {
		for (n = o->name, t = name, k = len; k && *n == *t; ++n, ++t, --k)
			;
		if (!k && !*n)
			break;
	}
	*op = o;
	if (!o->name)
		return CMN_E_BAD_OPERATION;
	*places = 0;
	if (*s == '.') {
		if (!o->places || s[1] < '0' || s[1] > '3')
			return CMN_E_BAD_FORMAT;
		*places = s[1] - '0';
		s += 2;
	}
	for (t = s, i = 0; i < o->args; ++i) {
		if (*t++ != ' ')
			return CMN_E_BAD_FORMAT;
		while (*t == ' ')
			++t;
		if (QUICK(t, 'R')) {
			regs[i] = (uint8_t)(t[2] - '0');
			t += 3;
		} else if ((st = plain(&t, 'R', &regs[i])) != 0)
			return st;
	}
	if (rest) {
		*rest = 0;
		if (*t == ' ') {
			*rest = t + 1;
			return CMN_CONTINUE;
		}
	}
	return *t ? CMN_E_BAD_FORMAT : CMN_CONTINUE;
}

#define OP_SQRT		-1
#define OP_FRAC		-2
#define OP_RND		-3

/*
	RND: a 16-bit xorshift (7, 9, 8), whose states run through every value
	but 0, so 0 marks a job that hasn't drawn yet; 16 bits keep it small
	and quick on a 6502. A draw of 65000 or more is drawn again, so the
	remainder below 1000 has no bias.
*/
#define RND_START	0x5EEDU

static uint16_t draw(CMN_VM *vm)
{
	uint16_t x = vm->seed ? vm->seed : RND_START;

	do {
		x ^= (uint16_t)(x << 7);
		x ^= (uint16_t)(x >> 9);
		x ^= (uint16_t)(x << 8);
	} while (x >= 65000U);
	vm->seed = x;
	return (uint16_t)(x % 1000);
}

static int32_t rnd(CMN_VM *vm, int32_t v)
{
	uint16_t r;

	if (v < 0) {
		/* the same negative argument always starts the same sequence */
		vm->seed = (uint16_t)((uint16_t)v ^ RND_START);
		if (!vm->seed)
			vm->seed = RND_START;
	}
	r = draw(vm);
	if (!v)
		r = (uint16_t)((r ^ draw(vm)) % 1000);
	return r;
}

static const OPERATION math_operations[] = {
	{"SQRT", 0, 2, OP_SQRT},
	{"FRAC", 0, 2, OP_FRAC},
	{"RND", 0, 2, OP_RND},
	{"INT", 1, 2, ROUND_TRUNC},
	{"FLOOR", 1, 2, ROUND_FLOOR},
	{"CEIL", 1, 2, ROUND_CEIL},
	{"ROUND", 1, 2, ROUND_EVEN},
	{0, 0, 0, 0}
};

static int math(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	uint8_t regs[2];
	int places, st;
	int32_t v;

	if ((st = operation(s, math_operations, &op, &places, regs, 0)) != 0 || !vm)
		return st;

	v = vm->r[regs[1]];
	if (v == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	switch (op->code) {
		case OP_SQRT: st = cmn_sqrt(v, &vm->r[regs[0]]); break;
		case OP_FRAC: st = cmn_mod(v, CMN_SCALE, &vm->r[regs[0]]); break;
		case OP_RND: vm->r[regs[0]] = rnd(vm, v); st = NUM_OK; break;
		default: st = cmn_round(v, places, op->code, &vm->r[regs[0]]); break;
	}
	clear_flags(vm);
	if (st != NUM_OK)
		vm->f |= F_O;
	return CMN_CONTINUE;
}

#define OP_COPY		0
#define OP_FILL		1
#define OP_SUM		2

static const OPERATION data_operations[] = {
	{"COPY", 0, 3, OP_COPY},
	{"FILL", 0, 3, OP_FILL},
	{"SUM", 0, 3, OP_SUM},
	{0, 0, 0, 0}
};

/* Convert a start index and count to a range of cells, which must lie
   inside the data; a count of zero is allowed anywhere up to the end */
static int range(CMN_VM *vm, int32_t start, int32_t count, uint16_t *first, uint16_t *n)
{
	if (start == CMN_INVALID || count == CMN_INVALID)
		return CMN_E_INVALID_OPERAND;
	start /= CMN_SCALE;
	count /= CMN_SCALE;
	if (start < 0 || count < 0 || start > (int32_t)vm->data_len
			|| count > (int32_t)vm->data_len - start)
		return CMN_E_DATA_RANGE;
	*first = (uint16_t)start;
	*n = (uint16_t)count;
	return CMN_CONTINUE;
}

static int data(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	uint8_t regs[3];
	uint16_t to, from, n, i;
	int places, st;
	int32_t sum, v;

	if ((st = operation(s, data_operations, &op, &places, regs, 0)) != 0 || !vm)
		return st;

	switch (op->code) {
		case OP_COPY:
			if ((st = range(vm, vm->r[regs[0]], vm->r[regs[2]], &to, &n)) != 0
					|| (st = range(vm, vm->r[regs[1]], vm->r[regs[2]], &from, &n)) != 0)
				return st;
			if (n)
				memmove(vm->data + to, vm->data + from, (size_t)n * sizeof(int32_t));
			break;
		case OP_FILL:
			if ((st = range(vm, vm->r[regs[0]], vm->r[regs[2]], &to, &n)) != 0)
				return st;
			v = vm->r[regs[1]];
			for (i = 0; i < n; ++i)
				vm->data[to + i] = v;
			break;
		case OP_SUM:
			if ((st = range(vm, vm->r[regs[1]], vm->r[regs[2]], &from, &n)) != 0)
				return st;
			sum = 0;
			st = NUM_OK;
			for (i = 0; i < n && st == NUM_OK; ++i) {
				v = vm->data[from + i];
				if (v == CMN_INVALID)
					return CMN_E_INVALID_OPERAND;
				st = cmn_add(sum, v, &sum);
			}
			vm->r[regs[0]] = sum;
			clear_flags(vm);
			if (st != NUM_OK)
				vm->f |= F_O;
			break;
	}
	return CMN_CONTINUE;
}

/*
	S4 graphics. On the Commander X16 it calls the KERNAL's graphics and
	framebuffer routines, in ROM, from C: their arguments go in the
	virtual registers r0-r15 at $02-$21, and in A and X, which a
	__fastcall__ call sets from its last argument. Routines needing Y or
	the carry are avoided: screen_mode is called through cc65's
	videomode(), and filled rectangles are drawn a row at a time.
*/
#ifdef __CX16__
#define KR(n)		(*(volatile uint16_t *)(2 + 2 * (n)))
#define KCALL(a)	((void (*)(void))(a))()
#define KCALL_AX(a, v)	((void (__fastcall__ *)(uint16_t))(a))(v)
#define GRAPH_INIT		0xFF20
#define GRAPH_SET_COLORS	0xFF29
#define GRAPH_DRAW_LINE		0xFF2C
#define GRAPH_PUT_CHAR		0xFF41
#define FB_SET_PALETTE		0xFEFC
#define FB_CURSOR_POSITION	0xFEFF
#define FB_SET_PIXEL		0xFF0B
#define FB_FILL_PIXELS		0xFF17

static signed char text_mode;

/* A character at the KERNAL's text position: printable ASCII, else '?';
   UTF-8 continuation bytes are skipped */
static int screen_put(uint8_t b)
{
	if ((b & 0xC0) == 0x80)
		return CMN_CONTINUE;
	if (b < 0x20 || b > 0x7E)
		b = '?';
	KCALL_AX(GRAPH_PUT_CHAR, b);
	return CMN_CONTINUE;
}

static const DEVICE screen_device = {"", screen_put, 0};
#endif

static uint8_t screen_on;

#define OP_SCREEN	0
#define OP_PSET		1
#define OP_LINE		2
#define OP_FRAME	3
#define OP_RECT		4
#define OP_PALETTE	5
#define OP_CHAR		6

static const OPERATION graphics_operations[] = {
	{"SCREEN", 0, 1, OP_SCREEN},
	{"PSET", 0, 3, OP_PSET},
	{"LINE", 0, 5, OP_LINE},
	{"FRAME", 0, 5, OP_FRAME},
	{"RECT", 0, 5, OP_RECT},
	{"PALETTE", 0, 4, OP_PALETTE},
	{"CHAR", 0, 3, OP_CHAR},
	{0, 0, 0, 0}
};

/* What each operation's references hold, as an index into the limits:
   x, y, a colour or palette entry, a nibble of colour, on or off */
static const char *const graphics_args[] = {"4", "012", "01012", "01012", "01012", "2333", "012"};
static const uint16_t graphics_limits[] = {320, 240, 256, 16, 2};

/* int(r) from 0 to 319, else 0xFFFF, out of range of every argument; a
   single argument, which cc65 passes in registers. S5 uses it too. */
static uint16_t screen_value(int32_t r)
{
	/* the invalid value is negative too; below 320, r / 8 fits 16 bits */
	if (r < 0 || r >= 320 * CMN_SCALE)
		return 0xFFFF;
	return (uint16_t)((uint16_t)((uint32_t)r >> 3) / 125);
}

#ifdef __CX16__
/* The corners of LINE, then of FRAME's four sides: indices of x1 y1 x2 y2 */
static const uint8_t sides[] = {0, 1, 2, 3, 0, 1, 2, 1, 0, 3, 2, 3, 0, 1, 0, 3, 2, 1, 2, 3};
#endif

static int graphics(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	const char *text, *k;
	uint8_t regs[5], code, i;
#ifdef __CX16__
	uint8_t j, end, c;
#endif
	uint16_t v[5], t;
	int32_t *r;
	int places, st;

	if ((st = operation(s, graphics_operations, &op, &places, regs, &text)) != 0)
		return st;
	code = (uint8_t)op->code;
	if (text ? code != OP_CHAR : code == OP_CHAR)
		return CMN_E_BAD_FORMAT;
	/* text, checked as for S1, on one line */
	if (text && (st = print(0, text, 0, 0, 1)) != 0)
		return st;
	if (!vm)
		return CMN_CONTINUE;

	/* a static copy: cc65 keeps parameters on its slow stack */
	r = vm->r;
	for (k = graphics_args[code], i = 0; *k; ++k, ++i)
		if ((v[i] = screen_value(r[regs[i]])) >= graphics_limits[*k - '0'])
			return CMN_E_RANGE;
	if (code == OP_SCREEN) {
#ifdef __CX16__
		if (*v) {
			t = (uint16_t)videomode(VIDEOMODE_320x240);
			if (!screen_on)
				text_mode = (signed char)t;
			/* cleared to the default background, white */
			KR(0) = 0;
			KCALL(GRAPH_INIT);
		} else if (screen_on) {
			videomode(text_mode);
		}
#endif
		screen_on = (uint8_t)*v;
		return CMN_CONTINUE;
	}
	if (!screen_on)
		return CMN_E_NO_SCREEN;
	/* a pixel is a rectangle of one */
	if (code == OP_PSET) {
		v[4] = v[2];
		v[2] = v[0];
		v[3] = v[1];
		code = OP_RECT;
	}
	/* corners in order: left, top, right, bottom */
	if (code == OP_FRAME || code == OP_RECT) {
		if (v[0] > v[2]) {
			t = v[0];
			v[0] = v[2];
			v[2] = t;
		}
		if (v[1] > v[3]) {
			t = v[1];
			v[1] = v[3];
			v[3] = t;
		}
	}
#ifdef __CX16__
	if (code == OP_PALETTE) {
		/* 0000RRRR GGGGBBBB, as VERA keeps it */
		t = v[1] << 8 | v[2] << 4 | v[3];
		KR(0) = (uint16_t)&t;
		KCALL_AX(FB_SET_PALETTE, 0x100 | *v);
		return CMN_CONTINUE;
	}
	/* the colour: CHAR's third, else the fifth (where PSET's now is) */
	c = (uint8_t)v[code == OP_CHAR ? 2 : 4];
	if (code == OP_RECT) {
		for (; v[1] <= v[3]; ++v[1]) {
			KR(0) = *v;
			KR(1) = v[1];
			KCALL(FB_CURSOR_POSITION);
			KR(0) = v[2] - *v + 1;
			KR(1) = 1;
			KCALL_AX(FB_FILL_PIXELS, c);
		}
		return CMN_CONTINUE;
	}
	KCALL_AX(GRAPH_SET_COLORS, (uint16_t)c << 8 | c);
	if (code == OP_CHAR) {
		KR(0) = *v;
		KR(1) = v[1];
		return print(vm, text, 0, &screen_device, 1);
	}
	/* LINE, or FRAME's four sides */
	for (i = code == OP_LINE ? 0 : 4, end = code == OP_LINE ? 4 : 20; i < end; ) {
		for (j = 0; j < 4; ++j)
			KR(j) = v[sides[i++]];
		KCALL(GRAPH_DRAW_LINE);
	}
#endif
	return CMN_CONTINUE;
}

/*
	S5 sound. On the Commander X16 it writes VERA's PSG registers, four
	for each voice at $1:F9C0: the frequency word (Hz * 2^17 / 48828.125),
	right and left bits with the volume, and the waveform with the pulse
	width. A note with a duration ends by cmn_sound(), which cmn calls
	between turns and which reads the KERNAL's clock, in sixtieths.
*/
#define VOICES		16

#ifdef __CX16__
#define PSG		0xF9C0
/* VERA_ADDR_H: bank 1, incrementing by 1 */
#define PSG_HIGH	0x11
/* the voice's start, and its length in ticks, 0 for none */
static uint16_t note_start[VOICES], note_length[VOICES];
/* whether any voice was played, and whether a note has a duration */
static uint8_t played, timed;
/* each voice's right and left bits, inverted: 0, both, after a reset */
static uint8_t unpan[VOICES];

/* Write PSG registers from r on: 4 * voice + 0 to 3 */
static void psg(uint8_t r)
{
	VERA.control = 0;
	VERA.address = PSG + r;
	VERA.address_hi = PSG_HIGH;
}

void cmn_sound(int end)
{
	static uint16_t now, t;
	static uint8_t v;

	if (!(end ? played : timed))
		return;
	now = (uint16_t)clock();
	timed = 0;
	for (v = 0; v < VOICES; ++v) {
		t = note_length[v];
		if (end || (t && (uint16_t)(now - note_start[v]) >= t)) {
			note_length[v] = 0;
			psg(4 * v + 2);
			VERA.data0 = 0;
		} else if (t) {
			timed = 1;
		}
	}
}
#else
void cmn_sound(int end)
{
	(void)end;
}
#endif

static const OPERATION sound_operations[] = {
	{"TONE", 0, 3, 0},
	{"PLAY", 0, 4, 1},
	{"BUSY", 0, 2, 2},
	{"PAN", 0, 2, 3},
	{0, 0, 0, 0}
};

/* Limits of the arguments below 320, or 0 for one checked separately */
static const uint8_t sound_limits[][4] = {{VOICES, 4, 64}, {VOICES, 0, 64, 0}, {0, VOICES}, {VOICES, 4}};

static int sound(CMN_VM *vm, const char *s)
{
	const OPERATION *op;
	uint8_t regs[4], code, i, limit;
	uint16_t v[4];
	uint32_t f, d;
	int32_t *r;
	int places, st;

	if ((st = operation(s, sound_operations, &op, &places, regs, 0)) != 0 || !vm)
		return st;
	code = (uint8_t)op->code;
	/* a static copy: cc65 keeps parameters on its slow stack */
	r = vm->r;
	for (i = 0; i < op->args; ++i)
		if ((limit = sound_limits[code][i]) != 0 && (v[i] = screen_value(r[regs[i]])) >= limit)
			return CMN_E_RANGE;
	if (code == 3) {
#ifdef __CX16__
		/* for the voice's next PLAY */
		unpan[*v] = (uint8_t)((v[1] ^ 3) << 6);
#endif
		return CMN_CONTINUE;
	}
	if (code == 2) {
#ifdef __CX16__
		cmn_sound(0);
		r[regs[0]] = (uint16_t)(note_length[v[1]] ? CMN_SCALE : 0);
#else
		r[regs[0]] = 0;
#endif
		return CMN_CONTINUE;
	}
	/* as unsigned, a negative value is out of range too */
	f = (uint32_t)r[regs[1]];
	d = (uint32_t)r[regs[3]];
	if (code && (f > 24414UL * CMN_SCALE || d > 1000UL * CMN_SCALE))
		return CMN_E_RANGE;
#ifdef __CX16__
	if (!code) {
		psg(4 * *v + 3);
		VERA.data0 = (uint8_t)(v[1] << 6 | v[2]);
		return CMN_CONTINUE;
	}
	/* Hz * 2^17 / 48828.125 is Hz * 64 / 23841.86; in thousandths, Hz
	   * 1000 * 64 fits 32 bits, and a divisor below 32768 suits cc65 */
	f = (f << 6) / 23842;
	/* sixtieths, rounded up; cmn_sound() works out whether any are left */
	d = (d * 3 + 49) / 50;
	played = timed = 1;
	note_start[*v] = (uint16_t)clock();
	note_length[*v] = (uint16_t)d;
	psg(4 * *v);
	VERA.data0 = (uint8_t)f;
	VERA.data0 = (uint8_t)(f >> 8);
	VERA.data0 = (uint8_t)((0xC0 ^ unpan[*v]) | v[2]);
#endif
	return CMN_CONTINUE;
}

/* S9 control: ABORT, optionally followed by a space and a message;
   YIELD; TICKS and a register */
static int control(CMN_VM *vm, const char *s)
{
#ifndef __CX16__
	static uint16_t clock_ticks;
#endif
	const char *t;
	uint8_t reg;
	int st;

	if (!strcmp(s, "YIELD"))
		return vm ? CMN_YIELD : CMN_CONTINUE;
	if ((t = COMMAND(s, "TICKS")) != 0) {
		if ((st = plain(&t, 'R', &reg)) != 0)
			return st;
		if (*t)
			return CMN_E_BAD_FORMAT;
		if (vm)
#ifdef __CX16__
			vm->r[reg] = (int32_t)(uint16_t)clock() * CMN_SCALE;
#else
			/* no clock to read: each read is a sixtieth later */
			vm->r[reg] = (int32_t)clock_ticks++ * CMN_SCALE;
#endif
		return CMN_CONTINUE;
	}
	if (!(s = COMMAND(s, "ABORT")))
		return CMN_E_BAD_OPERATION;
	/* the message follows the rules for S1 output */
	if ((st = cmn_print(0, s, 0)) != 0 || !vm)
		return st;
	vm->message = s;
	return CMN_ABORT;
}
HOT_END

const CMN_FUNCTION cmn_functions[CMN_FUNCTIONS] = {
	input, output, math, data, graphics, sound, 0, 0, 0, control
};

void cmn_system(CMN_VM *vm)
{
	memcpy(vm->fn, cmn_functions, sizeof(vm->fn));
}
