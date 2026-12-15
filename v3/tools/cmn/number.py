"""COMMON numbers: fixed decimal, a signed 32-bit integer holding value x 1000.

The tools evaluate constant expressions with the interpreter's own
arithmetic, so a constant gives exactly what the same calculation would at
run time. Python's integers are unbounded, so the results are computed
exactly and then checked against the 32-bit range, which gives the same
results as the interpreter's 16- and 32-bit pieces.
"""

SCALE = 1000
MAX = 2147483647
INVALID = -MAX - 1

OK = 0
OVERFLOW = 1      # result too large
UNDERFLOW = 2     # nonzero operands gave a zero result
DIVZERO = 3       # division or modulus by zero
SYNTAX = 4        # parsing: not a valid literal
PRECISION = 5     # parsing: too many fraction digits for the base


def _round_even(q, twice_rem, d):
    """Round q up if the remainder is over half, or exactly half and q is odd."""
    if twice_rem > d or (twice_rem == d and q & 1):
        q += 1
    return q


def _finish(q, negative):
    """Apply the sign and check the range; operands were nonzero."""
    if q > MAX:
        return OVERFLOW, INVALID
    if not q:
        return UNDERFLOW, 0
    return OK, -q if negative else q


def add(a, b):
    r = a + b
    if not -MAX <= r <= MAX:
        return OVERFLOW, INVALID
    return OK, r


def sub(a, b):
    r = a - b
    if not -MAX <= r <= MAX:
        return OVERFLOW, INVALID
    return OK, r


def mul(a, b):
    if not a or not b:
        return OK, 0
    q, rem = divmod(abs(a) * abs(b), SCALE)
    return _finish(_round_even(q, 2 * rem, SCALE), (a < 0) != (b < 0))


def div(a, b):
    if not b:
        return DIVZERO, 0
    if not a:
        return OK, 0
    q, rem = divmod(abs(a) * SCALE, abs(b))
    return _finish(_round_even(q, 2 * rem, abs(b)), (a < 0) != (b < 0))


def mod(a, b):
    """The sign follows the dividend, as in C: 7 % -2 = 1, -7 % 2 = -1."""
    if not b:
        return DIVZERO, 0
    m = abs(a) % abs(b)
    return OK, -m if a < 0 else m


def _digit(c, base):
    if '0' <= c <= '9':
        v = ord(c) - ord('0')
    elif 'A' <= c <= 'F':
        v = ord(c) - ord('A') + 10
    elif 'a' <= c <= 'f':
        v = ord(c) - ord('a') + 10
    else:
        return -1
    return v if v < base else -1


def parse(text, pos=0):
    """Parse a literal: [+-] (digits | $hex | &octal | %binary) [. fraction].

    Returns (status, value, position after the literal). A decimal fraction
    keeps three digits and rounds half away from zero on the fourth; other
    bases give an exact fraction, rounded the same way.
    """
    def at(i):
        return text[i] if i < len(text) else ''

    s = pos
    negative = False
    base = 10
    if at(s) in ('-', '+'):
        negative = at(s) == '-'
        s += 1
    if at(s) in ('$', '&', '%'):
        base = {'$': 16, '&': 8, '%': 2}[at(s)]
        s += 1

    ip = digits = 0
    while (d := _digit(at(s), base)) >= 0:
        if ip > (MAX // SCALE - d) // base:
            return OVERFLOW, 0, pos
        ip = ip * base + d
        s += 1
        digits += 1
    if not digits:
        return SYNTAX, 0, pos

    frac = 0
    if at(s) == '.':
        s += 1
        if _digit(at(s), base) < 0:
            return SYNTAX, 0, pos
        if base == 10:
            digits = 0
            while (d := _digit(at(s), base)) >= 0:
                if digits < 3:
                    frac = frac * 10 + d
                elif digits == 3 and d >= 5:
                    frac += 1
                s += 1
                digits += 1
            frac *= 10 ** max(0, 3 - digits)
        else:
            num, den = 0, 1
            while (d := _digit(at(s), base)) >= 0:
                if den > 4294967 // base:
                    return PRECISION, 0, pos
                num = num * base + d
                den *= base
                s += 1
            frac = (num * SCALE + den // 2) // den

    ip = ip * SCALE + frac
    if ip > MAX:
        return OVERFLOW, 0, pos
    return OK, -ip if negative else ip, s
