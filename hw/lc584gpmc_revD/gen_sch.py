"""Generate the KiCad 10 schematic (root + one sheet per block) and the project symbol library from circuit.py.

Drawn the traditional way: stock 74xx gate symbols, power symbols, wires (A* router in schdraw.py), buses with
entries for AD/BA/BD, global labels only where a signal leaves the sheet.  Placement is by hand below (units of
2.54 mm).  check() rebuilds the connectivity from the drawn primitives and compares it with circuit.nets().
"""
import os, sys
import circuit as C
from chips import CHIPS
from schlib import load_stock, make_block, PROJ
from schdraw import Sheet, uid, mm, node, STEP, OPP, G

HERE = os.path.dirname(os.path.abspath(__file__))
U = 2.54
PAPER = {'A4': (297, 210), 'A3': (420, 297), 'A2': (594, 420)}
POWER = {'+5V': '+5V', 'GND': 'GND', 'BBB_3V3': '+3V3', '+5V_BP': '+5V', '+5V_FP': '+5V', 'VBAT': '+3V3'}
PART = {p['ref']: p for p in C.parts}
NETS = C.nets()

# ------------------------------------------------------------------ symbols
STOCK = {'74AC153': '74xx:74LS153', '74AC175': '74xx:74LS175', '74AHCT573': '74xx:74LS573', '74AHCT574': '74xx:74LS574', '74LVC245A': '74xx:74LS245', '74AHCT541': '74xx:74LS541',
         '74LVC244A': '74xx:74HC244', '74HC175': '74xx:74LS175', '74HC4040': '4xxx:4040', '74AHCT74': '74xx:74LS74',
         '74AHCT139': '74xx:74LS139', '74AHCT08': '74xx:74LS08', '74AHCT32': '74xx:74LS32', '74AHCT02': '74xx:74LS02',
         '74AHCT04': '74xx:74LS04', '74LVC1G11': '74xGxx:74LVC1G11'}

def gen_symbols():
    syms = {}
    for chip, lid in STOCK.items(): syms[f'{PROJ}:{chip}'] = load_stock(lid, chip)
    def side(lst): return [(n, nm, t) for (n, nm, t) in lst]
    d = CHIPS['DS3231SN']
    syms[f'{PROJ}:DS3231SN'] = make_block('DS3231SN', 'U', [dict(
        left=[('15', 'SDA', 'bidirectional'), ('16', 'SCL', 'input')],
        right=[('1', '32KHZ', 'open_collector'), ('3', '~{INT}/SQW', 'open_collector'), ('4', '~{RST}', 'bidirectional')] +
              [(str(k), 'N.C.', 'passive') for k in range(5, 13)],
        top=[('2', 'VCC', 'power_in'), ('14', 'VBAT', 'power_in')], bottom=[('13', 'GND', 'power_in')])])
    syms[f'{PROJ}:24LC256'] = make_block('24LC256', 'U', [dict(
        left=[('1', 'A0', 'input'), ('2', 'A1', 'input'), ('3', 'A2', 'input'), ('7', 'WP', 'input')],
        right=[('5', 'SDA', 'bidirectional'), ('6', 'SCL', 'input')],
        top=[('8', 'VCC', 'power_in')], bottom=[('4', 'VSS', 'power_in')])])
    syms[f'{PROJ}:OSC_4PIN'] = make_block('OSC_4PIN', 'X', [dict(
        left=[('1', 'EN', 'input')], right=[('3', 'OUT', 'output')],
        top=[('4', 'VDD', 'power_in')], bottom=[('2', 'GND', 'power_in')])])
    # DIN 41612 C96: one unit per row a / b / c, pins 1..32 top to bottom, labels to the right
    syms[f'{PROJ}:DIN41612_C96'] = make_block('DIN41612_C96', 'J', [
        dict(right=[(f'{r}{i}', f'{r}{i}', 'passive') for i in range(1, 33)]) for r in 'abc'], hide_names=True)
    # BeagleBone Black: unit 1 = P8 (footprint pads B1-46), unit 2 = P9 (pads C1-46); odd pins left, even right
    units = []
    for hdr, pad in (('P8', 'B'), ('P9', 'C')):
        units.append(dict(left=[(f'{pad}{n}', f'{hdr}_{n}', 'passive') for n in range(1, 47, 2)],
                          right=[(f'{pad}{n}', f'{hdr}_{n}', 'passive') for n in range(2, 47, 2)]))
    units[1]['bottom'] = [(f'M{i}', f'M{i}', 'passive') for i in range(1, 5)]
    syms[f'{PROJ}:BEAGLEBONE_BLACK'] = make_block('BEAGLEBONE_BLACK', 'J', units)
    for lid in ('Device:R', 'Device:C', 'Device:C_Polarized', 'Device:R_Pack04', 'Device:LED', 'Device:D_TVS',
                'Device:Polyfuse', 'Connector_Generic:Conn_01x02', 'Connector_Generic:Conn_02x05_Odd_Even',
                'Connector_Generic:Conn_02x10_Odd_Even', 'power:PWR_FLAG'):
        name = lid.split(':')[1]
        syms[f'{PROJ}:{name}'] = load_stock(lid, name)
    for net, base in POWER.items():
        syms[f'{PROJ}:PWR_{net}'] = load_stock(f'power:{base}', net, value=net)
    for p in C.parts:
        p['lsym'] = f"{PROJ}:{p['sym'].split(':')[1]}"
        assert p['lsym'] in syms, p['lsym']
    return syms

# ------------------------------------------------------------------ net scope / label shape
SHEETS_OF = {}
for p in C.parts:
    for n in p['pins'].values():
        if n: SHEETS_OF.setdefault(n, set()).add(p['sheet'])

