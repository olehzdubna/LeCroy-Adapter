"""Does the /10 ratio follow the gain code or the level of the amplitude DAC? Frame 1, x1.
For a gain code and a level A: /1 with A against /10 with 10 A, the ground level at the same place in both,
three places 3 counts apart (the ADC non-linearity then averages out). Leaves 200 mV/div as before."""
import sys, time
from gcal import *
C0 = 8191.79; VFS = 1.0; KV = -6.16e-5
volts = lambda code: (code - C0) * VFS / (0x3fff - C0)
acode = lambda v: int(round(C0 + v * (0x3fff - C0) / VFS))
cal = Cal(1, n=100000); t0 = time.time(); ok = False
try:
    cal.latch(GND)
    for g, sh, As in ((0x258c, 1634.0, (0.04, 0.06, 0.08, 0.10)), (0x28a8, 1978.0, (0.04, 0.06, 0.08)),
                      (0x2c82, 2690.0, (0.03, 0.04, 0.05, 0.06))):
        cal.gain(g)
        for A in As:
            rs = []
            for d in (-3, 0, 3):
                row = []
                for att, v in ((1, A), (10, 10 * A)):
                    cal.fe(att, 1); a = acode(v); cal.ampl(a)
                    cal.centre(-sh * A / 2 + d, tol=1.0, kest=KV * sh)
                    s = cal.step(1)
                    row.append((s[0], s[0] / volts(a), a, s[2]))
                rs.append(row[0][1] / row[1][1])
                say(f'   gain {g:04x} A {A:.2f}: /1 {row[0][0]:.2f} at {row[0][2]:04x} (low {row[0][3]:.1f}), '
                    f'/10 {row[1][0]:.2f} at {row[1][2]:04x} (low {row[1][3]:.1f}) -> {rs[-1]:.4f}')
            say(f'== gain {g:04x} A {A:.2f} V: /10 = {sum(rs) / 3:.4f} ({min(rs):.4f} .. {max(rs):.4f})')
    ok = True
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
finally:
    cal.fe(10, 1); cal.gain(0x251f); cal.ampl(0x3fff)
    try: cal.centre(-80, tol=1.0, kest=-0.098)
    except Exception as e: say(f'** centre: {e}'); cal.offset(0x258d)
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4)))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
