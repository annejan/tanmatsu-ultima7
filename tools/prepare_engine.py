#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Make the source tree that is built: a copy of the parts of Exult that the
game needs, with components/exult/patches/*.patch applied in order of name.
The submodule itself stays as it is. Both the badge build (CMake) and the PC
tests (tools/host/build.py) build this tree.

    tools/prepare_engine.py <exult> <patches> <out> [--skip NAME.patch]

A file is written only when its text differs, so nothing is compiled twice.
<out>/sources.txt has the files to compile. A patch must fit exactly: after an
update of the submodule that moves the text, this stops.
"""
import os
import re
import subprocess
import sys
import tempfile

FOLDERS = ["", "audio", "audio/midi_drivers", "conf", "files", "files/sha1", "files/zip", "flic", "gamemgr", "gumps",
           "headers", "imagewin", "objs", "pathfinder", "shapes", "shapes/shapeinf", "usecode"]

# Only their headers.
HEADERS = ["server", "tools"]

# Not compiled. The reason is behind each.
LEFT_OUT = {
    "windrag.cc",                               # Windows
    "conf/xmain.cc", "files/rwregress.cc", "files/istring_test.cc",  # upstream's own tests
    "files/listfiles.cc",                       # port/u7_files.cc has U7ListFiles()
    "files/sdlrwopsistream.cc", "files/sdlrwopsostream.cc", "files/sdlrwopsstreambuf.cc",  # port/u7_files.cc
    "imagewin/imagewin.cc", "imagewin/save_screenshot.cc",           # port/u7_imagewin.cc
    "usecode/debugserver.cc", "usecode/ucdebugging.cc", "usecode/ucserial.cc",  # the usecode debugger
    "audio/OggAudioSample.cc",                  # port/u7_no_ogg.cc
}
LEFT_OUT_RE = re.compile(
    r"^imagewin/(scale_.*|Bilinear.*|PointScaler)\.(cc|cpp)$"  # port/u7_imagewin.cc
    r"|^audio/midi_drivers/(ALSA|CoreAudio|CoreMidi|FluidSynth|MT32Emu|Timidity|UnixSeq|Windows)")


def main():
    exult, patches, out = (os.path.abspath(p) for p in sys.argv[1:4])
    files = []
    for folder in FOLDERS + HEADERS:
        kind = r"\.h$" if folder in HEADERS else r"\.(cc|cpp|c|h|hpp)$"
        for name in sorted(os.listdir(os.path.join(exult, folder))):
            path = os.path.join(folder, name)
            if re.search(kind, name) and os.path.isfile(os.path.join(exult, path)):
                files.append(path)
    with tempfile.TemporaryDirectory() as tmp:
        for path in files:
            os.makedirs(os.path.dirname(os.path.join(tmp, path)), exist_ok=True)
            with open(os.path.join(exult, path), "rb") as a, open(os.path.join(tmp, path), "wb") as b:
                b.write(a.read())
        for name in sorted(os.listdir(patches)):
            if not name.endswith(".patch") or name in sys.argv[4:]:
                continue
            with open(os.path.join(patches, name), "rb") as f:
                r = subprocess.run(["patch", "-p1", "-F0", "--no-backup-if-mismatch", "-s"], stdin=f, cwd=tmp,
                                   capture_output=True, text=True)
            if r.returncode:
                sys.exit(f"{name} does not fit:\n{r.stdout}{r.stderr}")
        changed = 0
        for path in files:
            with open(os.path.join(tmp, path), "rb") as f:
                text = f.read()
            target = os.path.join(out, path)
            if os.path.exists(target):
                with open(target, "rb") as f:
                    if f.read() == text:
                        continue
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as f:
                f.write(text)
            changed += 1
    keep = set(files)
    for folder, _, names in os.walk(out):
        for name in names:
            path = os.path.relpath(os.path.join(folder, name), out)
            if path != "sources.txt" and path not in keep:
                os.remove(os.path.join(folder, name))
    sources = [p for p in files if re.search(r"\.(cc|cpp|c)$", p) and p not in LEFT_OUT and not LEFT_OUT_RE.search(p)]
    text = "\n".join(sources) + "\n"
    listing = os.path.join(out, "sources.txt")
    if not os.path.exists(listing) or open(listing).read() != text:
        with open(listing, "w") as f:
            f.write(text)
    print(f"Exult: {len(files)} files, {changed} written, {len(sources)} to compile")


main()
