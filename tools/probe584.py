#!/usr/bin/env python3
"""probe584.py HOST [CH] [--cal]: a FET probe (AP020) on the LC584, set by the firmware (probe584, docs/12 §11.43): where the trace lands with
offsets of -3, 0 and 3 div at DC, AC and Grounded, its noise, and that the first frame after a vert is right. Without --cal nothing is on
its tip. --cal: the tip on the CAL BNC; its level in DC steps, and a 1 kHz square wave at DC and AC. The wave port must be free (stop the
screen first). Volts are at the tip. Ends at 50 mV/div at the BNC, DC, offset 0, the CAL BNC at its default. About 20 s."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

VDIVS = ['5m', '10m', '20m', '50m', '100m']             # at the BNC


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


def get(s, ch, points=1000):
    """divisions: the samples, and the header's offset"""
    h = frame(s, points, 1 << (ch - 1), 100, 2)
    c = h['ch'][ch - 1]
    return [x / 32 for x in h['data'][ch]], c['offset_div'], c


args = [x for x in sys.argv[1:] if x != '--cal']
cal = '--cal' in sys.argv
host, want = args[0], int(args[1]) if len(args) > 1 else 0
bad = 0
with Adapter(host) as a:
    lines = [x.split() for x in cmd(a, 'probe584').splitlines() if x.startswith('probe ')]
    print(*(' '.join(x) for x in lines), sep='\n')
    lines = [x for x in lines if len(x) >= 8 and want in (0, int(x[1]))]
    if not lines:
        raise SystemExit('no FET probe there')
    ch, atten, vmax, ac = int(lines[0][1]), float(lines[0][4]), float(lines[0][5]), 'ac' in lines[0][6].split(',')
    sock = socket.create_connection((host, PORT), timeout=10)
    cmd(a, 'tb584 20 1072')
    cmd(a, f'vert {ch} 50m dc 0 full')
    cmd(a, 'zero584 now')
    code = get(sock, ch)[2]
    print(f'ch{ch}: coupling {code["coupling"]} (0 DC, 1 AC, 2 GND), ring code {code["flags"] >> 4}')
    if code['coupling'] != 0 or code['flags'] >> 4 != 13:
        bad += 1
    out = cmd(a, f'vert {ch} {vmax * 2:g} dc 0 full')
    v = get(sock, ch)[2]['volts_per_div']
    print(f'{vmax * 2:g} V/div asked for: {out.splitlines()[0]}; the frame has {v:g} V/div')
    bad += abs(v / vmax - 1) > 0.001
    if not cal:
        for cpl in ('dc', 'ac', 'gnd') if ac else ('dc', 'gnd'):
            for v in VDIVS:
                volts = float(v[:-1]) / 1000
                row, first = [], []
                for off in (-3, 0, 3):
                    cmd(a, f'vert {ch} {v} {cpl} {off} full')
                    x, o, _ = get(sock, ch)
                    first.append(st.mean(x) - o)
                    time.sleep(0.05)
                    x, o, _ = get(sock, ch)
                    row.append(st.mean(x) - o)
                    noise = st.pstdev(x)
                print(f'{cpl:3s} {float(v[:-1]) * atten:5.0f} mV/div: off its place by ' + ' '.join(f'{r:+.3f}' for r in row) + ' div (' +
                      ' '.join(f'{r * volts * atten * 1e3:+6.1f}' for r in row) + ' mV), first frames ' + ' '.join(f'{r:+.3f}' for r in first) +
                      f'; noise {noise * volts * atten * 1e3:.1f} mV rms', flush=True)
                # the probe's own zero is some mV at the tip: only what the settings change counts
                bad += max(row) - min(row) > 0.15 or max(abs(x - y) for x, y in zip(row, first)) > 0.15
    else:
        for v, lo, hi in (('100m', 100, 1000), ('50m', 100, 1000), ('20m', 50, 500), ('10m', 50, 200)):
            volts = float(v[:-1]) / 1000
            cmd(a, f'vert {ch} {v} dc 0 full')
            m = []
            for mv in (lo, hi, lo, hi):
                cmd(a, f'calbnc dc square 1000 {mv}')
                time.sleep(0.05)
                x, _, c = get(sock, ch)
                assert abs(c['volts_per_div'] / volts - 1) < 0.001, c
                m.append(st.mean(x + get(sock, ch)[0]) * volts * atten)
            step = (m[1] + m[3] - m[0] - m[2]) / 2
            print(f'dc  {float(v[:-1]) * atten:5.0f} mV/div: CAL {lo} to {hi} mV reads {step * 1e3:.1f} mV, ratio {step * 1e3 / (hi - lo):.4f}, '
                  f'{lo} mV at {m[0] * 1e3:+.1f} mV', flush=True)
            bad += abs(step * 1e3 / (hi - lo) - 1) > 0.05
        for mv, v in ((1000, '10m'), (1000, '5m'), (500, '2m')):        # the probe's offset takes the level away, many screens of it
            volts = float(v[:-1]) / 1000
            cmd(a, f'calbnc dc square 1000 {mv}')
            m = []
            for part in (1, 0.98):
                cmd(a, f'vert {ch} {v} dc {-mv * part / 1000 / atten / volts:.2f} full')
                time.sleep(0.05)
                x, o, _ = get(sock, ch)
                m.append((st.mean(x), o))
            print(f'dc  {volts * 1000 * atten:5.0f} mV/div, offset {m[0][1]:+.1f} div: CAL {mv} mV reads {(m[0][0] - m[0][1]) * volts * atten * 1e3:.1f} mV, trace at '
                  f'{m[0][0]:+.2f} div; {0.02 * mv:.0f} mV less offset moves it by {(m[1][0] - m[0][0]) * volts * atten * 1e3:.1f} mV', flush=True)
            bad += abs((m[0][0] - m[0][1]) * volts * atten * 1000 / mv - 1) > 0.03
        cmd(a, 'calbnc cal square 1000 1000')
        cmd(a, 'tb584 1000 4288')                       # 4 periods
        for cpl in ('dc', 'ac') if ac else ('dc',):
            cmd(a, f'vert {ch} 20m {cpl} {-2.5 if cpl == "dc" else 0} full')
            time.sleep(0.3)
            x, o, _ = get(sock, ch, 4000)
            x.sort()
            lo, hi = ((st.mean(x[int(len(x) * p):int(len(x) * (p + 0.1))]) - o) * 0.02 * atten for p in (0.1, 0.8))
            print(f'{cpl:3s} 1 kHz: {lo * 1e3:+.1f} to {hi * 1e3:+.1f} mV, {(hi - lo) * 1e3:.1f} mV', flush=True)
        cmd(a, 'calbnc default')
        cmd(a, 'tb584 20 1072')
    cmd(a, f'vert {ch} 50m dc 0 full')
    print(cmd(a, 'probe584'))
print(f'{bad} bad')
