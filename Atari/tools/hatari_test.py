#!/usr/bin/env python3
"""hatari_test.py - run the engine on an emulated Atari and compare with the Mac.

    tools/hatari_test.py st|falcon [case ...]

Needs `make test` (for build/host/ifrun) and `make ldg`.  Cases are names of
games in ../test or ../games; each is run on the Atari by IFRUN (from the AUTO folder) through
ALAN2.LDG, and on the Mac by build/host/ifrun with the same commands and
seed.  The transcripts must be equal; the Atari's timings and memory use are
printed.  Without sound; fast forward (times are the emulated 200 Hz clock).
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time

here = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / "test"))

ROOT = pathlib.Path.home()
MACHINES = {
    "st": (["--machine", "st", "--memsize", "4",
            "--tos", str(ROOT / "Documents/ST/TOS v1.04 (1989)(Atari Corp)(Mega ST)(DE)[Rainbow TOS].img")],
           "IFRUN.TOS", "000"),
    "falcon": (["--machine", "falcon", "--memsize", "14",
                "--tos", str(ROOT / "Develop/atari-mint-sdl/etos512us.img")],
               "IFRUN.TOS", "020"),
}

GENERIC = ["look", "inventory", "examine me", "n", "s", "e", "w", "u", "d",
           "take all", "wait", "!save", "look", "n", "!restore", "look",
           "score", "help", "inventory", "!restart", "look", "quit"]


def find(name):
    if name in ("fish", "room206"):
        f = {"fish": "Fish-Mess/Fish Mess.a3c", "room206": "Room206/Room 206.a3c"}[name]
        return here.parent / "games" / f, GENERIC
    for d in ["closet/CLOSET", "liny/LINY", "chasing/chasing", "bugged/bugged", "sardoria/sardoria"]:
        if d.split("/")[0] == name:
            return here.parent / "games" / (d + ".ACD" if d.split("/")[1].isupper() else d + ".acd"), GENERIC
    sys.exit("no game " + name)


machine = sys.argv[1]
names = sys.argv[2:] or ["closet", "chasing", "sardoria"]
options, program, cpu = MACHINES[machine]
work = here / "build/hatari" / machine
c = work / "c"
shutil.rmtree(work, ignore_errors=True)
(c / "ENGINES" / cpu).mkdir(parents=True)
(work / "home").mkdir()
shutil.copy(here / "bin/ENGINES" / cpu / "ALAN2.LDG", c / "ENGINES" / cpu)
shutil.copy(here / "bin/ENGINES" / cpu / "ALAN3.LDG", c / "ENGINES" / cpu)
(c / "AUTO").mkdir()
# the test program is built for one engine; Alan 3 games need IFRUN3.TOS
alan3 = [n in ("fish", "room206") for n in names]
if any(alan3) and not all(alan3):
    sys.exit("do not mix Alan 2 and Alan 3 games in one run")
shutil.copy(here / "bin" / ("IFRUN3.TOS" if all(alan3) else program), c / "AUTO/IFRUN.PRG")

cases = []
for i, name in enumerate(names):
    game, lines = find(name)
    if game.suffix == ".a3c":
        shutil.copy(game, c / ("G%d.A3C" % i))
    else:
        shutil.copy(game, c / ("G%d.ACD" % i))
        shutil.copy(game.with_suffix(".DAT" if game.suffix.isupper() else ".dat"), c / ("G%d.DAT" % i))
    (c / ("G%d.IN" % i)).write_bytes("".join(l + "\n" for l in lines).encode("utf-8"))
    cases.append("G%d.%s G%d.IN G%d.OUT G%d.ERR" % (i, "A3C" if game.suffix == ".a3c" else "ACD", i, i, i))
(c / "CASES.TXT").write_text("\n".join(cases) + "\n")

env = dict(os.environ, HOME=str(work / "home"))
hatari = subprocess.Popen(
    ["hatari", *options, "-d", str(c), "--sound", "off",
     "--fast-forward", "on", "--fast-boot", "on", "--confirm-quit", "off",
     "--statusbar", "off", "--log-level", "error", "--cmd-fifo", str(work / "fifo")],
    env=env, cwd=work, stdout=open(work / "hatari.log", "w"), stderr=subprocess.STDOUT)
began = time.time()
limit = float(os.environ.get("LIMIT", "500"))
while not (c / "DONE.TXT").exists() and hatari.poll() is None and time.time() - began < limit:
    time.sleep(1)
size = -1
while (c / "DONE.TXT").exists() and (c / "DONE.TXT").stat().st_size != size:
    size = (c / "DONE.TXT").stat().st_size
    time.sleep(3)
if hatari.poll() is None and not (c / "DONE.TXT").exists():
    with open(work / "fifo", "w") as fifo:
        fifo.write("hatari-debug screenshot screen.png\n")
    time.sleep(2)
if hatari.poll() is None:
    hatari.kill()
print("%s: %s after %.0f s" % (machine, "done" if (c / "DONE.TXT").exists() else "NOT FINISHED",
                               time.time() - began))

failed = 0
if (c / "DONE.TXT").exists():
    print((c / "DONE.TXT").read_text("latin-1"), end="")
for i, name in enumerate(names):
    game, lines = find(name)
    save = work / "host.sav"
    save.unlink(missing_ok=True)
    host = subprocess.run([str(here / ("build/host/ifrun3" if game.suffix == ".a3c" else "build/host/ifrun2")), str(game)],
                          input="".join(l + "\n" for l in lines).encode("utf-8"),
                          capture_output=True,
                          env={"IFSAVE": str(save), "ASAN_OPTIONS": "detect_leaks=0"})
    out = c / ("G%d.OUT" % i)
    err = c / ("G%d.ERR" % i)
    got = out.read_bytes().replace(b"\r\n", b"\n") if out.exists() else b""
    log = err.read_text("latin-1") if err.exists() else ""
    same = got == host.stdout
    failed += not same
    print("== %s (%d KB file): %s, %d of %d bytes" % (
        name, game.stat().st_size // 1024, "same as Mac" if same else "DIFFERENT",
        len(got), len(host.stdout)))
    times = [int(m) for m in re.findall(r"^ms (\d+)", log, re.M)]
    for l in log.splitlines():
        if not l.startswith(("ms ", "done ")):
            print("   " + l)
    if times:
        rest = sorted(times[1:]) or [0]
        print("   start to first prompt %d ms; %d later prompts: median %d ms, "
              "90%% %d ms, slowest %d ms" % (times[0], len(times) - 1, rest[len(rest) // 2],
                                             rest[len(rest) * 9 // 10], rest[-1]))
sys.exit(failed != 0)
