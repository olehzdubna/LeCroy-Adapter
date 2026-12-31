#!/usr/bin/env python3
"""gen584.py HOST CHANNEL GENERATOR [odd] [bursts] [filters] [OUTPUT]: the LC584's trigger with a Rigol DG800/DG900 (tools/dg900.py; GENERATOR
as there: [USER@]COMPUTER), its output 1 (or OUTPUT) by a plain cable on the channel's BNC, the channel at 1 Mohm. 40 seconds (docs/12 §11.51):
  odd      a wave of 320 pulses of 200 ns, 1 us apart, with one of each kind that is not like the others: narrow, wide, low (a runt), slow to
           rise, missing, one too many. Each SMART trigger must find its own and nothing else, at the right place. Which one it was is
           told from the record: where in the wave it fits best
  bursts   hold-off with bursts of 50 pulses every 100 us, by a sequence's time stamps
  filters  the couplings' corner frequencies with sine waves
The generator gives +-0.4 V, 4 divisions at 200 mV/div, and is off at the end. Needs lc584 init and the wave port free (stop the screen first). Ends
with the trigger on the channel, DC, level 0, no hold-off."""
import math, os, re, socket, statistics as st, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from dg900 import Generator  # noqa: E402
from wavecat import frame, PORT, REQ_SEQ, ST_RETRY  # noqa: E402

DIV = 32                                        # counts
AMP = 0.4                                       # V, 2 divisions
PT = 20                                         # ns a point of the wave
PER, PULSES = 50, 320                           # points a period, periods
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def odd_wave():
    """the points, 0 to 1, and where in it, ns, something happens"""
    d, at = np.zeros(PER * PULSES), {}

    def put(k, start, n, high=1.0):
        d[k * PER + start:k * PER + start + n] = high
        return (k * PER + start - 0.5) * PT, (k * PER + start + n - 0.5) * PT       # rise, fall: half way between two points
    edges = [put(k, 5, 10) for k in range(PULSES)]
    for k in (20, 60, 100, 140, 180):
        d[k * PER:(k + 1) * PER] = 0
    at['narrow'] = put(20, 5, 5)[1]
    at['wide'] = put(60, 5, 20)[1]
    at['runt'] = put(100, 5, 10, 0.4)[1]
    at['after runt'] = edges[101][0]
    put(140, 14, 6)
    d[140 * PER + 5:140 * PER + 14] = np.arange(1, 10) / 10
    at['slow'] = (140 * PER + 11.5) * PT        # at 3/4 of the height
    at['after gap'] = edges[181][0]
    at['extra'] = put(220, 30, 10)[0]
    at['after extra'] = edges[221][0]
    at['gap'], at['runt missed'] = edges[179][0], edges[99][0]  # the last edges before them
    return d, at


