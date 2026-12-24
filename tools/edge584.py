#!/usr/bin/env python3
"""edge584.py HOST: is the LC584's trigger path slower than its samples (docs/12 §11.29)?
The CAL output's 25 ns pulse on BNC 1. For levels from -2 to +2 divisions:
  - the edge trigger's time after the edge in the record crosses the same level, rising and falling
  - the pulse's width in the record, and the width the trigger chip finds (where ">=" changes over, by halving)
A slower trigger path is later the further an edge has to go: rising edges at high levels, falling ones at low levels;
the difference of the two times then is what the chip's width has over the record's. The levels are compared as they act:
1.059 x the level set, + 0.079 divisions for a rising edge, - 0.148 for a falling one (level584.py).
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the edge trigger at
level 0 and calbnc default."""
import os, socket, statistics as st, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from smart584 import edge  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

CPD = 32


def acts(div, falling):
    return CPD * (1.059 * div + (-0.148 if falling else 0.079))


def crossings(h, div):
    """ns from the rising to the falling edge around the trigger, each at the level that acts for it"""
    up, down = edge(h, False, acts(div, False)), edge(h, True, acts(div, True))
    return None if up is None or down is None else up - down


def main():
    rows = []
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n):
            return [h for h in (frame(s, 1000, 1, 60, 0, 50) for _ in range(n)) if h['status'] & 1]

        cmd('trig584 edge')
        cmd('vert 1 200m dc -2.5 full')
        cmd('tb584 0.5 1000 exact 0 1234')
        cmd('calbnc cal pulse 1000000 1000')
        try:
            for div in (-2, -1.5, -1, -0.5, 0, 0.5, 1, 1.5, 2):
                t, w = {}, []
                cmd('trig584 edge')
                for slope in ('pos', 'neg'):
                    cmd(f'trig584 1 {slope} {div}')
                    got = shots(16)
                    e = [x for x in (edge(h, slope == 'neg', acts(div, slope == 'neg')) for h in got) if x is not None]
                    w += [x for x in (crossings(h, div) for h in got) if x is not None]
                    t[slope] = (st.mean(e), st.pstdev(e), len(e)) if e else None
                if None in t.values() or not w:
                    print(f'{div:+.1f} div: no edges in the records')
                    continue
                rec = st.mean(w)
                cmd(f'trig584 1 pos {div}')
                lo, hi = max(1, rec - 15), rec + 15
                while hi - lo > 0.1:
                    mid = (lo + hi) / 2
                    cmd(f'trig584 width gt {mid:.2f}')
                    if len(shots(3)) > 1:
                        lo = mid
                    else:
                        hi = mid
                chip, want = (lo + hi) / 2, t['neg'][0] - t['pos'][0]
                rows.append((chip - rec, want))
                print(f'{div:+.1f} div: trigger after the rising edge {t["pos"][0]:+.2f} ns (sd {t["pos"][1]:.2f}, '
                      f'{t["pos"][2]}), the falling one {t["neg"][0]:+.2f} (sd {t["neg"][1]:.2f}, {t["neg"][2]}); width '
                      f'{rec:.2f} ns in the record, {chip:.2f} by the chip: {chip - rec:+.2f}, by the edges {want:+.2f}',
                      flush=True)
        finally:
            print('end:', cmd('trig584 edge').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    if not rows:
        return 1
    print(f'the chip\'s width less the record\'s: {min(d for d, _ in rows):+.2f} to {max(d for d, _ in rows):+.2f} ns; what '
          f'the edges\' times leave of it: rms {st.mean((d - e) ** 2 for d, e in rows) ** 0.5:.2f} ns, of '
          f'{st.mean(d * d for d, _ in rows) ** 0.5:.2f}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
