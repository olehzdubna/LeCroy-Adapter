#!/usr/bin/env python3
"""lag584.py HOST CHANNEL V/DIV[:OFFSET] ...: where the LC584's trigger comes on an edge (docs/12 §11.36).
A square wave on the channel's BNC, flat for 50 us or more, both ends of it on the screen (OFFSET in divisions). At each
sensitivity:
  1. at rest, by halving: how far above the level set the comparator turns on, and how far below it turns off. The wave is
     flat there, so its speed does not matter.
  2. on the edges, both slopes, full bandwidth and the 200 and 25 MHz limits, which make them slower: how long after the
     record crosses the level set the trigger comes, how long after it crosses the level that acts by part 1, and where the
     record is when it comes. Found with it: on edges the hysteresis is over twice that of part 1.
  3. from all edges: the centre, half the hysteresis and a fixed time that fit them best, what they leave, and the level584
     command that corrects the first two (cal save keeps it). With a correction already in, the command holds both.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). --save FILE keeps the edges as JSON.
Ends with the channel at 500 mV/div, offset 0, and the trigger on channel 1, level 0."""
import json, os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

CPD, SHOTS, STEP = 32, 24, 0.25         # counts a division, records a point, ns a step of the mean edge


def mean_edge(shots, ch):
    """{k: divisions at k x STEP ns after the trigger}, the mean of all records"""
    sums = {}
    for h in shots:
        dt = h['sample_ns'] * h['decim']
        for i, y in enumerate(h['data'][ch]):
            k = round((i - h['trig_pos']) * dt / STEP)
            if abs(k) <= 60 / STEP:
                a = sums.setdefault(k, [0, 0])
                a[0] += y / CPD
                a[1] += 1
    return {k: a / n for k, (a, n) in sums.items()}


def crossing(h, ch, div, falling):
    """ns from where the record crosses the level, nearest to the trigger, to the trigger; None without one"""
    d, p, lv, best = h['data'][ch], h['trig_pos'], div * CPD, None
    for i in range(max(1, int(p) - 100), min(len(d), int(p) + 100)):
        a, b = d[i - 1], d[i]
        if (a > lv >= b) if falling else (a < lv <= b):
            x = p - (i - 1 + (lv - a) / (b - a))
            if best is None or abs(x) < abs(best):
                best = x
    return None if best is None else best * h['sample_ns'] * h['decim']


def fit(kept):
    """the centre, half the hysteresis (divisions) and the time (ns) with which the trigger is best where the mean edges
    cross div + centre +- hysteresis; and what is left of each edge"""
    curves = []
    for e in kept:
        g = -1 if e['falling'] else 1
        if e['slew'] < 0.05:                    # the edge's flat end: any level is there for long
            continue
        k, v = zip(*((k, g * y) for k, y in e['edge'] if k <= 3 / STEP))
        v = [v[0]] + [(a + 2 * b + c) / 4 for a, b, c in zip(v, v[1:], v[2:])] + [v[-1]]
        curves.append((g, g * e['div'], k, v, min(1, e['slew'] / 0.2)))

    def left(c, h):
        out = []
        for g, lv, k, v, w in curves:
            lv += g * c + h
            i = next((i for i in range(len(v) - 1, 0, -1) if v[i - 1] < lv <= v[i]), None)
            out.append((3.0 if i is None else -STEP * (k[i - 1] + (lv - v[i - 1]) / (v[i] - v[i - 1])), w))
        t = sum(x * w for x, w in out) / sum(w for _, w in out)
        return sum(min(abs(x - t), 0.5) ** 2 * w for x, w in out), t, [x - t for x, _ in out]

    if len(curves) < 8:
        return None
    c, h = 0.0, 0.15
    for step, n in ((0.05, 7), (0.02, 4), (0.005, 5)):
        c, h = min(((c + i * step, h + j * step) for i in range(-n, n + 1) for j in range(-n, n + 1)), key=lambda p: left(*p)[0])
    return c, h, left(c, h)[1], [abs(x) for x in left(c, h)[2]]


