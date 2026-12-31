#!/usr/bin/env python3
"""freq584.py HOST CHANNEL GENERATOR [ranges] [limits] [ohm50] [OUTPUT]: the LC584's frequency response with sine waves of a Rigol
DG800/DG900 (tools/dg900.py; GENERATOR as there), its output 1 (or OUTPUT) by a plain cable on the channel's BNC. 40 seconds (docs/12 §11.54):
  ranges   every V/div from 2 mV to 10 V at 1 Mohm, 1 kHz to 100 MHz, against 1 kHz; and the height at 1 kHz against the generator's
  limits   the bandwidth limits, 200 and 25 MHz, against full bandwidth at the same frequency
  ohm50    only if asked for: some V/div at 50 ohm, where the cable ends as it should. +-0.5 V at the input at most
The height is that of the sine that fits the samples best, so noise and offset do not count. At 1 Mohm the cable's end is open: what comes back
from there meets a generator that is not quite 50 ohm, and the input's capacitance loads it. The generator itself is good to 0.3 dB up to 25 MHz,
0.5 dB to 40 MHz, 1 dB above. So only the difference between two V/div or limits is the scope's, not the curve. The generator gives up to +-5 V
and is off at the end. Needs lc584 init and the wave port free (stop the screen first)."""
import math, os, socket, statistics as st, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from dg900 import Generator  # noqa: E402
from wavecat import frame, PORT, REQ_FORCE  # noqa: E402

DIV, POINTS = 32, 4000                          # counts a division, points a record
VDIV = [m * 10**e for e in (-3, -2, -1, 0, 1) for m in (1, 2, 5)][1:-2]         # 2 mV .. 10 V
LOW, HIGH = (1e3, 1e4, 1e5, 1e6), (1e7, 2e7, 3e7, 5e7, 7e7, 1e8)
TOP = 2.0                                       # V peak to peak: the generator's most above 60 MHz
ATT = {'/1': VDIV[:5], '/10': VDIV[5:8], '/100': VDIV[8:]}       # the attenuator's positions at 1 Mohm
LIMITS = (1e6, 10e6, 15e6, 20e6, 23e6, 26e6, 30e6, 40e6, 60e6, 80e6, 100e6)
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def db(x):
    return 20 * math.log10(x) if x > 0 else -99


def name(hz):
    return f'{hz / 1e6:g}M' if hz >= 1e6 else f'{hz / 1e3:g}k'


