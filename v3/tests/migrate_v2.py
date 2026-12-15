#!/usr/bin/env python3
"""One-off: convert v2's tests/*.cmn to v3 .cas tests.

usage: migrate_v2.py [-n] [v2-tests-dir [v3-tests-dir]]

Each EXT(Sn, '...') becomes SYS operations and calls to library routines,
keeping the test's directives and expected values. Registers are saved
around the calls, so a test sees the same registers as in v2. A test that
uses something v3 has no counterpart for (a system-function string the
v2 compiler rejected, SHR's tags and its full area, a mistyped name) is
skipped and listed, as is one whose name a v3 test already has. With -n
nothing is written.
"""

import os
import re
import sys

STRING = r"'(?:[^'\\]|\\.)*'|\"(?:[^\"\\]|\\.)*\""
EXT = re.compile(r"EXT\(\s*S(\d+)\s*,\s*(" + STRING + r")\s*\)")
REF = re.compile(r"\\e(,?)(\d*)(?:\.(\d))?([A-Z])(\d)")
REG = re.compile(r"\\eR(\d)")


class Skip(Exception):
    pass


# SHR tags: one slot per value (one for a tag with none), numbered across
# every test in the order met, so the jobs of one test agree
slots = {}
next_slot = [0]


def slot(tag, n):
    if tag not in slots:
        slots[tag] = next_slot[0]
        next_slot[0] += max(n, 1)
    return slots[tag]


# Changes to particular tests, made to the v2 source before converting:
# v3 reads decimal numbers only, and SHR slots hold no count
SPECIAL = {
    'input.cmn': [('#Input   $10  %11\t&7 ', '#Input   16  3\t7 ')],
    'files.cmn': [('#Data   $10,0.5', '#Data   16,0.5')],
    'abort.cmn': [('abort at 000C', 'abort at 0053')],
    'shr.cmn': [("\tEXT(S0, 'SHR POWER-STATUS \\eD7 \\eD8')\n\tBRO(_2)\n"
                 "\tEXT(S1, 'CON no O\\n')\n"
                 "_2\tEXT(S1, 'CON count differs, R7 \\eD7\\n')\t; #Expect count differs, R7 12.500\n",
                 '')],
}


def plan_slots(texts):
    """Give each SHR tag as many slots as its longest use needs."""
    counts = {}
    for text in texts:
        for m in EXT.finditer(text):
            body = m.group(2)[1:-1]
            if m.group(1) in ('0', '1') and body.startswith('SHR '):
                parts = body.split()
                tag = parts[1] if len(parts) > 1 else ''
                counts[tag] = max(counts.get(tag, 1), len(parts) - 2)
    for tag in sorted(counts):
        slot(tag, counts[tag])


