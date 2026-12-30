"""Logic simulation of the rev D netlist (circuit.py) with a GPMC master and a 68k-style slave model.

1 ns steps, fixed propagation delay per chip family, ideal nets.  33R series resistors join their two nets;
10k resistors are weak pulls.  Checks bus-cycle ordering, data lanes, BERR timeout, serial mode, registers.
Run:  python3 sim.py
"""
import collections
import circuit as CIR
from chips import CHIPS

import os, re
# typical-to-max propagation delay per family at 5 V / 3.3 V (ns); SIM_SCALE scales all of them (corner runs)
DELAY = {'HCT': 12, 'AHCT': 7, 'HC': 15, 'AC': 6, 'LVC': 5, 'LVC1G': 4}
SCALE = float(os.environ.get('SIM_SCALE', '1'))
def family(value):
    for f in ('LVC1G', 'AHCT', 'HCT', 'LVC', 'HC', 'AC'):
        if value.startswith('74' + f): return f
    raise KeyError(value)
def function(value):                               # '74AHCT573' -> '573', '74LVC1G11' -> '1G11', '74LVC245A' -> '245'
    return re.match(r'74(?:LVC|AHCT|HCT|HC|AC)(1G\d+|\d+)', value).group(1)

# ------------------------------------------------------------------ netlist preparation
parent = {}
def find(n):
    while parent.get(n, n) != n: n = parent[n]
    return n
def union(a, b): parent[find(a)] = find(b)

pulls = {}                                    # net -> weak value
for p in CIR.parts:
    if p['value'] in ('33R', '4x33R', '0R'):
        pins = p['pins']
        for a, b in (('1', '2'),) if p['value'] in ('33R', '0R') else (('1', '8'), ('2', '7'), ('3', '6'), ('4', '5')):
            if pins.get(a) and pins.get(b): union(pins[a], pins[b])
for p in CIR.parts:
    if p['value'] in ('10k', '4x10k', '4.7k', '1k', '4x1k'):
        pins = p['pins']
        for a, b in (('1', '2'),) if p['value'] in ('10k', '4.7k', '1k') else (('1', '8'), ('2', '7'), ('3', '6'), ('4', '5')):
            na, nb = pins.get(a), pins.get(b)
            if not na or not nb: continue
            for net, rail in ((na, nb), (nb, na)):
                if rail in ('+5V', 'BBB_3V3', 'GND'): pulls[find(net)] = 0 if rail == 'GND' else 1

RAILS = {'+5V': 1, 'BBB_3V3': 1, 'GND': 0, '+5V_BP': 1}
chips = []
for p in CIR.parts:
    if p['ref'].startswith('U') and p['value'] in CHIPS and p['value'].startswith('74'):
        by_name = {}
        for num, name, t in CHIPS[p['value']]['left'] + CHIPS[p['value']]['right']:
            if p['pins'].get(num): by_name[name] = find(p['pins'][num])
        chips.append(dict(ref=p['ref'], kind=function(p['value']), n=by_name,
                          d=max(1, round(DELAY[family(p['value'])] * SCALE)), st={}))
OSC = find('OSC16')

# ------------------------------------------------------------------ simulation state
val = collections.defaultdict(lambda: None)    # resolved net values now
drv = {}                                       # (source, net) -> value currently driven
sched = collections.defaultdict(list)          # time -> [(source, net, value)]
ext = {}                                       # externally driven nets (GPMC, slave): net -> value
t = 0
log = []

def v(net):
    net = find(net)
    if net in RAILS: return RAILS[net]
    return val[net]

def resolve():
    acc = collections.defaultdict(list)
    for (src, net), x in drv.items():
        if x is not None: acc[net].append((src, x))
    for net, x in ext.items():
        if x is not None: acc[net].append(('EXT', x))
    nets = set(acc) | set(pulls) | set(val)
    for net in nets:
        ds = acc.get(net, [])
        vs = {x for _, x in ds}
        if len(vs) > 1:
            raise RuntimeError(f't={t}: contention on {net}: {ds}')
        val[net] = ds[0][1] if ds else pulls.get(net)

def H(x): return 1 if x else 0

