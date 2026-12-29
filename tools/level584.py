#!/usr/bin/env python3
"""level584.py HOST [CHANNEL [V/DIV ...]]: the LC584's trigger level against the record (docs/12 §11.29).
The CAL output on the channel's BNC (default 1), 1 kHz square waves of 50 to 1000 mV: flat for 500 us, so that the
comparator's speed does not matter. At each sensitivity (default 50m 100m 200m 500m), by halving: the highest and the
lowest level the edge trigger still answers to, against the record's top and bottom. From these the scale, the centre
and the hysteresis, in divisions, and the level584 command that corrects them (cal save keeps it). Stops if the channel has no signal: the cable is on another one.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the channel at 200
mV/div, offset 0, the trigger on channel 1, level 0, and calbnc default."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

CPD = 32
MV = {'50m': 50, '100m': 100, '200m': 200, '500m': 500}


def places(vdiv):
    """(mV, offset in divisions) with the wave's bottom at the offset: tops from -1.5 to +2.5 divisions"""
    if vdiv <= 200:
        return [(n * vdiv, -2.5) for n in (5, 4, 2, 1)]
    return [(1000, off) for off in (0.5, -0.5, -1.5, -2.5)]


def fit(pts):
    """one slope for the tops and the bottoms, a line of its own for each: slope, tops, bottoms, the largest residual"""
    m = {k: (st.mean(x for x, _, up in pts if up == k), st.mean(y for _, y, up in pts if up == k)) for k in (True, False)}
    b = (sum((x - m[k][0]) * (y - m[k][1]) for x, y, k in pts) / sum((x - m[k][0]) ** 2 for x, _, k in pts))
    c = {k: m[k][1] - b * m[k][0] for k in m}
    return b, c[True], c[False], max(abs(y - c[k] - b * x) for x, y, k in pts)


def main():
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    ranges = sys.argv[3:] or list(MV)
    if ch not in (1, 2, 3, 4) or any(r not in MV for r in ranges):
        sys.exit(__doc__)
    rows, was, lower = [], (1.0, 0.0), 0.0
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shot():
            h = frame(s, 1000, 1 << (ch - 1), 60, 0, 50)
            return h if h['status'] & 1 else None

        def flats(h):
            d, p = h['data'][ch], int(h['trig_pos'])
            return st.mean(d[20:p - 60]) / CPD, st.mean(d[p + 60:-20]) / CPD

        def fires(div):
            cmd(f'trig584 {ch} pos {div:.3f}')
            return sum(shot() is not None for _ in range(3)) >= 2

        def limit(on, off):
            """the last level that triggers, between one that does and one beyond the wave; None if that one does too"""
            if fires(off):
                return None
            while abs(off - on) > 0.02:
                x = (on + off) / 2
                on, off = (x, off) if fires(x) else (on, x)
            return (on + off) / 2

        # the line the firmware corrects by already: the measured one is what that leaves. A rising edge's threshold is set
        # half the hysteresis lower besides (§11.36), which is no part of the line
        rc, out = a.cmd('level584')[:2]
        for line in out.splitlines() if not rc else ():
            w = line.split()
            if w[0] == f'ch{ch}:' and 'hysteresis' in w:
                lower = float(w[w.index('hysteresis') + 1])
            if w[0] == f'ch{ch}:' and w[1] == 'level':
                was = float(w[3]), float(w[4].rstrip(','))
        print(f'channel {ch}: ' + (f'corrected by {was[0]:.4f} x, {was[1]:+.4f} div' if was != (1.0, 0.0) else 'nominal codes'))
        cmd('trig584 edge')
        cmd('tb584 1 1000 exact 0 1234')
        try:
            for r in ranges:
                pts = []
                for i, (mv, offs) in enumerate(places(MV[r])):
                    cmd(f'vert {ch} {r} dc {offs} full')
                    cmd(f'calbnc cal square 1000 {mv}')
                    time.sleep(0.2)
                    amp = mv / MV[r]
                    for part in (0.5, 0.35, 0.65, 0.2, 0.8):
                        on = offs + amp * part
                        cmd(f'trig584 {ch} pos {on:.3f}')
                        h = shot() or shot()
                        if h is not None:
                            break
                    else:
                        print(f'channel {ch}, {r}V/div, {mv} mV: no trigger')
                        if not rows and not pts:
                            print(f'no signal on channel {ch}: is the CAL cable on its BNC?')
                            return 1
                        continue
                    low, top = flats(h)
                    for _ in range(20):         # the front end and the CAL amplitude settle
                        time.sleep(0.1)
                        h, last = shot() or h, (low, top)
                        low, top = flats(h)
                        if abs(low - last[0]) < 0.02 and abs(top - last[1]) < 0.02:
                            break
                    if top > 3.9 or top - low < 0.3 or abs(top - low - amp) > 0.2 * amp + 0.1:
                        print(f'channel {ch}, {r}V/div, {mv} mV: {low:+.2f} to {top:+.2f} div is not the CAL signal')
                        return 1
                    up = limit(on, min(top + 1.5, 7))
                    if up is not None:
                        pts.append((up - lower, top, True))
                    down = limit(on, low - 1.5) if i < 2 or MV[r] > 200 else None
                    if down is not None:
                        pts.append((down - lower, low, False))
                kinds = [k for _, _, k in pts]
                if kinds.count(True) < 3 or kinds.count(False) < 1:
                    print(f'channel {ch}, {r}V/div: too few points')
                    continue
                b, c, e, off_line = fit(pts)
                rows.append((b, (c + e) / 2))
                print(f'channel {ch}, {r}V/div: acts at {b:.3f} x the level set, centre {(c + e) / 2:+.3f} div, hysteresis '
                      f'{c - e:.3f}; {len(pts)} points, off by at most {off_line:.3f}', flush=True)
        finally:
            print('end:', cmd(f'vert {ch} 200m dc 0 full').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    if rows:
        b, c = (st.mean(r[i] for r in rows) for i in (0, 1))
        print(f'channel {ch}: scale {min(r[0] for r in rows):.3f} to {max(r[0] for r in rows):.3f}, mean {b:.3f}, centre '
              f'{c:+.3f}; the line for it: level584 {ch} {b * was[0]:.4f} {c + b * was[1]:.4f}')
    return len(rows) != len(ranges)


if __name__ == '__main__':
    sys.exit(main())
