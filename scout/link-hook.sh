#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Scout tool: finish the measuring build of Exult 1.12.1 (after build.sh and
# apply-hook.py): only the folders the game needs, with the heap counter linked in.
# Usage: scout/link-hook.sh [build folder]
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B=${1:-$ROOT/host/b32-upstream-v1.12.1}
cp "$ROOT"/scout/hook/scout_hook.* "$B/"
cd "$B"
[ -n "${QUICK:-}" ] || for d in files conf data shapes imagewin pathfinder gamemgr flic usecode audio gumps objs server; do
    taskset -c 11 make -j1 V=1 -C $d all >> make.log 2>&1
done
taskset -c 11 g++ -m32 -std=c++17 -O2 -g -DHAVE_CONFIG_H -D_REENTRANT -I. -Iheaders -Ifiles -Iimagewin -Ishapes -Iobjs -Iaudio -Igumps \
    -Iconf -Iusecode -I/usr/include/SDL2 -c scout_hook.cc -o scout_hook.o
taskset -c 11 make -j1 V=1 LIBS="$PWD/scout_hook.o -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free -static-libstdc++ -static-libgcc" exult >> make.log 2>&1
ls -la exult
