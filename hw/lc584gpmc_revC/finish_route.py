# Finish-router step 2 (python3 + numpy): grid A* over F / In2 / B with through vias, for the few connections Freerouting
# leaves open.  Obstacles = all other-net copper inflated by class clearance; GND islands end on a new via (In1 plane).
# usage: finish_route.py fin.json out.json [first,nets]   (writes out.json.failed: pads that found no path)
import sys, json, math, heapq
import numpy as np
from scipy import ndimage

D = json.load(open(sys.argv[1]))
H = 0.05                                   # grid pitch, mm
X0, Y0, X1, Y1 = 50.0, 50.0, 150.0, 150.0
NX, NY = int(round((X1 - X0) / H)) + 1, int(round((Y1 - Y0) / H)) + 1
RL = ['F', 'In2', 'B']                     # routing layers (In1 = GND plane)
CLR_SIG, CLR_PWR, EDGE, MARGIN = 0.15, 0.2, 0.3, 0.04
VIA_R, VIA_DRILL, HOLE_CLR = 0.3, 0.3, 0.25
W = {'sig': 0.2, 'pwr': 0.4, 'gnd': 0.3}
PWR = set(D['pwr'])
items = D['items']
gx = X0 + H * np.arange(NX); gy = Y0 + H * np.arange(NY)

def window(x0, y0, x1, y1):
    i0, i1 = max(0, int((x0 - X0) / H)), min(NX, int((x1 - X0) / H) + 2)
    j0, j1 = max(0, int((y0 - Y0) / H)), min(NY, int((y1 - Y0) / H) + 2)
    return i0, i1, j0, j1

def dist(it, i0, i1, j0, j1):
    """distance from grid points in the window to the item's copper (0 inside)"""
    xs = gx[i0:i1][None, :]; ys = gy[j0:j1][:, None]
    if it['k'] == 'seg':
        ax, ay, bx, by = it['x'], it['y'], it['x2'], it['y2']
        dx, dy = bx - ax, by - ay; ll = dx * dx + dy * dy
        t = np.clip(((xs - ax) * dx + (ys - ay) * dy) / ll, 0, 1) if ll > 0 else 0 * xs
        return np.maximum(np.hypot(xs - ax - t * dx, ys - ay - t * dy) - it['r'], 0)
    if it['k'] in ('via', 'circ'):
        return np.maximum(np.hypot(xs - it['x'], ys - it['y']) - it['r'], 0)
    return np.hypot(np.maximum(abs(xs - it['x']) - it['hw'], 0), np.maximum(abs(ys - it['y']) - it['hh'], 0))

def extent(it):
    if it['k'] == 'seg':
        return (min(it['x'], it['x2']) - it['r'], min(it['y'], it['y2']) - it['r'], max(it['x'], it['x2']) + it['r'], max(it['y'], it['y2']) + it['r'])
    if it['k'] == 'rect': return (it['x'] - it['hw'], it['y'] - it['hh'], it['x'] + it['hw'], it['y'] + it['hh'])
    return (it['x'] - it['r'], it['y'] - it['r'], it['x'] + it['r'], it['y'] + it['r'])

# inside-board mask -> distance to the edge
ol = D['outline']
yy, xx = np.meshgrid(gy, gx, indexing='ij'); inside = np.zeros((NY, NX), bool)
for k in range(len(ol)):                                  # even-odd ray casting
    (xa, ya), (xb, yb) = ol[k], ol[(k + 1) % len(ol)]
    if ya == yb: continue
    m = ((ya > yy) != (yb > yy)) & (xx < xa + (yy - ya) * (xb - xa) / (yb - ya))
    inside ^= m
edge_d = ndimage.distance_transform_edt(inside) * H

class Maps:
    """blocked[layer] for a track of width w of class cls; via_ok for a via of the same net"""
    def __init__(self, net, w):
        self.net, self.w = net, w
        mine = 'pwr' if net in PWR else 'sig'
        self.blk = {l: edge_d < EDGE + w / 2 + MARGIN for l in RL}
        self.via_bad = edge_d < EDGE + VIA_R + MARGIN
        for it in items: self.add(it, mine)
    def add(self, it, mine):
        if it['net'] == self.net:                      # own net: only drill-to-drill spacing for new vias
            if it['k'] in ('via', 'circ') and len(it['L']) == 4:
                hr = 0.15 if it['k'] == 'via' else it['r'] * 0.6
                e = VIA_DRILL / 2 + hr + HOLE_CLR + MARGIN; i0, i1, j0, j1 = window(it['x'] - e, it['y'] - e, it['x'] + e, it['y'] + e)
                self.via_bad[j0:j1, i0:i1] |= np.hypot(gx[i0:i1][None, :] - it['x'], gy[j0:j1][:, None] - it['y']) < e
            return
        clr = CLR_PWR if (mine == 'pwr' or it['net'] in PWR) else CLR_SIG
        e = clr + max(self.w / 2, VIA_R) + MARGIN
        x0, y0, x1, y1 = extent(it); i0, i1, j0, j1 = window(x0 - e, y0 - e, x1 + e, y1 + e)
        d = dist(it, i0, i1, j0, j1)
        for l in it['L']:
            if l in self.blk: self.blk[l][j0:j1, i0:i1] |= d < clr + self.w / 2 + MARGIN
        if it['L']:
            self.via_bad[j0:j1, i0:i1] |= d < clr + VIA_R + MARGIN

