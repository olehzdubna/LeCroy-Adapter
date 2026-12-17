"""The 1 kHz square wave of the CAL BNC against its two steady levels, in the setting as left (200 mV/div).
The reference value (1.000 V) was read on the square wave; the calibration uses the steady levels.
usage: sqcheck.py <frame> [records] [V/div of another setting of the table] [amplitude code, hex]"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); NREC = int(sys.argv[2]) if len(sys.argv) > 2 else 12
VDIV = float(sys.argv[3]) if len(sys.argv) > 3 else None
AMP = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0x3fff
TAG = f'_{VDIV:g}' if VDIV else ''
N = 100000; HALF = 50000
WIN = ((500, 2000), (2000, 5000), (5000, 10000), (10000, 15000), (15000, 20000), (20000, 30000), (30000, 40000), (40000, 49000))
cal = Cal(K, n=N); t0 = time.time(); out = {}
def setting(vdiv, amp):
    t = [x for x in json.load(open(f'cal_frame{K}.json'))['table'] if x['vdiv'] == vdiv][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(amp)
    g = cal.centre(-80, tol=1.0, kest=t.get('k'))
    say(f'   {vdiv:g} V/div: /{t["att"]} x{t["step"]}, gain {t["code"]:04x}, CAL {amp:04x}, ground at {g:.1f}')
def rec():
    acq(cal.lc, N)
    return np.array([((x >> 8) ^ 0x80) - 0x80 for x in cal.lc.buf(cal.r, 0, N)], dtype=float)
try:
    if VDIV: setting(VDIV, AMP)
    else: cal.ampl(0x3fff)
    s1 = cal.step(3)
    say(f'   steady levels: low {s1[2]:.3f}, high {s1[3]:.3f}, step {s1[0]:.3f}')
    cal.latch(0); time.sleep(0.3)
    acc = {True: [[] for _ in WIN], False: [[] for _ in WIN]}
    for i in range(NREC):
        y = rec(); mid = (y.max() + y.min()) / 2
        sm = np.convolve(y, np.ones(32) / 32, 'same') > mid
        e = np.flatnonzero(sm[1:] != sm[:-1]) + 1
        e = [int(x) for x in e if 64 < x < N - 64]
        say(f'   record {i}: {y.min():.0f}..{y.max():.0f}, edges at ' + ', '.join(str(x) for x in e))
        ed = []                                     # the edges, and those half a period before and after the record
        for x in e:
            up = bool(sm[min(N - 1, x + 64)])
            for p, u in ((x, up), (x - HALF, not up), (x + HALF, not up)):
                if not any(abs(p - q) < 64 for q, _ in ed): ed.append((p, u))
        for p, up in ed:
            for j, (a, b) in enumerate(WIN):
                if p + a >= 0 and p + b <= N:
                    acc[up][j].append(y[p + a:p + b].mean())
    rows = {}
    for up in (True, False):
        rows[up] = [float(np.mean(v)) if v else None for v in acc[up]]
        say(f'   {"high" if up else "low "} plateau, mean in the windows after the edge ('
            + ', '.join(f'{a / 100:g}-{b / 100:g}' for a, b in WIN) + ' us): '
            + ', '.join('-' if v is None else f'{v:.3f}' for v in rows[up]) + '  (' + ' '.join(str(len(v)) for v in acc[up]) + ' plateaus)')
    s2 = cal.step(3)
    say(f'   steady levels again: low {s2[2]:.3f}, high {s2[3]:.3f}, step {s2[0]:.3f}')
    st = (s1[0] + s2[0]) / 2
    say('   square wave, high minus low in each window, against the steady step: '
        + ', '.join('-' if None in (h, l) else f'{h - l:.3f} ({(h - l) / st * 100 - 100:+.2f} %)' for h, l in zip(rows[True], rows[False])))
    full = [(h, l) for h, l in zip(rows[True], rows[False]) if None not in (h, l)]
    w = [b - a for (a, b), h, l in zip(WIN, rows[True], rows[False]) if None not in (h, l)]
    amp = sum((h - l) * x for (h, l), x in zip(full, w)) / sum(w)
    say(f'   mean over the plateaus from 5 us after the edge: {amp:.3f} = steady step {(amp / st - 1) * 100:+.3f} %')
    out = {'steady': [s1[0], s2[0]], 'high': rows[True], 'low': rows[False], 'amp': amp, 'windows': WIN}
finally:
    json.dump(out, open(f'sqcheck_frame{K}{TAG}.json', 'w'), indent=1)
    if VDIV: setting(0.2, 0x3fff)
    cal.latch(0)
    say(f'   errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
