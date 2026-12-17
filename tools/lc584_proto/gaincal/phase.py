"""Two steps of nearly the same size (CAL 3fff through /10, CAL 2333 through /1) at one gain code, moved
through the ADC range one count at a time. gdep.py gave a pair ratio that follows the place of the step ends
modulo 8 counts: is there a pattern of 8 counts in the ADCs?  usage: phase.py <frame> [gain code, hex]"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); G = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x251f; KV = -6.18e-5
cj = json.load(open(f'cal_frame{K}.json'))
ATTF = {int(k): v for k, v in cj['att'].items()}
DACV = {int(c, 16): v for c, v in json.load(open('caldac.json'))['volts'].items()}
SH = {0x251f: 1576.9, 0x28a8: 1971.0}[G]
PLACES = list(range(-8, 9))
cal = Cal(K); t0 = time.time(); out = {}
try:
    cal.gain(G)
    for m, c in ((10, 0x3fff), (1, 0x2333)):
        n = SH * DACV[c] / ATTF[m]; rows = []
        cal.fe(m, 1); cal.latch(GND); cal.ampl(c); time.sleep(5.0)
        for p in PLACES:
            cal.centre(-n / 2 + p, tol=0.2, kest=KV * SH); s = cal.step(2)
            if s is None: say(f'   /{m} {c:04x} at {p}: off scale'); continue
            rows.append((p, s[0], s[2], s[3], s[1]))
        out[f'{m}'] = rows; mean = float(np.mean([r[1] for r in rows[:16]]))
        say(f'== /{m}, CAL {c:04x}, gain {G:04x}: wanted {n:.2f}, mean of 16 places {mean:.3f}')
        say('   place: low level, step, against the mean %;  the four ADCs against their own mean %')
        am = np.mean([r[4] for r in rows[:16]], axis=0)
        for r in rows:
            say(f'   {r[0]:+3d}: {r[2]:8.2f} {r[1]:8.3f} {(r[1] / mean - 1) * 100:+.3f}   '
                + ' '.join(f'{(a / b - 1) * 100:+.2f}' for a, b in zip(r[4], am)))
    a = {r[0]: r for r in out['1']}; b = {r[0]: r for r in out['10']}; want = DACV[0x2333] * ATTF[10] / DACV[0x3fff]
    d = [(p, (a[p][1] / b[p][1] / want - 1) * 100) for p in PLACES if p in a and p in b]
    say('== pair ratio against the tile figures, %, by place: ' + '  '.join(f'{p:+d}: {x:+.3f}' for p, x in d))
    say(f'   mean of 16 places {np.mean([x for p, x in d[:16]]):+.3f} %')
finally:
    json.dump(out, open(f'phase_frame{K}_{G:04x}.json', 'w'))
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
