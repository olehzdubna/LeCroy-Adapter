# Finish-router step 3 (kpy): add the tracks/vias from finish_route.py to the board.
# usage: finish_apply.py in.kicad_pcb fin_out.json out.kicad_pcb
import sys, json, pcbnew
from pcbnew import FromMM, VECTOR2I
b = pcbnew.LoadBoard(sys.argv[1])
LAY = {'F': pcbnew.F_Cu, 'In2': pcbnew.In2_Cu, 'B': pcbnew.B_Cu}
P = lambda x, y: VECTOR2I(FromMM(x), FromMM(y))
n = 0
for it in json.load(open(sys.argv[2])):
    net = b.FindNet(it['net'])
    if it['k'] == 'via':
        v = pcbnew.PCB_VIA(b); v.SetPosition(P(it['x'], it['y'])); v.SetWidth(FromMM(2 * it['r'])); v.SetDrill(FromMM(0.3))
        v.SetNet(net); b.Add(v)
    else:
        t = pcbnew.PCB_TRACK(b); t.SetStart(P(it['x'], it['y'])); t.SetEnd(P(it['x2'], it['y2'])); t.SetWidth(FromMM(2 * it['r']))
        t.SetLayer(LAY[it['L'][0]]); t.SetNet(net); b.Add(t)
    n += 1
b.Save(sys.argv[3]); print('added', n)
