#ifndef VM_H
#define VM_H

#include "target.h"

#include <stdint.h>
#include "opcodes.h"

/* Sizes can be overridden at compile time to suit the target */
#ifndef CMN_STACK
#define CMN_STACK	256	/* register stack, in numbers */
#endif
#ifndef CMN_CALLS
#define CMN_CALLS	64	/* subroutine nesting depth */
#endif

/* Results of cmn_load, cmn_step and cmn_run, and of system functions */
#define CMN_CONTINUE		0
#define CMN_HALT		1
#define CMN_E_BAD_FILE		2
#define CMN_E_NO_MEMORY		3
#define CMN_E_PC_RANGE		4
#define CMN_E_BAD_REGISTER	5
#define CMN_E_STACK_OVERFLOW	6
#define CMN_E_STACK_UNDERFLOW	7
#define CMN_E_CALL_OVERFLOW	8
#define CMN_E_CALL_UNDERFLOW	9
#define CMN_E_DIVIDE_BY_ZERO	10
#define CMN_E_INVALID_OPERAND	11
#define CMN_E_DATA_RANGE	12
#define CMN_E_STRING_RANGE	13
#define CMN_E_NO_FUNCTION	14
#define CMN_E_BAD_FORMAT	15
#define CMN_E_IO		16
#define CMN_E_BAD_OPERATION	17
#define CMN_ABORT		18	/* stopped by S9 ABORT, see message */
#define CMN_E_DATA_FILE		19
#define CMN_E_LOG_FILE		20
#define CMN_E_BAD_DEVICE	21
#define CMN_E_NO_DEVICE		22
#define CMN_E_BAD_TAG		23
#define CMN_E_SHARE_FULL	24
#define CMN_YIELD		25	/* S9 YIELD: end this job's turn */
#define CMN_E_TOO_LARGE		26
#define CMN_E_RANGE		27
#define CMN_E_NO_SCREEN		28
#define CMN_ERRORS		29	/* how many results there are */

typedef struct CMN_VM CMN_VM;

/* A system function: s is its NUL terminated string argument */
typedef int (*CMN_FUNCTION)(CMN_VM *vm, const char *s);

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

	CMN_FUNCTION fn[CMN_FUNCTIONS];
	const char *message;	/* set by S9 ABORT */
	uint16_t seed;		/* for S2 RND; 0 until first used */
};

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

/* The message for a result. On the Commander X16 the messages are read
   from the file CMN.MSG (see job.c), which bin/cmnmsg writes */
const char *cmn_error(int status);
#define CMN_MESSAGE_LEN	40	/* the longest message, with its zero byte */

/*
	System functions. Each one, called with vm == 0, only checks its
	string; the compiler uses this to reject bad strings early.
*/
extern const CMN_FUNCTION cmn_functions[CMN_FUNCTIONS];

/* Install the standard system functions */
void cmn_system(CMN_VM *vm);

/* A register reference in a string: \e [,] [width] [.places] letter digit */
#define CMN_NO_PLACES	255
typedef struct {
	uint8_t comma, width, places, letter, reg;
} CMN_REF;

/* Parse the reference at *s (which points at the escape), advancing *s */
int cmn_reference(const char **s, CMN_REF *ref);

#endif /* VM_H */
