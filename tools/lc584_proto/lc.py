"""LC584 register helpers over the adapter command port (prototype for sw/model/lc584.c)."""
import os, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from bbbcmd import Adapter

MTC, MCG, MTB, MNXB = 0x23490000, 0x23440000, 0x23430000, 0x2348F000
MNX = (0x23488000, 0x23484000, 0x23482000, 0x23481000)
BUF = lambda ch: 0x28000000 + ch * 0x800000

def mam(ch, path, chip):
    return 0x23000000 | (0x8000 >> ch) | (0x800 >> path) | (chip << 5)

def wa(chip):
    return 0x2301F300 + 0x20 * chip

class LC:
    def __init__(self, host='192.168.1.42', verbose=True):
        self.a = Adapter(host)
        self.v = verbose
        self.errors = 0

    def close(self):
        self.a.close()

    def cmd(self, line):
        rc, out = self.a.cmd(line)
        return rc, out.strip()

    def say(self, *s):
        print(*s)
        sys.stdout.flush()

    def start(self):
        rc, out = self.cmd('ad ctrl 30 10')
        if 'init' in out or rc != 0:
            for c in ('ad init', 'ad reset 0', 'id'):
                self.say('>', c, '|', self.cmd(c)[1].replace('\n', ' / '))
            rc, out = self.cmd('ad ctrl 30 10')
        self.say('ctrl:', out)

    def win(self, buf):
        self.cmd('ad ctrl 30 30' if buf else 'ad ctrl 30 10')

    def w8(self, addr, val, note=''):
        rc, out = self.cmd(f'wb {addr:x} {val:x}')
        if rc != 0:
            self.errors += 1
        if self.v or rc != 0:
            self.say(f'  W8 {addr:08x} <- {val:02x} {note}' + (f'  ** {out}' if rc else ''))

    def wbe(self, addr, val, n, note=''):
        for i in range(n):
            rc, out = self.cmd(f'wb {addr + i:x} {(val >> (8 * (n - 1 - i))) & 0xff:x}')
            if rc != 0:
                self.errors += 1
                self.say(f'  ** W8 {addr + i:08x}: {out}')
        if self.v:
            self.say(f'  W{n}x8 {addr:08x} <- {val:0{2 * n}x} {note}')

    def r8(self, addr, n=1):
        rc, out = self.cmd(f'rb {addr:x} {n:x}')
        vals = []
        for row in out.splitlines():
            if ':' in row:
                vals += [None if t.startswith('-') else int(t, 16) for t in row.split(':', 1)[1].split()]
        if None in vals:
            self.errors += 1
        return vals

    def rbe(self, addr, n):
        v = self.r8(addr, n)
        if None in v:
            return None
        x = 0
        for b in v:
            x = (x << 8) | b
        return x

    def hx(self, vals):
        return ' '.join('--' if b is None else f'{b:02x}' for b in vals)

    def ser(self, dev, nbits, tx=None, flags=None):
        line = f'ser {dev:x} {nbits:x}'
        if tx is not None:
            line += f' {tx}'
            if flags is not None:
                line += f' {flags:x}'
        rc, out = self.cmd(line)
        return out

    def poll_mtc(self, what, timeout=2.0):
        t0 = time.time()
        while True:
            v = self.r8(MTC + 4, 2)
            if v[0] is not None and not (v[0] & 0x80):
                self.say(f'  {what}: idle, scan cntr {self.hx(v)} after {1000 * (time.time() - t0):.0f} ms')
                return True
            if time.time() - t0 > timeout:
                self.say(f'  ** {what}: still busy, scan cntr {self.hx(v)}')
                self.errors += 1
                return False

    def buf(self, ch, first, n):
        """n buffer words of channel ch from word first (the read latch is one access late)."""
        self.win(True)
        words = []
        addr = BUF(ch) + 2 * first
        self.a.cmd(f'rh {addr:x} 1')
        left = n
        addr += 2
        while left > 0:
            k = min(left, 256)
            rc, out = self.a.cmd(f'rh {addr:x} {k:x} b')
            for row in out.splitlines():
                for t in row.split():
                    if len(t) == 4:
                        try:
                            words.append(int(t, 16))
                        except ValueError:
                            pass
            addr += 2 * k
            left -= k
        self.win(False)
        return words[:n]


# ---- front end and digitizer trims (stage C). Serial write frames: flags 0xa = strobe after + end-of-frame.
SER_W = 0xa
TRFE = lambda ch: 0x34410000 + ch * 0x1000      # FE frame, 24 bits [out3..0][ctrl19..0]
TRAD = lambda ch: 0x34408000 + ch * 0x1000      # DI gain/offset, 80 bits
TRAD_PAIR = (0x34419000, 0x34419000, 0x3441A000, 0x3441A000)    # DI delay DAC8800, [sub-address][value]
TRDAC = (0x3441B000, 0x3441B000, 0x3441B400, 0x3441B400)        # MP7610 A/B, C/D
TRDAC_E = 0x3441B800
CCBEEP = 0x23460000
ADCS = 'adbc'                                   # field order in the DI frame


