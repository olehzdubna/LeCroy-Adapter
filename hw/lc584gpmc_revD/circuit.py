"""LC584 / 9374 / 9314 replacement CPU board rev D: BeagleBone Black GPMC + discrete 74-series logic (no CPLD/FPGA).
Single source of truth for the schematic and BOM.  Spec: docs/12_gpmc_board.md.  J6500 pinout: docs/06 §1
and 9314 manual p. 229 (9300-1-2 processor card sheet 7/7).  9615 receiver audit: docs/hw_notes.md §3.

Architecture (same idea as the old breadboard: address latches + registers + bus transceivers)
  * GPMC CS0 (16-bit, address/data multiplexed, asynchronous) = 128 KB backplane window.
    ADV latches A[16:1] from AD[15:0] into U1/U2 74AHCT573 -> BA1..BA16.  BA0 = BE0n | BA0F (CTRL bit 7:
    odd-address registers of 8-bit ports, which sit on BD15..8, are reached by an even access with BA0F set).
  * GPMC CS5 (P9_13) = local registers, selected by gpmc_a1 (P9_23, = A16 of the word address):
      write RS=0  PAGE   U3/U4 74AHCT574 -> BA17..BA31
      write RS=1  CTRL   U5 (backplane: serial lines, PP1/PP2, _RESET) + U6 (SER_N, BERR clear, front panel, LED)
      read  RS=0  STATUS U9 74LVC245 <- SDRA, _ITMB, _INT4, _FAST, LINE, _FIN, BERR, panel BOOT
  * Intel -> Motorola: REQ = CS0 & (OE | WE).  U11 74HC175 clocked by BCK delays it: _BAS after 2 BCK,
    _BDS after 3 BCK, so BR_W/address/data are set up >= 1 BCK (62 ns) before the strobes.
    _BUD/_BLD = _BDS gated with BE0n/BE1n.  BR_W is held by a flip-flop until CS0 ends (R/W hold).
    U24 74HC175 continues the chain: _BWT1..4 = 4 successive BCK steps (the 9374/9314 main boards make _DSACK
    from _BWT1/_BWT2, as the original INTIME GAL drove them).  Rev C, docs/14.  Rev D: U26 74AC153 picks U24's
    input from U11, so _BWT1 comes 1, 2 or 3 BCK after _BAS, or never (CTRL bits 14/15, docs/12).
  * _DSACK0/_DSACK1 -> GPMC WAIT0 (BUSY, active high).  U12 74HC4040 counts BCK during a cycle and ends it
    after 64 BCK (4 us, rev D; rev C: 128 BCK) with a sticky BERR flag (bus probe without a kernel abort).
  * SER_N = 0 (serial mode): CS0 accesses only set BA1..16 (device select for the bit-serial window) and finish
    at once without strobes; the serial pulses come from CTRL bits, so all bus traffic stays in GPMC order.
  * 5 V side is 74AHCT (TTL inputs accept 3.3 V, outputs give full 5 V for the 74HC4351/74HC125 receivers).
    Everything that drives a BBB pin is 74LVC powered from the BBB 3.3 V (5 V tolerant inputs, no back-power).
  * BUSEN (P9_15, pulled down) enables all backplane drivers; until then _RESET is held low by a pull-down.

Net naming: G_* = BBB GPMC pins   BP_* = backplane at J1 (5 V)   T_* = before a series resistor
            FP_* = front-panel connector side   BBB_* = other BBB pins.
"""
import os, json
from chips import CHIPS, CHANNELS, pin

HERE = os.path.dirname(os.path.abspath(__file__))
LIB = 'lc584gpmc'
# channel swaps chosen by the PCB layout (gen_pcb.py): ref -> perm, logical channel k sits on physical channel perm[k]
_SW = os.path.join(HERE, 'swaps.json')
SWAPS = json.load(open(_SW)) if os.path.exists(_SW) else {}
parts = []
_count = {}

def _ref(prefix):
    _count[prefix] = _count.get(prefix, 0) + 1
    return f'{prefix}{_count[prefix]}'

def part(prefix, value, sym, fp, pins, sheet, mpn='', dnp=False, desc='', ref=None, dk=''):
    if ref:
        n = int(ref[len(prefix):]); _count[prefix] = max(_count.get(prefix, 0), n)
    p = dict(ref=ref or _ref(prefix), value=value, sym=sym, fp=fp, pins=pins, sheet=sheet,
             mpn=mpn, dnp=dnp, desc=desc, dk=dk)
    parts.append(p); return p

MPN = {   # Digi-Key check: see bom.csv / docs/12 §8
    '100nF': ('Yageo CC0603KRX7R9BB104', '311-1344-1-ND'),
    '10uF': ('Murata GRM21BR61E106KA73L', '490-5523-1-ND'),          # MA73K: 0 at Digi-Key 2026-11-27
    '100uF': ('KEMET T520V107M010ATE050', '399-4071-1-ND'),
    'RA33': ('Bourns CAY16-330J4LF', 'CAY16-330J4LFCT-ND'),
    'RA10k': ('Bourns CAY16-103J4LF', 'CAY16-103J4LFCT-ND'),
    'RA1k': ('Bourns CAY16-102J4LF', 'CAY16-102J4LFCT-ND'),   # Digi-Key MX 2026-10-25: active, 148k in stock
}
R_MPN = {'10k': ('Panasonic ERJ-3EKF1002V', 'P10.0KHCT-ND'), '4.7k': ('Panasonic ERJ-3EKF4701V', 'P4.70KHCT-ND'),
         '1k': ('Panasonic ERJ-3EKF1001V', 'P1.00KHCT-ND'), '33R': ('Panasonic ERJ-3EKF33R0V', 'P33.0HCT-ND'),
         '100R': ('Panasonic ERJ-3EKF1000V', 'P100HCT-ND'), '0R': ('Panasonic ERJ-3GEY0R00V', 'P0.0GCT-ND')}

