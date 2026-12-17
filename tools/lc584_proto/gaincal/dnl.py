"""The amplitude DAC (DAC E/1) at its bit carries. Frame 1 at x5, gain 2e43 (16000 counts/V at the hybrid input).
CAL BNC at the steady level (latch 0x80); the offset DAC brings the level on scale; then the records at
codes c-16, c-1, c, c+15 in turn. The carry step (c-1 -> c) and the 15-code steps on both sides, in codes.
Carries up to 0x2e00 through /1 (1.953 counts per code), above through /10. Leaves 200 mV/div as before."""
import sys, time, json
import numpy as np
from gcal import *
C0 = 8191.79; LSB = 1.0 / (0x3fff - C0); KO = -0.9768; SH = 16000.0; ZERO = 8746; A10 = 9.86
cal = Cal(1, n=100000); t0 = time.time(); res = []

def put(code, att):
    """offset DAC so that the level of this code is near 0 counts"""
    cal.ampl(code)
    cal.offset(ZERO + (code - C0) * LSB / att / 61.8e-6, wait=0.4)
    for i in range(10):
        x = cal.m(20000)
        if not cal.sat(x) and abs(x[0]) < 20: return x[0]
        d = (150 if x[0] > 0 else -150) if cal.sat(x) else x[0]
        cal.offset(cal.o + d / -KO, wait=0.2)
    raise RuntimeError(f'put {code:x}: level {x[0]}')

try:
    cal.latch(VCC); cal.gain(0x2e43)
    for att, carries, reps in ((1, (0x2040, 0x2080, 0x2100, 0x2180, 0x2200, 0x2280, 0x2300, 0x2400, 0x2600, 0x2800, 0x2a00, 0x2c00, 0x2e00), 8),
                               (10, (0x2800, 0x2c00, 0x3000, 0x3400, 0x3800, 0x3c00), 12)):
        cal.fe(att, 5); cpc = SH * LSB / (A10 if att == 10 else 1)
        for c in carries:
            lev = put(c, A10 if att == 10 else 1)
            codes = (c - 16, c - 1, c, c + 15); L = {x: [] for x in codes}
            for r in range(reps):
                for x in (codes if r % 2 == 0 else codes[::-1]):
                    cal.ampl(x, wait=0.03); y = cal.m()
                    if cal.sat(y): raise RuntimeError(f'off scale at {x:x}')
                    L[x].append(y[0])
            a = {x: np.array(L[x]) for x in codes}
            d = [(a[codes[i + 1]] - a[codes[i]]) / cpc for i in range(3)]
            m = [float(np.mean(x)) for x in d]; e = [float(np.std(x) / np.sqrt(reps)) for x in d]
            say(f'   /{att} carry {c:04x}: below {m[0]:6.2f} (15)   carry {m[1]:+6.2f} +-{e[1]:.2f} (1)   above {m[2]:6.2f} (15)   '
                f'offset {cal.o:04x}, level {lev:.0f}')
            res.append({'att': att, 'carry': c, 'steps': m, 'err': e, 'offset': cal.o})
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
finally:
    json.dump(res, open('dnl.json', 'w'), indent=1)
    cal.latch(GND); cal.fe(10, 1); cal.gain(0x251f); cal.ampl(0x3fff)
    try: cal.centre(-80, tol=1.0, kest=-0.098)
    except Exception as e: say(f'** centre: {e}'); cal.offset(0x258d)
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4)))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