def scope_fn(key):
    # backplane signals always use global labels, so J1 reads the same everywhere
    return lambda net: 'global' if len(SHEETS_OF.get(net, ())) > 1 or net.startswith('BP_') else 'local'

def shape_fn(key, syms):
    def f(net):
        types = set()
        for p in C.parts:
            if p['sheet'] != key: continue
            s = syms[p['lsym']]
            for num, n in p['pins'].items():
                if n != net: continue
                for u in s.units.values():
                    for q in u['pins']:
                        if q['num'] == num: types.add(q['type'])
        if 'bidirectional' in types: return 'bidirectional'
        if types & {'output', 'tri_state', 'open_collector', 'power_out'}: return 'output'
        if types and types <= {'input'}: return 'input'
        return 'passive'
    return f

# ------------------------------------------------------------------ helpers for the placement code
class Ctx:
    def __init__(self, sh, syms): self.sh, self.syms = sh, syms
    def put(self, ref, xu, yu, unit=1, rot=None, **kw):
        p = PART[ref]
        if rot is None:          # two-pin vertical parts: supply on top, GND at the bottom
            rot = 0
            if p['lsym'].split(':')[1] in ('R', 'C', 'C_Polarized', 'Polyfuse'):
                a, b = p['pins'].get('1', ''), p['pins'].get('2', '')
                if (b in POWER and b != 'GND') or a == 'GND': rot = 180
        return self.sh.place(p, self.syms[p['lsym']], unit, round(xu * U, 4), round(yu * U, 4), rot, **kw)
    def gate(self, ref, letter, xu, yu, **kw):
        return self.put(ref, xu, yu, unit=' ABCDEFGH'.index(letter), **kw)
    def lbl(self, P, num, kind=None, length=2):
        net = P.net(num)
        self.sh.term(P, num, kind or scope_fn(self.sh.key)(net), length, shape_fn(self.sh.key, self.syms)(net))
    def port(self, net, xu, yu, d):
        self.sh.port(net, xu * U, yu * U, d, shape_fn(self.sh.key, self.syms)(net))
    def wire(self, net, pts):
        """hand-drawn wire through points in units; pins of `net` at the ends count as connected"""
        ns = self.sh.line(net, [(round(x * U, 4), round(y * U, 4)) for x, y in pts])
        for q in (ns[0], ns[-1]):
            pp = self.sh.pinpos.get(q)
            assert pp and pp[2] == net, (net, q, pp)
            self.sh.done.add((pp[0], pp[1]))
    def caps(self, refs, xu, yu, step=4):
        for i, r in enumerate(refs): self.put(r, xu + i * step, yu, refpos=None)
    def cap_refs(self, key):
        return [p['ref'] for p in C.parts if p['sheet'] == key and p['ref'].startswith('C') and p['value'] == '100nF']
    def units_of(self, ref):
        return sorted(self.syms[PART[ref]['lsym']].units)

