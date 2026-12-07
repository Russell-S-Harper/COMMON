# Integer types are limited to 32 bits and declarations to the start of a
# block, so the sources stay portable to cc65 and oscar64.
CC	= gcc
CFLAGS	= -std=c99 -pedantic -Wall -Wextra -Wdeclaration-after-statement -O2

BIN	= bin
SRC	= src

all: $(BIN)/cmnc $(BIN)/cmn

$(BIN)/cmnc: $(SRC)/cmnc.c $(SRC)/system.c $(SRC)/vm.c $(SRC)/number.c $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SRC)/cmnc.c $(SRC)/system.c $(SRC)/vm.c $(SRC)/number.c

$(BIN)/cmn: $(SRC)/cmn.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c $(SRC)/vm.h $(SRC)/system.h $(SRC)/number.h $(SRC)/opcodes.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(SRC)/cmn.c $(SRC)/vm.c $(SRC)/system.c $(SRC)/number.c

$(BIN):
	mkdir -p $(BIN)

# number_check is host-only: it verifies src/number.c against 64-bit arithmetic
$(BIN)/number_check: tests/number_check.c $(SRC)/number.c $(SRC)/number.h | $(BIN)
	$(CC) -O2 -Wall -o $@ tests/number_check.c $(SRC)/number.c

test: all $(BIN)/number_check
	./$(BIN)/number_check
	./tests/run.sh

# Fail if any source uses types wider than 32 bits or floating point
portable:
	! grep -nE '\b(long long|int64_t|uint64_t|double|float)\b' $(SRC)/*.c $(SRC)/*.h

clean:
	rm -rf $(BIN) tests/*.cbc

.PHONY: all test portable clean
