#!/usr/bin/env python3
"""Decode a 9350/9370/9380 calibration EEPROM image (24LC16, read with adaptertest 'iic rd 6 5x ..').

Layout from 8.2.2 CL_i2c_init (FUN_1001cef6, class-9 descriptor 0x1015ebb8) and its display handlers
0x1001db14 / 0x1001dbc4 / 0x1001dde6 (docs/19 §2.12). Little-endian in the EEPROM:
  group 0, 20 bytes  header (block lengths, test version, revision, ECO, work order, test date)
  group 1, 32 bytes  board-wide (memory size, options, CAL levels, EXT trigger, ...)
  group 2, 4 x 288   per channel: ADC trims per clock rate, inter-channel delay, attenuator ratios, offset DAC tables
usage: cal9374_dump.py image.bin
"""
import struct
import sys

CH_BASE, CH_SIZE = 52, 0x120
OFFSET_TABLES = (  # name, bias pair offset (None: none), first pair offset
    ('direct 50 ohm high (VOFF3)', 0x20, 0x30),
    ('direct 50 ohm low  (VOFF3)', 0x28, 0x58),
    ('1 Mohm to 50 ohm high (VOFF2)', None, 0x80),
    ('1 Mohm to 50 ohm low  (VOFF2)', None, 0xa8),
    ('direct 1 Mohm high (VOFF1)', None, 0xd0),
    ('direct 1 Mohm low  (VOFF1)', None, 0xf8),
)


def pair(b, off):
    code, val = struct.unpack_from('<If', b, off)
    return f'({code:04x},{val:7.3f})'


def channel(img, ch):
    b = img[CH_BASE + CH_SIZE * ch:CH_BASE + CH_SIZE * (ch + 1)]
    print(f'--- channel {ch + 1} (EEPROM 0x{CH_BASE + CH_SIZE * ch:03x})')
    print('ADC control:  clock period  gain DAC  offset DAC')
    for k in range(3):
        ps, gain, off = struct.unpack_from('<HBB', b, 4 * k)
        print(f'    {ps / 1000:6.2f} ns     {gain:02x}        {off:02x}')
    print(f'inter-channel delay {struct.unpack_from("<h", b, 0x0c)[0]} ps')
    att = struct.unpack_from('<4f', b, 0x10)
    print('attenuators: 50 ohm/10 %.3f  1M/1 %.4f  1M/10 %.3f  1M/100 %.2f' % att)
    for name, bias, first in OFFSET_TABLES:
        s = f'{name}:'
        if bias is not None:
            s += f' bias {pair(b, bias)} '
        s += ' '.join(pair(b, first + 8 * k) for k in range(5))
        print(s)


def main():
    img = open(sys.argv[1], 'rb').read()
    ver, chans, rev, eco, wo1, wo2, mi, hr, dd, mm, yy = struct.unpack_from('<HBcHHHBBBBH', img, 4)
    print(f'header: block lengths {img[1]} {img[2]} {img[3]}, test version {ver}, {chans} chans, rev {rev.decode()}, '
          f'ECO {eco}, WO {wo1}-{wo2:04d}, tested {yy}-{mm:02d}-{dd:02d} {hr:02d}:{mi:02d}')
    print('group 1:', img[20:52].hex(' '))
    for ch in range(4):
        channel(img, ch)


if __name__ == '__main__':
    main()
