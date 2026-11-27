"""Symbol handling for gen_sch.py: load stock KiCad symbols (renamed into the project library) or build block symbols,
and expose per-unit pin geometry and body outlines for placement and wire routing."""
import os, re, math

KLIB = os.environ.get('KICAD10_SYMBOL_DIR', '/usr/share/kicad/symbols')
PROJ = 'lc584gpmc'

def snap(v, g=1.27): return round(round(v / g) * g, 4)

# ------------------------------------------------------------------ tiny s-expression parser
def parse(s):
    tok = re.findall(r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+', s)
    st = [[]]
    for t in tok:
        if t == '(':
            st.append([])
        elif t == ')':
            x = st.pop(); st[-1].append(x)
        else:
            st[-1].append(t)
    return st[0][0]

def find(node, key):
    return [c for c in node if isinstance(c, list) and c and c[0] == key]

def unq(s): return s[1:-1] if s.startswith('"') else s

ANG_VEC = {0: (1, 0), 90: (0, 1), 180: (-1, 0), 270: (0, -1)}      # symbol coordinates, y up

class Sym:
    """A library symbol.  units[u] = dict(pins=[...], bbox=(x0, y0, x1, y1)) in symbol coordinates (y up).
    Unit 0 items are common to every unit and already merged in.  pin: num, name, x, y, ang, len, type."""
    def __init__(self, lib_id, text, units, power=False, refat=None, valat=None):
        self.lib_id, self.text, self.units, self.power = lib_id, text, units, power
        self.refat, self.valat = refat, valat          # stock Reference / Value positions (symbol coordinates)
        self.nunits = max(units)
    def unit_of(self, num):
        for u, d in self.units.items():
            if any(p['num'] == num for p in d['pins']): return u
        raise KeyError(f'{self.lib_id}: no pin {num}')
    def pins(self, unit): return self.units[unit]['pins']

def _geom(tree):
    """unit -> (pins, list of points of graphics); styles 0/1 only (no De Morgan)"""
    units = {}
    for sub in find(tree, 'symbol'):
        m = re.match(r'.*_(\d+)_(\d+)$', unq(sub[1]))
        u, style = int(m.group(1)), int(m.group(2))
        if style > 1: continue
        pins, pts = units.setdefault(u, ([], []))
        for p in find(sub, 'pin'):
            at = find(p, 'at')[0]; ln = find(p, 'length'); ln = float(ln[0][1]) if ln else 2.54
            pins.append(dict(num=unq(find(p, 'number')[0][1]), name=unq(find(p, 'name')[0][1]), x=float(at[1]),
                             y=float(at[2]), ang=int(float(at[3])) % 360, len=ln, type=p[1]))
        for g in sub[2:]:
            if not isinstance(g, list) or g[0] in ('pin', 'text'): continue
            if g[0] == 'circle':
                c = find(g, 'center')[0]; r = float(find(g, 'radius')[0][1])
                pts += [(float(c[1]) - r, float(c[2]) - r), (float(c[1]) + r, float(c[2]) + r)]
                continue
            for k in ('start', 'end', 'mid', 'center'):
                for e in find(g, k): pts.append((float(e[1]), float(e[2])))
            for pl in find(g, 'pts'):
                for e in find(pl, 'xy'): pts.append((float(e[1]), float(e[2])))
    out = {}
    common = units.pop(0, ([], []))
    if not units: units = {1: ([], [])}
    for u, (pins, pts) in units.items():
        allp = pins + common[0]; allpts = pts + common[1]
        xs = [q[0] for q in allpts]; ys = [q[1] for q in allpts]
        for p in allp:
            dx, dy = ANG_VEC[p['ang']]
            xs += [p['x'], p['x'] + dx * p['len']]; ys += [p['y'], p['y'] + dy * p['len']]
        bx = [q[0] for q in allpts] or [0]; by = [q[1] for q in allpts] or [0]
        out[u] = dict(pins=allp, bbox=(min(xs), min(ys), max(xs), max(ys)) if xs else (-1.27, -1.27, 1.27, 1.27),
                      body=(min(bx), min(by), max(bx), max(by)))
    return out

def _prop_at(tree, name):
    for p in find(tree, 'property'):
        if unq(p[1]) == name:
            at = find(p, 'at')[0]; return float(at[1]), float(at[2])
    return None

def load_stock(lib_id, new_name, value=None):
    """Copy a stock symbol into the project library as PROJ:new_name (resolving `extends`)."""
    lib, name = lib_id.split(':')
    txt = open(f'{KLIB}/{lib}.kicad_symdir/{name}.kicad_sym').read()
    m = re.search(r'\(extends "([^"]+)"\)', txt)
    if m:
        name = m.group(1)
        txt = open(f'{KLIB}/{lib}.kicad_symdir/{name}.kicad_sym').read()
    i = txt.index('(symbol "'); body = txt[i:txt.rindex(')')].rstrip()
    body = body.replace(f'(symbol "{name}_', f'(symbol "{new_name}_')
    body = body.replace(f'(symbol "{name}"', f'(symbol "{PROJ}:{new_name}"', 1)
    body = re.sub(r'\(property "Value" "[^"]*"', f'(property "Value" "{value or new_name}"', body, count=1)
    tree = parse(body)
    return Sym(f'{PROJ}:{new_name}', body, _geom(tree), power='(power' in body[:300],
               refat=_prop_at(tree, 'Reference'), valat=_prop_at(tree, 'Value'))

# ------------------------------------------------------------------ block symbols
def _pin(num, name, x, y, ang, etype, length=2.54):
    esc = name.replace('"', "'")
    return (f'(pin {etype} line (at {x} {y} {ang}) (length {length})'
            f' (name "{esc}" (effects (font (size 1.016 1.016))))'
            f' (number "{num}" (effects (font (size 1.016 1.016)))))')

def make_block(name, ref, units, value=None, hide_names=False):
    """units: list of dict(left=[], right=[], top=[], bottom=[]); pin = (num, name, etype). Left/right pins on a
    2.54 grid, top/bottom pins centred."""
    lib_id = f'{PROJ}:{name}'
    out = [f'(symbol "{lib_id}" (pin_names (offset 0.762){" (hide yes)" if hide_names else ""}) (exclude_from_sim no) (in_bom yes) (on_board yes)',
           f'  (property "Reference" "{ref}" (at 0 2.54 0) (effects (font (size 1.27 1.27))))',
           f'  (property "Value" "{value or name}" (at 0 0 0) (effects (font (size 1.27 1.27))))',
           '  (property "Footprint" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
           '  (property "Datasheet" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
           '  (property "Description" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))']
    for u, d in enumerate(units, 1):
        left, right, top, bot = d.get('left', []), d.get('right', []), d.get('top', []), d.get('bottom', [])
        n = max(len(left), len(right), 1)
        wl = max([len(p[1]) for p in left] + [3]); wr = max([len(p[1]) for p in right] + [3])
        w = max(10.16, snap((wl + wr) * 0.95 + 5.08, 5.08), 10.16 * max(len(top), len(bot)) + 5.08,
                15.24 if top and (left or right) else 0)
        w = snap(w, 5.08)
        ytop = snap((n - 1) * 2.54 / 2, 2.54); ybot = ytop - (n - 1) * 2.54
        body = [f'  (symbol "{name}_{u}_1"',
                f'    (rectangle (start {-w / 2} {ytop + 2.54}) (end {w / 2} {ybot - 2.54})'
                f' (stroke (width 0.254) (type default)) (fill (type background)))']
        for side, lst in ((0, left), (1, right)):
            for k, (num, pn, et) in enumerate(lst):
                x = -w / 2 - 2.54 if side == 0 else w / 2 + 2.54
                body.append('    ' + _pin(num, pn, round(x, 4), round(ytop - k * 2.54, 4), 0 if side == 0 else 180, et))
        for side, lst in ((0, top), (1, bot)):
            for k, (num, pn, et) in enumerate(lst):
                x = snap((k - (len(lst) - 1) / 2) * 10.16, 2.54)
                y = ytop + 5.08 if side == 0 else ybot - 5.08
                body.append('    ' + _pin(num, pn, x, round(y, 4), 270 if side == 0 else 90, et))
        body.append('  )')
        out += body
    out.append(')')
    text = '\n'.join(out)
    return Sym(lib_id, text, _geom(parse(text)))

# ------------------------------------------------------------------ placement geometry (schematic coordinates, y down)
def xform(sx, sy, rot, px, py):
    a = math.radians(rot)
    qx = px * math.cos(a) - py * math.sin(a); qy = px * math.sin(a) + py * math.cos(a)
    return round(sx + qx, 4), round(sy - qy, 4)

def out_dir(rot, ang):
    """schematic angle (0 right, 90 up, 180 left, 270 down) pointing from a pin's connection point away from the body"""
    return (ang + rot + 180) % 360
