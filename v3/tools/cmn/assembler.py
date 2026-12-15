"""The COMMON assembler: COMMON assembly (.cas) to byte code (.cbc).

Pass 1 gives every label its value, and pass 2, run only when pass 1 found
no errors, emits the code. The source syntax is v2's (see v2/README.md),
plus LIB, which asks for routines from the library (see library.py).
"""

import os
import sys

from . import bytecode as bc
from . import number
from .library import Library, PREFIX


CODE, DATA, RESERVED, STRING, CONST = range(5)
KIND_NAMES = {CODE: 'code', DATA: 'data', RESERVED: 'data', STRING: 'string', CONST: 'constant'}

NO_SECTION, CODE_SECTION, DATA_SECTION = range(3)

DIRECTIVES = ('RCD', 'RDT', 'BGN', 'END', 'DEF', 'RES', 'EQU')

STRING_ESCAPES = {'n': '\n', 't': '\t', 'r': '\r', 'e': chr(bc.ESCAPE),
                  '\\': '\\', "'": "'", '"': '"'}


def ident_start(c):
    return c.isascii() and (c.isalpha() or c == '_')


def ident_char(c):
    return c.isascii() and (c.isalnum() or c == '_')


def is_ident(s):
    return bool(s) and ident_start(s[0]) and all(ident_char(c) for c in s)


def quoted(s):
    return s[:1] in ("'", '"')


def skip_ws(s, i):
    while i < len(s) and s[i] in ' \t':
        i += 1
    return i


def reference_error(pool, i):
    """Check the register reference at pool[i], the escape character:
    \\e [,] [width] [.places] letter digit. Returns the index past it, or
    None if it is malformed."""
    def at(k):
        return chr(pool[k]) if k < len(pool) else ''

    i += 1
    if at(i) == ',':
        i += 1
    width = 0
    while '0' <= at(i) <= '9':
        if width >= 10:
            return None
        width = width * 10 + int(at(i))
        i += 1
    if at(i) == '.':
        if not '0' <= at(i + 1) <= '3':
            return None
        i += 2
    if not ('A' <= at(i) <= 'Z' and '0' <= at(i + 1) <= '9'):
        return None
    return i + 2


class Label:
    def __init__(self, kind, value, order):
        self.kind = kind
        self.value = value
        self.order = order      # the line it was defined on, across all files


class ExpressionError(Exception):
    pass