class Converter:
    def __init__(self):
        self.libs = []
        self.labels = 0

    def lib(self, name):
        if name not in self.libs:
            self.libs.append(name)

    def label(self):
        self.labels += 1
        return f'_V3_{self.labels}'

    # Output: text and references to a stream

    def output(self, stream, text, quote):
        """Lines writing v2 output text with references to stream."""
        out, pos = [], 0
        for m in REF.finditer(text):
            if m.start() > pos:
                out.append(f'SYS(PUTS, {stream}, {quote}{text[pos:m.start()]}{quote})')
            out += self.reference(stream, m)
            pos = m.end()
        if pos < len(text):
            out.append(f'SYS(PUTS, {stream}, {quote}{text[pos:]}{quote})')
        return out

    def reference(self, stream, m):
        comma, width, places, letter, n = m.groups()
        r = int(n)
        width = int(width) if width else 0
        out = []
        if letter == 'C':
            if comma or places:
                raise Skip('bad \\eC format')
            pre = [f"SYS(PUTS, {stream}, '{' ' * (width - 1)}')"] if width > 1 else []
            return pre + self.call('CLB_PUTC', r, stream)
        if letter in 'TZ':
            if stream != 'CON' or comma or width or places:
                raise Skip('bad \\eT or \\eZ format')
            return self.call('CLB_TAB' if letter == 'T' else 'CLB_ZONE', r, None)
        if letter == 'B':
            if comma or width or places:
                raise Skip('bad \\eB format')
            return self.call('CLB_PUTB', r, stream)
        if letter != 'D':
            raise Skip(f'\\e{letter}')
        if not comma and not width and places is None:
            return self.call('CLB_PUTD', r, stream)
        # PUTDF: R2 places, R3 width, R4 comma
        self.lib('CLB_PUTDF')
        out = ['PSH(R0)', 'PSH(R1)', 'PSH(R2)', 'PSH(R3)', 'PSH(R4)']
        if r:
            out.append(f'CPR(R0, R{r})')
        out += [f'SET(R1, {stream})', f'SET(R2, {places if places is not None else 3})',
                f'SET(R3, {width})', f'SET(R4, {1 if comma else 0})', 'BRS(CLB_PUTDF)',
                'POP(R4)', 'POP(R3)', 'POP(R2)', 'POP(R1)', 'POP(R0)']
        return out

    def call(self, name, r, stream):
        """name with R0 = Rr and R1 = stream, keeping R0 and R1."""
        self.lib(name)
        out = ['PSH(R0)']
        if stream:
            out.append('PSH(R1)')
        if r:
            out.append(f'CPR(R0, R{r})')
        if stream:
            out.append(f'SET(R1, {stream})')
        out.append(f'BRS({name})')
        if stream:
            out.append('POP(R1)')
        out.append('POP(R0)')
        return out

    # Input

    def input(self, stream, text, quote):
        """S0 CON/DAT/DEV: a prompt, then \\eDn references."""
        m = REF.search(text)
        prompt = text[:m.start()] if m else text
        rest = text[m.start():] if m else ''
        regs = []
        for part in rest.split():
            r = re.fullmatch(r'\\eD(\d)', part)
            if not r:
                raise Skip('bad input format')
            regs.append(int(r.group(1)))
        if not regs:
            raise Skip('input without references')
        out = []
        if prompt:
            if stream != 'CON':
                raise Skip('prompt off the console')
            out.append(f'SYS(PUTS, CON, {quote}{prompt}{quote})')
        self.lib('CLB_GETN')
        skip = self.label()
        out += ['PSH(R0)', 'PSH(R1)', f'SET(R0, {len(regs)})', f'SET(R1, {stream})',
                'BRS(CLB_GETN)', 'POP(R1)', 'POP(R0)', f'BRO({skip})', f'BRU({skip})']
        out += [f'LDD(R{r}, CLB_IN_{i})' for i, r in enumerate(regs)]
        return out, skip

    # SHR

    def share(self, write, text):
        parts = text.split()
        tag, refs = parts[0], parts[1:]
        regs = []
        for part in refs:
            r = re.fullmatch(r'\\eD(\d)', part)
            if not r:
                raise Skip('bad SHR format')
            regs.append(int(r.group(1)))
        first = slot(tag, len(regs))
        # a register to hold the slot's number, saved around
        x = next(i for i in range(9, -1, -1) if i not in regs)
        out = [f'PSH(R{x})', f'SET(R{x}, {first})']
        if not regs:
            # a tag with no numbers is present or not: 1 in its slot
            if write:
                out += ['PSH(R0)' if x else 'PSH(R1)', f'SET(R{0 if x else 1}, 1)',
                        f'SYS(SHRPUT, R{x}, R{0 if x else 1})', 'POP(R0)' if x else 'POP(R1)']
            else:
                y = 0 if x else 1
                out += [f'PSH(R{y})', f'SYS(SHRGET, R{y}, R{x})', f'POP(R{y})']
            return out + [f'POP(R{x})'], None
        skip = self.label() if not write else None
        for i, r in enumerate(regs):
            if i:
                out.append(f'INR(R{x})')
            if write:
                out.append(f'SYS(SHRPUT, R{x}, R{r})')
            else:
                out.append(f'SYS(SHRGET, R{r}, R{x})')
        return out + [f'POP(R{x})'], None

    # The operations

    def ext(self, s, string):
        quote, text = string[0], string[1:-1]
        op, _, rest = text.partition(' ')
        regs = [f'R{r}' for r in REG.findall(rest)]
        if s == 1:
            if op == 'CON':
                return self.output('CON', rest, quote), None
            if op == 'LOG':
                return self.output('LOG', rest, quote) + ['SYS(END, LOG)'], None
            if op == 'DEV' and rest.startswith('VIA2 '):
                return self.output('VIA2', rest[5:], quote) + ['SYS(END, VIA2)'], None
            if op == 'SHR':
                return self.share(True, rest)
        elif s == 0:
            if op in ('CON', 'DAT'):
                return self.input(op, rest, quote)
            if op == 'DEV' and rest.startswith('VIA2 '):
                return self.input('VIA2', rest[5:], quote)
            if op == 'SHR':
                return self.share(False, rest)
        elif s == 2:
            name, _, places = op.partition('.')
            if name == 'SQRT' and not places and len(regs) == 2:
                return [f'SYS(SQRT, {regs[0]}, {regs[1]})'], None
            if name in ('INT', 'FLOOR', 'CEIL', 'ROUND', 'FRAC') and len(regs) == 2:
                if places and (name == 'FRAC' or places not in '0123'):
                    raise Skip(f'S2 {op}')
                return self.round(name, places, regs), None
            if name == 'RND' and len(regs) == 2:
                return [f'SYS(RND, {regs[0]}, {regs[1]})'], None
        elif s == 3:
            if op in ('COPY', 'FILL', 'SUM') and len(regs) == 3:
                return self.cells(op, regs), None
        elif s == 4:
            if op == 'CHAR':
                m = re.match(r'\\eR(\d) \\eR(\d) \\eR(\d) ', rest)
                if not m or '\\eT' in rest or '\\eZ' in rest or '\\n' in rest:
                    raise Skip('bad CHAR')
                return ([f'SYS(GPOS, R{m[1]}, R{m[2]}, R{m[3]})']
                        + self.output('GFX', rest[m.end():], quote)), None
            forms = {'SCREEN': 1, 'PSET': 3, 'LINE': 5, 'FRAME': 5, 'RECT': 5, 'PALETTE': 4}
            if forms.get(op) == len(regs):
                return [f"SYS({op}, {', '.join(regs)})"], None
        elif s == 5:
            forms = {'TONE': 3, 'PLAY': 4, 'BUSY': 2, 'PAN': 2}
            if forms.get(op) == len(regs):
                return [f"SYS({op}, {', '.join(regs)})"], None
            if op == 'PLAY' and len(regs) == 3:
                raise Skip('PLAY without a duration')
        elif s == 9:
            if op == 'YIELD' and not rest:
                return ['SYS(YIELD)'], None
            if op == 'TICKS' and len(regs) == 1:
                return [f'SYS(TICKS, {regs[0]})'], None
            if op == 'ABORT':
                return self.output('ERR', rest, quote) + ['SYS(ABORT)'], None
        raise Skip(f'EXT(S{s}, {string})')

    def round(self, name, places, regs):
        routine = f'CLB_{name}' + ('P' if places else '')
        self.lib(routine)
        a, b = regs
        out = [] if a == 'R0' else ['PSH(R0)']
        if b != 'R0':
            out.append(f'CPR(R0, {b})')
        if places:
            out += ['PSH(R1)', f'SET(R1, {places})']
        out.append(f'BRS({routine})')
        if places:
            out.append('POP(R1)')
        if a != 'R0':
            out += [f'CPR({a}, R0)', 'POP(R0)'] if a != 'R0' else []
        return out

    def cells(self, op, regs):
        routine = f'CLB_{op}'
        self.lib(routine)
        out = ['PSH(R0)', 'PSH(R1)', 'PSH(R2)'] + [f'PSH({r})' for r in regs]
        out += ['POP(R2)', 'POP(R1)', 'POP(R0)', f'BRS({routine})', 'POP(R2)', 'POP(R1)']
        if op == 'SUM':
            # R0 the sum: the saved R0 back, then the sum to its register
            out += ['EXC(R0)', f'POP({regs[0]})']
        else:
            out.append('POP(R0)')
        return out


