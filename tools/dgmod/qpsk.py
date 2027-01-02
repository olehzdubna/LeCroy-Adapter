#!/usr/bin/env python3
"""qpsk.py [OPTION...]: QPSK from a Rigol DG800/DG900 on this computer's USB, for the scope's DEMODULATION. 4 points, two bits a symbol.
It says what to set on the scope. -h for the options."""
from modwave import options, parse, play

play(parse(options(__doc__)), 1)
