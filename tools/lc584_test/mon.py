#!/usr/bin/env python3
"""Host side of the LC584 serial monitor (monitor.S): run monitor commands, load programs as S-records.

  mon.py /dev/ttyUSB0 cmd "rb 23490000 10" "rh 28000000 8"
  mon.py /dev/ttyUSB0 cmd props-like commands... "q"       with the firmware hooked (fw_boot.txt): connecting
                                                           pauses it, "q" at the end resumes it
  mon.py /dev/ttyUSB0 load prog.bin 100000 [--go [ARG]]    raw binary at ADDR, entry = ADDR
  mon.py COM3 load prog.srec [--go [ARG]]                  S-record file, sent as is
  mon.py /dev/ttyUSB0 upload file.bin 1000000              raw binary transfer ("u"), then checksum ("k")
  mon.py /dev/ttyUSB0 fwload LC58X.BIN                     scope firmware into RAM at 0x40000, as the boot does
  mon.py /dev/ttyUSB0 log 3e709c [3e70a0 ...]              print firmware log objects (9.3.0 layout, below)
  mon.py /dev/ttyUSB0 props                                print the 9.3.0 acquisition property table
  mon.py /dev/ttyUSB0 dump 34600000 8000 nvram.bin         save memory to a file (byte reads, "rb")
  mon.py /dev/ttyUSB0 script fw_sysinit.txt [--from N]     run a command file, stop at the first error
  mon.py /dev/ttyUSB0 run "n 1f01000" [--seconds 600] [--log run.log]
                                                           long-running command: stays attached and logs all
                                                           output; stops it with a key after the time or on
                                                           SIGTERM/Ctrl-C, then prints "e" (the stop reason)

fwload: upload the LECROY_P .BIN file (LZSS) to 0x0100_0000, load fw_memsrc.code at 0x01F0_0000, run the boot's
own LZSS decoder 0xc254 (to 0x0020_0000) with fw_memsrc as its input, copy the records with 0xba50, sync the
caches with 0xb8c0, and print the loaded range and its sum. The firmware is then in RAM but not started; its
routines can be called with "g" (r2/r13 from "c"). 1.7 MB take about 2.5 minutes at 115200 baud.

log: a firmware log object (Log_Append 0x1e246c appends to object + 0x10): name = type byte + text at +0x10,
then (from +0x10) +0x1c line buffer, +0x28 lines written, +0x30 slots, +0x34 line length; line i is at
buffer + length * (i mod slots).

Numbers are hex, as in the monitor. Needs Python 3 and pyserial (pip install pyserial); 115200 8N1, no
handshake. For interactive use, any terminal works (picocom -b 115200 /dev/ttyUSB0, PuTTY, ...).
"""
import argparse, os, re, struct, sys, time

import serial


def srec_lines(data, addr, entry, per=32):
    """S3 data records for data at addr, then an S7 record with the entry address."""
    def rec(kind, body):
        return f'S{kind}' + body.hex().upper() + '%02X' % (~sum(body) & 0xFF)
    out = [rec(3, struct.pack('>BI', len(data[k:k + per]) + 5, addr + k) + data[k:k + per])
           for k in range(0, len(data), per)]
    out.append(rec(7, struct.pack('>BI', 5, entry)))
    return out


def wait_prompt(port, timeout):
    """Read until the monitor's "> " prompt; return the text before it."""
    buf, end = bytearray(), time.time() + timeout
    while not buf.endswith(b'> '):
        if time.time() > end:
            raise TimeoutError('no prompt from the monitor; received: ' + buf.decode(errors='replace'))
        buf += port.read(port.in_waiting or 1)
    return buf[:-2].decode(errors='replace')


def sync(port):
    """Ctrl-C (the monitor drops any half-typed line), then read until a prompt and 0.2 s of quiet."""
    port.reset_input_buffer()
    port.write(b'\x03')
    buf, end = bytearray(), time.time() + 20      # a freshly started monitor blinks its LED codes first
    while time.time() < end:
        chunk = port.read(256)
        if chunk:
            buf += chunk
        elif buf.endswith(b'> '):
            return
    raise TimeoutError('no prompt from the monitor; received: ' + buf.decode(errors='replace'))


def command(port, line, timeout):
    port.write(line.encode() + b'\r')
    if line.strip() == 'q':                 # resume a paused firmware: no prompt follows
        buf, end = bytearray(), time.time() + timeout
        while not (buf.endswith(b'resumed\r\n') or buf.endswith(b'not paused\r\n> ')):
            if time.time() > end:
                raise TimeoutError('no answer to q: ' + buf.decode(errors='replace'))
            buf += port.read(port.in_waiting or 1)
        return buf.decode(errors='replace').rstrip('\r\n> ')
    text = wait_prompt(port, timeout)
    return text.replace('\b \b', '').rstrip('\r\n')


