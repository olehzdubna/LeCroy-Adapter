"""Pinouts of the logic ICs used on rev D (TI TSSOP "PW" packages unless noted, standard 74-series numbering; SO14/SO16/SO20W
are the TSSOP-14/16/20 footprints).

Each entry: footprint, left pins, right pins; a pin is (number, name, KiCad electrical type).
circuit.py connects by pin *name*; gen_sch.py draws one block symbol per chip from the same table.
"""
SO14 = 'Package_SO:TSSOP-14_4.4x5mm_P0.65mm'
SO16 = 'Package_SO:TSSOP-16_4.4x5mm_P0.65mm'
SO20W = 'Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm'
SOIC16 = 'Package_SO:SOIC-16_3.9x9.9mm_P1.27mm'
PW = ('power_in',)

def _p(num, name, t): return (str(num), name, t)

def quad2(op):                      # 7400/08/32-style: 1A 1B 1Y ... (pins 1-6, 8-13)
    L = [_p(1, '1A', 'input'), _p(2, '1B', 'input'), _p(4, '2A', 'input'), _p(5, '2B', 'input'),
         _p(9, '3A', 'input'), _p(10, '3B', 'input'), _p(12, '4A', 'input'), _p(13, '4B', 'input'), _p(14, 'VCC', 'power_in')]
    R = [_p(3, '1Y', 'output'), _p(6, '2Y', 'output'), _p(8, '3Y', 'output'), _p(11, '4Y', 'output'), _p(7, 'GND', 'power_in')]
    return dict(fp=SO14, left=L, right=R, desc=op)

def latch8(clk_name, clk_type='input'):  # '573 / '574: 1 OE, 2-9 D0-7, 11 LE/CP, 19-12 Q0-7
    L = [_p(1, '~{OE}', 'input'), _p(11, clk_name, clk_type)] + [_p(2 + i, f'D{i}', 'input') for i in range(8)] + \
        [_p(20, 'VCC', 'power_in')]
    R = [_p(19 - i, f'Q{i}', 'tri_state') for i in range(8)] + [_p(10, 'GND', 'power_in')]
    return dict(fp=SO20W, left=L, right=R)

