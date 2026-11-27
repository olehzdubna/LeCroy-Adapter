"""Greedy placement of passives next to the pin they serve (KiCad python). From an earlier board of ours."""
import math
import pcbnew
from pcbnew import VECTOR2I, FromMM, ToMM, EDA_ANGLE

class Placer:
    def __init__(self, b, holes, edge=(50.0, 50.0, 150.0, 150.0), margin=0.35):
        self.b = b; self.holes = holes; self.edge = edge; self.margin = margin
        self.boxes = {'F': [], 'B': []}
        self.vias = []
        self.keepouts = {'F': [], 'B': []}

    def add_existing(self, fp):
        side = 'B' if fp.IsFlipped() else 'F'
        self.boxes[side].append(self._box(fp))

    def _box(self, fp):
        cy = fp.GetCourtyard(pcbnew.B_CrtYd if fp.IsFlipped() else pcbnew.F_CrtYd)
        bb = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False, False)
        return (ToMM(bb.GetLeft()), ToMM(bb.GetTop()), ToMM(bb.GetRight()), ToMM(bb.GetBottom()))

    def ok(self, box, side, gap=0.1):
        x0, y0, x1, y1 = box; e = self.edge; m = self.margin
        if x0 < e[0] + m or y0 < e[1] + m or x1 > e[2] - m or y1 > e[3] - m: return False
        for hx, hy, hr in self.holes:
            cx = min(max(hx, x0), x1); cy = min(max(hy, y0), y1)
            if (cx - hx) ** 2 + (cy - hy) ** 2 < hr ** 2: return False
        for b_ in self.boxes[side]:
            if not (x1 + gap <= b_[0] or b_[2] + gap <= x0 or y1 + gap <= b_[1] or b_[3] + gap <= y0): return False
        for k in self.keepouts[side]:
            if not (x1 <= k[0] or k[2] <= x0 or y1 <= k[1] or k[3] <= y0): return False
        for vx, vy in self.vias:            # vias block both sides
            if x0 - 0.3 < vx < x1 + 0.3 and y0 - 0.3 < vy < y1 + 0.3: return False
        return True

    def place(self, fp, tx, ty, side, rots=(0, 90), maxr=12.0, gap=0.1):
        if side == 'B' and not fp.IsFlipped(): fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        step = 0.25; r = 0.0
        while r <= maxr:
            n = max(1, int(2 * math.pi * r / step)) if r > 0 else 1
            for k in range(n):
                a = 2 * math.pi * k / n
                x, y = tx + r * math.cos(a), ty + r * math.sin(a)
                x, y = round(x / 0.05) * 0.05, round(y / 0.05) * 0.05
                for rot in rots:
                    fp.SetOrientation(EDA_ANGLE(rot, pcbnew.DEGREES_T))
                    fp.SetPosition(VECTOR2I(FromMM(x), FromMM(y)))
                    box = self._box(fp)
                    if self.ok(box, side, gap):
                        self.boxes[side].append(box); return (x, y, rot)
            r += step
        return None
