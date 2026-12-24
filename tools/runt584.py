#!/usr/bin/env python3
"""runt584.py HOST: the runt trigger of the LC584 (trig584 runt, upper; docs/12 §11.31), the CAL output on BNC 1.
Each pulse of a square wave is a runt when the second level is beyond its top (its bottom for negative ones), and none is
when the level is within the pulse.
  1. triggers or not, for both signs, alone and with width limits, and where: the time from the pulse's end
  2. the second level: where the runts begin, by halving, against the top and the bottom in the record
  3. the 25 ns pulse
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the edge trigger and
calbnc default."""
import os, socket, statistics as st, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402
from smart584 import edge  # noqa: E402

DIV = 32	# counts
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n):
            r = [frame(s, 1000, 1, 60, 0, 50) for _ in range(n)]
            return [h for h in r if h['status'] & 1]

        def levels(neg, first, second):
            """first: the level the pulse starts from; second: the one a runt does not reach"""
            lo, hi = (second, first) if neg else (first, second)
            cmd(f'trig584 upper {hi:.3f}')
            cmd(f'trig584 1 {"neg" if neg else "pos"} {lo:.3f}')

        def flat():
            """bottom and top of the signal, divisions"""
            cmd('trig584 edge')
            cmd('trig584 1 pos 0')
            got = shots(3)
            if not got:
                raise SystemExit('no trigger on channel 1: is the CAL cable on BNC 1?')
            d = sorted(x for h in got for x in h['data'][1])
            return d[len(d) // 10] / DIV, d[-len(d) // 10] / DIV

        try:
            cmd('vert 1 200m dc -2.5 full')
            cmd('tb584 1 1000 exact 0 1234')
            cmd('calbnc cal square 1000000 1000')
            print('1. runts or not, 1 MHz square wave (pulses of 500 ns)')
            print('  signal from %.2f to %.2f div' % flat())
            for neg in (False, True):
                k, name = -1 if neg else 1, 'negative' if neg else 'positive'
                res = []
                for second, runt in ((4, True), (3.2, True), (1.5, False), (0.5, False)):
                    levels(neg, 0, k * second)
                    for lim, passes in (('', True), ('gt 400', True), ('gt 600', False), ('lt 600', True), ('lt 400', False),
                                        ('lt 600 gt 400', True), ('lt 900 gt 600', False), ('lt 400 gt 600', False),
                                        ('lt 600 gt 900', True), ('gt 50', True), ('lt 50', False)):
                        cmd(f'trig584 runt {lim}'.strip())
                        res.append((k * second, lim, 3 if runt and passes else 0, len(shots(3))))
                wrong = [x for x in res if x[2] != x[3]]
                verdict(not wrong, f'{name}: {len(res) - len(wrong)} of {len(res)} as they should'
                        f'{", not (second level, limits, wanted, got of 3): " + str(wrong) if wrong else ""}')
                levels(neg, 0, k * 4)
                for lim in ('', 'gt 400', 'lt 600'):
                    cmd(f'trig584 runt {lim}'.strip())
                    e = [x for x in (edge(h, not neg) for h in shots(12)) if x is not None]
                    verdict(len(e) == 12 and abs(st.mean(e)) < 10, f'{name} {lim or "any width"}: {len(e)} of 12, ' +
                            (f'the trigger {st.mean(e):+.2f} ns after the end, sd {st.pstdev(e):.2f}' if e else 'no end of one'))

            print('2. the second level: the runts begin at')
            for off, mv in ((-2.5, 1000), (-1, 600), (-2, 600)):
                cmd(f'vert 1 200m dc {off} full')
                cmd(f'calbnc cal square 1000000 {mv}')
                lo_v, hi_v = flat()
                mid = (lo_v + hi_v) / 2
                for neg in (False, True):
                    k, end = (-1, lo_v) if neg else (1, hi_v)
                    cmd('trig584 runt')
                    near, far = mid + k * 0.3, end + k * 1.5	# within the pulse, beyond it
                    while abs(far - near) > 0.01:
                        x = (near + far) / 2
                        levels(neg, mid, x)
                        if len(shots(3)) > 1:
                            far = x
                        else:
                            near = x
                    x = (near + far) / 2
                    verdict(abs(x - end) < 0.4, f'{"negative" if neg else "positive"}: {x:+.2f} div, the pulse ends at '
                            f'{end:+.2f}: {x - end:+.2f}')

            print('3. the 25 ns pulse')
            cmd('vert 1 200m dc -2.5 full')
            cmd('calbnc cal pulse 1000000 1000')
            res = []
            for second, lim, want in ((4, '', 3), (0.5, '', 0), (4, 'gt 15', 3), (4, 'gt 35', 0), (4, 'lt 35', 3), (4, 'lt 15', 0),
                                      (4, 'lt 35 gt 15', 3), (0.5, 'lt 35 gt 15', 0)):
                levels(False, 0, second)
                cmd(f'trig584 runt {lim}'.strip())
                res.append((second, lim, want, len(shots(3))))
            wrong = [x for x in res if x[2] != x[3]]
            verdict(not wrong, f'{len(res) - len(wrong)} of {len(res)} as they should{", not: " + str(wrong) if wrong else ""}')
        finally:
            print('end:', cmd('trig584 edge').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('calbnc default'), '|', cmd('tb584 10 1072'))
        h = frame(s, 1000, 1, 300, 0, 50)
        verdict(h['status'] & 1, 'and the edge trigger again')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
