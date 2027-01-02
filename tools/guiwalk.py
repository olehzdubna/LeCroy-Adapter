#!/usr/bin/env python3
"""guiwalk.py OLD NEW [NAME...]: two builds of scopegui on the PC taken through the same keys and knobs, each on a stand-in adapter.
Compares the commands they send; for changes to sw/scopegui or sw/ui that must not change them. No scope, no screen needed.

  git stash or git worktree: build the old one    cmake -S sw/scopegui -B /tmp/old && cmake --build /tmp/old -j6
  tools/guiwalk.py /tmp/old/scopegui sw/scopegui/build/scopegui

OLD runs twice: steps are merged into one command when the PC is busy, so what differs there as well is chance; a walk that differs is taken
again, up to three times. The last pictures are compared, too, but not judged. About a minute for all; the logs and pictures stay in scratch/guiwalk/.
"""
import difflib, math, os, re, socket, struct, subprocess, sys, threading, time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'scratch', 'guiwalk')
PROTO = open(os.path.join(ROOT, 'sw/ui/wave_proto.h')).read()
STEP_MS = 90                                            # after every key or knob
TURNS = 3                                               # a walk that differs is taken again, with less going on beside it
M = [f'MENU {i}' for i in range(1, 8)]
MK = ['MENU KNOB 1:1', 'MENU KNOB 2:1', 'MENU KNOB 1:-2', 'MENU KNOB 2:-2', 'MENU KNOB 1:3', 'MENU KNOB 2:4']
ASKS = re.compile(r'^(about|probe584|date|status)\b')   # every few seconds, whatever the keys do


def define(name):
    return int(re.search(rf'#define\s+{name}\s+(0x[0-9a-fA-F]+|\d+)', PROTO)[1], 0)


def menus(*heads):
    """every menu of a key: its button, both knobs, its button again"""
    return [e for h in heads for e in [h] + [x for m in M for x in [m] + MK[:2] + [m]] + MK]


WALKS = {
    'channels': [e for c in '1234' for e in [f'CHANNEL {c}'] + M + ['VOLTS/DIV:1', 'VOLTS/DIV:-3', 'OFFSET:4', 'OFFSET:-2', 'VAR',
                 'VOLTS/DIV:2', 'VAR', f'TRACE {c}', f'TRACE {c}']],
    'coupling': [e for c in '1234' for e in [f'CHANNEL {c}', 'COUPLING'] + M + MK + ['RETURN', 'COUPLING', 'MENU 2', 'MENU 2', 'MENU 3']],
    'trigger': ['TRIGGER SETUP'] + [e for m in M for e in [m] + MK + ['LEVEL:3', 'LEVEL:-1']] + (['MENU 1'] + M + MK) * 2 +
               ['MENU 2', 'MENU 2'] + M + ['NORM', 'SNGL', 'STOP', 'AUTO'],
    'smart': ['TRIGGER SETUP'] + [e for a in '2345' for b in '2345' for e in ['MENU 1', f'MENU {a}', 'MENU 6', 'MENU KNOB 1:2', 'MENU 7',
              'MENU KNOB 2:-1', f'MENU {b}']],
    'timebase': menus('TIMEBASE SETUP') + ['TIME/DIV:3', 'DELAY:5', 'DELAY:-9', 'ZERO DELAY', 'TIME/DIV:-8', 'TIMEBASE SETUP', 'MENU 3',
                'MENU 4', 'MENU 5', 'MENU 2', 'TIME/DIV:6', 'TIME/DIV:6', 'DELAY:-40', 'TIME/DIV:-3'],
    'display': menus('DISPLAY', 'ANALOG PERSIST') + ['CLEAR SWEEP', 'ANALOG PERSIST', 'MENU 1', 'RETURN'],
    'math': ['MATH SETUP'] + M + MK + [e for t in 'ABCD' for e in [f'ZOOM TRACE {t}', 'MATH SETUP', 'MENU 1', 'MENU KNOB 1:1', 'MENU KNOB 2:1',
             'MENU 2', 'MENU 3', 'MENU KNOB 1:2', 'MENU 5', 'MENU KNOB 2:3', 'MENU 4', 'RETURN']] + ['ZOOM X:2', 'ZOOM Y:2', 'ZOOM POSITION X:2',
             'ZOOM POSITION Y:2', 'SELECT A B C D', 'ZOOM X:3', 'ZOOM POSITION X:-4', 'RESET', 'CLEAR SWEEP'],
    'measure': menus('CURSORS/MEASURE') + ['RETURN', 'CURSORS/MEASURE', 'MENU 2', 'MENU 3', 'MENU 4', 'MENU 5'] + MK + ['CURSORS/MEASURE',
               'MENU 1'] + M + MK,
    'utilities': ['UTILITIES'] + [e for i in range(2, 8) for e in ['UTILITIES', f'MENU {i}'] + M + MK + ['RETURN', 'RETURN']],
    'calbnc': [e for i in '67' for e in ['UTILITIES', f'MENU {i}'] + [x for m in M for x in [m, 'MENU KNOB 1:1', 'MENU KNOB 2:2', 'MENU KNOB 1:-4']]],
    'poweroff': ['UTILITIES', 'MENU 1', 'WAIT:900', 'MENU 2', 'WAIT:300', 'RETURN', 'UTILITIES', 'MENU 1', 'MENU 1', 'WAIT:1500', 'MENU 7', 'RETURN'],
    'status': menus('SHOW STATUS') + ['SHOW STATUS', 'RETURN'],
    'demod': ['MATH SETUP'] + M + ['CURSORS/MEASURE'] + M + ['DISPLAY', 'MENU 1', 'MENU 2', 'MENU 3', 'MENU 4'] +
             [e for m in M for e in [m, 'MENU KNOB 1:1', 'MENU KNOB 2:-1']] + ['TIME/DIV:2', 'RETURN'],
}


