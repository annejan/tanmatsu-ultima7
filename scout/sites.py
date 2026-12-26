#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scout tool: sum the live heap blocks of a .sites file (scout_hook.cc) by calling function.
Usage: scout/sites.py <exe> <file.sites> [rows]"""
import collections, re, subprocess, sys
exe, f = sys.argv[1:3]
rows = int(sys.argv[3]) if len(sys.argv) > 3 else 25
agg = collections.defaultdict(lambda: [0, 0])
pcs = set()
recs = []
for l in open(f):
    w = l.split()
    recs.append((int(w[0]), [int(x, 16) if x != "(nil)" else 0 for x in w[1:]]))
    pcs.update(p for p in recs[-1][1] if p)
pcs = sorted(pcs)
out = subprocess.run(["addr2line", "-f", "-C", "-e", exe], input="\n".join(hex(p - 1) for p in pcs), capture_output=True, text=True).stdout.splitlines()
name = {p: out[2 * i] for i, p in enumerate(pcs)}
skip = re.compile(r"^(operator new|std::|__gnu|void std::|_M_|\?\?|__wrap|added|site_add|bool std|void\* )")
for n, ps in recs:
    ns = [name[p] for p in ps if p]
    ns = [x for x in ns if not skip.match(x)] or ["(library)"]
    k = " < ".join(re.sub(r"\(.*", "", x) for x in ns[:2])
    agg[k][0] += n
    agg[k][1] += 1
print("total", sum(n for n, _ in recs), len(recs))
for k, (n, c) in sorted(agg.items(), key=lambda x: -x[1][0])[:rows]:
    print(f"{n:10d} {c:7d}  {k}")
