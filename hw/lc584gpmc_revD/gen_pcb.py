"""PCB placement for rev D (no routing): run with KiCad python, $KPY gen_pcb.py

Board 100 x 100 mm, corners (50, 50)-(150, 150), 4 layers.  Rev D mechanics (the LC584's shield, docs/12 §9):
  * J1 (DIN 41612 C96 male R/A, top side) along the bottom edge, hanging over it: board edge 5.3 mm from row a
    (the footprint's board-edge line, Harting), body 7.44 mm past the edge.  Rev C had the front face at the edge.
  * Bottom (B) side: the parts under the BBB.  Below the BBB's lower edge the bottom side is too close to the shield
    (the user, 2026-11-27), so the parts between the BBB and J1 are on the top (F) side, as are the LEDs D2 / D3
    (seen from the top).  Nothing else on the top side under the BBB: only J1, J2 and the BBB headers J7.
  * The BBB sits on the top side upside down (its P8/P9 sockets on our 2x23 male headers, ~11 mm up), Ethernet /
    DC-jack end up, overhanging the top edge by OVERHANG mm; its edge is >= 17.5 mm from J1 row c (the shield).
    BEAGLEBONEBLACK_FLIP is the user's footprint mirrored in local y: rotation 90 puts local +x (Ethernet end) up,
    P8 (B) is the column at x ~ 99, P9 (C) the column at the right edge.
  * Cut-out in the top edge over the part of the RJ45 (hanging down from the BBB) that is still over the board.
  * J2, right angle, on the left edge near the top, its opening toward the edge: the front panel is on that side.
TI TSSOP logic in rows above J1 (outputs toward J1), glue logic between the BBB headers, passives placed greedily
next to the pins they serve (autoplace.py from rev B).
Rev D1 (side cut-outs at J1, J8 on the top side, silkscreen labels) is made by revd1.py on the routed board; this script
still gives rev D."""
import sys, os, math, hashlib, uuid
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pcbnew
from pcbnew import VECTOR2I, FromMM, ToMM, EDA_ANGLE
import circuit as C
import autoplace as AP

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'lc584gpmc_placed.kicad_pcb')   # route.sh -> lc584gpmc.kicad_pcb
KFP = os.environ.get('KICAD10_FOOTPRINT_DIR', '/usr/share/kicad/footprints')
PLIB = os.path.join(HERE, 'lib', 'lc584gpmc.pretty')

def uid(*seed): return str(uuid.UUID(hashlib.md5('|'.join(map(str, seed)).encode()).hexdigest()))

X0, Y0, X1, Y1 = 50.0, 50.0, 150.0, 150.0
OVERHANG = 17.62                        # rev C 10 mm; rev D moves the BBB up 7.62 mm (3 pin pitches)
J1_EDGE = 5.3                           # board edge to J1 row a
BBX, BBY = X1 - 27.305, Y0 - OVERHANG + 43.18          # BBB centre (footprint origin), rotation 90
def bbb(lx, ly): return (round(BBX + ly, 3), round(BBY - lx, 3))
BBB_BOX = (BBX - 27.305, BBY - 43.18, BBX + 27.305, BBY + 43.18)
_r0, _r1 = bbb(22.86, -11.43), bbb(43.18, 6.35)         # RJ45 body in the (mirrored) footprint silk
NOTCH = (round(_r0[0] - 0.5, 2), Y0, round(_r1[0] + 0.5, 2), round(_r0[1] + 0.5, 2))

