#!/usr/bin/env python3
"""seq584.py HOST: Sequence on the LC584 (seq584, WAVE_REQ_SEQ, docs/12 §11.25). The CAL output, a square wave of 1 V, on
BNC 1; hardware trigger on it.
  1. sequences of 2 to 4096 segments, one, two and four inputs: complete, and in the segments read back every edge on
     the grid through the trigger; the time from a segment's end to the next one's start, and the frames' time
     and plain triggered frames at slow rates
  2. the order: the frequency changes on the way, and the segments show it from one place on
  3. the triggers' times by the scope's stamps, against the signal's period; at the fast rates the edges in the records, too
  4. STOP on the way, AUTO's end without triggers, a new time base
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default."""
import os, re, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from burst584 import edge  # noqa: E402
from wavecat import frame, PORT, REQ_AUTO, REQ_FORCE, REQ_SEQ, SEQ_ALL, ST_RETRY  # noqa: E402
import record584 as rec  # noqa: E402

bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def off_grid(h, hz):
    """worst distance of an edge from the grid of half periods through the trigger, in ns; None without edges"""
    half = 1e9 / (125e6 * int((2**32 - 1) * hz / 125e6) / 2**32) / 2
    ns = h['sample_ns'] * h['decim']
    e = [((x - h['trig_pos']) * ns, r) for x, r in rec.edges(h['data'][1])]
    if not e or any((round(t / half) % 2 == 0) != r for t, r in e):
        return None
    return max(abs(t - round(t / half) * half) for t, r in e)


