# COMMON

Advances some ideas using Steve Wozniak’s 6502 SWEET16 interpreted byte-code language as inspiration. While the goal of SWEET16 was brevity, the goal of COMMON is functionality. The intent is to make a platform suitable for many commercial, scientific, and engineering applications. My inspiration was a [Vintage Verification](https://sgs.princeton.edu/the-lab/vintage-verification) project where “Hardware from a distant past … can provide more trust for essential verification technologies.”

COMMON v2 is currently running on the [Commander X16](https://www.commanderx16.com/): ordinary BASIC programs are translated to COMMON byte code and run **side by side, with preemptive time-slicing in the spirit of the Commodore Amiga**, each in its own 8K bank of memory.

- native type is fixed decimal: ±2147483.647, with exactly three decimal places
- arithmetic operations add, subtract, multiply, divide, and modulus, with inherent overflow/underflow detection
- all control branching is 16-bit relative, so byte code is fully relocatable
- every program runs as a job in its own 8K bank, and jobs can’t see each other’s memory: they share only a small tagged area
- system functions for input, output, logging, math, data, devices and sharing; strings are read-only, and there are no user functions, by design
- a translator from Commodore BASIC V2 source to COMMON source
- written in portable C with nothing wider than 32 bits, built for the X16 with cc65

## Why fixed decimal and not integer or floating point

- commercial, scientific, and engineering applications need fractional values
- `cc65` [doesn’t have native floating point](https://github.com/mrdudz/cc65/blob/fptest/Floating-point.md) and likely won’t have it for a long time, if ever
- [FLT](https://github.com/Russell-S-Harper/FLT) could work here, but it’s a bit of “overkill” for this purpose
- we could “patch in” the native floating point routines using direct function calls in the ROM, but at five bytes per value we lose the ability to return them as-is in functions and lose portability
- the fixed decimal we’re using is entirely compatible with 32-bit values and straightforward mathematical operations; multiplication and division take a bit more care, but overall it’s faster than true floating point and a solid compromise

## Try it

The demo runs two BASIC programs at once: one finds the primes up to 200, and the other reports on its progress while it runs. Copy `CMN.PRG`, `PRIMES.CBC` and `WATCH.CBC` from the [latest release](https://github.com/Russell-S-Harper/COMMON/releases) to the SD card, then:

    LOAD "CMN.PRG"
    RUN:REM PRIMES.CBC WATCH.CBC

It takes about 10 seconds. See [`v2/demo/`](v2/demo/README.md) for what you’ll see and how it works, and [`v2/README.md`](v2/README.md) for the language, the BASIC translator and building from source.

So far it has been tested in the X16 emulator. Reports from real hardware are welcome!

## v2

A rewrite in portable C that fixes the issues in v1:

- numbers are true fixed decimal: the 32-bit integer 32889 represents 32.889
- a compiler (`cmnc`) and an interpreter (`cmn`) in C, for Linux and the Commander X16
- system functions with a string interface, like `EXT(S1, 'CON Total: \e,.2D0\n')`
- jobs in banked memory, time-sliced, sharing values through golden RAM
- `cmbasic`, which translates BASIC V2 to COMMON source, a line at a time, so a translation can be checked against the original

Coming next: graphics and sound.

## v1

This was a first attempt done using 6502 assembler. I admit these mistakes:

- using base two for the representation, even though 10 bits are close to 1000 for the decimal portion, using true decimal would be better
- concentrating on 6502, even though I enjoyed the mental exercise of coding in 6502 assembler and using `re2c`, `flex` & `bison`, I should have written it in C to be portable to other platforms
- by focusing on 6502 assembler, some things are very difficult, like creating the system functions, or increasing the size of the stack
- trying to pretend to build an entire system from scratch!

v1 is kept in `v1/` for reference.