FIXED = {
    'J7': (BBX, BBY, 90, 'F'),          # BBB (footprint origin = BBB centre)
    'J1': (139.37, Y1 - J1_EDGE, 180, 'F'),   # DIN 41612 C96 R/A, row a 5.3 mm from the edge
    'J2': (63.78, 78.86, 180, 'F'),     # front panel IDC 2x10, right angle: rot 180 = opening toward the left edge
                                        # (shroud front at x 50.5), pins at x 61.2 / 63.8, y 56.0 .. 78.9, pin 1 bottom right
}
SIDE_DEFAULT = 'B'                      # rev D: placed parts on the bottom side, except below the BBB (side_of)
# targets for the placer (x, y, rotations, side); the placer takes the nearest free spot
# (x, y, rotation).  TSSOP rotation 270: input column (D / A) on top, output column (Q / B / Y) toward J1.
TARGET = {
    # AD-bus row between P8 (x ~ 99) and P9 (x ~ 147), low between the headers, over the BA columns of J1
    'U1': (105.0, 98.4, 270), 'U2': (113.6, 98.4, 270), 'U3': (122.2, 98.4, 270), 'U4': (130.9, 98.4, 270),
    'U5': (139.5, 98.4, 270),
    'U14': (128.0, 86.4, 0),            # CS5 decoder: register clocks for U3-U6 / U9
    # left of P8: STATUS (AD7..0) and CTRL high byte (AD15..8, panel lines toward J2)
    'U9': (88.0, 98.4, 270), 'U6': (78.0, 98.4, 270),
    # Intel -> Motorola glue next to the GPMC control pins (P8_7..10, P8_26 left, P9_11..13 right)
    'U15': (108.0, 60.4, 0), 'U16': (117.0, 60.4, 0), 'U17': (138.0, 60.4, 0),
    'U18': (108.0, 70.4, 0), 'U13': (117.0, 70.4, 0), 'U11': (126.0, 70.4, 0), 'U12': (135.0, 70.4, 0),
    'X1': (108.0, 80.4, 0), 'U19': (117.0, 80.4, 0), 'U26': (126.0, 80.4, 0),
    'U20': (138.0, 80.4, 180),          # BBB input buffer, next to P9 (WAIT, IRQs)
    'U24': (116.0, 88.4, 0),            # _BWT1..4 (U26 / U11 chain) -> J1 C15..C18
    # left: data transceivers over the BD columns, strobe driver over columns 22-23
    'U7': (68.0, 126.0, 270), 'U8': (77.0, 126.0, 270), 'U10': (87.0, 126.0, 270),
    # front-panel buffer next to J2, RTC / EEPROM / battery
    'U21': (72.0, 74.0, 180), 'U22': (72.0, 57.0, 0), 'U23': (84.0, 57.0, 0), 'J8': (91.0, 57.0, 0),
    'D2': (66.0, 92.0, 0), 'D3': (66.0, 95.0, 0), 'F2': (66.0, 88.0, 90),
}
# passives with a fixed spot (the rest go next to the pins they serve)
PTARGET = {'D1': (121.6, 133.0), 'F1': (128.6, 133.0), 'C25': (133.0, 128.0)}
PGAP = 0.8                              # passive courtyard to any other courtyard (mm)
J1_CLEAR = 1.27                         # keep this much free above J1's courtyard
LATCH_CLEAR = 3.5                       # no passives this far above the U1..U5 row (G_AD bus to the inputs)
IC_ROTS = (0, 90, 180, 270)             # ICs: rotation picked by wire length (see best_rot)
SIDE = {'D2': 'F', 'D3': 'F'}          # status LEDs, seen from the top side (left of the BBB)
def side_of(ref, y):
    """B under the BBB, F below its lower edge (shield clearance on the bottom side)"""
    return SIDE.get(ref) or ('F' if y > BBB_BOX[3] else SIDE_DEFAULT)
ROTS = {r: (t[2],) for r, t in TARGET.items()}
for r in TARGET:
    if r.startswith('U'): ROTS[r] = IC_ROTS
ROTS.update({'D2': (0, 90), 'D3': (0, 90), 'J8': (0, 90), 'F2': (90, 0)})

b = pcbnew.BOARD()
b.SetCopperLayerCount(4)
tb = b.GetTitleBlock(); tb.SetTitle('LC584 BBB GPMC board'); tb.SetRevision('D'); b.SetTitleBlock(tb)   # fab job file
ds = b.GetDesignSettings()
ds.SetCopperLayerCount(4)
ds.m_TrackMinWidth = FromMM(0.127); ds.m_ViasMinSize = FromMM(0.45); ds.m_MinThroughDrill = FromMM(0.25)
ds.m_MinResolvedSpokes = 1                      # GND pads also reach In1 by via
ds.m_MinClearance = FromMM(0.127); ds.m_CopperEdgeClearance = FromMM(0.3); ds.m_HoleClearance = FromMM(0.2)
NS = ds.m_NetSettings
def nclass(nc, clr, w, vd, vdr):
    nc.SetClearance(FromMM(clr)); nc.SetTrackWidth(FromMM(w)); nc.SetViaDiameter(FromMM(vd)); nc.SetViaDrill(FromMM(vdr))
    return nc
