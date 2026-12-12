#!/usr/bin/env python3
"""Reads rows recorded with PIRATES_D3D9METAL_KEYS (any number of files) and writes d3d9metal/prewarm.inc: a greedy cover,
one row per distinct vertex side (10 vertex words + layout) and per distinct pixel side (17 pixel words + blend, write
mask, formats; targetHasAlpha ignored). Usage: prewarm_cover.py keys1.txt [keys2.txt ...] > d3d9metal/prewarm.inc"""
import sys

def parts(row):
    t = row.split()
    n = int(t[27], 16)
    e = 28 + 4 * n
    vs, ps, lay, strides, pso = t[:10], t[10:27], t[27:e], t[e:e + 8], t[e + 8:e + 19]
    return (tuple(vs), tuple(lay), tuple(strides)), (tuple(ps), tuple(pso[:10]))

rows = []
for name in sys.argv[1:]:
    rows += [l.strip() for l in open(name) if l.strip()]
rows = list(dict.fromkeys(rows))
seenv, seenp, out = set(), set(), []
for r in rows:
    v, p = parts(r)
    if v not in seenv or p not in seenp:
        seenv.add(v); seenp.add(p); out.append(r)
print("// Fixed-function states for Prewarm (pipelines.mm): Direct3D state numbers, nothing from the game. Recorded with\n"
      "// PIRATES_D3D9METAL_KEYS over the headless scenes, reduced by prewarm_cover.py. Row format: see RecordKey.")
for r in out:
    print('"%s\\n"' % r)
sys.stderr.write("%d rows in, %d out\n" % (len(rows), len(out)))
