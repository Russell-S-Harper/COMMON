# COMMON v3

A small interpreted bytecode language inspired by SWEET16, for the Commander X16 and any host with a C compiler. v3 keeps v2's numbers, instruction set, BASIC translator, graphics and sound, and changes where the work is done:

* **A thin interpreter.** The C interpreter keeps only primitives: the instructions, byte streams, graphics, sound, the clock, shared slots and a few numerical operations. Everything else (number formatting and input, rounding, tabs, the math functions, the X16 BASIC statements) is COMMON code in one library. On the X16 this leaves about 12 KB of low RAM free with cc65's full 2 KB C stack and the error messages built in. v2 had 378 bytes free, with a 1 KB stack and its messages in a separate file.
* **One library, `lib/common.clb`.** Every routine is COMMON assembly, and a program pulls in only the routines it uses, each once, in its own job.
* **System operations without strings.** `SYS(PUT, R1, R2)` replaces v2's `EXT(S1, 'CON \eD2')`. Each operation and its operands are bytes, so the interpreter parses no strings at run time.
* **Host tools in Python.** `bas2cas` translates BASIC to COMMON assembly, and `cas2cbc` assembles it into bytecode. They are ports of v2's `cmbasic` and `cmnc`. Since v3.0.2, BASIC also writes the log and reads the data file with `OPEN`, `PRINT#` and `INPUT#`, as in BASIC V2, since v3.0.3 `GET` reads a key without waiting, since v3.0.5 `JN` gives the job's number, and since v3.0.6 up to four jobs read the data file at once, a `,` in `PRINT#` writes a tab and `CHR$(7)` rings a chime (see [BASIC](#basic)).
* **Extensions:** `.bas` BASIC source, `.cas` COMMON assembly, `.clb` COMMON library, `.cbc` COMMON bytecode.

The [latest release](https://github.com/Russell-S-Harper/COMMON/releases) is v3.0.7, with `CMN.PRG` and the demos ready to copy to an X16. v3.0.1 was confirmed working on a real Commander X16, and v3.0.2's interpreter differed from it only in the text of one error message. v3.0.3 added `GET`, with the KERNAL's `GETIN`, v3.0.4 lets one job at a time read the data file, v3.0.5 adds `JN` and fixes writing to an existing log and reading the data file again, v3.0.6 lets up to four jobs read the data file at once and adds tabs in `PRINT#` and the bell, and v3.0.7 lets timed notes finish when a run ends; these haven't yet been tried on real hardware. Every release is tested in the X16 emulator and on the cc65 build in sim65.

Numbers are **fixed decimal**: a 32-bit integer holding the value × 1000, so `32889` represents 32.889, and the range is ±2147483.647. The interpreter is C with no integer wider than 32 bits and no floating point. Bytecode is **fully relocatable**: branches are relative, data is addressed by cell index, and strings by offset into a read-only pool.

## Build and test

From `v3/`:

    make            # bin/cmn, the interpreter (and bin/system_table.h, from tools/cmn/system.py)
    make test       # number.c checked against 64-bit arithmetic, then every tests/*.cas and tests/*.bas
    make portable   # fail if any C source uses 64-bit or floating point types
    make cx16       # bin/CMN.PRG, the interpreter for the Commander X16 (cc65), and its map
    make test6502   # number.c on the 6502, then the test suite on a 6502 build of cmn in cc65's sim65,
                    # with the X16's 2 KB C stack, checked for overflow
    make testx16    # tests/x16/* on bin/CMN.PRG in the X16 emulator, over VIA2
    make demo       # the demos, translated, compiled and run here (see demo/)
    make clean

    tools/bas2cas [-o out.cas] prog.bas                                 # BASIC V2 to COMMON assembly
    tools/cas2cbc [-l] [-I dir]... [-L library.clb] [-o out.cbc] prog.cas   # to bytecode
    bin/cmn [-t] [-r] [-l log] [-d data] [-j list] job ...              # run
    python3 tests/run.py tests/<name>.cas                               # run selected tests

`cas2cbc -l` prints a listing and the job's size, as in `job: 1520 of 6656 bytes`, and `-L` names another library. `cmn -t` traces each instruction's registers to stderr (not on the X16). `cmn -r` (resume) keeps the [shared slots](#shared-slots) an earlier run left.

The tools need Python 3 and nothing else. The cc65 targets use `CC65_HOME`, by default `~/Workspace/tools/cc65`, and `make testx16` uses `X16EMU`, by default `~/Workspace/tools/x16-emulator`, an emulator with VIA2 socket support (x16-emulator PR #376), and Python's PIL. Only the interpreter is built for the 6502. Programs are translated and compiled on the host, and the `.cbc` files copied over, since bytecode is portable. Build with `-DCMN_NO_CLOCK` for a target without a clock: log timestamps are then `0000-00-00T00:00:00`.

On the X16, copy `bin/CMN.PRG` and the `.cbc` files to the SD card, then `LOAD "CMN.PRG"` and `RUN:REM PROG.CBC` (or `RUN:REM -J JOBS.LST`, see [Jobs](#jobs)). Options go before the jobs, as in `RUN:REM -R PRIMES.CBC WATCH.CBC`, where `-R` keeps the [shared slots](#shared-slots) an earlier run left. Load `CMN.PRG` again before each run: like any cc65 program, it can't be run twice without loading it. Options may be typed in upper case. The screen is switched to ISO mode, so it shows ASCII as is. Log timestamps come from the X16's clock, which has no time zone. In the emulator, `-rtc` sets it from the host's local time.

`cmn` exits with status 0 if every job ended at `ESC`, 1 for usage or file problems (and then no job runs), 2 if a job had a run-time error, and otherwise 3 if a job stopped with `SYS(ABORT)`. Errors and abort messages go to stderr with the job's name and program counter, as in `prog.cbc: error at 001C: division by zero`.

## Jobs

`cmn` runs every program it's given as a job, **side by side, with preemptive time-slicing in the spirit of the Commodore Amiga**:

    cmn MAIN.CBC STAGE1.CBC -j MORE.LST

- **Memory:** each job has a block of 8192 bytes to itself. On the X16 that's one bank of extended memory, so up to 63 jobs fit in a 512K machine (bank 0 is the KERNAL's), and main RAM is left to the interpreter. Elsewhere it's memory from `malloc`, with the same size and layout, so a program fits in a job on every target or on none.
- **Job size:** the first 1536 bytes of a block hold the job's state (registers, stacks, output not yet written), leaving 6656 bytes for the program. A program needs its file size, rounded up to a multiple of 4, plus 4 bytes per data cell. `cas2cbc` rejects a program that needs more ("program too large for a job"). A program too large for one job is split into several, which pass values on through the [shared slots](#shared-slots).
- **Job numbers:** jobs are numbered in the order they're named, lists included, from 1. `SYS(JOB, Rr)` gives a job its number (`JN` in BASIC), and each log entry carries the number of the job that wrote it.
- **Job lists:** `-j file` names a file listing jobs one per line, at most 39 characters each, and may appear more than once. Blank lines and lines starting with `;` are skipped. A BASIC line on the X16 holds 80 characters, so a list is how to run more than a few jobs there.
- **Loading:** every job is loaded before any runs. A file that can't be read or loaded stops `cmn` with status 1.
- **Turns:** the jobs take turns in the order given. A turn ends after 64 instructions (`CMN_SLICE`), or early at `SYS(YIELD)`. Neither program has to cooperate. Jobs are deterministic: the same programs and input give the same interleaving.
- **Ending:** a job ends at `ESC`, at `SYS(ABORT)` or at a run-time error. Its message is reported, and the other jobs carry on. `cmn` ends when every job has.
- **What jobs share:** the console, the data and log files, VIA2, the screen, the sound voices and the shared slots. Nothing else: no job can reach another's code, strings, data cells or registers.

A job that waits for another polls and yields, so the others run meanwhile:

```
_1	SET(R9, 7)
	SYS(SHRGET, R0, R9)	; U until slot 7 has been written
	BRU(_2)
	...			; carry on with its value
_2	SYS(YIELD)
	BRI(_1)
```

## Numbers

* `SET` literals and `DEF` values may be decimal, `$`hex, `&`octal or `%`binary, all with optional fractions: `1000.25`, `$3E8.40`, `&1750.2` and `%1111101000.01` are the same value. A literal is rounded to three decimal places, half away from zero.
* `MUL` and `DIV` round half to even (banker's rounding).
* `MOD` gives a result with the dividend's sign, as C does: `-7 % 2 = -1`.
* **Overflow** sets the O flag, and the register receives the *invalid* value, which output routines print as `?`. Using it as an operand of arithmetic, `CMR`, `LDI` or `SVI` is a run-time error. Copying, pushing and storing it is allowed, and `TST` of it sets none of Z, P and N, so a routine can tell it apart.
* **Underflow** sets the U flag. It happens when `MUL` or `DIV` of nonzero operands rounds to zero.
* Every arithmetic instruction, including `INR` and `DCR`, sets or clears both O and U.

## Instructions

`Rr`, `Rp` and `Rq` are the registers `R0`–`R9`. The flags are E, G and L (after `CMR`), Z, P and N (after `TST`), O and U (after arithmetic). See `src/opcodes.h` for the encodings.

| Instruction | Bytes | Does |
|---|---|---|
| `SET(r, v)` | `1r` + 4 | `Rr` ← v |
| `LDD(r, cell)`, `SVD(r, cell)` | `2r`/`3r` + 2 | load `Rr` from a data cell, save it to one |
| `PSH(r)`, `POP(r)`, `EXC(r)` | `4r`, `5r`, `6r` | push `Rr` on the register stack, pop it, exchange it with the top |
| `INR(r)`, `DCR(r)` | `7r`, `8r` | `Rr` ± 1 |
| `TST(r)` | `9r` | Z, P or N from `Rr` |
| `ADD`, `SUB`, `MUL`, `DIV`, `MOD` `(r, p, q)` | `ar`–`er` + `pq` | `Rr` ← `Rp` op `Rq` |
| `CPR(p, q)` | `0c pq` | `Rp` ← `Rq` |
| `LDI(p, q)`, `SVI(p, q)` | `0d pq`, `0e pq` | `Rp` ← cell `int(Rq)`; cell `int(Rp)` ← `Rq` |
| `CMR(p, q)` | `0f pq` | E, G or L from `Rp` against `Rq` |
| `ESC` | `00` | stop the program |
| `RTN`, `BRS(label)` | `01`, `02` + 2 | return from a subroutine, branch to one |
| `BRI`, `BRE`, `BRG`, `BRL`, `BRZ`, `BRP`, `BRN`, `BRO`, `BRU` `(label)` | `03`–`0b` + 2 | branch always, or if the flag is set |
| `SYS(op, operands...)` | `f0` op + operands | a [system operation](#system-operations) |

`f1`–`ff` are not instructions. The register stack holds 256 numbers, and subroutines nest 64 deep (`CMN_STACK`, `CMN_CALLS`). At run time every code fetch, data index, string offset, register and stack access is checked.

## COMMON assembly (`.cas`)

    ; comment
    RCD(MAIN)                       ; code block; the first one is the entry point
            LIB(CLB_PUTD)           ; library routines this program uses
            SET(R0, 1.5)
            LDD(R1, RATE)
            MUL(R0, R0, R1)
            SET(R1, CON)
            BRS(CLB_PUTD)           ; R0 to the console, 0.112
            SYS(PUTS, CON, '\n')
            BRS(HELPER)
            ESC
    BGN(HELPER)                     ; nested block: a scope for _ labels
    _1      DCR(R0)
            TST(R0)
            BRP(_1)
            RTN
    END(HELPER)
    END(MAIN)

    EQU(SIZE, 10)                   ; constant

    RDT(_)                          ; data block
            DEF(RATE, 0.075)        ; preset number cell
    BUF     RES(SIZE)               ; ten cells, set to zero
    END(_)

* A name in column 0 is a label, unless `(` follows it directly, as in `RCD(MAIN)`.
* Names that start with `_` are local to the innermost block and are visible in the blocks nested inside it. Other names are global. A top-level block named `_…` is anonymous.
* `SET(r, LABEL)` gives the cell index of a data label, for `LDI` and `SVI`. Cells are numbered with all preset (`DEF`) cells first, then all reserved (`RES`) cells.
* `EQU(NAME, expression)` defines a constant, which must be defined before it is used.
* Expressions are allowed wherever a number is: `SET`, `DEF`, `RES`, `EQU`, and the cell of `LDD`/`SVD`, as in `LDD(R0, BUF + 2)`. They use `+ - * / %`, unary `-` and `+`, and parentheses, with the interpreter's own arithmetic, so a constant expression gives exactly what the same calculation gives at run time. Overflow, division by zero, a nonzero result that rounds to zero, and a cell outside the data are errors.
* Strings appear only as `SYS` operands, as in `SYS(PUTS, CON, 'Total: ')`. Their escapes are `\n`, `\t`, `\r`, `\\`, `\'` and `\"`. Source is read as Latin-1, so UTF-8 text passes through unchanged.
* The stream names `CON`, `DAT`, `LOG`, `ERR`, `VIA2` and `GFX` are predefined constants.
* `LIB(CLB_NAME, ...)` asks for library routines (see [Library](#library)). It may appear anywhere, and asking twice is harmless. Names starting with `CLB_` are the library's: a program may not define them.
* `INC('file.cas')` reads another source file in its place, between blocks. It is looked for next to the file that names it, then in each `-I` directory. A file is read only once.
* Test directives in comments are read by `tests/run.py`: `#Expect`, `#ExpectError`, `#ExpectAbort`, `#CompileError`, `#Input`, `#Data`, `#ExpectLog`, `#Job` and `#Library` (its docstring says what each does).

## System operations

`SYS(op, operands...)` runs a system operation. Its operands are registers, small whole numbers known when compiling (such as a stream) and strings, in the order the operation takes them. `tools/cmn/system.py` defines them once, for both the assembler and the interpreter. An operation leaves the flags as they were unless it says otherwise. Where an operand is a count, an index or a byte, it is `int()` of the register, and a value out of range, negative or invalid is a run-time error ("argument out of range").

| Operation | Does |
|---|---|
| `SYS(YIELD)` | End the job's turn. With one job, it does nothing. |
| `SYS(ABORT)` | Stop the job. Its message is what it has written to `ERR` and not yet ended with a newline. |
| `SYS(TICKS, Rr)` | `Rr` ← the clock, in sixtieths of a second, 0 to 65535 and then 0 again. On the X16 it is the KERNAL's clock, counting from when `cmn` started. Elsewhere it is simulated: each reading is a sixtieth later than the one before, the same from one run to the next. |
| `SYS(GET, Rr, Rs)` | `Rr` ← the next byte of stream `Rs`, clearing O and U. At the end of input U is set. A line ends with LF, CR or CR LF, all read as LF. Each job reads `DAT` with its own handle, from the file's beginning and at its own pace, so jobs can't split a line between them, until its `SYS(END, DAT)` or its end, which close it; its next `GET` on `DAT` starts again at the beginning. cc65 gives each open file its own channel. Up to 4 jobs read at once, since cc65 has 8 files, 3 of them the console's and one the log's: while 4 others are reading, a job's `GET` on `DAT` sets O and leaves `Rr` alone, and the job should try again later, as `CLB_GETN` does, a turn at a time. |
| `SYS(JOB, Rr)` | `Rr` ← the job's number: 1 for the first job named, 2 for the next, and so on |
| `SYS(KEY, Rr)` | `Rr` ← the code of a key pressed, without waiting, clearing O and U. If no key is waiting, U is set and `Rr` is left alone. On the X16 it is the KERNAL's `GETIN` in ISO mode: a character's code, or a control code for RETURN (13), the cursor keys and so on. Elsewhere it is the console's next byte, with U at the end of input. Unlike `GET` on `CON`, which waits for a whole line on the X16 and stops every job meanwhile, `KEY` lets the other jobs run. |
| `SYS(PUT, Rs, Rb)` | Byte `Rb`, 0–255, to stream `Rs` |
| `SYS(PUTS, s, 'text')` | The text to stream `s` |
| `SYS(END, s)` | End stream `s`'s record (see [Streams](#streams)). `SYS(END, DAT)` closes the data file and leaves it to other jobs: the next `GET` on `DAT` starts at its beginning. |
| `SYS(COLUMN, Rr)` | `Rr` ← the console's column: characters since the last newline, counting this job's output not yet shown |
| `SYS(DIGITS, Rc, Rv)` | Push the decimal digits of `int(abs(Rv) × 1000)` onto the register stack as character codes, the lowest first, at least one, and set `Rc` to how many. The library's number output is built on it. |
| `SYS(SQRT, Rr, Ra)` | `Rr` ← the square root of `Ra`, rounded to nearest, clearing O and U. A negative `Ra` sets O and gives the invalid value. |
| `SYS(RND, Rr, Ra)` | `Rr` ← a pseudo-random number from 0 to .999, as BASIC's `RND(x)`: `x > 0` gives the next, `x < 0` seeds from `x`, and `x = 0` gives one made from two more draws. Each job has its own sequence, the same from one run to the next. |
| `SYS(SHRGET, Rr, Ri)`, `SYS(SHRPUT, Ri, Rv)` | Read or write [shared slot](#shared-slots) `Ri` |
| `SYS(SCREEN, Rm)`, `PSET`, `LINE`, `FRAME`, `RECT`, `PALETTE`, `GPOS` | [Graphics](#graphics) |
| `SYS(TONE, ...)`, `PLAY`, `BUSY`, `PAN` | [Sound](#sound) |

### Streams

| Stream | Reads | Writes |
|---|---|---|
| `CON` | the console's input | the console |
| `DAT` | the data file, `common.dat` unless `cmn -d` names another, opened by each job that reads it, up to 4 at once (see `SYS(GET)`); BASIC's `INPUT#` | — |
| `LOG` | — | the log file, `common.log` unless `cmn -l` names another: each record is one entry, a local timestamp (ISO 8601 to the second, with no time zone), a space, the job's number in parentheses, a space, the text and a newline, as in `2026-12-22T08:29:26 (2) AREA 2.621`, appended and flushed; BASIC's `PRINT#` |
| `ERR` | — | stderr; the text of an abort's message |
| `VIA2` | the X16's VIA2 expansion at `$9F10`: U until a byte has arrived (`$FF` means none) | VIA2: each record is one message, its bytes then a 0 byte |
| `GFX` | — | text on the graphics screen in the KERNAL's 8 × 8 font, at the position and colour `SYS(GPOS, Rx, Ry, Rc)` set (`y` is the baseline), moving right as it goes. A character other than printable ASCII shows as `?`, and UTF-8 continuation bytes are skipped. |

**Records.** Each job keeps its output for one stream at a time, up to 128 bytes, so jobs taking turns never mix their lines, log entries or messages. `CON` and `ERR` are written at a newline, at `SYS(END)`, before the job reads the console, or when 128 bytes are waiting. `LOG` and `VIA2` are written only whole, at `SYS(END)`: one longer than 128 bytes is an error ("record too long"), and so is writing another stream before ending one ("another stream's record is not ended"). What a job leaves unwritten is written when it ends, except an unfinished `LOG` or `VIA2` record of a job that failed.

**Bytes.** A program can't send control sequences: a control byte other than tab, or a newline or carriage return to a stream other than `CON` and `ERR`, is written as `?`. Other bytes pass through, so UTF-8 text prints as it is, except that on the X16 bytes `$80`–`$9F` to `CON` and `ERR` are `?` too, as they are control codes on its screen.

A data or log file that can't be opened is a run-time error. On a target without VIA2, such as the hosted `cmn`, using it is a run-time error ("device not available").

### Shared slots

`SYS(SHRPUT, Ri, Rv)` writes `Rv` to slot `Ri`, and `SYS(SHRGET, Rr, Ri)` reads it, clearing O and U, or setting U and leaving `Rr` alone if the slot was never written. There are 255 slots, 0–254. Every run starts with them clear. On the X16 they are in golden RAM, `$0400`–`$07FF`, which keeps its contents through a reset, so a run can carry on from an earlier one with `-R`, as in `RUN:REM -R PRIMES.CBC WATCH.CBC`: a prime search, say, that fetches the last prime it found and goes on from there. The slots are then kept if golden RAM holds them, and cleared otherwise, as after power on. A program that resumes should check what it fetches, since another program may have changed the values in between. Elsewhere the slots last for one run, and `-r` changes nothing. Each `SYS` runs within one turn, so another job never sees half of a value. A job that writes several slots that must be read together yields first, so the writes fit in one fresh turn, as BASIC's `SHARE` does.

### Graphics

The screen is 320 × 240 pixels in 256 colours, with 0, 0 at the top left. Every job draws on the same screen, with no windows. The console is a separate layer over the graphics, so console output still shows. x runs from 0 to 319, y from 0 to 239, and colours and palette entries from 0 to 255. Drawing before `SCREEN` 1, or after `SCREEN` 0, is a run-time error ("graphics screen not on").

| Operation | Does |
|---|---|
| `SYS(SCREEN, Rm)` | 1: show the graphics screen, cleared to white (colour 1). 0: go back to the text mode in use before. |
| `SYS(PSET, Rx, Ry, Rc)` | a pixel |
| `SYS(LINE, Rx1, Ry1, Rx2, Ry2, Rc)` | a line between two points, both included |
| `SYS(FRAME, ...)`, `SYS(RECT, ...)` | a rectangle's outline, or a filled one, from two opposite corners in either order, and a colour |
| `SYS(PALETTE, Ri, Rr, Rg, Rb)` | palette entry `Ri` ← red, green and blue, 0 to 15 each, changing everything already drawn in it |
| `SYS(GPOS, Rx, Ry, Rc)` | where the job's `GFX` text goes next, and its colour |

Only the X16 has a screen. Elsewhere, the operations check their operands and draw nothing, so a program that draws can still be tested on a host. A program that ends with the graphics screen on leaves it on: `SCREEN 0` in BASIC puts the text back.

### Sound

Sound comes from the 16 voices, 0 to 15, of the X16's programmable sound generator (VERA's PSG). Every job may use every voice.

| Operation | Does |
|---|---|
| `SYS(TONE, Rv, Rw, Rp)` | voice `Rv`'s waveform `Rw` (0 pulse, 1 sawtooth, 2 triangle, 3 noise) and pulse width `Rp`, 0–63, where 63 is a square wave; at once, on a note already playing too |
| `SYS(PLAY, Rv, Rf, Rl, Rd)` | play `Rf` Hz, 0 to 24414 with fractions, at volume `Rl` (0–63, logarithmic), for `Rd` seconds (0–1000, rounded up to sixtieths; 0 plays until the next `PLAY` on the voice). It returns at once, and the note ends by itself. |
| `SYS(BUSY, Rr, Rv)` | `Rr` ← 1 while voice `Rv` plays a note with a duration, else 0 |
| `SYS(PAN, Rv, Rp)` | the sides voice `Rv` plays on from its next `PLAY`: 1 left, 2 right, 3 both, 0 neither |

A tune plays a note, then waits for it with `BUSY` and `YIELD`, so the other jobs run meanwhile. `cmn` ends notes between turns, so a note lasts at least its duration and at most a turn longer. When every job has ended, it silences the notes with no duration at once and lets the others finish, so a note played without one, as X16 BASIC's PSG statements play them, doesn't go on sounding after the run. Only the X16 has sound. Elsewhere the operations check their operands and play nothing, and `BUSY` is always 0.

## Library

`lib/common.clb` holds every routine in COMMON assembly: plain text, a `ROUTINE(NAME)` line starting each routine, which runs to the next. A routine is ordinary COMMON assembly, and its global names, all starting with `CLB_`, are its entries. A routine asks for the routines it uses with its own `LIB` lines. `cas2cbc` reads each routine a program asks for once, after the program, and then the routines those ask for in turn, so a program carries only what it uses, in its own job. `tools/cmn/library.py` describes the format, and each routine's comments in the library describe its use.

Routines take their arguments in registers, and are called with `BRS` after a `LIB`:

    LIB(CLB_SIN, CLB_PUTD)
    SET(R0, 0.5)
    BRS(CLB_SIN)                ; R0 <- sin(.5), .479
    SET(R1, CON)
    BRS(CLB_PUTD)               ; 0.479

The sizes are what a routine adds to a job, with the routines it uses. Routines are split finely, so that a job carries only what it uses: `CLB_SIN` alone doesn't bring `CLB_TAN`, and the shared parts are routines of their own, taken once however many routines ask for them.

| Entries | Does | Bytes |
|---|---|---|
| `CLB_PUTD`, `CLB_PUTDF` | `R0` to stream `R1` in decimal: with three places, or with `R2` places (0–3, rounded half to even), `,` between thousands if `R4` isn't 0, right-aligned in width `R3`. `R0`–`R9` kept. | 420 |
| `CLB_PUTB` | `R0` to stream `R1` as BASIC V2 prints a number: `" 5 "`, `"-2.5 "`, `" .5 "`, and from a million to two places, below .01 in exponent form, `" 5E-03 "` | 504 |
| `CLB_PUTN` | the digit writer under `PUTD` and `PUTB` | 196 |
| `CLB_PUTC` | the character with Unicode code point `int(R0)` to stream `R1`, in UTF-8; U+FFFD for control characters, surrogates and values out of range | 224 |
| `CLB_TAB`, `CLB_ZONE`, `CLB_SPC` | spaces: to column `R0` as BASIC's `TAB(`, to the next multiple of `R0` columns (BASIC's comma is 10), or `R0` of them to stream `R1` | 124 |
| `CLB_GETN` | a line of `R0` numbers (1–10) from stream `R1` (`CON`, `DAT` or `VIA2`) into the cells `CLB_IN_0`… `CLB_IN_9`: U at the end of input (or from VIA2 until the line has arrived), O for a bad line | 628 |
| `CLB_INT`, `CLB_FLOOR`, `CLB_CEIL`, `CLB_ROUND` and their `P` forms, `CLB_FRAC` | rounding `R0` toward zero, down, up, or to nearest with halves to even; the `P` forms to `R1` places | 204 |
| `CLB_COPY`, `CLB_FILL`, `CLB_SUM` | copy `R2` cells from index `R1` to index `R0`; set `R2` cells from index `R0` to `R1`; `R0` ← the sum of `R2` cells from index `R1` | 136, 108, 48 |
| `CLB_FLAGS`, `CLB_SETFLAGS` | save O and U in `R3`, and set them again from it | 60 |
| `CLB_SIN`, `CLB_COS`, `CLB_TAN` | in radians, within .001; `TAN` too while it is below 10 in size | 300, 300, 328; 388 for all three |
| `CLB_ATN` | in radians, within .001 | 180 |
| `CLB_EXP` | within .001 up to about 7, then to seven significant digits; above 14.579 O and the invalid value | 264 |
| `CLB_LOG` | natural, within .001; for zero or less, O and the invalid value | 212 |
| `CLB_POW` | `R0` to the power `R1`: a whole number to a whole power exactly, otherwise within .001 below 100 and about 1 part in 100000 above | 756 |
| `CLB_PSGINIT`, `CLB_PSGFREQ`, `CLB_PSGNOTE`, `CLB_PSGVOL`, `CLB_PSGWAV`, `CLB_PSGPAN` | X16 BASIC's PSG statements: voice in `R0`, value in `R1` | 504 for `PSGFREQ`, 536–680 for one of the others, 844 for all six |
| `CLB_PLAY`, `CLB_CHORD`, `CLB_PLAYINIT` | X16 BASIC's `PSGPLAY` and `PSGCHORD`, from data cells `bas2cas` writes | 1472 |
| `CLB_OVAL`, `CLB_RING` | X16 BASIC's `OVAL` and `RING`: corners `R0`, `R1` and `R2`, `R3`, colour `R4` | 488 |
| `CLB_SLEEP` | X16 BASIC's `SLEEP`: `R0` + 1 sixtieths, yielding meanwhile | 292 |
| `CLB_BELL` | the bell, BASIC's `CHR$(7)`: voice 15 plays a triangle wave at 1046.5 Hz for 0.15 seconds, ended by `SYS(PLAY)`, so no job waits for it | 34 |

Output routines take the number in `R0` and the stream in `R1`, and keep `R0`–`R9`. The math functions take their argument in `R0`, return their result there and keep `R1`–`R9`. Each also has a K form (`CLB_KSIN`, `CLB_KEXP`, …) that gives the result times 1000, keeping six decimal places. The X16 BASIC routines stop the job with `?ILLEGAL QUANTITY ERROR` for a value out of range, as X16 BASIC does, through `CLB_ILLQUAN`, which `bas2cas` uses too.

## BASIC

`bas2cas` translates a Commodore BASIC V2 program, as typed on the Commander X16, into COMMON assembly. It reads source text, one numbered line per line, not tokenized programs. Each BASIC line is copied into the output as a comment, with its label `L<number>`, followed by its code, so a translation can be checked against the original. Errors give the BASIC line number, and nothing is written if there is any.

    tools/bas2cas prog.bas && tools/cas2cbc prog.cas && bin/cmn prog.cbc

Lines are crunched as BASIC V2 does: keywords are found anywhere outside strings, `REM` and `DATA`, so `TOTAL` reads as `TO TAL`. Spaces are ignored, `?` is `PRINT`, and only the first two characters of a variable name count.

| Translated | Notes |
|---|---|
| Numeric variables and arrays, `LET`, `DIM` | An array used without `DIM` has 0 to 10 in each dimension. `DIM` sizes must be constants. A subscript out of range stops with `?BAD SUBSCRIPT ERROR`. |
| Integer variables and arrays (`A%`) | Separate from `A`, as in BASIC V2. A value stored in one is made whole with `INT()` and must be from -32768 to 32767, or the job stops with `?ILLEGAL QUANTITY ERROR`. |
| `+ - * / ^`, `= <> < > <= >=`, `AND OR NOT` | `^` with a whole number constant from 0 to 32 multiplies, and `^.5` is `SQR`. Other powers use `CLB_POW`. `AND` and `OR` work on comparisons; `NOT` on a number is -1 - `INT(x)`. |
| `SQR INT ABS SGN RND`, `π` | `π` (in UTF-8) is 3.142. `$hex` and `%binary` literals too. |
| `SIN COS TAN ATN LOG EXP` | From the library |
| `DEF FNname(x)=expression`, `FNname(...)` | Each call is translated in place, with the argument worked out once |
| `PRINT` (`?`), with `;`, `,`, `CHR$(n)`, `SPC(n)` and `TAB(n)` | Each item is written as it is reached, so text printed before an error shows, as in BASIC V2. Numbers print through `CLB_PUTB`; `,` moves to the next zone of 10 columns. `CHR$(7)`, the bell, is a short chime (`CLB_BELL`) that no job waits for; another `CHR$` that gives 7 is a control code, written as U+FFFD. |
| `INPUT ["prompt";] v, ...` | Up to 10 numbers on one line. A bad line prints `?REDO FROM START` and asks again. At the end of input the program ends. On the X16 it waits for RETURN, and the other jobs wait too. |
| `GET v, ...` | Each variable gets the code of a key pressed, or 0 if none is waiting, without waiting (`SYS(KEY)`), so the other jobs keep running: `10 GET K:IF K=0 THEN 10` waits for a key. With no string variables, `v` is a number, the key's code, where BASIC V2's numeric `GET` takes digits only. On a host, `GET` reads the console's next byte, and gives 0 at the end of input, so a loop waiting for a key there doesn't end. |
| `IF ... THEN`, `GOTO`, `GOSUB`, `RETURN`, `ON ... GOTO/GOSUB`, `END`, `STOP` | |
| `FOR ... TO ... [STEP ...]`, `NEXT [v, ...]` | Each `NEXT` must close the innermost open `FOR` in the program text |
| `READ`, `DATA`, `RESTORE`, `REM` | `DATA` holds numbers. Reading past the end stops with `?OUT OF DATA ERROR`. |
| `OPEN lf,8`, `CLOSE lf`, `PRINT#lf`, `INPUT#lf` | Files, as in BASIC V2: see below |

The Commander X16's graphics and sound statements are translated with X16 BASIC's syntax: `SCREEN` (a constant mode, `$80` for graphics), `PSET`, `LINE`, `FRAME`, `RECT` (colour required), `OVAL` and `RING`, `CHAR x,y,c,"text"` (a string in quotes), `PSGINIT`, `PSGFREQ`, `PSGNOTE`, `PSGVOL`, `PSGWAV`, `PSGPAN`, `PSGPLAY` and `PSGCHORD` (with the X16's music language in a string in quotes), and `SLEEP [n]`, which waits n + 1 sixtieths while other jobs run. Time notes with `SLEEP`: a `FOR` loop runs at the interpreter's speed, not BASIC's.

**Files.** As in BASIC V2, `OPEN lf,8` ties logical file `lf`, a constant from 1 to 255, to device 8, the X16's SD card. Then `PRINT#lf` writes to the log (stream `LOG`) and `INPUT#lf` reads the data file (stream `DAT`). The person running the program chooses the files, with `cmn -l` and `-d` (by default `common.log` and `common.dat`), so a program can't name one: `OPEN`'s secondary address and name are ignored, with a warning, and device 8 is the only device. Write `PRINT#` and `INPUT#` without a space before the `#`, as BASIC V2 needs.

    10 OPEN 1,8
    20 INPUT#1,W,H:IF ST THEN 50
    30 PRINT#1,"AREA";W*H
    40 GOTO 20
    50 CLOSE 1

* **`PRINT#lf[,items]`** writes one log entry, with its timestamp: text, numbers, `CHR$(n)` and `SPC(n)`, separated by `;` or `,`. A `,` writes a tab, which `INPUT#` reads as a separator, so `PRINT#1,W,H,W*H` logs a line whose numbers read back with `INPUT#1,A,B,C`. `TAB(` is a translation error, since a column means little in a log entry. Ending with `;` or `,` leaves the entry open for the next `PRINT#`, and printing to the console before it is ended stops the job ("another stream's record is not ended"). An entry is at most 128 bytes, on one line.
* **`INPUT#lf,v, ...`** reads a line of exactly that many numbers (up to 10) from the data file, with no prompt. `ST` is then 0, or 64 at the end of the file, when the variables are left as they were. Any other line stops the job with `?FILE DATA ERROR`. Each job reads the data file from its beginning, at its own pace, until it `CLOSE`s or ends, so several jobs, even copies of the same program, can each read the whole file at once with no `SHARE` or `FETCH` between them. Up to 4 jobs read at once; a fifth job's `INPUT#` waits until one of them is done, so a program sharing the data file with many jobs should close it once it has read what it needs.
* **`OPEN`** is taken wherever it is in the program, before translating, so a `PRINT#` or `INPUT#` to a file no `OPEN` names is a translation error. `CLOSE` ends the job's reading of the data file, freeing its place for another job, and an `INPUT#` after it starts again at the beginning; it does nothing more, and an entry left open is written when the job ends.

Two extensions, not in BASIC V2, pass values between jobs through the shared slots:

| Extension | Does |
|---|---|
| `SHARE "TAG"[,value,...]` | leaves up to 10 values under the tag |
| `FETCH "TAG"[,var,...]` | reads them back. `ST` is 0 if they were read and 64 if the tag hasn't been shared yet, and the variables are then unchanged. `ST` can be read, not assigned. |
| `JN` | the job's number, 1 for the first job named, 2 for the next, and so on: the same number as in the job's log entries. Like `ST`, it can be read, not assigned. |

`bas2cas` turns a tag into slots with a hash: its CRC-32 picks a first slot, which holds a check made of the hash and the count, and the values follow. A `FETCH` whose check differs, because the count differs or another tag took the slot, stops with `?FETCH MISMATCH ERROR`. Tags whose slots overlap in one program are a translation error. Programs only need to agree on the tag. Every run starts with nothing shared, so the jobs may be listed in any order; with `-R`, a program can fetch what an earlier run shared and carry on from there.

Not translated, by design: string variables and string functions (strings are read-only), and `PEEK`, `POKE`, `SYS`, `USR` and `WAIT`, which reach memory outside a job's data cells. Anything else not listed is an error too, so a translation is never partial. Numbers are COMMON's: three decimal places and ±2147483.647. A literal that loses digits gets a warning (`3.14159 rounds to 3.142`). Division by zero and overflow are run-time errors.

In `tests/`, a `.bas` file is translated, compiled and run, with its directives in `REM` statements (`#Data` and `#ExpectLog` give its data file and the log entries it must write, each starting with the job's number, as in `(1) TOTAL 5 ITEMS`). `#TranslateError text` expects translation to fail, and `#Warning text` names a warning `bas2cas` must give.

`demo/` holds two demos of two BASIC jobs each, sharing values this way: primes found and reported, and scales played while ovals are drawn. Its README says how to try them on an X16.

## Speed

Against v2 on the same 6502 code in cc65's simulator, v3 runs loops in 0.84 of v2's time, arithmetic in 0.94 and the primes demo in the same time. Printing numbers and `INPUT` take about 3.7 times as long, since that work is COMMON code in v3 and C in v2. On an 8 MHz X16 a turn of 64 instructions takes about 4 to 9 ms.

## Bytecode file (`.cbc`)

Each value is 16 bits, little-endian:

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | magic `C` `M` `N` `0x03` |
| 4 | 2 | code length |
| 6 | 2 | entry point (offset into code) |
| 8 | 2 | preset data cells |
| 10 | 2 | reserved (zeroed) data cells |
| 12 | 2 | string pool length |
| 14 | 2 | zero |
| 16 | | code, preset cells (4 bytes each, little-endian), string pool |

The loader checks that the sizes match the file and that the string pool ends with NUL. `SYS` is `f0`, the operation's number, then its registers two to a byte (the first in the high nibble), its numbers a byte each, and its string as a 16-bit offset into the pool: `SYS(PUT, R1, R2)` is `f0 04 12`.

## Layout

* `src/vm.[ch]`: the interpreter loop and loader, with no I/O
* `src/system.[ch]`: the system operations, streams and records
* `src/number.[ch]`: fixed-decimal add, subtract, multiply, divide, modulus and square root
* `src/job.[ch]`: a block of memory for each job, a bank of extended memory on the X16
* `src/cmn.c`: the interpreter's front end (loading jobs, taking turns, tracing)
* `src/opcodes.h`: the instruction encodings, flags and file format
* `tools/cas2cbc`, `tools/bas2cas`: the assembler and the BASIC translator; `tools/sys2h` writes `bin/system_table.h`
* `tools/cmn/`: the Python modules: `assembler.py`, `library.py`, `basic.py`, `system.py` (the table of system operations, streams and results), `number.py` (the interpreter's arithmetic) and `bytecode.py`
* `lib/common.clb`: the library
* `tests/`: test programs, `run.py`, `number_check.c` (number.c against 64-bit arithmetic), `number6502.c` (the same on the 6502), and `x16/`, the emulator tests and `run.py`
* `demo/`: the demos
