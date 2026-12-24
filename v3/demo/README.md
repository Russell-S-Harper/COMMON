# COMMON demos: BASIC jobs side by side

There are three demos of BASIC programs that run **at the same time** on the Commander X16, each as a job in its own 8K bank of extended memory. The interpreter gives each job a turn of 64 instructions, then switches to the next: preemptive time-slicing in the spirit of the Commodore Amiga. Neither program has to cooperate.

The BASIC is translated to COMMON bytecode, a small interpreted instruction set in the style of Wozniak's SWEET16, with numbers in fixed decimal (three places).

## Primes: two jobs sharing values

* `primes.bas` finds the primes up to 200. Each time it finds one, it shares the count so far and the latest prime under the tag `PRIMES`.
* `watch.bas` keeps reading those values while `primes` runs, and reports every five primes.

The two jobs can't see each other's memory. The only thing they share is a small area of numbered slots (golden RAM, `$0400`–`$07FF`), through two extensions to BASIC V2. The translator turns a tag into slot numbers with a hash, so the programs only need to agree on the tag:

    SHARE "PRIMES",N,Q,0       leave three values under the tag PRIMES
    FETCH "PRIMES",N,P,F       read them back; ST is 0 if they were there, 64 if not yet

### What you'll see

    PRIMES: STARTED
    WATCH: STARTED
    WATCH: SO FAR 5 PRIMES, LATEST 11
    WATCH: SO FAR 10 PRIMES, LATEST 29
    ...
    WATCH: SO FAR 45 PRIMES, LATEST 197
    PRIMES: DONE, FOUND 46 PRIMES UP TO 199
    WATCH: PRIMES IS DONE, IT FOUND 46

It takes about 10 seconds on an X16 at 8 MHz. For a longer show, raise the limit on line 60 of `primes.bas`: primes up to 500 take about 30 seconds.

## Scales and ovals: sound and graphics

* `scales.bas` plays the chromatic scale around middle C, C, C♯/D♭, D, … B, with A at 440 Hz, three times: on the left, on the right, then on both. On the way up, each frequency is worked out from A as 440 × 2^((n − 9) / 12) and played with `PSGFREQ`; on the way down, a `PSGPLAY` string plays the notes. It ends with a C major chord from `PSGCHORD`, then shares 1 under the tag `SCALES`.
* `ovals.bas` turns on the graphics screen and draws ovals and rings, filled and outlined, of random sizes, places and colours, until it reads that 1.

The text stays on top of the graphics. It takes about 25 seconds:

    SCALES: LEFT, FROM A = 440 HZ
     262  277  294  311  330  349
     370  392  415  440  466  494
    SCALES: RIGHT
    SCALES: BOTH
    SCALES: A CHORD
    SCALES: DONE
    OVALS: DREW ... SHAPES          (how many depends on the timing)

The frequencies print in whole hertz. With three decimal places, 2^(−9/12) is .595 rather than .5946, so 440 times it is a fifth of a hertz out, about a hundredth of a semitone: too little to hear.

## Read: one program as two jobs, reading a file together

`read.bas` reads pairs of numbers from the data file, `common.dat`, and logs each pair's area to `common.log`. Run it twice at once:

    RUN:REM READ.CBC READ.CBC

Each job reads the whole data file, from its start and at its own pace, so neither has to know about the other. Up to four jobs read it at once, and a fifth waits until one of them `CLOSE`s it. `JN` is each job's number, and each log entry carries it after its timestamp:

    READ 1 STARTED
    READ 2 STARTED
    READ 1 AREA 2.621
    READ 2 AREA 2.621
    ...
    READ 1 DONE
    READ 2 DONE

and in the log, `2026-12-22T09:15:02 (2) AREA 2.621` and so on. `demo/common.dat` holds the five pairs it reads: copy it to the SD card too.

## Running them on an X16