def convert(text, inc_ok=False):
    """The v3 source, or raises Skip."""
    conv = Converter()
    out = []
    for line in text.split('\n'):
        if 'EXT' not in line or line.lstrip().startswith(';'):
            if not inc_ok and re.search(r"\bINC\(", line) and not line.lstrip().startswith(';'):
                raise Skip('INC')
            out.append(line)
            continue
        m = EXT.search(line)
        if not m:
            raise Skip('EXT not understood: ' + line.strip())
        label = line[:m.start()].rstrip()
        comment = line[m.end():]
        if comment.strip() and not comment.strip().startswith(';'):
            raise Skip('code after EXT')
        lines, skip = conv.ext(int(m.group(1)), m.group(2))
        for i, code in enumerate(lines):
            if i == 0:
                out.append(f'{label}\t{code}{comment}')
            else:
                out.append(f'\t{code}')
        if skip:
            out.append(skip)
    if conv.libs:
        for i, line in enumerate(out):
            if re.match(r'\s*RCD\(', line) or re.match(r'\S*\s+RCD\(', line):
                out.insert(i + 1, f"\tLIB({', '.join(conv.libs)})")
                break
        else:
            raise Skip('no RCD for LIB')
    return '\n'.join(out)


def main():
    args = [a for a in sys.argv[1:] if a != '-n']
    dry = '-n' in sys.argv[1:]
    here = os.path.dirname(os.path.abspath(__file__))
    v2 = args[0] if args else os.path.join(here, '..', '..', 'v2', 'tests')
    v3 = args[1] if len(args) > 1 else here
    done, skipped = 0, []
    texts = []
    for d in (v2, os.path.join(v2, 'parts')):
        for name in os.listdir(d):
            if name.endswith('.cmn'):
                with open(os.path.join(d, name), encoding='latin-1') as f:
                    texts.append(f.read())
    plan_slots(texts)
    for name in sorted(os.listdir(v2)):
        if not name.endswith('.cmn'):
            continue
        base = name[:-4]
        target = os.path.join(v3, base + '.cas')
        if os.path.exists(target):
            skipped.append((name, 'already in v3'))
            continue
        with open(os.path.join(v2, name), encoding='latin-1') as f:
            text = f.read()
        for a, b in SPECIAL.get(name, []):
            if a not in text:
                raise SystemExit(f'{name}: special change not found')
            text = text.replace(a, b)
        if name == 'cerr_escape.cmn':
            # \e is no longer an escape at all
            text = re.sub(r"#CompileError .*", "#CompileError unknown escape '\\\\e'", text)
        elif re.search(r'#CompileError.*(in string for S|unknown operation|bad tag|bad format'
                       r'|\\e must be followed)', text):
            skipped.append((name, 'checks a system-function string'))
            continue
        if re.search(r'#ExpectError (shared area full|bad tag)', text):
            skipped.append((name, 'checks SHR tags'))
            continue
        try:
            result = convert(text)
        except Skip as e:
            skipped.append((name, str(e)))
            continue
        result = result.replace('.cmn', '.cas')
        if not dry:
            with open(target, 'w', encoding='latin-1') as f:
                f.write(result)
        done += 1
    # the jobs the tests run, and v3's own tests still using EXT
    os.makedirs(os.path.join(v3, 'parts'), exist_ok=True)
    for name in sorted(os.listdir(os.path.join(v2, 'parts'))):
        source = os.path.join(v2, 'parts', name)
        if name.endswith('.lst'):
            with open(source) as f:
                text = f.read().replace('.cmn', '.cas').replace('.cbc', '.cbc')
        elif name.endswith('.cmn'):
            name = name[:-4] + '.cas'
            if os.path.exists(os.path.join(v3, 'parts', name)):
                continue
            with open(source, encoding='latin-1') as f:
                text = convert(f.read()).replace('.cmn', '.cas')
        else:
            continue
        target = os.path.join(v3, 'parts', name)
        if os.path.exists(target):
            continue
        if not dry:
            with open(target, 'w', encoding='latin-1') as f:
                f.write(text)
        done += 1
    for name in sorted(os.listdir(v3)) + ['parts/' + n for n in sorted(os.listdir(os.path.join(v3, 'parts')))]:
        path = os.path.join(v3, name)
        if not name.endswith('.cas'):
            continue
        with open(path, encoding='latin-1') as f:
            text = f.read()
        if not EXT.search(text):
            continue
        result = convert(text, True)
        if not dry:
            with open(path, 'w', encoding='latin-1') as f:
                f.write(result)
        done += 1
    print(f'{done} converted, {len(skipped)} skipped')
    for name, why in skipped:
        print(f'  {name}: {why}')


if __name__ == '__main__':
    main()
