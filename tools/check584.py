#!/usr/bin/env python3
"""check584.py HOST [NAME...]: runs the LC584's tests one after the other and says which fail. For use after a firmware change.

    sw/install/scope.sh run tools/check584.py 127.0.0.1             everything that needs the CAL cable only, and the trigger on the mains
    ... check584.py 127.0.0.1 smart seq zero                        these only
    ... check584.py 127.0.0.1 --ch 2                                the CAL cable is on BNC 2: the tests that can use it there
    ... check584.py 127.0.0.1 rigol --ch 3 --dg me@LAPTOP           with the Rigol generator: switches its outputs on, so ask first
    check584.py --list                                              the tests, and what each one needs

Groups as NAME: cal, line, zero, rigol, ext. Each test is a script of its own, unchanged, in a process of its own; what it prints goes to a file. It has
failed if it says "<-- BAD", returns an error or takes more than five minutes. Before each test, and at the end, the scope is set the same way:
the channel at 200 mV/div, the plain edge trigger on it, no sequence, no hold-off, the CAL output at its default.
Needs lc584 init and the wave port free (scope.sh run stops the screen). Returns 1 if a test failed or it could not begin."""
import argparse, os, re, signal, socket, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

ONE = 'BNC 1'
# name, group, arguments after HOST ({ch}, {dg}), the channel if it has to be that one, what it tries.
# In this order: the records first, since all others need them; those that depend on a warm scope last
TESTS = (
    ('record', 'cal', '', ONE, 'long records, delays'),
    ('use', 'cal', '', ONE, 'Channel Use, 4 and 8 GS/s; nothing on the other inputs'),
    ('peak', 'cal', '', None, 'Peak Detect, histogram'),
    ('cross', 'cal', '', ONE, 'level crossings, edges for the parameters'),
    ('seq', 'cal', '', ONE, 'Sequence'),
    ('ris', 'cal', '', ONE, 'RIS'),
    ('burst', 'cal', '', ONE, 'many sweeps a frame (persistence)'),
    ('smart', 'cal', '', ONE, 'trigger: pulse width, interval, dropout'),
    ('runt', 'cal', '', ONE, 'trigger: runt'),
    ('slew', 'cal', '', ONE, 'trigger: slew rate'),
    ('hold', 'cal', '{ch}', None, 'trigger: hold-off'),
    ('tcpl', 'cal', '{ch}', None, 'trigger: couplings'),
    ('window', 'cal', '{ch}', None, 'trigger: slope Window'),
    ('line', 'line', '', None, 'trigger on the mains; no signal needed'),
    ('zero', 'zero', '3 4', None, 'the inputs\' zeros; nothing on BNC 3 and 4, no probe either: they go to 50 ohm'),
    ('overview', 'cal', '{ch}', None, 'all segments of a sequence in one frame'),
    ('fast', 'cal', '{ch}', None, 'time bases below 1 ns/div'),
    ('late', 'cal', '{ch}', None, 'trigger mark for every Channel Use'),
    ('gen', 'rigol', '{ch} {dg}', None, 'SMART triggers, hold-off and couplings with the generator'),
    ('demod', 'rigol', '{ch} {dg}', None, 'the demodulator'),
    ('freq', 'rigol', '{ch} {dg}', None, 'frequency response at 1 Mohm; up to +-5 V'),
    ('ext', 'ext', '{ch} {dg}', None, 'the EXT input; output 2 on EXT, up to +-5 V, and EXT at 50 ohm'),
)
DEFAULT = ('cal', 'line')
LIMIT = 300             # s a test


def sane(ch):
    """the commands that set the scope the same way whatever a test has left"""
    return ('seq584 off', 'trig584 edge', 'trig584 holdoff off', f'trig584 {ch} pos 0 dc', f'vert {ch} 200m dc 0 full', 'calbnc default', 'tb584 10 1072')


def reset(host, ch):
    with Adapter(host) as a:
        for c in sane(ch):
            a.cmd(c, check=True)