class Place:
    """where in the wave a record was taken"""
    def __init__(self, points):
        self.w = np.interp(np.arange(len(points) * 2) / 2, np.arange(len(points)), points, period=len(points))      # each 10 ns
        self.f = np.fft.rfft(self.w)
        c = np.concatenate(([0], np.cumsum(np.concatenate((self.w, self.w)) ** 2)))
        self.c = c

    def of(self, rec):
        """ns from the wave's start to the record's first sample, how badly it fits there (rms) and how badly in the next best place"""
        n, m = len(self.w), len(rec)
        r = np.zeros(n)
        r[:m] = rec
        e = (np.sum(r * r) - 2 * np.fft.irfft(self.f * np.conj(np.fft.rfft(r)), n) + self.c[m:m + n] - self.c[:n]) / m
        e = np.sqrt(np.maximum(e, 0))
        i = int(np.argmin(e))
        away = np.abs((np.arange(n) - i + n // 2) % n - n // 2) > 20
        return i * 10, e[i], np.min(e[away])


def main():
    parts = [x for x in sys.argv[4:] if not x.isdigit()] or ['odd', 'bursts', 'filters']
    out = int(next((x for x in sys.argv[4:] if x.isdigit()), 1))
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or out not in (1, 2) or set(parts) - {'odd', 'bursts', 'filters'}:
        sys.exit(__doc__)
    ch, mask = int(sys.argv[2]), 1 << (int(sys.argv[2]) - 1)
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s, Generator(sys.argv[3], limit=1.0) as g:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n, wait=60):
            return [h for h in (frame(s, 1000, mask, wait, 0, 50) for _ in range(n)) if h['status'] & 1]

        def signal():
            """divisions from its bottom to its top, from a sine wave of 1 MHz: is it the generator, and the cable plain?"""
            g.sine(out, 1e6, -AMP, AMP)
            g.on(out)
            cmd('tb584 10 1000 exact 0 1234')
            cmd(f'trig584 {ch} pos 0 dc')
            for k in range(8):                  # its relay, and what it was doing before
                time.sleep(0.3)
                h = frame(s, 1000, mask, 60, 1, 50)     # untriggered too: what is there then?
                d = h['data'][ch]
                if h['status'] & 1:
                    break
                print(f'  {0.3 * (k + 1):.1f} s: no trigger, {min(d) / DIV:+.2f} to {max(d) / DIV:+.2f} divisions, output {out} is {g.ask(f":OUTP{out}?")}', flush=True)
            return (max(d) - min(d)) / DIV

        def odd():
            print('one odd pulse of each kind among 320')
            wave, at = odd_wave()
            g.points(out, wave.tolist(), 1e9 / PT, -AMP, AMP)
            time.sleep(0.5)
            place, whole = Place(wave), len(wave) * PT
            cmd('tb584 10 1000 exact 0 1234')

            def where(h):
                rec = (np.array(h['data'][ch], float) / DIV + 2) / 4
                first, fit, other = place.of(rec)
                return (first + h['trig_pos'] * h['sample_ns'] * h['decim']) % whole, fit, other
            cmd(f'trig584 {ch} pos 0 dc')
            fits = [where(h) for h in shots(20)]
            ok = len(fits) == 20 and max(x[1] for x in fits) < 0.12
            verdict(ok, f'the edge trigger: {len(fits)} of 20, the records fit the wave to {max((x[1] for x in fits), default=9):.3f} of its height at worst')
            if not ok:
                return
            # slope, level and upper level in divisions, type and limits, what it must find, and how long after the trigger comes. The
            # extra pulse gives two times that are too short, half a us apart: the trigger is always ready before the first
            for slope, lo, hi, kind, want, late in (
                    ('pos', 0, None, 'width lt 150', ('narrow',), 0), ('pos', 0, None, 'width gt 300', ('wide',), 0),
                    ('pos', 0, None, 'width lt 500 gt 300', ('wide',), 0), ('pos', 0, None, 'width lt 150 gt 300', ('narrow', 'wide'), 0),
                    ('neg', 0, None, 'width lt 500', ('extra',), 0), ('neg', 0, None, 'width gt 1200', ('after runt', 'after gap'), 0),
                    ('pos', 0, None, 'interval gt 1500', ('after runt', 'after gap'), 0), ('pos', 0, None, 'interval lt 700', ('extra',), 0),
                    ('pos', 0, None, 'dropout gt 1400', ('runt missed', 'gap'), 1400),
                    ('pos', -1.2, 1, 'runt', ('runt',), 0), ('pos', -1.2, 1, 'runt lt 300', ('runt',), 0), ('pos', -1, 1, 'slew gt 50', ('slow',), 0)):
                cmd('trig584 edge')
                if hi is not None:
                    cmd(f'trig584 upper {hi}')
                cmd(f'trig584 {ch} {slope} {lo} dc')
                cmd(f'trig584 {kind}')
                got = shots(20)
                found, off, wrong = {}, [], []
                for h in got:
                    t, fit, other = where(h)
                    e = {w: (t - at[w] - late + whole / 2) % whole - whole / 2 for w in at}
                    w = min(want, key=lambda x: abs(e[x]))
                    if abs(e[w]) < 60:
                        found[w] = found.get(w, 0) + 1
                        off.append(e[w])
                    else:
                        near = min(e, key=lambda x: abs(e[x]))
                        wrong.append(f'{t / 1000:.2f} us ({near} {e[near]:+.0f} ns)' if abs(e[near]) < 2500 else f'{t / 1000:.2f} us')
                verdict(len(got) == 20 and not wrong and set(found) == set(want), f'{slope} {kind}: {len(got)} of 20; ' +
                        ', '.join(f'{w} {n}x' for w, n in found.items()) + (f', {st.mean(off):+.0f} ns off, sd {st.pstdev(off):.0f}' if off else '') +
                        (f'; wrong: {", ".join(wrong[:4])}' if wrong else ''))
            cmd('trig584 edge')
            cmd(f'trig584 {ch} pos 0 dc')

        def bursts():
            print('hold-off, bursts of 50 pulses of 1 MHz every 100 us')
            g.pulse(out, 1e6, 200e-9, -AMP, AMP)
            g.burst(out, 50, 100e-6)
            time.sleep(0.3)
            cmd('trig584 edge')
            cmd(f'trig584 {ch} pos 0 dc')
            cmd('tb584 1 1000 exact 0 1234')

            def gaps(hold, count=100):
                """us between a sequence's triggers"""
                cmd(f'trig584 holdoff {hold}')
                cmd(f'seq584 {count}')
                end = time.monotonic() + 5
                while not frame(s, 1000, mask, 200, REQ_SEQ, 50, 0)['status'] & 1:
                    if time.monotonic() > end:
                        return []
                t = [float(x) for x in re.findall(r'^\d+ ([\d.]+) ms, adapter', cmd(f'seq584 times 1 {count}'), re.M)]
                return [(y - x) * 1e3 for x, y in zip(t, t[1:])]

            def show(x):
                n = {}
                for v in x:
                    n[round(v)] = n.get(round(v), 0) + 1
                k = sorted(n, key=lambda v: -n[v])
                return ', '.join(f'{v} us {n[v]}x' for v in k[:6]) + (f' and {len(k) - 6} others' if len(k) > 6 else '')
            x = gaps('off')
            verdict(len(x) == 99 and len({round(v) for v in x}) > 1, f'off: {show(x)}: on any pulse of a burst')
            # by time: after the first trigger always the first pulse of a burst; the time is longer than one, shorter than to the next one's end
            x = gaps('time 60000')
            verdict(len(x) == 99 and max((abs(v - 100) for v in x[2:]), default=9) < 0.05, f'60 us: {show(x[2:])}: the first pulse of each burst')
            # by events: n + 1 edges further, which may be in the next burst, or in the one after that
            for n in (49, 99, 50, 7):
                x = gaps(f'events {n}')
                bursts_on, k = divmod(n + 1, 50)
                want = {100 * bursts_on + k, 100 * (bursts_on + 1) + k - 50} if k else {100 * bursts_on}
                if n == 7:                      # sooner than the acquisition is ready: any multiple of 8 edges
                    want = {100 * b + e for b in range(6) for e in range(-49, 50) if (50 * b + e) % 8 == 0}
                verdict(len(x) == 99 and all(min(abs(v - w) for w in want) < 0.05 for v in x), f'{n} events: {show(x)}')
            cmd('seq584 off')
            cmd('trig584 holdoff off')

        def filters():
            print('the couplings, sine waves')            # the corners expected are those of channel 3, docs/12 §11.51
            lower = 0.3
            for line in cmd('level584').splitlines():
                w = line.split()
                if w[0] == f'ch{ch}:' and 'hysteresis' in w:
                    lower = float(w[w.index('hysteresis') + 1])
            cmd('trig584 edge')

            def height(hz):
                """of the wave in the records, divisions"""
                dt = max((x for x in (0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000) if x <= 1e7 / hz), default=0.5)
                cmd(f'tb584 {dt} 1000 exact 0 1234')
                cmd(f'trig584 {ch} pos 0 dc')
                r = []
                for h in shots(4):
                    t = 2 * np.pi * hz * np.arange(1000) * h['sample_ns'] * h['decim'] * 1e-9
                    m = np.stack((np.sin(t), np.cos(t), np.ones(1000)), 1)
                    c = np.linalg.lstsq(m, np.array(h['data'][ch], float), rcond=None)[0]
                    r.append(2 * math.hypot(c[0], c[1]) / DIV)
                return st.median(r) if r else 0

            def span(cpl, hz):
                """divisions between the highest and the lowest level that triggers"""
                wait = max(20, int(2500 / hz))
                cmd('tb584 1 1000 exact 0 1234')

                def fires(div):
                    cmd(f'trig584 {ch} pos {div:.3f} {cpl}')
                    return all(shots(1, wait) for _ in range(2))
                fires(0)
                time.sleep(0.05 if cpl in ('dc', 'hfrej') else 0.4)
                if not fires(0):
                    return 0
                ends = []
                for far in (-3.2, 3.2):
                    x = 0
                    while abs(far - x) > 0.02:
                        m = (x + far) / 2
                        x, far = (m, far) if fires(m) else (x, m)
                    ends.append((x + far) / 2)
                return ends[1] - ends[0]

            def wave(hz):
                """sets it; its height, below 1 kHz that at 1 kHz: a record of it would take long"""
                g.sine(out, max(hz, 1000), -AMP, AMP)
                time.sleep(0.05)
                tall = height(max(hz, 1000))
                if hz < 1000:
                    g.sine(out, hz, -AMP, AMP)
                    time.sleep(3 / hz)
                return tall
            tall = wave(10000)
            less = tall - span('dc', 10000)     # the comparator's hysteresis takes that off the wave
            print(f'  the wave is {tall:.2f} divisions high, half the hysteresis {less / 2:.2f} (level584: {lower:.2f})')
            for cpl, high, want, fs in (('hfrej', False, 40e3, (5e3, 20e3, 40e3, 60e3, 100e3)), ('lfrej', True, 49e3, (15e3, 30e3, 50e3, 80e3, 1e6)),
                                        ('ac', True, 5, (5, 10, 20, 1000)), ('dc', None, 0, (10, 1e6, 10e6, 60e6, 100e6)), ('hf', None, 0, (1e6, 10e6, 60e6, 100e6))):
                text, corners = [], []
                for hz in fs:
                    tall = wave(hz)
                    x = span(cpl, hz)
                    r = (x + (less if cpl != 'hf' else 0)) / tall if x and tall > 0.5 else 0
                    text.append(f'{hz / 1000:g} kHz {r:.2f}')
                    if high is not None and 0.2 < r < 0.95:
                        corners.append(hz * (math.sqrt(1 / r**2 - 1) if high else 1 / math.sqrt(1 / r**2 - 1)))
                fc = st.median(corners) if corners else 0
                ok = 0.6 * want < fc < 1.6 * want if high is not None else True
                verdict(ok, f'{cpl:5}: ' + ', '.join(text) + (f'; corner {fc:.4g} Hz, from {min(corners):.4g} to {max(corners):.4g}' if corners else ''))

        cmd('seq584 off')
        cmd('trig584 edge')
        cmd('trig584 holdoff off')
        cmd(f'vert {ch} 200m dc 0 full')
        try:
            tall = signal()
            print(f'{g.name} output {out}, channel {ch}: {tall:.2f} divisions')
            if abs(tall - 4) > 0.3:
                print(f'4.00 expected: is output {out} on this BNC, by a plain cable, the channel at 1 Mohm?')
                return 1
            for name in parts:
                t = time.monotonic()
                {'odd': odd, 'bursts': bursts, 'filters': filters}[name]()
                print(f'  [{time.monotonic() - t:.0f} s]')
        finally:
            g.off()
            for line in ('seq584 off', 'trig584 holdoff off', 'trig584 edge', 'tb584 10 1072'):
                cmd(line)
            print('end:', cmd(f'trig584 {ch} pos 0 dc').splitlines()[0], '| both outputs off')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
