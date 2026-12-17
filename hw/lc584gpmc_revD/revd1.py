"""Rev D -> rev D1 on the routed board (no re-placement, no re-routing): run with KiCad python, $KPY revd1.py

  $KPY revd1.py [in.kicad_pcb [out.kicad_pcb]]      default: lc584gpmc.kicad_pcb in place; it must say rev D

Rev D1 (the user, 2026-12-14):
  * Two cut-outs, 3 mm wide, in the left and right edges, 30 mm up from the bottom edge (y 120-150). There the
    board is 94 mm wide, the length of J1. Nothing but the GND pours was in those strips.
  * J8 (battery, JST PH vertical) on the top side.  Flipped and turned 180 degrees, so its pads stay where they were
    (pin 1 VBAT at x 91, pin 2 GND at x 93) and the routing is unchanged; the housing moves 1.1 mm toward J1.
  * Silkscreen: the U14 and U26 labels lay on top of each other between the two chips, and R3, R18, C20 and U1 had
    theirs on the BBB header pads.  U26 now sits above its chip, U14 below its own, R3 above, R18 below, C20 above and
    U1 above its chip.  R6 moves to the left of R6, so that R18's label has room below R18.
  * Silkscreen clean-up (asked for after that): the 38 other labels that lay on a pad, on another label or on a
    silkscreen line go next to their parts (CLEANUP; found by a search for clear spots, U13, C18 and U23 by hand).
    C17 and R17 have no room for 1 mm text and are 0.8 mm high.
J1's silkscreen outline is trimmed to the new edges. The zones are refilled for the new outline."""
import sys, os
import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I, EDA_ANGLE

HERE = os.path.dirname(os.path.abspath(__file__))
IN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'lc584gpmc.kicad_pcb')
OUT = sys.argv[2] if len(sys.argv) > 2 else IN

X0, Y0, X1, Y1 = 50.0, 50.0, 150.0, 150.0
CUT_W, CUT_H = 3.0, 30.0                # side cut-outs: width, height up from the bottom edge
YC = Y1 - CUT_H
LABELS = {                              # reference label: x, y, angle (board coordinates; bottom-side text is mirrored)
    'U26': (126.0, 76.75, 0), 'U14': (128.0, 90.05, 0),
    'R3': (94.75, 83.7, 0), 'R6': (91.2, 90.3, 90), 'R18': (94.6, 92.6, 0),
    'U1': (105.0, 93.6, 0), 'C20': (142.9, 75.0, 0),
    'J8': (87.2, 57.5, 90),             # top side, left of the housing
}
CLEANUP = {                             # the other labels on a pad, another label or a silkscreen line (rev D DRC):
                                        # x, y, angle[, text size when 0.8 mm]
    'C6': (77.57, 92.6, 0), 'C7': (71.75, 133.17, 0), 'C8': (78.07, 131.5, 0), 'C9': (92.15, 131.27, 0),
    'C10': (125.75, 62.45, 90), 'C11': (131.9, 63.6, 90), 'C12': (121.37, 65.5, 90), 'C14': (101.93, 63.75, 90),
    'C16': (134.75, 54.33, 0), 'C17': (108.0, 77.85, 0, 0.8), 'C18': (120.25, 77.5, 0), 'C19': (102.58, 77.8, 90),
    'C21': (84.9, 90.85, 90), 'C22': (65.93, 64.3, 90), 'C24': (66.45, 75.55, 90), 'C27': (90.75, 107.54, 0),
    'C28': (108.25, 85.4, 90), 'F1': (129.3, 136.14, 0), 'R4': (138.23, 74.8, 0), 'R5': (108.95, 53.23, 0),
    'R7': (113.28, 66.0, 0), 'R8': (129.15, 61.88, 0), 'R10': (87.85, 106.3, 90), 'R11': (60.3, 54.0, 0),
    'R12': (84.05, 51.65, 0), 'R14': (78.45, 90.5, 0), 'R15': (83.9, 108.8, 90), 'R17': (105.95, 87.1, 90, 0.8),
    'RN8': (94.35, 105.49, 0), 'RN10': (71.05, 67.8, 0), 'RN13': (54.7, 73.35, 0), 'U3': (122.2, 93.61, 0),
    'U13': (117.0, 74.1, 0), 'U18': (103.21, 70.4, 90), 'U19': (119.99, 80.4, 90), 'U21': (77.55, 73.75, 0),
    'U23': (84.2, 53.45, 0), 'U24': (122.14, 88.4, 90),
}

