"""Translate a Commodore BASIC V2 program (as on the Commander X16) into
COMMON assembly, for cas2cbc. A port of v2's cmbasic, with the same
language and messages; the code it writes uses SYS and the library.

The source is plain text, one numbered line per line. Each line is crunched
as BASIC V2 does, replacing keywords wherever they appear outside strings,
REM and DATA, so a name like TOTAL reads as TO TAL in both. Each BASIC line
is copied into the output as a comment above the code for it.

Translated: numeric variables (two significant characters) and arrays, LET,
PRINT (?), INPUT, IF THEN/GOTO, GOTO, GO TO, GOSUB, RETURN, ON GOTO/GOSUB,
FOR TO STEP, NEXT, DIM, READ, DATA, RESTORE, REM, END, STOP, DEF FN; + - * /
^ (CLB_POW, but for .5 and whole constants from 0 to 32), comparisons, AND,
OR and NOT on comparisons; SQR, INT, ABS, SGN, RND; SIN, COS, TAN, ATN, LOG
and EXP from the library; CHR$, SPC and TAB in PRINT, where CHR$(7), the
bell, is a short chime on voice 15 (CLB_BELL) that no job waits for. The
Commander X16's graphics statements SCREEN (a constant mode), PSET, LINE, FRAME, RECT, OVAL,
RING and CHAR (a string literal), its sound statements PSGINIT, PSGFREQ,
PSGNOTE, PSGVOL, PSGWAV, PSGPAN, PSGPLAY and PSGCHORD (a string literal),
and SLEEP. Two extensions share numbers between jobs: SHARE "TAG",values
and FETCH "TAG",variables, which sets ST (see share_slots).

Files, as in BASIC V2: OPEN lf,8 ties logical file lf (a constant from 1
to 255) to device 8, then PRINT#lf writes a log entry (stream LOG) and
INPUT#lf reads a line of numbers from the data file (stream DAT), setting
ST to 0, or 64 at the end of the file with the variables unchanged. A bad
line stops the job with ?FILE DATA ERROR. The person running the program
chooses the files (cmn -l and -d), so OPEN's secondary address and name
are ignored, with a warning; device 8 is the only device. OPEN is taken
wherever it is, before translating. In PRINT#, ',' writes a tab, which
INPUT# reads as a separator, and a PRINT# ending with ';' or ',' leaves
its entry open for the next PRINT# to that file. Each job reads the data
file from its beginning, at its own pace, until it CLOSEs (SYS(END,
DAT)) or ends; its next INPUT# then starts again. Up to 4 jobs read at
once, and another job's INPUT# waits until one of them is done.

JN is the job's number (SYS(JOB)): 1 for the first job named, 2 for the
next. Like ST it can be read, not assigned; log entries carry it too.

GET v[,v...] reads a key without waiting (SYS(KEY)): with no string
variables, v is the key's code, or 0 if none is waiting, where BASIC V2's
numeric GET takes digits only. On the X16 the codes are GETIN's in ISO
mode: Latin-1 for characters, control codes for RETURN (13), the cursor
keys and so on. Elsewhere GET reads the console's next byte.

Not translated, by design: string variables (strings are read-only), and
PEEK, POKE, SYS, USR and WAIT (they reach memory outside the data cells).
Anything else not listed is an error too, so a translation is never
partial.

Numbers are COMMON's: three decimal places, +-2147483.647. A literal that
loses digits gets a warning.
"""

import sys
import zlib

from . import number

REGISTERS = 10
MAX_ARGS = 8        # array dimensions
MAX_FOR = 16        # nested FOR loops
MAX_CALLS = 8       # nested FN calls
JOB_CELLS = 1664    # cells in a job with nothing else in it
SLOTS = 255         # SHR slots

# Keywords in BASIC V2's order, which decides how text is crunched, then the
# Commander X16's graphics and sound statements, crunched after BASIC V2's
# as the X16 does; its other keywords are left out
KEYWORDS = [
    "END", "FOR", "NEXT", "DATA", "INPUT#", "INPUT", "DIM", "READ", "LET",
    "GOTO", "RUN", "IF", "RESTORE", "GOSUB", "RETURN", "REM", "STOP", "ON",
    "WAIT", "LOAD", "SAVE", "VERIFY", "DEF", "POKE", "PRINT#", "PRINT",
    "CONT", "LIST", "CLR", "CMD", "SYS", "OPEN", "CLOSE", "GET", "NEW",
    "TAB(", "TO", "FN", "SPC(", "THEN", "NOT", "STEP", "+", "-", "*", "/",
    "^", "AND", "OR", ">", "=", "<", "SGN", "INT", "ABS", "USR", "FRE",
    "POS", "SQR", "RND", "LOG", "EXP", "COS", "SIN", "TAN", "ATN", "PEEK",
    "LEN", "STR$", "VAL", "ASC", "CHR$", "LEFT$", "RIGHT$", "MID$", "GO",
    "SCREEN", "PSET", "LINE", "FRAME", "RECT", "CHAR", "OVAL", "RING",
    "PSGINIT", "PSGFREQ", "PSGNOTE", "PSGVOL", "PSGWAV", "PSGPAN", "PSGPLAY",
    "PSGCHORD", "SLEEP",
]
# Tokens: characters below 256, keywords from 256
K = {name: 256 + i for i, name in enumerate(KEYWORDS)}
T_END = -1

# Expression nodes and operators
N_NUM, N_VAR, N_ARR, N_NEG, N_NOT, N_BNOT, N_BIN, N_FN, N_CALL, N_PARAM = range(10)
O_ADD, O_SUB, O_MUL, O_DIV, O_POW, O_AND, O_OR, O_EQ, O_NE, O_LT, O_GT, O_LE, O_GE = range(13)

# The library entry for each function
FUNCTIONS = {K['LOG']: 'CLB_LOG', K['EXP']: 'CLB_EXP', K['COS']: 'CLB_COS',
             K['SIN']: 'CLB_SIN', K['TAN']: 'CLB_TAN', K['ATN']: 'CLB_ATN'}

# PSGPLAY settings, as play.cmn reads them
PLAY_O, PLAY_UP, PLAY_DOWN, PLAY_T, PLAY_S, PLAY_V, PLAY_I, PLAY_L, PLAY_PAN = range(1, 10)


class Fail(Exception):
    """An error, which ends the translation of the current line."""


class Line:
    def __init__(self, number, source_line, text, tokens):
        self.number = number
        self.source_line = source_line
        self.text = text
        self.tokens = tokens


class Node:
    def __init__(self, kind):
        self.kind = kind
        self.op = 0
        self.reg = 0        # N_CALL: the register holding its argument
        self.value = 0
        self.name = ''
        self.args = []
        self.a = None
        self.b = None


class Function:
    """DEF FNname(param)=body: the body's tokens are lines[line].tokens[start:end]."""

    def __init__(self, name, param, line, start, end):
        self.name, self.param, self.line, self.start, self.end = name, param, line, start, end


class Array:
    def __init__(self, name, dims):
        self.name = name
        self.dims = dims
        self.size = [0] * dims      # the largest subscript of each dimension

    def cells(self):
        n = 1
        for s in self.size:
            n *= s + 1
        return n


class ForLoop:
    def __init__(self, name, id):
        self.name = name
        self.id = id
        self.step_cell = False
        self.step = number.SCALE
        self.limit_const = False
        self.limit = 0


def number_text(v):
    """v as COMMON writes it: a leading '-' if negative, three places."""
    return ('-' if v < 0 else '') + '%d.%03d' % divmod(abs(v), number.SCALE)


def quote(s):
    """s for a COMMON string literal in single quotes."""
    return s.replace('\\', '\\\\').replace("'", "\\'")


def upper(c):
    return c - 32 if ord('a') <= c <= ord('z') else c


def is_letter(c):
    return ord('A') <= c <= ord('Z')


def is_digit(c):
    return ord('0') <= c <= ord('9')


def crunch(s):
    """Replace keywords with tokens outside strings, REM and DATA, then drop
    spaces outside strings, as BASIC V2 does."""
    t = []
    i, quoted, raw = 0, False, 0
    while i < len(s):
        c = ord(s[i])
        if s[i] == '"':
            quoted = not quoted
        if quoted or raw == 2 or (raw == 1 and s[i] != ':'):
            t.append(c)
            i += 1
            continue
        if raw == 1:
            raw = 0
        if s[i] == ' ':
            i += 1
            continue
        if s[i] == '?':
            t.append(K['PRINT'])
            i += 1
            continue
        if s[i].isdigit() and s[i] in '0123456789' or s[i] in ':;':
            t.append(c)
            i += 1
            continue
        for k, word in enumerate(KEYWORDS):
            if len(s) - i >= len(word) and all(
                    upper(ord(a)) == ord(b) for a, b in zip(s[i:i + len(word)], word)):
                break
        else:
            k = None
        if k is not None:
            t.append(256 + k)
            i += len(KEYWORDS[k])
            if 256 + k == K['REM']:
                raw = 2
            elif 256 + k == K['DATA']:
                raw = 1
            continue
        t.append(upper(c))
        i += 1
    return t


