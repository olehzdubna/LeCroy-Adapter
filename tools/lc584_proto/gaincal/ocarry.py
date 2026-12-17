"""The steps of the offset DAC of one input round the carry 0x1FFF -> 0x2000, read at 2 mV/div gain through /10
with the CAL BNC at its ground level (the cable noise is ten times smaller there).
usage: ocarry.py <frame> [gain code, hex] [passes]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); t0 = time.time()
cj = json.load(open(f'cal_frame{K}.json'))
G = int(sys.argv[2], 16) if len(sys.argv) > 2 else [t for t in cj['table'] if t['vdiv'] == 0.002][0]['code']
PASSES = int(sys.argv[3]) if len(sys.argv) > 3 else 6
CODES = list(range(0x1ff8, 0x2008))
cal = Cal(K); res = {}
try:
    cal.latch(GND); cal.ampl(0x2052); cal.gain(G); cal.fe(10, 5); time.sleep(0.5)
    lv = {c: [] for c in CODES}
    for p in range(PASSES):                     # up and down in turn, so a drift drops out of the differences
        for c in (CODES if p % 2 == 0 else CODES[::-1]):
            cal.offset(c, wait=0.06); x = cal.m(20000)
            if cal.sat(x): raise RuntimeError(f'off scale at {c:x}: {x[2]}..{x[3]}')
            lv[c].append(x[0])
    mean = {c: sum(v) / len(v) for c, v in lv.items()}
    sd = {c: (sum((x - mean[c]) ** 2 for x in v) / (len(v) - 1)) ** 0.5 for c, v in lv.items()}
    say(f'== frame {K}, /10 x5, gain {G:04x}, ground level, {PASSES} passes: code, level, sd of a reading')
    for c in CODES: say(f'   {c:04x}: {mean[c]:8.2f}  {sd[c]:.2f}')
    d = {c: [b - a for a, b in zip(lv[c - 1], lv[c])] for c in CODES[1:]}
    dm = {c: sum(v) / len(v) for c, v in d.items()}
    plain = [dm[c] for c in dm if c != 0x2000]; k = sum(plain) / len(plain)
    se = (sum((x - k) ** 2 for x in plain) / (len(plain) - 1)) ** 0.5
    say('   steps into each code, counts: ' + ', '.join(f'{c:04x} {dm[c]:+.2f}' for c in dm))
    say(f'   the 14 plain steps: mean {k:+.3f} counts (sd {se:.2f}); the step into 2000: {dm[0x2000]:+.2f} counts '
        f'= {dm[0x2000] / k:.2f} plain steps')
    res = {'frame': K, 'gain': G, 'passes': PASSES, 'levels': {f'{c:x}': v for c, v in lv.items()}, 'plain': k, 'plain_sd': se,
           'carry': dm[0x2000]}
except Exception as e:
    import traceback
    say(f'** stopped: {type(e).__name__}: {e}'); traceback.print_exc()
finally:
    if res: json.dump(res, open(f'ocarry_frame{K}.json', 'w'), indent=1)
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
