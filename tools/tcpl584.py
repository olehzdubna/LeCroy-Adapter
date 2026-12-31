#!/usr/bin/env python3
"""tcpl584.py HOST [CHANNEL]: the LC584's trigger couplings (trig584 .. dc|ac|lfrej|hfrej|hf; docs/12 §11.47), the CAL output
on the channel's BNC (default 1), about a minute:
 1. levels: a 10 kHz square wave of 2 divisions with its middle at 0 and at +2 divisions: the highest and the lowest level that
    still triggers. Their middle must be the wave's with DC and HFREJ, and 0 at both places with AC, LFREJ and HF.
 2. filters: the distance between the two by frequency. A high-pass gives twice the wave's height at low frequencies, a low-pass
    less than it at high ones; from each the time constant and the corner frequency.
 3. marks: how long after the wave's rising edge the trigger comes (HFREJ: the filter's delay).
 4. sensitivity: the smallest wave at 1 MHz that triggers every time, the level in its middle.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the channel at 200 mV/div,
offset 0, the trigger on it, DC, level 0, and calbnc default."""
import math, os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

CPD, HEIGHT = 32, 2.0                           # counts a division; the wave, divisions
CPLS = ('dc', 'ac', 'lfrej', 'hfrej', 'hf')
SETTLE = {'dc': 0.05, 'hfrej': 0.05}            # the others' capacitors: 0.3 s
CENTRE = 0.1                                    # divisions a level's middle may be off


