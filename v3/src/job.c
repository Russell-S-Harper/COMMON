/*
	Blocks for jobs: banks of extended memory on the Commander X16, and
	memory from malloc elsewhere, with the same size and layout so that
	a program fits in a job on every target or on none.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "job.h"

/* The job's state must fit before the program's image */
typedef char job_state_fits[sizeof(CMN_JOB) <= CMN_JOB_RESERVE ? 1 : -1];

#ifdef __CX16__
#include <cx16.h>

/* Bank 0 belongs to the KERNAL; job j uses bank j + 1 */
#define BANK_BASE	((uint8_t *)0xA000)

static uint8_t saved_bank, saved;

int cmn_job_limit(void)
{
	unsigned banks = get_numbanks();

	if (banks < 2)
		return 0;
	return banks - 1 < CMN_JOBS ? (int)(banks - 1) : CMN_JOBS;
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