def bits_hex(value, nbits):
    return f'{value:0{nbits // 4}x}'


def ser_write(lc, dev, nbits, value):
    if dev & 0xc00:                             # decoded on BA11..10, which firmware before 1213-1458 drops
        return ser_raw(lc, dev, nbits, value)
    return lc.ser(dev, nbits, bits_hex(value, nbits), SER_W)


def di_frame(lc, ch, gain, offset):
    """gain, offset: dicts or 4-sequences keyed a, b, c, d (10-bit codes). Frame order a, d, b, c."""
    if not isinstance(gain, dict):
        gain = dict(zip('abcd', gain))
    if not isinstance(offset, dict):
        offset = dict(zip('abcd', offset))
    v = 0
    for adc in ADCS:
        v = (v << 10) | (gain[adc] & 0x3ff)
        v = (v << 10) | (offset[adc] & 0x3ff)
    return ser_write(lc, TRAD(ch), 80, v)


def di_delay(lc, ch, adc, val):
    sub = (ch & 1) * 4 + 'abcd'.index(adc)
    return ser_write(lc, TRAD_PAIR[ch], 16, sub << 8 | (val & 0xff))


def dac(lc, dev, addr, code):
    """MP7610: 24 bits, address 1..8 in bits 17..14, code in 13..0."""
    return ser_write(lc, dev, 24, (addr & 0xf) << 14 | (code & 0x3fff))


def fe_gain(lc, ch, code):
    return dac(lc, TRDAC[ch], 1 + 4 * (ch & 1), code)


def fe_offset(lc, ch, code):
    return dac(lc, TRDAC[ch], 2 + 4 * (ch & 1), code)


def fe_frame(lc, ch, word):
    return ser_write(lc, TRFE(ch), 24, word)


def acq(lc, n=4096):
    """lc584 acq on the firmware; returns {'head': str, ch: {'min','max','mean','ph': [4]}}."""
    import re
    rc, out = lc.cmd(f'lc584 acq {n}')
    res = {'head': out.splitlines()[0] if out else '', 'rc': rc}
    for m in re.finditer(r'ch(\d): (-?\d+)\.\.(-?\d+) \(MNX427 (-?\d+)\.\.(-?\d+)\), mean (-?[\d.]+), every fourth (.*)', out):
        res[int(m.group(1)) - 1] = {'min': int(m.group(2)), 'max': int(m.group(3)), 'mean': float(m.group(6)),
                                    'ph': [float(x) for x in m.group(7).split()]}
    if rc != 0:
        lc.errors += 1
        lc.say('  ** acq:', out)
    return res


def show(lc, res, note=''):
    for ch in range(4):
        if ch in res:
            r = res[ch]
            lc.say(f"   {note} ch{ch + 1}: {r['min']:4d}..{r['max']:4d} mean {r['mean']:7.2f}  phases "
                   + ' '.join(f'{p:7.2f}' for p in r['ph']))


def ser_raw(lc, dev, nbits, value, before=False, after=True, end=True):
    """A write frame bit by bit from the host, with the whole device address latched: the ser command of firmware
    before 1213-1458 latches BA16..12 only, and the devices at 0x3441B400/B800/BC00 are decoded on BA11..10."""
    c = lc.cmd
    c('ad ctrl 10f 0e')                         # serial mode, clock, strobe and end-of-frame lines high
    c(f'wb {dev:x} 0')                          # latches the address; no strobe reaches the board
    if before:
        c('ad ctrl 4 0'); c('ad ctrl 4 4')
    for i in range(nbits):
        bit = (value >> (nbits - 1 - i)) & 1
        c(f'ad ctrl 3 {bit}')                   # clock low with the data bit
        c('ad ctrl 2 2')                        # rising edge shifts
    if after:
        c('ad ctrl 4 0'); c('ad ctrl 4 4')
    if end:
        c(f'wb {(dev & ~0x1ffff) | 0xf000:x} 0')
        c('ad ctrl 8 0'); c('ad ctrl 8 8')      # end of frame
    rc, out = c('ad ctrl 101 100')
    return out


TRCAL = 0x3441BC00                              # AD9850 DDS: the internal calibration square wave
NCO_CLK = 125e6


def nco(lc, freq):
    """Load the DDS: a 1-bit frame and an 8-bit frame of zeros (they put it in serial mode), then the 32-bit tuning
    word, bit 0 first, and a zero control byte. Returns the tuning word. The calibrator latch bit 4 must be set
    first: with it clear for 0.5 s the DDS has lost its word, and it takes no new one."""
    word = int((2 ** 32 - 1) * freq / NCO_CLK)
    rev = int(f'{word:032b}'[::-1], 2)
    ser_raw(lc, TRCAL, 1, 0, before=True, end=False)
    ser_raw(lc, TRCAL, 8, 0, end=False)
    ser_raw(lc, TRCAL, 40, rev << 8)
    return word
