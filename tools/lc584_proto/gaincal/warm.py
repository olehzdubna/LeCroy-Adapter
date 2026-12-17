"""Warm-up monitor: the step of 1.000 V through /10 x1 at one gain code (200 mV/div), every 30 s, until it has
stopped moving. usage: warm.py <frame> [gain code hex] [minutes at most]"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); G = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x251f
TMAX = (float(sys.argv[3]) if len(sys.argv) > 3 else 40) * 60
cal = Cal(K); t0 = time.time(); pts = []
try:
    cal.fe(10, 1); cal.gain(G); cal.ampl(0x3fff); cal.centre(-80, tol=0.3, kest=-0.098)
    while True:
        t = time.time() - t0; s = cal.step(2)
        if s is None or abs(s[2] + 80) > 0.5:           # keep the step on the same part of the ADC range
            cal.centre(-80, tol=0.3); continue
        pts.append((t, s[0], s[2], cal.o))
        line = f'   {time.strftime("%H:%M:%S")} {t / 60:5.1f} min: step {s[0]:.3f}, ground {s[2]:+.2f} at offset {cal.o:04x}'
        rec = [p for p in pts if p[0] >= t - 360]
        sl = None
        if t >= 420 and len(rec) >= 8:
            sl = np.polyfit([p[0] / 60 for p in rec], [p[1] for p in rec], 1)[0] / s[0] * 100
            line += f'; last 6 min {sl:+.4f} % per min'
        say(line)
        if sl is not None and abs(sl) < 0.004: say('   settled'); break
        if t > TMAX: say('   time limit'); break
        time.sleep(max(0, 30 - (time.time() - t0 - t)))
finally:
    json.dump(pts, open(f'warm_frame{K}.json', 'w'))
    cal.latch(0); say(f'   errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
