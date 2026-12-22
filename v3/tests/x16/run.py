#!/usr/bin/env python3
"""
Run tests/x16/*.cas on the Commander X16 emulator, talking to the
program through the emulator's VIA2 socket (x16-emulator PR #376).

usage: python3 tests/x16/run.py [test.cas ...]   (run from v3/ after make cx16)

Each test's comments hold, in source order (in a .bas test, which is
translated with tools/bas2cas first, they go in REM statements):
    ; #DevExpect <line>   a message the X16 must send to VIA2, ended with
                          SYS(END, VIA2)
    ; #DevSend <line>     a line to send back, read from VIA2
    ; #DevPause <seconds> wait before the next step
    ; #Then <file.cas>    after this program, run that one (a path relative
                          to tests/x16/), in the same machine
    ; #Resume             run this program with -R, keeping the slots an
                          earlier one left
    ; #Job <file.cas>     run that program as a further job alongside this
                          one (a path relative to tests/x16/)
    ; #JobList <file>     a list of .cas files (relative to the list), one
                          per line, run as further jobs through a list
                          given to cmn with -J
    ; #Pixel <x> <y> <rgb>  once the steps are done, the screen's pixel at
                          x, y (320 x 240) must have colour rgb, three hex
                          digits as VERA's palette holds them; the screen
                          is recorded with the emulator's -gif
    ; #Screen <text>      once the steps are done, the console must have
                          shown text (the emulator's -echo), e.g. an error
    ; #DevKeys <text>     typed after the program's RUN line, so it reaches
                          the running program as key presses (GET)
    ; #DevData <line>     a line of the data file, common.dat, in the
                          emulator's folder (device 8), in order
    ; #DevLogStart <line> a line common.log holds before the program runs,
                          in order, to check that entries are added to it
    ; #DevLog <text>      once the steps are done, a log entry, after its
                          timestamp, in order, starting with the job's
                          number, as "(1) text": common.log must hold these
    ; #Sound <from> <to> <Hz> [left|right]  once the steps are done, the
                          sound from and to those times (seconds from the
                          first sound), on the left channel unless right
                          is given, must have that pitch, within 2%, or
                          with 0 be silent; the sound is recorded with -wav

The emulator runs without a window or sound and is shut down when the
test ends. X16EMU names the emulator directory, by default
~/Workspace/tools/x16-emulator.
"""
import glob, os, re, shutil, socket, subprocess, sys, tempfile, threading, time

EMU = os.path.expanduser(os.environ.get("X16EMU", "~/Workspace/tools/x16-emulator"))
TIMEOUT = 30


def chained(path):
    base = os.path.dirname(path)
    return [os.path.join(base, m.group(1))
            for m in (re.search(r"(?:;|REM)\s*#Then (\S+)", line) for line in open(path, encoding="utf-8"))
            if m]


def jobs(path):
    base = os.path.dirname(path)
    return [os.path.join(base, m.group(1))
            for m in (re.search(r"(?:;|REM)\s*#Job (\S+)", line) for line in open(path, encoding="utf-8"))
            if m]


def job_list(path):
    base = os.path.dirname(path)
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#JobList (\S+)", line)
        if m:
            lst = os.path.join(base, m.group(1))
            return [os.path.join(os.path.dirname(lst), l.strip())
                    for l in open(lst, encoding="utf-8")
                    if l.strip() and not l.startswith(";")]
    return []


def directives(path):
    steps = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#(DevExpect|DevSend|DevPause) (.*)$", line.rstrip("\n"))
        if m:
            steps.append((m.group(1), m.group(2)))
    return steps


def pixels(path):
    found = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#Pixel (\d+) (\d+) ([0-9A-Fa-f]{3})\b", line)
        if m:
            found.append((int(m.group(1)), int(m.group(2)), m.group(3).upper()))
    return found


def screen(path):
    found = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#Screen (.*)$", line.rstrip("\n"))
        if m:
            found.append(m.group(1))
    return found


def lines_of(path, name):
    found = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#%s(?: (.*))?$" % name, line.rstrip("\n"))
        if m:
            found.append(m.group(1) or "")
    return found


def check_log(path, wanted):
    try:
        with open(path, encoding="latin-1") as f:
            got = [e.split(" ", 1)[1] if " " in e else "" for e in f.read().rstrip("\n").split("\n")]
    except OSError:
        return "no log written"
    if got != wanted:
        return "log differs: expected %r, found %r" % (wanted, got)
    return None


def sounds(path):
    found = []
    for line in open(path, encoding="utf-8"):
        m = re.search(r"(?:;|REM)\s*#Sound ([\d.]+) ([\d.]+) ([\d.]+)\b(?: (left|right)\b)?", line)
        if m:
            found.append(tuple(float(g) for g in m.groups()[:3]) + (m.group(4) == "right",))
    return found


def check_sounds(wav, wanted):
    """Loudness and pitch (from rising zero crossings) of a channel"""
    import struct
    d = open(wav, "rb").read()
    channels = struct.unpack("<H", d[22:24])[0]
    rate = struct.unpack("<I", d[24:28])[0]
    # the emulator was stopped mid-recording: take every sample there is
    i = d.index(b"data") + 8
    n = (len(d) - i) // (2 * channels)
    every = struct.unpack("<%dh" % (n * channels), d[i:i + 2 * n * channels])
    for start, end, hz, right in wanted:
        x = every[1 if right and channels > 1 else 0::channels]
        part = x[int(start * rate):int(end * rate)]
        if len(part) < int(end * rate) - int(start * rate):
            return "sound %g-%g: the recording is too short" % (start, end)
        mean = sum(part) / len(part)
        rms = (sum((v - mean) ** 2 for v in part) / len(part)) ** 0.5
        rising = sum(1 for p, q in zip(part, part[1:]) if p < mean <= q)
        got = rising / (end - start) if rms >= 50 else 0
        if (hz == 0) != (got == 0) or abs(got - hz) > 0.02 * hz:
            return "sound %g-%g%s: expected %g Hz, found %.1f" % (start, end, " right" if right else "", hz, got)
    return None


