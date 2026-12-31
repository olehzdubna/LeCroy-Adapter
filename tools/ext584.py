#!/usr/bin/env python3
"""ext584.py HOST CHANNEL GENERATOR [levels] [ext5] [marks] [small] [smart] [ohm50]: the LC584's trigger on its EXT input (docs/12 §11.50, §11.52), with a Rigol
DG800/DG900 (tools/dg900.py; GENERATOR as there): output 1 on the channel's BNC, output 2 on EXT, by plain cables of the same length, the channel at
1 Mohm. Both outputs give the same signal at the same time, so the channel shows where on it the trigger was. A minute:
  levels   Ext, a triangle of +-1.1 V: the level at which it triggers, up and down, against the one set; the same with Window
  ext5     Ext5, a triangle of +-5 V; the first trigger after a change from Ext
  marks    square waves: how far the trigger mark is from the edge, from the channel and from EXT; up to 100 MHz
  small    the smallest signal, and the couplings' corners
  smart    one odd pulse of each kind among 320 (tools/gen584.py)
  ohm50    EXT on 50 ohm: half of the generator's voltage is left there. +-1.1 V from the generator, 6 mW
Levels are the generator's, known to 1 % and 5 mV. Both outputs are off at the end. Needs lc584 init and the wave port free (stop the screen first).
Ends with EXT at 1 Mohm, the trigger on the channel, DC, level 0."""
import math, os, socket, statistics as st, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from dg900 import Generator  # noqa: E402
from gen584 import odd_wave, Place, PT  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

PARTS = ('levels', 'ext5', 'marks', 'small', 'smart', 'ohm50')
TRI = 2000                                      # Hz, the triangle
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def crossings(d, level):
    """(place in samples, upwards) of a level, from a line through the samples around it"""
    out, r = [], 12
    s = np.sign(d - level)
    i = r
    while i < len(d) - r:
        if s[i - 1] != s[i] and s[i - r] * s[i + r - 1] < 0:
            k, c = np.polyfit(np.arange(i - r, i + r), d[i - r:i + r], 1)
            out.append(((level - c) / k, k > 0))
            i += r
        i += 1
    return out


def on_triangle(d, pos, dt, amp):
    """V where the triangle is at sample pos, and whether it goes up there; by times alone, so without the channel's gain and
    offset: its lowest point is half way from a falling crossing to the next rising one. None without them"""
    x = crossings(d, (np.max(d) + np.min(d)) / 2)
    low = next(((p[0] + q[0]) / 2 for p, q in zip(x, x[1:]) if not p[1] and q[1]), None)
    if low is None:
        return None
    t = ((pos - low) * dt * TRI) % 1            # periods after the lowest point
    return amp * (4 * t - 1 if t < 0.5 else 3 - 4 * t), t < 0.5