nclass(NS.GetDefaultNetclass(), 0.15, 0.2, 0.6, 0.3)
NS.SetNetclass('PWR', nclass(pcbnew.NETCLASS('PWR'), 0.2, 0.4, 0.7, 0.35))
for pat in ['+5V', '+5V_BP', 'BBB_3V3', '+5V_FP', 'GND', 'VBAT']:
    NS.SetNetclassPatternAssignment(pat, 'PWR')
b.SetLayerName(pcbnew.In1_Cu, 'In1.GND'); b.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)   # GND plane
b.SetLayerName(pcbnew.In2_Cu, 'In2.SIG')                                                  # signals + supply traces

def seg(layer, xa, ya, xb, yb, w=0.1):
    s = pcbnew.PCB_SHAPE(b, pcbnew.SHAPE_T_SEGMENT); s.SetStart(VECTOR2I(FromMM(xa), FromMM(ya)))
    s.SetEnd(VECTOR2I(FromMM(xb), FromMM(yb))); s.SetLayer(layer); s.SetWidth(FromMM(w)); b.Add(s)

nx0, _, nx1, ny1 = NOTCH
OUTLINE = [(X0, Y0), (nx0, Y0), (nx0, ny1), (nx1, ny1), (nx1, Y0), (X1, Y0), (X1, Y1), (X0, Y1)]
for i in range(len(OUTLINE)):
    (xa, ya), (xb, yb) = OUTLINE[i], OUTLINE[(i + 1) % len(OUTLINE)]
    seg(pcbnew.Edge_Cuts, xa, ya, xb, yb)
x0, y0, x1, y1 = BBB_BOX                     # BBB outline for reference
for (xa, ya, xb, yb) in ((x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)):
    seg(pcbnew.B_Fab, xa, ya, xb, yb, 0.15); seg(pcbnew.Dwgs_User, xa, ya, xb, yb, 0.15)
def note(text, x, y, layer=pcbnew.Dwgs_User, size=1.5):
    t = pcbnew.PCB_TEXT(b); t.SetText(text); t.SetPosition(VECTOR2I(FromMM(x), FromMM(y)))
    t.SetLayer(layer); t.SetTextSize(VECTOR2I(FromMM(size), FromMM(size))); b.Add(t)
note('BBB above the top side, upside down (Ethernet up)', BBX, 117.0)
note('LC584 BBB GPMC board rev D', 100.0, 47.0)

# ---- nets and footprints
netinfo = {}
def net(name):
    if name not in netinfo:
        ni = pcbnew.NETINFO_ITEM(b, name); b.Add(ni); netinfo[name] = ni
    return netinfo[name]
for n in sorted(C.nets()): net(n)

io = pcbnew.PCB_IO_KICAD_SEXPR()
fps = {}
for p in C.parts:
    lib, name = p['fp'].split(':')
    fp = io.FootprintLoad(PLIB if lib == 'lc584gpmc' else f'{KFP}/{lib}.pretty', name)
    fp.SetFPIDAsString(p['fp'])
    fp.SetReference(p['ref']); fp.SetValue(p['value'])
    fp.SetPath(pcbnew.KIID_PATH(f"/{uid('sheet', p['sheet'])}/{uid(p['ref'], 1)}"))
    fp.SetSheetname(p['sheet']); fp.SetSheetfile(f"{p['sheet']}.kicad_sch")
    for fld, val in (('MPN', p.get('mpn')), ('Digikey', p.get('dk'))):
        if val:
            fp.SetField(fld, val)
            for f_ in fp.GetFields():
                if f_.GetName() == fld: f_.SetVisible(False); f_.SetLayer(pcbnew.F_Fab)
    for pad in fp.Pads():
        n = p['pins'].get(pad.GetNumber())
        if n: pad.SetNet(net(n))
    b.Add(fp); fps[p['ref']] = fp

