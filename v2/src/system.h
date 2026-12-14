#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdio.h>
#include "vm.h"

/* Print s to f, replacing register references as S1 does; with vm == 0,
   only check s */
int cmn_print(CMN_VM *vm, const char *s, FILE *f);

/* Set the log and data files, either may be 0 to keep the default
   (common.log and common.dat); they are opened on first use */
void cmn_files(const char *log, const char *data);
void cmn_close_files(void);

/* End S5's notes whose time is up, or with end, silence every voice if
   any was played; call between turns, and with end when all jobs have */
void cmn_sound(int end);

#endif /* SYSTEM_H */
