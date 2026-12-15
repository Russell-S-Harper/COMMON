# Integer types are limited to 32 bits and declarations to the start of a
# block, so the sources stay portable to cc65 and oscar64.
CC	= gcc
CFLAGS	= -std=c99 -pedantic -Wall -Wextra -Wdeclaration-after-statement -O2

BIN	= bin
SRC	= src

all: $(BIN)/cmnc $(BIN)/cmn $(BIN)/cmbasic

$(BIN)/cmnc: $(SRC)/cmnc.c $(SRC)/system.c $(SRC)/vm.c $(SRC)/number.c $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SRC)/cmnc.c $(SRC)/system.c $(SRC)/vm.c $(SRC)/number.c

$(BIN)/cmbasic: $(SRC)/cmbasic.c $(SRC)/number.c $(SRC)/number.h $(SRC)/target.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SRC)/cmbasic.c $(SRC)/number.c

$(BIN)/cmn: $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

$(BIN):
	mkdir -p $(BIN)

# number_check is host-only: it verifies src/number.c against 64-bit arithmetic
$(BIN)/number_check: tests/number_check.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CC) -O2 -Wall -Wdeclaration-after-statement -o $@ tests/number_check.c $(SRC)/number.c

test: all $(BIN)/number_check
	./$(BIN)/number_check
	./tests/run.sh

# Commander X16 build of the interpreter with cc65. Only cmn is built for
# the X16: compile programs with bin/cmnc on the host, then copy the .cbc
# files over, since byte code is portable.
# cc65 tree with bin/, include/, lib/ and cfg/; override on the command
# line, e.g. make cx16 CC65_HOME=/opt/cc65
CC65_HOME	?= $(HOME)/Workspace/tools/cc65
CL65		= CC65_HOME=$(CC65_HOME) $(CC65_HOME)/bin/cl65
# cc65's C stack: 1 KB, not its default of 2 KB, which leaves room in low
# RAM. make test6502 runs the suite on a build that checks the stack at
# each function's entry and stops with status 4 on an overflow; 512 bytes
# is too small, so 1 KB leaves about twice what the suite needs.
STACK		= -Wl -D,__STACKSIZE__=0x400
CX16		= -t cx16 -O $(STACK)

cx16: $(BIN)/CMN.PRG $(BIN)/CMN.MSG

# The interpreter's messages, which the X16 build reads from CMN.MSG: copy
# it to the X16 beside CMN.PRG. cmnmsg is host-only.
$(BIN)/CMN.MSG: $(SRC)/cmnmsg.c $(SRC)/vm.c $(SRC)/number.c $(SRC)/vm.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CC) $(CFLAGS) -o $(BIN)/cmnmsg $(SRC)/cmnmsg.c $(SRC)/vm.c $(SRC)/number.c
	./$(BIN)/cmnmsg $@

$(BIN)/CMN.PRG: $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CL65) $(CX16) -o $@ $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

# The same sources for cc65's 6502 simulator, to run the test suite on real
# 6502 code: sim6502 has no clock, so log timestamps are all zeroes. It has
# the X16's stack size and checks it, which costs about 1% of the cycles;
# tests/sim6502.cfg adds the segment that the check needs.
$(BIN)/cmn6502.prg: $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h tests/sim6502.cfg | $(BIN)
	$(CL65) -t sim6502 -C tests/sim6502.cfg -O --check-stack $(STACK) -DCMN_NO_CLOCK -o $@ $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

# number.c on the 6502, checked against cases written by number_check
$(BIN)/number6502.prg: tests/number6502.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CL65) -t sim6502 -O -o $@ tests/number6502.c $(SRC)/number.c

test6502: $(BIN)/cmnc $(BIN)/cmn6502.prg $(BIN)/number_check $(BIN)/number6502.prg
	./$(BIN)/number_check -w $(BIN)/cases.bin >/dev/null
	$(CC65_HOME)/bin/sim65 $(BIN)/number6502.prg $(BIN)/cases.bin
	CMN="$(CC65_HOME)/bin/sim65 $(BIN)/cmn6502.prg" ./tests/run.sh

# tests/x16/*.cmn on the CX16 build in the X16 emulator, talking over VIA2
testx16: $(BIN)/cmnc $(BIN)/cmbasic $(BIN)/CMN.PRG $(BIN)/CMN.MSG
	./tests/x16/run.py

# Fail if any source uses types wider than 32 bits or floating point
portable:
	! grep -nE '\b(long long|int64_t|uint64_t|double|float)\b' $(SRC)/*.c $(SRC)/*.h

clean:
	rm -rf $(BIN) tests/*.cbc $(SRC)/*.o

# The demos, each two BASIC jobs sharing through SHR, built into bin/ as
# .CBC files (ready to copy to an X16) and run here: PRIMES and WATCH,
# then SCALES and OVALS, whose sound and graphics only the X16 has
DEMOS = primes watch scales ovals
demo: $(BIN)/cmbasic $(BIN)/cmnc $(BIN)/cmn
	for d in $(DEMOS); do \
		$(BIN)/cmbasic -o $(BIN)/$$d.cmn demo/$$d.bas && \
		$(BIN)/cmnc -o $(BIN)/`echo $$d | tr a-z A-Z`.CBC $(BIN)/$$d.cmn || exit 1; \
	done
	$(BIN)/cmn $(BIN)/PRIMES.CBC $(BIN)/WATCH.CBC
	$(BIN)/cmn $(BIN)/SCALES.CBC $(BIN)/OVALS.CBC

.PHONY: all test portable cx16 test6502 testx16 demo clean