CHIPS = {
    '74AHCT573': latch8('LE'),
    '74AHCT574': latch8('CP'),
    # '245: 1 DIR, 2-9 A1-A8, 18-11 B1-B8, 19 OE
    '74LVC245A': dict(fp=SO20W,
        left=[_p(1, 'DIR', 'input'), _p(19, '~{OE}', 'input')] + [_p(2 + i, f'A{i + 1}', 'bidirectional') for i in range(8)] +
             [_p(20, 'VCC', 'power_in')],
        right=[_p(18 - i, f'B{i + 1}', 'bidirectional') for i in range(8)] + [_p(10, 'GND', 'power_in')]),
    # '541: 1/19 OE, 2-9 A1-A8, 18-11 Y1-Y8
    '74AHCT541': dict(fp=SO20W,
        left=[_p(1, '~{OE1}', 'input'), _p(19, '~{OE2}', 'input')] + [_p(2 + i, f'A{i + 1}', 'input') for i in range(8)] +
             [_p(20, 'VCC', 'power_in')],
        right=[_p(18 - i, f'Y{i + 1}', 'tri_state') for i in range(8)] + [_p(10, 'GND', 'power_in')]),
    # '244: 1OE 1, 1A1-4 2/4/6/8 -> 1Y1-4 18/16/14/12; 2OE 19, 2A1-4 11/13/15/17 -> 2Y1-4 9/7/5/3
    '74LVC244A': dict(fp=SO20W,
        left=[_p(1, '~{1OE}', 'input')] + [_p(n, f'1A{i + 1}', 'input') for i, n in enumerate((2, 4, 6, 8))] +
             [_p(19, '~{2OE}', 'input')] + [_p(n, f'2A{i + 1}', 'input') for i, n in enumerate((11, 13, 15, 17))] +
             [_p(20, 'VCC', 'power_in')],
        right=[_p(n, f'1Y{i + 1}', 'tri_state') for i, n in enumerate((18, 16, 14, 12))] +
              [_p(n, f'2Y{i + 1}', 'tri_state') for i, n in enumerate((9, 7, 5, 3))] + [_p(10, 'GND', 'power_in')]),
    # '175: quad D flip-flop, common clock and clear
    '74HC175': dict(fp=SO16,
        left=[_p(9, 'CP', 'input'), _p(1, '~{MR}', 'input'), _p(4, 'D0', 'input'), _p(5, 'D1', 'input'),
              _p(12, 'D2', 'input'), _p(13, 'D3', 'input'), _p(16, 'VCC', 'power_in')],
        right=[_p(2, 'Q0', 'output'), _p(3, '~{Q0}', 'output'), _p(7, 'Q1', 'output'), _p(6, '~{Q1}', 'output'),
               _p(10, 'Q2', 'output'), _p(11, '~{Q2}', 'output'), _p(15, 'Q3', 'output'), _p(14, '~{Q3}', 'output'),
               _p(8, 'GND', 'power_in')]),
    # '4040: 12-stage ripple counter, Qn high after 2^n falling clock edges
    '74HC4040': dict(fp=SO16,
        left=[_p(10, '~{CP}', 'input'), _p(11, 'MR', 'input'), _p(16, 'VCC', 'power_in')],
        right=[_p(n, f'Q{i}', 'output') for i, n in enumerate((9, 7, 6, 5, 3, 2, 4, 13, 12, 14, 15, 1))] +
              [_p(8, 'GND', 'power_in')]),
    # '74: dual D flip-flop with set/reset
    '74AHCT74': dict(fp=SO14,
        left=[_p(2, '1D', 'input'), _p(3, '1CP', 'input'), _p(4, '~{1SD}', 'input'), _p(1, '~{1RD}', 'input'),
              _p(12, '2D', 'input'), _p(11, '2CP', 'input'), _p(10, '~{2SD}', 'input'), _p(13, '~{2RD}', 'input'),
              _p(14, 'VCC', 'power_in')],
        right=[_p(5, '1Q', 'output'), _p(6, '~{1Q}', 'output'), _p(9, '2Q', 'output'), _p(8, '~{2Q}', 'output'),
               _p(7, 'GND', 'power_in')]),
    # '139: dual 2-to-4 decoder, active-low outputs
    '74AHCT139': dict(fp=SO16,
        left=[_p(1, '~{1E}', 'input'), _p(2, '1A0', 'input'), _p(3, '1A1', 'input'),
              _p(15, '~{2E}', 'input'), _p(14, '2A0', 'input'), _p(13, '2A1', 'input'), _p(16, 'VCC', 'power_in')],
        right=[_p(4, '~{1Y0}', 'output'), _p(5, '~{1Y1}', 'output'), _p(6, '~{1Y2}', 'output'), _p(7, '~{1Y3}', 'output'),
               _p(12, '~{2Y0}', 'output'), _p(11, '~{2Y1}', 'output'), _p(10, '~{2Y2}', 'output'), _p(9, '~{2Y3}', 'output'),
               _p(8, 'GND', 'power_in')]),
    # '153: dual 4-to-1 multiplexer, common selects S0/S1, active-low enables, true outputs
    '74AC153': dict(fp=SO16,
        left=[_p(14, 'S0', 'input'), _p(2, 'S1', 'input'), _p(1, '~{1E}', 'input')] +
             [_p(6 - i, f'1I{i}', 'input') for i in range(4)] + [_p(15, '~{2E}', 'input')] +
             [_p(10 + i, f'2I{i}', 'input') for i in range(4)] + [_p(16, 'VCC', 'power_in')],
        right=[_p(7, '1Y', 'output'), _p(9, '2Y', 'output'), _p(8, 'GND', 'power_in')]),
    '74AHCT08': quad2('AND'),
    '74AHCT32': quad2('OR'),
    # '02: outputs first (1 1Y, 2 1A, 3 1B, 4 2Y, 5 2A, 6 2B, 8 3A, 9 3B, 10 3Y, 11 4A, 12 4B, 13 4Y)
    '74AHCT02': dict(fp=SO14,
        left=[_p(2, '1A', 'input'), _p(3, '1B', 'input'), _p(5, '2A', 'input'), _p(6, '2B', 'input'),
              _p(8, '3A', 'input'), _p(9, '3B', 'input'), _p(11, '4A', 'input'), _p(12, '4B', 'input'), _p(14, 'VCC', 'power_in')],
        right=[_p(1, '1Y', 'output'), _p(4, '2Y', 'output'), _p(10, '3Y', 'output'), _p(13, '4Y', 'output'), _p(7, 'GND', 'power_in')]),
    '74AHCT04': dict(fp=SO14,
        left=[_p(n, f'{i + 1}A', 'input') for i, n in enumerate((1, 3, 5, 9, 11, 13))] + [_p(14, 'VCC', 'power_in')],
        right=[_p(n, f'{i + 1}Y', 'output') for i, n in enumerate((2, 4, 6, 8, 10, 12))] + [_p(7, 'GND', 'power_in')]),
    # single 3-input AND, SOT-23-6 (TI DBV): 1 A, 2 GND, 3 B, 4 Y, 5 VCC, 6 C
    '74LVC1G11': dict(fp='Package_TO_SOT_SMD:SOT-23-6',
        left=[_p(6, 'C', 'input'), _p(1, 'A', 'input'), _p(3, 'B', 'input'), _p(5, 'VCC', 'power_in')],
        right=[_p(4, 'Y', 'output'), _p(2, 'GND', 'power_in')]),
    'DS3231SN': dict(fp='Package_SO:SOIC-16W_7.5x10.3mm_P1.27mm',
        left=[_p(2, 'VCC', 'power_in'), _p(14, 'VBAT', 'power_in'), _p(15, 'SDA', 'bidirectional'), _p(16, 'SCL', 'input')],
        right=[_p(1, '32KHZ', 'open_collector'), _p(3, '~{INT}/SQW', 'open_collector'), _p(4, '~{RST}', 'bidirectional')] +
              [_p(k, 'GND' if k == 13 else 'N.C.(GND)', 'power_in' if k == 13 else 'passive') for k in range(5, 14)]),
    '24LC256': dict(fp='Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
        left=[_p(1, 'A0', 'input'), _p(2, 'A1', 'input'), _p(3, 'A2', 'input'), _p(7, 'WP', 'input')],
        right=[_p(8, 'VCC', 'power_in'), _p(5, 'SDA', 'bidirectional'), _p(6, 'SCL', 'input'), _p(4, 'VSS', 'power_in')]),
    'OSC_4PIN': dict(fp='Oscillator:Oscillator_SMD_Abracon_ASE-4Pin_3.2x2.5mm',
        left=[_p(1, 'EN', 'input'), _p(4, 'VDD', 'power_in')], right=[_p(3, 'OUT', 'output'), _p(2, 'GND', 'power_in')]),
}
# AC '175 (U24, rev D): the same pinout; TI makes it in SOIC-16 only
CHIPS['74AC175'] = dict(CHIPS['74HC175'], fp=SOIC16)

def pin(chip, name):
    """pin number of `name` on `chip`"""
    for num, nm, _ in CHIPS[chip]['left'] + CHIPS[chip]['right']:
        if nm == name: return num
    raise KeyError(f'{chip} has no pin {name}')

# Swappable channels (input pin, output pin): any channel of an octal buffer/latch can carry any bit, so the PCB may
# reorder them (gen_pcb.py -> swaps.json -> circuit.ic).  '244: the two halves only swap across when both OE match.
CHANNELS = {
    '74AHCT573': [(str(2 + i), str(19 - i)) for i in range(8)],
    '74AHCT574': [(str(2 + i), str(19 - i)) for i in range(8)],
    '74LVC245A': [(str(2 + i), str(18 - i)) for i in range(8)],
    '74AHCT541': [(str(2 + i), str(18 - i)) for i in range(8)],
    '74LVC244A': [('2', '18'), ('4', '16'), ('6', '14'), ('8', '12'), ('11', '9'), ('13', '7'), ('15', '5'), ('17', '3')],
}

