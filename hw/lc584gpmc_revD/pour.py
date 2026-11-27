# Add GND pours on F.Cu and B.Cu (In1 is already a GND plane), stitch them to In1, fill.  usage: pour.py in out
import sys, pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I
b = pcbnew.LoadBoard(sys.argv[1])
gnd = b.FindNet("GND")
b.GetDesignSettings().m_MinResolvedSpokes = 1      # pads also reach GND through In1; one spoke is enough
poly = pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(poly, True); ol = poly.Outline(0)
for z in list(b.Zones()):
    if z.GetLayer() in (pcbnew.F_Cu, pcbnew.B_Cu): b.Remove(z)
for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
    z = pcbnew.ZONE(b); z.SetLayer(layer); z.SetNet(gnd); z.SetAssignedPriority(0); z.SetZoneName('GND')
    z.SetLocalClearance(FromMM(0.3)); z.SetMinThickness(FromMM(0.25))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(FromMM(0.3)); z.SetThermalReliefSpokeWidth(FromMM(0.4))
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    o = z.Outline(); o.NewOutline()
    for k in range(ol.PointCount()): o.Append(ol.CPoint(k).x, ol.CPoint(k).y)
    b.Add(z)
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(sys.argv[2])
for z in b.Zones(): print(b.GetLayerName(z.GetLayer()), 'filled area %.0f mm2' % (z.GetFilledArea() / 1e12 if hasattr(z, 'GetFilledArea') else 0))
