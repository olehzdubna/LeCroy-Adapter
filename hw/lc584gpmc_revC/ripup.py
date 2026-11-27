# Rip-up for the finisher: around each pad the finisher could not leave, remove other-net signal copper (whole
# pad-to-pad track runs: segments + vias reachable without passing a pad) within R mm on the pad's layers.
# usage: ripup.py in.kicad_pcb failed.json out.kicad_pcb   -> prints the ripped nets (comma list, for finish_route FIRST)
import sys, json, pcbnew
from pcbnew import FromMM, VECTOR2I
R = 1.5
POWER = {'GND', '+5V', '+5V_BP', 'BBB_3V3', '+5V_FP', 'VBAT'}
LN = {'F': pcbnew.F_Cu, 'In2': pcbnew.In2_Cu, 'B': pcbnew.B_Cu, 'In1': pcbnew.In1_Cu}
b = pcbnew.LoadBoard(sys.argv[1])
fails = json.load(open(sys.argv[2]))
tracks = list(b.GetTracks())
U = lambda t: t.m_Uuid.AsString()
pads = [q for f in b.GetFootprints() for q in f.Pads()]
def at_pad(pt, net):
    return any(q.GetNetname() == net and q.HitTest(pt, 0) for q in pads)
kill, nets = {}, set()
for f in fails:
    c = VECTOR2I(FromMM(f['x']), FromMM(f['y'])); lays = {LN[l] for l in f['L']}
    seeds = [t for t in tracks if t.GetNetname() not in POWER and t.GetNetname() != f['net'] and
             (t.GetClass() == 'PCB_VIA' or t.GetLayer() in lays) and t.HitTest(c, FromMM(R))]
    for s in seeds:                                  # grow along the run, stop at pads
        net = s.GetNetname(); nets.add(net); todo = [s]
        while todo:
            t = todo.pop()
            if U(t) in kill: continue
            kill[U(t)] = t
            ends = [t.GetPosition()] if t.GetClass() == 'PCB_VIA' else [t.GetStart(), t.GetEnd()]
            for e in ends:
                if at_pad(e, net) and t.GetClass() != 'PCB_VIA': continue
                for o in tracks:
                    if o.GetNetname() != net or U(o) in kill: continue
                    if o.GetClass() == 'PCB_VIA':
                        if (o.GetPosition() - e).EuclideanNorm() < o.GetWidth(pcbnew.F_Cu) // 2: todo.append(o)
                    elif e in (o.GetStart(), o.GetEnd()) or (t.GetClass() == 'PCB_VIA' and t.HitTest(o.GetStart(), 0) or
                                                              t.GetClass() == 'PCB_VIA' and t.HitTest(o.GetEnd(), 0)):
                        if t.GetClass() == 'PCB_VIA' or o.GetLayer() == t.GetLayer(): todo.append(o)
for t in kill.values(): b.Remove(t)
b.Save(sys.argv[3])
print(','.join(sorted(nets)))
sys.stderr.write(f'ripped {len(kill)} items of {len(nets)} nets\n')
