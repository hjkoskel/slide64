#!/usr/bin/env python3
"""Compare the C64 car model with the original race engine.

Reads the probe output of the original (tests/physprobe_orig.c) and of the
C64 model (tests/physcompare.c), both driven through the same script on an
open field, and prints position, speed, heading and slip every 0.2 s plus
the position difference.  Usage: physcompare.py original.txt c64.txt
"""
import re, sys

def load(path):
    return [{k: float(v) for k, v in re.findall(r'(\w+) (-?[\d.]+)', line)}
            for line in open(path) if line.startswith(('t ', 'ticks'))]

def at(rows, t):
    return min(rows, key=lambda r: abs(r['t'] - t))

def speed(rows, t, w=0.2):
    a, b = at(rows, t - w), at(rows, t)
    return ((b['x'] - a['x']) ** 2 + (b['y'] - a['y']) ** 2) ** 0.5 / (b['t'] - a['t'])

orig, c64 = load(sys.argv[1]), load(sys.argv[2])
end = min(orig[-1]['t'], c64[-1]['t'])
print(' time ctl |  original: x     y    speed head  slip |    C64: x     y    speed head  slip')
diff = []
t = 0.2
while t <= end + 1e-9:
    a, b = at(orig, t), at(c64, t)
    diff.append(((a['x'] - b['x']) ** 2 + (a['y'] - b['y']) ** 2) ** 0.5)
    print('%5.1f %3d | %8.1f %5.1f %6.1f %5.0f %5.0f | %8.1f %5.1f %6.1f %5.0f %5.0f' % (
        t, a['ctl'], a['x'], a['y'], speed(orig, t), a['head'], a['slip'],
        b['x'], b['y'], speed(c64, t), b['head'], b['slip']))
    t += 0.2
print('position difference: mean %.1f px, max %.1f px over %.1f s' % (sum(diff) / len(diff), max(diff), end))