def R(v, a, b, sheet, dnp=False, desc='', ref=None):
    m, dk = R_MPN[v]
    return part('R', v, 'Device:R', 'Resistor_SMD:R_0603_1608Metric', {'1': a, '2': b}, sheet, mpn=m, dk=dk, dnp=dnp,
                desc=desc, ref=ref)

def C(v, net, sheet, b='GND'):
    fp = {'100nF': 'Capacitor_SMD:C_0603_1608Metric', '10uF': 'Capacitor_SMD:C_0805_2012Metric',
          '100uF': 'Capacitor_Tantalum_SMD:CP_EIA-7343-20_Kemet-V'}[v]
    m, dk = MPN[v]
    return part('C', v, 'Device:C_Polarized' if v == '100uF' else 'Device:C', fp, {'1': net, '2': b}, sheet, mpn=m, dk=dk)

def RPACK(kind, value, pairs, sheet, desc='', ref=None):
    """4-resistor array; pairs = [(a, b)] up to 4 (R1: pins 1-8, R2: 2-7, R3: 3-6, R4: 4-5)."""
    pins = {}
    for i, (a, b) in enumerate(pairs):
        pins[str(1 + i)] = a; pins[str(8 - i)] = b
    m, dk = MPN[kind]
    return part('RN', value, 'Device:R_Pack04', 'Resistor_SMD:R_Array_Convex_4x0603', pins, sheet, mpn=m, dk=dk, desc=desc,
                ref=ref)

def chunks(lst, n=4): return [lst[i:i + n] for i in range(0, len(lst), n)]

# 74-series MPNs: Digi-Key (digikey.com.mx) check 2026-10-24, all TI, TSSOP (PW) unless noted, cut-tape numbers.
# 5 V side: AHCT (TTL inputs take the BBB's 3.3 V, full 5 V CMOS outputs).  U11/U12 are HC: every input of
# theirs comes from 5 V logic.  3.3 V side: LVC (5 V tolerant inputs).  Digi-Key 2026-11-27: SN74AHCT574PWR and
# SN74AHCT541PWR 0 (restock 2027) -> Toshiba 74VHCT574AFT (VHCT = AHCT) and Nexperia 74AHCT541PW-Q100J; the LVC245A
# tube is 0 again and the PWR reel is stocked, the LVC244A tube is stocked (118) and its reel is 0.
LOGIC_MPN = {
    '74AHCT573': ('TI SN74AHCT573PWR', '296-1121-1-ND'), '74AHCT574': ('Toshiba 74VHCT574AFT', '74VHCT574AFTCT-ND'),
    '74AHCT541': ('Nexperia 74AHCT541PW-Q100J', '1727-74AHCT541PW-Q100JCT-ND'), '74LVC245A': ('TI SN74LVC245APWR', '296-1233-1-ND'),
    '74LVC244A': ('TI SN74LVC244APW', '296-26609-5-ND'), '74HC175': ('TI SN74HC175PWR', '296-8258-1-ND'),
    '74HC4040': ('TI SN74HC4040PWR', '296-8325-1-ND'), '74AHCT74': ('TI SN74AHCT74PWR', '296-4773-1-ND'),
    '74AHCT139': ('TI SN74AHCT139PWR', '296-4671-1-ND'), '74AHCT08': ('TI SN74AHCT08PWR', '296-1107-1-ND'),
    '74AHCT32': ('TI SN74AHCT32PWR', '296-1119-1-ND'), '74AHCT02': ('TI SN74AHCT02PWR', '296-4639-1-ND'),
    '74AHCT04': ('TI SN74AHCT04PWR', '296-1106-1-ND'), '74LVC1G11': ('TI SN74LVC1G11DBVR', '296-16810-1-ND'),
    '74AC153': ('TI CD74AC153PWR', '296-CD74AC153PWRCT-ND'),   # Digi-Key MX 2026-11-26: active, 2,986 in stock
    '74AC175': ('TI CD74AC175M96', '296-31543-1-ND'),          # SOIC-16; Digi-Key MX 2026-11-26: active, 1,745 in stock
}

