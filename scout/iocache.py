#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scout tool: replay the file reads of an strace log through an LRU block cache.
Usage: scout/iocache.py <strace log of openat,read,_llseek,close>"""
import collections, re, sys
def replay(size, blk):
    lru = collections.OrderedDict(); fd = {}; miss = raw = ops = 0; last = None
    for l in open(sys.argv[1]):
        if (m := re.search(r'open(?:at)?\((?:AT_FDCWD, )?"([^"]*)".* = (\d+)', l)):
            fd[m[2]] = [m[1], 0]
        elif (m := re.search(r'_llseek\((\d+),.*\[(\d+)\], SEEK', l)) and m[1] in fd:
            fd[m[1]][1] = int(m[2])
        elif (m := re.search(r'\blseek\((\d+),.*\) = (\d+)', l)) and m[1] in fd:
            fd[m[1]][1] = int(m[2])
        elif (m := re.search(r' read\((\d+),.* = (\d+)$', l)) and m[1] in fd:
            name, pos = fd[m[1]]; n = int(m[2])
            fd[m[1]][1] = pos + n
            if "ultima7" not in name:
                continue
            raw += n
            for b in range(pos // blk, (pos + max(n, 1) - 1) // blk + 1):
                k = (name, b)
                if k in lru:
                    lru.move_to_end(k)
                else:
                    miss += blk; lru[k] = 1
                    if last != (name, b - 1):
                        ops += 1
                    last = (name, b)
                    while len(lru) * blk > size:
                        lru.popitem(last=False)
    return raw, miss, ops
for size in (64 << 10, 256 << 10, 1 << 20, 2 << 20, 4 << 20):
    raw, miss, ops = replay(size, 4096)
    print(f"cache {size >> 10:5d} KB: raw {raw / 1e6:.1f} MB, from the card {miss / 1e6:.1f} MB in {ops} runs")
