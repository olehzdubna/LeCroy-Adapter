# Local rip-up for the finisher (kpy): remove the tracks and vias of the given nets that come within r mm of a point,
# so the net they block can be routed first and the blocker reconnected after (finish_route.py).
# usage: local_rip.py in.kicad_pcb out.kicad_pcb NET@x,y,r [NET@x,y,r ...]
import sys
import pcbnew
from pcbnew import FromMM, VECTOR2I

b = pcbnew.LoadBoard(sys.argv[1])
specs = []
for spec in sys.argv[3:]:
    net, xyr = spec.split('@'); x, y, r = map(float, xyr.split(','))
    specs.append((net, VECTOR2I(FromMM(x), FromMM(y)), FromMM(r)))
# one pass over the tracks: GetTracks() after a Remove() returns an unusable SWIG object
gone = [t for t in b.GetTracks() if any(t.GetNetname() == net and t.HitTest(c, r) for net, c, r in specs)]
for t in gone: b.Remove(t)
b.Save(sys.argv[2])
print('removed', len(gone))
