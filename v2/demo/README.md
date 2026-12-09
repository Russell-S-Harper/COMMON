# COMMON demo: two BASIC jobs sharing values

Two ordinary-looking BASIC programs run **at the same time** on the Commander X16, each as a job in its own 8K bank of extended memory. The interpreter gives each job a turn of 64 instructions, then switches to the next: preemptive time-slicing in the spirit of the Commodore Amiga. Neither program has to cooperate.

* `primes.bas` finds the primes up to 200. Each time it finds one, it shares the count so far and the latest prime under the tag `PRIMES`.
* `watch.bas` keeps reading those values while `primes` runs, and reports every five primes.

The two jobs can't see each other's memory. The only thing they share is a small tagged area (golden RAM, `$0400`–`$07FF`), through two extensions to BASIC V2:

    SHARE "PRIMES",N,Q,0       leave three values under the tag PRIMES
    FETCH "PRIMES",N,P,F       read them back; ST is 0 if they were there, 64 if not yet

The BASIC is translated to COMMON byte code, a small interpreted instruction set in the style of Wozniak's SWEET16, with numbers in fixed decimal (three places).

## What you'll see

    PRIMES: STARTED
    WATCH: STARTED
    WATCH: SO FAR 5 PRIMES, LATEST 11
    WATCH: SO FAR 10 PRIMES, LATEST 29
    ...
    WATCH: SO FAR 45 PRIMES, LATEST 197
    PRIMES: DONE, FOUND 46 PRIMES UP TO 199
    WATCH: PRIMES IS DONE, IT FOUND 46

It takes about 10 seconds on an X16 at 8 MHz. For a longer show, raise the limit on line 60 of `primes.bas`: primes up to 500 take about 30 seconds.

## Running it on an X16

You need `CMN.PRG` (the interpreter), `PRIMES.CBC` and `WATCH.CBC`. Copy all three to the SD card, then:

    LOAD "CMN.PRG"
    RUN:REM PRIMES.CBC WATCH.CBC

List `PRIMES.CBC` first: it resets the shared values, which stay in golden RAM from one run to the next. Load `CMN.PRG` again before each run.

## Building it

On Linux, from `v2/`:

    make demo        # translates and compiles into bin/, then runs both jobs here
    make cx16        # bin/CMN.PRG (needs cc65)

`make demo` writes `bin/PRIMES.CBC` and `bin/WATCH.CBC`, and the translated COMMON source in `bin/primes.cmn` and `bin/watch.cmn`, where each BASIC line is followed by the code it became. Step by step:

    bin/cmbasic demo/primes.bas         # BASIC to COMMON source: demo/primes.cmn
    bin/cmnc -o PRIMES.CBC demo/primes.cmn
    bin/cmn PRIMES.CBC WATCH.CBC

## Try changing it

* Change `200` on line 60 of `primes.bas`, or `5` on lines 60 and 70 of `watch.bas`.
* Add a third job that also reads `PRIMES`.
* The translator supports numeric BASIC: variables and arrays, `PRINT`, `INPUT`, `IF`, `GOTO`, `GOSUB`, `ON`, `FOR`/`NEXT`, `READ`/`DATA`, and `SQR INT ABS SGN`. By design it rejects string variables and `PEEK`, `POKE`, `SYS`, `USR` and `WAIT`, which reach outside a job's memory. `RND` and trigonometry aren't there yet, and neither are `PRINT` with `,` or `AND`/`OR` on plain numbers. Anything unsupported is an error with its line number.

Coming next: graphics and sound.
