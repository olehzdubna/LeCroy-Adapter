#!/usr/bin/env python3
"""auto584.py SCREEN CHANNEL GENERATOR [SIGNAL...]: AUTO SETUP of the installed screen program (docs/20 §7) with signals from a Rigol DG800/DG900
(tools/dg900.py; GENERATOR as there), its output 1 by a plain cable on the channel's BNC, 1 Mohm. SCREEN is the ssh destination of the computer
at the scope's screen, SSH_ARGS more arguments for ssh. Its scopegui is stopped, started with that channel alone and an AUTO SETUP every 3 s, each
with another signal, and started again as a service: all settings are at their defaults then. 70 s for all of them; without SIGNAL all.
The generator gives up to +-5 V and is off at the end. A picture of the last one stays in SCREEN:/tmp/auto584.png."""
import os, re, shlex, subprocess, sys, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dg900 import Generator  # noqa: E402

RANGES = [m * 10**e for e in (-3, -2, -1, 0, 1) for m in (1, 2, 5)][1:-2]       # 2 mV .. 10 V/div
OFFSET = 10                                     # divisions, the most
GAP = 3.0                                       # s from one AUTO SETUP to the next
# shape, Hz, low and high V; pulse: how long it is high, s; burst: cycles, period s. What it has to find if not a signal of that frequency
SIGNALS = {
    'sine': ('sine', 1e3, -0.5, 0.5),
    '10 Hz': ('sine', 10, -1, 1),
    '50 Hz': ('sine', 50, -2, 2),
    '20 MHz small': ('sine', 20e6, -0.05, 0.05),
    '100 MHz': ('sine', 100e6, -0.5, 0.5),
    '10 mV': ('sine', 1e6, -5e-3, 5e-3),
    '8 mV slow': ('sine', 200, -4e-3, 4e-3),
    '10 V': ('square', 10e3, -5, 5),
    '25 MHz square': ('square', 25e6, -1, 1),
    'on 2 V DC': ('square', 10e3, 1.75, 2.25),
    'all below 0': ('ramp', 500, -4, -1),
    'pulse 0.1 %': ('pulse', 1e3, 0, 1, 1e-6),
    'pulse 0.1 % fast': ('pulse', 10e3, 0, 3, 100e-9),
    'pulse 5 %': ('pulse', 100e3, 0, 0.3, 500e-9),
    'gaps': ('pulse', 10e3, -1, 0, 100e-6 - 200e-9),
    'bursts': ('burst', 1e6, -0.5, 0.5, 10, 1e-3),
    'DC': ('sine', 1e3, 1.999, 2.001, 'DC'),
    'nothing': ('sine', 1e3, -1e-3, 1e-3, 'none'),
    '3 Hz': ('sine', 3, -1, 1, 'slow'),
    'sine again': ('sine', 5e3, -0.7, 0.7),
}
LINE = re.compile(r'AUTO SETUP: (.*); ([\d.e+-]+) V/div ([+-][\d.]+), ([\d.e+-]+) s/div, level ([+-][\d.]+) (\w+); (\d+) frames, ([\d.]+) s')


def play(g, sig):
    shape, hz, lo, hi, *more = sig
    if shape == 'pulse':
        g.pulse(1, hz, more[0], lo, hi)
    elif shape == 'burst':
        g.sine(1, hz, lo, hi)
        g.burst(1, *more)
    else:
        getattr(g, shape)(1, hz, lo, hi)
    if 1 not in g.on_now:
        g.on(1)


