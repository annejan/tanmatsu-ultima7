#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Scout tool: build one Exult version on the PC, inside a copy of its tree.
# Needs the m4 files ax_cxx_compile_stdcxx, ax_check_compile_flag and others (autoconf-archive)
# and ogg.m4 (libogg) in host/ when the host has no autoconf-archive.
# Usage: scout/build.sh <tree, e.g. upstream-v1.12.1> <32|64> [extra configure options]
# TAG=-name adds a suffix to the build folder. OPT and XCXX set the compiler flags.
# Result: host/b<bits>-<tree><TAG>/exult
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
tree=$1 bits=$2; shift 2
B=$ROOT/host/b$bits-$tree${TAG:-}
if [ ! -d "$B" ]; then
    mkdir -p "$B"
    git -C "$ROOT/$tree" archive HEAD | tar x -C "$B"
    mkdir -p "$B/m4"; cp "$ROOT"/host/*.m4 "$B/m4/"
    [ -z "${PATCH:-}" ] || patch -d "$B" -p1 < "$PATCH"
fi
cd "$B"
[ -f configure.ok ] || { autoreconf -i -I m4 > autoreconf.log 2>&1; touch configure.ok; }
ex=()
if [ "$bits" = 32 ]; then
    mkdir -p "$ROOT/host/lib32"
    for l in SDL2:libSDL2-2.0.so.0 SDL3:libSDL3.so.0 ogg:libogg.so.0 vorbis:libvorbis.so.0 \
        vorbisfile:libvorbisfile.so.3 z:libz.so.1 png16:libpng16.so.16 png:libpng16.so.16; do
        ln -sf /usr/lib/${l#*:} "$ROOT/host/lib32/lib${l%%:*}.so"
    done
    ex=(CC="gcc -m32" CXX="g++ -m32" LDFLAGS="-L$ROOT/host/lib32")
fi
[ -f Makefile ] || ./configure --disable-alsa --disable-fluidsynth \
    --disable-timidity-midi --disable-mt32emu --disable-nxbr --disable-all-hq-scalers \
    --with-sdl=sdl2 CXXFLAGS="${OPT:--O2 -g} ${XCXX:-}" CFLAGS="${OPT:--O2 -g}" "${ex[@]}" "$@" > configure.log 2>&1
taskset -c 11 make -j1 -k V=1 > make.log 2>&1 || true
ls -la exult data/*.flx
