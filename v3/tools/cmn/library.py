"""The COMMON library (.clb): routines in COMMON assembly, used with LIB.

A library is plain text. Each ROUTINE(NAME) line, in column 0, starts a
routine, which runs to the next ROUTINE line or the end of the file. Before
the first ROUTINE there may be only comments and blank lines.

    ROUTINE(TRIG)
    ; SIN, COS and TAN, in radians
            LIB(CLB_SCALE)          ; the routines this one uses
    RCD(_TRIG)
    BGN(CLB_SIN)
            ...

A routine is ordinary COMMON assembly: blocks, labels, data and constants.
Every global name it defines (one not starting with _) is one of its
entries and must start with CLB_, a prefix that programs may not use, so
a program's names never clash with the library's. LIB(CLB_NAME) in a
program or another routine asks for the routine that defines CLB_NAME. The assembler includes each routine asked for
once, after the program, and then the routines it asks for in turn. Names
starting with _ stay inside their block, so a routine keeps its internals
in an anonymous block (RCD(_TRIG)). A global name may be defined by only
one routine in the library.
"""

import re

PREFIX = 'CLB_'     # every library global starts with it, and no program's

ROUTINE = re.compile(r'ROUTINE\(\s*([A-Za-z][A-Za-z0-9_]*)\s*\)\s*(;.*)?$')


class Routine:
    def __init__(self, name, path, first_line):
        self.name = name
        self.path = path
        self.first_line = first_line    # the ROUTINE line's number
        self.lines = []                 # the ROUTINE line, then the routine's text
        self.entries = set()            # the global names it defines


class Library:
    """A library read from a .clb file. errors lists any problems found
    reading it, as (path, line, message); a library with errors is not
    used."""

    def __init__(self, path):
        self.path = path
        self.routines = {}      # name -> Routine, in library order
        self.entries = {}       # global name -> Routine
        self.errors = []
        try:
            with open(path, 'rb') as f:
                text = f.read().decode('latin-1')
        except OSError:
            self.errors.append((path, 0, 'cannot read the library'))
            return
        self.split(text)
        if not self.errors:
            self.index()

    def split(self, text):
        lines = text.split('\n')
        if lines and lines[-1] == '':
            lines.pop()
        routine = None
        for number, line in enumerate(lines, 1):
            line = line.rstrip('\r')
            if line.startswith('ROUTINE'):
                match = ROUTINE.match(line)
                if not match:
                    self.errors.append((self.path, number, 'expected ROUTINE(NAME)'))
                    continue
                name = match.group(1)
                if name in self.routines:
                    self.errors.append((self.path, number, f"routine '{name}' is already defined"))
                    continue
                routine = Routine(name, self.path, number)
                self.routines[name] = routine
            elif routine is None:
                if line.strip() and not line.lstrip().startswith(';'):
                    self.errors.append((self.path, number, 'only comments may come before the first ROUTINE'))
                continue
            routine.lines.append(line)

    def index(self):
        """Find each routine's global names with the assembler's own first pass."""
        from .assembler import Assembler

        asked = []
        for routine in self.routines.values():
            scanner = Assembler([], library=None)
            scanner.scan(routine)
            self.errors.extend(scanner.messages)
            asked.extend(scanner.asked)
            for name in sorted(scanner.globals()):
                if not name.startswith(PREFIX):
                    self.errors.append((routine.path, routine.first_line,
                                        f"'{name}' in routine {routine.name} must start with {PREFIX}"))
                elif name in self.entries:
                    self.errors.append((routine.path, routine.first_line,
                                        f"'{name}' is defined by both {self.entries[name].name} and {routine.name}"))
                else:
                    self.entries[name] = routine
                    routine.entries.add(name)
        for path, line, name in asked:
            if name not in self.entries:
                self.errors.append((path, line, f"'{name}' is not in the library"))
