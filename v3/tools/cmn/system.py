"""The system operations, streams and results: one table for both sides.

The assembler encodes SYS from it, and tools/sys2h writes the C header
the interpreter is built with, so the two can't disagree.

SYS(NAME, operands...) is encoded as F0, the operation's number, then its
operands by kind, in the order the form gives them within each kind:

    r   a register R0-R9, two to a byte, the first in the high nibble (an
        odd count leaves the last low nibble 0)
    n   a whole number 0-255 known when compiling, such as a stream, a byte
    s   a string, as a 16-bit offset into the string pool

so SYS(PUT, R1, R2) is F0 04 12, and SYS(PUTS, CON, 'Hi') is F0 05 00 ss ss.
Every operation leaves the flags as they were unless its entry says so.
"""

# Streams, which SYS operations and library routines read and write bytes
# on. Their names are constants every program can use.
STREAMS = [
    ('CON', 'the console'),
    ('DAT', 'the data file, read only'),
    ('LOG', 'the log file, an entry at a time'),
    ('ERR', "the error output: a job's ABORT message"),
    ('VIA2', 'the X16 VIA2 expansion, a message at a time'),
    ('GFX', 'text on the graphics screen, at GPOS'),
]

# name, operand kinds, what it does
OPERATIONS = [
    ('YIELD', '', "end the job's turn"),
    ('ABORT', '', "stop the job; its message is what it has written to ERR"),
    ('TICKS', 'r', 'Rr <- the clock, in sixtieths, 0 to 65535 then 0'),
    ('GET', 'rr', 'Rr <- the next byte of stream Rs; U at the end of input, or for VIA2 when none has '
                  'arrived; O and U cleared otherwise. Each job reads DAT with its own handle, from the '
                  "file's beginning, until its END DAT or its end, which close it; up to 4 jobs read "
                  "at once, and while 4 others are reading, a job's GET on DAT sets O and leaves Rr "
                  "alone: try again later"),
    ('PUT', 'rr', 'byte int(Rb), 0-255, to stream Rs'),
    ('PUTS', 'ns', 'the text to stream n'),
    ('END', 'n', "end stream n's record: a log entry or a VIA2 message is written whole; the "
                 "console's line is shown; for DAT, the job's reading of the data file ends, and its next GET starts again at "
                 "the beginning"),
    ('COLUMN', 'r', "Rr <- the console's column"),
    ('DIGITS', 'rr', "push the decimal digits of int(abs(Rv) * 1000) onto the register stack as "
     "character codes, the lowest first, at least one; Rr <- how many"),
    ('SQRT', 'rr', 'Rr <- sqrt(Ra), rounded to nearest; O and the invalid value if Ra < 0, else O and '
                   'U cleared'),
    ('RND', 'rr', "Rr <- a pseudo-random number from 0 to .999, as BASIC's RND(Ra)"),
    ('SHRGET', 'rr', 'Rr <- shared slot int(Ri), 0-254; U if it was never written, else O and U '
                     'cleared'),
    ('SHRPUT', 'rr', 'shared slot int(Ri), 0-254, <- Rv'),
    ('SCREEN', 'r', '1: the graphics screen, cleared to white; 0: back to text'),
    ('PSET', 'rrr', 'pixel x, y in colour c'),
    ('LINE', 'rrrrr', 'a line from x1, y1 to x2, y2 in colour c'),
    ('FRAME', 'rrrrr', "a rectangle's outline, two opposite corners, colour c"),
    ('RECT', 'rrrrr', 'a filled rectangle, two opposite corners, colour c'),
    ('PALETTE', 'rrrr', 'palette entry i <- red, green, blue, 0-15 each'),
    ('GPOS', 'rrr', "where the job's GFX text goes: x, y (the baseline) and colour c"),
    ('TONE', 'rrr', "voice v's waveform w (0-3) and pulse width p (0-63)"),
    ('PLAY', 'rrrr', 'voice v plays f Hz at volume l for d seconds (0: until the next PLAY)'),
    ('BUSY', 'rr', "Rr <- 1 while voice Rv's timed note plays, else 0"),
    ('PAN', 'rr', "voice v's sides from its next PLAY: 1 left, 2 right, 3 both, 0 neither"),
    ('KEY', 'r', "Rr <- the code of a key pressed, without waiting, as the X16's GETIN gives it; U and "
                 "Rr unchanged if none is waiting, else O and U cleared. Elsewhere the next byte of "
                 "the console's input, U at its end"),
    ('JOB', 'r', "Rr <- the job's number: 1 for the first job named when cmn starts, 2 for the next, "
                 "and so on. Log entries carry it after their timestamp"),
]

