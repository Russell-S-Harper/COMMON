/*
	The system operations that SYS calls: tools/cmn/system.py lists them,
	with their operands, and the streams. This file has only primitives:
	bytes in and out, graphics, sound, the clock, square root, random
	numbers and the shared slots. Formatting and reading numbers, and the
	rest, are routines in the library (lib/common.clb), written in COMMON.

	Streams. Output is kept per job (vm->out) until it can be written
	whole, so jobs taking turns don't mix their output: the console's and
	ERR's bytes until a newline, END, input from the console, or a full
	record; a log entry or a VIA2 message until END. A job writes one
	record at a time: changing to another stream writes the console's or
	ERR's bytes first, and is an error while a log entry or a VIA2
	message is unfinished.

	A byte other than a printable one, a tab, or for the console and ERR a
	newline or carriage return, is written as '?', so a program cannot
	send control sequences, and a log entry is always one line. On the
	X16, bytes 80-9F to the console or ERR, which are control codes on its
	ISO screen, are written as '?' too. GFX text shows printable ASCII only, and skips
	UTF-8 continuation bytes.
*/

#include <stdio.h>
#include <string.h>
#ifndef CMN_NO_CLOCK
#include <time.h>
#endif
#ifdef __CX16__
#include <cbm.h>
#include <cx16.h>
#include <time.h>
#endif
#include "number.h"
#include "vm.h"
#include "system.h"

static const char *log_name = "common.log", *data_name = "common.dat";
#ifdef __CX16__
/* the log's name for appending, with its type: cc65 adds only ",a",
   which CBM DOS takes as the type, so an existing log can't be written */
static char log_append[24];
#define LOG_APPEND (*log_append ? log_append : log_name)
#else
#define LOG_APPEND log_name
#endif
static FILE *log_file;
/* the job whose turn it is, counting from 1 */
uint8_t cmn_turn;

/*
	The data file's readers: each job reading it has its own handle, so
	it reads the file from its beginning, at its own pace, and jobs can't
	split each other's lines. cc65 gives each open file its own channel.
	It has 8 files, 3 of them the console's, and the log takes one, so up
	to DAT_READERS jobs read at once; another job waits until one of them
	ends or CLOSEs. A slot's job is 0 when it's free.
*/
#define DAT_READERS	4
static uint8_t dat_job[DAT_READERS];
static FILE *dat_file[DAT_READERS];
/* whether a reader's last byte was a CR */
static uint8_t dat_cr[DAT_READERS];

/* this job's reader, closed and free for another job */
static void dat_free(void)
{
	uint8_t i;

	for (i = 0; i < DAT_READERS; ++i)
		if (dat_job[i] == cmn_turn) {
			dat_job[i] = 0;
			fclose(dat_file[i]);
		}
}

/* The console's column, for COLUMN: characters since the last newline
   or carriage return, not counting UTF-8 continuation bytes. Every job
   shares it, as they share the screen. */
static uint16_t column;

/* Whether the last byte read from the console was a CR, so that a LF
   right after it belongs to the same line end */
static uint8_t con_cr;

void cmn_files(const char *log, const char *data)
{
	if (log)
		log_name = log;
	if (data)
		data_name = data;
#ifdef __CX16__
	{
		size_t n = strlen(log_name);

		if (n + 3 <= sizeof(log_append)) {
			memcpy(log_append, log_name, n);
			log_append[n] = ',';
			log_append[n + 1] = 0x53;	/* PETSCII s: sequential */
			log_append[n + 2] = 0;
		}
	}
#endif
}

void cmn_close_files(void)
{
	uint8_t i;

	if (log_file)
		fclose(log_file);
	log_file = 0;
	for (i = 0; i < DAT_READERS; ++i)
		if (dat_job[i]) {
			dat_job[i] = 0;
			fclose(dat_file[i]);
		}
}

static void clear_flags(CMN_VM *vm)
{
	vm->f &= (uint8_t)~(F_O | F_U);
}