def ic(chip, conns, sheet, vcc='+5V', ref=None, desc='', mpn=None, dk=None):
    """Place a chip from chips.CHIPS, connecting by pin name.  Unlisted inputs are tied to GND (unused gates),
    unlisted outputs are left open; VCC/GND pins go to the rails.  One 100 nF per chip."""
    d = CHIPS[chip]; pins = {}
    for num, name, t in d['left'] + d['right']:
        if name in conns: pins[num] = conns[name]
        elif name in ('VCC', 'VDD'): pins[num] = vcc
        elif name in ('GND', 'VSS'): pins[num] = 'GND'
        elif t == 'input': pins[num] = 'GND'
        else: pins[num] = ''
    for name in conns: pin(chip, name)                      # typo check
    m, k = LOGIC_MPN.get(chip, ('', ''))
    p = part('U', chip, f'{LIB}:{chip}', d['fp'], pins, sheet, mpn=mpn or m, dk=dk or k, desc=desc, ref=ref)
    if p['ref'] in SWAPS:
        ch = CHANNELS[chip]; perm = SWAPS[p['ref']]; new = dict(p['pins'])
        for k, (a, y) in enumerate(ch):
            new[ch[perm[k]][0]], new[ch[perm[k]][1]] = pins[a], pins[y]
        p['pins'] = new
    C('100nF', vcc, sheet)
    return p

# ================================================================================ J6500 pinout
J6500 = {   # column -> (row C, row B, row A)  (docs/06 §1; 9314 manual p. 229 has the same rows a/b/c)
    6: ('STRA_N', 'BA16', 'BA25'), 7: ('SCKA_N', 'BA15', 'BA24'), 8: ('SDWA', 'BA14', 'BA23'),
    9: ('SDRA', 'BA13', 'BA22'), 10: ('SCBA_N', 'BA12', 'BA21'), 11: ('LINE', 'BA11', 'BA20'),
    12: ('CK32K', 'BA10', 'BA19'), 13: ('BCK_N', 'BA9', 'BA18'), 14: ('BCK', 'BA8', 'BA17'),
    15: ('BWT4_N', 'BA7', 'BA31'), 16: ('BWT3_N', 'BA6', 'PP2'), 17: ('BWT2_N', 'BA5', 'DBB_N'),
    18: ('BWT1_N', 'BA4', 'TA_N'), 19: ('BA26', 'BA3', 'BA27'), 20: ('BA28', 'BA2', 'BA29'),
    21: ('PP1', 'BA1', 'BA30'), 22: ('BDS_N', 'BLD_N', 'RESET_N'), 23: ('BAS_N', 'BUD_N', 'BR_W'),
    24: ('BD1', 'DSACK1_N', 'BD0'), 25: ('BD3', 'DSACK0_N', 'BD2'), 26: ('BD5', 'BA0', 'BD4'),
    27: ('BD7', 'INT4_N', 'BD6'), 28: ('BD9', 'ITMB_N', 'BD8'), 29: ('BD11', 'FAST_N', 'BD10'),
    30: ('BD13', 'FIN_N', 'BD12'), 31: ('BD15', 'HBCKC', 'BD14'), 32: ('CPU_N', 'GND', 'GND'),
}
J1PIN = {}
for col, (c, b, a) in J6500.items():
    for row, s in (('c', c), ('b', b), ('a', a)):
        if s != 'GND': J1PIN[s] = f'{row}{col}'

# ================================================================================ backplane sheet
S = 'backplane'
j1 = {pad: ('' if s == 'CPU_N' else 'BP_' + s) for s, pad in J1PIN.items()}      # _CPU: grounded on the acq side
for row in 'abc':
    j1[f'{row}1'] = 'GND'; j1[f'{row}5'] = '+5V_BP'          # rows 2-4 (+-15 V, VEE) not connected
j1['a32'] = 'GND'; j1['b32'] = 'GND'
part('J', 'DIN41612_C96_MALE_RA', f'{LIB}:DIN41612_C96', 'Connector_DIN:DIN41612_C_3x32_Male_Horizontal_THT', j1, S,
     mpn='Harting 09031966921', dk='1195-1155-ND', ref='J1',
     desc='mates acq-board J6500; rows a/b/c; +-15 V and VEE pins left open, c32 (_CPU) open')

# U1/U2: address latch BA1..BA16 <- AD0..AD15, transparent while ADV is low during CS0
S = 'addrdata'
for k, ref in enumerate(('U1', 'U2')):
    ic('74AHCT573', {'~{OE}': 'BUSEN_N', 'LE': 'ALE',
                    **{f'D{i}': f'G_AD{8 * k + i}' for i in range(8)},
                    **{f'Q{i}': f'BP_BA{8 * k + i + 1}' for i in range(8)}}, S, ref=ref,
       desc=f'address latch BA{8 * k + 1}..BA{8 * k + 8}')
# U3/U4: PAGE register BA17..BA31 (CS5 write, RS = 0); bit 15 spare
S = 'registers'
for k, ref in enumerate(('U3', 'U4')):
    q = {f'Q{i}': f'BP_BA{17 + 8 * k + i}' for i in range(8) if 17 + 8 * k + i <= 31}
    # U4 Q7 (PAGE bit 15) unused
    ic('74AHCT574', {'~{OE}': 'BUSEN_N', 'CP': 'WR_PAGE_N', **{f'D{i}': f'G_AD{8 * k + i}' for i in range(8)}, **q}, S,
       ref=ref, desc='PAGE register: BA17..BA31' if k == 0 else 'PAGE register (high byte)')
# U5: CTRL low byte -> backplane (CS5 write, RS = 1)
CTRL0 = ['SDWA', 'SCKA_N', 'STRA_N', 'SCBA_N', 'PP1', 'PP2', 'RESET_N', 'BA0F']
ic('74AHCT574', {'~{OE}': 'BUSEN_N', 'CP': 'WR_CTRL_N', **{f'D{i}': f'G_AD{i}' for i in range(8)},
                **{f'Q{i}': (s if s == 'BA0F' else 'T_PP1' if s == 'PP1' else 'BP_' + s) for i, s in enumerate(CTRL0) if s}},
   S, ref='U5',
   desc='CTRL[7:0]: SDWA _SCKA _STRA _SCBA PP1(9374/9314: _CCPU) PP2 _RESET BA0F')