def setpos(fp, x, y, rot, side):
    fp.SetPosition(VECTOR2I(FromMM(x), FromMM(y)))
    if (side == 'B') != fp.IsFlipped(): fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    fp.SetOrientation(EDA_ANGLE(rot, pcbnew.DEGREES_T))
for ref, pl_ in FIXED.items(): setpos(fps[ref], *pl_)
for g_ in fps['J7'].GraphicalItems():            # BBB outline: it sits 11 mm above the board, so Fab, not silk
    if g_.GetLayer() == pcbnew.F_SilkS: g_.SetLayer(pcbnew.F_Fab)

def padxy(ref, num):
    p = [q for q in fps[ref].Pads() if q.GetNumber() == num][0].GetPosition()
    return (round(ToMM(p.x), 3), round(ToMM(p.y), 3))

print('BBB P8_1', padxy('J7', 'B1'), 'P8_46', padxy('J7', 'B46'), 'P9_1', padxy('J7', 'C1'), 'P9_46', padxy('J7', 'C46'))
print('J1 a1', padxy('J1', 'a1'), 'c32', padxy('J1', 'c32'))
bb = fps['J1'].GetBoundingBox(False, False)
print('J1 box', [round(ToMM(v), 2) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom())])

# ---- placer
holes = []
for n in ('M1', 'M2', 'M3', 'M4'):
    x, y = padxy('J7', n); holes.append((x, y, 3.6))
pl = AP.Placer(b, holes, edge=(X0, Y0, X1, Y1), margin=0.4)
for ref in FIXED:
    if ref != 'J7': pl.add_existing(fps[ref])        # J7: only its pins and holes block (keepouts below)
for side in ('F', 'B'):
    pl.keepouts[side].append((NOTCH[0] - 0.5, Y0, NOTCH[2] + 0.5, NOTCH[3] + 0.5))
bx0, by0, bx1, by1 = BBB_BOX                                                    # (rev C: BBB under the board)
for ref in FIXED:                                                                 # THT pads block both sides
    for pad in fps[ref].Pads():
        if pad.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH):
            bb = pad.GetBoundingBox()
            box = (ToMM(bb.GetLeft()) - 0.3, ToMM(bb.GetTop()) - 0.3, ToMM(bb.GetRight()) + 0.3, ToMM(bb.GetBottom()) + 0.3)
            pl.keepouts['F'].append(box); pl.keepouts['B'].append(box)
# 2x23 male headers (5.1 mm wide) stand on the top side over P8 / P9
for row in 'BC':
    xy = [padxy('J7', f'{row}{n}') for n in range(1, 47)]
    xs = [q[0] for q in xy]; ys = [q[1] for q in xy]
    pl.keepouts['F'].append((min(xs) - 1.6, min(ys) - 1.6, max(xs) + 1.6, max(ys) + 1.6))
_j2 = pl._box(fps['J2'])                                                          # IDC shroud body
pl.keepouts['F'].append((_j2[0] - 0.3, _j2[1] - 0.3, _j2[2] + 0.3, _j2[3] + 0.3))
_j1 = pl._box(fps['J1'])                                                          # keep a band above J1 free
for side in ('F', 'B'):
    pl.keepouts[side].append((_j1[0], _j1[1] - J1_CLEAR, _j1[2], _j1[1]))
pl.keepouts['F'].append(BBB_BOX)                                                  # top side: nothing under the BBB
pl.keepouts['B'].append((X0, BBB_BOX[3], X1, Y1))                                 # bottom side: nothing below it

def block_tht(fp):
    for pad in fp.Pads():
        if pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
            bb = pad.GetBoundingBox()
            box = (ToMM(bb.GetLeft()) - 0.3, ToMM(bb.GetTop()) - 0.3, ToMM(bb.GetRight()) + 0.3, ToMM(bb.GetBottom()) + 0.3)
            pl.keepouts['B' if not fp.IsFlipped() else 'F'].append(box)

