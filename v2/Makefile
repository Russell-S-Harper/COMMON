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
CX16		= -t cx16 -O

cx16: $(BIN)/CMN.PRG

$(BIN)/CMN.PRG: $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CL65) $(CX16) -o $@ $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

# The same sources for cc65's 6502 simulator, to run the test suite on real
# 6502 code: sim6502 has no clock, so log timestamps are all zeroes
$(BIN)/cmn6502.prg: $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h | $(BIN)
	$(CL65) -t sim6502 -O -DCMN_NO_CLOCK -o $@ $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

# number.c on the 6502, checked against cases written by number_check
$(BIN)/number6502.prg: tests/number6502.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CL65) -t sim6502 -O -o $@ tests/number6502.c $(SRC)/number.c

test6502: $(BIN)/cmnc $(BIN)/cmn6502.prg $(BIN)/number_check $(BIN)/number6502.prg
	./$(BIN)/number_check -w $(BIN)/cases.bin >/dev/null
	$(CC65_HOME)/bin/sim65 $(BIN)/number6502.prg $(BIN)/cases.bin
	CMN="$(CC65_HOME)/bin/sim65 $(BIN)/cmn6502.prg" ./tests/run.sh

# tests/x16/*.cmn on the CX16 build in the X16 emulator, talking over VIA2
testx16: $(BIN)/cmnc $(BIN)/CMN.PRG
	./tests/x16/run.py

# Fail if any source uses types wider than 32 bits or floating point
portable:
	! grep -nE '\b(long long|int64_t|uint64_t|double|float)\b' $(SRC)/*.c $(SRC)/*.h

clean:
	rm -rf $(BIN) tests/*.cbc $(SRC)/*.o

# The demo: two BASIC jobs sharing through SHR, built into bin/ as
# PRIMES.CBC and WATCH.CBC (ready to copy to an X16) and run here
demo: $(BIN)/cmbasic $(BIN)/cmnc $(BIN)/cmn
	$(BIN)/cmbasic -o $(BIN)/primes.cmn demo/primes.bas
	$(BIN)/cmbasic -o $(BIN)/watch.cmn demo/watch.bas
	$(BIN)/cmnc -o $(BIN)/PRIMES.CBC $(BIN)/primes.cmn
	$(BIN)/cmnc -o $(BIN)/WATCH.CBC $(BIN)/watch.cmn
	$(BIN)/cmn $(BIN)/PRIMES.CBC $(BIN)/WATCH.CBC

.PHONY: all test portable cx16 test6502 testx16 demo clean
