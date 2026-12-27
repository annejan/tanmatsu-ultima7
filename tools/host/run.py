#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Run the PC build (tools/host/build.py) headless with scripts of
port/u7_script.cc, and say what failed.

    tools/host/run.py [--exe host/pc/ultima7] [--game bg|si] [--limit SECONDS] [--keep] script.txt ...

The game data is data/bg and data/si (not in git), Exult's own files are in
host/flx. Each script gets its own folder host/run/<script>, laid out as on
the badge's card, with the config of a first start (port/u7_first_config.h).
The word "film" in a script's first line plays the intro and
fades; the others have neither.
--keep keeps the saved games of the run before. Two scripts run at a time.
A script passes when it comes to its end ("leave") without a line "FAILED",
an exception or a crash.
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
p = argparse.ArgumentParser()
p.add_argument("--exe", default=os.path.join(ROOT, "host/pc/ultima7"))
p.add_argument("--game")
p.add_argument("--limit", type=int, default=150)
p.add_argument("--keep", action="store_true")
p.add_argument("--tag", default="")
p.add_argument("scripts", nargs="+")
a = p.parse_args()


def run(script):
    name = os.path.splitext(os.path.basename(script))[0] + a.tag
    folder = os.path.join(ROOT, "host/run", name)
    home = os.path.join(folder, "ultima7")
    if not a.keep:
        shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(home, exist_ok=True)
    for link, target in (("data", "host/flx"), ("blackgate", "data/bg"), ("serpentisle", "data/si")):
        path = os.path.join(home, link)
        if link == "data":
            if not os.path.lexists(path):
                os.symlink(os.path.join(ROOT, target), path)
        else:
            os.makedirs(path, exist_ok=True)
            for n in ("static", "STATIC"):
                s = os.path.join(ROOT, target, n)
                if os.path.isdir(s) and not os.path.lexists(os.path.join(path, "static")):
                    # The engine asks in lower case only, as on the card.
                    os.makedirs(os.path.join(path, "static"))
                    for x in os.listdir(s):
                        os.symlink(os.path.realpath(os.path.join(s, x)), os.path.join(path, "static", x.lower()))
    text = open(os.path.join(ROOT, "components/exult/port/u7_first_config.h")).read()
    text = re.search(r'R"XML\((.*)\)XML"', text, re.S).group(1).replace("%s", home)
    first = open(script).readline()
    if "film" not in first:
        text = text.replace("<gameplay>", "<gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro>")
        # A fade draws as often as it can in its time: no number to compare.
        text = text.replace("<disable_fades>no", "<disable_fades>yes")
    cfg = os.path.join(home, "exult.cfg")
    if not (a.keep and os.path.exists(cfg)):
        open(cfg, "w").write(text)
    args = first[7:].replace("film", "").split() if first.startswith("# args:") else []
    if a.game:
        args = [f"--{a.game}" if x in ("--bg", "--si") else x for x in args]
    env = dict(os.environ, HOME=home, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               U7_SCRIPT_FILE=os.path.abspath(script), U7_OUT=folder)
    log = os.path.join(folder, "log.txt")
    start = time.time()
    with open(log, "wb") as f:
        try:
            code = subprocess.run([os.path.abspath(a.exe), "--nocrc", "-c", cfg, *args], cwd=folder, env=env, stdout=f,
                                  stderr=subprocess.STDOUT, timeout=a.limit).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
    text = open(log, errors="replace").read()
    bad = re.findall(r"^.*(?:FAILED|unknown command|xception|terminate called).*$", text, re.M)
    ok = code == 0 and not bad and "MARK leave" in text
    keep = re.findall(r"^(?:MARK|SUM|  (?:tick|paint|show|ahead|full|files|sound|answer)|SCRIPT|save|load|PICTURES).*$", text, re.M)
    return f"{'PASS' if ok else 'FAIL'} {name} ({code}, {time.time() - start:.0f} s, {log})\n" + "\n".join(
        "    " + x for x in (keep if ok else keep + bad)), ok


with concurrent.futures.ThreadPoolExecutor(2) as ex:
    results = list(ex.map(run, a.scripts))
print("\n".join(r[0] for r in results))
sys.exit(0 if all(r[1] for r in results) else 1)
