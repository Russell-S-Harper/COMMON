#ifndef JOB_H
#define JOB_H

#include "vm.h"

/*
	Each job has a block of CMN_BANK bytes: on the Commander X16 one bank
	of extended memory at $A000, elsewhere memory from malloc. A block
	starts with the job's state and then, at CMN_JOB_RESERVE, holds the
	program's image and data cells. Selecting a job makes its block
	addressable; on the X16 only one block is at a time.
*/

#ifndef CMN_JOBS
#define CMN_JOBS	63	/* at most, as the X16's 512K has 63 free banks */
#endif
#define CMN_NAME_LEN	40	/* a job's name, as kept in its block */

typedef struct {
	CMN_VM vm;
	const char *name;
	char copy[CMN_NAME_LEN];
} CMN_JOB;

/* How many jobs there can be */
int cmn_job_limit(void);

/* Select job j (from 0) and return its block, or 0 if there is no memory */
uint8_t *cmn_job(int j);

/* Release the blocks and restore the selected bank */
void cmn_job_release(void);

/* On the Commander X16, read the messages that cmn_error() gives from the
   named file into a bank of their own; elsewhere they are built in. A
   missing or wrong file leaves the messages as error numbers. */
void cmn_job_messages(const char *name);

#endif /* JOB_H */