# The results of loading and running: status codes, with their messages.
# CMN_CONTINUE, CMN_HALT, CMN_ABORT and CMN_YIELD aren't errors.
RESULTS = [
    ('CONTINUE', 'continue'),
    ('HALT', 'halt'),
    ('E_BAD_FILE', 'bad bytecode file'),
    ('E_NO_MEMORY', 'out of memory'),
    ('E_PC_RANGE', 'program counter out of range'),
    ('E_BAD_INSTRUCTION', 'bad instruction'),
    ('E_BAD_REGISTER', 'bad register'),
    ('E_STACK_OVERFLOW', 'register stack overflow'),
    ('E_STACK_UNDERFLOW', 'register stack underflow'),
    ('E_CALL_OVERFLOW', 'subroutine nesting too deep'),
    ('E_CALL_UNDERFLOW', 'return without subroutine'),
    ('E_DIVIDE_BY_ZERO', 'division by zero'),
    ('E_INVALID_OPERAND', 'invalid operand (after overflow)'),
    ('E_DATA_RANGE', 'data index out of range'),
    ('E_STRING_RANGE', 'string offset out of range'),
    ('E_BAD_OPERATION', 'unknown system operation'),
    ('E_IO', 'input/output error'),
    ('ABORT', 'abort'),
    ('E_DATA_FILE', 'cannot open data file'),
    ('E_LOG_FILE', 'cannot open log file'),
    ('E_NO_DEVICE', 'device not available'),
    ('E_BAD_STREAM', 'stream not usable here'),
    ('E_RECORD_LONG', 'record too long'),
    ('E_RECORD_OPEN', 'another stream\'s record is not ended'),
    ('YIELD', 'yield'),
    ('E_TOO_LARGE', 'program too large for a job'),
    ('E_RANGE', 'argument out of range'),
    ('E_NO_SCREEN', 'graphics screen not on'),
]

NUMBERS = {name: n for n, (name, _, _) in enumerate(OPERATIONS)}
FORMS = {name: form for name, form, _ in OPERATIONS}
STREAM_NUMBERS = {name: n for n, (name, _) in enumerate(STREAMS)}


def encode(registers, numbers, strings):
    """The operand bytes after F0 and the operation's number."""
    out = bytearray()
    for i in range(0, len(registers), 2):
        low = registers[i + 1] if i + 1 < len(registers) else 0
        out.append(registers[i] * 16 + low)
    out += bytes(numbers)
    for s in strings:
        out += s.to_bytes(2, 'little')
    return bytes(out)


def c_header():
    """The C header the interpreter is built with."""
    lines = ['/* Written by tools/sys2h from tools/cmn/system.py: don\'t edit. */',
             '#ifndef SYSTEM_TABLE_H', '#define SYSTEM_TABLE_H', '']
    lines.append('/* Results of loading and running */')
    for n, (name, _) in enumerate(RESULTS):
        lines.append(f'#define CMN_{name}\t{n}')
    lines.append(f'#define CMN_RESULTS\t{len(RESULTS)}')
    lines.append('')
    lines.append('/* System operations, for SYS */')
    for n, (name, form, what) in enumerate(OPERATIONS):
        lines.append(f'#define SYS_{name}\t{n}\t/* {form or "-"}: {what.replace("*/", "* /")} */')
    lines.append(f'#define SYS_OPERATIONS\t{len(OPERATIONS)}')
    lines.append('')
    lines.append('/* Streams */')
    for n, (name, what) in enumerate(STREAMS):
        lines.append(f'#define STREAM_{name}\t{n}\t/* {what} */')
    lines.append(f'#define STREAMS\t{len(STREAMS)}')
    lines.append('')
    lines.append('/* Each operation\'s operands: registers, numbers and strings, as')
    lines.append('   SYS_FORM(registers, numbers, strings), three bits, two and one */')
    lines.append('#define SYS_FORM(r, n, s)\t((r) | (n) << 3 | (s) << 5)')
    lines.append('#define SYS_FORM_REGISTERS(f)\t((f) & 7)')
    lines.append('#define SYS_FORM_NUMBERS(f)\t((f) >> 3 & 3)')
    lines.append('#define SYS_FORM_STRINGS(f)\t((f) >> 5 & 1)')
    lines.append('#define SYS_FORMS { \\')
    for name, form, _ in OPERATIONS:
        lines.append(f'\tSYS_FORM({form.count("r")}, {form.count("n")}, {form.count("s")}), \\')
    lines.append('}')
    lines.append('')
    lines.append('/* Messages for the results */')
    lines.append('#define CMN_MESSAGES { \\')
    for _, message in RESULTS:
        lines.append(f'\t"{message}", \\')
    lines.append('}')
    lines.append('')
    lines.append('#endif /* SYSTEM_TABLE_H */')
    return '\n'.join(lines) + '\n'


for _, form, _ in OPERATIONS:
    assert form.count('r') <= 7 and form.count('n') <= 3 and form.count('s') <= 1
