#!/usr/bin/env python3
"""longrec584.py HOST: full-rate records of one channel on the wave port (WAVE_POINTS_LONG, docs/23 §1): up to
65535 points, decimation 1, FORCE. The CAL output, a 1 MHz square wave of 1 V, cabled to BNC 1, 200 mV/div at
-2.5 div. For each sample period and length: the time a request takes, the header (points, decim, sample period),
the square wave's frequency from its rising edges (1 MHz against the scope's own clock) and its levels. Then a
normal four-channel frame still works. Needs lc584 init and the wave port free (stop the screen first). Ends with
calbnc default and tb584 10 1072."""
import os, socket, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

FORCE, AUTO = 2, 1
CASES = [(20, 65535), (20, 16384), (100, 65535), (2, 65535), (1, 65535), (0.5, 65535)]


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=20)
    print(cmd(a, 'vert 1 200m dc -2.5 full'))
    print(cmd(a, 'calbnc cal square 1000000 1000'))
    for ns, n in CASES:
        print(cmd(a, f'tb584 {ns} {n}'))
        frame(s, n, 0x1, 100, FORCE)            # the first after the change
        times, freqs, his, los = [], [], [], []
        for k in range(5):
            t0 = time.monotonic()
            h = frame(s, n, 0x1, 100, FORCE)
            times.append(time.monotonic() - t0)
            if h['status'] & 0x8 or h['points'] != n:
                print(f'  {ns} ns {n}: status {h["status"]:#x}, points {h["points"]}')
                break
            v = h['data'][1]
            rises = [i for i in range(1, len(v)) if v[i - 1] < 0 <= v[i]]
            if len(rises) >= 2:
                freqs.append((len(rises) - 1) / ((rises[-1] - rises[0]) * h['sample_ns'] * 1e-9))
            his.append(sum(x for x in v if x > 40) / max(1, sum(1 for x in v if x > 40)))
            los.append(sum(x for x in v if x < -40) / max(1, sum(1 for x in v if x < -40)))
        if not freqs:
            continue
        f = sum(freqs) / len(freqs)
        print(f'  {ns} ns x {n}: decim {h["decim"]}, rec {h["rec_points"]}, {h["sample_ns"]:.2f} ns; request '
              f'{min(times) * 1e3:.0f}..{max(times) * 1e3:.0f} ms ({n / min(times) / 1e6:.2f} MS a second); '
              f'square {f / 1e6:.6f} MHz ({(f / 1e6 - 1) * 1e6:+.0f} ppm), levels {sum(his) / len(his):+.1f} / '
              f'{sum(los) / len(los):+.1f} counts')
    print(cmd(a, 'tb584 10 1072'))
    h = frame(s, 1072, 0xf, 200, AUTO)
    print(f'  four channels, 1072 points: status {h["status"]:#x}, points {h["points"]}, mask {h["ch_mask"]:#x}')
    s.close()
    print('end:', cmd(a, 'calbnc default'))
