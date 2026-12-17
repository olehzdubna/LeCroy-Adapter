"""The noise of one input at the gains of 2 mV and 5 mV/div, through /1 and /10, with the CAL BNC at its ground
level: what a step of 160 counts has to share the scale with. usage: noise.py <frame>"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); t0 = time.time(); KV = -6.18e-5
cj = json.load(open(f'cal_frame{K}.json'))
cal = Cal(K); out = []
try:
    cal.latch(GND); cal.ampl(0x2052)
    for vdiv in (0.002, 0.005):
        t = [x for x in cj['table'] if x['vdiv'] == vdiv][0]
        cal.gain(t['code'])
        for m in (1, 10):
            cal.fe(m, t['step']); time.sleep(0.5)
            cal.centre(0, tol=8, kest=KV * t['Sh_target'])
            r = cal.look(f'{vdiv * 1e3:g} mV/div (x{t["step"]}, gain {t["code"]:04x}) through /{m}')
            x = [cal.m(20000) for _ in range(8)]
            lo = min(v[2] - v[0] for v in x); hi = max(v[3] - v[0] for v in x)
            say(f'      8 records of 20,000 samples: peaks {lo:.0f} to {hi:+.0f} counts from the mean')
            r.update(vdiv=vdiv, att=m, step=t['step'], gain=t['code'], lo=lo, hi=hi); out.append(r)
finally:
    json.dump(out, open(f'noise_frame{K}.json', 'w'), indent=1)
    cal.leave(cj, t0); cal.close()