/* int(r) from 0 to 319, else 0xFFFF, out of range of every argument:
   x, y, colours, bytes, voices, slots; a single argument, which cc65
   passes in registers */
static uint16_t small(int32_t r)
{
	/* the invalid value is negative too; below 320, r / 8 fits 16 bits */
	if (r < 0 || r >= 320 * CMN_SCALE)
		return 0xFFFF;
	return cmn_per125((uint16_t)((uint32_t)r >> 3));
}

/* t as a number, t * 1000: by 125 in 16 bits then a shift when it fits,
   which on a 6502 is much faster than a 32-bit multiply */
static int32_t whole(uint16_t t)
{
	if (t <= 524)
		return (int32_t)((uint32_t)(uint16_t)(t * 125u) << 3);
	return (int32_t)t * CMN_SCALE;
}

/* The VIA2 expansion at $9F10, the X16's only device; reading $FF means
   no data yet */
#ifdef __CX16__
#define VIA2_DATA	(*(volatile uint8_t *)0x9F10)
#endif

/*
	Graphics, on the Commander X16 through the KERNAL's graphics and
	framebuffer routines, in ROM, called from C: their arguments go in
	the virtual registers r0-r15 at $02-$21, and in A and X, which a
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
#define FB_FILL_PIXELS		0xFF17

static signed char text_mode;
#endif

static uint8_t screen_on;

HOT_BEGIN

/* Write the job's console or ERR bytes */
static int flush(CMN_VM *vm)
{
	FILE *f = vm->out_stream == STREAM_CON ? stdout : stderr;
	const char *p = vm->out;
	uint8_t n = vm->out_len;

	vm->out_len = 0;
	for (; n; --n, ++p) {
#ifdef __CBM__
		/* the console ends lines with CR */
		if (*p == '\n') {
			if (putc('\r', f) == EOF)
				return CMN_E_IO;
			if (f == stdout)
				column = 0;
			continue;
		}
#endif
		if (putc(*p, f) == EOF)
			return CMN_E_IO;
		if (f == stdout) {
			if (*p == '\n' || *p == '\r')
				column = 0;
			else if (((uint8_t)*p & 0xC0) != 0x80)
				++column;
		}
	}
	return CMN_CONTINUE;
}

/* Make way for output to stream s: another stream's console or ERR
   bytes are written, and another's log entry or message is an error */
static int switch_to(CMN_VM *vm, uint8_t s)
{
	if (!vm->out_len || vm->out_stream == s)
		return CMN_CONTINUE;
	if (vm->out_stream == STREAM_LOG || vm->out_stream == STREAM_VIA2)
		return CMN_E_RECORD_OPEN;
	return flush(vm);
}

/* The current local time, ISO 8601 with no time zone, to the second,
   and a space; all zeroes if the time is not known, or if built with
   CMN_NO_CLOCK for targets without a clock */
static void two(char *p, uint8_t v)
{
	p[0] = (char)('0' + v / 10);
	p[1] = (char)('0' + v % 10);
}

static void timestamp(char *buf)
{
#if defined(__CX16__)
	/* the KERNAL's clock, without cc65's time(), which needs mktime */
	static struct {
		uint8_t year, month, day, hours, minutes, seconds;
	} t;

	__asm__("jsr $FF50");		/* clock_get_date_time: r0-r3 */
	memcpy(&t, (void *)2, sizeof(t));
	strcpy(buf, "1900-00-00T00:00:00 ");
	if (t.year >= 100) {
		buf[0] = '2';
		buf[1] = '0';
	}
	two(buf + 2, (uint8_t)(t.year % 100));
	two(buf + 5, t.month);
	two(buf + 8, t.day);
	two(buf + 11, t.hours);
	two(buf + 14, t.minutes);
	two(buf + 17, t.seconds);
#elif !defined(CMN_NO_CLOCK)
	/* not strftime: on Commodore targets cc65 reads its conversion
	   letters as PETSCII */
	time_t now = time(0);
	struct tm *tm = now == (time_t)-1 ? 0 : localtime(&now);
	int32_t year;

	strcpy(buf, "0000-00-00T00:00:00 ");
	if (tm && tm->tm_year >= 0 && tm->tm_year <= 8099) {
		year = (int32_t)tm->tm_year + 1900;
		two(buf, (uint8_t)(year / 100));
		two(buf + 2, (uint8_t)(year % 100));
		two(buf + 5, (uint8_t)(tm->tm_mon + 1));
		two(buf + 8, (uint8_t)tm->tm_mday);
		two(buf + 11, (uint8_t)tm->tm_hour);
		two(buf + 14, (uint8_t)tm->tm_min);
		two(buf + 17, (uint8_t)tm->tm_sec);
	}
#else
	strcpy(buf, "0000-00-00T00:00:00 ");
#endif
}

