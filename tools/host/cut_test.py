#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Is there always a whole saved game? PC only, with tools/host/run.py's folders.

    tools/host/cut_test.py [--game bg|si] [--every N]

1. A game saved at place A. Then a save over it at place B, in which the power
   goes at one step on the card (a write, a removal): once for each step, or
   for each Nth one and the first and last ones of each file. After each cut
   the game starts again. The running game and the saved one must both be
   there, at A or at B.
2. The same for the very first save: a new game or the saved one.
3. The emergency save: an error in the engine, then a new start that loads it.
"""
import argparse
import concurrent.futures
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
p = argparse.ArgumentParser()
p.add_argument("--game", default="bg")
p.add_argument("--every", type=int, default=9)
a = p.parse_args()
WORK = os.path.join(ROOT, "host/run", f"cut-{a.game}")
RUN = os.path.join(ROOT, "tools/host/run.py")
A, B = {"bg": ("950 2200", "1000 1260"), "si": ("960 2400", "1000 1900")}[a.game]
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)


def run(name, lines, before=None):
    """One run in a copy of the folder of the run `before`; its log."""
    script = os.path.join(WORK, name + ".txt")
    open(script, "w").write(f"# args: --{a.game} --nomenu\ngame\n" + "\n".join(lines) + "\nleave\n")
    folder = os.path.join(ROOT, "host/run", f"cut-{a.game}-{name}")
    keep = []
    shutil.rmtree(folder, ignore_errors=True)
    if before:
        shutil.copytree(os.path.join(ROOT, "host/run", f"cut-{a.game}-{before}"), folder, symlinks=True)
        # The config has the old folder's name in it.
        os.remove(os.path.join(folder, "ultima7/exult.cfg"))
        keep = ["--keep"]
    os.rename(script, os.path.join(WORK, f"cut-{a.game}-{name}.txt"))
    r = subprocess.run([sys.executable, RUN, *keep, os.path.join(WORK, f"cut-{a.game}-{name}.txt")], capture_output=True, text=True)
    return r.returncode == 0, open(os.path.join(folder, "log.txt"), errors="replace").read(), folder


def after(name, n, first):
    """The start after a cut. first: there was no older save."""
    look = [f"here {B}" if first else f"here {A} {B}"]
    ok, log, folder = run(f"{name}-{n}-after", (["wait 200"] if first else look) + ([] if first else ["load 1"] + look), f"{name}-{n}")
    left = glob.glob(folder + "/ultima7/**/*.new", recursive=True)
    return ok and not left, " / ".join(re.findall(r"After a cut: \S*?([^/ ]+ (?:is|stays).*)", log) + re.findall(r"SCRIPT \d+: (OK.*|FAILED.*)", log)) + (f" LEFT {left}" if left else "")


def steps(log):
    return sum(int(x) for x in re.findall(r"(\d+) writes", log))


bad = 0
ok, log, _ = run("base", [f"tp {A} 0", "wait 300", "save 1"])
assert ok, log
ok, new, _ = run("none", [f"tp {B} 0", "wait 300", "save 1"], None)
assert ok, new
for name, before in (("over", "base"), ("first", None)):
    save = [f"tp {B} 0", "wait 300"]
    # Without a cut: how many steps, and the length of each file's part.
    ok, log, folder = run(name + "-whole", save + ["save 1"], before)
    game = os.path.getsize(glob.glob(folder + "/ultima7/*/gamedat/game.u7r")[0])
    sav = os.path.getsize(glob.glob(folder + "/ultima7/*/exult01*.sav")[0])
    ends = []
    for size in (game, sav):  # NAME.new, NAME, the removal of NAME.new
        ends += [(size + 12 + 16383) // 16384, (size + 16383) // 16384, 1]
    total, at = sum(ends), 0
    chosen = set(range(1, total + 1, a.every))
    for e in ends:
        chosen |= {at + 1, at + e}
        at += e
    chosen |= {total + 1}  # no cut

    def one(n):
        _, log, _ = run(f"{name}-{n}", save + [f"cut {n}", "save 1"], before)
        was_cut = "CUT:" in log
        good, text = after(name, n, name == "first")
        if was_cut != (n <= total):
            good, text = False, text + " WRONG NUMBER OF STEPS"
        for x in (f"{name}-{n}", f"{name}-{n}-after"):
            if good:
                shutil.rmtree(os.path.join(ROOT, "host/run", f"cut-{a.game}-{x}"))
        return good, f"{'PASS' if good else 'FAIL'} {name}, step {n} of {total}: {text}"

    with concurrent.futures.ThreadPoolExecutor(2) as ex:
        for good, text in ex.map(one, sorted(chosen)):
            bad += not good
            print(text, flush=True)

ok, log, folder = run("crash", [f"tp {B} 0", "wait 300", "crash"], "base")
said = 'saved as "Crash Save"' in log  # the error screen tells the player
bad += not said
print(f"{'PASS' if said else 'FAIL'} the error screen says where the game is saved")
saves = sorted(os.path.basename(x) for x in glob.glob(folder + "/ultima7/*/*.sav"))
ok, log, _ = run("crash-after", [f"here {A}", "load 0", f"here {B}", "load 1", f"here {A}"], "crash")
bad += not ok
print(f"{'PASS' if ok else 'FAIL'} emergency save: {saves}, " + " / ".join(re.findall(r"SCRIPT \d+: (OK.*|FAILED.*)", log)))
print(f"{bad} failed")
sys.exit(bad != 0)
