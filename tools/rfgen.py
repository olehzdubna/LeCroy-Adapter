"""rfgen.py: what the signal generators on a GPIB adapter have in common, hp8657.py and racal3271.py: the way to them, the limits, the command line."""
import math, os, shlex, subprocess, sys, time


def dbm(volts):
    """of a sine of that many volts peak to peak at 50 ohm"""
    return 10 * math.log10(volts**2 / 8 / 50 / 1e-3)


def vpp(level):
    return math.sqrt(10 ** (level / 10) * 1e-3 * 50 * 8)


def number(text):
    return float(text[:-1]) * {'k': 1e3, 'M': 1e6, 'G': 1e9}[text[-1]] if text[-1:] in ('k', 'M', 'G') else float(text)


class Generator:
    """one on a GPIB adapter; off before anything else and at the end. Each has name, address, bottom and top (Hz), floor (dBm), set(), on(), off()"""
    limit = 7.0                                 # dBm: 1.4 V peak to peak at 50 ohm; a caller can only lower it
    good = -math.inf, math.inf                  # dBm: here it makes what it is told; anywhere else it may be 10 dB more

    def __init__(self, where, limit=math.inf):
        self.limit = min(limit, self.limit)
        host, _, address = where.partition(':')
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gpib', 'ask.py')) as f:
            args = ['python3', '-c', f.read(), address or self.address, '-']
        if host:
            args = ['ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=6', host, shlex.join(args)]
        # a session of its own: Ctrl-C is for us, this is still needed to switch the output off
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, start_new_session=True)
        try:
            self.off()
        except BaseException:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        try:
            self.off()
            print('output off')
        finally:
            self.close()

    def close(self):
        """without switching off; its front panel works again"""
        self.p.stdin.close()
        self.p.wait(10)

    def cmd(self, text):
        self.p.stdin.write(text + '\n')
        self.p.stdin.flush()
        r = self.p.stdout.readline()
        if r[:1] != '=':
            raise RuntimeError(f'{self.name}: {text}: {r.strip()[1:] or "no connection"}')
        return r.strip()[1:]

    def most(self, level):
        """dBm that may come out when it is told level"""
        return level if self.good[0] <= level <= self.good[1] else level + 10

    def sine(self, hz, level):
        """plain, no modulation; it is there when this returns"""
        if not self.bottom <= hz <= self.top:
            raise ValueError(f'{hz:g} Hz: it makes {self.bottom / 1e6:g} to {self.top / 1e6:g} MHz')
        most = self.most(level)
        if not (self.floor <= level and most <= self.limit):
            raise ValueError(f'{level:g} dBm{"" if most == level else f", perhaps {most:g}"}: beyond {self.floor:g} to {self.limit:g} dBm')
        self.set(hz, level)
        time.sleep(0.1)

    def state(self):
        """Hz, dBm, output on, as it says itself; None: it cannot say"""
        return None


def generator(where, limit, kinds=('hp', 'racal')):
    """"hp,..." the HP 8657, "racal,..." the Racal 3271; without: the first of kinds"""
    from hp8657 import HP8657
    from racal3271 import Racal3271
    kind, _, where = where.rpartition(',')
    if kind and kind not in kinds:
        sys.exit(f'{kind}: {" or ".join(kinds)}')
    return {'hp': HP8657, 'racal': Racal3271}[kind or kinds[0]](where, limit)


def main(kind, doc):
    """the command line of one of them: COMPUTER FREQUENCY DBM | off"""
    a = sys.argv[1:]
    if not (len(a) == 2 and a[1] == 'off' or len(a) == 3):
        sys.exit(doc)
    try:
        g = kind(a[0])
        try:
            told = None
            if a[1] != 'off':
                told = number(a[1]), float(a[2]), True
                g.sine(*told[:2])
                g.on()
            now = g.state() or told
            if now is None:
                print('off')
                return
            hz, level, on = now
            print(f'{"on" if on else "off"}: {hz / 1e6:.6f} MHz, {level:.1f} dBm, {vpp(level):.3g} V peak to peak at 50 ohm')
            if g.most(level) != level:
                print(f'perhaps {g.most(level) - level:g} dB more: only {g.good[0]:g} to {g.good[1]:g} dBm are sure')
        finally:
            g.close()                           # the output stays as it is
    except (RuntimeError, ValueError) as e:
        sys.exit(f'{os.path.basename(sys.argv[0])}: {e}')
