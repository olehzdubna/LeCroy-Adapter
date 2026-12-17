"""Attenuator factors without the amplitude DAC's linearity: one CAL level, one gain code, two attenuator positions.
The step through the smaller attenuation (about 200 counts) is the big step. The same level through the next
attenuator is a small step of a tenth; it is put n times end to end over the span of the big step with the offset
DAC. So S = n s + (the gaps between the tiles), whatever the ADC's non-linearity, and the factor is S / s.
usage: att2.py <frame>. Leaves 200 mV/div as before."""
import sys, time, json
from gcal import *
K = int(sys.argv[1]) if len(sys.argv) > 1 else 1
KV = -6.18e-5; AT = {1: 1.0, 10: 9.86, 100: 97.2}; C0 = 8191.79
volts = lambda c: (c - C0) / (0x3fff - C0)
cal = Cal(K, n=100000); t0 = time.time(); res = []

def tile(big, small, st, g, a, sh, shift=0.0, n=10):
    cal.gain(g); cal.ampl(a); k = KV * sh
    cal.fe(big, st); S0 = sh * volts(a) / AT[big]
    cal.centre(-S0 / 2 + shift, tol=1.0, kest=k)
    b = cal.step(3)
    if b is None: raise RuntimeError('big step off scale')
    S, Lb, Hb = b[0], b[2], b[3]
    cal.fe(small, st)
    cal.centre((Lb + Hb) / 2 - S / 20, tol=3.0, kest=k); s0 = cal.step(1)[0]    # the small step, for the plan
    gap = (S - n * s0) / (n + 1)
    tgt = Lb + gap; rows = []
    for i in range(n):
        cal.centre(tgt, tol=0.6, kest=k)
        s = cal.step(2)
        if s is None: raise RuntimeError(f'tile {i} off scale')
        rows.append((s[2], s[3])); tgt = s[3] + gap
    cal.fe(big, st); cal.centre(Lb, tol=1.0, kest=k); b2 = cal.step(3)          # the big step again: drift
    sm = sum(h - l for l, h in rows) / n
    out = []
    for S_, L_, H_ in ((S, Lb, Hb), (b2[0], b2[2], b2[3])):
        C = (rows[0][0] - L_) + sum(rows[i + 1][0] - rows[i][1] for i in range(n - 1)) + (H_ - rows[-1][1])
        out.append(n + C / sm)
    f = sum(out) / 2
    say(f'   /{small} against /{big}, x{st}, gain {g:04x}, CAL {a:04x}: big {S:.3f} and {b2[0]:.3f} from {Lb:.1f}; small {sm:.3f} '
        f'({min(h - l for l, h in rows):.3f} .. {max(h - l for l, h in rows):.3f}); gaps {gap:+.2f} -> {out[0]:.4f}, {out[1]:.4f}; '
        f'plain ratio {S / sm:.4f}')
    res.append({'big': big, 'small': small, 'step': st, 'gain': g, 'amp': a, 'S': [S, b2[0]], 'low': Lb, 'tiles': rows, 'f': out})
    return f

try:
    cal.latch(GND)
    say('== /10 against /1')
    f10 = []
    for g, a, sh in ((0x28a8, 0x2333, 1978.0), (0x0000, 0x3999, 261.0), (0x1000, 0x3333, 314.0), (0x2c82, 0x21eb, 2690.0)):
        for shift in (0.0, 7.0):
            f10.append(tile(1, 10, 1, g, a, sh, shift))
    say(f'   /10 = {sum(f10) / len(f10):.4f} ({min(f10):.4f} .. {max(f10):.4f})')
    say('== /100 against /10')
    f100 = []
    for st, g, a, sh in ((1, 0x28a8, 0x3fff, 1978.0), (5, 0x1400, 0x3999, 2264.0), (1, 0x2c82, 0x3333, 2690.0)):
        for shift in (0.0, 7.0):
            f100.append(tile(10, 100, st, g, a, sh, shift))
    say(f'   /100 against /10 = {sum(f100) / len(f100):.4f} ({min(f100):.4f} .. {max(f100):.4f}); '
        f'/100 = {sum(f10) / len(f10) * sum(f100) / len(f100):.3f}')
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
    import traceback; traceback.print_exc(file=sys.stdout)
finally:
    json.dump(res, open(f'att2_frame{K}.json', 'w'), indent=1)
    cal.latch(GND); cal.fe(10, 1); cal.gain(0x251f); cal.ampl(0x3fff)
    try: cal.centre(-80, tol=1.0, kest=-0.098)
    except Exception as e: say(f'** centre: {e}'); cal.offset(0x258d)
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4)))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
