"""State before a run: the front-end words and two records of every channel; no setting is changed.
usage: pre.py"""
import time
from gcal import *
lc = LC(host=HOST, verbose=False)
try:
    for line in ('lc584 fe',):
        rc, out = lc.cmd(line); say(f'> {line} | rc {rc} | ' + out.replace('\n', ' / '))
    for i in range(2):
        x = acq(lc, 100000)
        say(f'   {time.strftime("%H:%M:%S")} ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x) + f' | {x["head"]}')
    say(f'   errors {lc.errors}')
finally:
    lc.close()
