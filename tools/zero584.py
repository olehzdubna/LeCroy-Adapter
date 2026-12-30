#!/usr/bin/env python3
"""zero584.py HOST [CH...]: the zeros the LC584 finds by itself (zero584, docs/12 §11.42), on inputs with nothing on their BNCs
(default 3 and 4): where the trace is with the calibration tables' own zeros, then with the ones found, at DC 1 Mohm and at 50 ohm;
how well ten runs agree and what they take; and that the input is back in the first frames after a run, DC and AC coupled.
The wave port must be free (stop the screen first). Ends at 500 mV/div, DC 1 Mohm, automatic runs on. About 25 s."""
import os, re, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

VDIVS = ['2m', '3.1m', '5m', '7m', '10m', '20m', '35m', '50m', '100m', '0.35', '500m', '1', '5']


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


def level(s, chans, drop=1):
    mask = sum(1 << (c - 1) for c in chans)
    for _ in range(drop):
        frame(s, 500, mask, 100, 2)
    d = [frame(s, 500, mask, 100, 2)['data'] for _ in range(2)]
    return [st.mean(d[0][c] + d[1][c]) / 32 for c in chans]


def table(a, s, chans, cpl, text):
    rows = []
    for v in VDIVS:
        if cpl == 'dc50' and v == '5':
            continue
        for c in chans:
            cmd(a, f'vert {c} {v} {cpl} 0 full')
        time.sleep(0.15)                                 # an open input settles after the attenuator's relays
        rows.append(level(s, chans))
    for i, c in enumerate(chans):
        print(f'ch{c} {cpl:4s} {text:7s} ' + ' '.join(f'{r[i]:+.3f}' for r in rows) + f'  worst {max(abs(r[i]) for r in rows):.3f} div', flush=True)


def found(out):
    """the codes by input: (1 Mohm, 50 ohm or None)"""
    r = {}
    for m in re.finditer(r'^ch(\d):(.*)$', out, re.M):
        z = [re.search(p + r' ([-+.\d]+) codes', m[2]) for p in ('1 Mohm', 'grounded')]
        r[int(m[1])] = [float(x[1]) if x else None for x in z]
    return r


host = sys.argv[1]
chans = [int(x) for x in sys.argv[2:]] or [3, 4]
bad = 0
with Adapter(host) as adapter:
    sock = socket.create_connection((host, PORT), timeout=10)
    cmd(adapter, 'tb584 20 1072')
    cmd(adapter, 'zero584 clear')
    print('V/div', *VDIVS)
    for cpl in ('dc', 'dc50'):
        cmd(adapter, 'zero584 clear')
        table(adapter, sock, chans, cpl, 'tables')
        cmd(adapter, f'vert all 500m {cpl} 0 full')
        cmd(adapter, 'zero584 now')
        table(adapter, sock, chans, cpl, 'found')
    for i, cpl in enumerate(('dc', 'dc50')):
        cmd(adapter, f'vert all 500m {cpl} 0 full')
        runs, ms = [], []
        for _ in range(10):
            out = cmd(adapter, 'zero584 now')
            runs.append(found(out))
            ms.append(int(re.search(r'the last (\d+) ms', out)[1]))
        for c in range(1, 5):
            z = [r[c][i] for r in runs]
            bad += max(z) - min(z) > 2
            print(f'ch{c} {cpl:4s}: ten runs {min(z):+.1f} to {max(z):+.1f} codes', flush=True)
        print(f'{min(ms)} to {max(ms)} ms a run', flush=True)
    for cpl in ('dc', 'ac', 'dc50'):
        cmd(adapter, f'vert all 2m {cpl} 0 full')
        time.sleep(0.5)
        level(sock, chans, 10)
        cmd(adapter, 'zero584 now')
        mask = sum(1 << (c - 1) for c in chans)
        f = [frame(sock, 500, mask, 100, 2)['data'] for _ in range(12)]
        for c in chans:
            m = [st.mean(x[c]) / 32 for x in f]
            end = st.mean(m[-4:])
            bad += abs(m[0] - end) > 0.15
            print(f'ch{c} {cpl:4s} 2m/div after a run: ' + ' '.join(f'{x:+.3f}' for x in m), flush=True)
    cmd(adapter, 'vert all 500m dc 0 full')
    cmd(adapter, 'zero584 auto on')
    print(cmd(adapter, 'zero584 now'))
    print(cmd(adapter, 'tb584 10 1072'))
print(f'{bad} bad')
sys.exit(bad != 0)
