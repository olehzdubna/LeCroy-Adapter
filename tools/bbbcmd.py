#!/usr/bin/env python3
"""Client for the adapter's command port (sw/net/cmdport.c, TCP 5000).

Each command line goes out as is; the reply is its output followed by ".rc <n>". The first line is an empty
one (link check): nothing else is sent until it is answered, so a busy port leaves no command behind.

    bbbcmd.py HOST 'ad init' 'ad reset 0' t16      run commands in order, stop at the first rc != 0
    bbbcmd.py HOST -                               commands from stdin, one per line (# comments)
    bbbcmd.py HOST                                 interactive (no arguments)

As a module:

    with Adapter('192.168.1.125') as a:
        rc, out = a.cmd('rh 2c00000 4')
        words = a.read16(0x2c00000, 4)
"""
import argparse
import re
import socket
import sys

PORT = 5000


class CommandError(RuntimeError):
    def __init__(self, line, rc, out):
        super().__init__(f'{line!r}: rc {rc}\n{out}')
        self.rc, self.out = rc, out


class Adapter:
    def __init__(self, host, port=PORT, timeout=60.0, link_timeout=5.0):
        self.sock = socket.create_connection((host, port), timeout=link_timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.rf = self.sock.makefile('r', encoding='latin-1', newline='\n')
        # No command before the adapter answers: with every client slot taken the connection waits in the
        # listen backlog, and a command sent into it runs whenever a slot frees, perhaps hours later. The link
        # check (an empty line, ".rc 0") is harmless then.
        try:
            self.sock.sendall(b'\n')
            reply = self.rf.readline()
        except OSError:
            reply = None
        if reply is None or not re.fullmatch(r'\.rc 0\n?', reply):
            self.rf.close()
            self.sock.close()
            raise ConnectionError(f'{host}:{port}: no answer to the link check in {link_timeout:g} s '
                                  '(every command-port client slot taken?)' if reply is None else
                                  f'{host}:{port}: link check answered {reply!r}')
        self.sock.settimeout(timeout)

    def close(self):
        try:
            self.sock.sendall(b'quit\n')
        except OSError:
            pass
        self.rf.close()
        self.sock.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def cmd(self, line, check=False, echo=None):
        """Run one command; return (rc, output). echo: a file to copy output lines to as they come."""
        self.sock.sendall(line.encode('latin-1') + b'\n')
        out = []
        for text in self.rf:
            m = re.fullmatch(r'\.rc (-?\d+)\n?', text)
            if m:
                rc = int(m.group(1))
                if check and rc != 0:
                    raise CommandError(line, rc, ''.join(out))
                return rc, ''.join(out)
            out.append(text)
            if echo is not None:
                echo.write(text)
                echo.flush()
        raise ConnectionError('connection closed before .rc')

    def read16(self, addr, n=1):
        """Halfwords from the backplane; None where the access ended in BERR."""
        _, out = self.cmd(f'rh {addr:x} {n:x}', check=True)
        words = []
        for row in out.splitlines():
            if ':' in row:
                words += [None if w == '----' else int(w, 16) for w in row.split(':', 1)[1].split()]
        return words

    def write16(self, addr, val):
        self.cmd(f'wh {addr:x} {val:x}', check=True)

    def probe(self, addr, width=2):
        _, out = self.cmd(f'probe {addr:x} {width}', check=True)
        return 'answers' in out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('host')
    ap.add_argument('commands', nargs='*', help="commands, '-' for stdin, none for interactive")
    ap.add_argument('-p', '--port', type=int, default=PORT)
    ap.add_argument('-k', '--keep-going', action='store_true', help='do not stop at rc != 0')
    args = ap.parse_args()

    try:
        a = Adapter(args.host, args.port)
    except ConnectionError as e:
        print(e, file=sys.stderr)
        return 2
    with a:
        if not args.commands:
            while True:
                try:
                    line = input('adapter> ')
                except EOFError:
                    return 0
                rc, _ = a.cmd(line, echo=sys.stdout)
                if rc != 0:
                    print(f'[rc {rc}]')
        lines = sys.stdin if args.commands == ['-'] else args.commands
        for line in lines:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            print(f'> {line}')
            rc, _ = a.cmd(line, echo=sys.stdout)
            if rc != 0:
                print(f'[rc {rc}]')
                if not args.keep_going:
                    return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