def share_slots(tag, count):
    """SHARE and FETCH: where a tag's numbers go among the 255 SHR slots.

    The tag's CRC-32 picks a first slot, which holds a check made of the
    hash and the count, and the numbers follow it, wrapping round. A FETCH
    whose check differs, because the count differs or another tag took the
    slot, stops with ?FETCH MISMATCH ERROR. Returns (check, [slots]): the
    first slot, then one for each number.
    """
    crc = zlib.crc32(tag.encode('latin-1'))
    first = crc % SLOTS
    check = ((crc >> 8) % 65536) * 16 + count
    return check, [(first + i) % SLOTS for i in range(count + 1)]


class Translator:
    def __init__(self, source):
        self.source = source
        self.lines = []
        self.errors = 0
        self.warnings = 0
        self.messages = []
        self.current = -1
        self.tok, self.ntok, self.pos = [], 0, 0
        self.scalars = []           # names, in order
        self.arrays = {}            # name: Array, in order
        self.data = []
        self.functions = {}
        self.bindings = []          # (Function, call node), innermost last
        self.loops = []
        self.for_ids = 0
        self.limit_cells, self.step_cells = set(), set()
        self.labels = 0
        self.libs = []              # library entries asked for, in order
        self.used = set()           # internal routines: READ, BADSUB, SHRBAD, ILLQUAN (CLB_ILLQUAN's LIB), POWER, FILEDATA
        self.has_player = False
        self.play = []              # PSGPLAY strings: (label, cells)
        self.tags = {}              # SHARE and FETCH: tag: (count, slots)
        self.files = {}             # OPEN: logical file number: device
        self.out = []

    # Messages

    def message(self, kind, text):
        if 0 <= self.current < len(self.lines):
            line = self.lines[self.current]
            self.messages.append(f'{self.source}:{line.source_line}: line {line.number}: {kind}{text}')
        else:
            self.messages.append(f'{self.source}: {kind}{text}')

    def fail(self, text):
        raise Fail(text)

    def warn(self, text):
        self.message('warning: ', text)
        self.warnings += 1

    # Output

    def emit(self, text):
        self.out.append(text)

    def new_label(self):
        self.labels += 1
        return self.labels

    def place(self, label):
        self.emit(f'_{label}\n')

    def lib(self, name):
        if name not in self.libs:
            self.libs.append(name)

    def call(self, routine, r=0):
        """BRS to a library routine that takes and gives R0 and keeps R1-R9,
        for the value in register r."""
        self.lib(routine)
        if r:
            self.emit(f'\tPSH(R0)\n\tCPR(R0, R{r})\n')
        self.emit(f'\tBRS({routine})\n')
        if r:
            self.emit(f'\tCPR(R{r}, R0)\n\tPOP(R0)\n')

    def abort(self, label, text):
        self.emit(f"{label}\n\tSYS(PUTS, ERR, '{text}')\n\tSYS(ABORT)\n")

    # Parsing helpers

    def peek(self):
        return self.tok[self.pos] if self.pos < self.ntok else T_END

    def accept(self, t):
        if self.peek() != t:
            return False
        self.pos += 1
        return True

    @staticmethod
    def token_name(t):
        if t == T_END:
            return 'end of line'
        if t >= 256:
            return KEYWORDS[t - 256]
        return "'" + chr(t) + "'"

    def expect(self, t):
        if not self.accept(t):
            self.fail(f'expected {self.token_name(t)}, found {self.token_name(self.peek())}')

    def end_of_statement(self):
        return self.peek() in (ord(':'), T_END)

    def line_number(self):
        """A line number after GOTO, GOSUB, THEN, ON ... GOTO."""
        if not is_digit(self.peek()):
            self.fail(f'expected a line number, found {self.token_name(self.peek())}')
        n = 0
        while is_digit(self.peek()):
            n = n * 10 + self.tok[self.pos] - ord('0')
            self.pos += 1
            if n > 63999:
                self.fail('line number out of range')
        if not any(line.number == n for line in self.lines):
            self.fail(f'line {n} does not exist')
        return n

    def literal(self):
        """A numeric literal: digits, '.', and an exponent (E, a sign,
        digits); or X16 BASIC's $hex and %binary. Converted exactly, then
        rounded to three places, with a warning if digits are lost."""
        start = self.pos
        if self.peek() in (ord('$'), ord('%')):
            text = chr(self.tok[self.pos])
            self.pos += 1
            while len(text) < 40 and (is_digit(self.peek()) or is_letter(self.peek())
                                      or self.peek() == ord('.')):
                text += chr(self.tok[self.pos])
                self.pos += 1
            st, v, end = number.parse(text)
            if st != number.OK or end != len(text):
                self.fail(f'number {text} is too large' if st == number.OVERFLOW else f'bad number {text}')
            return v
        digits, point = '', -1
        while is_digit(self.peek()) or (self.peek() == ord('.') and point < 0):
            if self.peek() == ord('.'):
                point = len(digits)
                self.pos += 1
                continue
            if len(digits) < 40:
                digits += chr(self.tok[self.pos])
            elif point < 0:
                self.fail('number too large')
            self.pos += 1
        if point < 0:
            point = len(digits)
        exp = 0
        if self.peek() == ord('E'):
            self.pos += 1
            sign = 1
            if self.accept(K['-']) or self.accept(ord('-')):
                sign = -1
            elif not self.accept(K['+']):
                self.accept(ord('+'))
            while is_digit(self.peek()):
                exp = exp * 10 + self.tok[self.pos] - ord('0')
                self.pos += 1
                if exp > 99:
                    self.fail('exponent out of range')
            exp *= sign
        nonzero = any(d != '0' for d in digits)
        # drop leading zeros
        while digits and digits[0] == '0' and point > 0:
            digits = digits[1:]
            point -= 1
        point += exp
        if not nonzero:
            return 0
        if point > 9:
            self.fail('number too large for COMMON (at most 2147483.647)')
        # the digits as int.frac, with four fraction digits, the last rounding
        text = '0' + ''.join(digits[i] if i < len(digits) else '0' for i in range(point)) + '.'
        text += ''.join(digits[i] if 0 <= i < len(digits) else '0' for i in range(point, point + 4))
        lost = any(digits[i] != '0' for i in range(max(point + 3, 0), len(digits)))
        st, v, _ = number.parse(text)
        if st != number.OK:
            self.fail('number too large for COMMON (at most 2147483.647)')
        if lost or not v:
            written = ''.join('-' if t == K['-'] else '+' if t == K['+'] else chr(t)
                              for t in self.tok[start:self.pos][:40])
            self.warn(f'{written} rounds to {number_text(v)}')
        return v

    # Variables

    def variable_name(self):
        c = self.peek()
        if not is_letter(c):
            self.fail(f'expected a variable, found {self.token_name(c)}')
        name = chr(c)
        self.pos += 1
        second = ''
        while is_letter(self.peek()) or is_digit(self.peek()):
            if not second:
                second = chr(self.peek())
            self.pos += 1
        name += second
        if self.peek() == ord('$'):
            self.fail(f"string variables ({name}$) are not supported: COMMON's strings are read-only")
        if self.accept(ord('%')):
            name += '%'
        if name == 'TI':
            self.fail('the system variable TI is not supported')
        return name

    @staticmethod
    def integer(name):
        return name.endswith('%')

    @staticmethod
    def cell_label(array, name):
        """V_ and A_, or I_ and J_ for integer ones, since a label can't
        hold '%'."""
        whole = name.endswith('%')
        prefix = ('J' if whole else 'A') if array else ('I' if whole else 'V')
        return prefix + '_' + name.rstrip('%')

    def use_scalar(self, name):
        if name not in self.scalars:
            self.scalars.append(name)

    # Expressions

    def binary(self, op, a, b):
        n = Node(N_BIN)
        n.op, n.a, n.b = op, a, b
        return n

    def primary(self):
        t = self.peek()
        if is_digit(t) or t in (ord('.'), ord('$'), ord('%')):
            n = Node(N_NUM)
            n.value = self.literal()
            return n
        if t == ord('('):
            self.pos += 1
            n = self.expression()
            self.expect(ord(')'))
            return n
        # pi, written in UTF-8
        if t == 0xCF and self.pos + 1 < self.ntok and self.tok[self.pos + 1] == 0x80:
            self.pos += 2
            n = Node(N_NUM)
            n.value = 3142      # 3.14159265 to three places
            return n
        if t == ord('"'):
            self.fail("strings in expressions are not supported: COMMON's strings are read-only")
        if t in (K['SQR'], K['INT'], K['ABS'], K['SGN'], K['RND']) or K['LOG'] <= t <= K['ATN']:
            self.pos += 1
            self.expect(ord('('))
            n = Node(N_FN)
            n.op = t
            n.a = self.expression()
            self.expect(ord(')'))
            return n
        if t in (K['PEEK'], K['USR']):
            self.fail(f'{self.token_name(t)} is not supported: it reaches memory outside the data cells')
        if t == K['FN']:
            self.pos += 1
            return self.fn_call()
        if t >= K['SGN'] or t in (K['TAB('], K['SPC(']):
            self.fail(f'{self.token_name(t)} is not supported here')
        if is_letter(t):
            n = Node(N_VAR)
            n.name = self.variable_name()
            if self.peek() != ord('('):
                for f, call in reversed(self.bindings):
                    if f.param == n.name:
                        n.kind = N_PARAM
                        n.a = call
                        return n
            if self.accept(ord('(')):
                n.kind = N_ARR
                while True:
                    if len(n.args) == MAX_ARGS:
                        self.fail('too many subscripts')
                    n.args.append(self.expression())
                    if not self.accept(ord(',')):
                        break
                self.expect(ord(')'))
            return n
        self.fail(f"expected a number, variable or '(', found {self.token_name(t)}")

    def fn_call(self):
        """FNname(argument), after FN: the body is parsed again for each
        call, with its parameter bound to the argument, which is worked out
        once into a register (see value)."""
        name = self.variable_name()
        f = self.functions.get(name)
        if not f:
            self.fail(f'FN{name} is not defined')
        if any(b[0] is f for b in self.bindings):
            self.fail(f'FN{name} calls itself')
        if len(self.bindings) == MAX_CALLS:
            self.fail('FN calls nested too deeply')
        self.expect(ord('('))
        n = Node(N_CALL)
        n.a = self.expression()
        self.expect(ord(')'))
        saved = self.tok, self.ntok, self.pos
        self.tok, self.ntok, self.pos = self.lines[f.line].tokens, f.end, f.start
        self.bindings.append((f, n))
        n.b = self.expression()
        if self.pos != self.ntok:
            self.fail(f'expected the end of DEF FN{name}, found {self.token_name(self.peek())}')
        self.bindings.pop()
        self.tok, self.ntok, self.pos = saved
        return n

    def power(self):
        """The right operand of ^: a primary, possibly negated."""
        n = self.primary()
        while self.accept(K['^']):
            negative = False
            while self.peek() in (K['-'], K['+']):
                negative ^= self.tok[self.pos] == K['-']
                self.pos += 1
            e = self.primary()
            if negative:
                if e.kind == N_NUM:
                    e.value = -e.value
                else:
                    zero = Node(N_NUM)
                    e = self.binary(O_SUB, zero, e)
            n = self.binary(O_POW, n, e)
        return n

    def unary(self):
        if self.accept(K['-']):
            n = self.unary()
            if n.kind == N_NUM:
                n.value = -n.value
                return n
            m = Node(N_NEG)
            m.a = n
            return m
        if self.accept(K['+']):
            return self.unary()
        return self.power()

    def product(self):
        n = self.unary()
        while True:
            if self.accept(K['*']):
                n = self.binary(O_MUL, n, self.unary())
            elif self.accept(K['/']):
                n = self.binary(O_DIV, n, self.unary())
            else:
                return n

    def sum(self):
        n = self.product()
        while True:
            if self.accept(K['+']):
                n = self.binary(O_ADD, n, self.product())
            elif self.accept(K['-']):
                n = self.binary(O_SUB, n, self.product())
            else:
                return n

    def relation(self):
        n = self.sum()
        while True:
            lt = gt = eq = 0
            while self.peek() in (K['<'], K['>'], K['=']):
                if self.peek() == K['<']:
                    lt += 1
                elif self.peek() == K['>']:
                    gt += 1
                else:
                    eq += 1
                self.pos += 1
            if lt + gt + eq == 0:
                return n
            if lt > 1 or gt > 1 or eq > 1:
                self.fail('bad comparison')
            op = (O_NE if lt and gt else O_LE if lt and eq else O_GE if gt and eq
                  else O_LT if lt else O_GT if gt else O_EQ)
            n = self.binary(op, n, self.sum())

    @staticmethod
    def boolean(n):
        """AND, OR and NOT are bitwise in BASIC V2; on comparisons (true is
        -1, false 0) that is the same as logical, so only those are
        accepted."""
        return n.kind == N_NOT or (n.kind == N_BIN and n.op >= O_AND)

    def negation(self):
        if self.accept(K['NOT']):
            n = Node(N_NOT)
            n.a = self.negation()
            # bitwise on a number: NOT x is -1 - INT(x), so NOT 1 is -2
            if not self.boolean(n.a):
                n.kind = N_BNOT
            return n
        return self.relation()

    def conjunction(self):
        n = self.negation()
        while self.accept(K['AND']):
            b = self.negation()
            if not self.boolean(n) or not self.boolean(b):
                self.fail('AND works only on comparisons here (it is bitwise on numbers in BASIC V2)')
            n = self.binary(O_AND, n, b)
        return n

    def expression(self):
        n = self.conjunction()
        while self.accept(K['OR']):
            b = self.conjunction()
            if not self.boolean(n) or not self.boolean(b):
                self.fail('OR works only on comparisons here (it is bitwise on numbers in BASIC V2)')
            n = self.binary(O_OR, n, b)
        return n

    # Code generation: a value goes to register d, using d and above

    def check_register(self, d):
        if d >= REGISTERS:
            self.fail('expression too complex for 10 registers')

    def floor(self, r):
        """Register r <- INT(r), as BASIC's INT."""
        self.call('CLB_FLOOR', r)

    def bad_subscript_check(self, r, largest, last):
        """Check the subscript in register r, from 0 to largest. A subscript
        that is multiplied must first be made whole: not negative, then
        truncated. The last one is added to a whole number, and LDI and SVI
        truncate the sum, so it is checked as it is: 0 to just below
        largest + 1, which gives the same elements and errors."""
        self.check_register(r + 1)
        self.used.add('BADSUB')
        self.emit(f'\tTST(R{r})\n\tBRN(_BADSUB)\n')
        if not last:
            self.emit(f'\tSET(R{r + 1}, 1)\n\tMOD(R{r + 1}, R{r}, R{r + 1})\n\tSUB(R{r}, R{r}, R{r + 1})\n')
        self.emit(f'\tSET(R{r + 1}, {largest + 1 if last else largest})\n\tCMR(R{r}, R{r + 1})\n\tBRG(_BADSUB)\n')
        if last:
            self.emit('\tBRE(_BADSUB)\n')

    def make_integer(self, r, free):
        """Make register r a 16-bit integer as BASIC V2 does for A% and NOT:
        INT(), from -32768 to 32767, or ?ILLEGAL QUANTITY ERROR. Uses the
        register free."""
        self.check_register(free)
        self.used.add('ILLQUAN')
        self.floor(r)
        self.emit(f'\tSET(R{free}, -32768)\n\tCMR(R{r}, R{free})\n\tBRL(CLB_ILLQUAN)\n')
        self.emit(f'\tSET(R{free}, 32767)\n\tCMR(R{r}, R{free})\n\tBRG(CLB_ILLQUAN)\n')

    def element(self, n, d):
        """The cell index of an array element in register d."""
        a = self.arrays.get(n.name)
        if not a:
            # not dimensioned: 0 to 10 in each dimension, as in BASIC V2
            a = self.arrays[n.name] = Array(n.name, len(n.args))
            a.size = [10] * len(n.args)
        if a.dims != len(n.args):
            self.fail(f"{n.name}() has {a.dims} dimension{'' if a.dims == 1 else 's'}, not {len(n.args)}")
        self.check_register(d + 1)
        self.value(n.args[0], d)
        self.bad_subscript_check(d, a.size[0], len(n.args) == 1)
        for i in range(1, len(n.args)):
            self.emit(f'\tSET(R{d + 1}, {a.size[i] + 1})\n\tMUL(R{d}, R{d}, R{d + 1})\n')
            self.value(n.args[i], d + 1)
            self.bad_subscript_check(d + 1, a.size[i], i == len(n.args) - 1)
            self.emit(f'\tADD(R{d}, R{d}, R{d + 1})\n')
        self.emit(f'\tSET(R{d + 1}, {self.cell_label(True, n.name)})\n\tADD(R{d}, R{d}, R{d + 1})\n')

    def value(self, n, d):
        self.check_register(d)
        k = n.kind
        if k == N_NUM:
            self.emit(f'\tSET(R{d}, {number_text(n.value)})\n')
        elif k == N_VAR and n.name == 'JN':
            self.emit(f'\tSYS(JOB, R{d})\n')
        elif k == N_VAR:
            self.use_scalar(n.name)
            self.emit(f'\tLDD(R{d}, {self.cell_label(False, n.name)})\n')
        elif k == N_ARR:
            self.element(n, d)
            self.emit(f'\tLDI(R{d}, R{d})\n')
        elif k == N_NEG:
            self.check_register(d + 1)
            self.value(n.a, d)
            self.emit(f'\tSET(R{d + 1}, 0)\n\tSUB(R{d}, R{d + 1}, R{d})\n')
        elif k == N_CALL:
            # the argument in d, which the body's parameter reads
            self.check_register(d + 1)
            self.value(n.a, d)
            n.reg = d
            self.value(n.b, d + 1)
            self.emit(f'\tCPR(R{d}, R{d + 1})\n')
        elif k == N_PARAM:
            self.emit(f'\tCPR(R{d}, R{n.a.reg})\n')
        elif k == N_BNOT:
            # the 16-bit complement of INT(x): -1 - INT(x)
            self.value(n.a, d)
            self.make_integer(d, d + 1)
            self.emit(f'\tSET(R{d + 1}, -1)\n\tSUB(R{d}, R{d + 1}, R{d})\n')
        elif k == N_FN:
            self.function(n, d)
        elif k == N_BIN and n.op <= O_DIV:
            self.check_register(d + 1)
            self.value(n.a, d)
            self.value(n.b, d + 1)
            op = ('ADD', 'SUB', 'MUL', 'DIV')[n.op]
            self.emit(f'\t{op}(R{d}, R{d}, R{d + 1})\n')
        elif k == N_BIN and n.op == O_POW:
            self.power_value(n, d)
        else:
            # a comparison, AND or OR: -1 or 0
            l1, l2 = self.new_label(), self.new_label()
            self.condition(n, d, f'_{l1}', True)
            self.emit(f'\tSET(R{d}, 0)\n\tBRI(_{l2})\n')
            self.place(l1)
            self.emit(f'\tSET(R{d}, -1)\n')
            self.place(l2)

    def function(self, n, d):
        self.value(n.a, d)
        op = n.op
        if op == K['SQR']:
            self.emit(f'\tSYS(SQRT, R{d}, R{d})\n')
        elif op == K['INT']:
            self.floor(d)
        elif op == K['RND']:
            self.emit(f'\tSYS(RND, R{d}, R{d})\n')
        elif op in FUNCTIONS:
            # the library takes and gives R0, and keeps R1-R9
            self.call(FUNCTIONS[op], d)
            if op == K['LOG']:
                # zero or negative, as in BASIC V2
                self.emit('\tBRO(CLB_ILLQUAN)\n')
                self.used.add('ILLQUAN')
        elif op == K['ABS']:
            self.check_register(d + 1)
            l1 = self.new_label()
            self.emit(f'\tTST(R{d})\n\tBRP(_{l1})\n\tBRZ(_{l1})\n')
            self.emit(f'\tSET(R{d + 1}, 0)\n\tSUB(R{d}, R{d + 1}, R{d})\n')
            self.place(l1)
        else:   # SGN
            l1, l2 = self.new_label(), self.new_label()
            self.emit(f'\tTST(R{d})\n\tBRZ(_{l2})\n\tBRN(_{l1})\n')
            self.emit(f'\tSET(R{d}, 1)\n\tBRI(_{l2})\n')
            self.place(l1)
            self.emit(f'\tSET(R{d}, -1)\n')
            self.place(l2)

    def power_value(self, n, d):
        b = n.b
        if b.kind == N_NUM and b.value == number.SCALE // 2:
            self.value(n.a, d)
            self.emit(f'\tSYS(SQRT, R{d}, R{d})\n')
            return
        if (b.kind != N_NUM or b.value < 0 or b.value % number.SCALE
                or b.value > 32 * number.SCALE):
            # any other power, through the library's POW: x in R0, y in R1,
            # the result in R0, R1-R9 kept
            self.check_register(d + 1)
            self.value(n.a, d)
            self.value(b, d + 1)
            self.used.update(('POWER', 'ILLQUAN'))
            self.lib('CLB_POW')
            if d:
                self.emit(f'\tPSH(R0)\n\tPSH(R1)\n\tCPR(R0, R{d})\n\tCPR(R1, R{d + 1})\n')
            self.emit('\tBRS(_POWER)\n')
            if d:
                self.emit(f'\tCPR(R{d + 1}, R0)\n\tPOP(R1)\n\tPOP(R0)\n\tCPR(R{d}, R{d + 1})\n')
            return
        if not b.value:
            self.emit(f'\tSET(R{d}, 1)\n')
            return
        self.check_register(d + 1)
        self.value(n.a, d)
        if b.value > number.SCALE:
            self.emit(f'\tCPR(R{d + 1}, R{d})\n')
        for _ in range(1, b.value // number.SCALE):
            self.emit(f'\tMUL(R{d}, R{d}, R{d + 1})\n')

    # flags for each comparison (=, <>, <, >, <=, >=): when true, and unless
    WHEN = [('BRE', None), ('BRG', 'BRL'), ('BRL', None), ('BRG', None), ('BRL', 'BRE'), ('BRG', 'BRE')]
    UNLESS = [('BRG', 'BRL'), ('BRE', None), ('BRG', 'BRE'), ('BRL', 'BRE'), ('BRG', None), ('BRL', None)]

    def condition(self, n, d, label, sense):
        """Branch to label if the truth of n is sense; otherwise fall through."""
        if n.kind == N_NOT:
            self.condition(n.a, d, label, not sense)
            return
        if n.kind == N_BIN and n.op in (O_AND, O_OR):
            if (n.op == O_AND) == sense:
                # both must be: AND true, or OR false
                skip = self.new_label()
                self.condition(n.a, d, f'_{skip}', not sense)
                self.condition(n.b, d, label, sense)
                self.place(skip)
            else:
                self.condition(n.a, d, label, sense)
                self.condition(n.b, d, label, sense)
            return
        if n.kind == N_BIN and n.op >= O_EQ:
            self.check_register(d + 1)
            self.value(n.a, d)
            self.value(n.b, d + 1)
            self.emit(f'\tCMR(R{d}, R{d + 1})\n')
            first, second = (self.WHEN if sense else self.UNLESS)[n.op - O_EQ]
            self.emit(f'\t{first}({label})\n')
            if second:
                self.emit(f'\t{second}({label})\n')
            return
        # any other value: true if not zero
        self.value(n, d)
        self.emit(f'\tTST(R{d})\n')
        if sense:
            self.emit(f'\tBRP({label})\n\tBRN({label})\n')
        else:
            self.emit(f'\tBRZ({label})\n')

    def branch(self, op, line):
        self.emit(f'\t{op}(L{line})\n')

    def store(self, n, r, free):
        """Store register r in a variable or array element (parsed in n),
        computing an index in registers from free."""
        if self.integer(n.name):
            self.make_integer(r, free)
        if n.kind == N_VAR:
            self.use_scalar(n.name)
            self.emit(f'\tSVD(R{r}, {self.cell_label(False, n.name)})\n')
            return
        self.element(n, free)
        self.emit(f'\tSVI(R{free}, R{r})\n')

    def target(self):
        n = self.primary()
        if n.kind not in (N_VAR, N_ARR):
            self.fail('expected a variable')
        if n.name == 'ST' and n.kind == N_VAR:
            self.fail('ST is set only by FETCH')
        if n.name == 'JN' and n.kind == N_VAR:
            self.fail("JN is the job's number: it can be read, not assigned")
        return n

    def string(self):
        """The text of a string literal, after its opening quote."""
        start = self.pos
        while self.pos < self.ntok and self.tok[self.pos] != ord('"'):
            self.pos += 1
        return ''.join(chr(t) for t in self.tok[start:self.pos])

    # SHARE and FETCH, extensions for sharing between jobs

    def extension(self, word):
        n = len(word)
        if self.tok[self.pos:self.pos + n] != [ord(c) for c in word] or \
                self.pos + n >= self.ntok or self.tok[self.pos + n] != ord('"'):
            return False
        self.pos += n
        return True

    def tag(self):
        self.expect(ord('"'))
        name = self.string()
        self.expect(ord('"'))
        if not name or len(name) > 15 or not all(c.isascii() and (c.isalnum() or c in '-_.') for c in name):
            self.fail("a tag is 1 to 15 letters, digits, '-', '_' or '.'")
        return name

    def tag_slots(self, name, count):
        """The tag's check and slots, which may not overlap another tag's in
        this program."""
        check, slots = share_slots(name, count)
        for other, used in self.tags.items():
            if other != name and set(used) & set(slots):
                self.fail(f'tags "{other}" and "{name}" need the same SHR slots: rename one')
        self.tags[name] = sorted(set(self.tags.get(name, [])) | set(slots))
        return check, slots

    def share_statement(self):
        """SHARE "TAG",value,...: the values in the tag's slots, then its
        check. A yield first gives a fresh turn, so that another job never
        sees some of the values and not the rest."""
        name = self.tag()
        n = 0
        while self.accept(ord(',')):
            if n == REGISTERS:
                self.fail('SHARE of more than 10 values is not supported')
            self.value(self.expression(), 0)
            self.emit('\tPSH(R0)\n')
            n += 1
        check, slots = self.tag_slots(name, n)
        self.emit('\tSYS(YIELD)\n')
        for slot in reversed(slots[1:]):
            self.emit(f'\tPOP(R0)\n\tSET(R1, {slot})\n\tSYS(SHRPUT, R1, R0)\n')
        self.emit(f'\tSET(R0, {check})\n\tSET(R1, {slots[0]})\n\tSYS(SHRPUT, R1, R0)\n')

    def fetch_statement(self):
        """FETCH "TAG",var,...: ST is 0 if they were read and 64 if the tag
        isn't there yet (V2's end of file). A different count, or another
        tag's numbers, stops the job with ?FETCH MISMATCH ERROR."""
        name = self.tag()
        targets = []
        while self.accept(ord(',')):
            if len(targets) == REGISTERS:
                self.fail('FETCH of more than 10 values is not supported')
            targets.append(self.target())
        n = len(targets)
        check, slots = self.tag_slots(name, n)
        missing, done = self.new_label(), self.new_label()
        self.used.add('SHRBAD')
        self.use_scalar('ST')
        self.emit(f'\tSYS(YIELD)\n\tSET(R0, {slots[0]})\n\tSYS(SHRGET, R1, R0)\n\tBRU(_{missing})\n')
        self.emit(f'\tSET(R0, {check})\n\tCMR(R0, R1)\n\tBRE(_{done})\n\tBRI(_SHRBAD)\n')
        self.place(done)
        for slot in slots[1:]:
            self.emit(f'\tSET(R0, {slot})\n\tSYS(SHRGET, R1, R0)\n\tBRU(_SHRBAD)\n\tPSH(R1)\n')
        for i in reversed(range(n)):
            self.emit(f'\tPOP(R{i})\n')
        for i, t in enumerate(targets):
            self.store(t, i, n)
        done = self.new_label()
        self.emit(f'\tSET(R0, 0)\n\tBRI(_{done})\n')
        self.place(missing)
        self.emit('\tSET(R0, 64)\n')
        self.place(done)
        self.emit('\tSVD(R0, V_ST)\n')

    # The X16's graphics and sound statements

    def screen_statement(self):
        """SCREEN with a constant mode: $80 for graphics, a text mode from 0
        to 11 goes back to the text mode in use before."""
        e = self.expression()
        if e.kind != N_NUM or (e.value != 128 * number.SCALE and (
                e.value < 0 or e.value > 11 * number.SCALE or e.value % number.SCALE)):
            self.fail('SCREEN needs a constant mode: $80 (128) for graphics, or 0 to 11 for text')
        self.emit(f'\tSET(R0, {int(e.value == 128 * number.SCALE)})\n\tSYS(SCREEN, R0)\n')

    def draw_statement(self, op, n):
        """PSET, LINE, FRAME and RECT: n expressions into R0 up; with op
        None, OVAL's and RING's."""
        for i in range(n):
            if i:
                self.expect(ord(','))
            self.value(self.expression(), i)
        if op:
            self.emit(f"\tSYS({op}, {', '.join(f'R{i}' for i in range(n))})\n")

    def char_statement(self):
        """CHAR x,y,colour,"text", with the text a string literal."""
        for i in range(3):
            self.value(self.expression(), i)
            self.expect(ord(','))
        if not self.accept(ord('"')):
            self.fail('CHAR needs its text as a string in quotes: there are no string variables')
        text = self.string()
        self.accept(ord('"'))
        self.emit('\tSYS(GPOS, R0, R1, R2)\n')
        if text:
            self.emit(f"\tSYS(PUTS, GFX, '{quote(text)}')\n")

    def psg_statement(self, routine):
        """PSGFREQ, PSGNOTE, PSGVOL, PSGWAV and PSGPAN: the voice in R0 and
        the value in R1, for the library's routine of the same name."""
        self.value(self.expression(), 0)
        self.expect(ord(','))
        self.value(self.expression(), 1)
        self.lib('CLB_' + routine)
        self.emit(f'\tBRS(CLB_{routine})\n')

    def play_number(self, t, i):
        """A number in the string at t[i], or -1 if there is none."""
        n = -1
        while i < len(t) and t[i].isdigit() and t[i] in '0123456789':
            n = (0 if n < 0 else n * 10) + int(t[i])
            if n > 255:
                self.fail(f'{self.play_name}: a number above 255')
            i += 1
        return n, i

    def play_dots(self, t, i):
        dots = 0
        while i < len(t) and t[i] == '.':
            dots += 1
            if dots > 2:
                self.fail(f'{self.play_name}: at most two dots')
            i += 1
        return dots, i

    def play_setting(self, cells, op, arg, low, high, what):
        if not low <= arg <= high:
            self.fail(f'{self.play_name}: {what} needs {low} to {high}')
        cells.append(-(1024 * op + arg))

    def play_statement(self, chord):
        """PSGPLAY voice,"string", or PSGCHORD: the string's tokens become
        cells, one each, read at run time by the library's PLAY. A note or
        rest is 1 + pitch + 16 * dots + 64 * length, where the pitch is 1 (C)
        to 12 (B), 0 for C- and 13 for B+, 14 for a rest; the length 0 is the
        default, and dots 3 the default dots too. A setting is -(1024 * op +
        argument). The string ends with 0."""
        name = self.play_name = 'PSGCHORD' if chord else 'PSGPLAY'
        pitch = {'A': 10, 'B': 12, 'C': 1, 'D': 3, 'E': 5, 'F': 6, 'G': 8}
        self.value(self.expression(), 0)
        self.expect(ord(','))
        if not self.accept(ord('"')):
            self.fail(f'{name} needs its notes as a string in quotes: there are no string variables')
        t = ''.join(chr(upper(ord(c))) for c in self.string())
        self.accept(ord('"'))
        label = f'PLAY{len(self.play)}'
        routine = 'CLB_CHORD' if chord else 'CLB_PLAY'
        self.lib(routine)
        self.emit(f'\tSET(R1, {label})\n\tBRS({routine})\n')
        cells = []
        i = 0
        while i < len(t):
            c = t[i]
            i += 1
            if c in pitch or c == 'R':
                p = 14 if c == 'R' else pitch[c]
                if c != 'R' and i < len(t) and t[i] == '+':
                    p += 1
                    i += 1
                elif c != 'R' and i < len(t) and t[i] == '-':
                    p -= 1
                    i += 1
                length, i = self.play_number(t, i)
                if length == 0:
                    self.fail(f'{self.play_name}: a length needs 1 to 255')
                dots, i = self.play_dots(t, i)
                had = length > 0 or dots
                cells.append(1 + p + 16 * (dots if had else 3) + 64 * max(length, 0))
            elif c == 'O':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_O, n, 0, 7, 'O')
            elif c == '>':
                cells.append(-(1024 * PLAY_UP))
            elif c == '<':
                cells.append(-(1024 * PLAY_DOWN))
            elif c == 'T':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_T, n, 1, 255, 'T')
            elif c == 'S':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_S, n, 0, 7, 'S')
            elif c == 'V':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_V, n, 0, 63, 'V')
            elif c == 'I':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_I, n, 0, 255, 'I')
            elif c == 'L':
                length, i = self.play_number(t, i)
                if length == 0:
                    self.fail(f'{self.play_name}: a length needs 1 to 255')
                dots, i = self.play_dots(t, i)
                cells.append(-(1024 * PLAY_L + 4 * max(length, 0) + dots))
            elif c == 'P':
                n, i = self.play_number(t, i)
                self.play_setting(cells, PLAY_PAN, n, 1, 3, 'P')
            # K retriggers FM notes only; anything else is ignored, as on the X16
        cells.append(0)
        self.play.append((label, cells))

    # Statements

    def flush_text(self, text, stream='CON'):
        if text:
            self.emit(f"\tSYS(PUTS, {stream}, '{text}')\n")
        return ''

    def no_space_before_hash(self, word):
        if self.peek() == ord('#'):
            self.fail(f'write {word}# without a space before the #, as in BASIC V2')

    def file_number(self):
        """A logical file number: a constant that an OPEN anywhere in the
        program ties to a device."""
        e = self.expression()
        if e.kind != N_NUM or e.value % number.SCALE or not 1 <= e.value // number.SCALE <= 255:
            self.fail('a file number is a whole number constant from 1 to 255')
        lf = e.value // number.SCALE
        if lf not in self.files:
            self.fail(f'file {lf} is not opened: OPEN {lf},8 first')
        return lf

    def print_file_statement(self):
        """PRINT#lf[,items]: a log entry, ended unless the items end with
        ';' or ','. A column means little in a timestamped entry, so ','
        writes a tab, which INPUT# reads as a separator, and TAB( is an
        error."""
        self.file_number()
        if not self.end_of_statement():
            self.expect(ord(','))
        self.print_statement('LOG')

    def print_statement(self, stream='CON'):
        if stream == 'CON':
            self.no_space_before_hash('PRINT')
        text, newline = '', True
        while not self.end_of_statement():
            newline = True
            if self.accept(ord(';')):
                newline = False
                continue
            if self.accept(ord('"')):
                text += quote(self.string())
                self.accept(ord('"'))
                continue
            if self.accept(K['SPC(']):
                e = self.expression()
                self.expect(ord(')'))
                if e.kind != N_NUM or e.value < 0 or e.value % number.SCALE or e.value > 255 * number.SCALE:
                    self.fail('SPC( needs a whole number constant from 0 to 255')
                text += ' ' * (e.value // number.SCALE)
                # as in BASIC V2, a PRINT ending with SPC(, TAB( or ',' does
                # not end the line
                newline = False
                continue
            text = self.flush_text(text, stream)
            if stream != 'CON' and self.peek() == K['TAB(']:
                self.fail("PRINT# can't move to a column: use ',', ';' or SPC( between items")
            if stream != 'CON' and self.accept(ord(',')):
                text += '\\t'
                newline = False
                continue
            if self.accept(ord(',')):
                # the next tab zone of 10 columns
                self.lib('CLB_ZONE')
                self.emit('\tSET(R0, 10)\n\tBRS(CLB_ZONE)\n')
                newline = False
                continue
            if self.accept(K['TAB(']):
                # TAB( takes INT() of its argument, from 0 to 255
                self.value(self.expression(), 0)
                self.expect(ord(')'))
                self.used.add('ILLQUAN')
                self.floor(0)
                self.emit('\tTST(R0)\n\tBRN(CLB_ILLQUAN)\n\tSET(R1, 255)\n\tCMR(R0, R1)\n\tBRG(CLB_ILLQUAN)\n')
                self.lib('CLB_TAB')
                self.emit('\tBRS(CLB_TAB)\n')
                newline = False
                continue
            if self.accept(K['CHR$']):
                self.expect(ord('('))
                e = self.expression()
                self.expect(ord(')'))
                if stream == 'CON' and e.kind == N_NUM and e.value == 7 * number.SCALE:
                    # BEL: a chime, which no job waits for
                    self.lib('CLB_BELL')
                    self.emit('\tBRS(CLB_BELL)\n')
                    continue
                self.value(e, 0)
                self.lib('CLB_PUTC')
                self.emit(f'\tSET(R1, {stream})\n\tBRS(CLB_PUTC)\n')
                continue
            self.value(self.expression(), 0)
            self.lib('CLB_PUTB')
            self.emit(f'\tSET(R1, {stream})\n\tBRS(CLB_PUTB)\n')
        if stream != 'CON':
            self.flush_text(text, stream)
            if newline:
                self.emit(f'\tSYS(END, {stream})\n')
            return
        if newline:
            text += '\\n'
        self.flush_text(text)

    def input_targets(self, word):
        targets = []
        while True:
            if len(targets) == REGISTERS:
                self.fail(f'{word} of more than 10 values is not supported')
            targets.append(self.target())
            if not self.accept(ord(',')):
                break
        if not self.end_of_statement():
            self.fail(f"expected ':' or the end of the line, found {self.token_name(self.peek())}")
        return targets

    def input_file_statement(self):
        """INPUT#lf,var,...: a line of exactly that many numbers from the
        data file, with no prompt. ST is 0, or 64 at the end of the file,
        when the variables are left alone; a bad line stops the job with
        ?FILE DATA ERROR."""
        self.file_number()
        self.expect(ord(','))
        targets = self.input_targets('INPUT#')
        n = len(targets)
        ended, done = self.new_label(), self.new_label()
        self.lib('CLB_GETN')
        self.used.add('FILEDATA')
        self.use_scalar('ST')
        self.emit(f'\tSET(R0, {n})\n\tSET(R1, DAT)\n\tBRS(CLB_GETN)\n')
        self.emit(f'\tBRU(_{ended})\n\tBRO(_FILEDATA)\n')
        for i in range(n):
            self.emit(f'\tLDD(R{i}, CLB_IN_{i})\n')
        for i, t in enumerate(targets):
            self.store(t, i, n)
        self.emit(f'\tSET(R0, 0)\n\tBRI(_{done})\n')
        self.place(ended)
        self.emit('\tSET(R0, 64)\n')
        self.place(done)
        self.emit('\tSVD(R0, V_ST)\n')

    def get_statement(self):
        """GET v[,v...]: each a key's code, or 0 if none is waiting."""
        if self.peek() == ord('#'):
            self.fail('GET# is not supported: INPUT# reads the data file')
        while True:
            n = self.target()
            self.emit('\tSET(R0, 0)\n\tSYS(KEY, R0)\n')
            self.store(n, 0, 1)
            if not self.accept(ord(',')):
                break

    def input_statement(self):
        self.no_space_before_hash('INPUT')
        prompt = ''
        if self.accept(ord('"')):
            prompt = quote(self.string())
            self.expect(ord('"'))
            self.expect(ord(';'))
        prompt += '? '
        targets = self.input_targets('INPUT')
        n = len(targets)
        start, again, ok = self.new_label(), self.new_label(), self.new_label()
        self.lib('CLB_GETN')
        self.place(start)
        self.emit(f"\tSYS(PUTS, CON, '{prompt}')\n\tSET(R0, {n})\n\tSET(R1, CON)\n\tBRS(CLB_GETN)\n")
        self.emit(f'\tBRU(_END)\n\tBRO(_{again})\n\tBRI(_{ok})\n')
        self.place(again)
        self.emit(f"\tSYS(PUTS, CON, '?REDO FROM START\\n')\n\tBRI(_{start})\n")
        self.place(ok)
        for i in range(n):
            self.emit(f'\tLDD(R{i}, CLB_IN_{i})\n')
        for i, t in enumerate(targets):
            self.store(t, i, n)

    def for_statement(self):
        name = self.variable_name()
        if self.peek() == ord('('):
            self.fail("a FOR variable can't be an array element")
        if self.integer(name):
            self.fail(f"a FOR variable can't be an integer variable ({name})")
        if any(f.name == name for f in self.loops):
            self.fail(f'FOR {name} inside a FOR {name} loop')
        if len(self.loops) == MAX_FOR:
            self.fail('FOR loops nested too deeply')
        self.expect(K['='])
        start = self.expression()
        self.expect(K['TO'])
        limit = self.expression()
        step = self.expression() if self.accept(K['STEP']) else None

        self.for_ids += 1
        f = ForLoop(name, self.for_ids)
        self.loops.append(f)
        self.use_scalar(name)
        self.value(start, 0)
        self.emit(f'\tSVD(R0, {self.cell_label(False, name)})\n')
        if limit.kind == N_NUM:
            f.limit_const = True
            f.limit = limit.value
        else:
            self.value(limit, 0)
            self.emit(f'\tSVD(R0, F{f.id}_LIMIT)\n')
            self.limit_cells.add(f.id)
        if step is None:
            f.step = number.SCALE
        elif step.kind == N_NUM:
            f.step = step.value
        else:
            f.step_cell = True
            self.value(step, 0)
            self.emit(f'\tSVD(R0, F{f.id}_STEP)\n')
            self.step_cells.add(f.id)
        self.emit(f'F{f.id}_BODY\n')

    def next_one(self, name):
        if not self.loops:
            self.fail('NEXT without FOR')
        f = self.loops[-1]
        if name and name != f.name:
            self.fail(f'NEXT {name}, but the open loop is FOR {f.name}')
        self.loops.pop()
        var = self.cell_label(False, f.name)
        self.emit(f'\tLDD(R0, {var})\n')
        if f.step_cell:
            self.emit(f'\tLDD(R2, F{f.id}_STEP)\n\tADD(R0, R0, R2)\n')
        elif f.step == number.SCALE:
            self.emit('\tINR(R0)\n')
        else:
            self.emit(f'\tSET(R2, {number_text(f.step)})\n\tADD(R0, R0, R2)\n')
        self.emit(f'\tSVD(R0, {var})\n')
        if f.limit_const:
            self.emit(f'\tSET(R1, {number_text(f.limit)})\n')
        else:
            self.emit(f'\tLDD(R1, F{f.id}_LIMIT)\n')
        body = f'F{f.id}_BODY'
        if f.step_cell:
            neg, done = self.new_label(), self.new_label()
            self.emit(f'\tTST(R2)\n\tBRN(_{neg})\n')
            self.emit(f'\tCMR(R0, R1)\n\tBRL({body})\n\tBRE({body})\n\tBRI(_{done})\n')
            self.place(neg)
            self.emit(f'\tCMR(R0, R1)\n\tBRG({body})\n\tBRE({body})\n')
            self.place(done)
        elif f.step > 0:
            self.emit(f'\tCMR(R0, R1)\n\tBRL({body})\n\tBRE({body})\n')
        elif f.step < 0:
            self.emit(f'\tCMR(R0, R1)\n\tBRG({body})\n\tBRE({body})\n')
        else:
            # STEP 0 never ends in BASIC V2
            self.emit(f'\tBRI({body})\n')

    def next_statement(self):
        if self.end_of_statement():
            self.next_one(None)
            return
        while True:
            self.next_one(self.variable_name())
            if not self.accept(ord(',')):
                break

    def on_statement(self):
        self.value(self.expression(), 0)
        if self.accept(K['GOSUB']):
            gosub = True
        elif self.accept(K['GOTO']):
            gosub = False
        elif self.accept(K['GO']) and self.accept(K['TO']):
            gosub = False
        else:
            self.fail('expected GOTO or GOSUB after ON')
        targets = []
        while True:
            if len(targets) == 64:
                self.fail('too many line numbers after ON')
            targets.append(self.line_number())
            if not self.accept(ord(',')):
                break
        self.floor(0)
        calls = []
        for i, target in enumerate(targets):
            self.emit(f'\tSET(R1, {i + 1})\n\tCMR(R0, R1)\n')
            if gosub:
                calls.append(self.new_label())
                self.emit(f'\tBRE(_{calls[-1]})\n')
            else:
                self.branch('BRE', target)
        if gosub:
            end = self.new_label()
            self.emit(f'\tBRI(_{end})\n')
            for label, target in zip(calls, targets):
                self.place(label)
                self.branch('BRS', target)
                self.emit(f'\tBRI(_{end})\n')
            self.place(end)

    def if_statement(self, next_label):
        c = self.expression()
        go = False
        if self.accept(K['GOTO']):
            go = True
        elif self.accept(K['GO']):
            self.expect(K['TO'])
            go = True
        else:
            self.expect(K['THEN'])
        if go or is_digit(self.peek()):
            # IF ... THEN n, IF ... GOTO n
            self.condition(c, 0, f'L{self.line_number()}', True)
            return
        # the rest of the line runs only if the condition holds
        self.condition(c, 0, f'_{next_label}', False)
        self.statement(next_label)

    def skip_to_end_of_statement(self):
        quoted = False
        while self.pos < self.ntok and (quoted or self.tok[self.pos] != ord(':')):
            if self.tok[self.pos] == ord('"'):
                quoted = not quoted
            self.pos += 1

    def statement(self, next_label):
        """One statement, and those after it separated by ':'."""
        while True:
            while self.accept(ord(':')):
                pass
            if self.peek() == T_END:
                return
            t = self.peek()
            if t >= 256:
                self.pos += 1
            if t == K['REM']:
                self.pos = self.ntok
                return
            if t in (K['DATA'], K['DIM'], K['DEF']):
                # handled before translating
                self.skip_to_end_of_statement()
            elif t == K['PRINT']:
                self.print_statement()
            elif t == K['INPUT']:
                self.input_statement()
            elif t == K['PRINT#']:
                self.print_file_statement()
            elif t == K['INPUT#']:
                self.input_file_statement()
            elif t == K['OPEN']:
                # taken before translating
                self.skip_to_end_of_statement()
            elif t == K['CLOSE']:
                self.file_number()
                self.emit('\tSYS(END, DAT)\n')
            elif t == K['GET']:
                self.get_statement()
            elif t == K['IF']:
                self.if_statement(next_label)
                return
            elif t == K['GOTO']:
                self.branch('BRI', self.line_number())
            elif t == K['GO']:
                self.expect(K['TO'])
                self.branch('BRI', self.line_number())
            elif t == K['GOSUB']:
                self.branch('BRS', self.line_number())
            elif t == K['RETURN']:
                self.emit('\tRTN\n')
            elif t == K['ON']:
                self.on_statement()
            elif t == K['FOR']:
                self.for_statement()
            elif t == K['NEXT']:
                self.next_statement()
            elif t == K['READ']:
                if not self.data:
                    self.fail('READ, but the program has no DATA')
                self.used.add('READ')
                while True:
                    n = self.target()
                    self.emit('\tBRS(_READ)\n')
                    self.store(n, 1, 2)
                    if not self.accept(ord(',')):
                        break
            elif t == K['RESTORE']:
                if not self.data:
                    self.fail('RESTORE, but the program has no DATA')
                self.emit('\tSET(R0, D_0)\n\tSVD(R0, DATAPTR)\n')
            elif t in (K['END'], K['STOP']):
                self.emit('\tESC\n')
            elif t in (K['POKE'], K['SYS'], K['WAIT']):
                self.fail(f'{self.token_name(t)} is not supported: it reaches memory outside the data cells')
            elif t == K['SCREEN']:
                self.screen_statement()
            elif t == K['PSET']:
                self.draw_statement('PSET', 3)
            elif t in (K['LINE'], K['FRAME'], K['RECT']):
                self.draw_statement(KEYWORDS[t - 256], 5)
            elif t == K['CHAR']:
                self.char_statement()
            elif t == K['PSGINIT']:
                self.lib('CLB_PSGINIT')
                self.emit('\tBRS(CLB_PSGINIT)\n')
                # and PSGPLAY's settings, as on the X16
                if self.has_player:
                    self.lib('CLB_PLAYINIT')
                    self.emit('\tBRS(CLB_PLAYINIT)\n')
            elif t in (K['PSGFREQ'], K['PSGNOTE'], K['PSGVOL'], K['PSGWAV'], K['PSGPAN']):
                self.psg_statement(KEYWORDS[t - 256])
            elif t == K['SLEEP']:
                # SLEEP alone is SLEEP 0
                if self.end_of_statement():
                    self.emit('\tSET(R0, 0)\n')
                else:
                    self.value(self.expression(), 0)
                self.lib('CLB_SLEEP')
                self.emit('\tBRS(CLB_SLEEP)\n')
            elif t in (K['PSGPLAY'], K['PSGCHORD']):
                self.play_statement(t == K['PSGCHORD'])
            elif t in (K['OVAL'], K['RING']):
                self.draw_statement(None, 5)
                routine = 'CLB_' + KEYWORDS[t - 256]
                self.lib(routine)
                self.emit(f'\tBRS({routine})\n')
            else:
                if t == K['LET']:
                    t = self.peek()
                if self.extension('SHARE'):
                    self.share_statement()
                elif self.extension('FETCH'):
                    self.fetch_statement()
                else:
                    if not is_letter(t):
                        if 256 <= t < K['TAB(']:
                            self.fail(f'{self.token_name(t)} is not supported')
                        if t >= 256:
                            self.fail(f'expected a statement, found {self.token_name(t)} '
                                      '(BASIC V2 finds keywords inside names)')
                        self.fail(f'expected a statement, found {self.token_name(t)}')
                    n = self.target()
                    self.expect(K['='])
                    self.value(self.expression(), 0)
                    self.store(n, 0, 1)
            if not self.end_of_statement():
                self.fail(f"expected ':' or the end of the line, found {self.token_name(self.peek())}")

    # Before translating: DIM sizes, DEF FN and DATA values, anywhere

    def collect_dim(self):
        while True:
            name = self.variable_name()
            self.expect(ord('('))
            size = []
            while True:
                if len(size) == MAX_ARGS:
                    self.fail('too many dimensions')
                e = self.expression()
                if e.kind != N_NUM or e.value < 0 or e.value % number.SCALE:
                    self.fail('DIM needs whole number constants')
                size.append(e.value // number.SCALE)
                if not self.accept(ord(',')):
                    break
            self.expect(ord(')'))
            if name in self.arrays:
                self.fail(f'{name}() is dimensioned twice')
            a = self.arrays[name] = Array(name, len(size))
            a.size = size
            if a.cells() > JOB_CELLS:
                self.fail(f'{name}() has {a.cells()} elements, more than a job can hold')
            if not self.accept(ord(',')):
                break

    def collect_def(self, line):
        self.expect(K['FN'])
        name = self.variable_name()
        if self.integer(name):
            self.fail(f"FN{name} can't be an integer function")
        if name in self.functions:
            self.fail(f'FN{name} is defined twice')
        self.expect(ord('('))
        param = self.variable_name()
        if self.integer(param) or self.peek() != ord(')'):
            self.fail(f'the parameter of FN{name} must be a simple variable')
        self.expect(ord(')'))
        self.expect(K['='])
        start = self.pos
        self.skip_to_end_of_statement()
        if self.pos == start:
            self.fail(f'DEF FN{name} has no expression')
        self.functions[name] = Function(name, param, line, start, self.pos)

    def check_function(self, f):
        """Check a function's body by parsing it once, after all are
        collected, since one may call another defined later."""
        self.tok, self.ntok, self.pos = self.lines[f.line].tokens, f.end, f.start
        self.bindings = [(f, Node(N_NUM))]
        self.expression()
        if self.pos != self.ntok:
            self.fail(f'expected the end of DEF FN{f.name}, found {self.token_name(self.peek())}')
        self.bindings = []

    def collect_open(self):
        """OPEN lf,8[,sa[,"name"]]: lf and the device are constants. The
        person running the program chooses the files, so the secondary
        address and name are ignored, with a warning."""
        e = self.expression()
        if e.kind != N_NUM or e.value % number.SCALE or not 1 <= e.value // number.SCALE <= 255:
            self.fail('a file number is a whole number constant from 1 to 255')
        lf = e.value // number.SCALE
        if not self.accept(ord(',')):
            self.fail(f'OPEN {lf} needs device 8, as in OPEN {lf},8')
        e = self.expression()
        if e.kind != N_NUM or e.value != 8 * number.SCALE:
            self.fail('device 8 is the only device: PRINT# writes the log, INPUT# reads the data file')
        if self.files.get(lf, 8) != 8:
            self.fail(f'file {lf} is opened on another device')
        self.files[lf] = 8
        # OPEN lf,8,sa or OPEN lf,8,sa,"name"; BASIC V2 also takes
        # OPEN lf,8,"name", with no secondary address
        ignored = []
        if self.accept(ord(',')):
            if self.peek() != ord('"'):
                self.expression()
                ignored.append('secondary address')
                if self.accept(ord(',')):
                    self.expect(ord('"'))
                    self.pos -= 1
            if self.accept(ord('"')):
                self.string()
                self.accept(ord('"'))
                ignored.append('name')
        if ignored:
            self.warn(f"OPEN's {' and '.join(ignored)} {'is' if len(ignored) == 1 else 'are'} ignored: "
                      'the log and data files are chosen with cmn -l and -d')
        if not self.end_of_statement():
            self.fail(f"expected ':' or the end of the line, found {self.token_name(self.peek())}")

    def collect_data(self):
        while True:
            negative = False
            if self.accept(K['-']) or self.accept(ord('-')):
                negative = True
            elif not self.accept(K['+']):
                self.accept(ord('+'))
            if self.peek() in (ord(','), ord(':'), T_END):
                v = 0   # an empty item reads as 0
            elif self.peek() == ord('"') or not (is_digit(self.peek()) or self.peek() in (
                    ord('.'), ord('$'), ord('%'))):
                self.fail('DATA may hold only numbers here')
            else:
                v = self.literal()
            self.data.append(-v if negative else v)
            if not self.accept(ord(',')):
                break
        if not self.end_of_statement():
            self.fail('DATA may hold only numbers here')

    def collect(self, i):
        line = self.lines[i]
        self.tok, self.ntok, self.pos = line.tokens, len(line.tokens), 0
        quoted = False
        while self.pos < self.ntok:
            t = self.tok[self.pos]
            if t == ord('"'):
                quoted = not quoted
            if quoted:
                self.pos += 1
                continue
            if t == K['REM']:
                return
            if t == K['DIM']:
                self.pos += 1
                self.collect_dim()
                continue
            if t == K['DEF']:
                self.pos += 1
                self.collect_def(i)
                continue
            if t == K['OPEN']:
                self.pos += 1
                self.collect_open()
                continue
            if t == K['DATA']:
                self.pos += 1
                # DATA items are not crunched: drop spaces up to the end of
                # the statement, and uppercase letters, as in numbers like 1E3
                end = self.pos
                while end < self.ntok and self.tok[end] != ord(':'):
                    end += 1
                items = [upper(c) for c in self.tok[self.pos:end] if c != ord(' ')]
                self.tok[self.pos:end] = items
                self.ntok = len(self.tok)
                self.collect_data()
                continue
            self.pos += 1

    # Reading the source and writing the result

    def read_source(self, text):
        previous = None
        for source_line, raw in enumerate(text.split('\n'), 1):
            raw = raw.rstrip('\r\n')
            s = raw.lstrip(' \t')
            if not s:
                continue
            if not s[0].isdigit() or s[0] not in '0123456789':
                self.messages.append(f'{self.source}:{source_line}: a BASIC line must start with its number')
                self.errors += 1
                continue
            i, n = 0, 0
            while i < len(s) and s[i] in '0123456789':
                n = n * 10 + int(s[i])
                i += 1
                if n > 63999:
                    break
            if n > 63999:
                self.messages.append(f'{self.source}:{source_line}: line number out of range')
                self.errors += 1
                continue
            if previous is not None and n <= previous:
                self.messages.append(f'{self.source}:{source_line}: line {n} is not after line {previous}')
                self.errors += 1
                continue
            previous = n
            self.lines.append(Line(n, source_line, raw, crunch(s[i:])))

    def run(self, step, *args):
        """Run a step for the current line; an error is reported, and ends it."""
        try:
            step(*args)
        except Fail as e:
            self.message('', str(e))
            self.errors += 1

    def translate(self, text):
        """The COMMON assembly for the BASIC source text, or None after
        errors; the messages are in self.messages."""
        self.read_source(text)
        for self.current in range(len(self.lines)):
            self.run(self.collect, self.current)
        for f in list(self.functions.values()):
            self.current = f.line
            self.run(self.check_function, f)
        self.bindings = []

        # a PSGPLAY or PSGCHORD anywhere: PSGINIT resets its settings
        self.has_player = any(t in (K['PSGPLAY'], K['PSGCHORD']) for line in self.lines for t in line.tokens)
        for self.current, line in enumerate(self.lines):
            self.emit(f'; {line.text}\nL{line.number}\n')
            self.tok, self.ntok, self.pos = line.tokens, len(line.tokens), 0
            self.bindings = []
            following = self.new_label()
            self.run(self.statement, following)
            self.emit(f'_{following}\n')
        self.current = -1
        for f in self.loops:
            self.messages.append(f'{self.source}: FOR {f.name} has no NEXT')
            self.errors += 1
        self.emit('_END\n\tESC\n')
        if 'SHRBAD' in self.used:
            self.abort('_SHRBAD', '?FETCH MISMATCH ERROR')
        if 'BADSUB' in self.used:
            self.abort('_BADSUB', '?BAD SUBSCRIPT ERROR')
        if 'POWER' in self.used:
            # a negative number to a fractional power, as in BASIC V2
            self.emit('_POWER\n\tTST(R0)\n\tBRP(_POWER1)\n\tBRZ(_POWER1)\n\tPSH(R2)\n\tSET(R2, 1)\n'
                      '\tMOD(R2, R1, R2)\n\tTST(R2)\n\tPOP(R2)\n\tBRZ(_POWER1)\n\tBRI(CLB_ILLQUAN)\n'
                      '_POWER1\n\tBRI(CLB_POW)\n')
        if 'ILLQUAN' in self.used:
            self.lib('CLB_ILLQUAN')
        if 'FILEDATA' in self.used:
            self.abort('_FILEDATA', '?FILE DATA ERROR')
        if 'READ' in self.used:
            self.emit(f'_READ\n\tLDD(R0, DATAPTR)\n\tSET(R1, D_0 + {len(self.data)})\n\tCMR(R0, R1)\n'
                      '\tBRL(_READ1)\n')
            self.emit("\tSYS(PUTS, ERR, '?OUT OF DATA ERROR')\n\tSYS(ABORT)\n")
            self.emit('_READ1\n\tLDI(R1, R0)\n\tINR(R0)\n\tSVD(R0, DATAPTR)\n\tRTN\n')
        self.emit('END(BASIC)\n')
        if self.errors:
            return None

        head = f'; Translated from {self.source} by bas2cas. Each BASIC line is followed by its code.\n\nRCD(BASIC)\n'
        if self.libs:
            head += f"\tLIB({', '.join(self.libs)})\n"
        return head + ''.join(self.out) + self.cells()

    def cells(self):
        out = ['\nRDT(VARIABLES)\n']
        if self.data:
            out.append('\tDEF(DATAPTR, D_0)\n')
            out += [f'\tDEF(D_{i}, {number_text(v)})\n' for i, v in enumerate(self.data)]
        # PSGPLAY's and PSGCHORD's strings: the first cell labelled
        for label, cells in self.play:
            out.append(f'\tDEF({label}, {cells[0]})\n')
            out += [f'\tDEF({label}_{i}, {v})\n' for i, v in enumerate(cells[1:], 1)]
        for name in self.scalars:
            note = f'\t\t; {name}' if self.integer(name) else ''
            out.append(f'{self.cell_label(False, name)}\tRES(1){note}\n')
        for a in self.arrays.values():
            out.append(f"{self.cell_label(True, a.name)}\tRES({a.cells()})\t\t; {a.name}({','.join(map(str, a.size))})\n")
        for i in range(1, self.for_ids + 1):
            if i in self.limit_cells:
                out.append(f'F{i}_LIMIT\tRES(1)\n')
            if i in self.step_cells:
                out.append(f'F{i}_STEP\tRES(1)\n')
        out.append('END(VARIABLES)\n')
        return ''.join(out)


def translate(source, text):
    """(COMMON assembly or None, messages, warnings) for BASIC text."""
    t = Translator(source)
    result = t.translate(text)
    if t.errors:
        t.messages.append(f"{t.errors} error{'' if t.errors == 1 else 's'}")
    return result, t.messages