def begin(host, ch, cal):
    """the firmware's name, and with cal that the CAL signal is on the channel: a message if something is missing"""
    with Adapter(host) as a:
        about = a.cmd('about')[1]
        if 'LC584 ready' not in about:
            sys.exit('the adapter does not say "LC584 ready" (about)')
        for c in sane(ch) + (f'vert {ch} 200m dc -2.5 full', 'tb584 1 2000 exact 0 1234', 'calbnc cal square 1000000 1000'):
            a.cmd(c, check=True)
        try:
            with socket.create_connection((host, PORT), timeout=5) as s:
                h = frame(s, 2000, 1 << (ch - 1), 300, 0, 50)
        except OSError as e:
            sys.exit(f'no frame from the wave port ({e}): is the screen stopped?')
        a.cmd('calbnc default')
    d = h['data'].get(ch) or (0,)
    if cal and not (h['status'] & 1 and 130 < max(d) - min(d) < 190):       # 1 V is 5 divisions, 160 counts
        sys.exit(f'the CAL signal is not on channel {ch}: {(max(d) - min(d)) / 32:.1f} divisions instead of 5, '
                 f'{"a" if h["status"] & 1 else "no"} trigger')
    return re.search(r'firmware (.*)', about)[1]


def one(cmd, log):
    """runs a test: 'ok' or what is wrong, and its BAD lines"""
    with open(log, 'w') as f:
        p = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        late = False
        try:
            p.wait(LIMIT)
        except subprocess.TimeoutExpired:
            late = True
        finally:
            for sig, t in ((signal.SIGINT, 20), (signal.SIGKILL, 5)):   # SIGINT: it sets the scope and the generator back
                if p.poll() is None:
                    p.send_signal(sig)
                    try:
                        p.wait(t)
                    except subprocess.TimeoutExpired:
                        pass
    lines = open(log, errors='replace').read().splitlines()
    bad = [x.strip() for x in lines if '<-- BAD' in x]
    if late:
        return f'not done after {LIMIT} s', bad
    if bad:
        return f'{len(bad)} BAD', bad
    return ('ok', []) if p.returncode == 0 else (f'error {p.returncode}', lines[-1:])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, usage=argparse.SUPPRESS)
    ap.add_argument('host', nargs='?')
    ap.add_argument('names', nargs='*')
    ap.add_argument('--ch', type=int, default=1, choices=(1, 2, 3, 4))
    ap.add_argument('--dg')
    ap.add_argument('--list', action='store_true')
    o = ap.parse_args()
    if o.list:
        for name, group, args, need, text in TESTS:
            print(f'{name + "584.py":14} {group:6} {need or ("any channel" if "{ch}" in args else ""):12} {text}')
        return 0
    wrong = set(o.names) - {x for t in TESTS for x in t[:2]}
    if not o.host or wrong:
        sys.exit(f'{"no HOST" if not o.host else "unknown: " + " ".join(sorted(wrong))}; check584.py --help')
    todo = [t for t in TESTS if {t[0], t[1]} & set(o.names or DEFAULT)]
    skip = [t[0] for t in todo if t[3] == ONE and o.ch != 1]
    todo = [t for t in todo if t[0] not in skip]
    if not o.dg and any('{dg}' in t[2] for t in todo):
        sys.exit('these tests need the generator: --dg [USER@]COMPUTER (tools/dg900.py)')
    firmware = begin(o.host, o.ch, any(t[1] == 'cal' for t in todo))
    logs = os.path.join(ROOT, 'scratch', 'check584', time.strftime('%Y-%m-%d_%H%M%S'))
    os.makedirs(logs)
    print(f'firmware {firmware}, channel {o.ch}, {len(todo)} tests' + (f'; only on BNC 1: {" ".join(skip)}' if skip else '') + f'\nlogs: {logs}', flush=True)
    start, failed = time.monotonic(), []
    try:
        for name, _, args, _, text in todo:
            reset(o.host, o.ch)
            t = time.monotonic()
            log = os.path.join(logs, name + '.txt')
            result, lines = one([sys.executable, '-u', os.path.join(HERE, name + '584.py'), o.host, *args.format(ch=o.ch, dg=o.dg).split()], log)
            print(f'{name:9} {time.monotonic() - t:4.0f} s  {result:8}  {text}', flush=True)
            for x in lines[:4]:
                print('             ' + x[:200], flush=True)
            if result != 'ok':
                failed.append(name)
    finally:
        reset(o.host, o.ch)
    line = (f'check584 {firmware}, channel {o.ch}: {len(todo)} tests in {time.monotonic() - start:.0f} s, '
            + (f'FAILED: {" ".join(failed)}' if failed else 'all good') + f' ({" ".join(t[0] for t in todo)})')
    print(line)
    if os.path.isdir(os.path.join(ROOT, 'lab')):
        with open(os.path.join(ROOT, 'lab', 'scope.log'), 'a') as f:
            f.write(time.strftime('%Y-%m-%d %H:%M ') + line + '\n')
    return bool(failed)


if __name__ == '__main__':
    sys.exit(main())
