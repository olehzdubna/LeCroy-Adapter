#!/usr/bin/env python3
"""line584.py HOST [CHANNEL]: the LC584's trigger on the mains (trig584 line; docs/12 §11.50), half a minute, no signal needed:
 1. a sequence's time stamps, both slopes: a trigger in every period of 50 or 60 Hz, and how even they are
 2. the slopes lie half a period apart, by the adapter's clock at the end of each frame (good to about a millisecond)
 3. hold-off by events: every n + 1 periods
 4. hum on CHANNEL (default 1; from the mains, 50 mV or more at the BNC do well): it stands still, the other way up with the other
    slope, and where on it the trigger is
 5. the factory's record of the external input, as the adapter reads it from the EEPROM (nothing is set there)
Needs lc584 init and the wave port free (stop the screen first). Ends with the trigger on channel 1, DC, level 0."""
import cmath, math, os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_SEQ, ST_RETRY  # noqa: E402

bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    if len(sys.argv) < 2 or (len(sys.argv) > 2 and sys.argv[2] not in '1234'):
        sys.exit(__doc__)
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    mask = 1 << (ch - 1)
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def times(count):
            """the triggers of a sequence, ms after its first; [] without a complete one"""
            cmd(f'seq584 {count}')
            for _ in range(20):
                h = frame(s, 500, mask, 500, REQ_SEQ, 50, 0)
                if h['status'] & 1:
                    break
                if not h['status'] & (4 | ST_RETRY):
                    return []
            else:
                return []
            t = [frame(s, 500, mask, 500, REQ_SEQ, 50, k + 1)['seg_time'] * 1e3 for k in range(count)]
            cmd('seq584 off')
            return t

        def period(t):
            return (t[-1] - t[0]) / (len(t) - 1)

        def frames(slope, n):
            cmd(f'trig584 line {slope}')
            return [h for h in (frame(s, 1000, mask, 100, 0, 50) for _ in range(n)) if h['status'] & 1]

        cmd('seq584 off')
        cmd('trig584 edge')
        cmd('trig584 holdoff off')
        cmd('tb584 1 1000 exact 0 1234')
        mains = 0
        try:
            print('1. a trigger in each period')
            for slope in ('pos', 'neg'):
                cmd(f'trig584 line {slope}')
                t = times(40)
                if not t:
                    verdict(False, f'{slope}: no complete sequence of 40')
                    continue
                per = period(t)
                off = [y - x - per for x, y in zip(t, t[1:])]
                mains = mains or per
                verdict(min(abs(per * f / 1e3 - 1) for f in (50, 60)) < 0.005 and max(map(abs, off)) < 0.5,
                        f'{slope}: {per:.4f} ms, {1e3 / per:.3f} Hz; from one to the next {st.pstdev(off) * 1e3:.1f} us rms, {max(map(abs, off)) * 1e3:.0f} us at most off')
            if not mains:
                return 1

            print('2. the two slopes')
            at = {'pos': [], 'neg': []}
            for _ in range(6):
                for slope in at:
                    at[slope] += [h['time_us'] / 1e3 for h in frames(slope, 3)]
            if min(map(len, at.values())) < 18:
                verdict(False, f'frames without a trigger: {[18 - len(x) for x in at.values()]} of 18')
            else:
                d = [(y - x) / mains % 1 for x, y in zip(at['pos'], at['neg'])]
                m = cmath.phase(sum(cmath.exp(2j * math.pi * x) for x in d)) / (2 * math.pi) % 1
                verdict(abs(m - 0.5) < 0.09, f'negative {m * mains:.2f} ms after positive, of {mains:.2f} ms')

            print('3. hold-off by events')
            cmd('trig584 line pos')
            for n in (1, 3):
                cmd(f'trig584 holdoff events {n}')
                t = times(10)
                verdict(bool(t) and abs(period(t) / mains - n - 1) < 0.01, f'{n}: every {period(t) / mains if t else 0:.3f} periods')
            cmd('trig584 holdoff off')

            print(f'4. hum on channel {ch}')
            cmd(f'tb584 5000 {round(2e6 * mains / 5000 / 1000) * 1000} exact 0 1234')
            seen = {}
            for v in ('5m', '20m', '100m', '500m'):
                cmd(f'vert {ch} {v} dc 0 25m')
                time.sleep(0.3)                 # relays, and what the input still has from before
                h = (frames('pos', 2) or [None])[-1]
                print(f'  {v}/div: ' + (f'{min(h["data"][ch])} .. {max(h["data"][ch])} counts' if h else 'no trigger'))
                if h and max(map(abs, h['data'][ch])) < 120:
                    break
            for slope in ('pos', 'neg'):
                seen[slope] = []
                for h in frames(slope, 6):
                    dt = h['sample_ns'] * h['decim'] * 1e-6
                    n = min(len(h['data'][ch]), int(int(len(h['data'][ch]) * dt / mains) * mains / dt))
                    seen[slope].append(2 / n * sum(y * cmath.exp(-2j * math.pi * (i - h['trig_pos']) * dt / mains)
                                                   for i, y in enumerate(h['data'][ch][:n])))
            mean = {k: sum(x) / len(x) if x else 0 for k, x in seen.items()}
            each = st.mean(abs(x) for v in seen.values() for x in v) if any(seen.values()) else 0
            if each < 2:
                print(f'  {each:.1f} counts at {v}/div: too little to tell, not checked')
            else:
                turn = math.degrees(cmath.phase(mean['neg'] / mean['pos'])) % 360 if mean['pos'] else 0
                verdict(min(map(abs, mean.values())) > 0.95 * each and abs(turn - 180) < 15,
                        f'{each:.1f} counts at {v}/div; mean of 6 frames {abs(mean["pos"]) / each:.3f} and {abs(mean["neg"]) / each:.3f} of it; the slopes {turn:.0f} degrees apart')
                for slope, m in mean.items():   # as a sine: 0 degrees is its zero on the way up, 180 on the way down
                    deg = (math.degrees(cmath.phase(m)) + 90 + 180) % 360 - 180
                    print(f'  {slope}: the trigger is at {deg:+.0f} degrees of the wave on channel {ch}, {deg / 360 * mains:+.2f} ms from its rising zero')

            print('5. the external input\'s record')
            line = [x.strip() for x in cmd('trig584 std').splitlines() if 'external input' in x]
            verdict(bool(line) and 'implausible' not in line[0], line[0] if line else 'none')
        finally:
            for c in ('seq584 off', 'trig584 holdoff off', 'trig584 1 pos 0 dc', 'tb584 1 1000 exact 0 1234'):
                cmd(c)
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
