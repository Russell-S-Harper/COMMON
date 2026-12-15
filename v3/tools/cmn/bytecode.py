"""The byte code format: instruction encodings, the .cbc header and job limits.

This mirrors v2's src/opcodes.h, which the C interpreter shares; change
both together.

    SET r v     1r dd cc bb aa   Rr <- aabbccdd
    LDD r i     2r ii ii         Rr <- D[i]
    SVD r i     3r ii ii         D[i] <- Rr
    PSH r       4r               push Rr
    POP r       5r               pop Rr
    EXC r       6r               exchange Rr with the top of the stack
    INR r       7r               Rr <- Rr + 1
    DCR r       8r               Rr <- Rr - 1
    TST r       9r               F <- Rr <=> 0
    ADD r p q   ar pq            Rr <- Rp + Rq
    SUB r p q   br pq            Rr <- Rp - Rq
    MUL r p q   cr pq            Rr <- Rp * Rq
    DIV r p q   dr pq            Rr <- Rp / Rq
    MOD r p q   er pq            Rr <- Rp % Rq
    EXT z s     fz ss ss         call system function z with string s
    ESC         00               stop
    RTN         01               return from subroutine
    BRS..BRU    02-0b oo oo      branches, relative to the next instruction
    CPR p q     0c pq            Rp <- Rq
    LDI p q     0d pq            Rp <- D[int(Rq)]
    SVI p q     0e pq            D[int(Rp)] <- Rq
    CMR p q     0f pq            F <- Rp <=> Rq

Header, 16-bit values little-endian: magic 'CMN' and a version byte, code
length, entry point, preset cells, reserved cells, string pool length, and
two zero bytes. Then the code, the preset cells (4 bytes each) and the
string pool, every string NUL terminated.
"""

# Instruction forms: how the operands are encoded
NONE, BRANCH, PQ, SET, RD, R, RPQ, EXT = range(8)

ARGUMENTS = {NONE: 0, BRANCH: 1, PQ: 2, SET: 2, RD: 2, R: 1, RPQ: 3, EXT: 2}

MNEMONICS = {
    'ESC': (0x00, NONE), 'RTN': (0x01, NONE),
    'BRS': (0x02, BRANCH), 'BRI': (0x03, BRANCH), 'BRE': (0x04, BRANCH),
    'BRG': (0x05, BRANCH), 'BRL': (0x06, BRANCH), 'BRZ': (0x07, BRANCH),
    'BRP': (0x08, BRANCH), 'BRN': (0x09, BRANCH), 'BRO': (0x0a, BRANCH),
    'BRU': (0x0b, BRANCH),
    'CPR': (0x0c, PQ), 'LDI': (0x0d, PQ), 'SVI': (0x0e, PQ), 'CMR': (0x0f, PQ),
    'SET': (0x10, SET), 'LDD': (0x20, RD), 'SVD': (0x30, RD),
    'PSH': (0x40, R), 'POP': (0x50, R), 'EXC': (0x60, R),
    'INR': (0x70, R), 'DCR': (0x80, R), 'TST': (0x90, R),
    'ADD': (0xa0, RPQ), 'SUB': (0xb0, RPQ), 'MUL': (0xc0, RPQ),
    'DIV': (0xd0, RPQ), 'MOD': (0xe0, RPQ),
    'EXT': (0xf0, EXT),
}

REGISTERS = 10

# System function slots S0-S15. Slots without a function are None; a
# function may give a checker, called with the string, that returns an
# error message or None. S10-S15 are kept in reserve.
FUNCTIONS = 16
SYSTEM = {0: 'input', 1: 'output', 2: 'math', 3: 'data', 4: 'graphics',
          5: 'sound', 9: 'control'}

ESCAPE = 0x1b       # introduces a register reference in a function's string

HEADER = 16
MAGIC = b'CMN'
VERSION = 0x02

MAX_SIZE = 0xFFFF   # code, cells and string pool are each addressed in 16 bits

# Jobs: each program runs in a block of BANK bytes, the first JOB_RESERVE
# of them the interpreter's state; image and cells must fit in the rest
BANK = 8192
JOB_RESERVE = 1536
JOB_SPACE = BANK - JOB_RESERVE


def job_bytes(size, cells):
    """Bytes a job needs: its image, rounded up to 4, then its cells."""
    return (size + 3) // 4 * 4 + 4 * cells


def header(code_length, entry, preset, reserved, pool_length):
    words = (code_length, entry, preset, reserved, pool_length, 0)
    return MAGIC + bytes([VERSION]) + b''.join(w.to_bytes(2, 'little') for w in words)
