"""Two steps of nearly the same size at one gain code, a small CAL level through /1 and a big one through /10,
at several places of the ADC range. The closure test found the pair 0.1 % apart at one place: is that the
line of the ADCs (it changes with the place) or the attenuator factor (it does not)?  usage: span.py <frame>"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); KV = -6.18e-5
cj = json.load(open(f'cal_frame{K}.json'))
ATTF = {int(k): v for k, v in cj['att'].items()}
DACV = {int(c, 16): v for c, v in json.load(open('caldac.json'))['volts'].items()}
SHIFT = (-24, -16, -8, 0, 8, 16, 24)
cal = Cal(K); t0 = time.time(); out = []
def one(m, c, n, sh, shift):
    cal.fe(m, 1); cal.ampl(c)
    for attempt in range(4):
        cal.centre(-n / 2 + shift, tol=1.0, kest=KV * sh)
        s = cal.step(2)
        if s is not None: return s[0], s[2]
    raise RuntimeError('off scale')
try:
    for vdiv, small, big in ((0.2, 0x2333, 0x3fff), (0.1, 0x2199, 0x2fff), (0.02, 0x2333, 0x3fff)):
        t = [x for x in cj['table'] if x['vdiv'] == vdiv][0]; sh = t['Sh_target']; cal.gain(t['code'])
        na, nb = sh * DACV[small], sh * DACV[big] / ATTF[10]; want = na / nb; dev = []
        say(f'   gain {t["code"]:04x}: CAL {small:04x} through /1 ({na:.1f} counts) against {big:04x} through /10 ({nb:.1f});'
            f' ratio from the tile figures {want:.5f}')
        for shift in SHIFT:
            a, la = one(1, small, na, sh, shift); b, lb = one(10, big, nb, sh, shift); a2, la2 = one(1, small, na, sh, shift)
            r = (a + a2) / 2 / b; d = (r / want - 1) * 100; dev.append(d)
            out.append((vdiv, shift, a, a2, b, la, lb, r, d))
            say(f'      from {la:7.1f}: {a:.3f}, {a2:.3f} against {b:.3f} from {lb:7.1f}: ratio {r:.5f} {d:+.3f} %;'
                f' the steps against the wanted {((a + a2) / 2 / na - 1) * 100:+.3f} %, {(b / nb - 1) * 100:+.3f} %')
        say(f'   -> mean {np.mean(dev):+.3f} %, {min(dev):+.3f} .. {max(dev):+.3f}, scatter {np.std(dev, ddof=1):.3f} %')
finally:
    json.dump(out, open(f'span_frame{K}.json', 'w'))
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
