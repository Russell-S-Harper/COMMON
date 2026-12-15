#!/usr/bin/env python3
"""Compile every v2 source with v2's cmnc and with v3's cas2cbc, and compare.

usage: crosscheck_v2.py [-v]

Each .cmn under v2/tests, v2/lib and v2/bin, and each .bas under v2/tests
and v2/demo after v2's cmbasic translates it, is compiled by both with a
listing. The exit status, listing, messages and byte code must all match.
v2's cmnc must be built (make in v2/).

cas2cbc doesn't check what a system function's string asks for (v2's cmnc
called the C function to do that), so a v2 error ending "in string for Sn"
that cas2cbc doesn't give is reported as expected, not as a mismatch.
"""

import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
V2 = os.path.join(ROOT, 'v2')
CMNC = os.path.join(V2, 'bin', 'cmnc')
CMBASIC = os.path.join(V2, 'bin', 'cmbasic')
CAS2CBC = os.path.join(ROOT, 'v3', 'tools', 'cas2cbc')

UNCHECKED = re.compile(r'in string for S\d+$')


def compile_with(command, source, output):
    run = subprocess.run(command + ['-l', '-o', output, source], capture_output=True, text=True,
                         encoding='latin-1', cwd=V2)
    image = None
    if run.returncode == 0 and os.path.exists(output):
        with open(output, 'rb') as f:
            image = f.read()
    return run.returncode, run.stdout, run.stderr, image


def main():
    verbose = '-v' in sys.argv[1:]
    sources = sorted(glob.glob('tests/**/*.cmn', root_dir=V2, recursive=True)
                     + glob.glob('lib/*.cmn', root_dir=V2)
                     + glob.glob('bin/*.cmn', root_dir=V2))
    basic = sorted(glob.glob('tests/**/*.bas', root_dir=V2, recursive=True)
                   + glob.glob('demo/*.bas', root_dir=V2))
    same = expected = 0
    mismatches = []
    with tempfile.TemporaryDirectory() as scratch:
        for bas in basic:
            # translated beside the original, so its INC lines resolve the same
            target = os.path.join(scratch, bas.replace('/', '_')[:-4] + '.cmn')
            run = subprocess.run([CMBASIC, '-o', target, bas], capture_output=True, cwd=V2)
            if run.returncode == 0:
                sources.append(target)
        for source in sources:
            v2 = compile_with([CMNC], source, os.path.join(scratch, 'v2.cbc'))
            v3 = compile_with([CAS2CBC, '-I', os.path.join(V2, 'lib')], source,
                              os.path.join(scratch, 'v3.cbc'))
            for f in ('v2.cbc', 'v3.cbc'):
                if os.path.exists(os.path.join(scratch, f)):
                    os.remove(os.path.join(scratch, f))
            name = 'translated ' + os.path.basename(source) if source.startswith(scratch) else source
            if v2 == v3:
                same += 1
                if verbose:
                    print(f'same      {name}')
                continue
            v2_errors = [line for line in v2[2].splitlines() if not re.fullmatch(r'\d+ errors?', line)]
            if v2[0] and v3[0] == 0 and v2_errors and all(UNCHECKED.search(e) for e in v2_errors):
                expected += 1
                if verbose:
                    print(f'expected  {name}: {v2_errors[0]}')
                continue
            mismatches.append((name, v2, v3))

    for name, v2, v3 in mismatches:
        print(f'MISMATCH  {name}')
        for label, (status, listing, messages, image) in (('v2', v2), ('v3', v3)):
            print(f'  {label}: status {status}, {len(image) if image else 0} bytes')
            for line in messages.splitlines()[:5]:
                print(f'    {line}')
        if v2[1] != v3[1]:
            a, b = v2[1].splitlines(), v3[1].splitlines()
            for i, (x, y) in enumerate(zip(a, b)):
                if x != y:
                    print(f'  listing line {i + 1}:\n    v2: {x}\n    v3: {y}')
                    break
            else:
                print(f'  listings differ in length: {len(a)} and {len(b)} lines')
    print(f'{same} identical, {expected} differ only by unchecked system function strings, '
          f'{len(mismatches)} mismatched')
    return 1 if mismatches else 0


if __name__ == '__main__':
    sys.exit(main())