def small_parts(ctx, x0u, y0u, refs, per_row=12, dx=4, dy=12):
    for i, r in enumerate(refs):
        s = ctx.syms[PART[r]['lsym']]
        for u in sorted(s.units):
            ctx.put(r, x0u + (i % per_row) * dx, y0u + (i // per_row) * dy, unit=u)

# ================================================================== sheet layouts
def sheet_glue(ctx):
    """Intel -> Motorola glue: request, strobe sequencer, byte strobes, R/W hold, DSACK -> WAIT, timeout, clocks"""
    sh = ctx.sh
    # ---- A: bus request and the _BAS/_BDS sequencer
    sh.frame(8 * U, 8 * U, 118 * U, 45 * U, 'A. Bus request REQ = CS0 & (OE | WE), _BAS / _BDS sequencer, byte strobes, BA0')
    ctx.gate('U15', 'A', 26, 18)                     # X = OEn & WEn
    ctx.gate('U16', 'A', 38, 19)                     # REQ = NOR(X, CS0n)
    ctx.gate('U15', 'B', 50, 20)                     # REQ_AS = REQ & SER_N
    ctx.port('G_OE_N', 12, 17, 0); ctx.port('G_WE_N', 12, 19, 0)
    ctx.port('G_CS0_N', 12, 23, 0); ctx.port('SER_N', 12, 27, 0)
    ctx.put('U11', 78, 26)                           # 74HC175 sequencer (Q3 = SEQ3: label, frame G): Q0 -> D1 -> Q1 -> D2 -> Q2 -> D3
    ctx.wire('SEQ0', [(83, 22), (89, 22), (89, 41), (67, 41), (67, 24), (73, 24)])
    ctx.wire('SEQ1', [(83, 24), (87, 24), (87, 39), (69, 39), (69, 26), (73, 26)])
    ctx.wire('SEQ2', [(83, 26), (85, 26), (85, 37), (71, 37), (71, 28), (73, 28)])
    sh.name_nets(['SEQ0', 'SEQ1', 'SEQ2'])
    ctx.port('BCK_I', 60, 30, 0)
    ctx.port('REQ_AS', 60, 34, 0)
    ctx.port('BAS_I', 94, 25, 180)
    ctx.gate('U17', 'A', 104, 20); ctx.gate('U17', 'B', 104, 32)
    ctx.port('G_BE0_N', 92, 19, 0); ctx.port('G_BE1_N', 92, 33, 0)
    ctx.port('BUD_I', 114, 20, 180); ctx.port('BLD_I', 114, 32, 180)
    ctx.port('BDS_I', 114, 27, 180)
    ctx.gate('U17', 'D', 104, 40)                    # BA0 = BE0n | BA0F (rev D)
    ctx.port('G_BE0_N', 92, 39, 0); ctx.port('BA0F', 92, 41, 0); ctx.port('BA0_I', 114, 40, 180)
    # ---- B: R/W hold
    sh.frame(8 * U, 47 * U, 60 * U, 66 * U, 'B. BR_W: 1 while CS0 idle, 0 from WE until CS0 ends')
    ctx.gate('U18', 'F', 24, 52); ctx.gate('U18', 'E', 24, 59)
    ctx.gate('U13', 'B', 42, 59)
    ctx.port('G_CS0_N', 12, 52, 0); ctx.port('G_WE_N', 12, 59, 0)
    ctx.port('BR_W_I', 56, 58, 180)
    # ---- C: DSACK -> WAIT
    sh.frame(62 * U, 47 * U, 118 * U, 66 * U, 'C. Cycle end: _DSACK -> GPMC WAIT0 (BUSY, active high)')
    ctx.gate('U15', 'C', 76, 55)
    ctx.gate('U17', 'C', 88, 56)
    ctx.put('U19', 104, 58)                         # 74LVC1G11 3-input AND
    ctx.port('BP_DSACK0_N', 66, 54, 0); ctx.port('BP_DSACK1_N', 66, 56, 0)
    ctx.port('BAS_I', 76, 60, 0); ctx.port('REQ_AS', 88, 63, 0); ctx.port('TO_N', 88, 65, 0)
    ctx.port('BUSY', 114, 58, 180)
    # ---- D: timeout + BERR
    sh.frame(8 * U, 68 * U, 118 * U, 96 * U, 'D. Bus timeout: 64 BCK = 4 us ends the cycle and sets the sticky BERR flag')
    ctx.gate('U16', 'B', 24, 80)                     # REQ_N
    ctx.port('REQ_AS', 12, 79, 0)
    ctx.put('U12', 44, 82)                           # 74HC4040
    ctx.port('BCK_I', 30, 77, 0)
    ctx.gate('U18', 'D', 62, 84)                     # TO_N
    ctx.put('R' + str(_ref_of('TO_N', '+5V')), 70, 80, rot=180, refpos=(72.5 * U, 79.5 * U), valpos=(72.5 * U, 81 * U))
    ctx.port('TO_N', 78, 84, 180)
    ctx.gate('U13', 'A', 92, 76)                     # BERR
    ctx.port('BERR_CLR_N', 92, 84, 90)
    ctx.port('BERR', 108, 75, 180); ctx.port('TO', 54, 90, 90)
    # ---- E: clocks
    sh.frame(8 * U, 98 * U, 66 * U, 114 * U, 'E. Bus clocks 16 MHz: BCK, _BCK, HBCKC')
    ctx.put('X1', 16, 106)
    ctx.gate('U18', 'A', 28, 106); ctx.gate('U18', 'B', 46, 103); ctx.gate('U18', 'C', 46, 109)
    ctx.port('BCK_I', 60, 103, 180); ctx.port('HBCKC_I', 60, 109, 180); ctx.port('BCK_N_I', 36, 112, 0)
    # ---- F: address latch enable, bus enable
    sh.frame(68 * U, 98 * U, 118 * U, 114 * U, 'F. ALE = CS0 & ADV,  BUSEN_N')
    ctx.gate('U16', 'C', 88, 104); ctx.gate('U16', 'D', 88, 110)
    ctx.port('G_ADV_N', 72, 103, 0); ctx.port('G_CS0_N', 72, 105, 0); ctx.port('BUSEN', 72, 110, 0)
    ctx.port('ALE', 100, 104, 180); ctx.port('BUSEN_N', 100, 110, 180)
    # ---- power units, decoupling, unused gates
    sh.frame(120 * U, 8 * U, 162 * U, 46 * U, 'Supply pins, decoupling, unused gate')
    xs = 124
    for ref, u in (('U15', 5), ('U16', 5), ('U17', 5), ('U18', 7), ('U13', 3)):
        ctx.put(ref, xs, 19, unit=u); xs += 7
    for i, cr in enumerate(ctx.cap_refs('glue')):
        ctx.put(cr, 125 + (i % 6) * 6, 33 + (i // 6) * 8)
    ctx.gate('U15', 'D', 157, 41)
    # ---- G: wait-state lines for the 9374/9314 main boards (rev C; rev D: U26 delay select)
    sh.frame(120 * U, 48 * U, 162 * U, 98 * U, 'G. _BWT1..4: 1/2/3 BCK after _BAS or off (CTRL 14/15)')
    ctx.put('U26', 131, 62)                           # 74AC153: SEQ1..3 (U11, frame A) by local labels, 1I3 = GND
    cx, cy = 143, 81                                  # 74AC175, wired like U11: Q0 -> D1 -> Q1 -> D2 -> Q2 -> D3
    P24 = ctx.put('U24', cx, cy)
    ctx.wire('BWT_D', [(136, 55), (137, 55), (137, cy - 4), (cx - 5, cy - 4)])
    for n, (qy, dy, xo, lo) in (('BWT_Q0', (-4, -2, 6, 15)), ('BWT_Q1', (-2, 0, 4, 13)), ('BWT_Q2', (0, 2, 2, 11))):
        ctx.wire(n, [(cx + 5, cy + qy), (cx + 5 + xo, cy + qy), (cx + 5 + xo, cy + lo), (cx - 5 - xo, cy + lo),
                     (cx - 5 - xo, cy + dy), (cx - 5, cy + dy)])
    sh.name_nets(['BWT_D', 'BWT_Q0', 'BWT_Q1', 'BWT_Q2'])
    ctx.port('BCK_I', 124, cy + 4, 0); ctx.port('REQ_AS', 124, cy + 8, 0)
    for i in range(4): ctx.port(f'T_BWT{i + 1}_N', 158, cy - 4 + 3 * i, 180)
    return ['X_OEWE', 'REQ', 'REQ_AS', 'BCK_I', 'BDS_I', 'BUD_I', 'BLD_I', 'BAS_I',
            'G_OE_N', 'G_WE_N', 'G_CS0_N', 'SER_N', 'G_BE0_N', 'G_BE1_N', 'WE_I', 'CS0_I', 'BR_W_I',
            'NO_DSACK', 'NOT_ACKED', 'BUSY', 'BP_DSACK0_N', 'BP_DSACK1_N', 'TO_N', 'REQ_N', 'TO', 'BERR', 'BERR_CLR_N',
            'OSC16', 'BCK_N_I', 'HBCKC_I', 'G_ADV_N', 'ALE', 'BUSEN', 'BUSEN_N', 'BA0F', 'BA0_I',
            'T_BWT1_N', 'T_BWT2_N', 'T_BWT3_N', 'T_BWT4_N']

def _ref_of(a, b):
    for p in C.parts:
        if p['ref'].startswith('R') and p['value'] == '10k' and set(p['pins'].values()) == {a, b}:
            return int(p['ref'][1:])
    raise KeyError((a, b))

def bus_block(ctx, P, nums, bus_x):
    ctx.sh.bus_pins(P, nums, bus_x * U)

def sheet_addrdata(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 62 * U, 66 * U, 'Address latch: BA1..BA16 <- AD0..AD15 while ALE (CS0 & ADV)')
    sh.frame(64 * U, 6 * U, 118 * U, 66 * U, 'Data: BD <-> AD, 68k byte lanes (even byte BD15..8 = AD7..0)')
    sh.bus('G_AD[0..15]', [(22 * U, 13 * U), (22 * U, 58 * U)], label_at=(22 * U, 13 * U))
    sh.bus('BP_BA[0..31]', [(56 * U, 13 * U), (56 * U, 58 * U)], label_at=(56 * U, 13 * U))
    for ref, y in (('U1', 22), ('U2', 50)):
        P = ctx.put(ref, 40, y)
        bus_block(ctx, P, [str(n) for n in range(2, 10)], 22)
        bus_block(ctx, P, [str(n) for n in range(12, 20)], 56)
    ctx.port('ALE', 31, 38, 0); ctx.port('BUSEN_N', 31, 40, 0)
    sh.bus('G_AD[0..15]', [(72 * U, 13 * U), (72 * U, 58 * U)], label_at=(72 * U, 13 * U))
    sh.bus('BP_BD[0..15]', [(106 * U, 13 * U), (106 * U, 58 * U)], label_at=(106 * U, 13 * U))
    for ref, y in (('U7', 22), ('U8', 50)):
        P = ctx.put(ref, 90, y)
        bus_block(ctx, P, [str(n) for n in range(2, 10)], 72)
        bus_block(ctx, P, [str(n) for n in range(11, 19)], 106)
    ctx.port('G_OE_N', 81, 38, 0); ctx.port('G_CS0_N', 81, 40, 0)
    for i, c in enumerate(('C1', 'C2', 'C7', 'C8')): ctx.put(c, 12 + i * 5, 76)
    return ['ALE', 'BUSEN_N', 'G_OE_N', 'G_CS0_N']

def sheet_registers(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 34 * U, 58 * U, 'CS5 decode (RS = gpmc_a1)')
    sh.frame(36 * U, 6 * U, 80 * U, 66 * U, 'PAGE: BA17..BA31 (CS5 write, RS 0)')
    sh.frame(82 * U, 6 * U, 130 * U, 96 * U, 'CTRL (CS5 write, RS 1) and STATUS (CS5 read, RS 0)')
    ctx.gate('U14', 'A', 24, 24); ctx.gate('U14', 'B', 24, 44)
    ctx.port('G_WE_N', 12, 22, 0); ctx.port('G_RS', 12, 30, 0); ctx.port('G_CS5_N', 12, 34, 0)
    ctx.port('G_OE_N', 12, 48, 0)
    sh.bus('G_AD[0..15]', [(40 * U, 13 * U), (40 * U, 58 * U)], label_at=(40 * U, 13 * U))
    sh.bus('BP_BA[0..31]', [(70 * U, 13 * U), (70 * U, 58 * U)], label_at=(70 * U, 13 * U))
    for ref, y in (('U3', 22), ('U4', 50)):
        P = ctx.put(ref, 58, y)
        bus_block(ctx, P, [str(n) for n in range(2, 10)], 40)
        bus_block(ctx, P, [str(n) for n in range(12, 20) if PART[ref]['pins'][str(n)].startswith('BP_BA')], 70)
    ctx.port('BUSEN_N', 49, 38, 0)
    sh.bus('G_AD[0..15]', [(88 * U, 13 * U), (88 * U, 86 * U)], label_at=(88 * U, 13 * U))
    for ref, y in (('U5', 22), ('U6', 50)):
        P = ctx.put(ref, 106, y)
        bus_block(ctx, P, [str(n) for n in range(2, 10)], 88)
    ctx.port('BUSEN_N', 97, 38, 0)
    P = ctx.put('U9', 106, 80)
    bus_block(ctx, P, [str(n) for n in range(2, 10)], 88)
    for i, c in enumerate(('C3', 'C4', 'C5', 'C6', 'C13', 'C21')): ctx.put(c, 12 + i * 5, 76)
    ctx.put('U14', 12 + 6 * 5 + 2, 76, unit=3)
    ctx.put('R17', 122, 64); ctx.put('R18', 127, 64)       # rev D: BWTS0/1 low while U6 is off (BUSEN = 0)
    return ['WR_PAGE_N', 'WR_CTRL_N', 'RD_STAT_N', 'G_WE_N', 'G_RS', 'G_CS5_N', 'G_OE_N', 'BUSEN_N']

def sheet_backplane(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 112 * U, 96 * U, 'J1 = acquisition board J6500, DIN 41612 C96 (rows a/b/c)')
    for k, x in enumerate((14, 50, 86)):
        P = ctx.put('J1', x, 48, unit=k + 1)
        for num in P.pins():
            if P.net(num) and P.net(num) not in POWER: ctx.lbl(P, num, 'global')
    sh.frame(114 * U, 6 * U, 162 * U, 36 * U, 'Strobes, BR_W, BA0, clocks to the backplane (33R series)')
    ctx.put('U10', 128, 22)
    ctx.put('RN1', 142, 19, rot=270); ctx.put('RN2', 142, 29, rot=270)
    ctx.put('R15', 154, 31, rot=90)                  # HBCKC: LC584 only (9314 B31 = VCT)
    ctx.put('R16', 154, 25, rot=90)                  # rev D: PP1 -> C21 (_CCPU on the 9374/9314)
    ctx.put('C9', 117, 30)
    sh.frame(114 * U, 38 * U, 162 * U, 96 * U, '5 V pull-ups, _BWT1..4 series (RN7), _DSACK 1k pull-ups (RN8)')
    for k, (ref, x, y) in enumerate((('RN3', 122, 46), ('RN4', 122, 56), ('RN5', 122, 66),
                                     ('RN6', 144, 46), ('RN7', 144, 56), ('RN8', 144, 66))):
        ctx.put(ref, x, y, rot=90)
    ctx.put('R1', 124, 82); ctx.put('RN9', 144, 80, rot=270)
    return ['BUSEN_N', 'T_BAS_N', 'T_BDS_N', 'T_BUD_N', 'T_BLD_N', 'T_BR_W']

def sheet_host(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 112 * U, 70 * U, 'BeagleBone Black P8 / P9 (BBB under this board; footprint pads B = P8, C = P9)')
    ctx.put('J7', 30, 40, unit=1); ctx.put('J7', 84, 40, unit=2)
    sh.frame(114 * U, 6 * U, 162 * U, 66 * U, '5 V signals into the BBB (74LVC at 3.3 V) and GPMC idle pulls')
    ctx.put('U20', 136, 24); ctx.put('C20', 120, 30)
    for i, r in enumerate(('R3', 'R4', 'R5', 'R6', 'R7', 'R8')): ctx.put(r, 122 + i * 6, 52)
    sh.frame(6 * U, 72 * U, 112 * U, 112 * U, 'RTC (CK32K for the acquisition board), cape EEPROM, battery')
    ctx.put('J8', 14, 92); ctx.put('U22', 36, 92); ctx.put('C22', 22, 104)
    ctx.put('#FLG04', 22, 84, rot=180)
    ctx.put('R9', 52, 82); ctx.put('R10', 58, 88, rot=90); ctx.put('R11', 64, 82)
    ctx.put('U23', 86, 94); ctx.put('C23', 98, 104); ctx.put('R12', 74, 104)
    J7 = [P for P in sh.placed if P.ref == 'J7']
    for P in J7:
        for num in P.pins():
            if P.net(num) in ('I2C2_SDA', 'I2C2_SCL'): ctx.lbl(P, num, 'local')
    return ['RTC_32K', 'RTC_INT_N', 'EE_WP', 'I2C2_SDA', 'I2C2_SCL']

def sheet_frontpanel(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 110 * U, 70 * U, 'Front panel J2 (original CPU-board J2 pinout): BBB 3.3 V -> 5 V CMOS, 33R series')
    ctx.put('U21', 30, 28)
    ctx.put('RN10', 46, 26, rot=270); ctx.put('RN11', 46, 36, rot=270)
    ctx.put('J2', 90, 32); ctx.put('F2', 90, 56, rot=90); ctx.put('C24', 18, 50)
    ctx.put('#FLG05', 100, 60, rot=180)
    sh.frame(112 * U, 6 * U, 162 * U, 70 * U, 'Defaults: panel held in reset while BUSEN = 0')
    ctx.put('RN12', 124, 20, rot=90); ctx.put('RN13', 124, 34, rot=90); ctx.put('RN14', 124, 48, rot=90)
    return ['BUSEN_N', 'T_FP_SCKD_N', 'T_FP_SDWD', 'T_FP_SFPR_N', 'T_FP_CPFP_N', 'T_FP_CK4M']

FLAGS = []
for i, net in enumerate(['+5V', 'GND', '+5V_BP', 'VBAT', '+5V_FP', 'BBB_3V3']):
    FLAGS.append(dict(ref=f'#FLG0{i + 1}', value='PWR_FLAG', sym='power:PWR_FLAG', lsym=f'{PROJ}:PWR_FLAG', fp='',
                      pins={'1': net}, sheet={'VBAT': 'host', '+5V_FP': 'frontpanel'}.get(net, 'power'),
                      mpn='', dnp=False, desc=''))
PART.update({f['ref']: f for f in FLAGS})

def sheet_power(ctx):
    sh = ctx.sh
    sh.frame(6 * U, 6 * U, 110 * U, 50 * U, '+5 V from the acquisition board (J1 row 5), BBB and logic')
    ctx.put('F1', 24, 22, rot=90); ctx.put('D1', 40, 24, rot=90)
    ctx.put('C25', 52, 24); ctx.put('C26', 62, 24); ctx.put('C27', 72, 24)
    for i, f in enumerate([f for f in FLAGS if f['sheet'] == 'power']):
        ctx.put(f['ref'], 20 + i * 12, 42, rot=0 if f['pins']['1'] == 'GND' else 180)
    sh.frame(6 * U, 52 * U, 80 * U, 76 * U, 'LEDs: 5 V present (green), status = CTRL bit 13 (red)')
    ctx.put('D2', 24, 62); ctx.put('R13', 34, 62, rot=270)
    ctx.put('R14', 20, 70, rot=90); ctx.put('D3', 36, 70)
    return ['LED_PWR', 'LED_STAT']

LAYOUT = {'glue': sheet_glue, 'addrdata': sheet_addrdata, 'registers': sheet_registers, 'backplane': sheet_backplane,
          'host': sheet_host, 'frontpanel': sheet_frontpanel, 'power': sheet_power}


SHEETS = [('backplane', 'Backplane connector J6500, strobe drivers, pull-ups', 'A3'),
          ('addrdata', 'Address latches and data transceivers', 'A3'),
          ('registers', 'PAGE / CTRL / STATUS registers', 'A3'),
          ('glue', 'Intel -> Motorola glue logic', 'A3'),
          ('host', 'BeagleBone Black, input buffers, RTC, EEPROM', 'A3'),
          ('frontpanel', 'Front panel', 'A3'), ('power', 'Power, LEDs', 'A4')]

# ------------------------------------------------------------------ writer
PWR_N = [0]

def esc(s): return s.replace('"', "'")

def write_sheet(sh, syms, sheet_uuid, page, root_uuid):
    used = sorted({P.part['lsym'] for P in sh.placed} | {f'{PROJ}:PWR_{n}' for n, _, _ in sh.power})
    used = [u for u in used]
    o = [f'(kicad_sch (version 20250114) (generator "lc584gpmc_gen") (generator_version "10.0")',
         f'  (uuid "{sheet_uuid}")', f'  (paper "{sh.paper}")',
         f'  (title_block (title "{esc(sh.title)}") (date "2026-11-26") (rev "D") (company "LeCroy LC584 / 9374 / 9314 rejuvenation - BBB GPMC board")'
         f' (comment 1 "docs/12_gpmc_board.md"))',
         '  (lib_symbols']
    for lid in used: o.append('    ' + syms[lid].text.replace('\n', '\n    '))
    o.append('  )')
    path = f'/{root_uuid}/{sheet_uuid}'
    for P in sh.placed:
        p = P.part; ref = p['ref']
        rx, ry, rj = sh.ref_xy(P); vx, vy, vj = sh.val_xy(P)
        props = [('Reference', ref, rx, ry, ref.startswith('#'), rj), ('Value', p['value'], vx, vy, P.hide_value, vj),
                 ('Footprint', p['fp'], P.x, P.y, True, ''), ('Datasheet', '', P.x, P.y, True, ''),
                 ('MPN', p.get('mpn', ''), P.x, P.y, True, ''), ('Digikey', p.get('dk', ''), P.x, P.y, True, ''),
                 ('Description', p.get('desc', ''), P.x, P.y, True, '')]
        inbom = 'no' if ref.startswith('#') else 'yes'
        o.append(f'  (symbol (lib_id "{p["lsym"]}") (at {P.x} {P.y} {P.rot}) (unit {P.unit}) (exclude_from_sim no)'
                 f' (in_bom {inbom}) (on_board yes) (dnp {"yes" if p.get("dnp") else "no"}) (uuid "{uid(ref, P.unit)}")')
        for name, val, x, y, hide, just in props:
            j = f' (justify {just})' if just else ''
            o.append(f'    (property "{name}" "{esc(val)}" (at {x} {y} {90 if P.rot in (90, 270) else 0}) (effects (font (size 1.27 1.27)){j}){" (hide yes)" if hide else ""})')
        for pn in P.pins():
            o.append(f'    (pin "{pn}" (uuid "{uid(ref, "pin", pn)}"))')
        o.append(f'    (instances (project "{PROJ}" (path "{path}" (reference "{ref}") (unit {P.unit}))))')
        o.append('  )')
    for net, n, d in sh.power:
        x, y = mm(n)
        PWR_N[0] += 1; ref = f'#PWR{PWR_N[0]:03d}'
        rot = (d - (270 if net == 'GND' else 90)) % 360
        dx, dy = STEP[d]
        if d == 90: vx, vy, just = x, y - 3.81, ''
        elif d == 270: vx, vy, just = x, y + 4.5, ''
        else: vx, vy, just = x + dx * 3.6, y, ' (justify left)' if d == 0 else ' (justify right)'
        hide = ' (hide yes)' if net == 'GND' else ''
        o.append(f'  (symbol (lib_id "{syms[PROJ + ":PWR_" + net].lib_id}") (at {x} {y} {rot}) (unit 1) (exclude_from_sim no) (in_bom no)'
                 f' (on_board yes) (dnp no) (uuid "{uid(sh.key, "pwr", n, net)}")')
        o.append(f'    (property "Reference" "{ref}" (at {x} {y} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
        o.append(f'    (property "Value" "{net}" (at {vx} {vy} {90 if rot in (90, 270) else 0}) (effects (font (size 1.27 1.27)){just}){hide})')
        o.append(f'    (property "Footprint" "" (at {x} {y} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
        o.append(f'    (pin "1" (uuid "{uid(sh.key, "pwrpin", n, net)}"))')
        o.append(f'    (instances (project "{PROJ}" (path "{path}" (reference "{ref}") (unit 1))))')
        o.append('  )')
    for net, a, b in sh.segments():
        (x0, y0), (x1, y1) = mm(a), mm(b)
        o.append(f'  (wire (pts (xy {x0} {y0}) (xy {x1} {y1})) (stroke (width 0) (type default)) (uuid "{uid(sh.key, "w", a, b)}"))')
    for n in sh.junction_nodes():
        x, y = mm(n)
        o.append(f'  (junction (at {x} {y}) (diameter 0) (color 0 0 0 0) (uuid "{uid(sh.key, "j", n)}"))')
    for n in sh.ncs:
        x, y = mm(n)
        o.append(f'  (no_connect (at {x} {y}) (uuid "{uid(sh.key, "nc", n)}"))')
    for pts in sh.buses:
        xy = ' '.join(f'(xy {x} {y})' for x, y in pts)
        o.append(f'  (bus (pts {xy}) (stroke (width 0) (type default)) (uuid "{uid(sh.key, "bus", pts)}"))')
    for n, (dx, dy) in sh.entries:
        x, y = mm(n)
        o.append(f'  (bus_entry (at {x} {y}) (size {dx * G} {dy * G}) (stroke (width 0) (type default)) (uuid "{uid(sh.key, "be", n)}"))')
    for kind, net, n, d, shape in sh.labels:
        x, y = mm(n)
        if kind in ('local', 'buslocal'):
            just = {0: 'left bottom', 90: 'left bottom', 180: 'right bottom', 270: 'right bottom'}[d]
            o.append(f'  (label "{esc(net)}" (at {x} {y} {d}) (effects (font (size 1.27 1.27)) (justify {just}))'
                     f' (uuid "{uid(sh.key, "l", n, net)}"))')
        else:
            just = {0: 'left', 90: 'left', 180: 'right', 270: 'right'}[d]
            o.append(f'  (global_label "{esc(net)}" (shape {shape}) (at {x} {y} {d}) (fields_autoplaced yes)'
                     f' (effects (font (size 1.27 1.27)) (justify {just})) (uuid "{uid(sh.key, "g", n, net)}")'
                     f' (property "Intersheetrefs" "${{INTERSHEET_REFS}}" (at {x} {y} 0) (effects (font (size 1.27 1.27)) (hide yes))))')
    for (x0, y0, x1, y1) in sh.notes:
        o.append(f'  (rectangle (start {x0} {y0}) (end {x1} {y1}) (stroke (width 0.2) (type dash) (color 120 120 120 1))'
                 f' (fill (type none)) (uuid "{uid(sh.key, "rect", x0, y0)}"))')
    for s, x, y, size, bold in sh.texts:
        o.append(f'  (text "{esc(s)}" (exclude_from_sim no) (at {x} {y} 0) (effects (font (size {size} {size}){" (bold yes)" if bold else ""})'
                 f' (justify left bottom)) (uuid "{uid(sh.key, "t", s, x, y)}"))')
    o.append(f'  (sheet_instances (path "/" (page "{page}")))')
    o.append(')')
    open(os.path.join(HERE, f'{sh.key}.kicad_sch'), 'w').write('\n'.join(o))

# ------------------------------------------------------------------ connectivity check of the drawing
def check(sheets):
    parent = {}
    def f(a):
        while parent.setdefault(a, a) != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    def un(a, b): parent[f(a)] = f(b)
    errors = []
    pin_net = {}
    for sh in sheets:
        k = sh.key
        segs = sh.segments()
        ends = {}
        for net, a, b in segs:
            for q in (a, b): ends.setdefault(q, []).append(net)
            un((k, 'pt', a), (k, 'pt', b))
        items = {}
        for n, (ref, num, net) in sh.pinpos.items():
            items.setdefault(n, []).append(('pin', ref, num)); pin_net[(ref, num)] = net
        for kind, net, n, d, shape in sh.labels:
            nm = ('L', k, net) if kind == 'local' else ('G', net)
            if kind == 'busglobal': continue
            items.setdefault(n, []).append(('name', nm))
        for net, n, d in sh.power: items.setdefault(n, []).append(('name', ('G', net)))
        for n, its in items.items():
            for it in its:
                un((k, 'pt', n), it)
        # nothing may sit inside a wire
        allpts = set(items) | set(ends)
        for net, a, b in segs:
            if a[0] == b[0]:
                inner = [(a[0], y) for y in range(min(a[1], b[1]) + 1, max(a[1], b[1]))]
            else:
                inner = [(x, a[1]) for x in range(min(a[0], b[0]) + 1, max(a[0], b[0]))]
            for q in inner:
                if q in allpts: errors.append(f'{k}: point {mm(q)} inside wire of {net}')
        # pins of different nets at one point
    groups = {}
    for (ref, num), net in pin_net.items():
        groups.setdefault(f(('pin', ref, num)), set()).add(net)
    for g, nets in groups.items():
        if len(nets) > 1: errors.append(f'short: {sorted(nets)}')
    for net, members in NETS.items():
        roots = {f(('pin',) + tuple(m.split('.', 1))) for m in members}
        if len(roots) > 1: errors.append(f'open: {net} in {len(roots)} pieces')
    return errors

# ------------------------------------------------------------------ main
def main(only=None):
    syms = gen_symbols()
    lib = ['(kicad_symbol_lib (version 20250114) (generator "lc584gpmc_gen")']
    for lid, s in syms.items():
        lib.append(s.text.replace(f'(symbol "{s.lib_id}"', f'(symbol "{s.lib_id.split(":")[1]}"', 1))
    lib.append(')')
    os.makedirs(os.path.join(HERE, 'lib'), exist_ok=True)
    open(os.path.join(HERE, 'lib', PROJ + '.kicad_sym'), 'w').write('\n'.join(lib))
    root_uuid = uid('root')
    sheets = []
    for si, (key, title, paper) in enumerate(SHEETS):
        sh = Sheet(key, f'BBB GPMC board rev D - {title}', paper, PAPER[paper])
        ctx = Ctx(sh, syms)
        route = LAYOUT[key](ctx) if key in LAYOUT else auto_layout(ctx)
        sh.build(POWER, scope_fn(key), shape_fn(key, syms), route)
        missing = [p['ref'] for p in C.parts if p['sheet'] == key and
                   {P.unit for P in sh.placed if P.ref == p['ref']} != set(syms[p['lsym']].units)]
        if missing: print(f'{key}: units not placed: {missing}')
        if sh.failed: print(f'{key}: not routed, labels used: {sh.failed}')
        sheets.append(sh)
    errors = check(sheets)
    print('drawing check:', 'OK' if not errors else f'{len(errors)} errors')
    for e in errors[:40]: print('  ', e)
    for si, sh in enumerate(sheets):
        write_sheet(sh, syms, uid('sheet', sh.key), si + 2, root_uuid)
    write_root(sheets, root_uuid)

def auto_layout(ctx):
    """temporary: plain grid of parts (labels on every pin)"""
    key = ctx.sh.key
    refs = [p['ref'] for p in C.parts if p['sheet'] == key]
    x, y, rowh = 12, 14, 0
    for r in refs:
        s = ctx.syms[PART[r]['lsym']]
        for u in sorted(s.units):
            x0, y0, x1, y1 = s.units[u]['bbox']
            w = (x1 - x0) / U + 22; h = (y1 - y0) / U + 8
            if x + w > ctx.sh.W / U - 10: x = 12; y += rowh; rowh = 0
            ctx.put(r, round(x - x0 / U + 9), round(y + y1 / U + 2), unit=u)
            x += w; rowh = max(rowh, h)
    return []

def write_root(sheets, root_uuid):
    o = [f'(kicad_sch (version 20250114) (generator "lc584gpmc_gen") (generator_version "10.0")', f'  (uuid "{root_uuid}")',
         '  (paper "A4")', '  (title_block (title "LC584 replacement CPU board rev D - BBB GPMC + 74-series logic")'
         ' (date "2026-11-26") (rev "D") (company "LeCroy LC584 rejuvenation") (comment 1 "docs/12_gpmc_board.md"))',
         '  (lib_symbols)']
    for i, sh in enumerate(sheets):
        x = 25.4 + (i % 3) * 88.9; y = 30.48 + (i // 3) * 40.64
        su = uid('sheet', sh.key)
        o.append(f'  (sheet (at {x} {y}) (size 76.2 25.4) (fields_autoplaced yes) (stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0.0000))'
                 f' (uuid "{su}")'
                 f' (property "Sheetname" "{esc(sh.title.split(" - ", 1)[1])}" (at {x} {y - 0.7} 0) (effects (font (size 1.27 1.27)) (justify left bottom)))'
                 f' (property "Sheetfile" "{sh.key}.kicad_sch" (at {x} {y + 26} 0) (effects (font (size 1.27 1.27)) (justify left top)))'
                 f' (instances (project "{PROJ}" (path "/{root_uuid}" (page "{i + 2}")))))')
    notes = ['rev D. Mates acquisition-board J6500 (DIN 41612 C96, rows a/b/c) like the original CPU board. No CPLD/FPGA.',
             'BBB GPMC CS0: 16-bit AD-mux async, 128 KB window; U1/U2 HCT573 latch BA1-16 on ADV; U3/U4 PAGE register = BA17-31.',
             'CS5 (P9_13) registers, RS = gpmc_a1 (P9_23): PAGE (wr RS0), CTRL U5/U6 (wr RS1), STATUS U9 (rd RS0).',
             'U11 HC175 makes _BAS/_BDS from REQ = CS0 & (OE|WE) on BCK edges; _DSACK -> WAIT0 (U19, U20); U12 4040 = 4 us timeout -> BERR.',
             'U24 AC175 drives _BWT1..4 in BCK steps; U26 AC153 starts them 1, 2 or 3 BCK after _BAS, or never (CTRL bits 14/15).',
             'R16 links PP1 to J1 C21 (_CCPU on the 9374/9314); R15 HBCKC to J1 B31 for the LC584 only.',
             'All BBB inputs from 74LVC at BBB 3.3 V. BUSEN (P9_15) enables every backplane driver. BBB footprint pads B = P8, C = P9.']
    for i, n in enumerate(notes):
        o.append(f'  (text "{n}" (exclude_from_sim no) (at 25.4 {150 + i * 5} 0) (effects (font (size 1.5 1.5)) (justify left)) (uuid "{uid("note", i)}"))')
    o.append('  (sheet_instances (path "/" (page "1")))')
    o.append(')')
    open(os.path.join(HERE, f'{PROJ}.kicad_sch'), 'w').write('\n'.join(o))

def set_erc_rules():
    """bus-member local labels share names with global labels on purpose (the bus's global label carries them)"""
    import json
    pro = os.path.join(HERE, 'lc584gpmc.kicad_pro')
    p = json.load(open(pro))
    p.setdefault('erc', {}).setdefault('rule_severities', {})['same_local_global_label'] = 'ignore'
    json.dump(p, open(pro, 'w'), indent=2)

if __name__ == '__main__':
    main()
    set_erc_rules()
