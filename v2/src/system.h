#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdio.h>
#include "vm.h"

/* Print s to f, replacing register references as S1 does; with vm == 0,
   only check s */
int cmn_print(CMN_VM *vm, const char *s, FILE *f);

#endif /* SYSTEM_H */