def word_sum(data):
    n = len(data) & ~3
    return sum(struct.unpack(f'>{n // 4}I', data[:n])) & 0xFFFFFFFF


def upload(port, data, addr, timeout):
    """Raw transfer with the monitor's "u" command, then compare its "k" sum with ours."""
    port.write(f'u {addr:x} {len(data):x}\r'.encode())
    buf, end = bytearray(), time.time() + 5
    while not buf.endswith(b' bytes\r\n'):
        if time.time() > end or buf.endswith(b'> '):
            raise RuntimeError('upload refused: ' + buf.decode(errors='replace'))
        buf += port.read(port.in_waiting or 1)
    t0 = time.time()
    for k in range(0, len(data), 4096):
        port.write(data[k:k + 4096])
        if k % 65536 == 0:
            print(f'\r{k // 1024}/{len(data) // 1024} KB', end='', file=sys.stderr, flush=True)
    text = wait_prompt(port, timeout + len(data) / 10000).strip()       # 115200 baud: about 11.5 KB/s
    print(f'\r{text}  ({time.time() - t0:.0f} s)', file=sys.stderr)
    if f'received {len(data):08X}' not in text:
        raise RuntimeError('upload incomplete: ' + text)
    n4 = len(data) & ~3
    got = command(port, f'k {addr:x} {n4:x}', timeout)
    want = f'sum={word_sum(data):08X}'
    if want not in got:
        raise RuntimeError(f'checksum mismatch: monitor {got.split()[-1]}, file {want}')
    print(f'upload ok: {len(data)} bytes at {addr:08X}, {want}')


def load_lines(port, lines, timeout):
    """Send S-record lines; return the monitor's summary line."""
    for line in lines:
        port.write(line.encode() + b'\r')
    summary = wait_prompt(port, timeout).strip()
    if ' 00000000 errors' not in summary:
        raise RuntimeError('load had errors: ' + summary)
    return summary


def read_mem(port, addr, n, timeout):
    """n bytes at addr through the monitor's "rb" (bus errors read as 0xFF)."""
    out = bytearray()
    for line in command(port, f'rb {addr:x} {n:x}', timeout).splitlines():
        if re.match(r'^[0-9A-F]{8}:', line):
            out += bytes(0xFF if x.startswith('-') or x.startswith('.') else int(x, 16)
                         for x in line.split(':', 1)[1].split())
    return bytes(out)


def read_words(port, addr, n, timeout):
    return struct.unpack(f'>{n}I', read_mem(port, addr, 4 * n, timeout))


def print_log(port, obj, timeout):
    inner = obj + 0x10
    hdr = read_mem(port, inner, 0x44, timeout)
    name = hdr[1:0x1c].split(b'\0', 1)[0].decode(errors='replace')      # after a type byte
    buf, count, slots, length = (struct.unpack_from('>I', hdr, o)[0] for o in (0x1c, 0x28, 0x30, 0x34))
    if not (0 < slots <= 10000 and 0 < length <= 1000 and buf < 0x10000000):
        print(f'--- {obj:08X}: not a log object (slots {slots:#x}, line length {length:#x}, buffer {buf:#x})')
        return
    print(f'--- log {obj:08X} "{name}": {count} lines ({slots} slots x {length})')
    if count == 0:
        return
    first = max(0, count - slots)
    raw = read_mem(port, buf, slots * length, timeout) if count > slots else \
        read_mem(port, buf, count * length, timeout)
    for i in range(first, count):
        k = (i % slots) * length
        print('  ' + raw[k:k + length].split(b'\0', 1)[0].decode(errors='replace'))


PROP_NAMES = ('IDENTIFIED INITIALIZED MODEL_FAMILY MODEL_ID_NAME FIRMWARE_FAMILY SERIAL_NUMBER_FORMAT '
              'NUM_CHANNELS ACQ_BOARD_IDSTR USER_ACQ_MEMORY_SIZE MAX_SEQ_SEGMENTS MAX_INTERLEAVED_SWEEPS '
              'MIN_POINTS_PER_SCREEN POOR_INTLV_TIME_PERFORMANCE OFFSET_IN_DIVISIONS IS_DDA '
              'DISABLE_2MV_DUE_TO_NOISE IS_FUSION BANDWIDTH MAX_CHANNEL_SAMPLE_RATE MAX_COMBINED_CHANNELS '
              'IS_WAVERUNNER IS_JITTER_ANALYZER').split()               # names at 0x108782