# U6: CTRL high byte -> local (serial mode, BERR clear, front panel, LED)
CTRL1 = ['SER_N', 'BERR_CLR_N', 'FP_FPRT_N', 'FP_RESET_N', 'FP_SLED_N', 'LED_N', 'BWTS0', 'BWTS1']
ic('74AHCT574', {'~{OE}': 'BUSEN_N', 'CP': 'WR_CTRL_N', **{f'D{i}': f'G_AD{8 + i}' for i in range(8)},
                **{f'Q{i}': ('T_' + s if s.startswith('FP_') else s) for i, s in enumerate(CTRL1) if s}}, S, ref='U6',
   desc='CTRL[15:8]: SER_N BERR_CLR_N FPRT RESET SLED LED BWTS0 BWTS1')
# U7/U8: data BD <-> AD with 68k/GPMC byte-lane swap (even byte = BD15..8 = AD7..0)
for k, ref in enumerate(('U7', 'U8')):
    ic('74LVC245A', {'DIR': 'G_OE_N', '~{OE}': 'G_CS0_N',
                     **{f'A{i + 1}': f'G_AD{8 * k + i}' for i in range(8)},
                     **{f'B{i + 1}': f'BP_BD{8 * (1 - k) + i}' for i in range(8)}}, 'addrdata', vcc='BBB_3V3', ref=ref,
       desc='data, VCC = BBB 3.3 V, 5 V tolerant B side; DIR = OEn (read: B->A)')
# U10: strobes + BA0 + BR_W to the backplane
S = 'backplane'
STROBE_IN = ['BAS_I', 'BDS_I', 'BUD_I', 'BLD_I', 'BR_W_I', 'BA0_I']
STROBE_OUT = ['T_BAS_N', 'T_BDS_N', 'T_BUD_N', 'T_BLD_N', 'T_BR_W', 'BP_BA0']
ic('74AHCT541', {'~{OE1}': 'BUSEN_N', '~{OE2}': 'BUSEN_N', **{f'A{i + 1}': s for i, s in enumerate(STROBE_IN)},
                **{f'Y{i + 1}': s for i, s in enumerate(STROBE_OUT)}}, S, ref='U10', desc='bus strobes, BR_W, BA0 = BE0n | BA0F')
RPACK('RA33', '4x33R', [(f'T_{s}', f'BP_{s}') for s in ('BAS_N', 'BDS_N', 'BUD_N', 'BLD_N')], S, desc='strobe series')
RPACK('RA33', '4x33R', [('T_BR_W', 'BP_BR_W'), ('BCK_I', 'BP_BCK'), ('BCK_N_I', 'BP_BCK_N')], S,
      desc='BR_W + bus clock series (HBCKC: R15, LC584 only)')
PULLUP5 = ['BAS_N', 'BDS_N', 'BUD_N', 'BLD_N', 'BR_W', 'SCKA_N', 'STRA_N', 'SCBA_N',
           'TA_N', 'DBB_N', 'FIN_N', 'FAST_N', 'ITMB_N', 'INT4_N', 'SDRA', 'LINE']   # SDRA: acq 74HCT251 tri-states it when BA15 = 1
for k, g in enumerate(chunks(PULLUP5)):
    RPACK('RA10k', '4x10k', [('BP_' + s, '+5V') for s in g], S, desc='5 V pull-ups (inactive while BUSEN = 0)', ref=f'RN{3 + k}')
RPACK('RA33', '4x33R', [(f'T_BWT{i}_N', f'BP_BWT{i}_N') for i in range(1, 5)], S, desc='_BWT1..4 series (U24)', ref='RN7')
RPACK('RA1k', '4x1k', [('BP_DSACK0_N', '+5V'), ('BP_DSACK1_N', '+5V')], S,
      desc='_DSACK pull-ups 1k as the 9374 CPU board (fast release)', ref='RN8')
R('10k', 'BP_RESET_N', 'GND', S, desc='acq board held in reset until BUSEN and CTRL bit 6')
RPACK('RA10k', '4x10k', [('SER_N', '+5V'), ('LED_N', '+5V'), ('BERR_CLR_N', 'GND'), ('BA0F', 'GND')], S,
      desc='local CTRL bits defined while BUSEN = 0 (normal mode, LED off, BERR held clear, BA0F off)')

# ================================================================================ Intel -> Motorola glue sheet
S = 'glue'
# U11: strobe sequencer.  REQ_AS clears it asynchronously; BCK shifts a 1 through Q0..Q3.
ic('74HC175', {'CP': 'BCK_I', '~{MR}': 'REQ_AS', 'D0': '+5V', 'D1': 'SEQ0', 'D2': 'SEQ1', 'D3': 'SEQ2',
                'Q0': 'SEQ0', 'Q1': 'SEQ1', '~{Q1}': 'BAS_I', 'Q2': 'SEQ2', '~{Q2}': 'BDS_I', 'Q3': 'SEQ3'}, S,
   ref='U11', desc='_BAS = 2nd BCK edge after REQ, _BDS = 3rd')