def main():
    parts = sys.argv[4:] or PARTS
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or set(parts) - set(PARTS):
        sys.exit(__doc__)
    ch, mask = int(sys.argv[2]), 1 << (int(sys.argv[2]) - 1)
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s, Generator(sys.argv[3], limit=5.0) as g:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n, wait=60):
            return [h for h in (frame(s, 1000, mask, wait, 0, 50) for _ in range(n)) if h['status'] & 1]

        def both(shape, *args):
            g.off()
            for out in (1, 2):
                getattr(g, shape)(out, *args)
            g.on(1, 2)
            g.together()
            time.sleep(0.4)

        def triangle(amp, vdiv):
            cmd(f'vert {ch} {vdiv} dc 0 full')
            both('ramp', TRI, -amp, amp)
            cmd('tb584 1000 1000 exact 0 1234')

        def seen(amp, n=5):
            """[(V, upwards)] of n triggers"""
            r = [on_triangle(np.array(h['data'][ch], float), h['trig_pos'], h['sample_ns'] * h['decim'] * 1e-9, amp) for h in shots(n)]
            return [x for x in r if x]

        def levels(src, amp, sets, part=1.0, tol=0.02):
            """part: of the generator's voltage that is at EXT"""
            cmd(f'trig584 {src} pos 0 dc')      # waits for the divider's relay: without that the first trigger may be anywhere
            for slope in ('pos', 'neg'):
                xs, ys, sd, wrong, far = [], [], [], 0, []
                for v in sets:
                    cmd(f'trig584 {src} {slope} {v}')
                    r = seen(amp)
                    wrong += sum(up != (slope == 'pos') for _, up in r) + 5 - len(r)
                    if r:
                        xs.append(v)
                        ys.append(st.median(x for x, _ in r) * part)
                        near = [x for x, _ in r if abs(x * part - ys[-1]) < 0.03 * amp]
                        sd.append(st.pstdev(near) * part)
                        far += [f'the {i + 1}. at {v:+g} V came at {x * part:+.2f} V' for i, (x, _) in enumerate(r) if abs(x * part - ys[-1]) >= 0.03 * amp]
                if len(xs) < 3:
                    verdict(False, f'{src} {slope}: triggers at {len(xs)} of {len(sets)} levels')
                    continue
                k, c = np.polyfit(xs, ys, 1)
                most = max(abs(y - x) for x, y in zip(xs, ys))
                verdict(not wrong and not far and abs(k - 1) < 0.03 and abs(c) < tol, f'{src} {slope}, {min(xs):+g} to {max(xs):+g} V: {k:.4f} of the level set {c * 1e3:+.0f} mV, '
                        f'at most {most * 1e3:.0f} mV off; from one to the next {max(sd) * 1e3:.1f} mV rms' + (f'; {wrong} missing or on the other slope' if wrong else '') + (f'; far off: {", ".join(far)}' if far else ''))

        def part_levels():
            print('Ext, levels, a triangle of +-1.1 V')
            triangle(1.1, '500m')
            levels('ext', 1.1, (-1, -0.7, -0.35, 0, 0.35, 0.7, 1))
            for v, size in ((0, 0.5), (0.2, 0.3)):
                cmd(f'trig584 ext win {v} dc {size}')
                r = seen(1.1, 16)
                up, down = [x for x, u in r if u], [x for x, u in r if not u]
                ok = len(up) + len(down) == 16 and up and down and abs(st.median(up) - v - size) < 0.05 and abs(st.median(down) - v + size) < 0.05
                verdict(ok, f'Window {v} +- {size} V: {len(up)}x upwards' + (f' at {st.median(up):+.3f} V' if up else '') + f', {len(down)}x downwards' +
                        (f' at {st.median(down):+.3f} V' if down else ''))

        def part_ext5():
            print('Ext5, levels, a triangle of +-5 V')
            triangle(5, '2')
            levels('ext5', 5, (-4.5, -3, -1.5, 0, 1.5, 3, 4.5), tol=0.1)
            first = []                          # the first trigger after the divider's relay moved
            for _ in range(12):
                cmd('trig584 ext pos 0 dc')
                shots(1)
                cmd('trig584 ext5 pos 3 dc')
                first += seen(5, 1)
            off = [v - 3 for v, up in first if up]
            verdict(len(off) == 12 and max(map(abs, off)) < 0.25, f'from Ext to Ext5 at +3 V, the first trigger: {len(off)} of 12 upwards' +
                    (f', {min(off) * 1e3:+.0f} to {max(off) * 1e3:+.0f} mV off' if off else ''))
            cmd(f'trig584 ext pos 0 dc')

        def part_marks():
            print('the mark, square waves of 1 MHz')

            def mark(up, n=30):
                r = []
                for h in shots(n):
                    d = np.array(h['data'][ch], float) * (1 if up else -1)
                    i = np.nonzero((d[:-1] < 0) & (d[1:] >= 0))[0]
                    if len(i):
                        x = i + d[i] / (d[i] - d[i + 1])
                        r.append((h['trig_pos'] - x[np.argmin(abs(x - h['trig_pos']))]) * h['sample_ns'] * h['decim'])
                return r
            for src, amp, vdiv in (('ext', 0.4, '200m'), ('ext5', 2, '1')):
                cmd(f'vert {ch} {vdiv} dc 0 full')
                both('square', 1e6, -amp, amp)
                cmd('tb584 0.5 1000 exact 0 1234')
                for slope in ('pos', 'neg'):
                    out = {}
                    for x in (str(ch), src):
                        cmd(f'trig584 {x} {slope} 0 dc')
                        out[x] = mark(slope == 'pos')
                    if min(map(len, out.values())) < 30:
                        verdict(False, f'{slope}: {[len(x) for x in out.values()]} of 30 with an edge')
                        continue
                    d = st.median(out[src]) - st.median(out[str(ch)])
                    verdict(abs(d) < 1 and st.pstdev(out[src]) < 0.5, f'{src} {slope}: the trigger is {d:+.2f} ns after where the channel has it, sd {st.pstdev(out[src]):.2f}'
                            f' (channel {st.pstdev(out[str(ch)]):.2f}); a cable 20 cm longer at EXT is +1 ns')
            cmd(f'vert {ch} 200m dc 0 full')
            cmd('trig584 ext pos 0 dc')
            n = {}
            for hz in (1e6, 10e6, 30e6, 60e6, 100e6):
                both('sine', hz, -0.4, 0.4)
                n[hz] = len(shots(10))
            verdict(min(n.values()) == 10, 'sine waves of +-0.4 V: ' + ', '.join(f'{hz / 1e6:g} MHz {k} of 10' for hz, k in n.items()))

        def part_small():
            print('Ext, small signals and couplings, sine waves')
            cmd(f'vert {ch} 200m dc 0 full')
            cmd('tb584 1 1000 exact 0 1234')
            for hz in (1e6, 100e6):
                cmd('trig584 ext pos 0 dc')
                least = None
                for mv in (200, 150, 120, 100, 80, 60, 50, 40, 30, 20):
                    both('sine', hz, -mv / 2e3, mv / 2e3)
                    if len(shots(10, 20)) < 10:
                        break
                    least = mv
                verdict(least is not None, f'{hz / 1e6:g} MHz: triggers every time from {least} mV peak to peak on')

            def span(cpl, wait):
                def fires(v):
                    cmd(f'trig584 ext pos {v:.4f} {cpl}')
                    return all(shots(1, wait) for _ in range(2))
                fires(0)
                time.sleep(0.05 if cpl in ('dc', 'hfrej') else 0.4)
                if not fires(0):
                    return 0
                ends = []
                for far in (-1.1, 1.1):
                    x = 0
                    while abs(far - x) > 0.006:
                        m = (x + far) / 2
                        x, far = (m, far) if fires(m) else (x, m)
                    ends.append((x + far) / 2)
                return ends[1] - ends[0]
            both('sine', 1e4, -0.4, 0.4)
            less = 0.8 - span('dc', 20)
            print(f'  at 10 kHz the comparator takes {less * 1e3:.0f} mV off the wave\'s height of 800 mV')
            for cpl, high, fs in (('hfrej', False, (30e3, 60e3)), ('lfrej', True, (30e3, 60e3)), ('ac', True, (5, 10))):
                fc = []
                for hz in fs:
                    both('sine', hz, -0.4, 0.4)
                    r = (span(cpl, max(20, int(2500 / hz))) + less) / 0.8
                    if 0.2 < r < 0.97:
                        fc.append(hz * math.sqrt(1 / r**2 - 1) if high else hz / math.sqrt(1 / r**2 - 1))
                want = 5 if cpl == 'ac' else 50e3
                verdict(len(fc) == 2 and all(0.5 * want < x < 2 * want for x in fc), f'{cpl}: corner ' + ', '.join(f'{x:.3g} Hz' for x in fc))

        def part_smart():
            print('Ext, one odd pulse of each kind among 320')
            cmd(f'vert {ch} 200m dc 0 full')
            wave, at = odd_wave()
            g.off()
            for out in (1, 2):
                g.points(out, wave.tolist(), 1e9 / PT, -0.4, 0.4)
            g.on(1, 2)
            g.together()
            time.sleep(0.5)
            place, whole = Place(wave), len(wave) * PT
            cmd('tb584 10 1000 exact 0 1234')
            ref = None                          # the two outputs' waves need not start at the same time: the first find says how far apart they are
            for lo, hi, kind, want in ((0, None, 'width lt 150', 'narrow'), (0, None, 'width gt 300', 'wide'), (0, None, 'interval lt 700', 'extra'),
                                       (-0.24, 0.2, 'runt', 'runt'), (-0.2, 0.2, 'slew gt 50', 'slow')):
                cmd('trig584 edge')
                if hi is not None:
                    cmd(f'trig584 upper {hi}')
                cmd(f'trig584 ext pos {lo} dc')
                cmd(f'trig584 {kind}')
                e = []
                for h in shots(20):
                    first, fit, other = place.of((np.array(h['data'][ch], float) / 32 + 2) / 4)
                    if other - fit > 0.01:      # only a record with an odd pulse in it says where it was
                        e.append((first + h['trig_pos'] * h['sample_ns'] * h['decim'] - at[want] + whole / 2) % whole - whole / 2)
                if ref is None and len(e) == 20:
                    ref = st.median(e)
                    print(f'  output 1 is {ref:+.0f} ns against output 2')
                off = [x - (ref or 0) for x in e]
                verdict(len(e) == 20 and max(map(abs, off)) < 60, f'{kind}: {len(e)} of 20 at the {want} one' + (f', {st.mean(off):+.0f} ns, sd {st.pstdev(off):.0f}' if off else ''))
            cmd('trig584 edge')

        def part_ohm50():
            print('EXT on 50 ohm, half of a triangle of +-1.1 V')
            triangle(1.1, '500m')
            print('  ' + cmd('trig584 ext50 on').splitlines()[-1])
            levels('ext', 1.1, (-0.45, -0.3, -0.15, 0, 0.15, 0.3, 0.45), part=0.5)
            g.off()
            cmd('trig584 ext50 off')

        for c in ('seq584 off', 'trig584 edge', 'trig584 holdoff off', 'trig584 ext50 off'):
            cmd(c)
        try:
            cmd(f'vert {ch} 200m dc 0 full')
            both('sine', 1e6, -0.4, 0.4)
            cmd('tb584 1 1000 exact 0 1234')
            for x in (str(ch), 'ext'):
                cmd(f'trig584 {x} pos 0 dc')
                time.sleep(0.2)
                h = shots(3)
                tall = (max(h[-1]['data'][ch]) - min(h[-1]['data'][ch])) / 32 if h else 0
                print(f'{g.name}, trigger on {x}: {len(h)} of 3, {tall:.2f} divisions on channel {ch}')
                if len(h) < 3 or abs(tall - 4) > 0.3:
                    print(f'3 of 3 with 4.00 expected: output 1 on channel {ch}, output 2 on EXT, by plain cables?')
                    return 1
            for name in parts:
                t = time.monotonic()
                {'levels': part_levels, 'ext5': part_ext5, 'marks': part_marks, 'small': part_small, 'smart': part_smart, 'ohm50': part_ohm50}[name]()
                print(f'  [{time.monotonic() - t:.0f} s]', flush=True)
        finally:
            g.off()
            for line in ('trig584 ext50 off', 'trig584 edge', 'trig584 ext pos 0 dc', 'tb584 10 1072'):
                cmd(line)
            print('end:', cmd(f'vert {ch} 200m dc 0 full').splitlines()[0], '|', cmd(f'trig584 {ch} pos 0 dc').splitlines()[0], '| both outputs off')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
