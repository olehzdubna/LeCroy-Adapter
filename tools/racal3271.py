#!/usr/bin/env python3
"""racal3271.py [USER@]COMPUTER[:ADDRESS] FREQUENCY DBM | off: a Racal 3271 signal generator (VXI, 9 kHz to 2.4 GHz) in a rack on another
computer's GPIB adapter, through ssh. Sets a plain sine (10M, 1.2G; no modulation), reads it back and switches the output on; "off" switches it off.
":" or ":ADDRESS" alone: this computer's adapter. The address is 3.3 if not given: the rack's, and the module's logical address / 8.

Levels are dBm at 50 ohm; a 1 Mohm input sees twice the volts. It can make +25 dBm, 11 V peak to peak: beyond Racal3271.limit it sets nothing here.
After power on it is at 2.4 GHz and -137 dBm with the output on. Its own limit and offsets for the level, which it remembers, are left alone."""
import re, time
from rfgen import Generator, main


class Racal3271(Generator):
    name, address, bottom, top, floor = 'Racal 3271', '3.3', 9e3, 2400e6, -137.0

    def ask(self, text):
        r = self.cmd(text)
        if not r:
            raise RuntimeError(f'{self.name}: {text}: no answer')
        return r

    def state(self):
        f, r = self.ask('CFRQ?'), self.ask('RFLV?')
        hz = re.search(r'VALUE ([\d.]+);.*MODE FIXED', f)
        level = re.search(r'UNITS DBM;.*VALUE (-?[\d.]+);.*;(ON|OFF)$', r)
        if not hz or not level:
            raise RuntimeError(f'{self.name}: {f} {r}: not understood')
        return float(hz[1]), float(level[1]), level[2] == 'ON'

    def set(self, hz, level):
        self.cmd(f'MOD:OFF;:CFRQ:MODE FIXED;VALUE {hz:.0f}HZ;:RFLV:UNITS DBM;VALUE {level:.1f}DBM')
        got = self.state()
        if abs(got[0] - hz) > 1 or abs(got[1] - level) > 0.051:
            self.off()
            raise RuntimeError(f'{self.name}: {hz:g} Hz, {level:g} dBm set, but it says {got[0]:g} Hz, {got[1]:g} dBm: {self.ask("ERROR?")}')

    def on(self):
        self.cmd('RFLV:ON')
        if not self.state()[2]:
            raise RuntimeError(f'{self.name}: the output does not go on: {self.ask("ERROR?")}')
        time.sleep(0.1)

    def off(self):
        self.cmd('RFLV:OFF')
        if self.state()[2]:
            raise RuntimeError(f'{self.name}: THE OUTPUT IS STILL ON')


if __name__ == '__main__':
    main(Racal3271, __doc__)
