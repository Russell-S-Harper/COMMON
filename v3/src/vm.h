#ifndef VM_H
#define VM_H

#include "target.h"

#include <stdint.h>
#include "opcodes.h"
/* results, system operations and streams, written by tools/sys2h */
#include "system_table.h"

/* Sizes can be overridden at compile time to suit the target */
#ifndef CMN_STACK
#define CMN_STACK	256	/* register stack, in numbers */
#endif
#ifndef CMN_CALLS
#define CMN_CALLS	64	/* subroutine nesting depth */
#endif
#define CMN_RECORD	128	/* a job's output not yet written, in bytes */

typedef struct CMN_VM CMN_VM;

struct CMN_VM {
	const uint8_t *code;
	uint16_t code_len;
	int32_t *data;
	uint16_t data_len;
	const char *strings;
	uint16_t strings_len;

	int32_t r[CMN_REGISTERS];
	int32_t rs[CMN_STACK];
	uint16_t rsi;
	uint16_t cs[CMN_CALLS];
	uint16_t csi;
	uint16_t pc;
	uint16_t at;		/* where the latest instruction started */
	uint8_t f;

	uint16_t seed;		/* for RND; 0 until first used */

	/* Output kept until it can be written whole, so that jobs taking
	   turns don't mix their lines, log entries and messages: bytes for
	   one stream at a time */
	uint8_t out_stream, out_len;
	char out[CMN_RECORD];

	/* Where the job's GFX text goes next, and in which colour */
	uint16_t gfx_x, gfx_y;
	uint8_t gfx_c;
};

/* The operands of the SYS being run, decoded by cmn_slice: registers in
   order, numbers in order, and the string */
extern uint8_t cmn_reg[7], cmn_num[3];
extern const char *cmn_str;

/* The registers of the job whose turn it is: cmn_slice copies them from
   vm->r for the turn, and back at its end */
extern int32_t cmn_r[CMN_REGISTERS];

/* Prepare vm from a byte code image of size bytes at the start of a
   block of room bytes, which must outlive the vm. The data cells are
   placed in the block after the image (see CMN_JOB_BYTES). */
int cmn_load(CMN_VM *vm, uint8_t *block, uint32_t size, uint32_t room);

/* Execute up to n instructions, stopping early at halt, yield or error;
   one instruction; or run until halt or error. Each returns the status
   of the latest instruction, which started at vm->at. */
int cmn_slice(CMN_VM *vm, uint16_t n);
int cmn_step(CMN_VM *vm);
int cmn_run(CMN_VM *vm);

/* The message for a result */
const char *cmn_error(int status);

/* Run system operation op (system.c), whose operands are in cmn_reg,
   cmn_num and cmn_str */
int cmn_system(CMN_VM *vm, uint8_t op);

#endif /* VM_H */