# U12: bus timeout, 64 BCK = 4 us (Q6; rev C took Q7 = 8 us), inside the GPMC's own 5.11 us time-out
ic('74HC4040', {'~{CP}': 'BCK_I', 'MR': 'REQ_N', 'Q6': 'TO'}, S, ref='U12',
   desc='timeout: counts BCK while REQ_AS; Q6 high after 64 BCK = 4 us')
# U13: FF1 = sticky BERR, FF2 = BR_W held from WE until CS0 ends
ic('74AHCT74', {'1D': '+5V', '1CP': 'TO', '~{1SD}': '+5V', '~{1RD}': 'BERR_CLR_N', '1Q': 'BERR',
               '2D': 'GND', '2CP': 'WE_I', '~{2SD}': 'CS0_I', '~{2RD}': '+5V', '2Q': 'BR_W_I'}, S, ref='U13',
   desc='FF1 BERR (set by timeout, cleared by CTRL bit 9); FF2 BR_W: 1 while CS0 idle, 0 from WE until CS0 ends')
# U14: CS5 register decode
ic('74AHCT139', {'~{1E}': 'G_CS5_N', '1A0': 'G_RS', '1A1': 'G_WE_N', '~{1Y0}': 'WR_PAGE_N', '~{1Y1}': 'WR_CTRL_N',
                '~{2E}': 'G_OE_N', '2A0': 'G_CS5_N', '2A1': 'G_RS', '~{2Y0}': 'RD_STAT_N'}, 'registers',
   ref='U14', desc='1: CS5 & WE -> PAGE (RS 0) / CTRL (RS 1) clock at end of write; 2: CS5 & OE & RS 0 -> STATUS')
ic('74AHCT08', {'1A': 'G_OE_N', '1B': 'G_WE_N', '1Y': 'X_OEWE', '2A': 'REQ', '2B': 'SER_N', '2Y': 'REQ_AS',
               '3A': 'BP_DSACK0_N', '3B': 'BP_DSACK1_N', '3Y': 'NO_DSACK'}, S,
   ref='U15', desc='X = OEn & WEn; REQ_AS = REQ & SER_N; NO_DSACK = _DSACK0 & _DSACK1')
ic('74AHCT02', {'1A': 'X_OEWE', '1B': 'G_CS0_N', '1Y': 'REQ', '2A': 'REQ_AS', '2B': 'REQ_AS', '2Y': 'REQ_N',
               '3A': 'G_ADV_N', '3B': 'G_CS0_N', '3Y': 'ALE', '4A': 'BUSEN', '4B': 'BUSEN', '4Y': 'BUSEN_N'}, S,
   ref='U16', desc='REQ = CS0 & (OE | WE); ALE = CS0 & ADV; BUSEN_N')
ic('74AHCT32', {'1A': 'G_BE0_N', '1B': 'BDS_I', '1Y': 'BUD_I', '2A': 'BDS_I', '2B': 'G_BE1_N', '2Y': 'BLD_I',
               '3A': 'NO_DSACK', '3B': 'BAS_I', '3Y': 'NOT_ACKED', '4A': 'G_BE0_N', '4B': 'BA0F', '4Y': 'BA0_I'}, S,
   ref='U17', desc='_BUD = _BDS | BE0n (even byte = D15..8), _BLD = _BDS | BE1n; NOT_ACKED = _BAS idle | no _DSACK; BA0 = BE0n | BA0F')
ic('74AHCT04', {'1A': 'OSC16', '1Y': 'BCK_N_I', '2A': 'BCK_N_I', '2Y': 'BCK_I', '3A': 'BCK_N_I', '3Y': 'HBCKC_I',
               '4A': 'TO', '4Y': 'TO_N', '5A': 'G_WE_N', '5Y': 'WE_I', '6A': 'G_CS0_N', '6Y': 'CS0_I'}, S,
   ref='U18', desc='bus clocks, TO_N, WE, CS0')
ic('74LVC1G11', {'C': 'NOT_ACKED', 'A': 'REQ_AS', 'B': 'TO_N', 'Y': 'BUSY'}, S, ref='U19',
   desc='BUSY = cycle running & not (_BAS & _DSACK) & no timeout -> GPMC WAIT0 (active high); stale _DSACK ignored')
part('X', '16MHz', f'{LIB}:OSC_4PIN', CHIPS['OSC_4PIN']['fp'], {'1': 'BBB_3V3', '2': 'GND', '3': 'OSC16', '4': 'BBB_3V3'}, S,
     mpn='ECS ECS-3225MV-160-BN-TR3', dk='50-ECS-3225MV-160-BN-TR3CT-ND', ref='X1',
     desc='BCK/_BCK/HBCKC 16 MHz (as the original); pin 1 = OE [verify datasheet]')
