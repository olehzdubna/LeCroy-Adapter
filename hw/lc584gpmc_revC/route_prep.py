# Routing copy for Freerouting: lock existing copper, drop outer-layer pours (re-poured after import)
import sys, pcbnew
b = pcbnew.LoadBoard(sys.argv[1]); G = []
for z in list(b.Zones()):
    if z.GetLayer() in (pcbnew.F_Cu, pcbnew.B_Cu): G.append(z); b.Remove(z)
for t in b.GetTracks(): t.SetLocked(True)
b.Save(sys.argv[2])
b = pcbnew.LoadBoard(sys.argv[2])
print('dsn', pcbnew.ExportSpecctraDSN(b, sys.argv[3]))