/* END: write stream s's record whole */
static int end(CMN_VM *vm, uint8_t s)
{
	static char stamp[26];
	int st;
	uint8_t i;

	if (s >= STREAMS)
		return CMN_E_BAD_STREAM;
	if (s == STREAM_DAT) {
		dat_free();
		return CMN_CONTINUE;
	}
	if ((st = switch_to(vm, s)) != 0)
		return st;
	if (s == STREAM_LOG) {
		/* CBM DOS appends only to a file that exists, so create it if
		   need be */
		if (!log_file && !(log_file = fopen(LOG_APPEND, CMN_APPEND))
				&& !(log_file = fopen(log_name, CMN_WRITE)))
			return CMN_E_LOG_FILE;
		/* after switch_to, any bytes kept are the entry's */
		timestamp(stamp);
		/* then the job's number, as "(2) " */
		stamp[20] = '(';
		if (cmn_turn < 10) {
			stamp[21] = (char)('0' + cmn_turn);
			memcpy(stamp + 22, ") ", 3);
		} else {
			two(stamp + 21, cmn_turn);
			memcpy(stamp + 23, ") ", 3);
		}
		if (fputs(stamp, log_file) == EOF
				|| fwrite(vm->out, 1, vm->out_len, log_file) != vm->out_len
				|| putc('\n', log_file) == EOF || fflush(log_file) == EOF)
			return CMN_E_IO;
		vm->out_len = 0;
		return CMN_CONTINUE;
	}
	if (s == STREAM_VIA2) {
#ifdef __CX16__
		for (i = 0; i < vm->out_len; ++i)
			VIA2_DATA = (uint8_t)vm->out[i];
		VIA2_DATA = 0;
		vm->out_len = 0;
		return CMN_CONTINUE;
#else
		(void)i;
		return CMN_E_NO_DEVICE;
#endif
	}
	return vm->out_len ? flush(vm) : CMN_CONTINUE;
}

/* A byte to stream s */
static int put(CMN_VM *vm, uint8_t s, uint8_t b)
{
	int st;

	if (s >= STREAMS || s == STREAM_DAT)
		return CMN_E_BAD_STREAM;
	if (!((b >= 0x20 && b != 0x7F) || b == '\t'
			|| ((b == '\n' || b == '\r') && (s == STREAM_CON || s == STREAM_ERR))))
		b = '?';
#ifdef __CX16__
	/* control codes on the X16's ISO screen */
	if (b >= 0x80 && b < 0xA0 && (s == STREAM_CON || s == STREAM_ERR))
		b = '?';
#endif
	if (s == STREAM_GFX) {
		if (!screen_on)
			return CMN_E_NO_SCREEN;
		/* printable ASCII; UTF-8 continuation bytes are skipped */
		if ((b & 0xC0) == 0x80)
			return CMN_CONTINUE;
		if (b > 0x7E)
			b = '?';
#ifdef __CX16__
		KCALL_AX(GRAPH_SET_COLORS, (uint16_t)vm->gfx_c << 8 | vm->gfx_c);
		KR(0) = vm->gfx_x;
		KR(1) = vm->gfx_y;
		KCALL_AX(GRAPH_PUT_CHAR, b);
		vm->gfx_x = KR(0);
		vm->gfx_y = KR(1);
#endif
		return CMN_CONTINUE;
	}
	if ((st = switch_to(vm, s)) != 0)
		return st;
	if (vm->out_len == CMN_RECORD) {
		if (s == STREAM_LOG || s == STREAM_VIA2)
			return CMN_E_RECORD_LONG;
		if ((st = flush(vm)) != 0)
			return st;
	}
	vm->out_stream = s;
	vm->out[vm->out_len++] = (char)b;
	if (b == '\n' && (s == STREAM_CON || s == STREAM_ERR))
		return flush(vm);
	return CMN_CONTINUE;
}