def wrong(sig, m, ch):
    """what is not right about an answer, '' if nothing"""
    shape, hz, lo, hi, *more = sig
    text, v, off, td, level, slope = m[1], float(m[2]), float(m[3]), float(m[4]), float(m[5]), m[6]
    kind, mid, bad = more[0] if more and isinstance(more[0], str) else '', (lo + hi) / 2, []
    if kind == 'none':
        return '' if text == 'no signal found' else 'no signal is there'
    if kind == 'DC':
        return '' if text.startswith('DC') and 1.2 < abs(mid) / v <= 3.1 and off == 0 else 'not shown as DC'
    if not text.startswith(f'channel {ch}, '):
        return 'not triggered on it'
    if kind == 'slow':
        return ''                               # below what it is made for, 10 Hz: any answer will do
    best = [r for r in RANGES if (hi - lo) / r <= 6.2 and abs(mid) / r <= OFFSET * 1.01]
    near = [r for r in RANGES if (hi - lo + 2e-3) / r <= 5.8 and abs(mid) / r <= OFFSET * 0.99]        # either, if it is close; 2 mV of noise
    if not min(abs(v / best[0] - 1), abs(v / near[0] - 1)) < 0.01:
        bad.append(f'V/div: {best[0]:g} expected')
    if abs(off + mid / v) > 0.35 + 6e-3 / v or abs(level) > 0.35:       # the generator's offset is good to 5 mV
        bad.append(f'the middle: {-mid / v:+.2f} expected')
    f = re.search(r'about ([\d.]+) (\w*)Hz', text)
    if not f or abs(float(f[1]) * {'': 1, 'k': 1e3, 'M': 1e6}[f[2]] / hz - 1) > 0.06:
        bad.append('the frequency')
    short = min(more[0], 1 / hz - more[0]) if shape == 'pulse' else 1
    if short * hz < 0.01:                       # a pulse, not its period
        if not 1.2 <= short / td <= 3.1:
            bad.append(f'the pulse is {short / td:.1f} divisions wide')
        if (slope == 'falling') != (more[0] > short):
            bad.append('the slope')
    elif not 2.4 <= 10 * td * hz <= 6.4:
        bad.append(f'{10 * td * hz:.1f} periods')
    return '; '.join(bad)


def main():
    names = sys.argv[4:] or list(SIGNALS)
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or set(names) - set(SIGNALS):
        sys.exit(__doc__ + '\nSignals: ' + ', '.join(SIGNALS))
    ch, bad, lines = int(sys.argv[2]), 0, []
    ssh = ['ssh', '-o', 'BatchMode=yes', *shlex.split(os.environ.get('SSH_ARGS', '')), sys.argv[1]]
    events = ';'.join(f'TRACE {k}' for k in range(1, 5) if k != ch) + ';WAIT:2500' + f';AUTO SETUP;WAIT:{GAP * 1000:.0f}' * len(names)
    run = ('systemctl stop scopegui; QT_QPA_PLATFORM=eglfs QT_QPA_EGLFS_HIDECURSOR=1 QT_FORCE_STDERR_LOGGING=1 LANG=C.UTF-8 '
           'QT_QPA_EGLFS_KMS_CONFIG=/etc/scopegui/kms.json exec timeout 150 scopegui --events '
           f'{shlex.quote(events)} --shot /tmp/auto584.png --ms {4000 + GAP * 1000 * len(names):.0f} 2>&1')
    with Generator(sys.argv[3], limit=5.0) as g:
        try:
            g.sine(1, 1e3, -0.1, 0.1)           # its sine is a right one from now on (dg900.py), before the clock runs
            play(g, SIGNALS[names[0]])
            p = subprocess.Popen(ssh + [run], stdout=subprocess.PIPE, text=True)

            def reader():
                for x in p.stdout:
                    if (m := LINE.search(x)):
                        lines.append((time.monotonic(), m))
            threading.Thread(target=reader, daemon=True).start()
            press = None                        # when AUTO SETUP was pressed for this signal, by the clock here
            for k, name in enumerate(names):
                if k > 0:
                    play(g, SIGNALS[name])
                    if time.monotonic() > press - 0.15:
                        raise RuntimeError(f'the generator was too slow for {name}: more GAP')
                n, end = len(lines), (press or time.monotonic() + 15) + GAP - 0.9
                while len(lines) == n and time.monotonic() < end:
                    time.sleep(0.02)
                if len(lines) == n:
                    print(f'  {name}: no answer  <-- BAD', flush=True)
                    bad += 1
                    if press is None:
                        break
                else:
                    t, m = lines[-1]
                    if press is None:
                        press = t - float(m[8])
                    e = wrong(SIGNALS[name], m, ch)
                    bad += e != ''
                    print(f'  {name}: {m[1]}; {float(m[2]):g} V/div {m[3]}, {float(m[4]):g} s/div, level {m[5]} {m[6]}; {m[7]} frames, {m[8]} s'
                          + (f'  <-- BAD: {e}' if e else ''), flush=True)
                press += GAP
            g.off()
            p.wait(GAP + 15)
        finally:
            g.off()
            print('screen:', subprocess.run(ssh + ["pkill -f '[/]tmp/auto584.png'; systemctl start scopegui; sleep 1; systemctl is-active scopegui"], capture_output=True, text=True).stdout.strip(),
                  '| both outputs off')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
