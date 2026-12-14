/*
	Blocks for jobs: banks of extended memory on the Commander X16, and
	memory from malloc elsewhere, with the same size and layout so that
	a program fits in a job on every target or on none. On the X16 the
	bank after the jobs' holds the messages, from CMN.MSG.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "job.h"

/* The job's state must fit before the program's image */
typedef char job_state_fits[sizeof(CMN_JOB) <= CMN_JOB_RESERVE ? 1 : -1];

#ifdef __CX16__
#include <cx16.h>

/* Bank 0 belongs to the KERNAL; job j uses bank j + 1, and the bank
   after the last job's holds the messages */
#define BANK_BASE	((uint8_t *)0xA000)

static uint8_t saved_bank, saved, message_bank, messages;
static char message[CMN_MESSAGE_LEN];

int cmn_job_limit(void)
{
	unsigned banks = get_numbanks();

	if (banks < 3)
		return 0;
	return banks - 2 < CMN_JOBS ? (int)(banks - 2) : CMN_JOBS;
}

void cmn_job_messages(const char *name)
{
	FILE *f;

	message_bank = (uint8_t)(cmn_job_limit() + 1);
	if (message_bank < 2 || !(f = fopen(name, CMN_READ)))
		return;
	cmn_job(message_bank - 1);
	/* records of CMN_MESSAGE_LEN bytes (see cmnmsg.c): the exact size
	   shows that the file matches this interpreter */
	messages = fread(BANK_BASE, 1, CMN_BANK, f) == CMN_ERRORS * CMN_MESSAGE_LEN;
	fclose(f);
}

const char *cmn_error(int status)
{
	uint8_t bank = RAM_BANK, s = (uint8_t)status;

	if (messages && s < CMN_ERRORS) {
		RAM_BANK = message_bank;
		memcpy(message, BANK_BASE + s * CMN_MESSAGE_LEN, CMN_MESSAGE_LEN);
		RAM_BANK = bank;
	} else {
		/* without CMN.MSG, the number, below 100: README lists them */
		strcpy(message, "error 00");
		for (; s >= 10; s -= 10)
			++message[6];
		message[7] += (char)s;
	}
	return message;
}

uint8_t *cmn_job(int j)
{
	if (!saved) {
		saved_bank = RAM_BANK;
		saved = 1;
	}
	RAM_BANK = (uint8_t)(j + 1);
	return BANK_BASE;
}

void cmn_job_release(void)
{
	if (saved)
		RAM_BANK = saved_bank;
}
#else
static uint8_t *blocks[CMN_JOBS];

void cmn_job_messages(const char *name)
{
	(void)name;
}

int cmn_job_limit(void)
{
	return CMN_JOBS;
}

uint8_t *cmn_job(int j)
{
	if (!blocks[j])
		blocks[j] = (uint8_t *)malloc(CMN_BANK);
	return blocks[j];
}

void cmn_job_release(void)
{
	int j;

	for (j = 0; j < CMN_JOBS; ++j) {
		free(blocks[j]);
		blocks[j] = 0;
	}
}
#endif
