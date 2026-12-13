#!/usr/bin/env python3
"""The busiest functions of a speed run: funcs.py build/speed/SCENE.396.out build/speed/symbols.txt [N]"""
import sys, bisect, collections
out, symfile = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 25
syms = []
for l in open(symfile):
    p = l.rstrip('\n').split(' ', 2)
    if len(p) == 3 and p[1] in 'tTwW':
        syms.append((int(p[0], 16), p[2]))
syms.sort(); addrs = [a for a, _ in syms]
lines = open(out).read().split('\n')
row = {l.split()[0]: l.split()[1:] for l in lines[:lines.index('pcs')] if l.strip()}
n = len(row['frame_insns'])
by = collections.Counter(); cy = collections.Counter()
for l in lines[lines.index('pcs') + 1:]:
    if l.strip():
        pc, c, k = l.split()
        i = bisect.bisect_right(addrs, int(pc, 16)) - 1
        nm = syms[i][1] if i >= 0 else '?'
        by[nm] += int(c); cy[nm] += int(k)
ti = sum(by.values()); tc = sum(cy.values())
print('%d frames, %.0f insns and %.0f cycles a frame (%.2f cycles an instruction)' % (n, ti / n, tc / n, tc / ti))
for nm, c in by.most_common(top):
    print('%9.0f insns %5.1f%%  %9.0f cycles %5.1f%%  cpi %.2f  %s' % (c / n, c * 100 / ti, cy[nm] / n, cy[nm] * 100 / tc, cy[nm] / max(1, c), nm[:60]))