# IC rotation by wire length: every IC at its target, then (twice) each IC takes the rotation that minimises the sum,
# over its signal pads, of the distance to the nearest other pad of the same net
POWER = {'GND', '+5V', '+5V_BP', 'BBB_3V3', '+5V_FP', 'VBAT'}
for ref, t in TARGET.items(): setpos(fps[ref], t[0], t[1], t[2], side_of(ref, t[1]))
by_net = {}
for ref in list(FIXED) + list(TARGET):
    for q in fps[ref].Pads():
        if q.GetNetname() and q.GetNetname() not in POWER: by_net.setdefault(q.GetNetname(), []).append((ref, q))
def wl(ref):
    tot = 0.0
    for q in fps[ref].Pads():
        o = [p for r_, p in by_net.get(q.GetNetname(), []) if r_ != ref]
        if o: tot += min((p.GetPosition() - q.GetPosition()).EuclideanNorm() for p in o)
    return ToMM(int(tot))
def best_rot(ref):
    best = None
    for rot in ROTS[ref]:
        fps[ref].SetOrientation(EDA_ANGLE(rot, pcbnew.DEGREES_T)); c = wl(ref)
        if best is None or c < best[1] - 0.5: best = (rot, c)
    fps[ref].SetOrientation(EDA_ANGLE(best[0], pcbnew.DEGREES_T)); return best[0]
for sweep in range(2):
    for ref in TARGET:
        if len(ROTS[ref]) > 1: best_rot(ref)
CHOSEN = {ref: int(round(fps[ref].GetOrientationDegrees())) % 360 for ref in TARGET}
print('IC rotations', {r: CHOSEN[r] for r in TARGET if r.startswith('U')})

failed = []
for ref in sorted(TARGET, key=lambda r: (not r.startswith('J'), r)):
    x, y = TARGET[ref][:2]
    side = side_of(ref, y)
    rots = ROTS.get(ref, (0, 90))
    if ref in CHOSEN and len(rots) > 1: rots = (CHOSEN[ref],) + tuple(r_ for r_ in rots if r_ != CHOSEN[ref])
    r = pl.place(fps[ref], x, y, side, rots, maxr=12.0)
    if r is None: failed.append(ref)
    else: block_tht(fps[ref])

# ---- channel swaps on the octal chips (chips.CHANNELS): each chip takes the channel order with the least total
# distance from its pins to their partners (connector pads if the net has any, else the nearest other pad).  A
# minimum-length assignment has no crossings.  Saved to swaps.json, which circuit.py applies (schematic follows).
import itertools, json
from chips import CHANNELS
PARTP = {p['ref']: p for p in C.parts}
def partner_d(net, ref, pad):
    if not net or net in POWER: return 0.0
    o = [q for r_, q in by_net.get(net, []) if r_ != ref]
    conn = [q for r_, q in by_net.get(net, []) if r_ in ('J1', 'J2', 'J7')]
    o = conn or o
    return min(ToMM(int((q.GetPosition() - pad.GetPosition()).EuclideanNorm())) for q in o) if o else 0.0
swaps = dict(C.SWAPS)          # earlier choices stay unless a better order is found
for ref in sorted(TARGET):
    p = PARTP[ref]
    if p['value'] not in CHANNELS: continue
    ch = CHANNELS[p['value']]; pad = {q.GetNumber(): q for q in fps[ref].Pads()}
    old = swaps.get(ref, list(range(8)))
    logical = [(p['pins'][ch[old[k]][0]], p['pins'][ch[old[k]][1]]) for k in range(8)]     # nets of logical channel k
    cost = [[partner_d(a, ref, pad[ch[j][0]]) + partner_d(y, ref, pad[ch[j][1]]) for j in range(8)] for a, y in logical]
    split = p['value'] == '74LVC244A' and p['pins']['1'] != p['pins']['19']
    perms = ([a + b for a in itertools.permutations(range(4)) for b in itertools.permutations(range(4, 8))] if split
             else itertools.permutations(range(8)))
    best = min(perms, key=lambda pm: sum(cost[k][pm[k]] for k in range(8)))
    before = sum(cost[k][old[k]] for k in range(8)); after = sum(cost[k][best[k]] for k in range(8))
    if after < before - 2.0:                    # small gains are not worth a scrambled schematic
        swaps[ref] = list(best)
        new = dict(p['pins'])
        for k, (a, y) in enumerate(logical):
            new[ch[best[k]][0]], new[ch[best[k]][1]] = a, y
        p['pins'] = new
        for num, q in pad.items():
            if new.get(num): q.SetNet(net(new[num]))
        print(f'swap {ref}: {before:.0f} -> {after:.0f} mm')
