"""Gain calibration with the CAL BNC: shared helpers. The CAL BNC is used at its two steady levels
(latch 0x60 = ground, 0x80 = the level of DAC E/1). Bits 0 and 4 of the latch stay clear, no 50 ohm."""
import os, sys, time
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from lc import *

HOST = '192.168.1.43'
REC = {0: 0, 1: 2, 2: 1, 3: 3}                  # front-end frame -> record index (4-channel routing)
OUT = {0: 0x100000, 1: 0x400000, 2: 0x100000, 3: 0x400000}
ATT = {1: 0x1000, 10: 0x1800, 100: 0x0800}      # ctrl12:11
STEP = {1: 0, 2: 0x040000, 5: 0x080000}         # ctrl19:18
GND, VCC = 0x60, 0x80

def say(*s):
    print(*s); sys.stdout.flush()

class Stuck(RuntimeError):
    """Cal.centre(): no offset code puts the ground level on the target with the whole record on the scale"""

class Cal:
    def __init__(self, k, n=100000):
        self.lc = LC(host=HOST, verbose=False)
        self.k, self.r, self.n = k, REC[k], n
        self.errors = 0
        self.o = None; self.g = None; self.word = None; self.amp = None; self.mode = None
        self.kest = -0.0228                     # counts per offset step, updated by the servo
        self.pp = None
        self.settle = 0.1                       # seconds after a change of the amplitude DAC: its level creeps
                                                # by 0.1 % for 1 to 3 s; the exact runs set 4

    def c(self, line, show=False):
        rc, out = self.lc.cmd(line)
        if rc != 0: self.errors += 1
        if show or rc != 0:
            say(f'> {line} | rc {rc}' + (' | ' + out.replace('\n', ' / ') if out else ''))
        return out

    def latch(self, v, wait=0.03):
        assert not v & 0x11
        if v != self.mode:
            self.c(f'lc584 calosc {v:x}'); self.mode = v; time.sleep(wait)

    def fe(self, att=1, step=1, ac=False, wait=0.4, k=None):
        k = self.k if k is None else k
        w = OUT[k] | STEP[step] | 0x6000 | ATT[att] | (0 if ac else 0x400) | 0x200
        assert not w & 0x100
        if k != self.k or w != self.word:
            self.c(f'lc584 fe {k} {w:x}'); time.sleep(wait)
            if k == self.k: self.word = w
        return w

    def gain(self, code, wait=0.1):
        code = max(0, min(0x3fff, int(round(code))))
        if code != self.g:
            self.c(f'lc584 gain {self.k} {code:x}'); self.g = code; time.sleep(wait)

    def offset(self, code, wait=None):
        code = max(0, min(0x3fff, int(round(code))))
        if code != self.o:
            d = abs(code - (self.o if self.o is not None else 0x1fff))
            self.c(f'lc584 offset {self.k} {code:x}'); self.o = code
            time.sleep(wait if wait is not None else 0.05 + d * 1e-4)

    def ampl(self, code, wait=0.1):
        code = max(0, min(0x3fff, int(round(code))))
        if code != self.amp:
            self.c(f'lc584 dac 2 1 {code:x}'); self.amp = code; time.sleep(max(wait, self.settle))

    def m(self, n=None):
        """one acquisition: (mean, [4 ADC means], min, max) of this channel's record"""
        r = acq(self.lc, n or self.n)
        if r['rc'] != 0 or self.r not in r:
            self.errors += 1
            raise RuntimeError('acq: ' + r['head'])
        d = r[self.r]
        return d['mean'], d['ph'], d['min'], d['max']

    def sat(self, x):
        return x[2] <= -127 or x[3] >= 126

    def centre(self, target, tol=3.0, tries=40, kest=None):
        """offset DAC so that the ground level sits at target counts; returns the level.
        Off-scale readings only give a side; two sides bracket the code and are bisected."""
        self.latch(GND)
        if self.o is None: self.offset(0x1fff, wait=0.3)
        if kest is not None: self.kest = kest
        sign = -1 if self.kest < 0 else 1       # the level falls with the code in the normal position
        below = above = None                    # codes where the level is below / above the target
        last = None; again = 0
        for i in range(tries):
            x = self.m(20000)
            g, off = x[0], self.sat(x)
            if not off and abs(g - target) <= tol:
                self.pp = x[3] - x[2]                   # noise, peak to peak, of this record
                return g
            if not off and last is not None and last[1] != self.o and abs(g - last[0]) > 2:
                self.kest = (g - last[0]) / (self.o - last[1])
                sign = -1 if self.kest < 0 else 1
            if g > target: above = self.o
            else: below = self.o
            last = None if off else (g, self.o)
            nxt = None
            if not off:
                nxt = self.o + (target - g) / self.kest
                lo, hi = (min(below, above), max(below, above)) if None not in (below, above) else (None, None)
                if lo is not None and not lo < nxt < hi: nxt = None
            if nxt is None:
                if None not in (below, above): nxt = (below + above) / 2
                else: nxt = self.o + (100 if g < target else -100) / self.kest
            nxt = max(0, min(0x3fff, int(round(nxt))))
            if nxt == self.o:
                if not off and abs(g - target) <= max(tol, abs(self.kest)):     # no code of the DAC lies closer
                    self.pp = x[3] - x[2]
                    return g
                if again < 3:                   # the two sides contradict each other. At the highest gains the mean
                    again += 1                  # of a short record moves by a count or two from one record to the
                    below = above = None        # next and noise peaks touch the end of the scale, so one reading has
                    last = None                 # put a side at the wrong code. Forget the sides, read here again.
                    continue
                raise Stuck(f'centre: stuck at offset {self.o:x}, level {g}')
            self.offset(nxt)
        raise Stuck(f'centre: no convergence, level {g}, offset {self.o:x}, k {self.kest}')

    def step(self, reps=1):
        """ground, level, ground: returns (step, [4 ADC steps], low, high, [4 lows], [4 highs]) or None if off scale"""
        acc = []
        for _ in range(reps):
            self.latch(GND); a = self.m()
            self.latch(VCC); b = self.m()
            self.latch(GND); c = self.m()
            if self.sat(a) or self.sat(b) or self.sat(c):
                return None
            lo = (a[0] + c[0]) / 2; lop = [(p + q) / 2 for p, q in zip(a[1], c[1])]
            acc.append((b[0] - lo, [h - l for h, l in zip(b[1], lop)], lo, b[0], lop, b[1]))
        nrep = len(acc)
        avg = lambda i: sum(x[i] for x in acc) / nrep
        avl = lambda i: [sum(x[i][j] for x in acc) / nrep for j in range(4)]
        return avg(0), avl(1), avg(2), avg(3), avl(4), avl(5)

    def stepm(self, n, places=(-3.0, -1.0, 1.0, 3.0), reps=1, tol=0.3, kest=None):
        """the step of about n counts, read at a few places 2 counts apart and averaged: the ADCs have a pattern
        that repeats every 8 counts and moves a single reading by about 0.1 %. Same result as step()."""
        if kest is not None: self.kest = kest
        acc = []
        for p in places:
            s = None
            for attempt in range(3):                # a rare noise peak can touch the end of the scale
                try:
                    self.centre(-n / 2 + p, tol=tol)
                    s = self.step(reps)
                except Stuck:                       # the peaks reach the end of the scale with the level in place
                    s = None
                if s is not None: break
            if s is None: return None
            acc.append(s)
        k = len(acc)
        avg = lambda i: sum(x[i] for x in acc) / k
        avl = lambda i: [sum(x[i][j] for x in acc) / k for j in range(4)]
        return avg(0), avl(1), avg(2), avg(3), avl(4), avl(5)

    def tile(self, big, small, n, kest, shift=0.0, reps=2, tol=0.25):
        """exact ratio of two steps at one gain code. big and small are (attenuator, gain step, amplitude code).
        The small step is put n times end to end over the span of the big one (offset DAC), so
        S = n s + the gaps, whatever the non-linearity of the ADCs. Returns dict(f=[2 ratios], S, s, lo, hi, tiles)."""
        def to(x):
            self.fe(x[0], x[1]); self.ampl(x[2])
        to(big); self.centre(-105.0, tol=6.0, kest=kest); b = self.step(1)      # how big the big step is
        if b is None: raise RuntimeError('tile: big step off scale')
        self.centre(-b[0] / 2 + shift, tol=1.0, kest=kest); b = self.step(3)
        if b is None: raise RuntimeError('tile: big step off scale')
        S, Lb, Hb = b[0], b[2], b[3]
        to(small); self.centre((Lb + Hb) / 2 - S / (2 * n), tol=3.0, kest=kest)
        gap = (S - n * self.step(1)[0]) / (n + 1)
        tgt = Lb + gap; rows = []
        for i in range(n):
            self.centre(tgt, tol=tol, kest=kest); s = self.step(reps)
            if s is None: raise RuntimeError(f'tile {i} off scale')
            rows.append((s[2], s[3])); tgt = s[3] + gap
        to(big); self.centre(Lb, tol=1.0, kest=kest); b2 = self.step(3)         # the big step again: drift
        if b2 is None: raise RuntimeError('tile: big step off scale')
        st = [h - l for l, h in rows]; sm = sum(st) / n; f = []
        for S_, L_, H_ in ((S, Lb, Hb), (b2[0], b2[2], b2[3])):
            C = (rows[0][0] - L_) + sum(rows[i + 1][0] - rows[i][1] for i in range(n - 1)) + (H_ - rows[-1][1])
            f.append(n + C / sm)
        return {'f': f, 'S': [S, b2[0]], 's': sm, 'lo': min(st), 'hi': max(st), 'low': Lb, 'gap': gap, 'tiles': rows}

    def look(self, title, n=65536, fs=100e6):
        """the noise of one record of this channel: mean, rms, range, power by band, the largest lines"""
        acq(self.lc, n)
        y = np.array([((x >> 8) ^ 0x80) - 0x80 for x in self.lc.buf(self.r, 0, n)], dtype=float)
        m = y.mean(); d = y - m; s = d.std()
        say(f'   {title}: mean {m:.2f}, rms {s:.2f}, range {y.min():.0f}..{y.max():.0f}, beyond 4 rms {np.sum(abs(d) > 4 * s)}')
        w = np.hanning(n); sp = np.abs(np.fft.rfft(d * w)) * 2 / w.sum(); fr = np.fft.rfftfreq(n, 1 / fs)
        p = np.abs(np.fft.rfft(d)) ** 2; p[0] = 0; tot = p.sum()
        bands = [(0, 1e5), (1e5, 1e6), (1e6, 5e6), (5e6, 15e6), (15e6, 30e6), (30e6, 50e6)]
        say('      share of the power: ' + ', '.join(f'{a / 1e6:g}-{b / 1e6:g} MHz {p[(fr >= a) & (fr < b)].sum() / tot * 100:.0f} %' for a, b in bands))
        got = []
        for i in np.argsort(sp)[::-1]:
            if all(abs(i - j) > 8 for j in got): got.append(i)
            if len(got) == 6: break
        say('      largest lines: ' + ', '.join(f'{fr[i] / 1e6:.3f} MHz {sp[i]:.2f}' for i in got) + ' (amplitude, counts)')
        return {'mean': float(m), 'rms': float(s), 'min': float(y.min()), 'max': float(y.max()),
                'lines': [(float(fr[i]), float(sp[i])) for i in got]}

    def leave(self, cj, t0):
        """back to 200 mV/div of the table cj with 0 V at -2.5 divisions and the 1 kHz square wave of 1.00 V"""
        t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
        self.fe(t['att'], t['step']); self.gain(t['code']); self.ampl(0x3fff); self.centre(-80, tol=1.0, kest=t.get('k'))
        self.latch(0); time.sleep(0.2)
        self.c('lc584 fe', show=True); x = acq(self.lc, 100000)
        say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
        say(f'   gain {self.g:04x}, offset {self.o:04x}; errors {self.errors + self.lc.errors}; {time.time() - t0:.0f} s')

    def close(self):
        self.lc.close()