def main():
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    if len(sys.argv) < 2 or ch not in (1, 2, 3, 4):
        sys.exit(__doc__)
    bad, lower = 0, 0.3
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shot(ms=20):
            h = frame(s, 1000, 1 << (ch - 1), ms, 0, 50)
            return h if h['status'] & 1 else None

        def level(div, cpl):
            cmd(f'trig584 {ch} pos {div:.3f} {cpl}')

        def fires(div, cpl, n=3):
            level(div, cpl)
            return all(shot() is not None for _ in range(n))

        def wave(hz, offs, mv=400, vdiv='200m'):
            cmd(f'vert {ch} {vdiv} dc {offs} full')
            cmd(f'calbnc cal square {hz} {mv}')
            time.sleep(0.3)

        def limits(cpl, mid):
            """the lowest and the highest level that triggers, half the hysteresis taken off (trig584 adds it, but not for HF, where
            the comparator has none); None: none does"""
            level(mid, cpl)
            time.sleep(SETTLE.get(cpl, 0.3))
            on = next((mid + d for d in (0, 0.4, -0.4, 0.8, -0.8, 1.2, 0.2) if fires(mid + d, cpl)), None)
            if on is None:
                return None
            out = []
            for off in (mid - 3.2, mid + 3.2):
                x, far = on, max(-3.9, min(3.9, off))
                if fires(far, cpl):
                    out.append(far)
                    continue
                while abs(far - x) > 0.03:
                    m = (x + far) / 2
                    x, far = (m, far) if fires(m, cpl) else (x, m)
                out.append((x + far) / 2)
            return [v - (0 if cpl == 'hf' else lower) for v in out]

        for line in cmd('level584').splitlines():
            w = line.split()
            if w[0] == f'ch{ch}:' and 'hysteresis' in w:
                lower = float(w[w.index('hysteresis') + 1])
        cmd('trig584 edge')
        cmd('tb584 10 1000 exact 0 1234')
        try:
            wave(10000, -1)
            h = None
            for _ in range(3):
                level(0, 'dc')
                h = shot(100) or h
            d = h['data'][ch] if h else [0]
            if (max(d) - min(d)) / CPD < HEIGHT * 0.8:
                print(f'no signal on channel {ch}: is the CAL cable on its BNC?')
                return 1
            print(f'channel {ch}, half the hysteresis {lower:.3f} div')
            spans = {}
            for offs, mid in ((-1, 0), (1, 2)):
                wave(10000, offs)
                for cpl in CPLS:
                    want = mid if cpl in ('dc', 'hfrej') else 0
                    r = limits(cpl, want)
                    if r is None:
                        print(f'  middle at {mid:+d}, {cpl:5}: no trigger  <-- BAD')
                        bad += 1
                        continue
                    c = (r[0] + r[1]) / 2 - want
                    spans.setdefault(cpl, r[1] - r[0])
                    bad += abs(c) > CENTRE
                    print(f'  middle at {mid:+d}, {cpl:5}: triggers from {r[0]:+.2f} to {r[1]:+.2f} div, middle {c:+.3f} off'
                          + ('  <-- BAD' if abs(c) > CENTRE else ''), flush=True)
            if 'dc' not in spans:
                return 1
            less = HEIGHT - spans['dc']         # what the comparator's hysteresis takes from the wave's height
            for cpl, fs in (('hfrej', (20000, 50000, 100000, 200000, 500000)), ('lfrej', (500, 20000, 50000, 100000, 200000, 1000000)),
                            ('ac', (500, 2000000)), ('hf', (500, 2000000))):
                out = []
                for hz in fs:
                    wave(hz, -1)
                    r = limits(cpl, 0)
                    if r is None:
                        out.append(f'{hz / 1000:g} kHz no trigger')
                        continue
                    ratio, half = (r[1] - r[0] + less) / HEIGHT, 0.5 / hz
                    tau = half / 2 / math.atanh(ratio) if cpl == 'hfrej' and 0.05 < ratio < 0.97 else \
                        -half / math.log(2 / ratio - 1) if cpl == 'lfrej' and 1.03 < ratio < 1.97 else None
                    out.append(f'{hz / 1000:g} kHz {ratio:.2f}' + (f' ({tau * 1e6:.2f} us, {1 / (2000 * math.pi * tau):.0f} kHz)' if tau else ''))
                print(f'  {cpl:5}, height at the comparator / the wave\'s: ' + ', '.join(out), flush=True)
            wave(10000, -1)
            for cpl in CPLS:
                at = 1 if cpl == 'lfrej' else 0         # the edge's middle: this one sees it start from 0
                level(at, cpl)
                time.sleep(SETTLE.get(cpl, 0.3))
                for ns in (0.5, 10):
                    cmd(f'tb584 {ns} 1000 exact 0 1234')
                    got = []
                    for _ in range(20):
                        h = shot()
                        if h is None:
                            continue
                        d = h['data'][ch]
                        x = [i + d[i] / (d[i] - d[i + 1]) for i in range(len(d) - 1) if d[i] < 0 <= d[i + 1]]
                        if x:
                            got.append((h['trig_pos'] - min(x, key=lambda v: abs(v - h['trig_pos']))) * h['sample_ns'] * h['decim'])
                    if len(got) == 20:
                        print(f'  {cpl:5}: the trigger {st.median(got):+.2f} ns after the edge\'s middle, sd {st.pstdev(got):.2f}', flush=True)
                        break
                else:
                    print(f'  {cpl:5}: {20 - len(got)} of 20 triggers without a rising edge within 5 us  <-- BAD')
                    bad += 1
            cmd('tb584 10 1000 exact 0 1234')
            for cpl in ('dc', 'ac', 'hf'):
                least = None
                for div in (2, 1.5, 1.2, 1, 0.8, 0.6, 0.4, 0.3, 0.2):
                    wave(1000000, -div / 2, 50, f'{50 / div:.4g}m')
                    if not fires(0, cpl, 8):
                        break
                    least = div
                print(f'  {cpl:5}: triggers every time from {least} divisions on' if least else f'  {cpl:5}: not even with 2 divisions')
        finally:
            cmd('tb584 10 1072')
            print('end:', cmd(f'vert {ch} 200m dc 0 full').splitlines()[0], '|', cmd(f'trig584 {ch} pos 0 dc').splitlines()[0], '|',
                  cmd('calbnc default'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
