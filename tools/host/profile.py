#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""What a U7_PROFILE file of the PC build says.

    U7_PROFILE=/tmp/p tools/host/run.py script.txt; tools/host/profile.py /tmp/p [function that must be in the stack]

U7_PROFILE_LONG=1 keeps only the turns of the main loop that took long.
Two lists: time in a function itself, and in it with all that it calls."""
import collections
import os
import subprocess
import sys

exe = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../host/pc/ultima7")
stacks = [[a for a in line.split() if a not in ("(nil)", "0x0")] for line in open(sys.argv[1])]
addrs = sorted({a for s in stacks for a in s})
out = subprocess.run(["addr2line", "-Cfe", exe], input="\n".join(addrs), capture_output=True, text=True).stdout.split("\n")
name = {a: out[2 * i].split("(")[0][:70] for i, a in enumerate(addrs)}
stacks = [[name[a] for a in s] for s in stacks]
if len(sys.argv) > 2:
    stacks = [s[:max(i for i, n in enumerate(s) if sys.argv[2] in n) + 1] for s in stacks if any(sys.argv[2] in n for n in s)]
print(len(stacks), "samples")
for title, count in (("itself", collections.Counter(s[0] for s in stacks if s)),
                     ("with what it calls", collections.Counter(n for s in stacks for n in set(s)))):
    print(f"-- {title}")
    for n, c in count.most_common(22):
        print(f"{100 * c / len(stacks):5.1f}%  {n}")