C('100nF', 'BBB_3V3', S)
# U20: everything that drives a BBB input, VCC = BBB 3.3 V
ic('74LVC244A', {'~{1OE}': 'GND', '~{2OE}': 'GND',
                 '1A1': 'BUSY', '1Y1': 'G_WAIT', '1A2': 'BP_ITMB_N', '1Y2': 'BBB_ITMB_N',
                 '1A3': 'BP_INT4_N', '1Y3': 'BBB_INT4_N', '1A4': 'FP_FPCP_N', '1Y4': 'BBB_FP_FPCP_N',
                 '2A1': 'FP_SDRD', '2Y1': 'BBB_FP_SDRD', '2A2': 'BP_FAST_N', '2Y2': 'BBB_FAST_N',
                 '2A3': 'BP_SDRA', '2Y3': 'BBB_SDRA'}, 'host', vcc='BBB_3V3', ref='U20',
   desc='5 V -> BBB inputs; VCC = BBB 3.3 V so the BBB is never back-powered')
# U9: STATUS register (CS5 read, RS = 0)
STATUS = ['BP_SDRA', 'BP_ITMB_N', 'BP_INT4_N', 'BP_FAST_N', 'BP_LINE', 'BP_FIN_N', 'BERR', 'FP_BOOT_N']
ic('74LVC245A', {'DIR': 'GND', '~{OE}': 'RD_STAT_N', **{f'A{i + 1}': f'G_AD{i}' for i in range(8)},
                 **{f'B{i + 1}': s for i, s in enumerate(STATUS)}}, 'registers', vcc='BBB_3V3', ref='U9',
   desc='STATUS[7:0]: SDRA _ITMB _INT4 _FAST LINE _FIN BERR panel BOOT')
R('10k', 'TO_N', '+5V', S, desc='keeps BUSY usable if U12 is not fitted (no timeout)')

# ================================================================================ host (BBB) sheet
S = 'host'
# BeagleBone Black P8/P9 [verify against the BBB SRM].  Footprint: the user's BEAGLEBONEBLACK.kicad_mod,
# pads B1-46 = P8, C1-46 = P9 (confirmed by the user).  GPMC pins in mode 0 unless noted.
P8 = {1: 'GND', 2: 'GND',
      25: 'G_AD0', 24: 'G_AD1', 5: 'G_AD2', 6: 'G_AD3', 23: 'G_AD4', 22: 'G_AD5', 3: 'G_AD6', 4: 'G_AD7',
      19: 'G_AD8', 13: 'G_AD9', 14: 'G_AD10', 17: 'G_AD11', 12: 'G_AD12', 11: 'G_AD13', 16: 'G_AD14', 15: 'G_AD15',
      26: 'G_CS0_N', 7: 'G_ADV_N', 8: 'G_OE_N', 10: 'G_WE_N', 9: 'G_BE0_N',
      }                                # P8_18 spare.  P8_20/21 = eMMC CMD/CLK: left open.  P8_27..46 = HDMI (LCD): open.
P9 = {1: 'GND', 2: 'GND', 3: 'BBB_3V3', 4: 'BBB_3V3', 5: '+5V', 6: '+5V', 43: 'GND', 44: 'GND', 45: 'GND', 46: 'GND',
      11: 'G_WAIT',                    # gpmc_wait0 (mode 0), polarity: active high
      12: 'G_BE1_N',                   # gpmc_be1n (mode 0)
      13: 'G_CS5_N',                   # gpmc_wpn ball, mode 2 = gpmc_csn5
      23: 'G_RS',                      # gpmc_a1 (mode 0) = A16 of the 16-bit word address in AD-mux mode
      15: 'BUSEN',                     # gpio1_16, pulled down
      24: 'BBB_ITMB_N', 26: 'BBB_INT4_N',             # gpio0_15 / gpio0_14 interrupts
      41: 'BBB_SDRA', 42: 'BBB_FAST_N',               # gpio0_20 (PRU0 r31_16 in mode 6) / gpio0_7; 2nd balls as inputs
      14: 'BBB_FP_CK4M',               # ehrpwm1A (mode 6)
      17: 'BBB_FP_SFPR_N', 18: 'BBB_FP_SDWD', 21: 'BBB_FP_SDRD', 22: 'BBB_FP_SCKD_N',   # SPI0
      27: 'BBB_FP_CPFP_N', 30: 'BBB_FP_FPCP_N',       # gpio3_19 out / gpio3_16 in
      19: 'I2C2_SCL', 20: 'I2C2_SDA'}  # spare, reachable on the stack-through sockets: P9_16/28/29/31, P8_18
bbb = {f'B{n}': v for n, v in P8.items()}
bbb.update({f'C{n}': v for n, v in P9.items()})
part('J', 'BEAGLEBONE_BLACK', f'{LIB}:BEAGLEBONE_BLACK', f'{LIB}:BEAGLEBONEBLACK_FLIP', bbb, S, ref='J7',
     mpn='2x 2x23 male header, 2.54 mm (user stock; e.g. Samtec TSW-123-07-G-D)', dk='612-TSW-123-07-G-D-ND',
     desc='rev D: BBB on the top side, upside down, on 2x23 male headers (BBB ~11 mm up); mirrored footprint, '
          'P8 left / P9 right; M1-M4 standoffs')
for net in ('G_CS0_N', 'G_CS5_N', 'G_ADV_N', 'G_OE_N', 'G_WE_N'):
    R('10k', net, 'BBB_3V3', S, desc='GPMC control idle while the pins are not yet muxed')
