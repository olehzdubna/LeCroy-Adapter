#!/usr/bin/env python3
"""16qam.py [OPTION...]: 16-QAM from a Rigol DG800/DG900 on this computer's USB, for the scope's DEMODULATION. 16 points in a square of three heights, four bits a symbol.
It says what to set on the scope. -h for the options."""
from modwave import options, parse, play

play(parse(options(__doc__)), 3)