def print_props(port, timeout):
    """9.3.0 property table at 0x34E870: 22 entries of 0x7c bytes; +0 set (ints), +4 int, +8 string length,
    +0xC string (Prop_SetInt 0x1076d0, Prop_SetStr 0x107720)."""
    t = read_mem(port, 0x34E870, 22 * 0x7C, timeout)
    for i, n in enumerate(PROP_NAMES):
        e = t[i * 0x7C:(i + 1) * 0x7C]
        isset, val, slen = struct.unpack_from('>IiI', e, 0)
        st = e[0xC:0xC + min(slen, 0x65)].split(b'\0')[0].decode(errors='replace') if slen else ''
        print(f'{i:2} {n:28} set={isset} int={val:<10} {st!r}' if st else f'{i:2} {n:28} set={isset} int={val}')


def run_script(port, path, first, timeout):
    """Monitor commands from a file, one per line ("# comment"); "!load FILE ADDR" loads a file. {ram144} is
    replaced by the word at RAM 0x144, {dram} by the true DRAM size (0x14C). Stops at an exception, a bus error or an unknown command."""
    lines = [l.split('#', 1)[0].strip() for l in open(path)]
    lines = [l for l in lines if l]
    ram144 = command(port, 'rw 144', timeout).split()[-1]
    magic, dram = command(port, 'rw 148 2', timeout).split()[-2:]
    dram = dram if magic == '4C434D4E' else ram144          # the true DRAM size, kept by the monitor
    for n, line in enumerate(lines, 1):
        if n < first:
            continue
        line = line.replace('{ram144}', ram144).replace('{dram}', dram)
        print(f'[{n}/{len(lines)}] {line}', flush=True)
        if line.startswith('!load '):
            _, f, addr = line.split()
            f = f if os.path.isabs(f) else os.path.join(os.path.dirname(os.path.abspath(path)), f)
            print('  ' + load_lines(port, srec_lines(open(f, 'rb').read(), int(addr, 16), int(addr, 16)), timeout))
            continue
        text = command(port, line, timeout)
        body = text.split('\n', 1)[1].strip() if '\n' in text else ''
        if body:
            print('  ' + body.replace('\n', '\n  '))
        if '*** exception' in text or '??' in text or 'bus error' in text or 'no data BAT' in text:
            sys.exit(f'stopped at step {n}; continue with --from {n + 1} once handled')


def run_attached(port, line, seconds, log, timeout):
    """Send a long-running command and stay attached: closing the port can glitch the line (a received byte
    stops "n"), and output that arrives while nobody has the port open is lost."""
    import signal
    stop = []
    signal.signal(signal.SIGTERM, lambda *_: stop.append(1))
    out = open(log, 'a') if log else None

    def emit(text):
        stamp = time.strftime('%H:%M:%S')
        for l in text.splitlines():
            if l.strip():
                print(f'{stamp} {l}', flush=True)
                if out:
                    out.write(f'{stamp} {l}\n')
                    out.flush()
    port.write(line.encode() + b'\r')
    end = time.time() + seconds if seconds else None
    buf = b''
    try:
        while not stop and (end is None or time.time() < end):
            buf += port.read(port.in_waiting or 1)
            if b'\n' in buf:
                head, buf = buf.rsplit(b'\n', 1)
                emit(head.decode(errors='replace'))
            if buf.endswith(b'> '):
                emit(buf.decode(errors='replace'))
                emit('(command ended by itself)')
                break
    except KeyboardInterrupt:
        pass
    else:
        if not buf.endswith(b'> '):
            port.write(b'x')
            emit(buf.decode(errors='replace') + wait_prompt(port, timeout))
    emit(command(port, 'e', timeout))


def call(port, line, timeout):
    """Run a "g" command and return r3."""
    text = command(port, line, timeout)
    m = re.search(r'returned r3=([0-9A-F]{8})', text)
    if not m:
        raise RuntimeError(f'{line}: no return: {text}')
    return int(m.group(1), 16)


