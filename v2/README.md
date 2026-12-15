# COMMON v2

A rewrite of v1 in portable C. Like v1, it is a small interpreted byte-code language inspired by SWEET16. These things changed:

* Numbers are **fixed decimal**: a 32-bit integer that holds the value × 1000. For example, `32889` represents 32.889. The range is ±2147483.647.
* The interpreter is **C** that uses no integer type wider than 32 bits and no floating point, so it can be ported to cc65 or oscar64. Wider products and quotients are built from 32-bit halves in `src/number.c`.
* A **compiler** (`cmnc`) turns source into byte code, with constants and expressions built in, so `cpp`, `xa`, `re2c`, `flex` and `bison` are no longer needed.
* A **translator** (`cmbasic`) turns Commodore BASIC V2 source into COMMON source. See [BASIC](#basic).
* Byte code is **fully relocatable**: branches are PC-relative, data is addressed by cell index, and strings by offset into a read-only pool.

## Build and test

    make            # bin/cmnc (compiler), bin/cmn (interpreter), bin/cmbasic (BASIC translator)
    make test       # number library check, then every tests/*.cmn and tests/*.bas
    make portable   # fail if any source uses 64-bit or floating point types
    make cx16       # bin/CMN.PRG, the interpreter for the Commander X16 (cc65), and bin/CMN.MSG, its messages
    make test6502   # number.c checked on the 6502, then the test suite on a 6502 build of cmn, in cc65's sim65,
                    # with the X16's 1 KB C stack, checked for overflow
    make testx16    # tests/x16/*.cmn on bin/CMN.PRG in the X16 emulator, over VIA2
    make clean

    bin/cmbasic [-o out.cmn] prog.bas       # BASIC V2 to COMMON source
    bin/cmnc [-l] [-I dir]... [-o out.cbc] prog.cmn   # -l prints a listing and the job size; -I adds a directory for INC
    bin/cmn [-t] [-l log] [-d data] [-j list] job ...   # -t traces registers to stderr
    tests/run.sh tests/demo.cmn             # run selected tests

The cc65 targets use `CC65_HOME`, which defaults to `~/Workspace/tools/cc65` and must hold `bin/`, `include/`, `lib/` and `cfg/`. Override it with `make cx16 CC65_HOME=/opt/cc65`. Only the interpreter is built for 6502 targets: compile programs with `bin/cmnc` on the host and copy the `.cbc` files over, since byte code is portable. Build with `-DCMN_NO_CLOCK` for a target without a clock. Log timestamps are then `0000-00-00T00:00:00`.

Copy `bin/CMN.PRG` and `bin/CMN.MSG` to the X16. `CMN.MSG` holds the interpreter's messages, which don't fit in the X16's low RAM: `cmn` reads it at start-up into a bank of extended memory of its own. Without it, or with one from another version of `cmn` (`cmn` checks its size), programs run as usual, but an error shows only its number, as in `error 10` (see [Error numbers](#error-numbers)).

On the X16, run `RUN:REM PROG.CBC` (or `RUN:REM -J JOBS.LST`, see [Jobs](#jobs)) after `LOAD "CMN.PRG"`. Load `CMN.PRG` again before each run: like any cc65 program, it can't be run a second time without loading it. Options may be typed in upper case (`-T`). The screen is switched to ISO mode, so it shows ASCII as is. Log timestamps come from the X16's clock, which has no time zone: set it to the local time you want in the log. In the emulator, `-rtc` sets it from the host's local time.

`make testx16` needs the X16 emulator with VIA2 socket support (x16-emulator PR #376). `X16EMU` names its directory, by default `~/Workspace/tools/x16-emulator`. `tests/x16/run.py` compiles each test, starts the emulator with no window or sound, plays the host side of the VIA2 conversation, and shuts the emulator down. Its directives are:
- `#DevExpect line` (a message the X16 sends), `#DevSend line` (a line sent back) and `#DevPause seconds`, taken in source order
- `#Then file.cmn`, which runs another program afterwards in the same machine, as `tests/x16/shr.cmn` does to check that `SHR` values carry over
- `#Job file.cmn`, a further job run alongside, and `#JobList file`, a list of `.cmn` files run as jobs through a job list, as `tests/x16/many.cmn` does to fill all 62 banks for jobs
- `#Pixel x y rgb`: once the steps are done, the screen's pixel at x, y must have colour rgb (three hex digits, as VERA's palette holds them). The screen is recorded with the emulator's `-gif`, and reading it needs Python's PIL.
- `#Sound from to Hz [left|right]`: once the steps are done, the sound between those times (in seconds from the first sound), on the left channel unless `right` is given, must have that pitch, within 2%, or be silent for 0. The sound is recorded with the emulator's `-wav`.
- `#Screen text`: once the steps are done, the console must have shown the text, such as an error message (from the emulator's `-echo`)
- `#NoMessages`: run without `CMN.MSG`

A test may also be a `.bas` program, translated with `cmbasic` first, with its directives in `REM` statements. The checks that come after the steps (`#Pixel`, `#Sound` and `#Screen`) wait for each program to end, when BASIC says `READY.`.

Programs that are only part of another test go in `tests/x16/parts/`. Likewise for `tests/run.sh`, `#Job file.cmn` and `#Job @list` (a job list passed with `-j`; relative to `tests/`, by convention in `tests/parts/`) add jobs.

`cmn` exits with status 0 if every job ended at `ESC`, 1 for usage or file problems (and then no job runs), 2 if a job had a run-time error, and otherwise 3 if a job stopped with `S9 ABORT`. Errors and abort messages are reported on stderr with the job's name and program counter.

### Error numbers

On the X16 without `CMN.MSG`, an error shows its number. The numbers are those of `src/vm.h`:

| Number | Message |
|---|---|
| 2 | bad byte code file |
| 3 | out of memory |
| 4 | program counter out of range |
| 5 | bad register |
| 6 | register stack overflow |
| 7 | register stack underflow |
| 8 | subroutine nesting too deep |
| 9 | return without subroutine |
| 10 | division by zero |
| 11 | invalid operand (after overflow) |
| 12 | data index out of range |
| 13 | string offset out of range |
| 14 | undefined function |
| 15 | bad format in string |
| 16 | input/output error |
| 17 | unknown operation in string |
| 19 | cannot open data file |
| 20 | cannot open log file |
| 21 | unknown device in string |
| 22 | device not available |
| 23 | bad tag in string |
| 24 | shared area full |
| 26 | program too large for a job |
| 27 | argument out of range |
| 28 | graphics screen not on |

## Jobs

`cmn` runs every program it's given as a job:

    cmn MAIN.CBC STAGE1.CBC -j MORE.LST

- **Memory:** each job has a block of 8192 bytes to itself. On the Commander X16 that's one bank of extended memory, so up to 62 jobs fit in a 512K machine (bank 0 is the KERNAL's, and the last holds `CMN.MSG`), and main RAM is left to the interpreter. Elsewhere it's memory from `malloc`, with the same size and layout, so a program fits in a job on every target or on none.
- **Job size:** the first 1536 bytes of a block hold the job's state (registers, stacks), leaving 6656 bytes for the program. A program needs its file size, rounded up to a multiple of 4, plus 4 bytes per data cell. `cmnc` rejects a program that needs more ("program too large for a job"), and `cmnc -l` shows the size, as in `job: 1234 of 6656 bytes`. A program too large for one job is split into several, which pass values on with `SHR`.
- **Job lists:** `-j file` names a file listing jobs one per line, at most 39 characters each. It can appear anywhere among the jobs, more than once. Blank lines and lines starting with `;` are skipped. A BASIC line on the X16 holds 80 characters, so a list is how to run more than a few jobs there.
- **Loading:** every job is loaded before any runs. A file that can't be read or loaded stops `cmn` with status 1.
- **Turns:** the jobs take turns in the order given. A turn ends after 64 instructions (`CMN_SLICE`), or early at `EXT(S9, 'YIELD')`. Jobs are deterministic: the same programs and input give the same interleaving.
- **Run-once and polling:** a job that runs once ends at `ESC`. A polling job loops, calling `YIELD` after each check, as in this wait for an earlier stage:

```
_1	EXT(S0, 'SHR STAGE1.DONE')      ; U until stage 1 has finished
	BRU(_2)
	...                              ; carry on with its results
_2	EXT(S9, 'YIELD')
	BRS(_1)
```

- **Ending:** a job ends at `ESC`, at `S9 ABORT` or at a run-time error. Its message is reported, and the other jobs carry on. `cmn` ends when every job has.
- **What jobs share:** the console, the data and log files, devices and the shared area (`SHR`). Nothing else: no job can reach another's code, strings, data cells or registers. Two jobs reading the same device take lines from it in turn.

## Numbers

* `SET` literals and `DEF` values may be decimal, `$`hex, `&`octal or `%`binary, all with optional fractions: `1000.25`, `$3E8.40`, `&1750.2` and `%1111101000.01` are the same value. A literal is rounded to three decimal places, half away from zero.
* `MUL` and `DIV` round half to even (banker's rounding), as v1 did.
* `MOD` gives a result with the dividend's sign, as C does: `-7 % 2 = -1`.
* **Overflow** sets the O flag, and the register receives the *invalid* value, printed as `?`. Using an invalid value as an operand of arithmetic, `TST`, `CMR`, `LDI` or `SVI` is a run-time error. Copying, pushing and storing it is allowed.
* **Underflow** sets the U flag. It happens when `MUL` or `DIV` of nonzero operands rounds to zero.
* Every arithmetic instruction, including `INR` and `DCR`, sets or clears both O and U.

## Instructions

These are the same as v1 (see `src/opcodes.h` for the encodings), with these changes:

| v1 | v2 |
|---|---|
| `ESC` escapes to 6502 code | `ESC` stops the program and returns to the host |
| `LDD`/`SVD` use an absolute address | `LDD(r, label)`/`SVD(r, label)` use a data cell |
| `EXT(f)` is one byte | `EXT(f, string)`: function `f` with a string argument |
| `CMN`, `BRK` | not needed |
| register stack holds about 60 numbers | 256 numbers, 64 nested calls (`CMN_STACK`, `CMN_CALLS`) |

## Source

    ; comment
    RCD(MAIN)                       ; code block; the first one is the entry point
            SET(R0, 1.5)
            LDD(R1, RATE)
            MUL(R2, R0, R1)
            EXT(S1, 'CON total \eD2\n')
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
            DEF(MSG, 'hello\n')     ; read-only string
    BUF     RES(SIZE)               ; ten cells, set to zero
    END(_)

* A name in column 0 is a label, unless `(` follows it directly, as in `RCD(MAIN)`.
* Names that start with `_` are local to the innermost block and are visible in the blocks nested inside it. Other names are global. A top-level block named `_…` is anonymous.
* `SET(r, LABEL)` gives the cell index of a data label, for use with `LDI` and `SVI`. Cells are numbered with all preset (`DEF`) cells first, then all reserved (`RES`) cells.
* `EQU(NAME, expression)` defines a constant. It is allowed anywhere, and `_` names are scoped like labels. A constant must be defined **before** it is used, as in C.
* Expressions are allowed wherever a number is: `SET`, `DEF`, `RES`, `EQU`, and the index of `LDD`/`SVD`.
  * They use `+ - * / %` with the usual precedence, unary `-` and `+`, and parentheses.
  * Arithmetic is the interpreter's own, rounding included, so a constant expression gives exactly what the same calculation gives at run time.
  * Where an operand is expected, `%` and `&` start binary and octal literals. Where an operator is expected, `%` is modulus.
  * These are compile errors: overflow, division by zero, a nonzero result that rounds to zero, and an `LDD`/`SVD` index outside the data.
* `EQU` and `RES` allow only numbers and constants defined earlier. `SET`, `DEF` and `LDD`/`SVD` also allow data labels, which stand for their cell index. For example, `LDD(R0, BUF + 2)` reads the third cell of `BUF`.
* String escapes are `\n`, `\t`, `\r`, `\\`, `\'`, `\"` and `\e`.
* `INC('file.cmn')` reads another source file in its place, between blocks: it isn't allowed inside one. The file is looked for next to the file that names it, then in each `-I` directory in order, then in `../lib` beside `cmnc` (so `bin/cmnc` finds `lib/`). A file is read only once, however many times it is named. Since the first `RCD` block is the entry point, put `INC` after it. Labels from an included file are shared with the rest of the program, so its internal names should start with `_` inside a block. See [Library](#library).
* Test directives in comments are read by `tests/run.sh`: `#Expect line`, `#ExpectError text`, `#ExpectAbort text`, `#CompileError text`, `#Input line`, `#Data line` and `#ExpectLog entry`.

## Library

`lib/` holds math functions written in COMMON, for a program to read in with `INC`. Being COMMON, they cost nothing in the interpreter, and only the programs that use them pay their size, in their own job. Each one takes its argument in `R0` and returns its result there, keeping `R1`–`R9`:

    RCD(MAIN)
            SET(R0, 0.5)
            BRS(SIN)                ; R0 <- sin(.5), .479
            EXT(S1, 'CON \eD0\n')
            ESC
    END(MAIN)
    INC('trig.cmn')

| File | Functions | Bytes | Accuracy |
|---|---|---|---|
| `trig.cmn` | `SIN`, `COS`, `TAN` (radians) | 388 | Within .001 for any argument. `TAN` too while it is below 10 in size; nearer its poles the error grows with it, to about 1 part in 10000 below 100. |
| `atn.cmn` | `ATN` (radians) | 180 | Within .001 |
| `exp.cmn` | `EXP` | 336 | Within .001 up to about 7, then to seven significant digits. Above 14.579 the result is too large: O is set and `R0` is invalid. Below -8 it is 0, with U set. |
| `log.cmn` | `LOG` (natural) | 212 | Within .001. For zero or less, O is set and `R0` is invalid. |
| `pow.cmn` | `POW`, x (`R0`) to the power y (`R1`) | 264, and reads in `log.cmn` and `exp.cmn` | A whole number to a whole power is exact. Other powers are within .001 for results below 100, and about 1 part in 100000 above that. A negative x needs a whole y, or O is set and `R0` is invalid; 0 to a negative power is a division by zero. |

Each function also has a K form, `KSIN`, `KCOS`, `KTAN`, `KATN`, `KEXP` and `KLOG`, which gives the result times 1000 and so keeps six decimal places: `KSIN` of .5 is 479.426. Use one where a result is scaled up or combined with others, and divide by 1000 once the extra places are no longer needed. `KSIN`, `KCOS`, `KATN` and `KLOG` are within .000003. `KTAN` and `KEXP` keep about six and seven significant digits, as `TAN` and `EXP` do. Their range is smaller: `KTAN` up to 2147, `KEXP` for x up to 7.672 (and 0 below -15.2). `EXPK` goes the other way, taking its argument times 1000 as `KLOG` gives it, so `POW` works out x^y as `EXPK` of y times `KLOG(x)`, with six decimal places throughout.

Inside, values are kept in thousandths: 785.398 stands for .785398, so the steps keep six decimal places. The arguments are reduced to a small range (a quarter turn for `SIN`, a power of 2 for `EXP` and `LOG`), and then a short polynomial, a minimax fit with errors below .000001, does the rest. On the X16, a call takes about 25–40 ms, `TAN` about 55 ms and `POW` about 70 ms (18 ms for a whole number to a whole power).

`lib/` also holds the Commander X16 BASIC's sound and drawing statements that S4 and S5 don't have as they stand, which `cmbasic` translates to calls of these. A COMMON program may call them too. They take their arguments in registers, use some registers (each file says which), and stop the job with `?ILLEGAL QUANTITY ERROR` for a value out of range, as X16 BASIC does:

| File | Routines | Bytes |
|---|---|---|
| `psg.cmn` | `PSGINIT`, and `PSGFREQ`, `PSGNOTE`, `PSGVOL`, `PSGWAV`, `PSGPAN` with the voice in `R0` and the value in `R1` | 780 |
| `play.cmn` | `PLAY` and `CHORD`: voice `R0`, and in `R1` the first of a string's cells, as `cmbasic` writes them (the file describes them); `PLAYINIT` | 712, and reads in `psg.cmn` |
| `oval.cmn` | `OVAL` and `RING`: corners `R0`, `R1` and `R2`, `R3`, colour `R4` | 472 |
| `sleep.cmn` | `SLEEP`: `R0` + 1 sixtieths | 132 |

## Strings and system functions

Strings are deliberately read-only. No instruction can write to them, and they can be used only as the argument of `EXT`. Each system slot is a category. Every function's string starts with an operation name, and then holds text or arguments with register references:

    \e [,] [width] [.places] letter digit

`cmnc` checks every system-function string at compile time by running the function itself in check-only mode, so the compiler and the interpreter can't disagree. Byte code is checked again at run time.

There are no user functions: a program can use only the functions built into the interpreter, so nothing outside it can be loaded into a run. Devices are reached through `DEV` instead.

### S0: input

```
EXT(S0, 'CON Width and height? \eD0 \eD1')   ; from the console, with a prompt
EXT(S0, 'DAT \eD0 \eD1')                     ; from the data file
```

| Operation | Reads from |
|---|---|
| `CON [prompt] \eDn ...` | The console. Text before the first reference is a prompt. |
| `DAT \eDn ...` | The data file, `common.dat` unless `cmn -d` sets another. It is opened on first use, and can't have a prompt. |
| `DEV name \eDn ...` | A device, without waiting. Bytes are collected across calls until a 0 byte ends the line, and U is set until then. |
| `SHR tag [\eDn ...]` | The shared area: the numbers left under the tag, in order. U is set if the tag isn't there, and O if it holds a different count. See [Sharing](#sharing). |

- After the prompt, if any, only plain `\eDn` references and spaces are allowed.
- One line is read per call. A line ends with LF, CR or CR LF. The numbers on it can be separated by spaces, tabs or commas, and use the same forms as source literals.
- On success, O and U are cleared and the registers are set in order.
- U is set at end of input. O is set if the line doesn't hold exactly one valid number per reference, including a number out of range or a line longer than 127 characters.
- On failure, no register changes.
- A data file that can't be opened is a run-time error.

### S1: output

```
EXT(S1, 'CON Total: \e,12.2D0 \eC1\n')   ; to the console
EXT(S1, 'LOG total \e,.2D0')             ; 2026-12-07T21:15:04 total 1,265.00
```

| Operation | Writes to |
|---|---|
| `CON text` | The console |
| `DEV name text` | One message to a device: the text, then a 0 byte |
| `SHR tag [\eDn ...]` | Leave the registers' values in the shared area under the tag. See [Sharing](#sharing). |
| `LOG text` | One entry in the log file, `common.log` unless `cmn -l` sets another. Each entry is a local timestamp (ISO 8601, to the second, with no time zone), a space, the text and a newline. The file is opened on first use and appended to, and each entry is flushed. |

A log entry is always a single line. The compiler rejects `\n` and `\r` in `LOG` text, and `\eC` prints U+FFFD for them. A log file that can't be opened is a run-time error.

| Reference | Output |
|---|---|
| `\eDn` | Rn in decimal with three places. An invalid value prints as `?`. |
| `\e.pDn` | `p` places (0–3), rounded half to even. `-` is dropped if the result is zero. |
| `\e,Dn` | `,` between thousands |
| `\ewDn` | Right-aligned in width `w` (1–99). It never truncates. |
| `\eCn` | The character with Unicode code point `int(Rn)`, in UTF-8. Width is allowed. |
| `\eBn` | Rn as BASIC prints a number: a space or `-`, the digits with no trailing zeros, then a space (` 5 `, `-2.5 `, ` .5 `). Below .01 it uses BASIC's exponent form (` 5E-03 `), and from a million it rounds to 2 places. No width, places or `,`. |
| `\eTn` | `CON` only: spaces up to column `int(Rn)`, as BASIC's `TAB(`. Nothing if the column is already past it. Columns stop at 255. |
| `\eZn` | `CON` only: spaces up to the next multiple of `int(Rn)` columns, at least one. BASIC's comma is `\eZ` with 10 in the register. |

The console's column counts the characters printed since the last newline or carriage return, or since a line was read from the console. All jobs share it, as they share the screen.

`\eC` prints U+FFFD (�) for control characters other than tab, newline and carriage return, for surrogates, for values out of range and for invalid values. This means a program can't send terminal control sequences. UTF-8 text in string literals is printed as it is.

### S2: math

```
EXT(S2, 'SQRT \eR0 \eR1')      ; R0 <- sqrt(R1)
EXT(S2, 'ROUND.2 \eR0 \eR0')   ; round R0 to two places
```

The operation comes first. Then come `\eRn` references separated by spaces, with the result first. Each operation clears O and U, or sets O and stores the invalid value if there is no result. An invalid operand is a run-time error.

| Operation | Result |
|---|---|
| `SQRT` | Square root, rounded to nearest. O if negative. |
| `INT[.p]` | Round toward zero to `p` places (default 0) |
| `FLOOR[.p]` | Round toward minus infinity |
| `CEIL[.p]` | Round toward plus infinity |
| `ROUND[.p]` | Round to nearest, halfway cases to even |
| `FRAC` | Fractional part, `x - INT(x)`, with the sign of `x` |
| `RND` | A pseudo-random number from 0 to .999, as BASIC's `RND(x)`: `x > 0` gives the next, `x < 0` seeds from `x` and gives the first, so the same `x` starts the same sequence, and `x = 0` gives one made from two more draws. Each job has its own sequence, the same from one run to the next. |

### S3: data cells

```
EXT(S3, 'COPY \eR0 \eR1 \eR2')   ; copy R2 cells from index R1 to index R0
```

The operation comes first. Then come three `\eRn` references, with the destination or result first. Indices and counts are `int()` of the register, as with `LDI`. A range that doesn't lie inside the data is a run-time error, and a count of zero does nothing.

| Operation | Result |
|---|---|
| `COPY \eRt \eRf \eRn` | Copy `Rn` cells from index `Rf` to index `Rt`. Overlapping ranges are copied correctly. |
| `FILL \eRt \eRv \eRn` | Set `Rn` cells from index `Rt` to `Rv` |
| `SUM \eRr \eRf \eRn` | `Rr` is the sum of `Rn` cells from index `Rf`. Clears O and U, or sets O and stores the invalid value on overflow. An invalid cell is a run-time error. |

`COPY` and `FILL` leave the flags unchanged.

### S4: graphics

```
EXT(S4, 'SCREEN \eR0')                     ; R0 = 1: the graphics screen
EXT(S4, 'LINE \eR1 \eR2 \eR3 \eR4 \eR5')     ; from R1, R2 to R3, R4 in colour R5
EXT(S4, 'CHAR \eR1 \eR2 \eR3 Score: \eD4')  ; text at R1, R2 in colour R3
```

The screen is 320 × 240 pixels in 256 colours, with 0, 0 at the top left. Every job draws on the same screen, with no windows: a program that shares it keeps to its own part. The console is a separate layer over the graphics, so S0 and S1 `CON` still work. Each operation takes its colour, so no job depends on another's settings.

The operation comes first, then `\eRn` references. Each value is `int()` of the register: x from 0 to 319, y from 0 to 239, colours and palette entries from 0 to 255. A value out of range, including a negative or invalid one, is a run-time error. Drawing before `SCREEN 1`, or after `SCREEN 0`, is a run-time error too. The operations leave the flags unchanged.

| Operation | Result |
|---|---|
| `SCREEN \eRn` | 1: show the graphics screen, cleared to white (colour 1, the KERNAL's default background). 0: go back to the text mode in use before. |
| `PSET \eRx \eRy \eRc` | Set a pixel |
| `LINE \eRx \eRy \eRx \eRy \eRc` | A line between two points, both included |
| `FRAME \eRx \eRy \eRx \eRy \eRc` | A rectangle's outline, given two opposite corners in either order |
| `RECT \eRx \eRy \eRx \eRy \eRc` | A filled rectangle, the same way |
| `PALETTE \eRi \eRr \eRg \eRb` | Set palette entry `Ri` to red, green and blue from 0 to 15 each. It changes the colour of everything already drawn in it, the console's text included. |
| `CHAR \eRx \eRy \eRc text` | Text in the KERNAL's 8 × 8 font, with its baseline at `y`, formatted as for S1 but on one line, with no `\eT` or `\eZ`. A character other than printable ASCII shows as `?`. |

Only the Commander X16 has a screen. Elsewhere, S4 checks its arguments and draws nothing, so a program that draws can still be tested on a host. On the X16, S4 calls the KERNAL's graphics routines, in ROM, and draws a filled rectangle a row at a time. A program that ends with the graphics screen on leaves it on: `SCREEN 0` puts the text back.

### S5: sound

```
EXT(S5, 'TONE \eR1 \eR2 \eR3')          ; voice R1's waveform R2 and pulse width R3
EXT(S5, 'PLAY \eR1 \eR2 \eR3 \eR4')     ; voice R1: R2 Hz at volume R3 for R4 seconds
EXT(S5, 'BUSY \eR0 \eR1')               ; R0 = 1 while voice R1's note plays, else 0
EXT(S5, 'PAN \eR1 \eR2')                ; voice R1's later notes: R2 1 left, 2 right, 3 both
```

Sound comes from the 16 voices, 0 to 15, of the X16's programmable sound generator (VERA's PSG). As with the screen, every job may use every voice: a program that shares them keeps to its own. The operation comes first, then `\eRn` references. Each value except `PLAY`'s frequency and duration is `int()` of the register. A value out of range, including a negative or invalid one, is a run-time error. The operations leave the flags unchanged.

| Operation | Result |
|---|---|
| `TONE \eRv \eRw \eRp` | Set voice `Rv`'s waveform, `Rw`: 0 pulse, 1 sawtooth, 2 triangle, 3 noise; and its pulse width `Rp`, 0 to 63, where 63 is a square wave. For sawtooth and triangle it changes the wave's shape, and noise ignores it. After a reset, every voice is a square wave. `TONE` takes effect at once, on a note already playing too. |
| `PLAY \eRv \eRf \eRl \eRd` | Play `Rf` Hz on voice `Rv`, from 0 to 24414, fractions included, at volume `Rl`, 0 to 63 (on a logarithmic scale; 0 is silent), on the voice's sides (see `PAN`), for `Rd` seconds, 0 to 1000. It returns at once, and the note ends by itself. The duration is rounded up to sixtieths of a second, the X16's clock. 0 seconds plays until the next `PLAY` on the voice. |
| `BUSY \eRr \eRv` | `Rr` is 1 while voice `Rv` plays a note with a duration, else 0 |
| `PAN \eRv \eRp` | Set the sides voice `Rv` plays on, `Rp`: 1 left, 2 right, 3 both, 0 neither. After a reset, every voice plays on both. It takes effect from the voice's next `PLAY`, so to move a note already playing, play it again. |

A program plays a tune by playing a note, then waiting for it with `BUSY` and `S9 YIELD`, which lets the other jobs run meanwhile:

```
	EXT(S5, 'PLAY \eR1 \eR2 \eR3 \eR4')
_1	EXT(S9, 'YIELD')
	EXT(S5, 'BUSY \eR0 \eR1')
	TST(R0)
	BRP(_1)
```

`cmn` ends notes between turns, so a note lasts at least its duration and at most a turn longer. When every job has ended, `cmn` silences every voice. Only the Commander X16 has sound. Elsewhere, S5 checks its arguments and plays nothing, and `BUSY` is always 0, so a tune's loop ends at once. The PSG sets frequencies in steps of 0.373 Hz, and `PLAY` takes the step at or below `Rf`.

### S9: control

```
EXT(S9, 'ABORT balance is negative: \eD0')
EXT(S9, 'YIELD')
EXT(S9, 'TICKS \eR0')
```

`ABORT` stops the job. The optional message after it follows the rules for S1. `cmn` prints `prog.cbc: abort at 000C: balance is negative: -5.000` to stderr and exits with status 3, unless another job had a run-time error.

`YIELD` ends the job's turn, so the other jobs run before it carries on with the next instruction. With one job, it does nothing. See [Jobs](#jobs). The VM returns `CMN_ABORT` and leaves the message in `vm->message`. A host prints it with `cmn_print()` (`src/system.h`).

`TICKS \eRn` sets `Rn` to the clock, in sixtieths of a second, from 0 to 65535 and then 0 again, so a program measures time by subtracting two readings (adding 65536 to a negative difference). On the Commander X16 it is the KERNAL's clock, as S5 uses, counting from when `cmn` started: cc65's start-up code sets it to 0. Elsewhere there's no clock to read, so `TICKS` is simulated: it starts at 0 and each reading is a sixtieth later than the one before, the same from one run to the next, so a program that waits for the clock still ends. It leaves the flags unchanged.

### Devices

```
EXT(S1, 'DEV VIA2 total \e,.2D0')       ; send "total 1,265.00" and a 0 byte
EXT(S0, 'DEV VIA2 \eD0 \eD1')          ; U until a line has arrived
```

| Device | Target | Bytes |
|---|---|---|
| `VIA2` | Commander X16 | Written to and read from `$9F10`, the VIA2 expansion. In x16emu, `-via2 -via2-socket path` connects it to a UNIX socket on the host. Reading `$FF` means no data yet, so `$FF` is never part of a message. Text is UTF-8, which never holds `$FF`. |

The compiler checks the device name. On a target without the device, such as the hosted `cmn`, using it is a run-time error ("device not available"). Since `\eC` prints U+FFFD in place of a 0 character, a program can't end a message early.

### Sharing

```
EXT(S1, 'SHR POWER-STATUS \eD0 \eD3')   ; leave R0 and R3 under POWER-STATUS
EXT(S0, 'SHR POWER-STATUS \eD7 \eD8')   ; read them, in order, into R7 and R8
EXT(S1, 'SHR STAGE-1.DONE')              ; a tag with no numbers is a marker
EXT(S0, 'SHR STAGE-1.DONE')              ; U if it isn't there
```

`SHR` passes numbers from one program to another. A program too large for one job can be split into several, each leaving what the next one needs.

- **Tags:** 1–15 letters, digits, `-`, `_` and `.`. They are case sensitive, and checked at compile time.
- **Writing** replaces any entry with the same tag. Its values are the registers listed, at most 10, in order. Flags are unchanged.
- **Reading** sets the listed registers in order from the stored values, which needn't be the same registers that were written. O and U are cleared on success. If the tag isn't there, U is set. If it holds a different number of values, O is set. On failure, no register changes.
- **The shared area** holds 1024 bytes: a 4-byte header, then 2 bytes plus the tag plus 4 bytes per value for each entry, then a 0 byte. A write that doesn't fit is a run-time error ("shared area full"), and the old entry is left as it was.
- **Where it is:** on the Commander X16, golden RAM (`$0400`–`$07FF`), which keeps its contents from one run of `CMN.PRG` to the next. Its layout is checked on first use and cleared if it isn't valid, as at power on. On other targets, the shared area lasts for one run.

### Slots

`S0`–`S9` are functions 0–9. `S6`–`S8` are free. `EXT` of a slot with no function is a compile error. A host installs functions in `vm->fn[]`, and `cmn_system()` installs the standard ones. In the byte code, `EXT` is `fz`, where `z` is the slot.

## BASIC

`cmbasic` translates a Commodore BASIC V2 program, as typed on the Commander X16, into COMMON source for `cmnc`. It reads source text (one numbered line per line), not tokenized programs, since tokens differ between BASIC versions. Each BASIC line is copied into the output as a comment above its code, with its label `L<number>`, so a translation can be checked against the original. Errors give the BASIC line number, and nothing is written if there is any. The output still goes through `cmnc`, which reports a program too large for a job: split it into jobs and pass values between them with `SHR`.

    bin/cmbasic prog.bas && bin/cmnc -o prog.cbc prog.cmn && bin/cmn prog.cbc

Lines are crunched as BASIC V2 does: keywords are found anywhere outside strings, `REM` and `DATA`, so `TOTAL` reads as `TO TAL`, spaces are ignored, `?` is `PRINT`, and only the first two characters of a variable name count. Of the X16's own keywords, only those of its graphics and sound statements below are crunched (after V2's, as on the X16), so a name such as `LINES` reads as `LINE S`.

| Translated | Notes |
|---|---|
| Numeric variables and arrays, `LET`, `DIM` | An array used without `DIM` has 0 to 10 in each dimension. `DIM` sizes must be constants. A subscript out of range stops with `?BAD SUBSCRIPT ERROR`. |
| Integer variables and arrays (`A%`, `A%(n)`) | Separate from `A` and `A()`, as in BASIC V2. A value stored in one is made whole with `INT()` and must be from -32768 to 32767, or the job stops with `?ILLEGAL QUANTITY ERROR`. A `FOR` variable can't be one. |
| `+ - * / ^`, `= <> < > <= >=`, `AND OR NOT` | `^` with a whole number constant from 0 to 32 multiplies, and `^.5` is `SQR`. Any other power uses the library's `POW`: a negative number to a fractional power stops with `?ILLEGAL QUANTITY ERROR`, as in BASIC V2. An exponent is a COMMON number, so `27^(1/3)` is 27 to the power .333, 2.997. `AND` and `OR` work on comparisons (true is -1, false 0), not as bitwise operators on numbers. `NOT` works on both: on a number it is -1 - `INT(x)`, the 16-bit complement, so `NOT 1` is -2 and `IF NOT A` is true unless `A` is -1, as in BASIC V2. |
| `SQR INT ABS SGN RND`, `π` | `π` (in UTF-8) is 3.142. `$hex` and `%binary` literals too. |
| `SIN COS TAN ATN LOG EXP` | From the [library](#library): the output reads in the files it needs with `INC`. `LOG` of zero or less stops with `?ILLEGAL QUANTITY ERROR`, as in BASIC V2. |
| `DEF FNname(x)=expression`, `FNname(...)` | Each call is translated in place, with the argument worked out once. A function called from another sees its caller's parameter, as in BASIC V2. A function may be defined anywhere in the program, but only once, and may not call itself. |
| `PRINT` (`?`), with `;`, `,`, `CHR$(n)`, `SPC(n)` and `TAB(n)` | Numbers print as in BASIC, through `\eB`. `,` moves to the next zone of 10 columns, always at least one space, as in BASIC V2. `TAB(` moves right only, and needs 0 to 255. A `PRINT` ending with `;`, `,`, `SPC(` or `TAB(` doesn't end the line. |
| `INPUT ["prompt";] v, ...` | Up to 10 numbers on one line. A bad line prints `?REDO FROM START` and asks again. At end of input the program ends. |
| `IF ... THEN statements`, `IF ... THEN n`, `IF ... GOTO n` | |
| `GOTO`, `GO TO`, `GOSUB`, `RETURN`, `ON ... GOTO/GOSUB`, `END`, `STOP` | |
| `FOR ... TO ... [STEP ...]`, `NEXT [v, ...]` | Each `NEXT` must close the innermost open `FOR` in the program text. |
| `READ`, `DATA`, `RESTORE`, `REM` | `DATA` holds numbers. Reading past the end stops with `?OUT OF DATA ERROR`. |

The Commander X16's graphics and sound statements are translated to [S4](#s4-graphics) and [S5](#s5-sound), with X16 BASIC's syntax. They work on the X16 alone: elsewhere they draw and play nothing, as S4 and S5 do.

| Translated | Notes |
|---|---|
| `SCREEN mode` | The mode must be a constant: `$80` (128) for the graphics screen, or a text mode from 0 to 11, which goes back to the text mode in use before rather than to that mode. |
| `PSET x,y,c`, `LINE x1,y1,x2,y2,c`, `FRAME x1,y1,x2,y2,c`, `RECT x1,y1,x2,y2,c` | S4's operations of the same names. The colour is required. A value out of range, as for S4, is a run-time error ("argument out of range"). |
| `OVAL x1,y1,x2,y2,c` | A filled oval in the box with those corners, in either order. S4 has no oval, so `oval.cmn` draws it a row at a time with `RECT`: on the X16, about a quarter of a second for a circle 41 pixels across and a second and a half for one filling the screen. A row has the pixels whose middles, out by half a pixel, are inside the oval, and at least its middle one or two. |
| `RING x1,y1,x2,y2,c` | The outline of `OVAL`'s shape: its pixels with a neighbour above, below or beside them outside it. Drawn the same way, it takes about 40% longer: on the X16, about a third of a second for a circle 41 pixels across. |
| `CHAR x,y,c,"text"` | The text must be a string in quotes, since there are no string variables. Characters other than printable ASCII, such as the X16's codes for bold or underline, show as `?`. |
| `PSGINIT` | Every voice silent, a square wave, on both sides, at volume 63 |
| `PSGFREQ voice,Hz`, `PSGNOTE voice,note`, `PSGVOL voice,volume` | Set the voice's frequency, note or volume and leave it playing, as on the X16. A note is the octave (0 to 7) times 16 plus the note from 1 (C) to 12 (B), as in `$4A`, concert A; 0 releases it, and 13 to 15 do nothing. Frequency 0 releases the note too. Each voice's volume starts at 63. |
| `PSGWAV voice,w` | 0 to 63 a pulse with that width (63 is a square wave), 64 to 127 sawtooth, 128 to 191 triangle, 192 to 255 noise |
| `PSGPAN voice,p` | 1 left, 2 right, 3 both. It applies at once, to a note already playing too, by playing the voice again. |
| `PSGPLAY voice,"string"` | Plays the string's notes on the voice and returns when they end; see below |
| `PSGCHORD voice,"string"` | Starts the string's notes together, the first on the voice and each one after on the next voice, voice 0 following 15, and returns at once, leaving them playing; `R` releases its voice |
| `SLEEP [n]` | Waits for n + 1 ticks of S9's `TICKS` clock (sixtieths of a second), n from 0 to 65535, or else `?ILLEGAL QUANTITY ERROR`. `SLEEP` alone is `SLEEP 0`. Other jobs run meanwhile. Off the X16, where the clock is simulated, it takes n + 1 readings of the clock, without waiting. |

A voice outside 0 to 15, or a note, volume, waveform or panning out of its range, stops the job with `?ILLEGAL QUANTITY ERROR`. Each voice's frequency and volume are kept in `psg.cmn`'s cells, `PSG_F` and `PSG_V`, so that `PSGVOL` can play the voice's note again. Time notes with `SLEEP`: a `FOR` loop, as in some of the X16's own examples, runs at the interpreter's speed, not BASIC's. The X16's other statements are not translated.

`PSGPLAY`'s and `PSGCHORD`'s string is the X16's music language: notes `A` to `G`, each with `+` or `-`, a length and up to two dots, `R` for a rest, and `O` (octave 0 to 7), `>`, `<`, `L` (length and dots), `T` (tempo, 1 to 255 quarter notes a minute), `S` (spacing, 0 to 7: a note sounds for (8 - S) / 8 of its length), `V` (volume, 0 to 63), `I` (waveform, as `PSGWAV`) and `P` (panning, as `PSGPAN`). The tempo, octave, length and spacing carry over from one statement to the next, `PSGPLAY` or `PSGCHORD`, and `PSGINIT` resets them to `T120 O4 L4 S1`. `K` and unknown characters are ignored, as on the X16. The string must be in quotes, because there are no string variables. `cmbasic` checks it and turns it into data cells, one a token, and `play.cmn` plays them. In a chord, lengths and settings other than the octave, volume and waveform make no difference to the notes, but they still carry over, and `V`, `I` and `P` apply to the voice of the next note. In `PSGPLAY`, each note's end is counted from the start of the string in S9's sixtieths, keeping fractions, so the notes keep time while other jobs run between them. A sharp B or a flat C beyond octaves 0 to 7 is silent. Off the X16 the notes are checked but not heard, and the clock is simulated.

Two extensions, not in BASIC V2, reach [Sharing](#sharing) between jobs:

| Extension | Translates to |
|---|---|
| `SHARE "TAG"[,value,...]` | `S1 SHR`: leaves up to 10 values under the tag |
| `FETCH "TAG"[,var,...]` | `S0 SHR`: reads them back. `ST` is 0 if they were read and 64 if the tag isn't there yet (V2's end-of-file status), and the variables are then unchanged. Fetching a different number of values than were shared stops the job with `?FETCH MISMATCH ERROR`. `ST` can be read, not assigned. |

`demo/` holds two demos of two BASIC jobs each, sharing values this way: primes found and reported, and scales played while ovals are drawn. Its README says how to try them on an X16. `make demo` builds and runs them.

Not translated, by design: string variables and string functions (strings are read-only), and `PEEK`, `POKE`, `SYS`, `USR` and `WAIT`, which reach memory outside the data cells. Anything else that isn't listed is an error too, so a translation is never partial.

Numbers are COMMON's: three decimal places and ±2147483.647, where BASIC V2 has floating point. A literal that loses digits gets a warning (`3.14159 rounds to 3.142`). Division by zero and overflow are run-time errors, as they are in BASIC.

In `tests/`, a `.bas` file is translated, compiled and run, with directives in `REM` statements. `#TranslateError text` expects translation to fail, and `#Warning text` names a warning `cmbasic` must give. A test with no `#Warning` must translate without warnings.

## Byte-code file (`.cbc`)

Each value is 16 bits, little-endian:

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | magic `C` `M` `N` `0x02` |
| 4 | 2 | code length |
| 6 | 2 | entry point (offset into code) |
| 8 | 2 | preset data cells |
| 10 | 2 | reserved (zeroed) data cells |
| 12 | 2 | string pool length |
| 14 | 2 | zero |
| 16 | | code, preset cells (4 bytes each, little-endian), string pool |

The loader checks that the sizes match the file and that the string pool ends with NUL. At run time, every code fetch, data index, string offset, register and stack access is bounds-checked.

## Layout

* `src/number.[ch]`: fixed-decimal arithmetic, parsing and formatting (shared)
* `src/opcodes.h`: encodings, flags and the file format (shared)
* `src/cmnc.c`: the compiler
* `src/cmbasic.c`: the BASIC V2 translator (host only)
* `src/vm.[ch]`: the interpreter core, with no I/O
* `src/system.c`: the system functions, also linked into `cmnc` for checking strings
* `src/job.[ch]`: a block of memory for each job, a bank of extended memory on the X16
* `src/cmn.c`: the hosted interpreter (loading jobs, taking turns, tracing)
* `lib/`: math functions, and the X16 BASIC's sound and drawing statements, written in COMMON, for `INC`
* `tests/`: test programs, `run.sh`, `number_check.c`, a host-only check against 64-bit arithmetic, and `number6502.c`, which checks `number.c` as compiled by cc65 against cases `number_check -w` writes
