# Integer types are limited to 32 bits and declarations to the start of a
# block, so the sources stay portable to cc65 and oscar64.
CC	= gcc
CFLAGS	= -std=c99 -pedantic -Wall -Wextra -Wdeclaration-after-statement -O2 -I$(BIN)

BIN	= bin
SRC	= src
TOOLS	= tools

SOURCES	= $(SRC)/cmn.c $(SRC)/job.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c
HEADERS	= $(SRC)/job.h $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h $(SRC)/target.h \
	  $(BIN)/system_table.h

all: $(BIN)/cmn

# The system operations, streams and results, from the table the
# assembler uses too
$(BIN)/system_table.h: $(TOOLS)/cmn/system.py $(TOOLS)/sys2h | $(BIN)
	$(TOOLS)/sys2h $@

$(BIN)/cmn: $(SOURCES) $(HEADERS) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SOURCES)

$(BIN):
	mkdir -p $(BIN)

# number_check is host-only: it verifies src/number.c against 64-bit arithmetic
$(BIN)/number_check: tests/number_check.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CC) -O2 -Wall -Wdeclaration-after-statement -o $@ tests/number_check.c $(SRC)/number.c

test: all $(BIN)/number_check
	./$(BIN)/number_check
	python3 tests/run.py

CC65_HOME	?= $(HOME)/Workspace/tools/cc65
CL65		= CC65_HOME=$(CC65_HOME) $(CC65_HOME)/bin/cl65
# cc65's C stack: its default, 2 KB. make test6502 runs the suite on a
# build that checks the stack at each function's entry and stops with
# status 4 on an overflow.
STACK		= -Wl -D,__STACKSIZE__=0x800
CX16		= -t cx16 -O $(STACK)

cx16: $(BIN)/CMN.PRG

$(BIN)/CMN.PRG: $(SOURCES) $(HEADERS) | $(BIN)
	$(CL65) $(CX16) -I$(BIN) -m $(BIN)/CMN.map -o $@ $(SOURCES)

# The same sources for cc65's 6502 simulator, to run the test suite on real
# 6502 code: sim6502 has no clock, so log timestamps are all zeroes. It has
# the X16's stack size and checks it; tests/sim6502.cfg adds the segment
# that the check needs.
$(BIN)/cmn6502.prg: $(SOURCES) $(HEADERS) tests/sim6502.cfg | $(BIN)
	$(CL65) -t sim6502 -C tests/sim6502.cfg -O --check-stack $(STACK) -DCMN_NO_CLOCK -I$(BIN) -o $@ $(SOURCES)

# number.c on the 6502, checked against cases written by number_check
$(BIN)/number6502.prg: tests/number6502.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CL65) -t sim6502 -O -o $@ tests/number6502.c $(SRC)/number.c

test6502: $(BIN)/cmn6502.prg $(BIN)/number_check $(BIN)/number6502.prg
	./$(BIN)/number_check -w $(BIN)/cases.bin >/dev/null
	$(CC65_HOME)/bin/sim65 $(BIN)/number6502.prg $(BIN)/cases.bin
	CMN="$(CC65_HOME)/bin/sim65 $(BIN)/cmn6502.prg" python3 tests/run.py

# tests/x16/*.cas on the CX16 build in the X16 emulator, talking over VIA2
# (X16EMU, default ~/Workspace/tools/x16-emulator; needs PIL)
testx16: $(BIN)/CMN.PRG
	python3 tests/x16/run.py

# Fail if any source uses types wider than 32 bits or floating point
portable:
	! grep -nE '\b(long long|int64_t|uint64_t|double|float)\b' $(SRC)/*.c $(SRC)/*.h

# The demos, built into bin/ as .CBC files (ready to copy to an X16) and
# run here: PRIMES and WATCH, then SCALES and OVALS, whose sound and
# graphics only the X16 has, each two jobs sharing through SHARE and FETCH;
# then READ as two jobs reading demo/common.dat together, logging to
# bin/read.log. KEYS, for trying GET on an X16, needs its keyboard
DEMOS = primes watch scales ovals keys read
demo: $(BIN)/cmn
	for d in $(DEMOS); do \
		$(TOOLS)/bas2cas -o $(BIN)/$$d.cas demo/$$d.bas && \
		$(TOOLS)/cas2cbc -o $(BIN)/`echo $$d | tr a-z A-Z`.CBC $(BIN)/$$d.cas || exit 1; \
	done
	$(BIN)/cmn $(BIN)/PRIMES.CBC $(BIN)/WATCH.CBC
	$(BIN)/cmn $(BIN)/SCALES.CBC $(BIN)/OVALS.CBC
	$(BIN)/cmn -d demo/common.dat -l $(BIN)/read.log $(BIN)/READ.CBC $(BIN)/READ.CBC

clean:
	rm -rf $(BIN) tests/*.cbc tests/parts/*.cbc

.PHONY: all test portable cx16 test6502 testx16 demo clean