def fwload(port, data, memsrc, timeout):
    upload(port, data, 0x01000000, timeout)
    load_lines(port, srec_lines(memsrc, 0x01F00000, 0x01F00000), timeout)
    command(port, f'ww 1f00f00 1000000 {len(data):x}', timeout)
    n = call(port, 'g c254 200000 1f00000', timeout)          # LZSS decode, input from fw_memsrc
    print(f'decoded {n:#x} bytes of records at 0x200000')
    first = command(port, 'rw 200000 2', timeout).split()[-2:]
    print('first record (LE addr, len):', first)
    end = call(port, f'g ba50 200000 {n:x}', timeout)         # copy {addr, len, data} records
    call(port, 'g b8c0', timeout)                              # data cache flush, instruction cache invalidate
    lo, hi = (int(x, 16) for x in command(port, 'rw 10 2', timeout).split()[-2:])
    print(f'loaded range {lo:08X}..{hi:08X} (RAM 0x10/0x14)')
    print(command(port, f'k 40000 {(hi - 0x40000) & ~3:x}', timeout))
    print(command(port, 'rw 40000 8', timeout))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('port')
    ap.add_argument('--baud', type=int, default=115200)
    ap.add_argument('--timeout', type=float, default=30, help='seconds to wait for each prompt')
    sub = ap.add_subparsers(dest='what', required=True)
    c = sub.add_parser('cmd', help='run monitor commands and print their output')
    c.add_argument('lines', nargs='+')
    ld = sub.add_parser('load', help='load a raw binary (with ADDR) or an S-record file')
    ld.add_argument('file')
    ld.add_argument('addr', nargs='?', help='load address of a raw binary (hex)')
    ld.add_argument('--go', nargs='?', const='0', metavar='ARG', help='call the entry with r3 = ARG')
    up = sub.add_parser('upload', help='raw binary transfer to ADDR, checked with the monitor\'s sum')
    up.add_argument('file')
    up.add_argument('addr')
    sub.add_parser('props', help='print the 9.3.0 acquisition property table')
    rn = sub.add_parser('run', help='long-running command, stay attached and log')
    rn.add_argument('line')
    rn.add_argument('--seconds', type=float, default=0, help='stop after this long (0 = until SIGTERM/Ctrl-C)')
    rn.add_argument('--log')
    sc = sub.add_parser('script', help='run monitor commands from a file')
    sc.add_argument('file')
    sc.add_argument('--from', dest='first', type=int, default=1, help='first command number')
    dm = sub.add_parser('dump', help='save memory to a file')
    dm.add_argument('addr')
    dm.add_argument('length')
    dm.add_argument('file')
    lg = sub.add_parser('log', help='print firmware log objects')
    lg.add_argument('addrs', nargs='+')
    fw = sub.add_parser('fwload', help='put a scope firmware .BIN (LZSS) into RAM at 0x40000, not started')
    fw.add_argument('file')
    fw.add_argument('--memsrc', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fw_memsrc.code'))
    a = ap.parse_args()

    port = serial.Serial(a.port, a.baud, timeout=0.2)
    sync(port)
    if a.what == 'cmd':
        for line in a.lines:
            print(command(port, line, a.timeout))
        return
    if a.what == 'run':
        run_attached(port, a.line, a.seconds, a.log, a.timeout)
        return
    if a.what == 'script':
        run_script(port, a.file, a.first, a.timeout)
        return
    if a.what == 'dump':
        addr, n = int(a.addr, 16), int(a.length, 16)
        data = b''.join(read_mem(port, k, min(0x1000, addr + n - k), a.timeout) for k in range(addr, addr + n, 0x1000))
        open(a.file, 'wb').write(data)
        print(f'{len(data)} bytes from {addr:08X} to {a.file}')
        return
    if a.what == 'props':
        print_props(port, a.timeout)
        return
    if a.what == 'log':
        for x in a.addrs:
            print_log(port, int(x, 16), a.timeout)
        return
    if a.what == 'upload':
        upload(port, open(a.file, 'rb').read(), int(a.addr, 16), a.timeout)
        return
    if a.what == 'fwload':
        fwload(port, open(a.file, 'rb').read(), open(a.memsrc, 'rb').read(), a.timeout)
        return
    data = open(a.file, 'rb').read()
    if a.addr is not None:
        addr = int(a.addr, 16)
        lines = srec_lines(data, addr, addr)
    else:
        lines = [l.strip() for l in data.decode().splitlines() if l.strip()]
        if not lines[0].startswith('S'):
            sys.exit('not an S-record file: give the load address for a raw binary')
        if not any(l[:2] in ('S7', 'S8', 'S9') for l in lines):
            lines.append('S9030000FC')       # end record, so the monitor prints its summary
    t0 = time.time()
    for n, line in enumerate(lines, 1):
        port.write(line.encode() + b'\r')
        if n % 32 == 0:
            print(f'\r{n}/{len(lines)} records', end='', file=sys.stderr, flush=True)
    summary = wait_prompt(port, a.timeout).strip()
    print(f'\r{summary}  ({time.time() - t0:.1f} s)')
    if ' 00000000 errors' not in summary:
        sys.exit('load had errors')
    if a.go is not None:
        entry = summary.split('entry ')[1].split()[0]
        print(command(port, f'g {entry} {a.go}', a.timeout))


if __name__ == '__main__':
    main()