def evaluate(c):
    """return {net: value or None} the chip wants to drive (before delay); updates edge state"""
    k, n, st = c['kind'], c['n'], c['st']
    g = lambda name: v(n[name]) if name in n else 0
    out = {}
    def edge(name):
        cur = g(name); prev = st.get(name); st[name] = cur
        return prev == 0 and cur == 1
    if k in ('08', '32', '02'):
        for i in '1234':
            if f'{i}Y' not in n: continue
            a, b = g(f'{i}A'), g(f'{i}B')
            if a is None or b is None: out[n[f'{i}Y']] = None; continue
            out[n[f'{i}Y']] = {'08': a & b, '32': a | b, '02': 1 - (a | b)}[k]
    elif k == '04':
        for i in '123456':
            if f'{i}Y' in n: a = g(f'{i}A'); out[n[f'{i}Y']] = None if a is None else 1 - a
    elif k == '21':
        for i in '12':
            if f'{i}Y' in n:
                xs = [g(f'{i}{x}') for x in 'ABCD']
                out[n[f'{i}Y']] = None if None in xs else H(all(xs))
    elif k == '153':
        s0, s1 = g('S0'), g('S1')
        for i in '12':
            if f'{i}Y' not in n: continue
            x = None if None in (s0, s1) else g(f'{i}I{s0 + 2 * s1}')
            out[n[f'{i}Y']] = 0 if g(f'~{{{i}E}}') == 1 else x
    elif k == '1G11':
        xs = [g(x) for x in 'ABC']
        if 'Y' in n: out[n['Y']] = None if None in xs else H(all(xs))
    elif k == '139':
        for i in '12':
            e, a0, a1 = g(f'~{{{i}E}}'), g(f'{i}A0'), g(f'{i}A1')
            for y in range(4):
                key = f'~{{{i}Y{y}}}'
                if key in n: out[n[key]] = 0 if (e == 0 and a0 is not None and a1 is not None and a0 + 2 * a1 == y) else 1
    elif k == '573':
        if g('LE') == 1: st['q'] = [g(f'D{i}') for i in range(8)]
        q = st.get('q', [None] * 8)
        for i in range(8):
            if f'Q{i}' in n: out[n[f'Q{i}']] = q[i] if g('~{OE}') == 0 else None
    elif k == '574':
        if edge('CP'): st['q'] = [g(f'D{i}') for i in range(8)]
        q = st.get('q', [None] * 8)
        for i in range(8):
            if f'Q{i}' in n: out[n[f'Q{i}']] = q[i] if g('~{OE}') == 0 else None
    elif k == '541':
        en = g('~{OE1}') == 0 and g('~{OE2}') == 0
        for i in range(1, 9):
            if f'Y{i}' in n: out[n[f'Y{i}']] = g(f'A{i}') if en else None
    elif k == '244':
        for h in '12':
            en = g(f'~{{{h}OE}}') == 0
            for i in range(1, 5):
                if f'{h}Y{i}' in n: out[n[f'{h}Y{i}']] = g(f'{h}A{i}') if en else None
    elif k == '245':
        en = g('~{OE}') == 0; d = g('DIR')
        for i in range(1, 9):
            a, b = n.get(f'A{i}'), n.get(f'B{i}')
            if a and b:
                # read the side that is not driven by this chip (previous drive removed first)
                out[b] = (v(a) if (en and d == 1) else None)
                out[a] = (v(b) if (en and d == 0) else None)
    elif k == '175':
        if g('~{MR}') == 0: st['q'] = [0, 0, 0, 0]
        elif edge('CP'): st['q'] = [g('D0'), g('D1'), g('D2'), g('D3')]
        else: st.setdefault('q', [0, 0, 0, 0])
        if g('~{MR}') == 0: st['CP'] = g('CP')
        for i, q in enumerate(st['q']):
            if f'Q{i}' in n: out[n[f'Q{i}']] = q
            if f'~{{Q{i}}}' in n: out[n[f'~{{Q{i}}}']] = None if q is None else 1 - q
    elif k == '4040':
        cp = g('~{CP}'); prev = st.get('cp'); st['cp'] = cp
        if g('MR') == 1: st['c'] = 0
        elif prev == 1 and cp == 0: st['c'] = (st.get('c', 0) + 1) & 0xFFF
        c_ = st.get('c', 0)
        for i in range(12):
            if f'Q{i}' in n: out[n[f'Q{i}']] = (c_ >> i) & 1
    elif k == '74':
        for i in '12':
            sd, rd = g(f'~{{{i}SD}}'), g(f'~{{{i}RD}}')
            cp = g(f'{i}CP'); prev = st.get(f'cp{i}'); st[f'cp{i}'] = cp
            q = st.get(f'q{i}')
            if sd == 0: q = 1
            elif rd == 0: q = 0
            elif prev == 0 and cp == 1: q = g(f'{i}D')
            st[f'q{i}'] = q
            if f'{i}Q' in n: out[n[f'{i}Q']] = q
            if f'~{{{i}Q}}' in n: out[n[f'~{{{i}Q}}']] = None if q is None else 1 - q
    return out

