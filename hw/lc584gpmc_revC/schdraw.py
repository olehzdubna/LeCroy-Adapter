"""Schematic drawing for gen_sch.py: placed symbols, power symbols, labels, buses and an A* wire router on the
1.27 mm grid.  Wires never overlap and only cross other nets at right angles through straight runs.  Every
connection is made at wire end points (T-connections are split and get a junction dot), so KiCad sees exactly
the connections drawn.  check() recomputes connectivity from the drawn primitives against the netlist."""
import heapq, uuid, hashlib
from schlib import xform, out_dir, PROJ

G = 1.27
STEP = {0: (1, 0), 90: (0, -1), 180: (-1, 0), 270: (0, 1)}     # schematic angle -> grid step (y down)
OPP = {0: 180, 180: 0, 90: 270, 270: 90}
BEND, CROSS, HALO, NEAR = 8, 5, 1, 3

def uid(*seed): return str(uuid.UUID(hashlib.md5('|'.join(map(str, seed)).encode()).hexdigest()))
def node(x, y): return (round(x / G), round(y / G))
def mm(n): return (round(n[0] * G, 4), round(n[1] * G, 4))
def axis(d): return 'h' if d in (0, 180) else 'v'
def text_w(t, size=1.27): return len(t) * size * 0.92 + 0.5
def dirof(a, b): return {v: k for k, v in STEP.items()}[(b[0] - a[0], b[1] - a[1])]

class Placed:
    def __init__(self, part, sym, unit, x, y, rot):
        self.part, self.sym, self.unit, self.x, self.y, self.rot = part, sym, unit, x, y, rot
        self.ref = part['ref']
        self.refpos = self.valpos = None; self.hide_value = False
    def pin(self, num):
        for p in self.sym.pins(self.unit):
            if p['num'] == num:
                x, y = xform(self.x, self.y, self.rot, p['x'], p['y'])
                return x, y, out_dir(self.rot, p['ang'])
        raise KeyError(f'{self.ref} unit {self.unit} has no pin {num}')
    def pintype(self, num): return [p for p in self.sym.pins(self.unit) if p['num'] == num][0]['type']
    def pins(self): return [p['num'] for p in self.sym.pins(self.unit)]
    def net(self, num): return self.part['pins'].get(num, '')
    def bbox(self):
        x0, y0, x1, y1 = self.sym.units[self.unit]['bbox']
        pts = [xform(self.x, self.y, self.rot, a, b) for a in (x0, x1) for b in (y0, y1)]
        return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)

