#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Makes Exult's three data files from the submodule, as Exult's own Makefile
# does: exult.flx, exult_bg.flx and exult_si.flx, for /sd/ultima7/data on the
# card. Needs g++ and nothing else.
#
#   tools/make_flx.sh [folder]      (default: flx, which git ignores)
#
# The files are for your own card. They are not in this repository and not in
# the app's package: besides Exult's own work they have pictures, music and
# film of the games in them (README.md, "Exult's data files").
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "${1:-$root/flx}"
out=$(cd "${1:-$root/flx}" && pwd)
exult=$root/components/exult/exult
if [ ! -f "$exult/tools/expack.cc" ]; then
    echo "Exult is missing. Run: git submodule update --init components/exult/exult" >&2
    exit 1
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
f=$exult/files
g++ -std=c++17 -O1 -w -DHAVE_CONFIG_H -D_GNU_SOURCE "-DEXULT_DATADIR=\"\"" \
    -I"$root/components/exult/port/engine_config" -I"$exult" -I"$exult/files" -I"$exult/headers" \
    "$exult/tools/expack.cc" "$f"/{utils,U7obj,U7file,U7fileman,Flex,IFF,Flat,Table,listfiles,crc}.cc \
    -o "$tmp/expack"
cp -r "$exult/data" "$tmp/data"
cd "$tmp/data"
for list in bg/bg_paperdol.in bg/bg_mr_faces.in bg/introsfx_mt.in bg/introsfx_sb.in flx.in bg/flx.in si/flx.in; do
    "$tmp/expack" -i "$list" >/dev/null
done
# The checksums are in the headers that the app is built with.
for name in exult exult_bg exult_si; do
    cmp -s "$tmp/data/${name}_flx.h" "$root/components/exult/port/flx/data/${name}_flx.h" || {
        echo "$name.flx is not the one that the app was built for." >&2
        exit 1
    }
    cp "$tmp/data/$name.flx" "$out/"
done
ls -l "$out"/exult*.flx
