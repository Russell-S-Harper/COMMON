#!/usr/bin/env python3
"""
Run tests/x16/*.cmn on the Commander X16 emulator, talking to the
program through the emulator's VIA2 socket (x16-emulator PR #376).

usage: tests/x16/run.py [test.cmn ...]      (run from v2/ after make cx16)

Each test's comments hold, in source order:
    ; #DevExpect <line>   a message the X16 must send with S1 DEV VIA2
    ; #DevSend <line>     a line to send back, read with S0 DEV VIA2
    ; #DevPause <seconds> wait before the next step
    ; #Then <file.cmn>    after this program, run that one (a path relative
                          to tests/x16/), in the same machine
    ; #Job <file.cmn>     run that program as a further job alongside this
                          one (a path relative to tests/x16/)
    ; #JobList <file>     a list of .cmn files (relative to the list), one
                          per line, run as further jobs through a list
                          given to cmn with -J

The emulator runs without a window or sound and is shut down when the
test ends. X16EMU names the emulator directory, by default
~/Workspace/tools/x16-emulator.
"""
import glob, os, re, shutil, socket, subprocess, sys, tempfile, time

EMU = os.path.expanduser(os.environ.get("X16EMU", "~/Workspace/tools/x16-emulator"))
TIMEOUT = 30


def chained(path):
    base = os.path.dirname(path)
    return [os.path.join(base, m.group(1))
            for m in (re.search(r";\s*#Then (\S+)", line) for line in open(path, encoding="utf-8"))
            if m]


def jobs(path):
    base = os.path.dirname(path)
    return [os.path.join(base, m.group(1))
            for m in (re.search(r";\s*#Job (\S+)", line) for line in open(path, encoding="utf-8"))
            if m]


def job_list(path):
    base = os.path.dirname(path)
    for line in open(path, encoding="utf-8"):
        m = re.search(r";\s*#JobList (\S+)", line)
        if m:
            lst = os.path.join(base, m.group(1))
            return [os.path.join(os.path.dirname(lst), l.strip())
                    for l in open(lst, encoding="utf-8")
                    if l.strip() and not l.startswith(";")]
    return []


def directives(path):
    steps = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r";\s*#(DevExpect|DevSend|DevPause) (.*)$", line.rstrip("\n"))
        if m:
            steps.append((m.group(1), m.group(2)))
    return steps


def receive(conn):
    buf = bytearray()
    while True:
        b = conn.recv(1)
        if not b:
            raise ConnectionError("emulator closed the socket")
        if b == b"\0":
            return buf.decode("utf-8", errors="replace")
        buf += b


def run(test):
    work = tempfile.mkdtemp(prefix="x16-")
    sock_path = os.path.join(work, "via2.sock")
    emu = None
    try:
        programs = [test] + chained(test)
        steps = []
        # a cc65 program must be loaded again before each run
        loader = ""
        for i, prog in enumerate(programs):
            names = []
            for k, part in enumerate([prog] + jobs(prog)):
                name = "T%dJ%d.CBC" % (i, k)
                r = subprocess.run(["bin/cmnc", "-o", os.path.join(work, name), part],
                                   capture_output=True, text=True)
                if r.returncode:
                    return "compile failed: " + r.stderr.strip()
                names.append(name)
            listed = job_list(prog)
            if listed:
                compiled = {}
                lines = []
                for part in listed:
                    if part not in compiled:
                        compiled[part] = "T%dL%d.CBC" % (i, len(compiled))
                        r = subprocess.run(["bin/cmnc", "-o", os.path.join(work, compiled[part]), part],
                                           capture_output=True, text=True)
                        if r.returncode:
                            return "compile failed: " + r.stderr.strip()
                    lines.append(compiled[part])
                with open(os.path.join(work, "T%d.LST" % i), "w") as f:
                    f.write("\n".join(lines) + "\n")
                names.append("-J T%d.LST" % i)
            loader += 'LOAD "CMN.PRG"\nRUN:REM %s\n' % " ".join(names)
            steps += directives(prog)
        shutil.copy("bin/CMN.PRG", os.path.join(work, "CMN.PRG"))
        with open(os.path.join(work, "run.bas"), "w") as f:
            f.write(loader)

        server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        server.bind(sock_path)
        server.listen(1)
        server.settimeout(TIMEOUT)
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        emu = subprocess.Popen(
            [os.path.join(EMU, "x16emu"), "-rom", os.path.join(EMU, "rom.bin"),
             "-warp", "-echo", "iso", "-via2", "-via2-socket", sock_path,
             "-bas", "run.bas"],
            cwd=work, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        conn, _ = server.accept()
        conn.settimeout(TIMEOUT)
        for kind, text in steps:
            if kind == "DevPause":
                time.sleep(float(text))
            elif kind == "DevSend":
                conn.sendall(text.encode("utf-8") + b"\0")
            else:
                got = receive(conn)
                if got != text:
                    return "expected %r, received %r" % (text, got)
        conn.close()
        server.close()
        return None
    except (OSError, ConnectionError) as e:
        return str(e)
    finally:
        if emu:
            emu.kill()
            emu.wait()
        shutil.rmtree(work, ignore_errors=True)


def main():
    tests = sys.argv[1:] or sorted(glob.glob("tests/x16/*.cmn"))
    failed = 0
    for t in tests:
        err = run(t)
        if err:
            failed += 1
            print("FAIL  %s\n      %s" % (os.path.basename(t)[:-4], err))
        else:
            print("pass  %s" % os.path.basename(t)[:-4])
    print("%d passed, %d failed" % (len(tests) - failed, failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