def last_frame(gif):
    """The last whole frame: the emulator is stopped mid-recording"""
    from PIL import Image
    im = Image.open(gif)
    frame = im.convert("RGB")
    try:
        while True:
            im.seek(im.tell() + 1)
            frame = im.convert("RGB")
    except (EOFError, OSError, IndexError):
        pass
    return frame


def check_pixels(gif, wanted):
    frame = last_frame(gif)
    for x, y, rgb in wanted:
        # the screen is 320 x 240 shown at 640 x 480
        got = frame.getpixel((2 * x, 2 * y))
        want = tuple(int(c, 16) * 17 for c in rgb)
        if got != want:
            return "pixel %d %d: expected %s, found %s" % (
                x, y, rgb, "".join("%X" % (c // 17) for c in got))
    return None


def compile_part(part, cbc):
    """Compile a .cas, or a .bas through bas2cas first, to cbc"""
    if part.endswith(".bas"):
        cas = cbc[:-4] + ".cas"
        r = subprocess.run(["tools/bas2cas", "-o", cas, part], capture_output=True, text=True)
        if r.returncode:
            return "translation failed: " + r.stderr.strip()
        part = cas
    r = subprocess.run(["tools/cas2cbc", "-o", cbc, part], capture_output=True, text=True)
    if r.returncode:
        return "compile failed: " + r.stderr.strip()
    return None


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
                err = compile_part(part, os.path.join(work, name))
                if err:
                    return err
                names.append(name)
            listed = job_list(prog)
            if listed:
                compiled = {}
                lines = []
                for part in listed:
                    if part not in compiled:
                        compiled[part] = "T%dL%d.CBC" % (i, len(compiled))
                        err = compile_part(part, os.path.join(work, compiled[part]))
                        if err:
                            return err
                    lines.append(compiled[part])
                with open(os.path.join(work, "T%d.LST" % i), "w") as f:
                    f.write("\n".join(lines) + "\n")
                names.append("-J T%d.LST" % i)
            if any(re.search(r"(?:;|REM)\s*#Resume\b", line) for line in open(prog, encoding="utf-8")):
                names.insert(0, "-R")
            loader += 'LOAD "CMN.PRG"\nRUN:REM %s\n' % " ".join(names)
            loader += "".join(lines_of(prog, "DevKeys"))
            steps += directives(prog)
        shutil.copy("bin/CMN.PRG", os.path.join(work, "CMN.PRG"))
        with open(os.path.join(work, "run.bas"), "w") as f:
            f.write(loader)

        server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        server.bind(sock_path)
        server.listen(1)
        server.settimeout(TIMEOUT)
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        wanted = pixels(test)
        shown = screen(test)
        heard = sounds(test)
        data = lines_of(test, "DevData")
        logged = lines_of(test, "DevLog")
        if data:
            with open(os.path.join(work, "common.dat"), "w", encoding="latin-1") as f:
                f.write("".join(line + "\n" for line in data))
        start = lines_of(test, "DevLogStart")
        if start:
            with open(os.path.join(work, "common.log"), "w", encoding="latin-1") as f:
                f.write("".join(line + "\n" for line in start))
        wav = os.path.join(work, "sound.wav")
        gif = os.path.join(work, "screen.gif")
        emu = subprocess.Popen(
            [os.path.join(EMU, "x16emu"), "-rom", os.path.join(EMU, "rom.bin"),
             "-warp", "-echo", "iso", "-via2", "-via2-socket", sock_path,
             "-bas", "run.bas"] + (["-gif", gif] if wanted else [])
            + (["-wav", wav + ",auto"] if heard else []),
            cwd=work, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        # the console's text, as the emulator echoes it
        echoed = []
        reader = threading.Thread(target=lambda: echoed.extend(iter(lambda: emu.stdout.read(1), b"")))
        reader.daemon = True
        reader.start()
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
        if wanted or shown or heard or logged:
            # wait for the programs to end: BASIC says READY. after the
            # boot, and after each LOAD and RUN
            deadline = time.time() + TIMEOUT
            while b"".join(echoed).count(b"READY.") < 1 + 2 * len(programs):
                if time.time() > deadline:
                    return "the program did not end"
                time.sleep(0.1)
            # then let a few frames show the screen, and the emulator,
            # which loses the last of its sound when stopped, record more;
            # terminated, not killed, so that it saves the sound
            time.sleep(2)
            emu.terminate()
            emu.wait()
            reader.join()
            out = b"".join(echoed).decode("latin-1")
            emu = None
            for text in shown:
                if text not in out:
                    return "the screen did not show %r" % text
            if heard:
                err = check_sounds(wav, heard)
                if err:
                    return err
            if logged:
                err = check_log(os.path.join(work, "common.log"), logged)
                if err:
                    return err
            if wanted:
                return check_pixels(gif, wanted)
        return None
    except (OSError, ConnectionError) as e:
        return str(e)
    finally:
        if emu:
            emu.kill()
            emu.wait()
        shutil.rmtree(work, ignore_errors=True)


def main():
    tests = sys.argv[1:] or sorted(glob.glob("tests/x16/*.cas") + glob.glob("tests/x16/*.bas"))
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
