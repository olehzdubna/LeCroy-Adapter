#!/usr/bin/env python3
"""ris584.py HOST: RIS on the LC584 (tb584 ... ris, docs/12 §11.26). The CAL output, a square wave of 1 V, on BNC 1;
hardware trigger on its rising edge.
  1. complete frames at 20 to 250 ps a step: their time and triggers for several frequencies (the CAL signal is made from
     the scope's own clock, so its triggers can miss some places between the samples; another signal's do not)
  2. the edge of RIS frames against single shots at 8 GS/s (input 1 alone): the shape, the place at the trigger
  3. NORMAL with a slow signal goes on from one request to the next; AUTO without a trigger; a setting on the way
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_AUTO  # noqa: E402

ST_RIS = 0x100
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def at(h, t):
    """the trace at t ns after the trigger, linear between points"""
    x = h['trig_pos'] + t / (h['sample_ns'] * h['decim'])
    i = int(x // 1)
    d = h['data'][1]
    return d[i] + (d[i + 1] - d[i]) * (x - i)


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def whole(points, limit=6.0, mask=0xf):
            """a complete frame as NORMAL gets it; the requests it took"""
            t, n = time.monotonic(), 0
            while True:
                h = frame(s, points, mask, 500, 0, 50)
                n += 1
                if not h['status'] & 4 or time.monotonic() - t > limit:
                    return h, time.monotonic() - t, n

        cmd('vert 1 200m dc -2.5 full')
        cmd('trig584 1 pos 0')
        try:
            print('1. complete frames')
            for ps, pts, dec, hz in ((20, 134, 1, 1000000), (20, 542, 1, 1000000), (20, 542, 1, 500000), (20, 542, 1, 200000),
                                     (20, 542, 1, 100000), (20, 1024, 5, 100000), (50, 1024, 10, 100000),
                                     (100, 1024, 10, 50000), (250, 1024, 20, 20000)):
                cmd(f'calbnc cal square {hz} 1000')
                cmd(f'tb584 {ps / 1000} {pts * dec} exact 0 1234 ris')
                r = [whole(pts) for _ in range(6)]
                h = r[-1][0]
                ok = all(x['status'] & 1 and x['status'] & ST_RIS and x['points'] == pts for x, _, _ in r)
                full = sum(x['seg_done'] == x['seg'] for x, _, _ in r)
                verdict(ok, f'{ps:3} ps x {dec:2}, {pts:4} points, {hz:7} Hz: {full} of 6 complete ({h["seg_done"]} of '
                        f'{h["seg"]} sets in the last), triggers {[x["roll_first"] for x, _, _ in r]}, '
                        f'{st.median(t for _, t, _ in r) * 1000:.0f} ms')

            print('2. the edge')
            cmd('calbnc cal square 100000 1000')
            grid = [x * 0.1 for x in range(-20, 31)]
            cmd('tb584 0.125 1024 exact 0 1')
            ref = [h for h in (frame(s, 1024, 1, 500, 0, 50) for _ in range(60)) if h['status'] & 1]
            mean = [st.mean(at(h, t) for h in ref) for t in grid]
            one = [st.pstdev([at(h, t) for h in ref]) for t in grid]
            cmd('tb584 0.02 542 exact 0 1234 ris')
            ris = [h for h in (whole(542)[0] for _ in range(20)) if h['status'] & 1]
            m2 = [st.mean(at(h, t) for h in ris) for t in grid]
            sl = max((mean[i + 1] - mean[i - 1]) / 0.2 for i in range(1, len(grid) - 1))
            # the shift that fits best, then what is left
            def cost(d):
                return sum((st.mean(at(h, t + d) for h in ris[:6]) - v) ** 2 for t, v in zip(grid, mean))
            d = min((x * 0.01 for x in range(-50, 51)), key=cost)
            left = [st.mean(at(h, t + d) for h in ris) - v for t, v in zip(grid, mean)]
            rough = []
            for h in ris:
                x, c = h['data'][1], int(h['trig_pos'])
                rough += [x[i] - (x[i - 1] + x[i + 1]) / 2 for i in range(c - 100, c + 150)]
            verdict(abs(d) < 0.2 and max(map(abs, left)) < 6, f'against 8 GS/s ({len(ref)} shots): shift {d * 1000:+.0f} ps, '
                    f'then at most {max(map(abs, left)):.1f} counts off (rms {st.mean(x * x for x in left) ** .5:.2f}); steepest '
                    f'{sl:.0f} counts/ns')
            verdict(st.pstdev(rough) < 6, f'point to point: rms {st.pstdev(rough):.2f} counts, worst '
                    f'{max(map(abs, rough)):.0f}; one 8 GS/s shot against their mean {max(one):.1f}')
            print('   ', ' '.join(f'{v:.0f}' for v in mean[::3]), '(8 GS/s)')
            print('   ', ' '.join(f'{v:.0f}' for v in m2[::3]), '(RIS)')

            print('3. progress and ends')
            cmd('calbnc cal square 500 1000')
            cmd('tb584 0.02 542 exact 0 1234 ris')
            seen, t = [], time.monotonic()
            while time.monotonic() - t < 8:
                h = frame(s, 542, 1, 40, 0, 50)
                seen.append(h['seg_done'])
                if not h['status'] & 4:
                    break
            verdict(len(seen) > 2 and seen == sorted(seen) and h['status'] & 1, f'NORMAL, 500 Hz: sets {seen[:12]} .. {seen[-1]}')
            frame(s, 542, 1, 20, 0, 50)
            cmd('vert 1 200m dc -2.4 full')
            h = frame(s, 542, 1, 1, 0, 50)
            verdict(h['status'] & 4 and h['seg_done'] <= 2, f'starts again after a setting: {h["seg_done"]} sets')
            t = time.monotonic()
            h = frame(s, 542, 1, 200, REQ_AUTO, 50)
            verdict(h['status'] & 1 and time.monotonic() - t < 0.6, f'AUTO: {h["seg_done"]} of {h["seg"]} sets after 0.2 s')
            cmd('calbnc off')
            time.sleep(0.1)
            h = frame(s, 542, 0xf, 200, REQ_AUTO, 50)
            verdict(h['status'] & 2 and h['points'] == 542, f'AUTO without a trigger: status {h["status"]:#x}')
            cmd('tb584 10 1000 exact')
            cmd('calbnc cal square 1000 1000')
            h = frame(s, 1000, 1, 500, 0, 50)
            verdict(h['status'] & 1 and not h['status'] & ST_RIS, 'and a plain frame')
        finally:
            print('end:', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
