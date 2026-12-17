"""Closure test of a finished table (cal_frame<k>.json): every V/div setting's gain code, measured again through
every attenuator position and CAL level of caldac.json that gives 100 to 200 counts. Each step is the mean over
four places 2 counts apart (Cal.stepm); 4 s pass after a change of the amplitude DAC. usage: closure.py <frame>"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); KV = -6.18e-5; PLACES = (-3.0, -1.0, 1.0, 3.0)
cj = json.load(open(f'cal_frame{K}.json'))
ATTF = {int(k): v for k, v in cj['att'].items()}
DACV = {int(c, 16): v for c, v in json.load(open('caldac.json'))['volts'].items()}
cal = Cal(K); cal.settle = 4.0; t0 = time.time(); out = []
try:
    for t in cj['table']:
        if not t.get('code'): continue
        sh = t['Sh_target']; cal.gain(t['code']); row = []; ke = KV * sh
        for m in (1, 10, 100):
            for c, v in sorted(DACV.items()):
                n = sh * v / ATTF[m]
                if not 100 <= n <= (170 if sh > 2500 else 200): continue
                cal.fe(m, t['step']); cal.latch(GND); cal.ampl(c)
                try:
                    s = cal.stepm(n, PLACES, tol=max(0.3, 0.6 * abs(ke)), kest=ke)
                except RuntimeError as e:               # the ground level cannot be placed: too much noise here
                    row.append(f'/{m} {c:04x}: no reading ({e})'); continue
                if s is None:
                    row.append(f'/{m} {c:04x}: off scale'); continue
                e = (s[0] / n - 1) * 100
                row.append(f'/{m} {c:04x}: {s[0]:.2f} {e:+.3f}'); out.append((t['vdiv'], m, c, s[0], n, e))
        say(f'   {t["vdiv"]:g} V (/{t["att"]} x{t["step"]}, gain {t["code"]:04x}): ' + ';  '.join(row))
    for key, name in ((2, 'by CAL level'), (1, 'by attenuator')):
        g = {}
        for x in out: g.setdefault(x[key], []).append(x[5])
        say(f'== {name}, mean error %: ' + ';  '.join(
            (f'{k:04x}' if key == 2 else f'/{k}') + f' {sum(v) / len(v):+.3f} ({len(v)})' for k, v in sorted(g.items())))
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
    import traceback; traceback.print_exc(file=sys.stdout)
finally:
    json.dump(out, open(f'closure_frame{K}.json', 'w'))
    cal.settle = 0.1
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