You need `CMN.PRG` (the interpreter) and the demo's `.CBC` files, from the [latest release](https://github.com/Russell-S-Harper/COMMON/releases), v3.0.7, or built as below. v3.0.1 was confirmed working on a real Commander X16, and v3.0.2's interpreter differed from it only in the text of one error message. v3.0.3 added `GET`, v3.0.4 lets one job at a time read the data file, v3.0.5 adds `JN` and fixes writing to an existing log and reading the data file again, v3.0.6 lets up to four jobs read the data file at once and adds tabs in `PRINT#` and the bell, and v3.0.7 lets timed notes finish when a run ends; these haven't yet been tried on real hardware. Copy them to the SD card, then:

    LOAD "CMN.PRG"
    RUN:REM PRIMES.CBC WATCH.CBC

or, for the other demo:

    LOAD "CMN.PRG"
    RUN:REM SCALES.CBC OVALS.CBC

The jobs may be listed in any order, since every run starts with the shared values clear. Load `CMN.PRG` again before each run. The graphics stay on the screen when the demo ends: type `SCREEN 0` to go back to text.

To keep the shared values from the run before instead, put `-R` (resume) before the jobs:

    RUN:REM -R PRIMES.CBC WATCH.CBC

The demos don't need it, since `PRIMES` and `SCALES` share fresh values as soon as they start. It's for programs that carry on where an earlier run left off: a prime search, say, that fetches the last prime it found and goes on from there. The values are kept if golden RAM holds them, and start clear otherwise, as after power on. Golden RAM keeps them through a reset, but any program may have changed them in between, so a program that resumes should check what it fetches.

## Building it

On Linux, from `v3/`:

    make demo        # translates and compiles into bin/, then runs the demos here (without sound or graphics)
    make cx16        # bin/CMN.PRG (needs cc65)

`make demo` writes `bin/PRIMES.CBC`, `bin/WATCH.CBC`, `bin/SCALES.CBC`, `bin/OVALS.CBC`, `bin/KEYS.CBC` and `bin/READ.CBC`, and the translated COMMON assembly in `bin/primes.cas` and so on, where each BASIC line is followed by the code it became. Step by step:

    tools/bas2cas demo/primes.bas                 # BASIC to COMMON assembly: demo/primes.cas
    tools/cas2cbc -o PRIMES.CBC demo/primes.cas   # to bytecode, with the library routines it uses
    bin/cmn PRIMES.CBC WATCH.CBC

## Try changing it

* Change `200` on line 60 of `primes.bas`, or `5` on lines 60 and 70 of `watch.bas`.
* Add a third job that also reads `PRIMES`.
* Keep a record of the primes in a file: add `35 OPEN 1,8` and `115 PRINT#1,"PRIME";Q` to `primes.bas`, and each prime becomes a timestamped entry in `common.log` on the SD card.
* Change the tempo or the notes in `scales.bas`'s `PSGPLAY` string, or `PSGWAV` the voice to a triangle (`PSGWAV 0,128`).
* Draw something else in `ovals.bas`: `LINE`, `FRAME`, `RECT` and `PSET` are there too.
* The translator supports numeric BASIC V2: variables, integer variables and arrays, `DEF FN`, `PRINT` with `,` and `TAB(`, `INPUT`, `GET` (a key's code, or 0, without waiting), `IF`, `GOTO`, `GOSUB`, `ON`, `FOR`/`NEXT`, `READ`/`DATA`, files with `OPEN`, `PRINT#`, `INPUT#` and `CLOSE` (the log and the data file on device 8, which up to four jobs read at once; `,` in `PRINT#` writes a tab), `CHR$(7)` for a short chime, `SQR INT ABS SGN RND`, `SIN COS TAN ATN EXP LOG` and `^`, and the X16's graphics and PSG sound statements. By design it rejects string variables and `PEEK`, `POKE`, `SYS`, `USR` and `WAIT`, which reach outside a job's memory. Anything unsupported is an error with its line number.
