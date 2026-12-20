#!/usr/bin/env python3
"""vcheck584.py HOST: BNC 1 (record 1) against the CAL BNC's steady levels (latch 0x60 ground, 0x80 DAC E/1) through
the firmware's V/div table (vert), one CAL amplitude per range so the step is about 5 divisions. The levels in mV
are those measured on 2026-12-14 against the 1.000 V of code 0x3FFF (docs/chips/lc584/precision_dac.md §6).
Needs the CAL BNC cabled to BNC 1, lc584 init and the table (vcal584.py); writes DAC E address 1 and the
calibrator latch (bit 0 never), and leaves the 200 mV range with the square wave (docs/12 §11.18)."""
import os, re, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
from bbbcmd import Adapter  # noqa: E402

STEPS = [('5', 0x3fff, 1000.0), ('2', 0x3fff, 1000.0), ('1', 0x3fff, 1000.0), ('500m', 0x3fff, 1000.0),
         ('200m', 0x3fff, 1000.0), ('100m', 0x2fff, 500.86), ('50m', 0x2800, 250.55), ('20m', 0x2333, 100.206),
         ('10m', 0x2199, 49.965), ('5m', 0x20cd, 25.098), ('2m', 0x2052, 10.130)]
VDIV = {'5': 5, '2': 2, '1': 1, '500m': .5, '200m': .2, '100m': .1, '50m': .05, '20m': .02, '10m': .01,
        '5m': .005, '2m': .002}

def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out

def mean(a, n=3):
    ms = []
    for _ in range(n):
        out = cmd(a, 'lc584 acq 100000')
        m = re.search(r'ch1: (-?\d+)\.\.(-?\d+) .*?mean (-?[\d.]+)', out)
        if int(m.group(1)) <= -127 or int(m.group(2)) >= 126:
            raise SystemExit('off the scale: ' + out)
        ms.append(float(m.group(3)))
    return sum(ms) / n

with Adapter(sys.argv[1]) as a:
    cmd(a, 'tb584 10 1072')
    print('range   CAL code  CAL mV    ground    level    step counts  measured mV  error %')
    for rng, code, mv in STEPS:
        cmd(a, f'vert 1 {rng} dc -2.5 full')
        cmd(a, f'lc584 dac 2 1 {code:x}')
        cmd(a, 'lc584 calosc 60'); time.sleep(1.5); lo = mean(a)
        cmd(a, 'lc584 calosc 80'); time.sleep(3); hi = mean(a)
        got = (hi - lo) / 32 * VDIV[rng] * 1000
        print(f'{rng:>5}   {code:04x}   {mv:8.3f}  {lo:8.2f}  {hi:8.2f}  {hi - lo:8.2f}     {got:9.3f}   '
              f'{100 * (got / mv - 1):+6.2f}', flush=True)
    cmd(a, 'lc584 dac 2 1 3fff'); cmd(a, 'vert 1 200m dc -2.5 full'); cmd(a, 'lc584 calosc 0')
