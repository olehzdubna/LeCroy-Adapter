#!/usr/bin/env python3
"""The LC584's V/div table from the gain calibration (cal_frame0..3.json) into the adapter, for vert and the wave
port (sw/model/lc584.c lc584_vert_set, docs/12 §11.14).

    vcal584.py HOST            vcal584 lines for every range, the ADC trims, the VAR knots, then cal save
                               (/sd/cal584.bin)
    vcal584.py HOST --dry      only print the lines
    vcal584.py HOST --no-save  send them, without cal save (until the next lc584 init or reboot)

Each entry is the gain code, the offset code for 0 V at count 0 and the offset codes per division
(32 counts / the counts per offset step). A range the calibration has no zero code for (2 and 5 mV on some
inputs) takes it from the next range up on the same attenuator, and its slope scaled by the V/div; those lines
are marked. The table holds only with the trims of the four ADCs it was made with, so the trims of each
calibration go along (lc584 trim, which cal save keeps and lc584 init sets again). lc584 trim writes the
digitizers: run it after lc584 init. vcal584 and cal save have no bus access.

VAR (any V/div, docs/12 §11.20) takes, for each input and gain step (x1, x2, x5), the hybrid's sensitivity against
the gain code: the tuned codes of the table (to 0.05 %) and, between them, the sweep of every 1024th code (single
readings, 1 to 3 % off the tuned points in between). A sweep point closer than NEAR codes to a tuned one, or one
that would make the sensitivity fall, is left out. The zero code and the counts per offset step go along (kappa =
counts per step / sensitivity); where a tuned row has none (2 mV, and 5 mV on one input) they come from the sweep.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
from bbbcmd import Adapter  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
COUNTS_PER_DIV = 32
RANGES = {0.002: '2m', 0.005: '5m', 0.01: '10m', 0.02: '20m', 0.05: '50m', 0.1: '100m', 0.2: '200m',
          0.5: '500m', 1: '1', 2: '2', 5: '5'}


def entries(frame):
    """(range name, gain, zero, codes per div, note) for one front-end frame"""
    d = json.load(open(os.path.join(HERE, f'cal_frame{frame}.json')))
    assert d['frame'] == frame and d.get('ok'), f'cal_frame{frame}.json: not a finished calibration'
    rows = {r['vdiv']: r for r in d['table'] if r['vdiv'] in RANGES and r.get('code') is not None}
    out = []
    for vdiv, name in RANGES.items():
        r = rows.get(vdiv)
        if r is None:
            raise SystemExit(f'frame {frame}: no gain code for {name}V/div')
        note = ''
        zero, k = r.get('zero'), r.get('k')
        if zero is None or not k:
            ref = min((v for v, x in rows.items() if v > vdiv and x['att'] == r['att'] and x.get('zero') is not None
                       and x.get('k')), default=None)
            if ref is None:
                raise SystemExit(f'frame {frame}: no zero code for {name}V/div or above it on /{r["att"]}')
            zero, k = rows[ref]['zero'], rows[ref]['k'] * ref / vdiv
            note = f'  # zero and slope from {RANGES[ref]}V/div'
        out.append((name, int(r['code']), int(round(zero)), COUNTS_PER_DIV / k, note))
    return out


NEAR = 300                  # codes: a sweep point this close to a tuned one is left out
SWEEP = (3072, 13312)       # codes of the sweep where the sensitivity rises (flat below and above)


def interp(pts, code, i):
    """field i of the sweep points [(code, s, zero, kappa)] at code, linearly"""
    for a, b in zip(pts, pts[1:]):
        if a[0] <= code <= b[0]:
            return a[i] + (b[i] - a[i]) * (code - a[0]) / (b[0] - a[0])
    return pts[0][i] if code < pts[0][0] else pts[-1][i]


def knots(frame):
    """(att /10, att /100, {step: [(code, s, zero, kappa)]}) of one front-end frame"""
    d = json.load(open(os.path.join(HERE, f'cal_frame{frame}.json')))
    out = {}
    for step in (1, 2, 5):
        sweep = [(p[0], p[1], p[2]['zero'], p[2]['k'] / p[1]) for p in d['curves'][str(step)]]
        tuned = []
        for r in d['table']:
            if r['step'] != step or r.get('code') is None:
                continue
            code, s = int(r['code']), r['Sh']
            if r.get('zero') is not None and r.get('k'):
                tuned.append((code, s, r['zero'], r['k'] / s))
            else:
                tuned.append((code, s, interp(sweep, code, 2), interp(sweep, code, 3)))
        pts = sorted(tuned + [p for p in sweep if SWEEP[0] <= p[0] <= SWEEP[1] and
                              all(abs(p[0] - t[0]) >= NEAR for t in tuned)])
        tcodes = {t[0] for t in tuned}
        keep = []
        for p in pts:                           # rising codes and sensitivities; a tuned point wins
            while keep and p[1] <= keep[-1][1] and keep[-1][0] not in tcodes and p[0] in tcodes:
                keep.pop()
            if not keep or (p[0] > keep[-1][0] and p[1] > keep[-1][1]):
                keep.append(p)
        out[step] = keep
    return d['att']['10'], d['att']['100'], out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('host')
    ap.add_argument('--dry', action='store_true', help='print the commands only')
    ap.add_argument('--no-save', action='store_true', help='no cal save: the adapter keeps them in memory only')
    a = ap.parse_args()
    lines = []
    for frame in range(4):
        for name, gain, zero, per_div, note in entries(frame):
            lines.append((f'vcal584 {frame + 1} {name} {gain:x} {zero:x} {per_div:.2f}', note))
    for frame in range(4):
        with open(os.path.join(HERE, f'cal_frame{frame}.json')) as f:
            c = json.load(f)
        tg, to = c['di_gain'], c['di_offset']
        lines.append((f'lc584 trim {c["record"]} ' + ' '.join(f'{tg[x]:x} {to[x]:x}' for x in 'abcd'),
                      f'   # BNC {frame + 1}'))
    nvar = 0
    for frame in range(4):
        a10, a100, ks = knots(frame)
        lines.append((f'vvar584 {frame + 1} att {a10:.5f} {a100:.4f}', ''))
        for step, pts in ks.items():
            for code, s, zero, kappa in pts:
                lines.append((f'vvar584 {frame + 1} {step} {code:x} {s:.3f} {zero:.1f} {kappa:.5e}', ''))
                nvar += 1
    if a.dry:
        for line, note in lines:
            print(line + note)
        return
    with Adapter(a.host) as ad:
        for line, note in lines:
            rc, out = ad.cmd(line)
            if rc != 0:
                raise SystemExit(f'{line}: rc {rc}\n{out}')
        if not a.no_save:
            rc, out = ad.cmd('cal save')
            print(out.strip())
            if rc != 0:
                raise SystemExit(f'cal save: rc {rc}')
    print(f'{len(lines) - 8 - nvar} entries, 4 sets of trims and {nvar} VAR knots sent')


if __name__ == '__main__':
    main()
