#!/usr/bin/env python3
"""burst584.py HOST: many sweeps in one frame on the LC584 (WAVE_REQ_BURST, docs/12 §11.37). The CAL output on BNC 1, a square
wave of 1 V made by the scope itself: the trigger on its rising edge, 1 kHz to 2 MHz.
  1. sweeps a second with bursts and without, at several time bases, with one input and four; and in every sweep the edge at its
     own trigger's place, spread no more than in single frames, no two sweeps the same
  2. a burst with a histogram and level crossings: these belong to the last sweep, all else as before
  3. slow triggers, none in NORMAL and AUTO, a setting on the way, a request that asks for more than fits
Needs lc584 init with the V/div table and the wave port free (stop the screen first). About 40 s. Ends with calbnc default."""
import os, socket, statistics as st, sys, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_AUTO, ST_BURST  # noqa: E402

MS = 20                                 # a burst's time, as the screen asks for it
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def sweeps(h):
    """all sweeps of a frame, oldest first"""
    return h['sweeps'] + [(h['trig_pos'], h['data'])]


def edge(pos, d):
    """points from the trigger's place to the nearest rising crossing of the middle; None without one within 20"""
    mid, best = (max(d) + min(d)) / 2, None
    for i in range(max(1, int(pos) - 20), min(len(d), int(pos) + 22)):
        if d[i - 1] < mid <= d[i]:
            x = i - 1 + (mid - d[i - 1]) / (d[i] - d[i - 1]) - pos
            best = x if best is None or abs(x) < abs(best) else best
    return best


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def run(seconds, points, mask, burst, flags=0, **kw):
            """frames for so long: them, and the time they took"""
            r, t0 = [], time.monotonic()
            while time.monotonic() - t0 < seconds:
                r.append(frame(s, points, mask, 500, flags, 50, burst=burst, **kw))
            return r, time.monotonic() - t0

        cmd('vert 1 200m dc -2.5 full')
        cmd('trig584 1 pos 0')
        try:
            print('1. sweeps a second')
            # ns a sample, points, samples a point, CAL Hz
            for ns, pts, dec, hz in ((0.5, 104, 1, 2000000), (0.5, 104, 1, 100000), (0.5, 104, 1, 5000), (0.5, 104, 1, 1000),
                                     (0.5, 1024, 1, 1000000), (0.5, 1072, 10, 100000), (10, 1072, 1, 20000), (10, 1072, 10, 2000)):
                cmd(f'calbnc cal square {hz} 1000')
                cmd(f'tb584 {ns} {pts * dec} exact 0 1234')
                for mask in (1, 0xf):
                    one, t1 = run(0.8, pts, mask, None)
                    many, t2 = run(1.0, pts, mask, (255, MS))
                    every = [x for h in many for x in sweeps(h)]
                    ok = all(h['status'] & 1 for h in one + many) and len(every) > len(many)
                    ok &= all(len(d[1]) == pts and len(d) == len(h['data']) for h in many for _, d in sweeps(h))
                    e1 = [edge(h['trig_pos'], h['data'][1]) for h in one]
                    e2 = [edge(p, d[1]) for p, d in every]
                    lost = sum(e is None for e in e1 + e2)
                    e1, e2 = ([e for e in x if e is not None] or [99.] for x in (e1, e2))
                    m = st.median(e1)
                    off, far1, far2 = st.median(e2) - m, max(abs(e - m) for e in e1), max(abs(e - m) for e in e2)
                    same = sum(x[1] == y[1] for h in many for x, y in zip(sweeps(h), sweeps(h)[1:]))
                    ok &= lost == 0 and abs(off) < 0.25 and far2 < 1.5 * far1 + 0.5 and same < len(every) / 20
                    n = [len(sweeps(h)) for h in many]
                    verdict(ok, f'{ns:4} ns x {dec:2}, {pts:4} points, {len(many[0]["data"])} inputs, {hz:7} Hz: {len(every) / t2:6.0f} a second '
                            f'({len(one) / t1:4.0f} without), {min(n)} to {max(n)} in {t2 / len(many) * 1e3:.1f} ms; edge {off:+.3f} points off, '
                            f'at most {far2:.2f} ({far1:.2f}), {lost} without, {same} the same')

            print('2. with a histogram and crossings')
            cmd('calbnc cal square 100000 1000')
            cmd('tb584 0.5 107200 exact 0 1234')
            for burst in (None, (255, 60)):
                r, _ = run(1.0, 1072, 0xf, burst, hist=(0, 1072), cross=1, edges=1)
                ok = all(h['status'] & 1 and sum(h['hist'][1]) == 107101 and 1 in h['cross'] and 1 in h['edges'] for h in r)
                # the edge nearest to the trigger, in samples, from the crossings of all samples
                near = [min((x - h['trig_pos'] * 100 for x, up in h['cross'][1][2] if up), key=abs) for h in r] if ok else [99]
                rise = st.median(h['edges'][1][0][0] for h in r) * 0.5 if ok else 0
                verdict(ok and max(map(abs, near)) < 4 and (burst is None or min(len(h['sweeps']) for h in r) > 0),
                        f'{len(r)} frames of {len(sweeps(r[0]))} sweeps: the crossing at the trigger {st.median(near):+.2f} samples from it, '
                        f'at most {max(map(abs, near)):.2f}; rise {rise:.2f} ns')

            print('3. other cases')
            cmd('tb584 0.5 104 exact 0 1234')
            cmd('calbnc cal square 500 1000')
            r, t = run(1.0, 104, 0xf, (255, MS))
            n = [len(sweeps(h)) for h in r]
            verdict(all(h['status'] & 1 for h in r) and max(n) <= 12, f'500 Hz: {min(n)} to {max(n)} sweeps in {t / len(r) * 1e3:.1f} ms')
            cmd('calbnc cal square 100000 1000')
            r, t = run(0.5, 104, 0xf, (3, MS))
            verdict(all(len(h['sweeps']) == 3 for h in r), f'3 more asked for: {sorted({len(h["sweeps"]) for h in r})} in {t / len(r) * 1e3:.1f} ms')
            cmd('tb584 0.5 1024 exact 0 1234')
            r, t = run(0.8, 1024, 0xf, (255, 200))
            verdict(all(h['status'] & 1 and len(h['sweeps']) == 14 for h in r),
                    f'200 ms: {sorted({len(h["sweeps"]) for h in r})} more, a frame has room for 14')
            cmd('trig584 1 pos 3.9')
            h = frame(s, 1024, 0xf, 100, 0, 50, burst=(255, MS))
            g = frame(s, 1024, 0xf, 100, REQ_AUTO, 50, burst=(255, MS))
            verdict(h['status'] == 4 and g['status'] == 2 and not g['sweeps'], f'no trigger: status {h["status"]:#x} in NORMAL, {g["status"]:#x} in AUTO')
            cmd('trig584 1 pos 0')
            # another trigger level and back while bursts are on their way: every sweep that comes is one with its edge
            cmd('tb584 0.5 104 exact 0 1234')
            end, sets = time.monotonic() + 1.5, []

            def change():
                while time.monotonic() < end:
                    cmd(f'trig584 1 pos {len(sets) % 2 * 0.2:g}')
                    sets.append(1)
                    time.sleep(0.03)

            t = threading.Thread(target=change)
            t.start()
            r, _ = run(1.5, 104, 0xf, (255, MS))
            t.join()
            e = [edge(p, d[1]) for h in r if h['status'] & 1 for p, d in sweeps(h)]
            got = sum(h['status'] & 1 for h in r)
            verdict(got > len(r) / 2 and all(x is not None and abs(x) < 4 for x in e) and all(h['status'] in (1, 4, 1 | ST_BURST) for h in r),
                    f'the level set {len(sets)} times meanwhile: {got} of {len(r)} frames, {len(e)} sweeps, the edge at most '
                    f'{max((abs(x) for x in e if x is not None), default=99):.2f} points off')
        finally:
            for line in ('trig584 1 pos 0', 'vert 1 500m dc 0 full', 'calbnc default'):
                cmd(line)
    print(f'{bad} bad')
    sys.exit(bad != 0)


if __name__ == '__main__':
    main()