class Sheet:
    def __init__(self, key, title, paper, size):
        self.key, self.title, self.paper = key, title, paper
        self.W, self.H = size
        self.placed, self.power, self.labels, self.ncs, self.texts = [], [], [], [], []
        self.buses, self.entries = [], []
        self.edges = {}            # (n1, n2) sorted -> net
        self.nets_at = {}          # node -> {net: set of directions of its edges at this node}
        self.block = {}            # node -> '#' (keep out) or net (connection point of that net)
        self.halo = set()
        self.pinpos = {}           # node -> (ref, num, net)
        self.netpins = {}          # net -> [(node, outdir, ref, num)]
        self.done = set()          # (ref, num) already terminated
        self.ports = {}            # net -> [(node, wire direction)]
        self.failed = []
        self.notes = []

    # ---------------------------------------------------------------- symbols
    def place(self, part, sym, unit, x, y, rot=0, refpos=None, valpos=None, hide_value=False):
        P = Placed(part, sym, unit, x, y, rot)
        P.refpos, P.valpos, P.hide_value = refpos, valpos, hide_value
        self.placed.append(P)
        bx0, by0, bx1, by1 = P.bbox()
        n0, n1 = node(bx0, by0), node(bx1, by1)
        for i in range(n0[0], n1[0] + 1):
            for j in range(n0[1], n1[1] + 1):
                self.block[(i, j)] = '#'
        for i in range(n0[0] - 1, n1[0] + 2):
            for j in range(n0[1] - 1, n1[1] + 2):
                self.halo.add((i, j))
        for num in P.pins():
            x, y, d = P.pin(num)
            n = node(x, y)
            assert n not in self.pinpos, (self.key, P.ref, num, 'pin on top of', self.pinpos[n])
            net = P.net(num)
            self.pinpos[n] = (P.ref, num, net)
            self.block[n] = net or '#'
            if net: self.netpins.setdefault(net, []).append((n, d, P.ref, num))
        if not (P.sym.refat and P.rot == 0 and P.sym.units[P.unit]['body'][2] - P.sym.units[P.unit]['body'][0] < 20
                and abs(P.sym.refat[0]) < 0.1):      # stock gates carry their text inside the body
            self._block_text(*self.ref_xy(P), len(P.ref) + 1)
            if not hide_value: self._block_text(*self.val_xy(P), len(part['value']))
        return P

    def _body(self, P):
        x0, y0, x1, y1 = P.sym.units[P.unit]['body']
        pts = [xform(P.x, P.y, P.rot, a, b) for a in (x0, x1) for b in (y0, y1)]
        return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)

    def _two_pin_vertical(self, P):
        ps = P.sym.pins(P.unit)
        return len(ps) == 2 and all(abs(p['x']) < 0.01 for p in ps) and P.rot in (0, 180)

    def ref_xy(self, P):
        """(x, y, justify) of the reference text"""
        if P.refpos: return P.refpos if len(P.refpos) == 3 else tuple(P.refpos) + ('',)
        x0, y0, x1, y1 = self._body(P)
        if self._two_pin_vertical(P): return round(x1 + 1.0, 2), round((y0 + y1) / 2 - 0.9, 2), 'left'
        if P.sym.refat and P.rot == 0: return xform(P.x, P.y, 0, *P.sym.refat) + ('',)
        return round((x0 + x1) / 2, 2), round(y0 - 1.27, 2), ''

    def val_xy(self, P):
        if P.valpos: return P.valpos if len(P.valpos) == 3 else tuple(P.valpos) + ('',)
        x0, y0, x1, y1 = self._body(P)
        if self._two_pin_vertical(P): return round(x1 + 1.0, 2), round((y0 + y1) / 2 + 0.9, 2), 'left'
        if P.sym.valat and P.rot == 0: return xform(P.x, P.y, 0, *P.sym.valat) + ('',)
        return round((x0 + x1) / 2, 2), round(y1 + 1.27, 2), ''

    def _rect_nodes(self, x0, y0, x1, y1):
        a, b = node(min(x0, x1) - 0.3, min(y0, y1) - 0.3), node(max(x0, x1) + 0.3, max(y0, y1) + 0.3)
        return [(i, j) for i in range(a[0], b[0] + 1) for j in range(a[1], b[1] + 1)]

    def _block_text(self, x, y, just, nchar, size=1.27):
        w = nchar * size * 0.92
        xa, xb = (x, x + w) if just == 'left' else (x - w / 2, x + w / 2)
        for n in self._rect_nodes(xa, y - size / 2, xb, y + size / 2):
            self.block.setdefault(n, '#')

    # ---------------------------------------------------------------- wires
    def add_path(self, net, nodes):
        for a, b in zip(nodes, nodes[1:]):
            k = (min(a, b), max(a, b))
            assert self.edges.get(k, net) == net, (self.key, net, self.edges.get(k), mm(a), mm(b))
            self.edges[k] = net
            self.nets_at.setdefault(a, {}).setdefault(net, set()).add(dirof(a, b))
            self.nets_at.setdefault(b, {}).setdefault(net, set()).add(dirof(b, a))
        for n in nodes: self._verify(n)

    def _verify(self, n):
        """two nets may share a node only as a straight right-angle crossing away from any connection point"""
        nets = self.nets_at.get(n, {})
        if len(nets) < 2: return
        ok = len(nets) == 2 and n not in self.pinpos and all(
            len(ds) == 2 and len({axis(q) for q in ds}) == 1 for ds in nets.values()) and \
            len({axis(next(iter(ds))) for ds in nets.values()}) == 2
        assert ok, (self.key, 'wires of', sorted(nets), 'meet at', mm(n))

    def line(self, net, pts):
        """manual wire through mm points (horizontal / vertical runs)"""
        ns = []
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            a, b = node(x0, y0), node(x1, y1)
            assert a[0] == b[0] or a[1] == b[1], pts
            n = max(abs(b[0] - a[0]), abs(b[1] - a[1]))
            dx, dy = (b[0] - a[0]) // n, (b[1] - a[1]) // n
            seg = [(a[0] + dx * k, a[1] + dy * k) for k in range(n + 1)]
            ns += seg if not ns else seg[1:]
        self.add_path(net, ns)
        return ns

    def stub(self, n, d, length):
        dx, dy = STEP[d]
        return [(n[0] + dx * k, n[1] + dy * k) for k in range(length + 1)]

    # ---------------------------------------------------------------- labels, power, no-connects
    def label(self, net, n, d, kind, shape='passive'):
        """label with its connection point at node n; the text runs in direction d"""
        self.labels.append((kind, net, n, d, shape))
        self.block[n] = net
        w = text_w(net) + (2.6 if kind == 'global' else 0.3)
        x, y = mm(n); dx, dy = STEP[d]
        if d in (0, 180):
            rect = (x + dx * 0.6, y - (1.6 if kind == 'global' else 1.9), x + dx * w, y + (1.6 if kind == 'global' else -0.3))
        else:
            rect = (x - (1.6 if kind == 'global' else 1.9), y + dy * 0.6, x + (1.6 if kind == 'global' else -0.3), y + dy * w)
        for q in self._rect_nodes(*rect):
            if q != n: self.block.setdefault(q, '#')

    def power_sym(self, net, n, d):
        self.power.append((net, n, d))
        self.block[n] = net
        x, y = mm(n); dx, dy = STEP[d]
        L = 2.6 + (0 if net == 'GND' else (text_w(net, 1.0) + 1.0 if d in (0, 180) else 1.6))
        wid = 1.6 if (net == 'GND' or d in (90, 270)) else 1.6
        if d in (0, 180): rect = (x + dx * 0.6, y - wid, x + dx * L, y + wid)
        else:
            half = max(wid, text_w(net, 1.0) / 2 if net != 'GND' else 0)
            rect = (x - half, y + dy * 0.6, x + half, y + dy * L)
        for q in self._rect_nodes(*rect):
            if q != n: self.block.setdefault(q, '#')

    def nc(self, n):
        self.ncs.append(n); self.block[n] = '#'

    def text(self, s, x, y, size=2.0, bold=True):
        self.texts.append((s, x, y, size, bold))
        for q in self._rect_nodes(x, y - size, x + text_w(s, size), y + 0.4): self.block.setdefault(q, '#')

    def frame(self, x0, y0, x1, y1, title=None):
        """dashed box around a functional block (graphics only)"""
        self.notes.append((x0, y0, x1, y1))
        if title: self.text(title, x0 + 1.27, y0 + 3.3, 1.8)

    # ---------------------------------------------------------------- terminations
    def term(self, P, num, kind, length=2, shape='passive'):
        """short stub from a pin ending in a label ('local' / 'global') or a power symbol ('power')"""
        x, y, d = P.pin(num); n = node(x, y); net = P.net(num)
        if kind == 'power' and length == 0:
            self.power_sym(net, n, d)
        else:
            ns = self.stub(n, d, length)
            self.add_path(net, ns)
            for q in ns[1:-1]: self.block[q] = net
            if kind == 'power': self.power_sym(net, ns[-1], d)
            else: self.label(net, ns[-1], d, kind, shape)
        self.done.add((P.ref, num))

    def power_pins(self, P, power_nets):
        """power symbols on the power pins of a placed unit; neighbouring pins on one side share a bar + one symbol"""
        groups = {}
        for num in P.pins():
            net = P.net(num)
            if net not in power_nets or (P.ref, num) in self.done: continue
            x, y, d = P.pin(num)
            groups.setdefault((net, d), []).append((node(x, y), num))
        for (net, d), lst in groups.items():
            along = 1 if d in (0, 180) else 0               # coordinate index along the side
            lst.sort(key=lambda t: t[0][along])
            side_pins = {node(*P.pin(q)[:2]) for q in P.pins() if P.pin(q)[2] == d}
            runs = [[lst[0]]]
            for t in lst[1:]:
                a, b = runs[-1][-1][0], t[0]
                between = [q for q in side_pins if q[1 - along] == a[1 - along] and a[along] < q[along] < b[along]]
                if b[along] - a[along] <= 4 and b[1 - along] == a[1 - along] and not between:
                    runs[-1].append(t)
                else: runs.append([t])
            for run in runs:
                if len(run) == 1:
                    (n, num), = run
                    vertical_ok = (d == 90 and net != 'GND') or (d == 270 and net == 'GND')
                    if vertical_ok:
                        self.term(P, num, 'power', 0)
                    elif d in (0, 180):
                        # side pin: stub, then the symbol upright (supplies) / hanging (GND) if there is room
                        up = 270 if net == 'GND' else 90
                        dy = STEP[up][1]
                        crowd = [q for q in side_pins if q[0] == n[0] and 0 < (q[1] - n[1]) * dy <= 3]
                        if crowd:
                            self.term(P, num, 'power', 2)
                        else:
                            ns = self.stub(n, d, 2) + []
                            ns += self.stub(ns[-1], up, 1)[1:]
                            self.add_path(net, ns)
                            for q in ns[1:-1]: self.block[q] = net
                            self.power_sym(net, ns[-1], up); self.done.add((P.ref, num))
                    else:
                        self.term(P, num, 'power', 2)
                    continue
                ends = []
                for (n, num) in run:
                    ns = self.stub(n, d, 2); self.add_path(net, ns)
                    self.block[ns[1]] = net; ends.append(ns[-1]); self.done.add((P.ref, num))
                bar = sorted(ends, key=lambda q: q[along])
                self.line(net, [mm(bar[0]), mm(bar[-1])])
                # symbol: GND at the lower / right end, supplies at the upper / left end
                if d in (0, 180):
                    tip = bar[-1] if net == 'GND' else bar[0]
                    ns = self.stub(tip, 270 if net == 'GND' else 90, 1); self.add_path(net, ns)
                    self.power_sym(net, ns[-1], 270 if net == 'GND' else 90)
                else:
                    tip = bar[-1] if d == 0 or net == 'GND' else bar[0]
                    self.power_sym(net, tip, d)

    def port(self, net, x, y, d, shape='passive'):
        """global label at (x, y); the wire leaves it in direction d (the label body points the other way)"""
        n = node(x, y)
        self.label(net, n, OPP[d], 'global', shape)
        self.ports.setdefault(net, []).append((n, d))

    # ---------------------------------------------------------------- buses
    def bus(self, name, pts, label_at=None, label_dir=90, shape='bidirectional'):
        """bus line through mm points; wires may cross it at right angles (it is a pseudo-net '__bus')"""
        self.line('__bus' + name, pts)
        self.buses.append(pts)
        if label_at:
            n = node(*label_at)
            self.label(name, n, label_dir, 'global', shape)
            self.labels[-1] = ('busglobal',) + self.labels[-1][1:]

    def bus_pins(self, P, nums, bus_x):
        """wires from pins on one side to a vertical bus at bus_x, with 45-degree entries and local labels"""
        for num in nums:
            x, y, d = P.pin(num)
            net = P.net(num)
            n0 = node(x, y); bx = round(bus_x / G)
            s = 1 if bx > n0[0] else -1
            end = (bx - 2 * s, n0[1])
            ns = [(i, n0[1]) for i in range(n0[0], end[0] + s, s)]
            self.add_path(net, ns)
            for q in ns[1:]: self.block[q] = net
            self.entries.append((end, (2 * s, -2)))
            self.block[(end[0] + s, end[1] - 1)] = '#'
            self.block[(end[0] + 2 * s, end[1] - 2)] = '#'
            self.labels.append(('buslocal', net, end, 180 if s > 0 else 0, 'passive'))
            self.done.add((P.ref, num))

    # ---------------------------------------------------------------- router
    def _region(self, nodes, margin):
        xs = [n[0] for n in nodes]; ys = [n[1] for n in nodes]
        return (max(min(xs) - margin, 6), max(min(ys) - margin, 6),
                min(max(xs) + margin, int(self.W / G) - 6), min(max(ys) + margin, int(self.H / G) - 6))

    def _astar(self, net, src, sdir, targets, tdirs, region, tree):
        x0, y0, x1, y1 = region
        tx = [t[0] for t in targets]; ty = [t[1] for t in targets]
        bx0, bx1, by0, by1 = min(tx), max(tx), min(ty), max(ty)
        def h(n): return max(bx0 - n[0], 0, n[0] - bx1) + max(by0 - n[1], 0, n[1] - by1)
        dist = {(src, None): 0}; prev = {}
        pq = [(h(src), 0, src, None)]
        cnt = 0
        while pq:
            f, g, cur, din = heapq.heappop(pq)
            if g > dist.get((cur, din), 1e18): continue
            if cur in targets and cur != src:
                path = [cur]; st = (cur, din)
                while st in prev:
                    st = prev[st]; path.append(st[0])
                return path[::-1]
            cnt += 1
            if cnt > 300000: return None
            crossing = any(k != net for k in self.nets_at.get(cur, {}))
            for d, (dx, dy) in STEP.items():
                if din is not None and d == OPP[din]: continue
                if cur == src and d != sdir: continue
                if crossing and d != din: continue
                nxt = (cur[0] + dx, cur[1] + dy)
                if not (x0 <= nxt[0] <= x1 and y0 <= nxt[1] <= y1): continue
                ist = nxt in targets
                b = self.block.get(nxt)
                if b is not None and (b != net or not ist): continue      # keep-out, other net, own non-target
                if ist and tdirs.get(nxt) is not None and d != tdirs[nxt]: continue
                k = (min(cur, nxt), max(cur, nxt))
                if k in self.edges or k in tree['edges']: continue
                if nxt in tree['nodes'] and not ist: continue
                cost = 1
                occ = {kk: v for kk, v in self.nets_at.get(nxt, {}).items() if kk != net}
                if occ:                                                    # cross another wire at right angles
                    if ist or len(occ) > 1 or b is not None: continue
                    dirs = next(iter(occ.values()))
                    perp = 'v' if axis(d) == 'h' else 'h'
                    if len(dirs) != 2 or any(axis(q) != perp for q in dirs): continue
                    cost += CROSS
                if din is not None and d != din: cost += BEND
                if nxt in self.halo: cost += HALO
                px, py = (0, 1) if d in (0, 180) else (1, 0)
                for s in (1, -1):
                    nb = self.nets_at.get((nxt[0] + px * s, nxt[1] + py * s), {})
                    if any(kk != net and any(axis(q) == axis(d) for q in v) for kk, v in nb.items()): cost += NEAR
                ng = g + cost
                if ng < dist.get((nxt, d), 1e18):
                    dist[(nxt, d)] = ng; prev[(nxt, d)] = (cur, din)
                    heapq.heappush(pq, (ng + h(nxt), ng, nxt, d))
        return None

    def route(self, net, pins, ports, margin=25):
        """wire the given pins [(node, outdir)] and ports of `net` together; commits only on success.
        Without ports, existing wires of the net on the sheet (a label stub) form the initial tree."""
        tree = {'nodes': set(), 'edges': set(), 'deg': {}}
        if not ports:
            for k, v in self.edges.items():
                if v == net:
                    tree['edges'].add(k)
                    for q in k: tree['nodes'].add(q)
        terms = pins + ports
        if len(terms) + (1 if tree['nodes'] else 0) < 2: return False
        allnodes = [t[0] for t in terms] + list(tree['nodes'])
        paths = []
        def run(src, sdir, tg, td):
            for m in (margin, 60, 400):
                p = self._astar(net, src, sdir, tg, td, self._region(allnodes, m), tree)
                if p: return p
            return None
        rest = list(terms)
        if not tree['nodes']:
            first = ports[0] if ports else max(pins, key=lambda t: 0)
            rest.remove(first)
            rest.sort(key=lambda t: abs(t[0][0] - first[0][0]) + abs(t[0][1] - first[0][1]))
            tgt = rest.pop(0)
            p = run(first[0], first[1], {tgt[0]}, {tgt[0]: OPP[tgt[1]]})
            if not p: return False
            self._grow(tree, p, paths)
        while rest:
            rest.sort(key=lambda t: min(abs(t[0][0] - q[0]) + abs(t[0][1] - q[1]) for q in tree['nodes']))
            t = rest.pop(0)
            tg = {q for q in tree['nodes'] if q not in self.pinpos and q not in self.port_nodes(net)
                  and self._deg(tree, q) < 3 and not any(lb[2] == q for lb in self.labels)
                  and not any(pw[1] == q for pw in self.power)}
            if not tg: return False
            p = run(t[0], t[1], tg, {})
            if not p: return False
            self._grow(tree, p, paths)
        for p in paths: self.add_path(net, p)
        return True

    def _deg(self, tree, q):
        return len([k for k in tree['edges'] if q in k])

    def port_nodes(self, net): return {n for n, _ in self.ports.get(net, [])}

    def _grow(self, tree, path, paths):
        for a, b in zip(path, path[1:]):
            tree['edges'].add((min(a, b), max(a, b)))
        tree['nodes'].update(path)
        paths.append(path)

    # ---------------------------------------------------------------- build
    def build(self, power_nets, scope, shape_of, route_nets=(), stub=2):
        """power pins -> power symbols; nets in route_nets are wired (global ones need a port() or get a label stub
        on one pin first); every other pin gets a short stub with a label.  Unused pins get a no-connect flag."""
        for P in self.placed:
            self.power_pins(P, power_nets)
            for num in P.pins():
                if not P.net(num) and P.pintype(num) != 'no_connect' and (P.ref, num) not in self.done:
                    x, y, d = P.pin(num); self.nc(node(x, y)); self.done.add((P.ref, num))
        rset = [n for n in route_nets if n not in power_nets]
        # label stubs first (they are obstacles for the router)
        for P in self.placed:
            for num in P.pins():
                net = P.net(num)
                if (P.ref, num) in self.done or not net or net in rset: continue
                self.term(P, num, scope(net), stub, shape_of(net))
        # global routed nets without a port: label stub on the driving pin (or the first one)
        for net in rset:
            if scope(net) != 'global' or net in self.ports: continue
            cand = [(n, d, ref, num) for (n, d, ref, num) in self.netpins.get(net, []) if (ref, num) not in self.done]
            if len(cand) < 2: continue
            P = None
            for c in sorted(cand, key=lambda c: 0 if self._ptype(c[2], c[3]) in ('output', 'tri_state') else 1):
                P = self._find(c[2], c[3]); break
            self.term(P, c[3], 'global', 3, shape_of(net))
        for net in rset:
            pins = [(n, d, ref, num) for (n, d, ref, num) in self.netpins.get(net, []) if (ref, num) not in self.done]
            ports = self.ports.get(net, [])
            # every port (global label) gets the pins nearest to it: one wired cluster per label
            clusters = [(list(), [pt]) for pt in ports] or [(list(), [])]
            for pn in pins:
                k = min(range(len(clusters)), key=lambda i: abs(pn[0][0] - ports[i][0][0]) + abs(pn[0][1] - ports[i][0][1])) if ports else 0
                clusters[k][0].append(pn)
            for cl_pins, cl_ports in clusters:
                if len(cl_pins) + len(cl_ports) < 2 and not (cl_pins and not cl_ports and any(v == net for v in self.edges.values())):
                    if cl_ports and not cl_pins: self.failed.append(net + ' (port without pins)')
                    continue
                ok = self.route(net, [(n, d) for n, d, _, _ in cl_pins], cl_ports)
                if not ok:
                    self.failed.append(net)
                    for pt in cl_ports:       # drop the dangling port label, fall back to labels
                        self.labels = [l for l in self.labels if not (l[1] == net and l[2] == pt[0])]
                    for (n, d, ref, num) in cl_pins:
                        self.term(self._find(ref, num), num, scope(net), stub, shape_of(net))
                else:
                    for (n, d, ref, num) in cl_pins: self.done.add((ref, num))
        self.name_nets([n for n in rset if scope(n) == 'local' and n not in self.failed])

    def name_nets(self, nets):
        """put a local label on a horizontal run of each wired net that has no label yet (keeps the net name)"""
        for net in nets:
            wired = {q for q, nn in self.nets_at.items() if net in nn}
            if any(l[1] == net and l[2] in wired for l in self.labels): continue
            runs = [(a, b) for (nn, a, b) in self.segments() if nn == net and a[1] == b[1]]
            need = int(text_w(net) / G) + 2
            best = None
            for a, b in sorted(runs, key=lambda r: -abs(r[1][0] - r[0][0])):
                x0, x1 = min(a[0], b[0]), max(a[0], b[0])
                for xs in range(x0 + 1, x1):
                    span = [(x, a[1] - k) for x in range(xs, xs + need) for k in (1, 2)]
                    if all(self.block.get(q) is None and q not in self.nets_at for q in span) and \
                            (xs, a[1]) not in self.pinpos and len(self.nets_at.get((xs, a[1]), {})) == 1:
                        best = (xs, a[1]); break
                if best: break
            if not best and runs:
                a, b = runs[0]; best = (min(a[0], b[0]) + 1, a[1]) if abs(a[0] - b[0]) > 1 else None
            if best:
                self.labels.append(('local', net, best, 0, 'passive'))
                for q in [(x, best[1] - k) for x in range(best[0], best[0] + need) for k in (1, 2)]:
                    self.block.setdefault(q, '#')

    def _find(self, ref, num):
        for P in self.placed:
            if P.ref == ref and num in P.pins(): return P
    def _ptype(self, ref, num): return self._find(ref, num).pintype(num)

    # ---------------------------------------------------------------- output
    def segments(self):
        """merge unit edges into straight wires, split at every connection point"""
        special = set(self.pinpos) | {l[2] for l in self.labels} | {p[1] for p in self.power} | {e[0] for e in self.entries}
        out = []
        seen = set()
        for k, net in self.edges.items():
            if k in seen or net.startswith('__'): continue
            a, b = k; d = dirof(a, b)
            # walk backwards from a, forwards from b while straight, same net, degree 2, not special
            def ext(n, dd):
                while True:
                    if n in special: return n
                    ds = self.nets_at.get(n, {}).get(net, set())
                    if ds != {dd, OPP[dd]}: return n
                    nx = (n[0] + STEP[dd][0], n[1] + STEP[dd][1]); seen.add((min(n, nx), max(n, nx))); n = nx
            seen.add(k)
            s = ext(a, OPP[d]); e = ext(b, d)
            out.append((net, s, e))
        return out

    def junction_nodes(self):
        j = []
        for n, nets in self.nets_at.items():
            for net, ds in nets.items():
                if net.startswith('__'): continue
                c = len(ds) + (1 if n in self.pinpos else 0) + (1 if any(e[0] == n for e in self.entries) else 0)
                if c >= 3: j.append(n)
        return j
