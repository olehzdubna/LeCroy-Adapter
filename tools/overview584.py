#!/usr/bin/env python3
"""overview584.py HOST [CH] [--x10]: a sequence with all its segments in one frame, on the LC584 (docs/12 §11.45). The CAL output on
input CH (default 1). At the fast time bases, with the points the screen asks for: every segment's share of the frame against
that segment's own frame, cut to the screen's 10 divisions at its own trigger. Many segments (minimum and maximum) too.
--x10: the signal comes through a 1:10 probe.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default. 20 s."""
import os, socket, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_SEQ, SEQ_ALL  # noqa: E402


def main():
    args = [x for x in sys.argv[1:] if x != '--x10']
    ch = int(args[1]) if len(args) > 1 else 1
    bad = 0
    with Adapter(args[0]) as a, socket.create_connection((args[0], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def seq(points, pos=0, part=None):
            return frame(s, points, 1 << (ch - 1), 200, REQ_SEQ, 50, pos, part=part)

        cmd(f'vert {ch} {"20m" if "--x10" in sys.argv else "200m"} dc -2.5 full')
        cmd(f'trig584 {ch} pos 0')
        cmd('calbnc cal square 2000000 1000')
        two = '14' if ch in (1, 4) else '23'
        try:
            # the sample period, the inputs, the points on the screen and in a frame
            for ns, use, on, pts in ((0.125, str(ch), 16, 49), (0.25, two, 20, 53), (0.5, '1234', 20, 53), (0.5, '1234', 200, 236)):
                for count in (10, 100, 600, 3000):
                    part = (pts // 2 - on // 2, pts // 2 - on // 2 + on)
                    cmd('seq584 off')
                    cmd(f'tb584 {ns} {pts} exact 0 {use}')
                    cmd(f'seq584 {count}')
                    end = time.monotonic() + 8
                    while (h := seq(pts, 0, part))['status'] & 1 == 0 and time.monotonic() < end:
                        pass
                    t = time.monotonic()
                    h = seq(pts, SEQ_ALL, part)
                    t = time.monotonic() - t
                    whole = seq(pts, SEQ_ALL)
                    if not h['status'] & 1 or h['points'] != h['roll_first']:
                        print(f'{ns} ns x {count}: status {h["status"]:#x}, {h["seg_done"]} segments  <-- BAD')
                        bad += 1
                        continue
                    per, d = h['points'] / count, h['data'][ch]         # points a segment; below 2: some segments share 2
                    share = 1 if per >= 2 else round(2 / per)
                    n, wrong, wide = int(per * share), [], 0
                    for i in range(0, h['points'] // n, max(1, h['points'] // n // 15)):
                        cut = []
                        for k in range(i * share, min(count, (i + 1) * share)):
                            g = seq(pts, k + 1)
                            at = min(max(int(part[0] + g['trig_pos'] - pts * 50 // 100 + 0.5), 0), pts - on)
                            cut += g['data'][ch][at:at + on]
                        got = d[i * n:(i + 1) * n]
                        ok = got == tuple(cut) if n == on else (min(got), max(got)) == (min(cut), max(cut))
                        if not ok:
                            wrong.append(i + 1)
                    w = whole['data'][ch]
                    wide = (max(w) - min(w), max(d) - min(d))
                    bad += len(wrong) != 0
                    print(f'{ns:5} ns, {use:4}, {on:3} of {pts:3} points x {count:4}: {n:3} points for {share} segment(s), '
                          f'{t * 1000:4.0f} ms; height without margins {wide[1]} counts, with them {wide[0]}; wrong {wrong}'
                          f'{"  <-- BAD" if wrong else ""}', flush=True)
        finally:
            print('end:', cmd('seq584 off'), '|', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
