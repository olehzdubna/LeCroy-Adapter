#!/usr/bin/env python3
"""freqhp.py HOST CHANNEL GENERATOR [levels] [response] [limits]: the LC584's frequency response at 50 ohm, 1 MHz to 2 or 2.4 GHz, with sine
waves of an HP 8657B (tools/hp8657.py; GENERATOR as there) or a Racal 3271 (tools/racal3271.py; "racal," and as there), its RF output by a plain
cable on the channel's BNC. Half a minute each:
  levels    (the Racal, and only if asked for) its steps of 1 dB from -14 to -44 dBm at two frequencies, its frequency against the scope's clock
  response  10, 50 and 100 mV/div, full bandwidth, against 10 MHz; and the height at 10 MHz against the generator's level
  limits    the bandwidth limits, 200 and 25 MHz, against full bandwidth at the same frequency
The height is that of the sine of the known frequency that fits the samples best, at 2 GS/s: so it also counts above 1 GHz. Frequencies that fall
on the converters' own pattern (multiples of 250 MHz) are left out. The generators' levels are right within 1 dB, the Racal's above 1.2 GHz within 1.6; the cable's
own loss counts as the scope's. -14.5 dBm, 0.12 V peak to peak, go to the input, less at 10 mV/div; the output is off at the end. Needs lc584 init and the
wave port free (stop the screen first)."""
import math, os, statistics as st, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rfgen import generator, vpp  # noqa: E402
from sine584 import bench, db, wave  # noqa: E402

NS = 0.5                                        # a sample
REF = 10e6
MHZ = (1, 3, 30, 60, 80, 90, 100, 110, 130, 160, 200, 300, 400, 470, 600, 700, 800, 900, 970, 1030, 1100, 1200, 1300,
       1450, 1600, 1800, 1950, 2050, 2200, 2400)     # as far as the generator goes
VDIV = {0.01: -20.5, 0.05: -14.5, 0.1: -14.5}        # dBm: not more divisions, but where the generator's level is right
STEPS = (0.05, range(-14, -25, -1)), (0.005, range(-25, -45, -1))      # V/div, dBm
LIMITS = (5, 10, 20, 23, 26, 30, 40, 60, 100, 130, 160, 180, 200, 220, 260, 300, 400, 600)
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def corner(mhz, loss):
    """MHz where it first is 3 dB down; None: not within these"""
    for (f0, a), (f1, b) in zip(zip(mhz, loss), zip(mhz[1:], loss[1:])):
        if a > -3.01 >= b:
            return f0 + (f1 - f0) * (a + 3.01) / (a - b)
    return None


def main():
    parts = sys.argv[4:] or ['response', 'limits']
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or set(parts) - {'levels', 'response', 'limits'}:
        sys.exit(__doc__)
    ch = int(sys.argv[2])
    with bench(sys.argv[1], ch) as b, generator(sys.argv[3], limit=-14) as g:
        mhz = [f for f in MHZ if f * 1e6 <= g.top]

        def levels():
            freqs, r = (10e6, 970e6), {}
            for hz in freqs:
                for v, steps in STEPS:
                    b.scale(v)
                    for level in steps:
                        g.sine(hz, level)
                        r[hz, level] = db(b.height(hz, 3) * v / vpp(level))
            print('  what the scope sees against the level set, dB (from -25 dBm on at 5 mV/div)\n      dBm' + ''.join(f'{hz / 1e6:5g} MHz' for hz in freqs))
            for _, steps in STEPS:
                for level in steps:
                    print(f'  {level:7d}' + ''.join(f'{r[hz, level]:+9.2f}' for hz in freqs))
            for hz in freqs:
                for _, steps in STEPS:
                    x = [r[hz, level] for level in steps]
                    verdict(max(x) - min(x) < 1, f'{hz / 1e6:g} MHz, {steps[0]} to {steps[-1]} dBm: the steps are right within {max(x) - min(x):.2f} dB')
            b.scale(0.05)
            hz, ppm = 470e6, []
            g.sine(hz, -14.5)
            for _ in range(20):                 # how far its phase moves from one half of a record to the other
                d, ns = b.record(hz)
                half = len(d) // 2
                fade = np.hanning(half)
                turn = wave(d[half:], hz, ns, half * ns, fade) / wave(d[:half], hz, ns, 0, fade)
                ppm.append(math.atan2(turn.imag, turn.real) / (2 * math.pi * hz * half * ns * 1e-9) * 1e6)
            off = st.mean(ppm)
            verdict(abs(off) < 20, f'the frequency is {off:+.2f} ppm off by the scope\'s clock, +-{st.stdev(ppm) / len(ppm)**0.5:.2f}')

        def response():
            table = {}
            for v, level in VDIV.items():
                b.scale(v)
                g.sine(REF, level)
                ref = b.height(REF, 16)
                r = []
                for f in mhz:
                    g.sine(f * 1e6, level)
                    r.append(db(b.height(f * 1e6, 10) / ref))
                g.sine(REF, level)
                again = db(b.height(REF, 16) / ref)
                table[v] = r
                off = db(ref * v / vpp(level))
                verdict(abs(off) < 1.3 and abs(again) < 0.1,
                        f'{v * 1000:3g} mV/div, {level:5.1f} dBm: {off:+.2f} dB against the generator at 10 MHz; the same again at the end: {again:+.2f} dB')
            print('  dB against 10 MHz\n      MHz' + ''.join(f'{v * 1000:5g} mV' for v in VDIV))
            for k, f in enumerate(mhz):
                print(f'  {f:7g}' + ''.join(f'{table[v][k]:+8.2f}' for v in VDIV))
            for v in VDIV:
                c = corner(mhz, table[v])
                verdict(c is None or c >= 900, f'{v * 1000:3g} mV/div: 3 dB less at ' + (f'{c:.0f} MHz' if c else f'more than {mhz[-1]} MHz'))
                low = max((x for f, x in zip(mhz, table[v]) if f <= 300), key=abs)
                verdict(abs(low) < 1.5, f'             up to 300 MHz at most {low:+.2f} dB')

        def limits():
            v = 0.05
            r = {'full': [], '200m': [], '25m': []}
            for f in LIMITS:
                g.sine(f * 1e6, VDIV[v])
                for limit in r:
                    b.scale(v, limit)
                    r[limit].append(b.height(f * 1e6, 10))
            print(f'  the limits at {v * 1000:g} mV/div, dB against full bandwidth\n      MHz    200     25')
            loss = {limit: [db(x / y) for x, y in zip(r[limit], r['full'])] for limit in ('200m', '25m')}
            for k, f in enumerate(LIMITS):
                print(f'  {f:7g}' + ''.join(f'{x[k]:+7.2f}' for x in loss.values()))
            for limit, lo, hi in (('200m', 140, 280), ('25m', 20, 32)):
                c = corner(LIMITS, loss[limit])
                verdict(c is not None and lo < c < hi, f'{limit[:-1]} MHz: 3 dB less at ' + (f'{c:.1f} MHz' if c else 'none of these'))

        b.timebase(NS)
        b.scale(0.05)
        g.sine(REF, -14.5)
        g.on()                                  # and it stays on
        if b.height(REF, 2) * 0.05 < vpp(-14.5) / 4:
            print(f'no signal on channel {ch}: is the cable on its BNC?')
            return 1
        for part in parts:
            t = time.monotonic()
            print(part)
            {'levels': levels, 'response': response, 'limits': limits}[part]()
            print(f'  [{time.monotonic() - t:.0f} s]')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
