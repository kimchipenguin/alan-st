#!/usr/bin/env python3
"""app_run.py - run ALAN.APP in Hatari (ST, TOS 1.04, mono, no sound) and
play a list of steps, with screenshots in build/app/shots.

    tools/app_run.py name [--game file.dat] [--tst cmd ...] [--keep] step ...

    --game  copied to C:\\GAME.ACD/.A3C (+ .DAT)
    --tst   run ALANTEST.APP, which loads the game and types these commands
    --keep  keep ALAN.INF from the run before
    --colour  colour monitor (ST Low) instead of monochrome
    --fast  fast forward (for long loads; typed keys may repeat)
environment: MEM (MB), MACHINE (st, ste, falcon), TOSIMG, HARGS (more Hatari options),
  MONITOR (mono, rgb, vga), COLORS (256, 65536: Falcon video mode by SETMODE.PRG)
steps: wait:SECS  shot  key:SCAN  ctrl:SCAN  type:text  (scan codes in hex)
"""
import os
import pathlib
import shutil
import subprocess
import sys
import time

here = pathlib.Path(__file__).resolve().parent.parent
work = here / "build/app/hatari"
shots = here / "build/app/shots"
TOS = pathlib.Path.home() / "Documents/ST/TOS v1.04 (1989)(Atari Corp)(Mega ST)(DE)[Rainbow TOS].img"
# a German keyboard: y and z change places
SCAN = dict(zip("abcdefghijklmnopqrstuvwx1234567890 .", [
    0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d,
    2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0x39, 0x34]))
SCAN.update(y=0x2c, z=0x15)

args = sys.argv[1:]
name = args.pop(0)
game, tst, keep, fast, monitor = None, None, False, False, "mono"
while args and args[0].startswith("--"):
    opt = args.pop(0)
    if opt == "--game":
        game = pathlib.Path(args.pop(0))
    elif opt == "--tst":
        tst = args.pop(0).split(",")
    elif opt == "--colour":
        monitor = "rgb"
    elif opt == "--fast":
        fast = True
    elif opt == "--keep":
        keep = True

monitor = os.environ.get("MONITOR", monitor)
c = work / "c"
for cpu in ("000", "020"):
    (c / "ENGINES" / cpu).mkdir(parents=True, exist_ok=True)
    for ldg in ("ALAN2.LDG", "ALAN3.LDG"):
        if (here / "bin/ENGINES" / cpu / ldg).exists():
            shutil.copy(here / "bin/ENGINES" / cpu / ldg, c / "ENGINES" / cpu / ldg)
for helper in ("IMGLOAD.TTP",):
    shutil.copy(here / "bin" / helper, c / helper)
(c / "CODECS").mkdir(exist_ok=True)
for ldg in (here / "build/codecs/out").glob("*.LDG"):
    shutil.copy(ldg, c / "CODECS" / ldg.name)
(work / "home").mkdir(exist_ok=True)
shots.mkdir(parents=True, exist_ok=True)
shutil.copy(here / ("bin/ALANTEST.APP" if tst is not None else "bin/ALAN.APP"), c / "ALAN.APP")
shutil.copy(here / "bin/ALAN.RSC", c / "ALAN.RSC")
for f in ["ALAN.TST", "GAME.A3R"] + ([] if keep else ["ALAN.INF"]):
    (c / f).unlink(missing_ok=True)
if game:
    gname = "GAME" + game.suffix.upper()
    shutil.copy(game, c / gname)
    for rel in game.parent.glob(game.stem + ".*"):
        if rel.suffix.lower() == ".dat":        # Alan 2: the second file
            shutil.copy(rel, c / "GAME.DAT")
        if rel.suffix.lower() == ".a3r":        # Alan 3: the pictures
            shutil.copy(rel, c / "GAME.A3R")
    if (game.parent / "sounds").is_dir():
        shutil.copytree(game.parent / "sounds", c / "SOUNDS", dirs_exist_ok=True)
if tst is not None:
    (c / "ALAN.TST").write_bytes((gname + "\r\n" + "".join(t + "\r\n" for t in tst if t)).encode())

if os.environ.get("COLORS"):        # Falcon: SETMODE.PRG sets the video mode at boot
    (c / "AUTO").mkdir(exist_ok=True)
    shutil.copy(pathlib.Path.home() / "Develop/spareApps/SPARETME/test/falcon/SETMODE.PRG", c / "AUTO/SETMODE.PRG")
    (c / "AUTO/SETMODE.INF").write_text("colors = %s\nmonitor = %s\n" % (os.environ["COLORS"], "tv" if monitor in ("rgb", "tv") else monitor))

env = dict(os.environ, HOME=str(work / "home"))
fifo = work / ("fifo-" + name)
fifo.unlink(missing_ok=True)
hatari = subprocess.Popen(
    ["hatari", *os.environ.get("HARGS", "").split(), "--machine", os.environ.get("MACHINE", "st"), "--memsize", os.environ.get("MEM", "4"), "--monitor", monitor, "--tos", os.environ.get("TOSIMG", str(TOS)),
     "-d", str(c), "--auto", "C:\\ALAN.APP", "--cmd-fifo", str(fifo), "--sound", "off",
     "--fast-boot", "on", "--fast-forward", "on" if fast else "off", "--confirm-quit", "off", "--statusbar", "off", "--log-level", "error"],
    env=env, cwd=shots, stdout=open(work / "hatari.log", "w"), stderr=subprocess.STDOUT)
for _ in range(50):
    if fifo.exists():
        break
    time.sleep(0.2)


def send(text):
    with open(fifo, "w") as f:
        f.write(text + "\n")
    time.sleep(0.25)


count = 0
try:
    for step in args:
        kind, _, value = step.partition(":")
        if kind == "wait":
            time.sleep(float(value))
        elif kind == "shot":
            count += 1
            out = "%s-%d.png" % (name, count)
            (shots / out).unlink(missing_ok=True)
            send("hatari-debug screenshot " + out)
            time.sleep(1)
            print(shots / out)
        elif kind == "key":
            send("hatari-event keypress 0x%x" % int(value, 16))
        elif kind == "alt":
            send("hatari-event keydown 0x38")
            send("hatari-event keypress 0x%x" % int(value, 16))
            send("hatari-event keyup 0x38")
        elif kind == "ctrl":
            send("hatari-event keydown 0x1d")
            send("hatari-event keypress 0x%x" % int(value, 16))
            send("hatari-event keyup 0x1d")
        elif kind == "type":
            for ch in value.lower():
                send("hatari-event keypress 0x%x" % SCAN[ch])
        if hatari.poll() is not None:
            print("Hatari ended")
            break
finally:
    if hatari.poll() is None:
        send("hatari-debug quit")
        time.sleep(2)
    if hatari.poll() is None:
        hatari.kill()
    fifo.unlink(missing_ok=True)
