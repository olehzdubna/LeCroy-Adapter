#!/usr/bin/env python3
"""window584.py HOST [CH]: the LC584's window trigger (trig584 <ch> win <level> <coupling> <size>; docs/12 §11.49), the CAL output on
the channel's BNC (default 4). The edge trigger at the same levels, on the slope with which the signal leaves there, is what it
is compared with.
 1. which edges of a 1 MHz square wave trigger: both ways out of the window, one or none, by where its levels are; with the
    25 MHz limit, which makes the edges slow enough for any window
 2. the levels at rest: how far beyond the signal's top and bottom they still trigger, against the edge trigger's
 3. where the trigger is on an edge, by its level, in full bandwidth and with the slower edges of the 25 MHz limit: the time from
    where the record crosses the level, and how far the record is from the edge trigger's then (where the edge is flat, a small
    difference of the levels is a long time)
 4. how long an edge has to be in the window (the operator's manual: 0.5 ns), by windows of several sizes and three bandwidths.
    On its way in the comparator turns its whole hysteresis beyond the level, so the time counts from there
 5. hold-off by events, the couplings, and the plain edges again
Needs lc584 init with the V/div table and the wave port free (stop the screen first). About a minute. Ends with the edge trigger at
level 0 and calbnc default."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402
from lag584 import mean_edge, STEP  # noqa: E402

CPD = 32        # counts a division
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    if len(sys.argv) < 2 or (len(sys.argv) > 2 and sys.argv[2] not in ('1', '2', '3', '4')):
        sys.exit(__doc__)
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 4
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n):
            return [h for h in (frame(s, 1000, 1 << (ch - 1), 40, 0, 50) for _ in range(n)) if h['status'] & 1]

        def window(lo, hi, cpl='dc'):
            cmd(f'trig584 {ch} win {(lo + hi) / 2:.3f} {cpl} {(hi - lo) / 2:.3f}')

        def way(h):
            """+1, -1: the way of the signal's edge nearest to the trigger; None if there is none within 100 ns"""
            d, p = h['data'][ch], h['trig_pos']
            x = [(abs(i - p), 1 if d[i] > d[i - 1] else -1) for i in range(max(1, int(p) - 100), min(len(d), int(p) + 100))
                 if (d[i - 1] < 0) != (d[i] < 0)]
            return min(x)[1] if x else None

        def late(h, div, up):
            """ns from where the record crosses the level that way to the trigger"""
            d, p, lv = h['data'][ch], h['trig_pos'], div * CPD
            x = [p - (i - 1 + (lv - d[i - 1]) / (d[i] - d[i - 1])) for i in range(max(1, int(p) - 100), min(len(d), int(p) + 100))
                 if (d[i - 1] < lv <= d[i] if up else d[i - 1] > lv >= d[i])]
            return min(x, key=abs) * h['sample_ns'] * h['decim'] if x else None

        def height(h):
            """divisions of the record at the trigger"""
            d, p = h['data'][ch], h['trig_pos']
            i = int(p)
            return (d[i] + (p - i) * (d[i + 1] - d[i])) / CPD

        def ways(n):
            w = [way(h) for h in shots(n)]
            return w.count(1), w.count(-1), w.count(None)

        def limit(set_level, on, off):
            """the last level that triggers"""
            while abs(off - on) > 0.01:
                x = (on + off) / 2
                set_level(x)
                on, off = (x, off) if len(shots(2)) == 2 else (on, x)
            return (on + off) / 2

        try:
            cmd('seq584 off'); cmd('trig584 edge'); cmd('trig584 holdoff off')
            cmd(f'vert {ch} 200m dc -2.5 25m'); cmd('tb584 0.5 1000 exact 0 1234'); cmd('calbnc cal square 1000000 1000')
            cmd(f'trig584 {ch} pos 0 dc'); time.sleep(0.3)
            got = shots(5)
            if len(got) < 5:
                print(f'no trigger from the CAL signal: is it on channel {ch}?')
                return 1
            d = sorted(v for h in got for v in h['data'][ch])
            bottom, top = d[len(d) // 10] / CPD, d[-len(d) // 10] / CPD
            print(f'channel {ch}, the signal from {bottom:+.2f} to {top:+.2f} div\n1. which edges')
            for lo, hi, up, down in ((-1, 1, 1, 1), (0, 2, 1, 1), (-2, 0, 1, 1), (-1.8, 1.8, 1, 1), (0.8, 3.4, 0, 1), (-3.4, -0.8, 1, 0),
                                     (-3.2, 3.2, 0, 0), (3.2, 3.9, 0, 0), (-3.9, -3.2, 0, 0)):
                window(lo, hi)
                n = 30 if up or down else 8
                u, dn, odd = ways(n)
                verdict((u > 3) == bool(up) and (dn > 3) == bool(down) and u + dn == (n if up or down else 0) and not odd,
                        f'{lo:+.1f} to {hi:+.1f} div: {u} rising, {dn} falling of {n}{f", {odd} at no edge" if odd else ""}')

            print('2. the levels at rest')
            for up, end in ((True, top), (False, bottom)):
                k = 1 if up else -1
                w = limit(lambda x: window(-3.9, x) if up else window(x, 3.9), k * 1.0, k * 3.9)
                e = limit(lambda x: cmd(f'trig584 {ch} {"pos" if up else "neg"} {x:.3f} dc'), k * 1.0, k * 3.9)
                verdict(abs(w - e) < 0.12, f'{"upper" if up else "lower"}: triggers up to {k * (w - end):+.2f} div beyond the signal\'s end, the edge '
                        f'trigger {k * (e - end):+.2f}')

            print('3. the trigger from where the record crosses the level, ns (the edge trigger\'s)')
            for bw, levels in (('full', (1.25, 1.5, 1.8)), ('25m', (0.5, 1, 1.5))):
                cmd(f'vert {ch} 200m dc -2.5 {bw}'); time.sleep(0.2)
                for lv in levels:
                    window(-lv, lv)
                    got = [(way(h), h) for h in shots(40)]
                    out, ok = [], True
                    for up in (True, False):
                        k = 1 if up else -1
                        w = [x for x in (late(h, k * lv, up) for g, h in got if g == k) if x is not None]
                        cmd(f'trig584 {ch} {"pos" if up else "neg"} {k * lv:.3f} dc')
                        ref = shots(12)
                        e = [x for x in (late(h, k * lv, up) for h in ref) if x is not None]
                        good = len(w) > 3 and len(e) > 8
                        off = st.median(height(h) for g, h in got if g == k) - st.median(map(height, ref)) if good else 0
                        ok = ok and good and (abs(st.median(w) - st.median(e)) < 0.5 or abs(off) < 0.2)
                        out.append(f'{"rising" if up else "falling"} {st.median(w):+.2f}, sd {st.pstdev(w):.2f} ({st.median(e):+.2f}), '
                                   f'{off:+.2f} div' if good else
                                   f'{"rising" if up else "falling"}: {len(w)} and {len(e)} triggers')
                    verdict(ok, f'{bw:4} +-{lv}: ' + ', '.join(out))

            print('4. the time in the window, ns, and the triggers of 12, rising and falling')
            half = 0.3
            for line in cmd('level584').splitlines():
                w = line.replace(',', ' ').split()
                if w[:1] == [f'ch{ch}:'] and 'hysteresis' in w:
                    half = float(w[w.index('hysteresis') + 1])
            seen = []
            for bw in ('full', '200m', '25m'):
                cmd(f'vert {ch} 200m dc -2.5 {bw}'); time.sleep(0.2)
                inside = {}
                for up in (True, False):
                    k = 1 if up else -1
                    cmd(f'trig584 {ch} {"pos" if up else "neg"} 0 dc')
                    e = sorted((i * STEP, k * y) for i, y in mean_edge(shots(24), ch).items() if -40 <= i * STEP <= 60)

                    def at(lv):
                        return next((x0 + (lv - y0) / (y1 - y0) * (x1 - x0) for (x0, y0), (x1, y1) in zip(e, e[1:]) if y0 < lv <= y1), 99)
                    for size in (1.8, 1.5, 1.2, 1, 0.8, 0.6, 0.4):
                        inside[size, up] = at(size) - at(2 * half - size) if size > half else 0
                out = []
                for size in (1.8, 1.5, 1.2, 1, 0.8, 0.6, 0.4):
                    window(-size, size)
                    u, dn, _ = ways(12)
                    out.append(f'+-{size} {inside[size, True]:.2f} {inside[size, False]:.2f}: {u} {dn}')
                    seen += [(inside[size, True], u), (inside[size, False], dn)]
                print(f'  {bw:4} ' + ', '.join(out), flush=True)
            none, some = [x for x, n in seen if n == 0], [x for x, n in seen if n > 0]
            verdict(some and min(some) < 1 and all(x < 1 for x in none), f'triggers from {min(some, default=99):.2f} ns on, none up to '
                    f'{max(none, default=0):.2f} ns')
            cmd(f'vert {ch} 200m dc -2.5 25m'); time.sleep(0.2)

            print('5. hold-off, couplings, edges')
            window(-1, 1)
            for n in (1, 2, 5):
                cmd(f'trig584 holdoff events {n}')
                u, dn, odd = ways(30)
                verdict(u + dn == 30 and (min(u, dn) == 0) == bool(n % 2), f'every {n + 1}. time: {u} rising, {dn} falling of 30')
            cmd('trig584 holdoff off')
            for cpl in ('ac', 'lfrej'):
                window(-1, 1, cpl); time.sleep(0.2)
                u, dn, odd = ways(30)
                verdict(u + dn == 30 and min(u, dn) > 3, f'{cpl}: {u} rising, {dn} falling of 30')
            for slope in ('pos', 'neg'):
                cmd(f'trig584 {ch} {slope} 0 dc')
                u, dn, odd = ways(20)
                verdict((u, dn) == ((20, 0) if slope == 'pos' else (0, 20)), f'edge {slope}: {u} rising, {dn} falling of 20')
        finally:
            cmd('trig584 holdoff off')
            print('end:', cmd(f'trig584 {ch} pos 0 dc').splitlines()[0], '|', cmd(f'vert {ch} 200m dc 0 full'), '|', cmd('calbnc default'),
                  '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
