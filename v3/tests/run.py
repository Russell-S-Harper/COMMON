#!/usr/bin/env python3
"""Compile and run every tests/*.cas and tests/*.bas (or the files given)
and check the result against directives in the source's comments. A .bas
file is translated with tools/bas2cas first; its directives go in REM
statements.

    #Expect text         a line the program must print, in order
    #ExpectError text    the run must fail (status 2), text in its message
    #ExpectAbort text    the run must stop with SYS(ABORT) (status 3), text in
                         its message
    #CompileError text   compiling must fail with text in its messages
    #Input text          a line given to the program's input, in order;
                         with none, the input is empty
    #Data text           a line of the data file (stream DAT), in order; with
                         none, there is no data file
    #ExpectLog text      a log entry (stream LOG) after its timestamp, in order,
                         starting with the job's number, as "(1) text" ("(1)"
                         alone is an empty entry; trailing spaces don't
                         count); with none, there must be no log
    #Job file.cas        another program to run as a job, in order, a path
                         relative to tests/
    #Job @file           a job list given to the interpreter with -j
                         (relative to tests/); each .cbc it names is
                         compiled first from its .cas
    #Library file.clb    the library for LIB (relative to tests/), in place
                         of lib/common.clb
    #Resume              the interpreter is run with -r
    #TranslateError text (.bas) translating must fail with text in its
                         messages
    #Warning text        (.bas) a warning bas2cas must give; with none,
                         there must be no warnings

With neither #ExpectError nor #ExpectAbort, the run must stop normally
(ESC, status 0). The interpreter is $CMN, by default bin/cmn; it may be a
command with arguments, as make test6502 runs it in sim65. The compiler is
tools/cas2cbc.
"""

import os
import re
import subprocess
import sys

TESTS = os.path.dirname(os.path.realpath(__file__))
V3 = os.path.dirname(TESTS)
CAS2CBC = os.path.join(V3, 'tools', 'cas2cbc')
BAS2CAS = os.path.join(V3, 'tools', 'bas2cas')
CMN = os.environ.get('CMN', os.path.join(V3, 'bin', 'cmn')).split()
TIMESTAMP = re.compile(r'\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2} ')


def directives(text, name, optional=False):
    """The text of each #name directive, in order; with optional, the
    directive may have no text."""
    pattern = re.compile(r'#%s(?: (.*))?$' % name if optional else r'#%s (.*)$' % name)
    found = []
    for line in text.split('\n'):
        match = pattern.search(line)
        if match:
            found.append(match.group(1) or '')
    return found


def translate(source, output):
    run = subprocess.run([sys.executable, BAS2CAS, '-o', output, source],
                         capture_output=True, encoding='latin-1')
    return run.returncode, run.stderr


def compile_cas(source, output, library):
    """Compile a .cas, or a .bas translated first to a .gen beside it."""
    if source.endswith('.bas'):
        gen = source[:-4] + '.gen'
        status, messages = translate(source, gen)
        if status:
            return status, f'translation of {source} failed:\n{messages}'
        source = gen
    command = [sys.executable, CAS2CBC, '-o', output]
    if library:
        command += ['-L', library]
    run = subprocess.run(command + [source], capture_output=True, encoding='latin-1')
    if source.endswith('.gen'):
        os.remove(source)
    return run.returncode, run.stderr