class Assembler:
    def __init__(self, dirs, library):
        """dirs are searched for INC files; library is the path of the
        .clb file that LIB reads, opened when first needed."""
        self.dirs = dirs
        self.library_path = library
        self._library = None
        self.labels = {}        # (scope, name) -> Label
        self.errors = 0
        self.messages = None    # when scanning: errors kept as (path, line, message)
        self.preset_total = self.reserved_total = 0
        self.preset = []
        self.source = ''
        self.line_no = 0
        self.routine = None     # the library routine being read, if any

    # Diagnostics

    def error(self, message):
        if self.messages is not None:
            self.messages.append((self.source, self.line_no, message))
        else:
            print(f'{self.source}:{self.line_no}: {message}', file=sys.stderr)
        self.errors += 1

    def undefined(self, name):
        """The message for a name that isn't defined, with a hint when the
        library has it."""
        message = f"'{name}' is not defined"
        library = self.library(quiet=True)
        if library and name in library.entries:
            message += f'; it is in the library: add LIB({name})'
        return message

    # The library

    def library(self, quiet=False):
        """The library, or None if there is none or it has errors, which
        are reported once unless quiet."""
        if self.library_path is None:
            return None
        if self._library is None:
            self._library = Library(self.library_path)
            self.library_reported = False
        if self._library.errors:
            if not quiet and not self.library_reported:
                self.library_reported = True
                for path, line, message in self._library.errors:
                    print(f'{path}:{line}: {message}', file=sys.stderr)
                    self.errors += 1
            return None
        return self._library

    # Labels

    def current_scope(self):
        return self.blocks[-1][1] if self.blocks else 0

    def lookup(self, name):
        """Names starting with _ are local to the innermost block and are
        searched for outwards; other names are global."""
        if name.startswith('_'):
            for _, scope, _ in reversed(self.blocks):
                if (scope, name) in self.labels:
                    return self.labels[(scope, name)]
        return self.labels.get((0, name))

    def define(self, name, kind, value):
        if self.pass_no == 2:
            return
        if name.startswith(PREFIX) and not self.routine:
            self.error(f"'{name}' starts with {PREFIX}, which only the library may use")
            return
        key = (self.current_scope() if name.startswith('_') else 0, name)
        if key in self.labels:
            self.error(f"'{name}' is already defined")
            return
        self.labels[key] = Label(kind, value, self.order)

    def resolve(self, name, kind):
        """The value of a label of the wanted kind. During pass 1 a label
        not yet defined gives 0."""
        if not is_ident(name):
            self.error(f"expected a {KIND_NAMES[kind]} label, found '{name}'")
            return 0
        label = self.lookup(name)
        if label is None:
            if self.pass_no == 2:
                self.error(self.undefined(name))
            return 0
        if label.kind == RESERVED:
            if kind != DATA:
                self.error(f"'{name}' is not a {KIND_NAMES[kind]} label")
                return 0
            return self.preset_total + label.value
        if label.kind != kind:
            self.error(f"'{name}' is not a {KIND_NAMES[kind]} label")
            return 0
        return label.value

    # Operands

    def register(self, s):
        if len(s) == 2 and s[0] == 'R' and s[1].isdigit() and s[1].isascii():
            return int(s[1])
        self.error(f"expected a register R0-R9, found '{s}'")
        return 0

    def function(self, s):
        """System functions S0-S9; S10-S15 are accepted, kept in reserve."""
        n = -1
        if len(s) == 2 and s[0] == 'S' and '0' <= s[1] <= '9':
            n = int(s[1])
        elif len(s) == 3 and s[:2] == 'S1' and '0' <= s[2] <= '5':
            n = 10 + int(s[2])
        if n < 0:
            self.error(f"expected a system function S0-S9, found '{s}'")
            return 0
        if n not in bc.SYSTEM:
            self.error(f'there is no system function {s}')
            return 0
        return n

    # Expressions: + - * / % with the usual precedence, unary - and +,
    # parentheses, number literals, constants and data labels (their cell
    # index). A % or & where an operand is expected starts a literal.

    def value(self, text, constant_only):
        """Evaluate an expression; with constant_only, data labels are not
        allowed. Reports at most one error, and then gives 0."""
        self.etext = text
        self.ep = 0
        self.econst = constant_only
        try:
            r = self.expr()
            self.ews()
            if self.ep < len(text):
                self.eerror("unbalanced ')'" if text[self.ep] == ')' else 'unexpected text')
            return r
        except ExpressionError:
            return 0

    def eerror(self, message):
        self.error(f"{message} in expression '{self.etext}'")
        raise ExpressionError

    def ews(self):
        self.ep = skip_ws(self.etext, self.ep)

    def peek(self):
        return self.etext[self.ep] if self.ep < len(self.etext) else ''

    def result(self, status, r):
        if status == number.OVERFLOW:
            self.eerror('overflow')
        if status == number.UNDERFLOW:
            self.eerror('result rounds to zero')
        if status == number.DIVZERO:
            self.eerror('division by zero')
        return r

    def primary(self):
        self.ews()
        c = self.peek()
        if c == '(':
            self.ep += 1
            r = self.expr()
            self.ews()
            if self.peek() != ')':
                self.eerror("missing ')'")
            self.ep += 1
            return r
        if c and (c in '$&%' or '0' <= c <= '9'):
            status, r, self.ep = number.parse(self.etext, self.ep)
            if status == number.OK:
                return r
            self.eerror({number.OVERFLOW: 'number out of range',
                         number.PRECISION: 'too many fraction digits'}.get(status, 'bad number'))
        if not ident_start(c):
            self.eerror('expected a number')
        start = self.ep
        while ident_char(self.peek()):
            self.ep += 1
        name = self.etext[start:self.ep]

        label = self.lookup(name)
        if label is not None and label.kind == CONST:
            # constants must be defined before they are used
            if label.order >= self.order:
                self.eerror(f"'{name}' is used before its definition")
            return label.value
        if self.econst:
            self.eerror(f"'{name}' is not a constant; only numbers and constants defined earlier are allowed"
                        if label else f"'{name}' is not a constant defined earlier")
        if label is None:
            if self.pass_no == 2:
                self.eerror(self.undefined(name))
            return 0
        if label.kind not in (DATA, RESERVED):
            self.eerror(f"'{name}' is not a number, constant or data label")
        return self.resolve(name, DATA) * number.SCALE

    def unary(self):
        self.ews()
        if self.peek() == '-':
            self.ep += 1
            return -self.unary()
        if self.peek() == '+':
            self.ep += 1
            return self.unary()
        return self.primary()

    def term(self):
        r = self.unary()
        while True:
            self.ews()
            op = self.peek()
            if not op or op not in '*/%':
                return r
            self.ep += 1
            b = self.unary()
            r = self.result(*{'*': number.mul, '/': number.div, '%': number.mod}[op](r, b))

    def expr(self):
        r = self.term()
        while True:
            self.ews()
            op = self.peek()
            if not op or op not in '+-':
                return r
            self.ep += 1
            b = self.term()
            r = self.result(*(number.add if op == '+' else number.sub)(r, b))

    # Strings

    def string(self, s):
        """Add a quoted string to the pool, returning its offset."""
        start = len(self.pool)
        quote = s[0]
        i = 1
        while i < len(s) and s[i] != quote:
            c = s[i]
            if c == '\\':
                i += 1
                e = s[i] if i < len(s) else ''
                if e not in STRING_ESCAPES:
                    self.error(f"unknown escape '\\{e}'")
                    return start
                c = STRING_ESCAPES[e]
            elif ord(c) == bc.ESCAPE:
                self.error('use \\e for the escape character')
                return start
            self.pool.append(ord(c))
            i += 1
        if i != len(s) - 1:
            self.error('badly quoted string')
            return start
        self.pool.append(0)

        i = start
        while self.pool[i]:
            if self.pool[i] != bc.ESCAPE:
                i += 1
            elif (i := reference_error(self.pool, i)) is None:
                self.error('\\e must be followed by [,][width][.places], a letter, and a register digit')
                break
        return start

    # Emitting

    def emit(self, b):
        if len(self.code) >= bc.MAX_SIZE:
            if not self.code_too_large:
                self.error('code too large')
                self.code_too_large = True
            return
        self.code.append(b & 0xFF)

    def emit16(self, w):
        self.emit(w & 0xFF)
        self.emit((w >> 8) & 0xFF)

    def instruction(self, name, args):
        op, form = bc.MNEMONICS[name]
        start = len(self.code)
        count = bc.ARGUMENTS[form]
        if len(args) != count:
            self.error(f"{name} takes {count} argument{'' if count == 1 else 's'}")
            return
        if form == bc.NONE:
            self.emit(op)
        elif form == bc.BRANCH:
            self.emit(op)
            offset = self.resolve(args[0], CODE) - (start + 3)
            if self.pass_no == 2 and not -32768 <= offset <= 32767:
                self.error(f"branch to '{args[0]}' is too far")
            self.emit16(offset & 0xFFFF)
        elif form == bc.PQ:
            self.emit(op)
            p = self.register(args[0])
            self.emit(p * 16 + self.register(args[1]))
        elif form == bc.SET:
            self.emit(op + self.register(args[0]))
            n = self.value(args[1], False) & 0xFFFFFFFF
            self.emit16(n & 0xFFFF)
            self.emit16(n >> 16)
        elif form == bc.RD:
            # a data label, or an expression giving a cell index
            self.emit(op + self.register(args[0]))
            n = self.value(args[1], False)
            if n < 0 or n % number.SCALE:
                self.error('data index must be a whole number, not negative')
            elif self.pass_no == 2 and n // number.SCALE >= self.preset_total + self.reserved_total:
                self.error(f'data index {n // number.SCALE} is out of range')
            self.emit16(int(n / number.SCALE) & 0xFFFF)
        elif form == bc.R:
            self.emit(op + self.register(args[0]))
        elif form == bc.RPQ:
            self.emit(op + self.register(args[0]))
            p = self.register(args[1])
            self.emit(p * 16 + self.register(args[2]))
        elif form == bc.EXT:
            n = self.function(args[0])
            self.emit(op + n)
            v = self.string(args[1]) if quoted(args[1]) else self.resolve(args[1], STRING)
            self.emit16(v)

    # Directives

    def open_block(self, kind, name):
        if not is_ident(name):
            self.error(f"expected a block name, found '{name}'")
            return
        # a block named _ or _x at the top level is anonymous
        if not (name.startswith('_') and not self.blocks):
            if self.section == DATA_SECTION:
                self.define(name, DATA, self.npreset)
            else:
                self.define(name, CODE, len(self.code))
        self.next_scope += 1
        self.blocks.append((kind, self.next_scope, name))

    def directive(self, d, label, args):
        if len(args) != (2 if d in ('DEF', 'EQU') else 1):
            self.error(f'wrong number of arguments for {d}')
            return
        if d in ('RCD', 'RDT'):
            if self.blocks:
                self.error(f'{d} must not be inside another block')
                return
            self.section = CODE_SECTION if d == 'RCD' else DATA_SECTION
            if self.section == CODE_SECTION and self.entry is None:
                self.entry = len(self.code)
            self.open_block(d, args[0])
        elif d == 'BGN':
            if not self.blocks:
                self.error('BGN must be inside RCD or RDT')
            else:
                self.open_block(d, args[0])
        elif d == 'END':
            if not self.blocks or self.blocks[-1][2] != args[0]:
                self.error(f'END({args[0]}) does not match the open block')
            else:
                self.blocks.pop()
                if not self.blocks:
                    self.section = NO_SECTION
        elif d == 'EQU':
            # defined even after an error, to avoid more errors later
            if not is_ident(args[0]):
                self.error(f"expected a constant name, found '{args[0]}'")
            else:
                self.define(args[0], CONST, self.value(args[1], True))
        elif self.section != DATA_SECTION:
            self.error(f'{d} must be inside RDT')
        elif d == 'DEF':
            if not is_ident(args[0]):
                self.error(f"expected a label, found '{args[0]}'")
            elif quoted(args[1]):
                self.define(args[0], STRING, self.string(args[1]))
            else:
                n = self.value(args[1], False)
                if self.pass_no == 2:
                    self.preset.append(n)
                self.define(args[0], DATA, self.npreset)
                self.npreset += 1
        else:   # RES
            n = self.value(args[0], True)
            if n <= 0 or n % number.SCALE:
                self.error('RES needs a positive whole number of cells')
                return
            if label:
                self.define(label, RESERVED, self.nreserved)
            self.nreserved += n // number.SCALE

    def split(self, s, i):
        """Split 'a, b, c)' from s[i] into arguments; returns them and the
        index past ')', or None after an error."""
        args = []
        start = skip_ws(s, i)
        if s[start:start + 1] == ')':
            return args, start + 1
        quote = None
        nested = 0
        k = start
        while k < len(s):
            c = s[k]
            if quote:
                if c == '\\' and k + 1 < len(s):
                    k += 1
                elif c == quote:
                    quote = None
            elif c in "'\"":
                quote = c
            elif c == '(':
                nested += 1
            elif c == ')' and nested:
                nested -= 1
            elif (c == ',' and not nested) or c == ')':
                args.append(s[start:k].rstrip(' \t'))
                if c == ')':
                    return args, k + 1
                start = skip_ws(s, k + 1)
                k = start - 1
            k += 1
        self.error("missing ')'")
        return None

    def include(self, label, args):
        """INC('file'): find the file, to be read once the INC line is done."""
        if label:
            self.error(f"label '{label}' is not allowed before INC")
            return
        name = args[0] if len(args) == 1 else ''
        if (len(name) < 3 or not quoted(name) or name[-1] != name[0]
                or any(c in "\\'\"" for c in name[1:-1])):
            self.error('INC needs a file name in quotes')
            return
        if self.blocks:
            self.error('INC must not be inside a block')
            return
        name = name[1:-1]
        if os.path.isabs(name):
            candidates = [name]
        else:
            candidates = [os.path.join(os.path.dirname(self.source), name)]
            candidates += [os.path.join(d, name) for d in self.dirs]
        for path in candidates:
            if os.path.isfile(path):
                # a file is read once, however often it is included
                real = os.path.realpath(path)
                if real not in self.included:
                    self.included.add(real)
                    self.pending = path
                return
        self.error(f'cannot find {args[0]}')

    def lib(self, label, args):
        """LIB(NAME, ...): include the library routines that define these
        names, each once, after the program."""
        if label:
            self.error(f"label '{label}' is not allowed before LIB")
            return
        if not args:
            self.error('LIB needs the names of library entries')
            return
        for name in args:
            if not is_ident(name) or name.startswith('_'):
                self.error(f"LIB needs global names, found '{name}'")
                return
        if self.messages is not None:
            # scanning a routine: the library checks the names once it has them all
            self.asked.extend((self.source, self.line_no, name) for name in args)
            return
        library = self.library()
        if library is None:
            if self.library_path is None:
                self.error('there is no library to take routines from')
            else:
                self.error(f'the library {self.library_path} cannot be used')
            return
        for name in args:
            routine = library.entries.get(name)
            if routine is None:
                self.error(f"'{name}' is not in the library")
            elif routine.name not in self.used:
                self.used[routine.name] = routine

    def process(self, line):
        label = name = ''
        args = []
        i = 0
        # A name in column 0 is a label, unless '(' follows it, as in RCD(MAIN)
        if line and ident_start(line[0]):
            while i < len(line) and ident_char(line[i]):
                i += 1
            label = line[:i]
            if line[i:i + 1] == '(':
                label = ''
                i = 0
            elif line[i:i + 1] == ':':
                i += 1
        elif line and line[0] not in ' \t;':
            self.error(f"unexpected '{line[0]}'")
            return
        i = skip_ws(line, i)
        if i < len(line) and line[i] != ';':
            if not ident_start(line[i]):
                self.error('expected an instruction')
                return
            start = i
            while i < len(line) and ident_char(line[i]):
                i += 1
            name = line[start:i]
            i = skip_ws(line, i)
            if line[i:i + 1] == '(':
                split = self.split(line, i + 1)
                if split is None:
                    return
                args, i = split
            i = skip_ws(line, i)
            if i < len(line) and line[i] != ';':
                self.error(f"unexpected text '{line[i:]}'")
                return

        if not name:
            if label:
                if self.section == CODE_SECTION:
                    self.define(label, CODE, len(self.code))
                else:
                    self.error(f"label '{label}' must be in code, or on the same line as RES")
            return
        if name in bc.MNEMONICS:
            if self.section != CODE_SECTION:
                self.error(f'{name} must be inside RCD')
                return
            if label:
                self.define(label, CODE, len(self.code))
            self.instruction(name, args)
            return
        if name == 'INC':
            if self.routine:
                self.error('INC is not allowed in a library routine: use LIB')
            else:
                self.include(label, args)
            return
        if name == 'LIB':
            self.lib(label, args)
            return
        if name == 'ROUTINE':
            # read by the library, which starts each routine's text with it
            if not self.routine or self.line_no != self.routine.first_line:
                self.error('ROUTINE belongs in a library')
            return
        if name not in DIRECTIVES:
            self.error(f"unknown instruction '{name}'")
            return
        if label and name != 'RES':
            self.error(f"label '{label}' is not allowed before {name}")
            return
        self.directive(name, label, args)

    def list(self, line, c0, d0, s0):
        prefix = ''
        if len(self.code) > c0:
            prefix = f'{c0:04X} ' + ''.join(f' {b:02X}' for b in self.code[c0:c0 + 5])
        elif self.npreset > d0:
            prefix = f'D{d0:04d}  {self.preset[d0] & 0xFFFFFFFF:08X}'
        elif len(self.pool) > s0:
            prefix = f'S{s0:04X}'
        print(f'{prefix:<21} {line}')

    def read_lines(self, source, lines, listing):
        """Process numbered lines from source, and the files they include in
        turn."""
        outer = (self.source, self.line_no)
        self.depth += 1
        for self.line_no, line in lines:
            self.source = source
            self.order += 1
            c0, d0, s0 = len(self.code), self.npreset, len(self.pool)
            self.process(line)
            if listing:
                self.list(line, c0, d0, s0)
            if self.pending:
                path, self.pending = self.pending, None
                self.read_source(path, listing)
        # back in the including file; the top file keeps its last line for
        # the errors found at the end
        self.depth -= 1
        if self.depth:
            self.source, self.line_no = outer

    def read_source(self, path, listing):
        """Process a source file, and the files it includes in turn."""
        try:
            with open(path, 'rb') as f:
                text = f.read().decode('latin-1')
        except OSError:
            self.error(f'cannot read {path}')
            return
        lines = text.split('\n')
        if lines and lines[-1] == '':
            lines.pop()
        self.read_lines(path, [(n, line.rstrip('\r')) for n, line in enumerate(lines, 1)], listing)

    def read_routine(self, routine, listing):
        self.routine = routine
        self.read_lines(routine.path, list(enumerate(routine.lines, routine.first_line)), listing)
        if self.blocks:
            self.error(f'missing END({self.blocks[-1][2]}) in routine {routine.name}')
            del self.blocks[:]
            self.section = NO_SECTION
        self.routine = None

    def start_pass(self, pass_no):
        self.pass_no = pass_no
        self.line_no = self.order = self.depth = self.next_scope = 0
        self.blocks = []        # (directive, scope, name), innermost last
        self.section = NO_SECTION
        self.code = bytearray()
        self.code_too_large = False
        self.pool = bytearray()
        self.npreset = self.nreserved = 0
        self.entry = None
        self.pending = None
        self.included = set()   # files read by INC, by their real paths
        self.used = {}          # library routines asked for, by name, in order

    def run_pass(self, pass_no, path, listing):
        self.start_pass(pass_no)
        # the top file counts as included, so it can't include itself
        self.included.add(os.path.realpath(path))

        self.read_source(path, listing)

        if self.blocks:
            self.error(f'missing END({self.blocks[-1][2]})')
        else:
            # the routines asked for, then those they ask for in turn
            top = (self.source, self.line_no)
            done = 0
            while done < len(self.used):
                self.read_routine(list(self.used.values())[done], listing)
                done += 1
            self.source, self.line_no = top
        if self.entry is None:
            self.error('no RCD block')
        elif self.entry >= len(self.code):
            self.error('the first RCD block has no code')
        if self.npreset + self.nreserved > bc.MAX_SIZE:
            self.error('too much data')
        if len(self.pool) > bc.MAX_SIZE:
            self.error('too many strings')

    def scan(self, routine):
        """Read a library routine alone, as pass 1 does, to find the global
        names it defines; errors are kept in self.messages."""
        self.messages = []
        self.asked = []         # (path, line, name) for each name LIB asks for
        self.start_pass(1)
        self.read_routine(routine, False)

    def globals(self):
        return {name for (scope, name) in self.labels if scope == 0}

    def assemble(self, path, listing):
        """Returns the byte code, or None after errors."""
        self.source = path
        self.run_pass(1, path, False)
        if self.errors:
            return None
        self.preset_total = self.npreset
        self.reserved_total = self.nreserved
        self.run_pass(2, path, listing)
        if self.errors:
            return None
        image = (bc.header(len(self.code), self.entry, self.npreset, self.nreserved, len(self.pool))
                 + bytes(self.code)
                 + b''.join((v & 0xFFFFFFFF).to_bytes(4, 'little') for v in self.preset)
                 + bytes(self.pool))
        # the program must fit in a job
        needed = bc.job_bytes(len(image), self.npreset + self.nreserved)
        if listing:
            print(f'job: {needed} of {bc.JOB_SPACE} bytes')
        if needed > bc.JOB_SPACE:
            print(f'{path}: program too large for a job: it needs {needed} bytes, '
                  f'a job holds {bc.JOB_SPACE}', file=sys.stderr)
            self.errors += 1
            return None
        return image
