#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scout tool: compile the files of one host build of Exult as RV32 objects, then
make one trial link, to measure code size for the ESP32-P4. Not a port build:
SDL, ogg and zlib headers are borrowed from the host, unresolved symbols are ignored.

Usage: taskset -c 11 scout/rv32-objects.py <host build folder> [-O2] [skip=regex]
Result: host/rv32-<name>/trial.elf and sizes on stdout. Restartable.
"""
import os, re, shlex, subprocess, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
b = os.path.abspath(sys.argv[1])
opt = next((a for a in sys.argv[2:] if a.startswith("-O")), "-Os")
skip = next((a[5:] for a in sys.argv[2:] if a.startswith("skip=")), None)
defs = [a for a in sys.argv[2:] if a.startswith("-D") or a.startswith("-U")]
out = os.path.join(root, "host", "rv32-" + os.path.basename(b) + ("" if opt == "-Os" else opt) + os.environ.get("TAG", ""))
os.makedirs(out + "/obj", exist_ok=True)
inc = root + "/host/rv32-inc"
os.makedirs(inc, exist_ok=True)
for h in ("SDL2", "ogg", "vorbis", "zlib.h", "zconf.h", "zlib_name_mangling.h", "png.h", "pngconf.h", "pnglibconf.h", "libpng16"):
    if os.path.exists("/usr/include/" + h) and not os.path.lexists(inc + "/" + h):
        os.symlink("/usr/include/" + h, inc + "/" + h)
tc = os.path.expanduser("~/.espressif/tools/riscv32-esp-elf/esp-15.2.0_20251204/riscv32-esp-elf/bin/riscv32-esp-elf-")
arch = ["-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f"]
common = arch + [opt, "-ffunction-sections", "-fdata-sections", "-w", "-D_GNU_SOURCE", "-DNDEBUG",
    "-U__INT32_TYPE__", "-D__INT32_TYPE__=int", "-U__UINT32_TYPE__", "-D__UINT32_TYPE__=unsigned int",
    "-DSDL_DISABLE_IMMINTRIN_H", "-isystem", inc, "-isystem", inc + "/SDL2"] + defs
# The sources: every .cc or .cpp below the game's folders that the platform can use.
std = os.environ.get("STD", "c++17")
dirs = ["files", "files/zip", "files/sha1", "conf", "data", "shapes", "shapes/shapeinf", "imagewin", "pathfinder",
        "gamemgr", "flic", "usecode", "audio", "audio/midi_drivers", "gumps", "objs", "server", "tools", "headers", "."]
cfg = ["-std=" + std, "-DHAVE_CONFIG_H", "-DHAVE_STDIO_H", "-DEXULT_DATADIR=\"/sd/ultima7/data\""] + ["-I" + os.path.join(b, d) for d in dirs if os.path.isdir(os.path.join(b, d))]
jobs = {}
for d in dirs:
    p = os.path.join(b, d)
    if d in ("tools", "headers", "data") or not os.path.isdir(p):
        continue
    for x in sorted(os.listdir(p)):
        if re.search(r"\.(cc|cpp|c)$", x):
            jobs[os.path.normpath(os.path.join(p, x))] = ("gcc" if x.endswith(".c") else "g++", cfg)
bad = re.compile(r"/(server)/|/expack|regress|/mtest/|scout_hook|ALSA|CoreAudio|CoreMidi|FluidSynth|MT32Emu|Timidity|UnixSeq|Windows|scale_hq|scale_xbr|istring_test|xmain|browser_test|soundtest_main")
n = f = 0
fails = []
objs = []
for p, (cc, keep) in sorted(jobs.items()):
    rel = os.path.relpath(p, b)
    if bad.search("/" + rel) or (skip and re.search(skip, rel)):
        continue
    n += 1
    o = out + "/obj/" + rel.replace("/", "_") + ".o"
    if not os.path.exists(o):
        r = subprocess.run([tc + cc] + keep + common + ["-c", p, "-o", o], capture_output=True, text=True, cwd=os.path.dirname(p))
        if r.returncode:
            fails.append(rel)
            open(o + ".err", "w").write(r.stderr)
            continue
    objs.append(o)
print(f"files {n}, failed {len(fails)}: {' '.join(fails)}")
print(subprocess.run([tc + "size", "-t"] + objs, capture_output=True, text=True).stdout.splitlines()[-1])
lk = subprocess.run([tc + "g++"] + arch + ["-nostartfiles", "-Wl,--gc-sections,-e,main,--unresolved-symbols=ignore-all,-Map=" + out + "/trial.map"]
    + objs + ["-o", out + "/trial.elf"], capture_output=True, text=True)
if lk.returncode:
    print("link:", *[l for l in lk.stderr.splitlines() if "note:" not in l][:5], sep="\n")
s = subprocess.run([tc + "size", "-A", out + "/trial.elf"], capture_output=True, text=True).stdout
tot = 0
for l in s.splitlines():
    w = l.split()
    if len(w) == 3 and re.match(r"\.(text|rodata|data|sdata|bss|sbss|eh_frame|gcc_except_table|init_array|srodata|tdata|tbss)", w[0]):
        print(w[0], w[1])
        if "bss" not in w[0]:
            tot += int(w[1])
print("flash image", tot)
