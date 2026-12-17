"""The CAL amplitude DAC (DAC E/1): the true level at a few codes, tied to the level at 0x3FFF (1.000 V).
Each level is put end to end over the span of a larger one (Cal.tile): 0.5, 0.25, 0.1 V against 1 V through /10,
then 0.05, 0.025, 0.01 V against 0.1 V through /1. One gain code for all. Writes caldac.json.
Second version: four starting places 2 counts apart (the 8-count pattern of the ADCs), and 4 s after every
change of the amplitude DAC (its level creeps by 0.1 % for 1 to 3 s).
usage: daccal.py <frame> <gain code for about 1980 counts per volt at the hybrid input, x1>"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); G = int(sys.argv[2], 16); SH = 1978.0; KV = -6.18e-5; C0 = 8191.79; VFS = 1.000
nom = lambda c: (c - C0) / (0x3fff - C0) * VFS
cal = Cal(K, n=100000); t0 = time.time(); res = {}; V = {0x3fff: VFS}; ok = False
cal.settle = 4.0
try:
    cal.latch(GND); cal.gain(G)
    for att, big, small, n in ((10, 0x3fff, 0x2fff, 2), (10, 0x3fff, 0x2800, 4), (10, 0x3fff, 0x2333, 10),
                               (1, 0x2333, 0x2199, 2), (1, 0x2333, 0x20cd, 4), (1, 0x2333, 0x2052, 10)):
        fs = []
        for shift in (-3.0, -1.0, 1.0, 3.0):
            r = cal.tile((att, 1, big), (att, 1, small), n, KV * SH, shift)
            fs += r['f']
            say(f'   /{att}: {big:04x} against {small:04x}, {n} tiles: big {r["S"][0]:.3f} and {r["S"][1]:.3f} from {r["low"]:.1f}; '
                f'small {r["s"]:.3f} ({r["lo"]:.3f} .. {r["hi"]:.3f}); gaps {r["gap"]:+.2f} -> {r["f"][0]:.4f}, {r["f"][1]:.4f}')
        f = sum(fs) / len(fs); V[small] = V[big] / f
        res[f'{small:04x}'] = {'against': f'{big:04x}', 'n': n, 'f': fs, 'volts': V[small]}
        say(f'== {small:04x}: {big:04x} / {f:.4f} ({min(fs):.4f} .. {max(fs):.4f}) = {V[small] * 1e3:.3f} mV; '
            f'the straight line gives {nom(small) * 1e3:.3f} mV: {(V[small] / nom(small) - 1) * 100:+.2f} %, '
            f'{(V[small] - nom(small)) / VFS * (0x3fff - C0):+.2f} codes')
    ok = True
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
    import traceback; traceback.print_exc(file=sys.stdout)
finally:
    json.dump({'frame': K, 'gain': G, 'vfs': VFS, 'c0': C0, 'date': time.strftime('%Y-%m-%d %H:%M'), 'ok': ok, 'version': 2,
               'volts': {f'{c:04x}': v for c, v in sorted(V.items())}, 'detail': res},
              open('caldac.json' if ok else 'caldac_fault.json', 'w'), indent=1)
    cal.latch(GND); cal.fe(10, 1); cal.gain(0x251f); cal.ampl(0x3fff)
    try: cal.centre(-80, tol=1.0, kest=-0.098)
    except Exception as e: say(f'** centre: {e}'); cal.offset(0x258d)
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4)))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
sys.exit(0 if ok else 1)
