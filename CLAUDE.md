# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

COMMON is a small interpreted byte-code language inspired by Wozniak's SWEET16, with functionality as its goal rather than brevity. The inspiration is Princeton's "vintage verification" work: small, auditable systems on 6502-class hardware. Keep the design simple enough to inspect.

* `v1/` is the original: a 6502 assembler interpreter, a binary fixed-point number format, and a Fake6502 emulator. It is frozen for reference.
* `v2/` is the active rewrite in portable C, with fixed-decimal numbers. **Work here.** `v2/README.md` is the language and file-format spec. Keep it in step with the code.

## v2 commands

Run these from `v2/`:

    make                  # bin/cmnc (compiler), bin/cmn (interpreter)
    make test             # bin/number_check, then tests/run.sh over every tests/*.cmn
    make portable         # grep guard: no 64-bit or floating point types in src/
    make cx16             # bin/CMN.PRG for the Commander X16 (cc65, CC65_HOME=~/Workspace/tools/cc65)
    make test6502         # the full test suite on a 6502 build of cmn in sim65; run after changing src/
    tests/run.sh tests/stack.cmn          # run one test
    bin/cmnc -l -o /tmp/x.cbc prog.cmn    # listing with offsets and bytes
    bin/cmn -t prog.cbc                   # trace registers after each instruction

Tests are `.cmn` programs whose comments carry directives: `; #Expect <line>` (expected stdout lines, in source order), `; #ExpectError <text>` (run must fail with exit 2), `; #ExpectAbort <text>` (run must stop with S9 ABORT, exit 3), `; #CompileError <text>`, `; #Input <line>` (stdin lines, in order; with none, stdin is empty), `; #Data <line>` (the data file for S0 DAT) and `; #ExpectLog <entry>` (log entries without their timestamp; with none, no log may be written). The runner always passes `-l` and `-d` paths next to the `.cbc`, so tests never touch `common.log` or `common.dat`. To add a test, add a `.cmn` file. Work out the expected values independently: don't copy them from the interpreter's output.

## v2 constraints

* **Portability to cc65 and oscar64:** the primary target is the Commander X16. `make test6502` is the real check: it runs every test on cc65-compiled 6502 code. Beyond that, `src/` may use integer types of 32 bits at most and no floating point (`make portable` checks this). Declarations go at the start of a block (`-Wdeclaration-after-statement`). Assume `int` may be 16 bits: use `int32_t`/`uint32_t` for anything larger, and cast to unsigned before shifting bytes into the high bits. `tests/number_check.c` is host-only and may use 64-bit types to verify `src/number.c`.
* Never pass `x` in the same argument list as a call that writes it, as in `f(g(&x), x)`. C leaves argument order unspecified, and gcc reads `x` first. This has caused two bugs here. Call `g` in its own statement.
* A number is an `int32_t` holding value × 1000. `INT32_MIN` is `CMN_INVALID`, the result of an overflow, and using it as an arithmetic operand is a run-time error. 64-bit intermediates for MUL and DIV are emulated with a pair of `uint32_t`.
* Strings are read-only by design. They exist only in the string pool, as `EXT` arguments. Don't add instructions that write to strings or that address memory outside the data cells.
* `src/opcodes.h` is shared by the compiler and the interpreter: the encodings, the flags and the `.cbc` header layout. Change both sides together and update `v2/README.md`.
* `src/vm.c` has no I/O. All I/O goes through system functions (`src/system.c`, installed into `vm->fn[]`). `src/cmn.c` is the hosted front end.
* Each slot (`S0` input, `S1` output, `S2` math, `S3` data cells, `S9` control) is a category, and every string starts with an operation name (`CON`, `DAT`, `LOG`, `SQRT`, `COPY`, `ABORT` and so on). The log and data file paths are host state in `system.c`, set with `cmn_files()` and opened lazily. Every system function must also accept `vm == 0` and then only check its string, with no side effects. `cmnc` links `system.c` and calls the function that way to validate each `EXT` at compile time. S2 and S3 share `operation()`, which parses `NAME[.p] \eRa \eRb ...` against a table.

## v2 architecture

`cmnc.c` is a two-pass, line-based assembler for v1's macro-call syntax (`SET(R0, 1.5)`, `RCD/RDT/BGN/END`, `DEF`, `RES`). Pass 1 assigns label values and pass 2 emits code; pass 2 runs only if pass 1 had no errors. Labels have kinds (code, data, reserved, string). `RES` cells are numbered after all `DEF` cells, so a reserved label resolves to `preset_total + offset`. Names that start with `_` are scoped to the innermost block and are searched outwards from there. Expressions (`value()` and the `expr`/`term`/`unary`/`primary` functions) use `number.c` arithmetic so they match the VM exactly. `EQU` constants record their definition line, and using one before that line is an error, so constant values are final after pass 1.

`vm.c` gives `cmn_load` (checks the image and allocates the data cells), `cmn_step` and `cmn_run`. Every fetch, register, stack, data index and string offset is bounds-checked, and each failure returns a `CMN_E_*` status.

## v1 (reference only)

Build v1 from `v1/` with `make all` and `make run`. It needs re2c, flex, bison, gcc, cpp and xa65. The pipeline: `xa-pre-process/xapp` converts the `_SET_V(...)` fixed-point literals, `cpp` expands `common/macros.h`, `xa` assembles to `system.obj`, and `emulator/emulator` loads it and dumps the registers. With xa65 2.4.0, `v1/common/Makefile`'s `-XASM` must be `-XMASM`. Run `make clean` after a failed build, because a failed build leaves an empty `common.obj`.
