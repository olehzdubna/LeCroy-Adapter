#!/usr/bin/env python3
"""8psk.py [OPTION...]: 8PSK from a Rigol DG800/DG900 on this computer's USB, for the scope's DEMODULATION. 8 points on a circle, three bits a symbol.
It says what to set on the scope. -h for the options."""
from modwave import options, parse, play

play(parse(options(__doc__)), 2)