json.dump(swaps, open(os.path.join(HERE, 'swaps.json'), 'w'), indent=0)

# passives: next to the pin they serve, but not in the strip above the latch row: the G_AD bus comes down from J7
# into the latch inputs there, and a part in it (rev D: RN2) sealed U1.8 in on every layer
_lat = [pl._box(fps[r]) for r in ('U1', 'U2', 'U3', 'U4', 'U5')]
_ly = min(b_[1] for b_ in _lat)
pl.keepouts['B'].append((min(b_[0] for b_ in _lat), _ly - LATCH_CLEAR, max(b_[2] for b_ in _lat), _ly))
decap_of = {}
PART = {p['ref']: p for p in C.parts}
last_ic = None
for p in C.parts:
    if p['ref'].startswith(('U', 'X')): last_ic = p
    elif p['ref'].startswith('C') and p['value'] == '100nF' and last_ic and last_ic['sheet'] == p['sheet']:
        decap_of[p['ref']] = last_ic['ref']; last_ic = None
placed = set(FIXED) | (set(TARGET) - set(failed))
def anchor(p):
    if p['ref'] in PTARGET: return PTARGET[p['ref']]
    if p['ref'] in decap_of:
        ic = decap_of[p['ref']]; vcc = [k for k, v in PART[ic]['pins'].items() if v == p['pins']['1']]
        return padxy(ic, vcc[0]) if vcc else padxy(ic, '1')
    sig = [n for n in p['pins'].values() if n and n not in POWER]
    pts = [padxy(q.split('.')[0], q.split('.')[1]) for n in sig for q in C.nets()[n] if q.split('.')[0] in placed]
    if not pts: pts = [padxy(q.split('.')[0], q.split('.')[1]) for n in p['pins'].values() if n
                       for q in C.nets().get(n, []) if q.split('.')[0] in placed][:4]
    if not pts: return None
    return (sum(t[0] for t in pts) / len(pts), sum(t[1] for t in pts) / len(pts))
rest = [p for p in C.parts if p['ref'] not in placed]
rest.sort(key=lambda p: (0 if p['ref'].startswith(('F', 'D', 'C2')) and p['value'] in ('2A', 'SMBJ5.0A', '100uF') else
                         1 if p['ref'].startswith('RN') else 2, p['ref']))
for p in rest:
    t = anchor(p)
    if t is None: failed.append(p['ref']); continue
    ref = p['ref']
    side = side_of(ref, t[1])
    if pl.place(fps[ref], t[0], t[1], side, (0, 90), maxr=14.0, gap=PGAP) is None:
        if pl.place(fps[ref], t[0], t[1], side, (0, 90), maxr=40.0, gap=PGAP) is None: failed.append(ref)
    placed.add(ref)
print('placed', len(placed), 'of', len(C.parts), 'failed', failed)

# ---- In1 = GND plane; every SMD GND pad gets a short stub + via to it (Freerouting does not add plane vias itself)
def zone(netname, layer, pts, prio, conn=pcbnew.ZONE_CONNECTION_FULL):
    z = pcbnew.ZONE(b); z.SetLayer(layer); z.SetNet(net(netname)); z.SetAssignedPriority(prio)
    z.SetLocalClearance(FromMM(0.25)); z.SetMinThickness(FromMM(0.25)); z.SetPadConnection(conn); z.SetZoneName(netname)
    ol = z.Outline(); ol.NewOutline()
    for x, y in pts: ol.Append(FromMM(x), FromMM(y))
    b.Add(z); return z
