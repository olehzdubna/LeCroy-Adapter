# Merge routed copper (from an SES-imported copy) into the original board, keeping all original items
import sys, pcbnew
from pcbnew import ToMM
orig = pcbnew.LoadBoard(sys.argv[1]); routed = pcbnew.LoadBoard(sys.argv[2]); out = sys.argv[3]
def key(t):
    if t.GetClass() == 'PCB_VIA':
        p = t.GetPosition(); return ('v', round(p.x / 1000), round(p.y / 1000))
    a, c = t.GetStart(), t.GetEnd(); e = sorted([(round(a.x / 1000), round(a.y / 1000)), (round(c.x / 1000), round(c.y / 1000))])
    return ('t', t.GetLayer(), tuple(e))
have = {key(t) for t in orig.GetTracks()}
nets = {n: orig.FindNet(n) for n in [t.GetNetname() for t in routed.GetTracks()]}
added = 0
for t in routed.GetTracks():
    if key(t) in have: continue
    if t.GetClass() == 'PCB_VIA':
        v = pcbnew.PCB_VIA(orig); v.SetPosition(t.GetPosition()); v.SetWidth(t.GetWidth(pcbnew.F_Cu)); v.SetDrill(t.GetDrill())
        v.SetNet(nets[t.GetNetname()]); orig.Add(v)
    else:
        n = pcbnew.PCB_TRACK(orig); n.SetStart(t.GetStart()); n.SetEnd(t.GetEnd()); n.SetWidth(t.GetWidth())
        n.SetLayer(t.GetLayer()); n.SetNet(nets[t.GetNetname()]); orig.Add(n)
    added += 1
for t in orig.GetTracks(): t.SetLocked(False)
orig.Save(out); print('merged items', added)
