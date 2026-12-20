#!/usr/bin/env python3
"""The LC584's V/div table from the gain calibration (cal_frame0..3.json) into the adapter, for vert and the wave
port (sw/model/lc584.c lc584_vert_set, docs/12 §11.14).

    vcal584.py HOST            vcal584 lines for every range, the ADC trims, then cal save (/sd/cal584.bin)
    vcal584.py HOST --dry      only print the lines

Each entry is the gain code, the offset code for 0 V at count 0 and the offset codes per division
(32 counts / the counts per offset step). A range the calibration has no zero code for (2 and 5 mV on some
inputs) takes it from the next range up on the same attenuator, and its slope scaled by the V/div; those lines
are marked. The table holds only with the trims of the four ADCs it was made with, so the trims of each
calibration go along (lc584 trim, which cal save keeps and lc584 init sets again). lc584 trim writes the
digitizers: run it after lc584 init. vcal584 and cal save have no bus access.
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('host')
    ap.add_argument('--dry', action='store_true', help='print the commands only')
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
    if a.dry:
        for line, note in lines:
            print(line + note)
        return
    with Adapter(a.host) as ad:
        for line, note in lines:
            rc, out = ad.cmd(line)
            if rc != 0:
                raise SystemExit(f'{line}: rc {rc}\n{out}')
        rc, out = ad.cmd('cal save')
        print(out.strip())
        if rc != 0:
            raise SystemExit(f'cal save: rc {rc}')
    print(f'{len(lines) - 4} entries and 4 sets of trims sent')


if __name__ == '__main__':
    main()
