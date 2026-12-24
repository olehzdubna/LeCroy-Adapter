#!/usr/bin/env python3
"""Wave port client (docs/20 §2, sw/ui/wave_proto.h): request frames from the adapter and print their headers.

    wavecat.py [host] [-n frames] [-p points] [-m ch_mask] [-t timeout_ms] [--auto|--force] [--pct N] [--dump]
"""
import argparse
import socket
import struct
import time

PORT = 5001
REQ = struct.Struct('<IHHHHBBH')                         # 16 bytes
HDR = struct.Struct('<IHHIHHBBBBIIIdffQHHf')              # 64 bytes, then 4 x wave_ch
CH = struct.Struct('<fffBBBB')                           # 16 bytes
REQ_MAGIC, HDR_MAGIC, VERSION = 0x5257434c, 0x4657434c, 1
ST = {1: 'TRIGGERED', 2: 'AUTO', 4: 'TIMEOUT', 8: 'ERROR'}
REQ_AUTO, REQ_FORCE, REQ_ROLL, REQ_SEQ = 1, 2, 4, 8     # wave_req.flags
SEQ_ALL = 0xffff                                        # REQ_SEQ: roll_pos for all segments again
ST_ERROR, ST_RETRY, ST_ROLL, ST_ROLL_START, ST_SEQ = 0x8, 0x10, 0x20, 0x40, 0x80     # wave_hdr.status
CPL = ['DC1M', 'AC1M', 'GND', 'DC50']
BWL = ['full', '200M', '25M']


def recv_all(s, n):
    b = bytearray()
    while len(b) < n:
        k = s.recv(n - len(b))
        if not k:
            raise ConnectionError('closed')
        b += k
    return bytes(b)


def frame(s, points=1024, mask=0xf, timeout_ms=200, flags=1, pct=50, roll_pos=0):
    """one request (flags 1 AUTO, 2 FORCE, 4 ROLL: the points after roll_pos, 8 SEQ: segment roll_pos; wave_proto.h)"""
    s.sendall(REQ.pack(REQ_MAGIC, VERSION, flags, timeout_ms, points, mask, pct, roll_pos & 0xffff))
    raw = recv_all(s, 128)
    f = HDR.unpack_from(raw)
    h = dict(zip(('magic', 'version', 'hdr_bytes', 'seq', 'status', 'points', 'ch_mask', 'bits', 'trig_src',
                  'trig_slope', 'decim', 'rec_points', 'roll_first', 'sample_ns', 'trig_pos', 'trig_level_div',
                  'time_us', 'seg_done', 'seg', 'seg_time'), f))
    if h['magic'] != HDR_MAGIC:
        raise ValueError('bad magic %08x' % h['magic'])
    h['ch'] = [dict(zip(('volts_per_div', 'offset_div', 'counts_per_div', 'coupling', 'bwl', 'range', 'flags'),
                        CH.unpack_from(raw, 64 + 16 * i))) for i in range(4)]
    nch = bin(h['ch_mask']).count('1')
    data = recv_all(s, nch * h['points'])
    h['data'] = {}
    k = 0
    for c in range(4):
        if h['ch_mask'] & (1 << c):
            h['data'][c + 1] = struct.unpack_from('%db' % h['points'], data, k * h['points'])
            k += 1
    return h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('host', nargs='?', default='192.168.1.42')
    ap.add_argument('-n', type=int, default=5)
    ap.add_argument('-p', '--points', type=int, default=1024)
    ap.add_argument('-m', '--mask', type=lambda x: int(x, 0), default=0xf)
    ap.add_argument('-t', '--timeout', type=int, default=200)
    ap.add_argument('--auto', action='store_true')
    ap.add_argument('--force', action='store_true')
    ap.add_argument('--pct', type=int, default=50)
    ap.add_argument('--dump', action='store_true')
    a = ap.parse_args()
    flags = (1 if a.auto else 0) | (2 if a.force else 0)
    s = socket.create_connection((a.host, PORT), timeout=max(5, a.timeout / 1000 + 5))
    t0 = time.time()
    for _ in range(a.n):
        h = frame(s, a.points, a.mask, a.timeout, flags, a.pct)
        st = '|'.join(v for k, v in ST.items() if h['status'] & k) or '0'
        print('#%d %s: %d points x ch %s, decim %d of %d at %g ns, trigger ch%d %s at %.2f (level %.2f div)' % (
            h['seq'], st, h['points'], ''.join(str(c) for c in h['data']), h['decim'], h['rec_points'],
            h['sample_ns'], h['trig_src'], 'neg' if h['trig_slope'] else 'pos', h['trig_pos'], h['trig_level_div']))
        for c, d in h['data'].items():
            ci = h['ch'][c - 1]
            print('   ch%d %g V/div %s %s offset %+.2f div: min %d max %d mean %.1f' % (
                c, ci['volts_per_div'], CPL[ci['coupling']], BWL[ci['bwl']], ci['offset_div'], min(d), max(d),
                sum(d) / len(d)))
            if a.dump:
                print('  ', ' '.join(str(x) for x in d))
    dt = time.time() - t0
    print('%d frames in %.2f s: %.1f frames/s' % (a.n, dt, a.n / dt))


if __name__ == '__main__':
    main()
