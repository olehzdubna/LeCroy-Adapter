"""How well a reading of one gain code repeats: the step of one V/div setting of the table, read again and again
through two attenuator positions in turn (the readings of closure.py), with the time since the position changed.
usage: rep.py <frame> [V/div, default 0.002] [rounds, default 3] [readings in a row, default 4]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); VDIV = float(sys.argv[2]) if len(sys.argv) > 2 else 0.002
ROUNDS = int(sys.argv[3]) if len(sys.argv) > 3 else 3; ROW = int(sys.argv[4]) if len(sys.argv) > 4 else 4
KV = -6.18e-5; PLACES = (-3.0, -1.0, 1.0, 3.0); t0 = time.time()
cj = json.load(open(f'cal_frame{K}.json'))
ATTF = {int(k): v for k, v in cj['att'].items()}
DACV = {int(c, 16): v for c, v in json.load(open('caldac.json'))['volts'].items()}
t = [x for x in cj['table'] if x['vdiv'] == VDIV][0]; sh = t['Sh_target']; ke = KV * sh
ways = []                                       # (attenuator, level code, counts wanted), as closure.py picks them
for m in (1, 10, 100):
    for c, v in sorted(DACV.items()):
        n = sh * v / ATTF[m]
        if 100 <= n <= (170 if sh > 2500 else 200): ways.append((m, c, n))
ways = ways[-2:]
cal = Cal(K); cal.settle = 4.0; out = []
try:
    cal.gain(t['code'])
    say(f'== frame {K}, {VDIV:g} V/div (x{t["step"]}, gain {t["code"]:04x}): step, error against the table in %, seconds since the change')
    for r in range(ROUNDS):
        for m, c, n in ways:
            cal.fe(m, t['step']); cal.latch(GND); cal.ampl(c); tc = time.time(); row = []
            for i in range(ROW):
                s = cal.stepm(n, PLACES, tol=max(0.3, 0.6 * abs(ke)), kest=ke)
                if s is None:
                    row.append('off scale'); continue
                e = (s[0] / n - 1) * 100; dt = time.time() - tc
                row.append(f'{s[0]:.2f} {e:+.3f} ({dt:.0f} s)'); out.append((m, c, r, i, dt, s[0], n, e))
            say(f'   /{m} {c:04x}: ' + ';  '.join(row))
    for m, c, n in ways:
        e = [x[7] for x in out if x[0] == m]
        if len(e) > 1:
            mean = sum(e) / len(e); sd = (sum((x - mean) ** 2 for x in e) / (len(e) - 1)) ** 0.5
            say(f'   /{m}: {len(e)} readings, mean {mean:+.3f} %, sd {sd:.3f} %, {min(e):+.3f} to {max(e):+.3f}')
finally:
    json.dump(out, open(f'rep_frame{K}_{VDIV:g}.json', 'w'))
    cal.settle = 0.1; cal.leave(cj, t0); cal.close()