def comp_cells(idx, layers_only=None):
    """grid cells (per routing layer) that lie on the copper of the given items"""
    m = {l: np.zeros((NY, NX), bool) for l in RL}
    for k in idx:
        it = items[k]; x0, y0, x1, y1 = extent(it); i0, i1, j0, j1 = window(x0, y0, x1, y1)
        d = dist(dict(it, r=max(it.get('r', 0) - 0.05, 0.03)) if it['k'] != 'rect' else
                 dict(it, hw=max(it['hw'] - 0.05, 0.01), hh=max(it['hh'] - 0.05, 0.01)), i0, i1, j0, j1)
        for l in it['L']:
            if l in m: m[l][j0:j1, i0:i1] |= d <= 0
    return m

DIRS = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
def astar(mp, src, dst, via_target=False, maxexp=4_000_000, turns=True):
    """src/dst: {layer: bool grid}.  via_target: any via-able cell counts as destination (GND -> In1)."""
    LIx = {l: k for k, l in enumerate(RL)}
    tgt = np.zeros((NY, NX), bool)
    for l in RL: tgt |= dst[l]
    if via_target: tgt |= ~mp.via_bad
    hmap = 1.6 * ndimage.distance_transform_edt(~tgt) * H if tgt.any() else np.zeros((NY, NX))
    openq, g, came = [], {}, {}
    for l in RL:
        js, is_ = np.nonzero(src[l] & ~mp.blk[l])
        for j, i in zip(js, is_):
            s = (LIx[l], j, i, 8); g[s] = 0.0; came[s] = None
            heapq.heappush(openq, (hmap[j, i], 0.0, s))
    VIA_COST, TURN = 1.5, 0.08
    n = 0
    while openq:
        f, gc, s = heapq.heappop(openq)
        if gc > g.get(s, 1e9): continue
        L, j, i, d = s; l = RL[L]
        if (dst[l][j, i] and gc > 0) or (via_target and not mp.via_bad[j, i] and gc > 0.6):
            path = []
            while s is not None: path.append(s); s = came[s]
            return path[::-1], n
        n += 1
        if n > maxexp: break
        for k, (di, dj) in enumerate(DIRS):
            ii, jj = i + di, j + dj
            if not (0 <= ii < NX and 0 <= jj < NY) or mp.blk[l][jj, ii]: continue
            if di and dj and (mp.blk[l][j, ii] or mp.blk[l][jj, i]): continue
            step = H * (1.4142 if di and dj else 1.0)
            turn = 0 if d == 8 or not turns else min((k - d) % 8, (d - k) % 8) * TURN
            ns = (L, jj, ii, k if turns else 8); ng = gc + step + turn
            if ng < g.get(ns, 1e9):
                g[ns] = ng; came[ns] = s; heapq.heappush(openq, (ng + hmap[jj, ii], ng, ns))
        if not mp.via_bad[j, i]:
            for L2 in range(len(RL)):
                if L2 == L or mp.blk[RL[L2]][j, i]: continue
                ns = (L2, j, i, 8); ng = gc + VIA_COST
                if ng < g.get(ns, 1e9):
                    g[ns] = ng; came[ns] = s; heapq.heappush(openq, (ng + hmap[j, i], ng, ns))
    return None, n

def seg_clear(blk, a, b):
    """octilinear grid segment a->b (i, j) free of blocked cells"""
    di, dj = b[0] - a[0], b[1] - a[1]; n = max(abs(di), abs(dj))
    if n == 0: return True
    si, sj = (di > 0) - (di < 0), (dj > 0) - (dj < 0)
    i, j = a
    for _ in range(n):
        if si and sj and (blk[j, i + si] or blk[j + sj, i]): return False
        i += si; j += sj
        if blk[j, i]: return False
    return True

def links(a, b):
    """ways to join a and b with one octilinear segment or a straight+diagonal pair"""
    di, dj = b[0] - a[0], b[1] - a[1]
    if di == 0 or dj == 0 or abs(di) == abs(dj): return [[]]
    m = min(abs(di), abs(dj)); si, sj = (di > 0) - (di < 0), (dj > 0) - (dj < 0)
    return [[(a[0] + si * m, a[1] + sj * m)], [(b[0] - si * m, b[1] - sj * m)]]

