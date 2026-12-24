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

/* End the notes whose time is up; or with end, if any voice was played,
   silence the notes with no duration, wait for the others to finish,
   then silence every voice. Call between turns, and with end when all
   jobs have */
void cmn_sound(int end);

/* Write what a job that has ended left unwritten: console and ERR bytes,
   or an unfinished log entry or message, as END would; and leave the data
   file to other jobs if this one owned it */
void cmn_finish(CMN_VM *vm);

/* The job whose turn it is, counting from 1: cmn.c sets it as each turn
   starts, and the data file's owner is kept by it */
extern uint8_t cmn_turn;

#endif /* SYSTEM_H */
