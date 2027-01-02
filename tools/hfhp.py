#!/usr/bin/env python3
"""hfhp.py HOST CHANNEL GENERATOR [marks] [small]: the LC584's edge trigger at high frequencies with the couplings DC, AC and HF (docs/12 §11.56), sine
waves of an HP 8657B or a Racal 3271 (GENERATOR as for tools/freqhp.py), its RF output by a plain cable on the channel's BNC, at 50 ohm. About a minute:
  marks   50 MHz to 1.3 GHz, 5 to 6 divisions: does the trigger come at the same place of the wave each time, how long after the rising edge's middle
          (within a period), and how much does that vary
  small   the smallest height in divisions at which it still does, by frequency; the V/div changes for it, not the generator
Each time 20 records of the trigger alone, level 0. A trigger on noise comes anywhere: what counts is the place, not that there was one.
HF has no hysteresis: below about 1 division/ns at the level it also takes falling edges, so its marks count from 100 MHz on.
-14.5 dBm, 0.12 V peak to peak, go to the input; the output is off at the end. Needs lc584 init and the wave port free (stop the screen first)."""
import cmath, math, os, statistics as st, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rfgen import generator, vpp  # noqa: E402
from sine584 import bench, DIV, wave  # noqa: E402

POINTS, NS, LEVEL, SHOTS = 2000, 0.5, -14.5, 20
CPLS = ('dc', 'ac', 'hf')
MARKS = (50, 100, 200, 300, 400, 470, 600, 700, 800, 900, 970, 1030, 1100, 1200, 1300)
SMALL = (100, 300, 470, 600, 800, 970, 1100, 1300)
HEIGHTS = (5.5, 4, 3, 2, 1.5, 1, 0.7, 0.5, 0.35, 0.25)
SURE = 0.6                                      # 20 places that have nothing to do with the wave come this close together once in 1300


def main():
    parts = sys.argv[4:] or ['marks', 'small']
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or set(parts) - {'marks', 'small'}:
        sys.exit(__doc__)
    ch, bad = int(sys.argv[2]), 0
    with bench(sys.argv[1], ch, f'trig584 {ch} pos 0 dc') as b, generator(sys.argv[3], limit=-14) as g:
        def scale(div):
            b.scale(vpp(LEVEL) / div)
            time.sleep(0.05)

        def couple(cpl):
            b.cmd(f'trig584 {ch} pos 0 {cpl}')
            time.sleep(0.02 if cpl == 'dc' else 0.3)        # the capacitor

        def places(mhz, every=True):
            """triggers of SHOTS; all there and at the same place of the wave; ns after the rising edge, its spread; the height.
            every False: no more shots once one is missing, for who wants to know only whether all are there"""
            z = []
            for _ in range(SHOTS):
                h = b.shot(20, 0)
                if h['status'] & 1:
                    ns = h['sample_ns'] * h['decim']
                    z.append(wave(np.array(h['data'][ch], float), mhz * 1e6, ns, -h['trig_pos'] * ns))
                elif not every:
                    break
            if len(z) < 2:
                return len(z), False, 0, 0, 0
            w, m = 2 * math.pi * mhz * 1e-3, sum(x / abs(x) for x in z) / len(z)
            near = min(abs(m), 1 - 1e-12)                   # how close together they come on the wave, 0 to 1
            return len(z), len(z) == SHOTS and near > SURE, cmath.phase(m) / w, math.sqrt(-2 * math.log(near)) / w, 2 * st.median(map(abs, z)) / DIV

        def marks():
            nonlocal bad
            scale(5.5)
            r = {}
            for cpl in CPLS:
                couple(cpl)
                for f in MARKS:
                    g.sine(f * 1e6, LEVEL)
                    r[cpl, f] = places(f)
            print('  after the edge, ns +- spread; "--": not at the same place (how many of 20 triggered)\n      MHz  div ' + ''.join(f'{c:>18}' for c in CPLS))
            for f in MARKS:
                line = ''
                for c in CPLS:
                    n, sure, late, sd, _ = r[c, f]
                    line += f'{late:+9.3f} +-{sd:5.3f} ' if sure else f'{"-- (" + str(n) + ")":>18}'
                print(f'  {f:7g} {max(r[c, f][4] for c in CPLS):4.1f} {line}')
            for c, first, upto in (('dc', 50, 600), ('ac', 50, 600), ('hf', 100, 1100)):
                top = 0
                for f in (f for f in MARKS if f >= first):
                    if not r[c, f][1]:
                        break
                    top = f
                bad += top < upto
                print(f'  {c}: with the wave up to {top} MHz{"" if top >= upto else "  <-- BAD"}')

        def small():
            r = {}
            for f in SMALL:
                g.sine(f * 1e6, LEVEL)
                for c in CPLS:
                    couple(c)
                    lo, hi, best = 0, len(HEIGHTS), None    # HEIGHTS[lo - 1] works, HEIGHTS[hi] does not
                    while lo < hi:
                        k = (lo + hi) // 2
                        scale(HEIGHTS[k])
                        _, sure, _, _, height = places(f, every=False)
                        if sure:
                            lo, best = k + 1, height
                        else:
                            hi = k
                    r[c, f] = best
            print('  the smallest height that triggers at the same place each time, divisions as measured\n      MHz' + ''.join(f'{c:>7}' for c in CPLS))
            for f in SMALL:
                print(f'  {f:7g}' + ''.join(f'{r[c, f]:7.2f}' if r[c, f] else f'{"none":>7}' for c in CPLS))

        b.cmd('trig584 edge')
        b.timebase(NS, POINTS)
        g.sine(MARKS[0] * 1e6, LEVEL)
        g.on()
        for part in parts:
            t = time.monotonic()
            print(part, flush=True)
            {'marks': marks, 'small': small}[part]()
            print(f'  [{time.monotonic() - t:.0f} s]', flush=True)
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
