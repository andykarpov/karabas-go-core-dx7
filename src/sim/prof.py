#!/usr/bin/env python3
"""Flat profile of an iss --prof file (a pc sample every 256 instructions) by function, from the ELF symbols.
usage: prof.py ft2.elf prof.txt [N]"""
import bisect, subprocess, sys, collections, os
NM = os.path.expanduser("~/opt/xpack-riscv-none-elf-gcc-15.2.0-1/bin/riscv-none-elf-nm")
syms = []
for l in subprocess.run([NM, "-n", "--defined-only", sys.argv[1]], capture_output=True, text=True).stdout.split("\n"):
    p = l.split()
    if len(p) == 3 and p[1] in "tTwW":
        syms.append((int(p[0], 16), p[2]))
addrs = [a for a, _ in syms]
c = collections.Counter(); n = 0
for l in open(sys.argv[2]):
    pc = int(l.split()[0], 16); i = bisect.bisect_right(addrs, pc) - 1
    c[syms[i][1] if i >= 0 else "?"] += 1; n += 1
for f, k in c.most_common(int(sys.argv[3]) if len(sys.argv) > 3 else 25):
    print(f"{100.0 * k / n:6.2f}% {k * 256 / 1e6:9.2f}M  {f}")
