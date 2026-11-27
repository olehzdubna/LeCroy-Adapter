# Finish-router step 1 (kpy): dump copper geometry + per-net connected components of the nets DRC reports unconnected.
# usage: finish_export.py board.kicad_pcb drc.json out.json
import sys, json, pcbnew
from pcbnew import ToMM, VECTOR2I
b = pcbnew.LoadBoard(sys.argv[1])
drc = json.load(open(sys.argv[2]))
LN = {pcbnew.F_Cu: 'F', pcbnew.In1_Cu: 'In1', pcbnew.In2_Cu: 'In2', pcbnew.B_Cu: 'B'}
ALL = ['F', 'In1', 'In2', 'B']
PWR = {'GND', '+5V', '+5V_BP', 'BBB_3V3', '+5V_FP', 'VBAT'}
todo = sorted({i['description'].split('[')[1].split(']')[0] for u in drc['unconnected_items'] for i in u['items']})

items, objs = [], []
for t in b.GetTracks():
    if t.GetClass() == 'PCB_VIA':
        p = t.GetPosition()
        items.append(dict(k='via', net=t.GetNetname(), x=ToMM(p.x), y=ToMM(p.y), r=ToMM(t.GetWidth(pcbnew.F_Cu)) / 2, L=ALL))
    elif t.GetClass() == 'PCB_TRACK':
        a, c = t.GetStart(), t.GetEnd()
        items.append(dict(k='seg', net=t.GetNetname(), x=ToMM(a.x), y=ToMM(a.y), x2=ToMM(c.x), y2=ToMM(c.y),
                          r=ToMM(t.GetWidth()) / 2, L=[LN[t.GetLayer()]]))
    else:
        continue
    objs.append(t)
for f in b.GetFootprints():
    for p in f.Pads():
        lay = [LN[l] for l in p.GetLayerSet().CuStack() if l in LN]
        c = p.GetPosition(); bb = p.GetBoundingBox()
        if not lay:                                    # NPTH: the hole blocks every layer
            items.append(dict(k='circ', net='', x=ToMM(c.x), y=ToMM(c.y), r=ToMM(p.GetDrillSize().x) / 2, L=ALL)); objs.append(None)
            continue
        circ = p.GetShape(pcbnew.F_Cu) == pcbnew.PAD_SHAPE_CIRCLE if hasattr(pcbnew, 'PAD_SHAPE_CIRCLE') else False
        if circ:
            items.append(dict(k='circ', net=p.GetNetname(), x=ToMM(c.x), y=ToMM(c.y), r=ToMM(bb.GetWidth()) / 2, L=lay))
        else:
            items.append(dict(k='rect', net=p.GetNetname(), x=ToMM(bb.GetCenter().x), y=ToMM(bb.GetCenter().y),
                              hw=ToMM(bb.GetWidth()) / 2, hh=ToMM(bb.GetHeight()) / 2, L=lay))
        items[-1]['ref'] = f'{f.GetReference()}.{p.GetNumber()}'
        objs.append(p)

def touch(i, j):
    """items i, j of one net share a layer and their copper meets"""
    a, c = items[i], items[j]
    if not set(a['L']) & set(c['L']): return False
    oa, oc = objs[i], objs[j]
    if oa is None or oc is None: return False
    pts = lambda it: [(it['x'], it['y'])] + ([(it['x2'], it['y2'])] if it['k'] == 'seg' else [])
    for (x, y), o in [(q, oc) for q in pts(a)] + [(q, oa) for q in pts(c)]:
        if o.HitTest(VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y)), 0): return True
    return False

nets = {}
for n in todo:
    idx = [i for i, it in enumerate(items) if it['net'] == n]
    par = {i: i for i in idx}
    def root(i):
        while par[i] != i: par[i] = par[par[i]]; i = par[i]
        return i
    plane = [i for i in idx if n == 'GND' and 'In1' in items[i]['L']]       # the In1 GND pour joins these
    for i in plane[1:]: par[root(i)] = root(plane[0])
    for a in range(len(idx)):
        for c in range(a + 1, len(idx)):
            if root(idx[a]) != root(idx[c]) and touch(idx[a], idx[c]): par[root(idx[a])] = root(idx[c])
    comps = {}
    for i in idx: comps.setdefault(root(i), []).append(i)
    cl = sorted(comps.values(), key=len)
    nets[n] = dict(pwr=n in PWR, comps=cl, plane=next((k for k, v in enumerate(cl) if plane and plane[0] in v), None))
    print(n, 'components', [len(v) for v in nets[n]['comps']])

poly = pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(poly, True)
ol = poly.Outline(0); outline = [(ToMM(ol.CPoint(k).x), ToMM(ol.CPoint(k).y)) for k in range(ol.PointCount())]
json.dump(dict(items=items, nets=nets, outline=outline, pwr=sorted(PWR)), open(sys.argv[3], 'w'))