def main():
    parts = [x for x in sys.argv[4:] if not x.isdigit()] or ['ranges', 'limits']
    out = int(next((x for x in sys.argv[4:] if x.isdigit()), 1))
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or out not in (1, 2) or set(parts) - {'ranges', 'limits', 'ohm50'}:
        sys.exit(__doc__)
    ch, mask = int(sys.argv[2]), 1 << (int(sys.argv[2]) - 1)
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s, Generator(sys.argv[3], limit=5.0) as g:
        base = [0]

        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def height(hz, n=6):
            """divisions from bottom to top of the sine of that frequency, over n records of 4 periods or more"""
            ns = 1 if hz >= 1e6 else 1e9 / hz * 4 / POINTS
            if ns != base[0]:
                cmd(f'tb584 {ns:g} {POINTS} exact 0 1234')
                base[0] = ns
            r = []
            for _ in range(n):
                h = frame(s, POINTS, mask, 60, REQ_FORCE, 50)
                d = np.array(h['data'][ch], float)
                if h['status'] & 8 or d.max() > 126 or d.min() < -127:
                    raise RuntimeError(f'{name(hz)}: status {h["status"]:x}, {d.min():g} to {d.max():g} counts')
                w = 2 * math.pi * hz * h['sample_ns'] * h['decim'] * 1e-9 * np.arange(len(d))
                c = np.linalg.lstsq(np.column_stack((np.ones(len(d)), np.cos(w), np.sin(w))), d, rcond=None)[0]
                r.append(2 * math.hypot(c[1], c[2]) / DIV)
            return st.mean(r)

        def tune(hz):
            g.retune(out, hz)
            time.sleep(0.03 + 3 / hz)

        def level(vpp, hz):
            g.sine(out, hz, -vpp / 2, vpp / 2)
            g.on(out)
            time.sleep(0.1)

        def ranges():
            print('dB against 1 kHz' + ' ' * 9 + ''.join(f'{name(f):>7}' for f in LOW[1:] + HIGH) + '   1 kHz: height against the generator')
            table = {}
            for v in VDIV:
                cmd(f'vert {ch} {v:g} dc 0 full')
                low = min((4 if v < 0.02 else 6) * v, 10)       # V; the generator's offset is good to 5 mV only
                high = min(low, TOP)            # what it still gives at the high frequencies
                level(low, LOW[0])
                ref = height(LOW[0])
                r = {}
                for f in LOW[1:] + HIGH[:1 if high < low else None]:
                    tune(f)
                    r[f] = db(height(f) / ref)
                if high < low:                  # it goes on from 10 MHz with the lower one
                    level(high, HIGH[0])
                    k = height(HIGH[0], 20)
                    for f in HIGH[1:]:
                        tune(f)
                        r[f] = r[HIGH[0]] + db(height(f, 20) / k)
                else:
                    tune(LOW[0])
                    again = db(height(LOW[0]) / ref)
                    if abs(again) > 0.05:
                        verdict(False, f'{v:g} V/div: 1 kHz at the end {again:+.2f} dB')
                table[v] = r
                gain = ref * v / low
                ok = abs(gain - 1) < 0.03 + 1.5e-3 / low        # the generator: 1 % + 1 mV
                verdict(ok, f'{v * 1000:5g} mV/div {low:6.3g} V ' + ''.join(f'{r[f]:+7.2f}' for f in LOW[1:] + HIGH) + f'   {100 * (gain - 1):+.1f} %')
            mids = {}
            for att, vs in ATT.items():
                mid = mids[att] = {f: st.median(table[v][f] for v in vs) for f in LOW[1:] + HIGH}
                print(f'  attenuator {att:5}        ' + ''.join(f'{mid[f]:+7.2f}' for f in mid))
                e = {(v, f): table[v][f] - mid[f] for v in vs for f in mid}
                v, f = max(e, key=lambda x: abs(e[x]))
                verdict(abs(e[v, f]) < (0.8 if v < 0.003 else 0.4), f'its V/div are alike within {abs(e[v, f]):.2f} dB, {v * 1000:g} mV/div at {name(f)}Hz')
                f = max(LOW[1:], key=lambda x: abs(mid[x]))
                verdict(abs(mid[f]) < 0.3, f'up to 1 MHz at most {mid[f]:+.2f} dB')

        def ohm50():
            print('at 50 ohm, dB against 1 kHz' + ' ' * 4 + ''.join(f'{name(f):>7}' for f in LOW[1:] + HIGH) + '   1 kHz: height against half the generator')
            try:
                for v in (0.01, 0.05, 0.1, 0.5):
                    vpp = min(10 * v if v > 0.02 else 8 * v, TOP)       # with nothing connected; half of it is at the input
                    g.off(out)
                    cmd(f'vert {ch} {v:g} dc50 0 full')
                    level(vpp, LOW[0])
                    ref = height(LOW[0])
                    r = []
                    for f in LOW[1:] + HIGH:
                        tune(f)
                        r.append(db(height(f) / ref))
                    gain = ref * v / (vpp / 2)
                    ok = abs(gain - 1) < 0.04 + 3e-3 / vpp and max(map(abs, r[:-1])) < 1.5 and abs(r[-1]) < 3       # 100 MHz: the generator's end
                    verdict(ok,
                            f'{v * 1000:5g} mV/div {vpp / 2:6.3g} V   ' + ''.join(f'{x:+7.2f}' for x in r) + f'   {100 * (gain - 1):+.1f} %')
            finally:
                g.off()
                cmd(f'vert {ch} 200m dc 0 full')

        def limits():
            v = 0.2
            print(f'the limits at {v * 1000:g} mV/div, dB against full bandwidth' + '\n           ' + ''.join(f'{name(f):>7}' for f in LIMITS))
            level(5 * v, LIMITS[0])
            r = {'full': [], '200m': [], '25m': []}
            for f in LIMITS:
                tune(f)
                for b in r:
                    cmd(f'vert {ch} {v:g} dc 0 {b}')
                    r[b].append(height(f, 10))
            cmd(f'vert {ch} {v:g} dc 0 full')
            print('  full/1M  ' + ''.join(f'{db(x / r["full"][0]):+7.2f}' for x in r['full']))
            loss = {b: [db(x / y) for x, y in zip(r[b], r['full'])] for b in ('200m', '25m')}
            for b in loss:
                print(f'  {b:9}' + ''.join(f'{x:+7.2f}' for x in loss[b]))
            corner = float(np.interp(3.01, [-x for x in loss['25m']], LIMITS))
            verdict(20e6 < corner < 32e6, f'25 MHz: 3 dB less at {corner / 1e6:.1f} MHz')
            verdict(-2.5 < loss['200m'][-1] < -0.1, f'200 MHz: {loss["200m"][-1]:+.2f} dB at 100 MHz')

        cmd('seq584 off')
        try:
            for part in parts:
                t = time.monotonic()
                {'ranges': ranges, 'limits': limits, 'ohm50': ohm50}[part]()
                print(f'  [{time.monotonic() - t:.0f} s]')
        finally:
            g.off()
            cmd(f'vert {ch} 200m dc 0 full')
            cmd('tb584 10 1072')
            print('both outputs off')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
