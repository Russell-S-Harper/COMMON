#ifndef SYSTEM_H
#define SYSTEM_H

#include "vm.h"

/* Set the log and data files, either may be 0 to keep the default
   (common.log and common.dat); they are opened on first use */
void cmn_files(const char *log, const char *data);

/* Nonzero (-r) to keep the shared slots that an earlier run left in
   golden RAM on the X16; otherwise they start cleared */
extern uint8_t cmn_resume;
void cmn_close_files(void);

/* End the notes whose time is up, or with end, silence every voice if
   any was played; call between turns, and with end when all jobs have */
void cmn_sound(int end);

/* Write what a job that has ended left unwritten: console and ERR bytes,
   or an unfinished log entry or message, as END would */
void cmn_finish(CMN_VM *vm);

#endif /* SYSTEM_H */