zone('GND', pcbnew.In1_Cu, OUTLINE, 0)
inner = pcbnew.SHAPE_POLY_SET(); inner.NewOutline()
for x, y in OUTLINE: inner.Append(FromMM(x), FromMM(y))
inner.Deflate(FromMM(0.8), pcbnew.CORNER_STRATEGY_CHAMFER_ALL_CORNERS, FromMM(0.01))
VD, VDR, CL = 0.6, 0.3, 0.22          # GND is in class PWR: 0.2 mm clearance (+ margin)
allpads = [q for f in b.GetFootprints() for q in f.Pads()]
newv, newt = [], []
def clear(pt, nc, r):
    for q in allpads:
        if q.GetNetCode() != nc and q.HitTest(pt, FromMM(r + CL)): return False
    for v in newv:
        if (v.GetPosition() - pt).EuclideanNorm() < FromMM(VD + CL): return False
    for t in newt:
        if t.GetNetCode() != nc and t.HitTest(pt, FromMM(r + CL)): return False
    return True
def stub_ok(a, c, nc, layer):
    for k in range(1, 12):
        pt = VECTOR2I(int(a.x + (c.x - a.x) * k / 12), int(a.y + (c.y - a.y) * k / 12))
        for q in allpads:
            if q.GetNetCode() != nc and q.IsOnLayer(layer) and q.HitTest(pt, FromMM(0.15 + CL)): return False
        for t in newt:
            if t.GetNetCode() != nc and t.GetLayer() == layer and t.HitTest(pt, FromMM(0.15 + CL)): return False
    return True
fan_ok, skipped = 0, []
for f in b.GetFootprints():
    for q in f.Pads():
        if q.GetNetname() != 'GND' or q.GetAttribute() != pcbnew.PAD_ATTRIB_SMD: continue
        layer = pcbnew.B_Cu if f.IsFlipped() else pcbnew.F_Cu
        c = q.GetPosition(); fc = f.GetPosition()
        base = math.degrees(math.atan2(c.y - fc.y, c.x - fc.x)) if (c - fc).EuclideanNorm() > FromMM(0.3) else 0
        sz = q.GetSize(); r0 = max(ToMM(sz.x), ToMM(sz.y)) / 2
        if abs(sz.x - sz.y) > FromMM(0.1):    # long pad: leave along its own axis, away from the body (mid-row pads)
            ax = -q.GetOrientation().AsDegrees() + (0 if sz.x > sz.y else 90)
            base = ax if math.cos(math.radians(ax - base)) >= 0 else ax + 180
        done = False
        for d in [r0 + VD / 2 + 0.2 + 0.1 * k for k in range(14)]:
            for da in (0, 30, -30, 60, -60, 90, -90, 120, -120, 150, -150, 180):
                a = math.radians(base + da)
                pt = VECTOR2I(int(c.x + FromMM(d * math.cos(a))), int(c.y + FromMM(d * math.sin(a))))
                if not inner.Contains(pt) or not clear(pt, q.GetNetCode(), VD / 2) or not stub_ok(c, pt, q.GetNetCode(), layer): continue
                v = pcbnew.PCB_VIA(b); v.SetPosition(pt); v.SetWidth(FromMM(VD)); v.SetDrill(FromMM(VDR)); v.SetNet(q.GetNet()); b.Add(v)
                t = pcbnew.PCB_TRACK(b); t.SetStart(c); t.SetEnd(pt); t.SetLayer(layer); t.SetWidth(FromMM(0.3)); t.SetNet(q.GetNet()); b.Add(t)
                newv.append(v); newt.append(t); done = True; break
            if done: break
        if done: fan_ok += 1
        else: skipped.append(f'{f.GetReference()}.{q.GetNumber()}')
print('GND vias', fan_ok, 'left to the router', skipped)
b.Save(OUT)
print('saved', OUT)
def set_erc_rules():
    """bus-member local labels share names with global labels on purpose (the bus's global label carries them)"""
    import json
    pro = os.path.join(HERE, 'lc584gpmc.kicad_pro')
    p = json.load(open(pro))
    p.setdefault('erc', {}).setdefault('rule_severities', {})['same_local_global_label'] = 'ignore'
    json.dump(p, open(pro, 'w'), indent=2)
set_erc_rules()   # pcbnew rewrote the project file

