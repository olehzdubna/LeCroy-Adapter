# Pass-3 input: drop GND copper that DRC flags (plus everything hanging on those vias), unlock all copper, export DSN.
# usage: route_pass3.py in.kicad_pcb drc.json out.kicad_pcb out.dsn
import sys, json, pcbnew
from pcbnew import FromMM, VECTOR2I
b = pcbnew.LoadBoard(sys.argv[1])
pts = [VECTOR2I(FromMM(i['pos']['x']), FromMM(i['pos']['y'])) for v in json.load(open(sys.argv[2]))['violations']
       if v['severity'] == 'error' for i in v['items'] if '[GND]' in i['description']]
gnd = b.FindNet('GND').GetNetCode()
tr = [t for t in b.GetTracks() if t.GetNetCode() == gnd]
kill = {t.m_Uuid.AsString(): t for t in tr if any(t.HitTest(p, FromMM(0.01)) for p in pts)}
grow = True
while grow:                                   # vias -> tracks touching them -> their far-end vias (stop at pads)
    grow = False
    ends = [t.GetPosition() for t in kill.values() if t.GetClass() == 'PCB_VIA']
    for t in tr:
        if t.m_Uuid.AsString() in kill or t.GetClass() == 'PCB_VIA': continue
        if t.GetStart() in ends or t.GetEnd() in ends: kill[t.m_Uuid.AsString()] = t; grow = True
for t in kill.values(): b.Remove(t)
for z in list(b.Zones()):
    if z.GetLayer() in (pcbnew.F_Cu, pcbnew.B_Cu): b.Remove(z)
for t in b.GetTracks(): t.SetLocked(False)
b.Save(sys.argv[3]); print('removed', len(kill), 'GND items')
b = pcbnew.LoadBoard(sys.argv[3]); print('dsn', pcbnew.ExportSpecctraDSN(b, sys.argv[4]))