/* before reading the console: the job's prompt, shown */
static int prompt(CMN_VM *vm)
{
	int st;

	if ((st = switch_to(vm, STREAM_CON)) != 0 || (vm->out_len && (st = flush(vm)) != 0))
		return st;
	return fflush(stdout) == EOF ? CMN_E_IO : 0;
}

/*
	GET: the next byte of stream s into Rr, or U. KEY comes here as the
	stream KEY_STREAM, which programs can't name (SYS(GET) checks). KEY is a key pressed, without waiting. On the X16 the KERNAL's GETIN
	gives the next key in the keyboard buffer, or 0 if there is none: in
	ISO mode a character's code, or a control code for RETURN, the cursor
	keys and the like. A host has no portable way to read a key without
	waiting, so there it is the console's next byte.
*/
#define KEY_STREAM 0xFF

static int get(CMN_VM *vm, int32_t *r, uint8_t s)
{
	FILE *in = stdin;
	uint8_t *cr = &con_cr, i;
	int c;

#ifdef __CX16__
	if (s == STREAM_VIA2 || s == KEY_STREAM) {
		/* a byte, or U if the device has none */
		uint8_t b, none = 0xFF;

		if (s == KEY_STREAM) {
			if ((c = prompt(vm)) != 0)
				return c;
			b = cbm_k_getin();
			none = 0;
		} else {
			b = VIA2_DATA;
		}
		clear_flags(vm);
		if (b == none)
			vm->f |= F_U;
		else
			*r = whole(b);
		return CMN_CONTINUE;
	}
#else
	if (s == STREAM_VIA2)
		return CMN_E_NO_DEVICE;
	if (s == KEY_STREAM)
		s = STREAM_CON;
#endif
	if (s == STREAM_DAT) {
		/* this job's reader, or a free one, opened at the file's
		   beginning; if every one is taken, O, and the job tries
		   again later */
		for (i = 0; i < DAT_READERS && dat_job[i] != cmn_turn; ++i)
			;
		if (i == DAT_READERS) {
			for (i = 0; i < DAT_READERS && dat_job[i]; ++i)
				;
			if (i == DAT_READERS) {
				vm->f = (uint8_t)((vm->f & ~F_U) | F_O);
				return CMN_CONTINUE;
			}
			if (!(dat_file[i] = fopen(data_name, CMN_READ)))
				return CMN_E_DATA_FILE;
			dat_job[i] = cmn_turn;
			dat_cr[i] = 0;
		}
		in = dat_file[i];
		cr = &dat_cr[i];
	} else if (s == STREAM_CON) {
		if ((c = prompt(vm)) != 0)
			return c;
	} else {
		return CMN_E_BAD_STREAM;
	}
	/* a line ends with LF, CR or CR LF, which all read as LF */
	c = getc(in);
	if (c == '\n' && *cr)
		c = getc(in);
	*cr = c == '\r';
	clear_flags(vm);
	if (c == EOF) {
		if (ferror(in))
			return CMN_E_IO;
		vm->f |= F_U;
		return CMN_CONTINUE;
	}
	if (c == '\r')
		c = '\n';
	/* the line typed ends with a newline */
	if (c == '\n' && s == STREAM_CON)
		column = 0;
	*r = whole((uint8_t)c);
	return CMN_CONTINUE;
}