def main():
    args = sys.argv[1:]
    save = args.pop(args.index('--save') + 1) if '--save' in args[:-1] else None
    args = [a for a in args if a != '--save']
    if len(args) < 3 or args[1] not in ('1', '2', '3', '4'):
        sys.exit(__doc__)
    ch, kept = int(args[1]), []
    with Adapter(args[0]) as a, socket.create_connection((args[0], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n, flags=0):
            return [h for h in (frame(s, 1000, 1 << (ch - 1), 60, flags, 50) for _ in range(n)) if h['status'] & 1]

        def fires(div):
            cmd(f'trig584 {ch} pos {div:.3f}')
            return len(shots(3)) >= 2

        def limit(on, off):
            """the last level that triggers, between one that does and one beyond the wave"""
            while abs(off - on) > 0.01:
                x = (on + off) / 2
                on, off = (x, off) if fires(x) else (on, x)
            return (on + off) / 2

        # the firmware's correction: what is measured comes on top of it
        was = [1.0, 0.0, 0.0]
        for line in cmd('level584').splitlines():
            w = line.replace(',', ' ').split()
            if w[0] == f'ch{ch}:':
                was[:2] = (float(w[3]), float(w[4])) if w[1] == 'level' else was[:2]
                was[2] = float(w[w.index('hysteresis') + 1]) if 'hysteresis' in w else 0.0
        print(f'channel {ch}: corrected by {was[0]:.4f} x, {was[1]:+.4f} div, half the hysteresis {was[2]:.3f} div')
        cmd('trig584 edge')
        try:
            for arg in args[2:]:
                vdiv, _, offs = arg.partition(':')
                offs = float(offs or 0)
                cmd('tb584 20 1000 exact 0 1234')       # 20 us of the record: both ends of the wave beside its edge
                cmd(f'vert {ch} {vdiv} dc {offs} full')
                time.sleep(0.3)
                for on in (offs, offs + 0.5, offs + 1, offs + 2.5, offs - 0.5):
                    if fires(on):
                        break
                else:
                    print(f'channel {ch}, {vdiv}V/div: no trigger')
                    continue
                h = shots(3)[-1]
                d, p = h['data'][ch], int(h['trig_pos'])
                low, top = st.mean(d[20:p - 50]) / CPD, st.mean(d[p + 50:-20]) / CPD
                if top > 3.9 or low < -3.9 or top - low < 0.8:
                    print(f'channel {ch}, {vdiv}V/div: {low:+.2f} to {top:+.2f} div is not a wave to measure with')
                    continue
                up, down = top - limit(on, top + 1), limit(on, low - 1) - low
                print(f'channel {ch}, {vdiv}V/div, {low:+.2f} to {top:+.2f} div: at rest it turns on {up:+.3f} div above the '
                      f'level set and off {down:+.3f} div below it', flush=True)
                cmd('tb584 0.5 1000 exact 0 1234')
                mid, half = (low + top) / 2, (top - low) / 2
                for bwl in ('full', '200m', '25m'):
                    cmd(f'vert {ch} {vdiv} dc {offs} {bwl}')
                    time.sleep(0.2)
                    for falling in (False, True):
                        for part in (-0.6, -0.4, -0.2, 0, 0.2, 0.4, 0.6):
                            div = round(mid + part * half, 3)
                            act = div - down if falling else div + up
                            cmd(f'trig584 {ch} {"neg" if falling else "pos"} {div}')
                            got = shots(SHOTS)
                            t = [x for x in (crossing(h, ch, div, falling) for h in got) if x is not None]
                            u = [x for x in (crossing(h, ch, act, falling) for h in got) if x is not None]
                            if len(t) < SHOTS / 2 or len(u) < SHOTS / 2:
                                print(f'  {bwl:4} {"falling" if falling else "rising ":7} {div:+.2f} div: {len(got)} records, '
                                      f'{len(t)} and {len(u)} crossings')
                                continue
                            e = mean_edge(got, ch)
                            # the slew rate over the 1 ns before the trigger
                            slew = abs(e.get(0, 0) - e.get(round(-1 / STEP), 0))
                            kept.append(dict(ch=ch, vdiv=vdiv, bwl=bwl, falling=falling, div=div, act=act, late=st.mean(t),
                                             left=st.mean(u), sd=st.pstdev(u), slew=slew, edge=sorted(e.items())))
                            print(f'  {bwl:4} {"falling" if falling else "rising ":7} {div:+.2f} div: {st.mean(t):+.2f} ns after '
                                  f'the level set, {st.mean(u):+.2f} after the one that acts (sd {st.pstdev(u):.2f}); at the '
                                  f'trigger {e.get(0, 0):+.2f} div, {slew:.2f} div/ns', flush=True)
        finally:
            print('end:', cmd(f'vert {ch} 500m dc 0 full').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('tb584 10 1072'))
    if save:
        with open(save, 'w') as f:
            json.dump(kept, f)
    got = fit(kept)
    if got is None:
        print('too few edges for a fit')
        return 1
    c, h, t, rest = got
    rest.sort()
    late = sorted(e['late'] for e in kept if e['slew'] >= 0.05)
    print(f'now: {st.mean(late):+.2f} ns after the level set in the mean, {late[0]:+.2f} to {late[-1]:+.2f}')
    print(f'fit of {len(rest)} edges: centre {c:+.3f} div, half the hysteresis {h:+.3f} div, a fixed {t:+.2f} ns; it leaves '
          f'{st.median(rest):.2f} ns in the median, {rest[int(0.9 * len(rest))]:.2f} for nine in ten')
    print(f'the line for it: level584 {ch} {was[0]:.4f} {was[1] + c:.4f} {was[2] + h:.3f}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