def smooth(cells, blk):
    out, k = [cells[0]], 0
    while k < len(cells) - 1:
        for m in range(min(len(cells) - 1, k + 600), k, -1):
            ok = None
            for mid in links(cells[k], cells[m]):
                q = [cells[k]] + mid + [cells[m]]
                if all(seg_clear(blk, q[t], q[t + 1]) for t in range(len(q) - 1)): ok = mid; break
            if ok is not None or m == k + 1:
                out += (ok or []) + [cells[m]]; k = m; break
    return out

def to_copper(path, net, w, end_via, mp=None):
    """grid path -> merged segments + vias"""
    segs, vias = [], []
    pts = [(RL[L], round(X0 + i * H, 4), round(Y0 + j * H, 4)) for L, j, i, d in path]
    run = [pts[0]]
    def flush():
        if len(run) < 2: return
        # merge collinear points
        out = [run[0]]
        for p in run[1:]:
            if len(out) >= 2:
                (_, ax, ay), (_, bx, by) = out[-2], out[-1]
                if abs((bx - ax) * (p[2] - by) - (by - ay) * (p[1] - bx)) < 1e-9: out[-1] = p; continue
            out.append(p)
        for a, c in zip(out, out[1:]): segs.append(dict(k='seg', net=net, x=a[1], y=a[2], x2=c[1], y2=c[2], r=w / 2, L=[a[0]]))
    if mp is not None:                                   # straighten each single-layer run
        runs, cur = [], [path[0]]
        for p in path[1:]:
            if p[0] != cur[-1][0]: runs.append(cur); cur = [p]
            else: cur.append(p)
        runs.append(cur); path = []
        for r in runs:
            L = r[0][0]; cells = smooth([(int(i), int(j)) for _, j, i, _ in r], mp.blk[RL[L]])
            path += [(L, j, i, 8) for i, j in cells]
        pts = [(RL[L], round(X0 + i * H, 4), round(Y0 + j * H, 4)) for L, j, i, d in path]
        run = [pts[0]]
    for p in pts[1:]:
        if p[0] != run[-1][0]:
            flush(); vias.append(dict(k='via', net=net, x=p[1], y=p[2], r=VIA_R, L=['F', 'In1', 'In2', 'B'])); run = [p]
        else: run.append(p)
    flush()
    if end_via: vias.append(dict(k='via', net=net, x=pts[-1][1], y=pts[-1][2], r=VIA_R, L=['F', 'In1', 'In2', 'B']))
    return segs, vias

added, report, failed = [], [], []
FIRST = sys.argv[3].split(',') if len(sys.argv) > 3 and sys.argv[3] else []
order = [n for n in FIRST if n in D['nets']] + [n for n in D['nets'] if n not in FIRST]
for net in order:
    nd = D['nets'][net]
    comps = [list(c) for c in nd['comps']]             # sorted by size; the last one (or the GND plane) is the main body
    kind = 'gnd' if net == 'GND' else 'pwr' if net in PWR else 'sig'
    widths = [W[kind]] + ([0.3, 0.25] if kind == 'pwr' else [0.15] if kind == 'sig' else [0.25])
    for src in comps[:-1]:
        others = [k for k, it in enumerate(items) if it['net'] == net and k not in set(src)]
        res = None
        for w in widths:
            mp = Maps(net, w)
            for turns in (True, False):                # without direction states the search space is 9x smaller
                path, n = astar(mp, comp_cells(src), comp_cells(others), via_target=(kind == 'gnd'), turns=turns,
                                maxexp=4_000_000 if turns else 12_000_000)
                if path: break
            if path: res = (w, path, n); break
            report.append(f'{net}: no path at w={w} ({n} expanded)')
        if not res:
            report.append(f'{net}: FAILED from {items[src[0]].get("ref", src[0])}'); print(report[-1], flush=True)
            failed.append(dict(net=net, x=items[src[0]]['x'], y=items[src[0]]['y'], L=items[src[0]]['L'])); continue
        w, path, n = res
        L, j, i, _ = path[-1]
        end_via = kind == 'gnd' and not comp_cells(others)[RL[L]][j, i]
        segs, vias = to_copper(path, net, w, end_via, mp)
        items.extend(segs + vias); added += segs + vias
        report.append(f'{net}: routed w={w} {len(segs)} segs {len(vias)} vias, {n} expanded'); print(report[-1], flush=True)
json.dump(added, open(sys.argv[2], 'w')); json.dump(failed, open(sys.argv[2] + '.failed', 'w'))
print('\n'.join(report))
