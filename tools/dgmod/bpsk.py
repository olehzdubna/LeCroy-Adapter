#!/usr/bin/env python3
"""bpsk.py [OPTION...]: BPSK from a Rigol DG800/DG900 on this computer's USB, for the scope's DEMODULATION. 2 points, one bit a symbol. The most robust one: start with it.
It says what to set on the scope. -h for the options."""
from modwave import options, parse, play

play(parse(options(__doc__)), 0)
