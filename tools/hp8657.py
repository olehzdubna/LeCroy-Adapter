#!/usr/bin/env python3
"""hp8657.py [USER@]COMPUTER[:ADDRESS] FREQUENCY DBM | off: an HP 8657A/B signal generator on another computer's GPIB adapter, through ssh.
Sets a plain sine (10M, 1.2G; no modulation) and switches the output on; "off" switches it off. ":" or ":ADDRESS" alone: this computer's adapter.
The address is 7 if not given. That computer needs linux-gpib (tools/gpib/install.sh).

It only listens: it cannot say what it is set to, or that it did not take something. What it did shows on its display, or on the scope.
Levels are dBm at 50 ohm; a 1 Mohm input sees twice the volts. Beyond HP8657.limit it sets nothing. Never send it a clear message: it then resets
all its settings.

Ours: the 10 dB section of its attenuator sticks; switching it back and forth helps for a while. When it sticks, 10 dB too much comes out where the
generator uses it: seen 2027-01-01 from -7 to -13 dBm and from -24 to -27 dBm. Right then at any frequency: -14 to -20.5 dBm."""
import time
from rfgen import Generator, main


class HP8657(Generator):
    name, address, bottom, top, floor = 'HP 8657', '7', 100e3, 2060e6, -143.5      # the 8657A ends at 1040 MHz
    good = -20.5, -14.0                         # dBm: ours, see above

    def set(self, hz, level):
        """within 1 dB and 100 Hz after 35 ms, says the manual"""
        self.cmd(f'AMS4;FMS4;FR{hz / 1e6:.6f}MZ;AP{level:.1f}DM;')      # first both modulations off

    def on(self):
        self.cmd('R3;')
        time.sleep(0.1)

    def off(self):
        self.cmd('R2;')


if __name__ == '__main__':
    main(HP8657, __doc__)