/*
	RND: a 16-bit xorshift (7, 9, 8), whose states run through every value
	but 0, so 0 marks a job that hasn't drawn yet; 16 bits keep it small
	and quick on a 6502. A draw of 65000 or more is drawn again, so the
	remainder below 1000 has no bias. Ra > 0 gives the next number, Ra < 0
	seeds from Ra and gives the first, so the same Ra starts the same
	sequence, and Ra = 0 gives one made from two more draws.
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
		vm->seed = (uint16_t)((uint16_t)v ^ RND_START);
		if (!vm->seed)
			vm->seed = RND_START;
	}
	r = draw(vm);
	if (!v)
		r = (uint16_t)((r ^ draw(vm)) % 1000);
	return r;
}

/*
	The shared slots, numbered 0-254, which SHRPUT sets and SHRGET reads,
	in this program or a later one. On the Commander X16 they are in
	golden RAM, $0400-$07FF, which keeps its contents through a reset;
	elsewhere they last for one run. The area is "SHR" and a version
	byte, then the slots, 4 bytes each, least significant first. A slot
	never written holds the invalid value. Every slot is cleared on first
	use, unless cmn_resume is set (-r) and the area starts as it
	should: then a run carries on with the slots an earlier run left.
*/
#define SHARE_SIZE	1024
#define SHARE_HEAD	4
#define SLOTS		255

uint8_t cmn_resume;

#ifdef __CX16__
#define share		((uint8_t *)0x0400)
#else
static uint8_t share[SHARE_SIZE];
#endif

static int32_t *slot(uint16_t i)
{
	static uint8_t checked;
	int32_t *slots = (int32_t *)(share + SHARE_HEAD);
	uint16_t k;

	if (!checked) {
		checked = 1;
		if (!(cmn_resume && share[0] == 'S' && share[1] == 'H' && share[2] == 'R' && share[3] == 3)) {
			for (k = 0; k < SLOTS; ++k)
				slots[k] = CMN_INVALID;
			share[0] = 'S';
			share[1] = 'H';
			share[2] = 'R';
			share[3] = 3;
		}
	}
	return slots + i;
}

/*
	Sound, on the X16 by writing VERA's PSG registers, four for each
	voice at $1:F9C0: the frequency word (Hz * 2^17 / 48828.125), right
	and left bits with the volume, and the waveform with the pulse width.
	A note with a duration ends by cmn_sound(), which cmn calls between
	turns and which reads the KERNAL's clock, in sixtieths.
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
	/* at the end, the notes with no duration stop at once, and the
	   others finish first */
	if (end) {
		for (v = 0; v < VOICES; ++v)
			if (!note_length[v]) {
				psg(4 * v + 2);
				VERA.data0 = 0;
			}
		while (timed)
			cmn_sound(0);
	}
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

/* The corners of LINE, then of FRAME's four sides: indices of x1 y1 x2 y2 */
#ifdef __CX16__
static const uint8_t sides[] = {0, 1, 2, 3, 0, 1, 2, 1, 0, 3, 2, 3, 0, 1, 0, 3, 2, 1, 2, 3};
#endif

/* What each graphics or sound operation's registers hold, as indices
   into limits: x, y, a colour, a nibble, on or off, a voice, a waveform,
   a pulse width or volume, a side; 9 is checked separately. From
   SYS_SCREEN on, in the order of the table. */
static const char *const args[] = {
	"4", "012", "01012", "01012", "01012", "2333", "012",	/* SCREEN-GPOS */
	"567", "5979", "95", "58"				/* TONE-PAN */
};
static const uint16_t limits[] = {320, 240, 256, 16, 2, VOICES, 4, 64, 4};