def stamps(cmd, seq, run, times):
    """the triggers' times against an even grid. CAL's own edges come up to 1.3 ns late now and then with HBCKC at 32 MHz (docs/12
    §11.25), so at the fast rates it also looks at the edges in the records of the farthest: they have to be at the trigger as in the nearest"""
    for ns, hz, use in ((0.5, 10000, '1234'), (0.25, 10000, '12'), (0.125, 10000, '1'), (0.25, 10000, '1'), (2, 5000, '1'),
                        (10, 10000, '1234'), (100, 1000, '1234'), (10000, 1000, '1234')):
        cmd(f'calbnc cal square {hz} 1000')
        cmd('seq584 off')
        cmd(f'tb584 {ns} 1000 exact 0 {use}')
        cmd('seq584 100')
        run(1000)
        p = times()
        per = 1e9 / (125e6 * int((2**32 - 1) * hz / 125e6) / 2**32)
        d = [(q[0] - p[0][0]) * 1e6 for q in p]
        k = [round(x / per) for x in d]
        if len(p) != 100 or any(b <= a for a, b in zip(k, k[1:])):
            verdict(False, f'{use} {ns} ns: {len(p)} stamps, periods {k[:8]}')
            continue
        # the grid through most of them: once more without the far ones
        near = range(100)
        for _ in range(3):
            mk, md = st.mean(k[i] for i in near), st.mean(d[i] for i in near)
            f = sum((k[i] - mk) * (d[i] - md) for i in near) / sum((k[i] - mk) ** 2 for i in near)
            e = [y - md - f * (x - mk) for x, y in zip(k, d)]
            near = [i for i in range(100) if abs(e[i]) < 0.6]
            if len(near) < 80:
                break
        ad = [(q[1] - q[0]) * 1000 for q in p]
        ok = len(near) >= 80 and max(map(abs, e)) < 1.5 and abs(f / per - 1) < 1e-4
        text = (f'{use:4} {ns} ns, {hz} Hz: period {(f / per - 1) * 1e6:+.1f} ppm, off the grid sd {st.pstdev(e):.3f} ns, '
                f'at most {max(map(abs, e)):.3f}, {100 - len(near)} over 0.6')
        if ns <= 0.5:
            by = sorted(range(100), key=lambda i: abs(e[i]))
            at = []
            for i in by[:4] + by[-4:]:
                h = seq(1000, pos=i + 1)
                x = edge(h['trig_pos'], h['data'][1]) if h['status'] & 1 and h['seg'] == i + 1 else None
                at.append(99. if x is None else x * h['sample_ns'] * h['decim'])
            off = max(abs(x - st.median(at[:4])) for x in at)
            ok &= off < 0.1
            text += f'; the edges of the 4 farthest and nearest within {off:.3f} ns of one place from the trigger'
        verdict(ok, f'{text}; adapter clock off by up to {max(map(abs, ad)):.0f} us')


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def seq(points, flags=0, pos=0, mask=1, ms=200):
            return frame(s, points, mask, ms, REQ_SEQ | flags, 50, pos)

        def run(points, limit=20.0, mask=1, flags=0):
            end = time.monotonic() + limit
            while True:
                h = seq(points, flags, mask=mask)
                if h['status'] & 1 or not h['status'] & (4 | ST_RETRY) or time.monotonic() > end:
                    return h

        def times():
            return [(float(m[1]), float(m[2])) for m in
                    re.finditer(r'^\d+ ([\d.]+) ms, adapter ([\d.]+) ms', cmd('seq584 times 1 6000'), re.M)]

        cmd('vert 1 200m dc -2.5 full')
        cmd('trig584 1 pos 0')
        try:
            print('1. segments')
            for use, ns, n, pts, count, hz in (
                    ('1234', 0.5, 1000, 1000, 2, 1000000), ('1234', 10, 1000000, 1000, 2, 10000),
                    ('1234', 0.5, 1000, 1000, 100, 1000000), ('1234', 1, 1000, 1000, 1000, 1000000),
                    ('1234', 2, 1000, 1000, 1500, 2000000), ('1234', 10, 130, 130, 4096, 2000000),
                    ('1234', 100, 1000, 1000, 200, 10000), ('1234', 2000, 1000, 1000, 60, 1000), ('1234', 5000, 1000, 1000, 40, 1000),
                    ('1234', 10000, 1000, 1000, 40, 1000), ('1234', 20000, 1000, 1000, 40, 500),
                    ('12', 0.25, 4000, 1000, 300, 500000), ('12', 0.25, 2000, 1000, 1000, 1000000),
                    ('1', 0.125, 8000, 1000, 500, 500000), ('1', 0.125, 1000, 1000, 3600, 2000000)):
                cmd(f'calbnc cal square {hz} 1000')
                cmd('seq584 off')
                cmd(f'tb584 {ns} {n} exact 0 {use}')
                cmd(f'seq584 {count}')
                t = time.monotonic()
                h = run(pts)
                t_all = time.monotonic() - t
                state = cmd('seq584').splitlines()[-1]
                if not h['status'] & 1:
                    verdict(False, f'{use} {ns} ns {n} x {count}: status {h["status"]:#x}, {state}')
                    continue
                full = h['seg_done'] == count and h['points'] == h['roll_first']
                ks = sorted({1, 2, count // 2, count // 2 + 1, count - 1, count} |
                            {1 + (i * 7919) % count for i in range(12)})
                w, t = [], time.monotonic()
                for k in ks:
                    g = seq(pts, pos=k)
                    w.append(off_grid(g, hz) if g['status'] & 1 and g['seg'] == k else None)
                t = (time.monotonic() - t) / len(ks)
                miss = [k for k, x in zip(ks, w) if x is None or x > 3 * ns * h['decim'] + 1]
                m = re.search(r'start ([\d.]+) us, at most ([\d.]+)', state)
                ed = re.search(r'(\d+) edges', state)
                verdict(full and not miss, f'{use:4} {ns:5} ns {n:7} x {count}: worst edge '
                        f'{max((x for x in w if x is not None), default=-1):.2f} ns, segments wrong {miss}; end to start '
                        f'{m[1]} us, at most {m[2]}; {t_all:.2f} s in all, a segment {t * 1000:.1f} ms, edges {ed[1]}')

            print('   plain triggered frames at slow rates')
            cmd('seq584 off')
            for ns, hz in ((1000, 1000), (2000, 1000), (5000, 1000), (10000, 1000), (20000, 500)):
                cmd(f'calbnc cal square {hz} 1000')
                cmd(f'tb584 {ns} 1000 exact')
                w = [off_grid(h, hz) if h['status'] & 1 else None for h in (frame(s, 1000, 1, 2000, 0, 50) for _ in range(20))]
                verdict(all(x is not None and x < 3 * ns for x in w), f'{ns} ns: {sum(x is None for x in w)} of 20 wrong')

            print('2. the order')
            for use in ('1234', '1'):
                cmd('calbnc cal square 1000 1000')
                cmd(f'tb584 10000 1000 exact 0 {use}')
                cmd('seq584 off')
                cmd('seq584 100')
                seq(1000)
                end = time.monotonic() + 10
                while seq(1000)['seg_done'] < 40 and time.monotonic() < end:
                    pass
                cmd('calbnc cal square 2000 1000')
                h = run(1000)
                n = [len(rec.edges(seq(1000, pos=k)['data'][1])) for k in range(1, 101)] if h['status'] & 1 else [0] * 100
                slow = [18 <= x <= 22 for x in n]
                fast = [38 <= x <= 42 for x in n]
                cut = slow.index(False)
                verdict(30 < cut < 90 and all(fast[cut + 1:]), f'{use}: 1 kHz up to segment {cut}, then 2 kHz: '
                        f'edges {n[cut - 2:cut + 3]}')

            print('3. time stamps')
            stamps(cmd, seq, run, times)

            print('4. ends')
            cmd('calbnc cal square 1000 1000')
            cmd('tb584 100 1000 exact')
            cmd('seq584 off')
            cmd('seq584 1500')
            run(1000, 0.4)
            seq(1000)
            h = seq(1000)
            k = h['seg_done']
            g = seq(1000, REQ_FORCE)
            verdict(h['status'] & 4 and g['status'] & 1 and k <= g['seg_done'] < 1500 and
                    g['points'] < g['roll_first'], f'STOP: {g["seg_done"]} of 1500')
            g = seq(1000, pos=g['seg_done'])
            verdict(g['status'] & 1 and off_grid(g, 1000) is not None, 'its last segment')
            verdict(seq(1000, pos=SEQ_ALL)['status'] & 1, 'all of it again')
            cmd('seq584 1500 300')
            seq(1000, REQ_AUTO)
            cmd('calbnc off')
            t = time.monotonic()
            h = run(1000, flags=REQ_AUTO)
            verdict(h['status'] & 1 and 0 < h['seg_done'] < 1500 and time.monotonic() - t < 2,
                    f'AUTO: {h["seg_done"]} of 1500, {time.monotonic() - t:.2f} s after the last trigger')
            h = seq(1000, REQ_AUTO)
            verdict(h['status'] & 4, 'then it waits for a first trigger')
            cmd('tb584 10 1000 exact')
            verdict(seq(1000, pos=1)['status'] & ST_RETRY, 'gone with a new time base')
            h = frame(s, 1000, 1, 100, 1, 50)
            verdict(h['status'] & 3, 'and a plain frame')
        finally:
            print('end:', cmd('seq584 off'), '|', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
