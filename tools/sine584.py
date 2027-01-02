"""sine584.py: what freqhp.py, hfhp.py and filter584.py have in common: a generator's sine on one input of the LC584 at 50 ohm, and its height."""
import math, os, socket, statistics as st, sys, time
from contextlib import contextmanager
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_FORCE, ST_ERROR  # noqa: E402

DIV = 32                                        # counts a division


def db(x):
    return 20 * math.log10(x) if x > 0 else -99


def wave(d, hz, ns, start=0.0, fade=1.0):
    """the sine of that frequency that fits the samples d best, as a complex number: its height above the middle, its phase at 0 ns.
    ns a sample, the first at start ns; fade: how much each sample counts"""
    w = 2 * math.pi * hz * 1e-9 * (start + ns * np.arange(len(d)))
    m = np.column_stack((np.ones(len(d)), np.sin(w), np.cos(w))) * np.reshape(fade, (-1, 1))
    c = np.linalg.lstsq(m, d * fade, rcond=None)[0]
    return complex(c[1], c[2])


class Bench:
    def __init__(self, a, s, ch):
        self.a, self.s, self.ch, self.base = a, s, ch, None

    def cmd(self, line):
        return self.a.cmd(line, check=True)[1].strip()

    def scale(self, v, limit='full'):
        """V/div, at 50 ohm"""
        self.cmd(f'vert {self.ch} {v:g} dc50 0 {limit}')

    def timebase(self, ns, points=4000):
        """ns a sample, points a record, the trigger in the middle; nothing to do if it is so already"""
        if self.base != (ns, points):
            self.cmd(f'tb584 {ns:g} {points} exact 0 1234')
            self.base = ns, points

    def shot(self, ms=60, flags=REQ_FORCE):
        return frame(self.s, self.base[1], 1 << (self.ch - 1), ms, flags, 50)

    def record(self, hz):
        """a record without waiting for a trigger: counts, ns a sample. hz is for the message only"""
        h = self.shot()
        d = np.array(h['data'][self.ch], float)
        if h['status'] & ST_ERROR or d.max() > 126 or d.min() < -127:
            raise RuntimeError(f'{hz / 1e6:g} MHz: too high for this V/div, {d.min():g} to {d.max():g} counts (status {h["status"]:x})')
        return d, h['sample_ns'] * h['decim']

    def height(self, hz, n, fade=False):
        """divisions from bottom to top of the sine of that frequency, the middle of n records; fade: their ends count less"""
        r = []
        for _ in range(n):
            d, ns = self.record(hz)
            r.append(2 * abs(wave(d, hz, ns, fade=np.hanning(len(d)) if fade else 1.0)) / DIV)
        return st.median(r)


@contextmanager
def bench(host, ch, *after):
    """a Bench; at the end the input goes back to 1 Mohm, then the commands in after. Open the generator inside of it: its output is off first then"""
    t = time.monotonic()
    with Adapter(host) as a, socket.create_connection((host, PORT), timeout=30) as s:
        b = Bench(a, s, ch)
        b.cmd('seq584 off')
        try:
            yield b
        finally:
            for line in (f'vert {ch} 200m dc 0 full', *after, 'tb584 10 1072'):
                b.cmd(line)
            print(f'the input at 1 Mohm again [{time.monotonic() - t:.0f} s]')