def check(src):
    """Returns a list of problems; none if the test passed."""
    with open(src, encoding='latin-1') as f:
        text = f.read()
    cbc = src[:-4] + '.cbc'
    problems = []
    expect = directives(text, 'Expect')
    run_error = directives(text, 'ExpectError')
    run_abort = directives(text, 'ExpectAbort')
    compile_error = directives(text, 'CompileError')
    inputs = directives(text, 'Input', optional=True)
    data = directives(text, 'Data', optional=True)
    expect_log = directives(text, 'ExpectLog', optional=True)
    library = directives(text, 'Library')
    library = os.path.join(TESTS, library[0]) if library else None

    # further jobs, compiled first
    jobs = []
    resume = ['-r'] if directives(text, 'Resume', optional=True) else []
    for job in directives(text, 'Job'):
        if job.startswith('@'):
            listing = os.path.join(TESTS, job[1:])
            jobs += ['-j', listing]
            with open(listing) as f:
                cbcs = [line.strip() for line in f if line.strip() and not line.startswith(';')]
            # job lists name files relative to v3/, as the interpreter runs there
            cbcs = [os.path.join(V3, c) for c in cbcs]
        else:
            cbcs = [os.path.join(TESTS, job[:-4] + '.cbc')]
            jobs += cbcs
        for job_cbc in cbcs:
            job_src = job_cbc[:-4] + '.cas'
            if not os.path.exists(job_src):
                job_src = job_cbc[:-4] + '.bas'
            status, messages = compile_cas(job_src, job_cbc, library)
            if status:
                problems.append(f'compile of {job_src} failed:\n{messages}')

    source = src
    if src.endswith('.bas'):
        source = src[:-4] + '.gen'
        status, messages = translate(src, source)
        translate_error = directives(text, 'TranslateError')
        warnings = directives(text, 'Warning')
        if translate_error:
            if status == 0:
                problems.append(f'translated, expected error: {translate_error[0]}')
            elif translate_error[0] not in messages:
                problems.append(f"expected translate error '{translate_error[0]}', got:\n{messages}")
            return problems
        if status:
            return problems + [f'translate failed:\n{messages}']
        found = messages.count('warning: ')
        if found != len(warnings):
            problems.append(f'expected {len(warnings)} warning(s), got:\n{messages}')
        problems += [f'missing warning: {w}' for w in warnings if w not in messages]
        if problems:
            return problems

    status, messages = compile_cas(source, cbc, library)
    if compile_error:
        if status == 0:
            problems.append(f'compiled, expected error: {compile_error[0]}')
        elif compile_error[0] not in messages:
            problems.append(f"expected compile error '{compile_error[0]}', got:\n{messages}")
        return problems
    if status:
        return problems + [f'compile failed:\n{messages}']
    if problems:
        return problems

    log, dat = cbc + '.log', cbc + '.dat'
    for f in (log, dat):
        if os.path.exists(f):
            os.remove(f)
    if data:
        with open(dat, 'w', encoding='latin-1') as f:
            f.write(''.join(line + '\n' for line in data))
    stdin = ''.join(line + '\n' for line in inputs)
    run = subprocess.run(CMN + resume + ['-l', log, '-d', dat, cbc] + jobs, input=stdin, cwd=V3,
                         capture_output=True, encoding='latin-1')
    actual = run.stdout.rstrip('\n')
    if os.path.exists(log):
        with open(log, encoding='latin-1') as f:
            entries = f.read().rstrip('\n').split('\n')
        if any(not TIMESTAMP.match(e) for e in entries):
            problems.append('log entries without a timestamp:\n' + '\n'.join(entries))
        elif [e.split(' ', 1)[1].rstrip(' ') for e in entries] != [e.rstrip(' ') for e in expect_log]:
            problems.append('log differs\n--- expected\n' + '\n'.join(expect_log)
                            + '\n--- actual\n' + '\n'.join(e.split(' ', 1)[1] for e in entries))
    elif expect_log:
        problems.append('no log written')
    for f in (log, dat, cbc):
        if os.path.exists(f):
            os.remove(f)

    if actual != '\n'.join(expect):
        problems.append('output differs\n--- expected\n' + '\n'.join(expect) + '\n--- actual\n' + actual)
    errors = run.stderr.rstrip('\n')
    if run_error:
        if run.returncode != 2 or run_error[0] not in errors:
            problems.append(f"expected run error '{run_error[0]}', got status {run.returncode}: {errors}")
    elif run_abort:
        if run.returncode != 3 or run_abort[0] not in errors:
            problems.append(f"expected abort '{run_abort[0]}', got status {run.returncode}: {errors}")
    elif run.returncode:
        problems.append(f'run failed with status {run.returncode}: {errors}')
    return problems


def main():
    sources = sys.argv[1:] or sorted(os.path.join(TESTS, f) for f in os.listdir(TESTS)
                                     if f.endswith(('.cas', '.bas')))
    passed = failed = 0
    for src in sources:
        name = os.path.splitext(os.path.basename(src))[0]
        problems = check(src)
        if problems:
            failed += 1
            print(f'FAIL  {name}')
            for problem in problems:
                print('\n'.join('      ' + line for line in problem.split('\n')))
        else:
            passed += 1
            print(f'pass  {name}')
    print(f'{passed} passed, {failed} failed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