R('10k', 'BUSEN', 'GND', S, desc='backplane disabled until the BBB drives BUSEN')
part('U', 'DS3231SN#', f'{LIB}:DS3231SN', CHIPS['DS3231SN']['fp'],
     {'1': 'RTC_32K', '2': 'BBB_3V3', '3': 'RTC_INT_N', '4': '', **{str(k): 'GND' for k in range(5, 14)},
      '14': 'VBAT', '15': 'I2C2_SDA', '16': 'I2C2_SCL'}, S, mpn='Analog Devices DS3231SN#', dk='DS3231SN#-ND', ref='U22',
     desc='RTC; 32 kHz open-drain output (on by default, 6 V tolerant) -> backplane CK32K')
C('100nF', 'BBB_3V3', S)
R('4.7k', 'RTC_32K', '+5V', S, desc='CK32K pull-up to 5 V')
R('33R', 'RTC_32K', 'BP_CK32K', S)
R('10k', 'RTC_INT_N', 'BBB_3V3', S)
part('J', 'BATT_JST_PH', 'Connector_Generic:Conn_01x02', 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
     {'1': 'VBAT', '2': 'GND'}, S, mpn='JST B2B-PH-K-S', dk='455-1704-ND', ref='J8',
     desc='RTC backup cell: CR2032 with leads on a JST PH plug (PHR-2), pin 1 = +')
part('U', '24LC256-I/SN', f'{LIB}:24LC256', CHIPS['24LC256']['fp'],
     {'1': 'GND', '2': 'GND', '3': 'BBB_3V3', '4': 'GND', '5': 'I2C2_SDA', '6': 'I2C2_SCL', '7': 'EE_WP', '8': 'BBB_3V3'}, S,
     mpn='Microchip 24LC256-I/SN', dk='24LC256-I/SN-ND', ref='U23', desc='cape ID EEPROM at 0x54 + ScopeID/serial data')
C('100nF', 'BBB_3V3', S)
R('10k', 'EE_WP', 'GND', S)

# ================================================================================ front panel sheet
S = 'frontpanel'
J2PIN = {'FPCP_N': '2', 'CPFP_N': '3', 'FPRT_N': '5', 'RESET_N': '6', 'BOOT_N': '7', 'CK4M': '9', 'SCKD_N': '10',
         'SDRD': '12', 'SDWD': '13', 'SFPR_N': '15', 'SLED_N': '16'}
j2 = {'1': '+5V_FP', '20': '+5V_FP', '18': 'FP_PU18', '19': 'FP_PU19'}
for g in ('4', '8', '11', '14', '17'): j2[g] = 'GND'
for s, pn in J2PIN.items(): j2[pn] = 'FP_' + s
part('J', 'FRONT_PANEL', 'Connector_Generic:Conn_02x10_Odd_Even', 'Connector_IDC:IDC-Header_2x10_P2.54mm_Horizontal', j2, S,
     mpn='3M N2520-5002-RB', dk='MHE20K-ND', ref='J2',
     desc='to front panel (original CPU-board J2 pinout, docs/07 §7.1); rev D: right angle, opening toward the left edge; '
          'check keying vs. the ribbon')
part('F', '0.5A', 'Device:Polyfuse', 'Fuse:Fuse_1206_3216Metric', {'1': '+5V', '2': '+5V_FP'}, S,
     mpn='Littelfuse 1206L050YR', dk='F2112CT-ND', ref='F2', desc='front-panel supply')
FP_OUT_BBB = ['SCKD_N', 'SDWD', 'SFPR_N', 'CPFP_N', 'CK4M']
ic('74AHCT541', {'~{OE1}': 'BUSEN_N', '~{OE2}': 'BUSEN_N', **{f'A{i + 1}': 'BBB_FP_' + s for i, s in enumerate(FP_OUT_BBB)},
                **{f'Y{i + 1}': 'T_FP_' + s for i, s in enumerate(FP_OUT_BBB)}}, S, ref='U21',
   desc='BBB 3.3 V -> panel 5 V CMOS (68HC05 inputs)')
fp_ser = [('T_FP_' + s, 'FP_' + s) for s in FP_OUT_BBB + ['FPRT_N', 'RESET_N', 'SLED_N']]
for g in chunks(fp_ser):
    RPACK('RA33', '4x33R', g, S, desc='panel series')
RPACK('RA10k', '4x10k', [('FP_FPCP_N', '+5V'), ('FP_BOOT_N', '+5V'), ('FP_SDRD', '+5V'), ('FP_PU18', '+5V')], S,
      desc='panel inputs + J2-18 pull-ups (as the original)')
RPACK('RA10k', '4x10k', [('FP_RESET_N', 'GND'), ('FP_FPRT_N', 'GND'), ('FP_SLED_N', '+5V'), ('FP_PU19', '+5V')], S,
      desc='panel held in reset while BUSEN = 0')
RPACK('RA10k', '4x10k', [('BBB_FP_SFPR_N', 'BBB_3V3'), ('BBB_FP_CPFP_N', 'BBB_3V3'), ('BBB_FP_SCKD_N', 'BBB_3V3'),
                         ('BBB_FP_SDWD', 'GND')], S, desc='BBB-side defaults while the BBB boots')

# ================================================================================ LEDs (power sheet)
S = 'power'
part('D', 'GREEN', 'Device:LED', 'LED_SMD:LED_0603_1608Metric', {'1': 'GND', '2': 'LED_PWR'}, S,
     mpn='Lite-On LTST-C191KGKT', dk='160-1446-1-ND', ref='D2', desc='5 V present')