b = pcbnew.LoadBoard(IN)
tb = b.GetTitleBlock()
assert tb.GetRevision() == 'D', f'expected a rev D board, found rev {tb.GetRevision()!r}'
tb.SetRevision('D1'); b.SetTitleBlock(tb)

# ---- outline: the left, bottom and right edges become the stepped ones
def mm(p): return (round(ToMM(p.x), 3), round(ToMM(p.y), 3))
OLD = {frozenset({(X0, Y1), (X0, Y0)}), frozenset({(X1, Y1), (X0, Y1)}), frozenset({(X1, Y0), (X1, Y1)})}
gone = [d for d in b.GetDrawings()
        if d.GetLayer() == pcbnew.Edge_Cuts and frozenset({mm(d.GetStart()), mm(d.GetEnd())}) in OLD]
assert len(gone) == 3, f'found {len(gone)} of the 3 edge segments'
for d in gone: b.Remove(d)
NEW = [(X0, Y0), (X0, YC), (X0 + CUT_W, YC), (X0 + CUT_W, Y1), (X1 - CUT_W, Y1), (X1 - CUT_W, YC), (X1, YC), (X1, Y0)]
for (xa, ya), (xb, yb) in zip(NEW, NEW[1:]):
    s = pcbnew.PCB_SHAPE(b, pcbnew.SHAPE_T_SEGMENT); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(FromMM(0.1))
    s.SetStart(VECTOR2I(FromMM(xa), FromMM(ya))); s.SetEnd(VECTOR2I(FromMM(xb), FromMM(yb))); b.Add(s)

# J1's flanges are 94 mm wide (its F.Fab outline, x 53-147), so its silkscreen outline, 0.26 mm outside them, now lies
# off the board: drop the two short sides and end the long ones 0.25 mm inside the new edges
j1 = b.FindFootprintByReference('J1')
for g in list(j1.GraphicalItems()):
    if g.GetLayer() != pcbnew.F_SilkS or not isinstance(g, pcbnew.PCB_SHAPE): continue
    (xa, ya), (xb, yb) = mm(g.GetStart()), mm(g.GetEnd())
    if xa == xb and xa in (52.74, 147.26): j1.Remove(g); continue
    for end, x in ((g.SetStart, xa), (g.SetEnd, xb)):
        if x in (52.74, 147.26): end(VECTOR2I(FromMM(X0 + CUT_W + 0.25 if x < 100 else X1 - CUT_W - 0.25), FromMM(ya)))

# ---- J8 to the top side, pads in place
j8 = b.FindFootprintByReference('J8')
pads0 = {p.GetNumber(): mm(p.GetPosition()) for p in j8.Pads()}
assert j8.IsFlipped(), 'J8 is already on the top side'
j8.Flip(j8.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
j8.SetOrientation(j8.GetOrientation() + EDA_ANGLE(180, pcbnew.DEGREES_T))   # the flip mirrored the pin row
pads1 = {p.GetNumber(): mm(p.GetPosition()) for p in j8.Pads()}
assert pads1 == pads0, (pads0, pads1)

# ---- reference labels
for ref, (x, y, a, *size) in list(LABELS.items()) + list(CLEANUP.items()):
    t = b.FindFootprintByReference(ref).Reference()
    t.SetPosition(VECTOR2I(FromMM(x), FromMM(y))); t.SetTextAngle(EDA_ANGLE(a, pcbnew.DEGREES_T))
    if size:
        t.SetTextSize(VECTOR2I(FromMM(size[0]), FromMM(size[0]))); t.SetTextThickness(FromMM(0.12))

pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(OUT)
print('rev D1 written to', OUT, '| J8 pads', pads1)
