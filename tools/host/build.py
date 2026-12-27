#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Build the port for the PC, 32-bit, for tests: the same engine tree, patches
and port files as the badge build, with SDL 2 of the PC under it and no
display (tools/host/pc_sys.cc).

    taskset -c 10,11 tools/host/build.py [--skip=1-memory.patch] [output folder]

Result: <output folder>/ultima7, default host/pc.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
C = os.path.join(ROOT, "components/exult")
args = [a for a in sys.argv[1:] if not a.startswith("-")]
OUT = os.path.abspath(args[0]) if args else os.path.join(ROOT, "host/pc")
TREE = os.path.join(OUT, "engine")
os.makedirs(OUT, exist_ok=True)

skip = []  # to compare two games
for a in sys.argv[1:]:
    if a.startswith("--skip="):
        skip += ["--skip", a[7:]]
subprocess.run([sys.executable, os.path.join(ROOT, "tools/prepare_engine.py"), os.path.join(C, "exult"),
                os.path.join(C, "patches"), TREE, *skip],
               check=True)

folders = ["", "audio", "audio/midi_drivers", "conf", "files", "files/zip", "flic", "gamemgr", "gumps", "headers",
           "imagewin", "objs", "pathfinder", "shapes", "shapes/shapeinf", "usecode"]
inc = [f"-I{C}/port/engine_config", f"-I{C}/port/shim", f"-I{C}/port", f"-I{C}/port/flx", f"-I{C}/port/flx/data", f"-I{C}/port/flx/data/bg"]
inc += [f"-I{TREE}/{f}" for f in folders] + [f"-I{TREE}/server", f"-I{TREE}/tools", "-I/usr/include/SDL2"]
common = "-m32 -O2 -g -funsigned-char -fno-omit-frame-pointer -w -DNDEBUG -DHAVE_CONFIG_H -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -DU7_SCRIPT -DU7_ONE_CASE=true -DSDL_MAIN_HANDLED"
cxx = f"{common} -std=c++17 " + " ".join(inc)
engine = cxx + " -DSDL_PollEvent=u7_poll_event -DSDL_GetMouseState=u7_mouse_state"
data = '-DEXULT_DATADIR=\\"' + os.path.join(ROOT, "host/flx") + '\\"'

lines = [
    "ninja_required_version = 1.5",
    "rule cxx\n  command = g++ $flags -MMD -MF $out.d -c $in -o $out\n  depfile = $out.d\n  deps = gcc",
    "rule cc\n  command = gcc $flags -MMD -MF $out.d -c $in -o $out\n  depfile = $out.d\n  deps = gcc",
    "rule link\n  command = g++ -m32 -static-libstdc++ -static-libgcc $in -o $out $libs",
]
objs = []


def obj(source, flags, rule="cxx"):
    o = "obj/" + os.path.relpath(source, ROOT).replace("/", "_") + ".o"
    lines.append(f"build {o}: {rule} {source}\n  flags = {flags}")
    objs.append(o)


for s in open(os.path.join(TREE, "sources.txt")).read().split():
    flags = engine + " " + data if s != "exult.cc" else engine + " " + data + " -Dmain=u7_engine_main"
    if s.endswith("/MidiDriver.cpp"):
        flags += " -U__unix__ -U__unix"  # no /dev/sequencer, as on the badge
    obj(os.path.join(TREE, s), flags, "cc" if s.endswith(".c") else "cxx")
for s in ("u7_files.cc", "u7_imagewin.cc", "u7_no_ogg.cc", "u7_script.cc"):
    obj(os.path.join(C, "port", s), cxx)
obj(os.path.join(ROOT, "tools/host/pc_sys.cc"), cxx)
kit = f" -I{ROOT}/tools/host/shim -I{ROOT}/port-kit/components/tpk_audio/include"
obj(os.path.join(ROOT, "tools/host/pc_audio.cc"), cxx + kit)
obj(os.path.join(C, "port/sdl2_audio.c"), f"{common} -I{C}/port -I/usr/include/SDL2{kit}", "cc")
libs = f"-L{ROOT}/host/lib32 -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=__cxa_throw -lSDL2 -lz -lpthread"
lines.append("build ultima7: link " + " ".join(objs) + f"\n  libs = {libs}")
lines.append("default ultima7")
with open(os.path.join(OUT, "build.ninja"), "w") as f:
    f.write("\n".join(lines) + "\n")
k = ["-k", "0"] if os.environ.get("KEEP_GOING") else []
sys.exit(subprocess.run(["ninja", "-C", OUT, "-j2", *k]).returncode)
