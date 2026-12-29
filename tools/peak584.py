#!/usr/bin/env python3
"""peak584.py HOST: Peak Detect and the histogram of the LC584 (WAVE_REQ_PEAK, WAVE_REQ_HIST, docs/12 §11.33, §11.34).
Any signals will do, or none.
  1. peak584 on the adapter for several records, parts of them and every Channel Use: the extremes of each column and the
     counts of each code against every sample that lies in the buffer memory
  2. frames: how many pairs, every point within its pair; as many counts as samples, the points among them; the frame
     without them as ever, and what they cost in time
  3. what the inputs have on them now: the height of the traces by the points and by the pairs
Needs lc584 init and the wave port free (stop the screen first). Changes the time base."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter, CommandError  # noqa: E402
from wavecat import frame, PORT, REQ_AUTO, REQ_PEAK, ST_HIST, ST_PEAK  # noqa: E402

# sample ns, points, samples a point, inputs
RECORDS = [(10, 1024, 2, '1234'), (10, 1024, 10, '1234'), (0.5, 1024, 37, '1234'), (0.5, 4096, 25, '1234'), (10, 1024, 98, '1234'),
           (0.25, 1024, 10, '23'), (0.25, 1500, 3, '14'), (1, 1024, 98, '23'), (0.125, 1024, 2, '2'), (0.125, 1024, 98, '1'),
           (0.5, 4096, 7, '2')]
# the histogram's part, of the points: most, all, the ends, a little
PARTS = [(0.1, 0.9), (0, 1), (0, 0.3), (0.7, 1), (0.5, 0.51)]
FRAMES = RECORDS[:2] + [(10, 1024, 98, '1234'), (10, 1024, 490, '1234'), (0.25, 1024, 98, '23'), (0.125, 4096, 25, '2')]
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def many(points, flags, n=6, hist=None):
            out, t = [], []
            for _ in range(n):
                t0 = time.monotonic()
                out.append(frame(s, points, 0xf, 100, REQ_AUTO | flags, 50, hist=hist))
                t.append(time.monotonic() - t0)
            return out, st.median(t) * 1000

        print('1. the columns against the buffer memory')
        for i, (ns, pts, dec, use) in enumerate(RECORDS):
            cmd(f'tb584 {ns} {pts * dec} exact 0 {use}')
            part = [int(pts * x) for x in PARTS[i % len(PARTS)]]
            try:
                r, ok = cmd(f'peak584 {pts} {part[0]} {part[1]}'), True
            except CommandError as e:
                r, ok = e.out.strip(), False
            lines = r.splitlines()
            verdict(ok and 'exact' in r, f'{ns:6} ns x {pts:4} x {dec:3} on {use:4}, points {part[0]} to {part[1]}: ' + '; '.join(lines[1:2] + lines[-1:]))
            if not ok:
                print('    ' + '\n    '.join(lines))

        print('2. frames')
        for ns, pts, dec, use in FRAMES:
            cmd(f'tb584 {ns} {pts * dec} exact 0 {use}')
            plain, t0 = many(pts, 0)
            peak, t1 = many(pts, REQ_PEAK)
            gate = (pts // 10, pts - pts // 10)
            hist, t2 = many(pts, 0, hist=gate)
            both, t3 = many(pts, REQ_PEAK, hist=gate)
            chs = [int(c) for c in use]
            ok = all(h['status'] & 3 and not h['status'] & ST_PEAK and list(h['data']) == chs for h in plain)
            ok = ok and all(h['status'] & 3 and h['status'] & ST_PEAK and list(h['data']) == chs for h in peak)
            out = 0
            if ok:
                g, n = peak[0]['seg_done'], peak[0]['seg']
                ok = (n - 1) * g < pts <= n * g and g * dec >= 4 and all(len(p) == n for p in peak[0]['peaks'].values())
                # no fewer samples a point than digitizers an input here: else a point could be in the column after its own
                for h in peak:
                    for c, d in h['data'].items():
                        p = h['peaks'][c]
                        out += sum(not p[i // g][0] <= v <= p[i // g][1] for i, v in enumerate(d))
            verdict(ok and out == 0, f'{ns:6} ns x {pts:4} x {dec:3} on {use:4}: {peak[0]["seg"]} pairs over {peak[0]["seg_done"] * dec} '
                    f'samples, {out} points outside; {t0:.1f} ms a frame, with them {t1:.1f}')
            ok, out = True, 0
            for h in hist + both:
                ok = ok and h['status'] & 3 and h['status'] & ST_HIST and list(h['data']) == chs and h['gate'] == gate
                for c, d in h['data'].items() if ok else ():
                    n = h['hist'][c]
                    # the ends are rounded to a turn of the digitizers
                    ok = ok and abs(sum(n) - (gate[1] - 1 - gate[0]) * dec - 1) < 4
                    # the first and the last point can be left out by that rounding
                    out += sum(n[v + 128] == 0 for v in d[gate[0] + 1:gate[1] - 1])
            ok = ok and all(h['status'] & ST_PEAK for h in both) and not any(h['status'] & ST_PEAK for h in hist)
            verdict(ok and out == 0, f'    histogram of points {gate[0]} to {gate[1]}: {out} points not in it; {t2:.1f} ms a frame, '
                    f'with the pairs {t3:.1f}')

        print('3. the inputs, heights in divisions: by the points, by the pairs')
        for ns, dec, name in ((10, 2, '20 us'), (100, 10, '1 ms'), (1000, 10, '10 ms')):
            cmd(f'tb584 {ns} {1024 * dec} exact 0 1234')
            h = many(1024, REQ_PEAK, 1)[0][0]
            print(f'  {name}/div: ' + ', '.join(
                f'ch{c} {(max(d) - min(d)) / 32:.2f} {(max(y for _, y in h["peaks"][c]) - min(x for x, _ in h["peaks"][c])) / 32:.2f}'
                for c, d in h['data'].items()), flush=True)
    print('0 bad' if bad == 0 else f'{bad} BAD')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
