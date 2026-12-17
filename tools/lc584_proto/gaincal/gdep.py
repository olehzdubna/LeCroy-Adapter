"""The pair of span.py (a small CAL level through /1, a ten times bigger one through /10) at several gain codes
and step sizes, with 5 s of settling after every change of the amplitude DAC (relax.py). Does the ratio follow
the gain code, the size of the step, or neither?  usage: gdep.py <frame>"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); KV = -6.18e-5
cj = json.load(open(f'cal_frame{K}.json'))
ATTF = {int(k): v for k, v in cj['att'].items()}
DACV = {int(c, 16): v for c, v in json.load(open('caldac.json'))['volts'].items()}
SENS = {0x2000: 1032.6, 0x2400: 1431.7, 0x251f: 1576.9, 0x28a8: 1971.0, 0x2c00: 2570.0, 0x2e73: 3153.8}
PLAN = ((0x28a8, 0x2333, 0x3fff), (0x251f, 0x2333, 0x3fff), (0x2000, 0x2333, 0x3fff), (0x28a8, 0x2199, 0x2fff),
        (0x2e73, 0x2199, 0x2fff), (0x2400, 0x2333, 0x3fff), (0x2c00, 0x2199, 0x2fff))
cal = Cal(K); t0 = time.time(); out = []
def one(m, c, n, sh):
    cal.fe(m, 1); cal.latch(GND)
    if c != cal.amp: cal.ampl(c); time.sleep(5.0)
    for attempt in range(4):
        cal.centre(-n / 2 - 2 * attempt, tol=1.0, kest=KV * sh)
        s = cal.step(3)
        if s is not None: return s[0], s[2]
    raise RuntimeError('off scale')
try:
    for g, small, big in PLAN:
        sh = SENS[g]; cal.gain(g)
        na, nb = sh * DACV[small], sh * DACV[big] / ATTF[10]; want = DACV[small] * ATTF[10] / DACV[big]
        r = []
        for rnd in range(2):
            a, la = one(1, small, na, sh); b, lb = one(10, big, nb, sh); r.append((a, b, la, lb))
        a = np.mean([x[0] for x in r]); b = np.mean([x[1] for x in r]); d = (a / b / want - 1) * 100
        out.append((g, small, big, [list(x) for x in r], a / b, d))
        say(f'   gain {g:04x}: CAL {small:04x} through /1: {r[0][0]:.3f}, {r[1][0]:.3f} from {r[0][2]:.1f};  {big:04x} through /10:'
            f' {r[0][1]:.3f}, {r[1][1]:.3f} from {r[0][3]:.1f};  ratio {a / b:.5f}, tile figures {want:.5f}: {d:+.3f} %')
finally:
    json.dump(out, open(f'gdep_frame{K}.json', 'w'))
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
