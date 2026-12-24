# COMMON

Advances some ideas using Steve Wozniak’s 6502 SWEET16 interpreted bytecode language as inspiration. While the goal of SWEET16 was brevity, the goal of COMMON is functionality. The intent is to make a platform suitable for many commercial, scientific, and engineering applications. My inspiration was a [Vintage Verification](https://sgs.princeton.edu/the-lab/vintage-verification) project where “Hardware from a distant past … can provide more trust for essential verification technologies.”

COMMON v3 is the current version, running on the [Commander X16](https://www.commanderx16.com/): ordinary BASIC programs are translated to COMMON bytecode and run **side by side, with preemptive time-slicing in the spirit of the Commodore Amiga**, each in its own 8K bank of memory.

- native type is fixed decimal: ±2147483.647, with exactly three decimal places
- arithmetic operations add, subtract, multiply, divide, and modulus, with inherent overflow/underflow detection
- all control branching is 16-bit relative, so bytecode is fully relocatable
- every program runs as a job in its own 8K bank, and jobs can’t see each other’s memory: they share only a small area of numbered slots
- a thin interpreter in portable C, with nothing wider than 32 bits, built for the X16 with cc65: its system operations are primitives for streams, graphics, PSG sound, the clock and the shared slots
- one library of routines in COMMON assembly for everything else, from number output and input to the math functions and X16 BASIC’s sound and graphics statements; a program carries only the routines it uses
- tools in Python: an assembler from COMMON assembly to bytecode, and a translator from Commodore BASIC V2, with the X16’s sound and graphics statements, to COMMON assembly
- files the BASIC V2 way: `OPEN 1,8`, then `PRINT#1` writes a timestamped log and `INPUT#1` reads a data file, both on device 8; the person running the program chooses the files, so a program can’t name one, and up to four jobs read the data file at once, each from its beginning; `,` in `PRINT#` writes a tab, and `CHR$(7)` rings a short chime
- `GET K` reads a key without waiting, giving its code or 0, so a job can wait for a key while the others keep running
- strings are read-only, and there are no user functions, by design

## Why fixed decimal and not integer or floating point

- commercial, scientific, and engineering applications need fractional values
- `cc65` [doesn’t have native floating point](https://github.com/mrdudz/cc65/blob/fptest/Floating-point.md) and likely won’t have it for a long time, if ever
- [FLT](https://github.com/Russell-S-Harper/FLT) could work here, but it’s a bit of “overkill” for this purpose
- we could “patch in” the native floating point routines using direct function calls in the ROM, but at five bytes per value we lose the ability to return them as-is in functions and lose portability
- the fixed decimal we’re using is entirely compatible with 32-bit values and straightforward mathematical operations; multiplication and division take a bit more care, but overall it’s faster than true floating point and a solid compromise

## Try it

The demo runs two BASIC programs at once: one finds the primes up to 200, and the other reports on its progress while it runs. Copy `CMN.PRG`, `PRIMES.CBC` and `WATCH.CBC` from the [latest release](https://github.com/Russell-S-Harper/COMMON/releases) to the SD card (or build them in `v3/` with `make cx16 demo`), then:

    LOAD "CMN.PRG"
    RUN:REM PRIMES.CBC WATCH.CBC

It takes about 10 seconds. The jobs may be listed in any order: every run starts with the shared values clear. To keep the values an earlier run left instead, for a program that carries on where it left off, put `-R` (resume) before the jobs, as in `RUN:REM -R PRIMES.CBC WATCH.CBC`.

See [`v3/demo/`](v3/demo/README.md) for what you’ll see, another demo with sound and graphics, and how they work, and [`v3/README.md`](v3/README.md) for the language, the library, the BASIC translator and building from source.

It has been tested in the emulator, and v3.0.1 on a real Commander X16. v3.0.2 added the file statements in the translator, and its interpreter differed from v3.0.1’s only in the text of one error message. v3.0.3 added `GET`, using the KERNAL’s `GETIN`, v3.0.4 lets one job at a time read the data file, so jobs can’t split its lines between them, v3.0.5 adds `JN`, the job’s number, also shown in every log entry, and fixes writing to an existing log and reading the data file again, v3.0.6 lets up to four jobs read the data file at once, writes a tab for a `,` in `PRINT#` and rings a chime for `CHR$(7)`, and the latest release, v3.0.7, lets timed notes, the chime included, finish when a run ends. These have been tested in the emulator but not yet on real hardware.

## v3

A rework of v2 that keeps its numbers, BASIC, graphics, sound and tests, and fixes its main problem: v2 put too much into the C interpreter and ran out of memory on the X16. v3 keeps the interpreter to primitives and moves the rest into the library, written in COMMON assembly, so the interpreter is a third smaller, with its error messages built in and about 12 KB of memory to spare. The tools moved from C to Python. Since v3.0.2, BASIC programs can also write a log and read a data file with `OPEN`, `PRINT#` and `INPUT#`, and since v3.0.3, `GET` reads a key without waiting.

## v2

A rewrite in portable C that fixes the issues in v1, frozen for reference in `v2/`:

- numbers are true fixed decimal: the 32-bit integer 32889 represents 32.889
- a compiler (`cmnc`) and an interpreter (`cmn`) in C, for Linux and the Commander X16
- system functions with a string interface, like `EXT(S1, 'CON Total: \e,.2D0\n')`
- jobs in banked memory, time-sliced, sharing values through golden RAM
- `cmbasic`, which translates BASIC V2 to COMMON source, a line at a time, so a translation can be checked against the original
- graphics and PSG sound

## v1

This was a first attempt done using 6502 assembly. I admit these mistakes:

- using base two for the representation, even though 10 bits are close to 1000 for the decimal portion, using true decimal would be better
- concentrating on 6502, even though I enjoyed the mental exercise of coding in 6502 assembly and using `re2c`, `flex` & `bison`, I should have written it in C to be portable to other platforms
- by focusing on 6502 assembly, some things are very difficult, like creating the system functions, or increasing the size of the stack
- trying to pretend to build an entire system from scratch!

v1 is kept in `v1/` for reference.