R('1k', '+5V', 'LED_PWR', S)
part('D', 'RED', 'Device:LED', 'LED_SMD:LED_0603_1608Metric', {'1': 'LED_STAT', '2': '+5V'}, S,
     mpn='Lite-On LTST-C191KRKT', dk='160-1447-1-ND', ref='D3', desc='status, CTRL bit 13 low = on')
R('1k', 'LED_N', 'LED_STAT', S)

# ================================================================================ power sheet
S = 'power'
part('F', '2A', 'Device:Polyfuse', 'Fuse:Fuse_1812_4532Metric', {'1': '+5V_BP', '2': '+5V'}, S,
     mpn='Littelfuse 1812L200/16DR', dk='F11449CT-ND', ref='F1', desc='BBB (up to 1 A) + logic')
part('D', 'SMBJ5.0A', 'Device:D_TVS', 'Diode_SMD:D_SMB', {'1': 'GND', '2': '+5V'}, S, mpn='Littelfuse SMBJ5.0A',
     dk='SMBJ5.0ALFCT-ND', ref='D1')
C('100uF', '+5V', S)
C('10uF', '+5V', S); C('10uF', 'BBB_3V3', S)
# BBB standoffs use the M1-M4 holes of the BBB footprint (J7)

# ================================================================================ rev C / rev D additions
# (explicit refs at the end of the file, so every earlier part keeps its reference)
# U24: _BWT1..4 = 4 successive BCK steps, cleared with the cycle (REQ_AS), like the original INTIME GAL.  The 9374 and
# 9314 main boards build _DSACK from _BWT1 (9314 also _BWT2); the LC584 acquisition board ignores them.  docs/14 §4.1
ic('74AC175', {'CP': 'BCK_I', '~{MR}': 'REQ_AS', 'D0': 'BWT_D', 'D1': 'BWT_Q0', 'D2': 'BWT_Q1', 'D3': 'BWT_Q2',
               'Q0': 'BWT_Q0', '~{Q0}': 'T_BWT1_N', 'Q1': 'BWT_Q1', '~{Q1}': 'T_BWT2_N',
               'Q2': 'BWT_Q2', '~{Q2}': 'T_BWT3_N', '~{Q3}': 'T_BWT4_N'}, 'glue', ref='U24',
   desc='_BWT1..4 wait-state lines: 4 BCK steps from the U26 choice (9374/9314 _DSACK)')
R('33R', 'HBCKC_I', 'BP_HBCKC', 'backplane', ref='R15',
  desc='HBCKC to J1 B31: fit for the LC584 only; leave out for the 9314 (B31 = VCT battery rail) and the 9374')
# rev D.  U26: _BWT delay select.  U24's chain input from U11: SEQ1 / SEQ2 / SEQ3 put _BWT1 1 / 2 / 3 BCK after _BAS
# (the 9304 MTB411 needs 3, docs/16 §3.3a); 3 = GND: _BWT never asserted.  CTRL bits 14/15, 0 at reset (= rev C).
# Rev D makes U24 an AC175 too: U11 Q -> U26 -> U24 D must settle within one BCK (62.5 ns).  Worst case at 4.5..5.5 V,
# -40..85 C: HC175 clock -> Q 38 ns + AC153 data -> Y 12.1 ns + AC175 setup 2 ns = 52 ns (HC175 setup alone is 25 ns).
ic('74AC153', {'S0': 'BWTS0', 'S1': 'BWTS1', '~{1E}': 'GND', '1I0': 'SEQ1', '1I1': 'SEQ2', '1I2': 'SEQ3', '1I3': 'GND',
               '1Y': 'BWT_D'}, 'glue', ref='U26',
   desc='_BWT1 delay: 1/2/3 BCK after _BAS or off (CTRL bits 14/15 = BWTS0/1)')
R('10k', 'BWTS0', 'GND', 'registers', ref='R17', desc='_BWT delay 1 BCK while BUSEN = 0 (U6 off)')
R('10k', 'BWTS1', 'GND', 'registers', ref='R18', desc='_BWT delay 1 BCK while BUSEN = 0 (U6 off)')
# R16: PP1 (U5 Q4) to J1 C21.  The LC584 needs PP1; on the 9374/9314 C21 is _CCPU (AVENUE-A qualifier, active low
# for main-board cycles); the 1992 9304 main board leaves C21 open.  Rev C had no link (the trace was cut by hand).
R('0R', 'T_PP1', 'BP_PP1', 'backplane', ref='R16',
  desc='PP1 to J1 C21: fit for the LC584 and the 9374/9314 (_CCPU); leave out to isolate C21')

def nets():
    out = {}
    for p in parts:
        for pn, n in p['pins'].items():
            if n: out.setdefault(n, []).append(f"{p['ref']}.{pn}")
    return out

if __name__ == '__main__':
    N = nets()
    refs = [p['ref'] for p in parts]
    dup = {r for r in refs if refs.count(r) > 1}
    print(len(parts), 'parts', len(N), 'nets', 'dup refs:', dup or 'none')
    for n, v in sorted(N.items()):
        if len(v) < 2: print('SINGLE-PIN NET', n, v)
    # every backplane signal except _CPU must be driven or read by something
    for s in J1PIN:
        if s != 'CPU_N' and len(N.get('BP_' + s, [])) < 2: print('J1 signal unused:', s)
