"""The four ADCs of a record against the size of the step. The trims are found on one step (stage 1 of fecal.py)
and the settings are checked on steps of 160 counts; this reads steps of 136 to 184 counts at one gain code, each
the mean of four places, and gives each ADC against the mean of the four.
usage: adcstep.py <frame> [V/div of a setting of the table; else /1 x1 gain 1000 as in stage 1]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); VDIV = float(sys.argv[2]) if len(sys.argv) > 2 else None
t0 = time.time(); KV = -6.18e-5; C0 = 8191.8
PH = {'a': 3, 'b': 0, 'c': 1, 'd': 2}                           # ADC -> sample of every four in the record
SIZES = (160, 166, 136, 144, 152, 160, 168, 176, 184, 166, 160)
cj = json.load(open(f'cal_frame{K}.json'))
cal = Cal(K); cal.settle = 4.0; out = []
try:
    if VDIV:
        t = [x for x in cj['table'] if x['vdiv'] == VDIV][0]
        att, st, g, S = t['att'], t['step'], t['code'], 32.0 / VDIV
    else:
        att, st, g = 1, 1, 0x1000
        S = [c for c in cj['curves']['1d'] if c[0] == g][0][1]
    cal.fe(att, st); cal.gain(g); ke = KV * S * att
    say(f'== frame {K}, /{att} x{st}, gain {g:04x}, {S:.0f} counts per volt: step wanted, read; each ADC against the mean, %')
    for n in SIZES:
        cal.ampl(int(round(C0 + n / S * (0x3fff - C0))))
        s = cal.stepm(n, reps=2, tol=max(0.3, 0.6 * abs(ke)), kest=ke)
        if s is None:
            say(f'   {n}: off scale'); continue
        dev = {x: (s[1][PH[x]] / s[0] - 1) * 100 for x in 'abcd'}
        say(f'   {n:3d}: {s[0]:7.2f} at {cal.amp:04x}   ' + '  '.join(f'{x} {dev[x]:+.3f}' for x in 'abcd')
            + f'   spread {max(dev.values()) - min(dev.values()):.3f}')
        out.append({'want': n, 'step': s[0], 'amp': cal.amp, 'dev': dev})
finally:
    json.dump({'frame': K, 'vdiv': VDIV, 'gain': g, 'rows': out}, open(f'adcstep_frame{K}' + (f'_{VDIV:g}' if VDIV else '') + '.json', 'w'), indent=1)
    cal.settle = 0.1; cal.leave(cj, t0); cal.close()
