"""A step read again and again after one change: of the CAL amplitude DAC only, or of the attenuator relay only.
The position test (span.py) read the /1 step 0.05 % higher right after a stay at /10 with the big level: which
of the two changes leaves a tail?  usage: relax.py <frame>"""
import sys, time, json
import numpy as np
from gcal import *
K = int(sys.argv[1]); SH = 1576.9; G = 0x251f; KV = -6.18e-5 * SH
cal = Cal(K); t0 = time.time(); out = {}
def watch(name, secs, t_sw):
    rows = []
    while time.time() - t_sw < secs:
        t = time.time() - t_sw; s = cal.step(1)
        if s is None: say(f'   {name}: off scale'); break
        rows.append((round((t + time.time() - t_sw) / 2, 1), s[0], s[2]))
    out[name] = rows
    v = [r[1] for r in rows]; end = float(np.mean(v[-6:]))
    say(f'   {name}: {len(rows)} steps; settled {end:.3f} (last 6);  seconds after the change: step against the settled one, %')
    say('      ' + '  '.join(f'{r[0]:.0f}: {(r[1] / end - 1) * 100:+.3f}' for r in rows))
    say('      ground level: ' + '  '.join(f'{r[2]:.2f}' for r in rows[::3]))
    return end
def stay(secs):
    cal.latch(GND); time.sleep(secs)
try:
    cal.gain(G)
    say('== 1  /1, CAL 2333, after a long stay there')
    cal.fe(1, 1); cal.ampl(0x2333); cal.centre(-79, tol=1.5, kest=KV); watch('base /1 2333', 30, time.time())
    say('== 2  the DAC only: 20 s at code 3fff with the output at the ground level, then 2333 again')
    cal.ampl(0x3fff); stay(20); cal.ampl(0x2333); watch('/1 2333 after DAC 3fff', 45, time.time())
    say('== 3  the relay only: 20 s at /10, then /1 again (DAC stays at 2333)')
    cal.fe(10, 1); stay(20); cal.fe(1, 1); t = time.time(); cal.centre(-79, tol=1.5, kest=KV); watch('/1 2333 after /10', 45, t)
    say('== 4  /10, CAL 3fff, after 30 s there')
    cal.fe(10, 1); cal.ampl(0x3fff); t = time.time(); cal.centre(-80, tol=1.5, kest=KV); watch('/10 3fff', 30, t)
    watch('base /10 3fff', 20, time.time())
    say('== 5  the DAC only: 20 s at code 2333, then 3fff again')
    cal.ampl(0x2333); stay(20); cal.ampl(0x3fff); watch('/10 3fff after DAC 2333', 45, time.time())
    say('== 6  the relay only: 20 s at /1 with the output at the ground level, then /10 again (DAC stays at 3fff)')
    cal.fe(1, 1); stay(20); cal.fe(10, 1); t = time.time(); cal.centre(-80, tol=1.5, kest=KV); watch('/10 3fff after /1', 45, t)
finally:
    json.dump(out, open(f'relax_frame{K}.json', 'w'))
    cal.fe(10, 1); cal.gain(G); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=KV)
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