class Adapter:
    """the command and the wave port on an address of its own: every command is good, every frame four sines"""
    def __init__(self, ip):
        self.ip, self.log, self.ns, self.stop = ip, [], 1.0, threading.Event()
        self.serve(5000, self.commands)
        self.serve(5001, self.frames)

    def serve(self, port, fn):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.ip, port))
        s.listen(4)
        s.settimeout(0.2)

        def loop():
            while not self.stop.is_set():
                try:
                    threading.Thread(target=fn, args=(s.accept()[0],), daemon=True).start()
                except OSError:
                    pass
            s.close()
        threading.Thread(target=loop, daemon=True).start()

    def commands(self, c):
        try:
            for line in c.makefile('rb'):
                self.log.append(line.decode().strip())
                m = re.match(r'tb584 ([\d.]+)', self.log[-1])
                self.ns = float(m[1]) if m else self.ns
                c.sendall(b'ok\n.rc 0\n')
        except OSError:
            pass

    def frames(self, c):
        magic, version = define('WAVE_HDR_MAGIC'), define('WAVE_VERSION')
        seq = 0
        try:
            while req := c.recv(16, socket.MSG_WAITALL):
                _, ver, _, _, pts, mask, pct, _ = struct.unpack('<IHHHHBBH', req)
                if ver >= 2:
                    c.recv(8, socket.MSG_WAITALL)
                pts, mask, at = pts or 1000, mask & 15, (pts or 1000) * (pct or 50) / 100
                time.sleep(0.004)
                h = struct.pack('<IHHIHHBBBBIIIdffQHHf', magic, version, 128, seq, 1, pts, mask, 8, 1, 0, 1, pts, 0, self.ns, at, 0, seq * 10000, 0, 0, 0)
                h += struct.pack('<fffBBBB', 0.2, 0, 32, 0, 0, 7, 1) * 4
                c.sendall(h + b''.join(bytes(int(60 * math.sin(2 * math.pi * (k + 2) * (i - at) / pts)) & 255 for i in range(pts))
                                       for k in range(4) if mask >> k & 1))
                seq += 1
        except (OSError, struct.error):
            pass


def run(job):
    who, exe, name, ip = job
    a, ev, ms = Adapter(ip), [], 0
    for e in WALKS[name]:
        wait = int(e[5:]) if e.startswith('WAIT:') else STEP_MS
        ev += [e] if e.startswith('WAIT:') else [e, f'WAIT:{wait}']
        ms += wait
    p = subprocess.run([exe, '--adapter', ip, '--no-panel', '--panel-bus', 'sim', '--window', '320x240', '--events', ';'.join(ev),
                        '--shot', f'{OUT}/{name}_{who}.png', '--ms', str(ms + 2200)], capture_output=True, text=True, timeout=90,
                       env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'LP_NUM_THREADS': '1', 'HOME': OUT})
    a.stop.set()
    open(f'{OUT}/{name}_{who}.log', 'w').write('\n'.join(a.log) + '\n')
    return [x for x in a.log if not ASKS.match(x)], p.returncode, p.stderr


def pixels(name, who):
    from PIL import Image, ImageChops
    a, b = (Image.open(f'{OUT}/{name}_{w}.png').convert('RGB') for w in ('old', who))
    return sum(ImageChops.difference(a, b).convert('L').histogram()[8:])


def verdict(n, runs, turn):
    """one equal run is enough: a real change is there every time"""
    old, new, old2 = runs
    diff, chance = ([x for x in difflib.unified_diff(old[0], r[0], lineterm='', n=0)][2:] for r in (new, old2))
    ok = not diff and new[1] == 0 and len(new[0]) > 5
    count = [len([x for x in d if x[0] != '@']) for d in (diff, chance)]
    print(f'{n:10} {len(old[0]):4} commands; {count[0]} lines differ, the old one against itself {count[1]}; pixels {pixels(n, "new")} and '
          f'{pixels(n, "old2")}{"" if ok else "; once more" if turn < TURNS - 1 else "  <-- BAD"}', flush=True)
    if not ok and turn == TURNS - 1:
        for x in diff[:8]:
            print('       ', x)
        if new[1]:
            print('        rc', new[1], new[2][-300:])
    return ok


def main():
    if len(sys.argv) < 3 or not set(sys.argv[3:]) <= set(WALKS):
        print(f'{__doc__}\nwalks: {" ".join(WALKS)}')
        return 2
    for e in sys.argv[1:3]:
        if not os.access(e, os.X_OK):
            print(f'{e}: no such program')
            return 2
    os.makedirs(OUT, exist_ok=True)
    names = sys.argv[3:] or list(WALKS)
    builds = (('old', sys.argv[1]), ('new', sys.argv[2]), ('old2', sys.argv[1]))
    for turn in range(TURNS):
        jobs = [(w, os.path.abspath(e), n, f'127.0.{20 + 10 * turn + j}.{i + 2}') for i, n in enumerate(names) for j, (w, e) in enumerate(builds)]
        with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) * 3 // 4) if turn == 0 else 3) as ex:
            res = dict(zip([(j[2], j[0]) for j in jobs], ex.map(run, jobs)))
        again = [n for n in names if not verdict(n, [res[n, w] for w, _ in builds], turn)]
        names = again
        if not again:
            break
    print(f'{len(again)} bad{": " + " ".join(again) if again else ""}')
    return bool(again)


if __name__ == '__main__':
    sys.exit(main())