int cmn_system(CMN_VM *vm, uint8_t op)
{
	int32_t *r = cmn_r;
	const char *k, *p;
	uint16_t v[5], t;
	uint32_t f, d;
	int st;
	uint8_t i, n, c, b[4];
#ifdef __CX16__
	uint8_t j, last;
#endif

	switch (op) {
		case SYS_YIELD:
			return CMN_YIELD;
		case SYS_ABORT:
			return CMN_ABORT;
		case SYS_TICKS:
#ifdef __CX16__
			r[cmn_reg[0]] = (int32_t)(uint16_t)clock() * CMN_SCALE;
#else
			{
				/* no clock to read: each read is a sixtieth later */
				static uint16_t ticks;

				r[cmn_reg[0]] = (int32_t)ticks++ * CMN_SCALE;
			}
#endif
			return CMN_CONTINUE;
		case SYS_JOB:
			r[cmn_reg[0]] = whole(cmn_turn);
			return CMN_CONTINUE;
		case SYS_KEY:
			return get(vm, &r[cmn_reg[0]], KEY_STREAM);
		case SYS_GET:
			if ((t = small(r[cmn_reg[1]])) >= STREAMS)
				return CMN_E_BAD_STREAM;
			return get(vm, &r[cmn_reg[0]], (uint8_t)t);
		case SYS_PUT:
			if ((t = small(r[cmn_reg[0]])) >= STREAMS)
				return CMN_E_BAD_STREAM;
			if ((v[0] = small(r[cmn_reg[1]])) > 255)
				return CMN_E_RANGE;
			return put(vm, (uint8_t)t, (uint8_t)v[0]);
		case SYS_PUTS:
			for (p = cmn_str; *p; ++p)
				if ((st = put(vm, cmn_num[0], (uint8_t)*p)) != 0)
					return st;
			return CMN_CONTINUE;
		case SYS_END:
			return end(vm, cmn_num[0]);
		case SYS_COLUMN:
			/* the job's own bytes not yet shown count too */
			t = column;
			if (vm->out_stream == STREAM_CON)
				for (i = 0; i < vm->out_len; ++i)
					if (((uint8_t)vm->out[i] & 0xC0) != 0x80)
						++t;
			r[cmn_reg[0]] = whole(t);
			return CMN_CONTINUE;
		case SYS_DIGITS:
			/* the number's thousandths, divided by 10 a byte at a
			   time, so each step is 16 bits by 8 */
			if ((f = (uint32_t)r[cmn_reg[1]]) == (uint32_t)CMN_INVALID)
				return CMN_E_INVALID_OPERAND;
			if ((int32_t)f < 0)
				f = 0 - f;
			b[0] = (uint8_t)f;
			b[1] = (uint8_t)(f >> 8);
			b[2] = (uint8_t)(f >> 16);
			b[3] = (uint8_t)(f >> 24);
			/* n: the bytes still to divide, high zeros left out */
			for (n = 4; n && !b[n - 1]; --n)
				;
			t = 0;
			do {
				if (vm->rsi >= CMN_STACK)
					return CMN_E_STACK_OVERFLOW;
				c = 0;
				for (i = n; i--; ) {
					v[0] = (uint16_t)((uint16_t)c << 8 | b[i]);
					b[i] = (uint8_t)(v[0] / 10);
					c = (uint8_t)(v[0] - b[i] * 10);
				}
				if (n && !b[n - 1])
					--n;
				vm->rs[vm->rsi++] = whole((uint16_t)(c + '0'));
				++t;
			} while (n);
			r[cmn_reg[0]] = whole(t);
			return CMN_CONTINUE;
		case SYS_SQRT:
		case SYS_RND:
			if (r[cmn_reg[1]] == CMN_INVALID)
				return CMN_E_INVALID_OPERAND;
			clear_flags(vm);
			if (op == SYS_RND)
				r[cmn_reg[0]] = rnd(vm, r[cmn_reg[1]]);
			else if (cmn_sqrt(r[cmn_reg[1]], &r[cmn_reg[0]]) != NUM_OK)
				vm->f |= F_O;
			return CMN_CONTINUE;
		case SYS_SHRGET:
		case SYS_SHRPUT:
			if ((t = small(r[cmn_reg[op == SYS_SHRGET]])) >= SLOTS)
				return CMN_E_RANGE;
			if (op == SYS_SHRPUT) {
				if (r[cmn_reg[1]] == CMN_INVALID)
					return CMN_E_INVALID_OPERAND;
				*slot(t) = r[cmn_reg[1]];
				return CMN_CONTINUE;
			}
			clear_flags(vm);
			if (*slot(t) == CMN_INVALID)
				vm->f |= F_U;
			else
				r[cmn_reg[0]] = *slot(t);
			return CMN_CONTINUE;
	}

	/* graphics and sound: check every register's value first */
	for (k = args[op - SYS_SCREEN], i = 0; *k; ++k, ++i)
		if (*k != '9' && (v[i] = small(r[cmn_reg[i]])) >= limits[*k - '0'])
			return CMN_E_RANGE;

	switch (op) {
		case SYS_SCREEN:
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
		case SYS_GPOS:
			vm->gfx_x = v[0];
			vm->gfx_y = v[1];
			vm->gfx_c = (uint8_t)v[2];
			return CMN_CONTINUE;
		case SYS_TONE:
#ifdef __CX16__
			psg(4 * *v + 3);
			VERA.data0 = (uint8_t)(v[1] << 6 | v[2]);
#endif
			return CMN_CONTINUE;
		case SYS_PAN:
#ifdef __CX16__
			/* for the voice's next PLAY */
			unpan[*v] = (uint8_t)((v[1] ^ 3) << 6);
#endif
			return CMN_CONTINUE;
		case SYS_BUSY:
#ifdef __CX16__
			cmn_sound(0);
			r[cmn_reg[0]] = (uint16_t)(note_length[v[1]] ? CMN_SCALE : 0);
#else
			r[cmn_reg[0]] = 0;
#endif
			return CMN_CONTINUE;
		case SYS_PLAY:
			/* as unsigned, a negative value is out of range too */
			f = (uint32_t)r[cmn_reg[1]];
			d = (uint32_t)r[cmn_reg[3]];
			if (f > 24414UL * CMN_SCALE || d > 1000UL * CMN_SCALE)
				return CMN_E_RANGE;
#ifdef __CX16__
			/* Hz * 2^17 / 48828.125 is Hz * 64 / 23841.86; in thousandths,
			   Hz * 1000 * 64 fits 32 bits, and a divisor below 32768
			   suits cc65 */
			f = (f << 6) / 23842;
			/* sixtieths, rounded up; cmn_sound() works out whether any
			   are left */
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

	/* drawing */
	if (!screen_on)
		return CMN_E_NO_SCREEN;
	/* a pixel is a rectangle of one */
	if (op == SYS_PSET) {
		v[4] = v[2];
		v[2] = v[0];
		v[3] = v[1];
		op = SYS_RECT;
	}
	/* corners in order: left, top, right, bottom */
	if (op == SYS_FRAME || op == SYS_RECT) {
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
	if (op == SYS_PALETTE) {
		/* 0000RRRR GGGGBBBB, as VERA keeps it */
		t = v[1] << 8 | v[2] << 4 | v[3];
		KR(0) = (uint16_t)&t;
		KCALL_AX(FB_SET_PALETTE, 0x100 | *v);
		return CMN_CONTINUE;
	}
	c = (uint8_t)v[4];
	if (op == SYS_RECT) {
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
	/* LINE, or FRAME's four sides */
	for (i = op == SYS_LINE ? 0 : 4, last = op == SYS_LINE ? 4 : 20; i < last; ) {
		for (j = 0; j < 4; ++j)
			KR(j) = v[sides[i++]];
		KCALL(GRAPH_DRAW_LINE);
	}
#endif
	return CMN_CONTINUE;
}

void cmn_finish(CMN_VM *vm)
{
	dat_free();
	if (!vm->out_len)
		return;
	if (vm->out_stream == STREAM_CON || vm->out_stream == STREAM_ERR)
		flush(vm);
	else
		end(vm, vm->out_stream);
}

HOT_END