pending = {}                                    # (chip, net) -> (time, value) last scheduled
def step():
    global t
    if t % 31 == 0 or t % 62 == 31:                      # 16.1 MHz-ish square wave (62 ns period)
        ext[OSC] = 1 if (t // 31) % 2 == 0 else 0
    slave()
    resolve()
    for c in chips:
        for net, x in evaluate(c).items():
            key = (c['ref'], net)
            last = pending.get(key)
            if last is None or last[1] != x:
                pending[key] = (t + c['d'], x); sched[t + c['d']].append((c['ref'], net, x))
    for src, net, x in sched.pop(t, []):
        drv[(src, net)] = x
    resolve()
    record()
    t += 1

# ------------------------------------------------------------------ bus models
AD = [find(f'G_AD{i}') for i in range(16)]
BD = [find(f'BP_BD{i}') for i in range(16)]
def set_ad(word):
    for i in range(16): ext[AD[i]] = None if word is None else (word >> i) & 1
def get(nets):
    x = 0
    for i, nn in enumerate(nets):
        b = v(nn)
        if b is None: return None
        x |= b << i
    return x
BA = [find(f'BP_BA{i}') for i in range(32)]

SLAVE = dict(present=True, delay=150, rdata=0x5678, mem={}, events=[], dsack='DSACK1_N', need_bwt=False)
def slave():
    """68k-style 16-bit slave: on _BAS & _BDS asserted, DSACK after `delay`; drives BD on reads."""
    s = SLAVE
    bas, bds = v('BP_BAS_N'), v('BP_BDS_N')
    active = s['present'] and bas == 0 and bds == 0 and (not s['need_bwt'] or v('BP_BWT1_N') == 0)   # 9374 RUELLE / 9314 PERSIL
    if active and 'since' not in s: s['since'] = t
    if not active:
        if 'since' in s:
            s.pop('since')
            s['release'] = t + 20                       # DSACK negated 20 ns after the strobes
        if s.get('release') is not None and t >= s['release']:
            ext[find('BP_' + s['dsack'])] = None; s['release'] = None
            for nn in BD: ext[nn] = None
        return
    if t - s['since'] == s['delay']:
        rw = v('BP_BR_W'); addr = get(BA)
        if rw == 1:
            for i, nn in enumerate(BD): ext[nn] = (s['rdata'] >> i) & 1
        else:
            s['mem'][addr] = get(BD)
        s['events'].append(('rd' if rw else 'wr', addr, t, v('BP_BUD_N'), v('BP_BLD_N')))
        ext[find('BP_' + s['dsack'])] = 0

trace = collections.defaultdict(list)            # signal -> [(t, value)] (changes only)
WATCH = ['G_CS0_N', 'G_CS5_N', 'G_ADV_N', 'G_OE_N', 'G_WE_N', 'G_WAIT', 'BP_BAS_N', 'BP_BDS_N', 'BP_BR_W',
         'BP_BUD_N', 'BP_BLD_N', 'BP_DSACK1_N', 'BERR', 'BP_RESET_N', 'BP_SCKA_N', 'BP_STRA_N',
         'BP_BWT1_N', 'BP_BWT2_N', 'BP_BWT3_N', 'BP_BWT4_N', 'BP_BA0']
def record():
    for s in WATCH:
        x = v(s)
        if not trace[s] or trace[s][-1][1] != x: trace[s].append((t, x))

def run(ns):
    for _ in range(ns): step()

def gpmc(cs, rw, word_addr, data=None, be=(0, 0), rs=0, max_ns=20000):
    """One asynchronous AD-mux access as configured in docs/12 §4 (times in ns from cycle start).
    CS on 0, ADV 0..20, AD = address 0..50, OE/WE on at 60, WAIT sampled from 160 every 10 ns,
    end = WAIT seen low + 20: OE/WE off; CS off at end (read) / end + 70 (write); 100 ns between cycles."""
    csn = 'G_CS0_N' if cs == 0 else 'G_CS5_N'
    ext[find('G_RS')] = rs
    ext[find('G_BE0_N')], ext[find('G_BE1_N')] = be
    t0 = t
    ext[find(csn)] = 0; ext[find('G_ADV_N')] = 0; set_ad(word_addr & 0xFFFF)
    run(20); ext[find('G_ADV_N')] = 1
    run(30); set_ad(data if rw == 'w' else None)        # address held 30 ns after ADV (latch LE delay + hold)
    run(10)
    ext[find('G_OE_N' if rw == 'r' else 'G_WE_N')] = 0
    run(100)                                             # WAIT valid >= 4 HCT delays after OE/WE
    monitor = cs == 0                                    # WAIT monitoring only on CS0
    while monitor and v('G_WAIT') != 0:
        run(10)
        if t - t0 > max_ns: raise RuntimeError('GPMC hung (no WAIT release)')
    if not monitor: run(40)
    run(20)
    rd = (get(AD) if cs == 0 else get(AD[:8])) if rw == 'r' else None     # STATUS drives AD7..0 only
    ext[find('G_OE_N' if rw == 'r' else 'G_WE_N')] = 1
    if rw == 'w': run(70)                                # CS0 (and BR_W, data) held past _BAS/_BDS negation
    ext[find(csn)] = 1; set_ad(None)
    ext[find('G_BE0_N')], ext[find('G_BE1_N')] = 1, 1
    run(100)                                             # cycle-to-cycle delay: slave releases BD (150 until 2026-12-29)
    return rd, t - t0

def first(sig, value, after):
    for tt, x in trace[find(sig) if False else sig]:
        if tt >= after and x == value: return tt
    return None

# ------------------------------------------------------------------ tests
def check(cond, msg):
    print(('PASS ' if cond else 'FAIL ') + msg)
    if not cond: check.failed += 1
check.failed = 0

for s in ('G_CS0_N', 'G_CS5_N', 'G_ADV_N', 'G_OE_N', 'G_WE_N', 'G_BE0_N', 'G_BE1_N'): ext[find(s)] = 1
ext[find('BUSEN')] = 0; ext[find('G_RS')] = 0
run(300)
check(v('BP_BAS_N') == 1 and v('BP_RESET_N') == 0, 'BUSEN = 0: strobes idle (pull-ups), acq _RESET held low')

# CTRL: SER_N=1, BERR_CLR_N=0 then 1, _RESET=1, serial idle high.  Registers are written before BUSEN = 1.
CTRL = lambda **b: (b.get('sdwa', 0) | (b.get('scka', 1) << 1) | (b.get('stra', 1) << 2) | (b.get('scba', 1) << 3) |
                    (b.get('reset', 1) << 6) | (b.get('ba0f', 0) << 7) | (b.get('ser', 1) << 8) | (b.get('berrclr', 1) << 9) |
                    (1 << 10) | (1 << 11) | (1 << 12) | (1 << 13) | (b.get('bwt', 0) << 14))
gpmc(5, 'w', 0, CTRL(berrclr=0), rs=1); gpmc(5, 'w', 0, CTRL(), rs=1)
check(v('BP_RESET_N') == 0, 'CTRL written while BUSEN = 0: backplane still quiet')
ext[find('BUSEN')] = 1; run(100)
check(v('BP_RESET_N') == 1 and v('BERR') == 0 and v('SER_N') == 1, 'CTRL write: _RESET released, BERR cleared, SER_N = 1')
PAGE = 0x3440_0000 >> 17
gpmc(5, 'w', 0, PAGE, rs=0)
check(get(BA[17:]) == PAGE, f'PAGE write: BA31..17 = {get(BA[17:]):#x} (want {PAGE:#x})')

# write word 0xABCD to byte address 0x3440_2468
t_start = t
_, dur = gpmc(0, 'w', 0x2468 >> 1, 0xABCD)
ev = SLAVE['events'][-1]
check(ev[0] == 'wr' and ev[1] == 0x3440_2468, f'write address on BA31..0 = {ev[1]:#010x}')
check(SLAVE['mem'][ev[1]] == 0xCDAB, f'write data on BD = {SLAVE["mem"][ev[1]]:#06x} (GPMC low byte -> BD15..8)')
t_as = first('BP_BAS_N', 0, t_start); t_rw = first('BP_BR_W', 0, t_start); t_ds = first('BP_BDS_N', 0, t_start)
check(t_rw is not None and t_as - t_rw >= 50, f'BR_W low {t_as - t_rw} ns before _BAS')
check(t_ds - t_as >= 50, f'_BDS {t_ds - t_as} ns after _BAS (write data set up)')
t_asoff = first('BP_BAS_N', 1, t_as); t_rwoff = first('BP_BR_W', 1, t_rw)
check(t_rwoff >= t_asoff, f'BR_W held {t_rwoff - t_asoff} ns after _BAS negated')
check(ev[3] == 0 and ev[4] == 0, 'word write: _BUD and _BLD both asserted')
print(f'     write cycle {dur} ns')
# rev C/D: _BWT1..4 step 1..4 BCK after _BAS (CTRL bits 14/15 = 0) and release with the cycle
tb = [first(f'BP_BWT{i}_N', 0, t_start) for i in range(1, 5)]
check(None not in tb and 30 <= tb[0] - t_as <= 100 and all(55 <= tb[i + 1] - tb[i] <= 70 for i in range(3)),
      f'_BWT1..4 at _BAS + {[None if x is None else x - t_as for x in tb]} ns (1..4 BCK)')
tboff = first('BP_BWT1_N', 1, tb[0]) if tb[0] else None
check(tboff is not None and tboff <= t_asoff + 100 and all(v(f'BP_BWT{i}_N') == 1 for i in range(1, 5)),
      f'_BWT released {None if tboff is None else tboff - t_asoff} ns after _BAS negated, all idle high')

# read word
t_start = t
rd, dur = gpmc(0, 'r', 0x2468 >> 1)
check(rd == 0x7856, f'read data on AD = {rd:#06x} (slave BD = 0x5678, lanes swapped)')
print(f'     read cycle {dur} ns')

# byte write to odd address -> BE1n only, BA0 = 1, _BLD only
gpmc(0, 'w', 0x246A >> 1, 0x00EE << 8, be=(1, 0))
ev = SLAVE['events'][-1]
check(ev[1] == 0x3440_246B and ev[3] == 1 and ev[4] == 0, f'odd byte write: BA = {ev[1]:#010x}, _BUD = {ev[3]}, _BLD = {ev[4]}')

# rev D: BA0F = even-lane access with BA0 = 1 (odd register of an 8-bit port on BD15..8)
gpmc(5, 'w', 0, CTRL(ba0f=1), rs=1)
gpmc(0, 'w', 0x246A >> 1, 0x0077, be=(0, 1))
ev = SLAVE['events'][-1]
check(ev[1] == 0x3440_246B and (SLAVE['mem'][ev[1]] >> 8) == 0x77 and ev[3] == 0 and ev[4] == 1,
      f'BA0F byte write: BA = {ev[1]:#010x}, BD15..8 = {SLAVE["mem"][ev[1]] >> 8:#04x}, _BUD = {ev[3]}, _BLD = {ev[4]}')
SLAVE['rdata'] = 0x9600
rd, _ = gpmc(0, 'r', 0x246A >> 1, be=(0, 1))
check(SLAVE['events'][-1][1] == 0x3440_246B and rd & 0xFF == 0x96, f'BA0F byte read: BA0 = 1, AD7..0 = {rd & 0xFF:#04x} (from BD15..8)')
SLAVE['rdata'] = 0x5678
gpmc(5, 'w', 0, CTRL(), rs=1)

# rev D: _BWT delay select (U26).  1, 2: _BWT1 1 BCK later each; 3: _BWT never asserted
for sel in (1, 2, 3):
    gpmc(5, 'w', 0, CTRL(bwt=sel), rs=1)
    t_start = t
    gpmc(0, 'w', 0x2468 >> 1, 0x1234)
    t_as = first('BP_BAS_N', 0, t_start)
    tb = [first(f'BP_BWT{i}_N', 0, t_start) for i in range(1, 5)]
    if sel < 3:
        lo, hi = 30 + 62 * sel, 100 + 62 * sel
        on = [x for x in tb if x is not None]          # the later lines step only while the cycle lasts
        check(len(on) >= 2 and tb[:len(on)] == on and lo <= on[0] - t_as <= hi and
              all(55 <= on[i + 1] - on[i] <= 70 for i in range(len(on) - 1)),
              f'BWT select {sel}: _BWT1..4 at _BAS + {[None if x is None else x - t_as for x in tb]} ns (from {sel + 1} BCK)')
    else:
        check(tb == [None] * 4, 'BWT select 3: _BWT1..4 stay high')
gpmc(5, 'w', 0, CTRL(), rs=1)

# rev D: 9374/9314-style slave that only answers once _BWT1 is low
SLAVE['need_bwt'] = True
rd, dur = gpmc(0, 'r', 0x2468 >> 1)
check(rd == 0x7856 and v('BERR') == 0, f'_BWT1-gated slave (9374/9314) answers: cycle {dur} ns')
SLAVE['need_bwt'] = False

# stale DSACK: slave releases DSACK late; next cycle must still wait for _BAS
SLAVE['delay'] = 300
rd, dur = gpmc(0, 'r', 0x1000)
check(dur > 300, f'slow slave honoured ({dur} ns)')
SLAVE['delay'] = 150

# timeout
SLAVE['present'] = False
rd, dur = gpmc(0, 'r', 0x2000)
check(v('BERR') == 1 and 3900 < dur < 5000, f'no slave: cycle ends after {dur} ns with BERR = {v("BERR")} (64 BCK)')
SLAVE['present'] = True
st, _ = gpmc(5, 'r', 0, rs=0)
check(st is not None and (st >> 6) & 1 == 1 and st & 0x0F == 0x0F,
      f'STATUS = {st:#04x}: BERR (bit 6) set, SDRA/_ITMB/_INT4/_FAST idle high')
gpmc(5, 'w', 0, CTRL(berrclr=0), rs=1); gpmc(5, 'w', 0, CTRL(), rs=1)
check(v('BERR') == 0, 'BERR cleared by CTRL bit 9')

# serial mode: CS0 access selects the device, no strobes, immediate end; pulses from CTRL
gpmc(5, 'w', 0, CTRL(ser=0), rs=1)
n_ev = len(SLAVE['events']); t_start = t
_, dur = gpmc(0, 'w', 0x3000 >> 1, 0)
check(len(SLAVE['events']) == n_ev and first('BP_BAS_N', 0, t_start) is None and dur < 500,
      f'SER_N = 0: no _BAS, cycle {dur} ns, BA15..12 = {(get(BA) >> 12) & 0xF:#x}')
gpmc(5, 'w', 0, CTRL(ser=0, sdwa=1, scka=0), rs=1); gpmc(5, 'w', 0, CTRL(ser=0, sdwa=1, scka=1), rs=1)
check(any(x == 0 for _, x in trace['BP_SCKA_N'][-3:]) and v('BP_SDWA') == 1, '_SCKA pulse + SDWA from CTRL writes')
check((get(BA) >> 12) & 0x1F == 0x3, 'device select BA16..12 kept during CS5 register writes')

print('FAILED' if check.failed else 'ALL PASS', check.failed)
