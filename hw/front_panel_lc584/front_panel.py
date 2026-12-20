# LC584 display: an iPad 3 9.7" LCD in place of the CRT, in a printed frame that slides into the metal front frame
# (docs/22, to come).
#
#   freecadcmd hw/front_panel_lc584/front_panel.py      writes front_panel_lc584.FCStd / .step, the printed parts
#                                                       as STL (posed for printing), a fit report and preview PNGs
#                                                       next to this file
#
# The concept [user, 2026-12-15]: a printed frame with four walls goes into the metal frame's CRT opening from the
# back, without the panel; grooves in its walls pass over the threaded bushes on the left plate and the rails. It is
# screwed into the CRT bushes (holes 3 and 5 on the left plate and the divider); the divider stands off the right
# wall, so a printed spacer bar fills the gap there. The panel then goes in from the front and a 2 mm acrylic sheet
# covers it. The bezel is a separate part (later).
# v2.5 [user, 2026-12-16]: the bottom rail's bosses 162.5 apart; the frame's back end back where v1 had it and the
# 45 mm depth gained at the front; gussets in the right corners too; the top's front edge cut at 45 degrees;
# printed inserts fill the left corners' notches in front of the gussets.
# v2.6 [user, 2026-12-19]: a bracket for the panel controller board inside the left wall, held by the wall's two M4
# screws (M4 x 12 then); the board upright beside the wall, its connectors facing back out of the frame.
#
# Coordinates, mm, taken from the CRT mounting holes (the user measures from them):
#   X to the right from the left side plate's inner face (front view);
#   Y depth: 0 = the axis of the CRT holes 3 and 5, + into the instrument, - toward the user;
#   Z up from the left side plate's bottom end.
#
# Every number is in P with its source:
#   [user]   measured or decided by the user
#   [scan]   the user's 600 dpi scan of the panel's front (not published), about +-0.3 mm
#   [photo]  read off the user's photos (not published), a few mm
#   [est]    an estimate to be measured
#   [design] a choice of this design, free to change
import json
import math
import os

import FreeCAD as App
import Part
import Mesh

HERE = os.path.dirname(os.path.abspath(__file__))

P = {
    # ---- the metal front frame (reference only)
    'open_w': 218.0,            # [user] A: clear width at the front, the left side plate's inner face to the knob side
    'open_h': 186.0,            # [user] B: top rail to bottom rail
    'rail_z0': -0.3,            # [user] the bottom rail's inner face above the plate's bottom end: the frame's bottom
                                # edge is 25.5 mm below the lower CRT hole and its top about 26 mm above the upper
                                # one, so the opening starts level with the plate's bottom end, where the holes are
                                # measured from (the plate's top tab stands above the opening)
    'plate_h': 192.0,           # [user] P, the left side plate's height
    'plate_d': 40.0,            # [user] C, its depth
    'plate_front_y': -32.5,     # [user] the CRT holes are 32.5 mm behind the left plate's front edge
    'divider_x': 235.0,         # [user] the left plate's inner face to the divider's (the plates the CRT hung on)
    'divider_front_y': -27.5,   # [user] the divider is 5 mm shorter at the front (the knob panel is there)
    'plate_t': 1.5,             # [est] sheet thickness
    'crt_holes_z': (25.5, 159.5),   # [user] holes 5 and 3: 25.5 mm from the bottom, 134 mm apart; M4 threaded
                                    # bushes, the same on the divider [user]
    # the cover-screw bushes, holes 4 and 2 beside 5 and 3 [user: what they are; photo: where]; hole 1 in the top
    # tab has no bush inside [user]
    'cover_holes_y': -17.8,         # [photo]
    # the bushes stand out on the plates' inner faces, the divider's too [user]
    'bush_d': 8.0, 'bush_h': 2.5,   # [est] body diameter, height above the plate
    # M3 bosses [user]: one on the left plate 5 mm from its bottom end and 16 mm in front of the CRT holes' axis; two
    # on each rail, 25 mm from the left, the bottom pair 162.5 mm apart and the top pair 183.5 (9.5 mm short of the
    # knob side), the bottom pair 5 mm and the top pair 20 mm behind the rails' front edge
    'm3_left_yz': (-16.0, 5.0),
    'm3_rail_x': {'B': (25.0, 187.5), 'T': (25.0, 208.5)},
    'm3_rail_dy': {'B': 5.0, 'T': 20.0},
    'm3_bush_d': 6.0, 'm3_bush_h': 2.5,     # [est]
    # corner gussets between the rails and the left plate [photo]: 18 mm sides; they look to sit at the back of the
    # rails' flanges. The right corners, rails to the divider, have them too, from 215 mm [user]: taken as 45
    # degrees (20 mm sides) at the same depth [est]
    'gusset_leg': 18.0,             # [photo]
    'gusset_right_x0': 215.0,       # [user]
    'gusset_y': (-22.0, -20.5),     # [photo est]
    # the rails' L sections [est]: a front leg and a flange running back, bottom and top (the top bosses sit 20 mm
    # back); their front edge level with the left plate's
    'rail_leg_h': 10.0, 'rail_flange_d': (12.0, 26.0), 'rail_front_y': -32.5,  # [est]
    # the knob panel's edge: the right wall can be 1.5 mm thicker than A allows and still sit just under it [user]
    'knob_edge_x': 219.5,
    'knob_front_y': -45.0,          # [est] only for the picture

    # ---- the LCD (iPad 3, LG LP097QX1), landscape, flex at the top [user]
    'lcd_w': 209.4, 'lcd_h': 167.5,     # [scan] outline
    'lcd_t': 3.5,                       # [est] thickness: measure
    'lcd_active_w': 196.608, 'lcd_active_h': 147.456,   # 2048 x 1536 at 0.096 mm
    'lcd_active_dxz': (0.0, 0.0),       # [est] active area centre from the outline centre
    # flat ears at the module's back (x0, z0, x1, z1 from the outline's lower left corner, landscape front view) and
    # their holes (x, z) [scan]
    'lcd_ears': [((-4.5, 156.5, 0.0, 164.5), (-2.5, 161.3)),         # left end, high
                 ((209.4, 157.5, 213.4, 165.0), (211.2, 161.8)),     # right end, high
                 ((209.4, 1.0, 212.3, 7.5), (210.5, 4.7))],          # right end, low
    'lcd_ear_t': 0.5,                   # [est]
    'lcd_ear_hole_d': 2.6,              # [scan]
    # the fourth ear, on the bottom edge near the left end, is bent back about 90 degrees [scan]
    'lcd_bent_ear': (3.7, 9.7, 4.0),    # [scan] x0, x1; [est] how far it reaches back from the module's back
    # the flex leaves the top edge and folds straight back, inside the outline [scan] / [user]
    'lcd_flex_x': (112.7, 152.7),       # [scan]
    'lcd_flex_t': 0.3, 'lcd_flex_back': 20.0,       # [est]

    # ---- the stack at the front [user]: the acrylic on the frame's front face, the panel in a pocket behind it
    'glass_t': 2.0,             # [user] acrylic
    'lcd_gap': 0.3,             # [design] glass to the panel's front, for a thin foam strip on the border

    # ---- the printed frame [design]
    'fr_clear': 0.3,            # to the plates' and rails' inner faces
    'fr_back_y': 7.0,           # [user] its back end, as in v1 (the plates end at +7.5)
    'fr_depth': 45.0,           # [user] the front face 38 mm in front of the CRT holes (v1: 35.5)
    'fr_wall': 3.5,             # the walls behind the panel
    'fr_right_extra': 1.5,      # [user] the right wall that much thicker, out to just under the knob panel's edge
    'pocket_clear': 0.3,        # around the panel
    'ledge_w': 4.0, 'ledge_t': 2.0,     # the ledge the panel's back rests on
    'flex_side_relief': 2.5,    # [user] the ledge on the flex side set back: parts on the panel's back there
    'groove_clear': 0.5,        # around the bushes (radius, depth)
    'gusset_clear': 0.5,
    # the left corners' notches filled from the front once the frame is in [user]: inserts 2 mm shorter than the
    # notches, which is the gusset and its clearance
    'insert_back_off': 2.0,     # [user]
    'insert_clear': 0.2,        # to the notch's sloped face
    'boss_d': 12.0, 'boss_h': 4.0,      # inside, around the M4 screws into the CRT bushes
    'm4_clear_d': 4.5,
    'cover_screw_clear_d': 4.5,         # through the groove floor, in case the cover screws reach through
    # a printed bar between the right wall and the divider [user: as tall as the frame, 15 mm front to back, holes
    # big enough for the divider's bushes], centred on the CRT holes' axis
    'spacer_t': 15.0, 'spacer_gap': 0.3,
    'spacer_hole_d': 9.0,               # bush_d + 2 x groove_clear
    'ear_slot_clear': 0.3,
    'm2_pilot_d': 1.6, 'm2_pilot_depth': 5.0,   # self-tapping M2 through the panel's ears
    'pilot_gusset_margin': 0.5,         # left ear's pilot to the top gusset's clearance cut
    'flex_notch_clear': 1.0,            # the notch for the flex reaches only to the panel's edge [user]
    'top_face_w': 5.0,          # [user] the front face above the pocket, as wide as on the other sides; then 45
                                # degrees back to the top
    'bed': 220.0,               # K1 SE

    # ---- the panel controller board (RTD2556VD, PCB800869) on a printed bracket inside the frame's left wall
    # [user, 2026-12-19]: upright beside the wall, its connector edge to the back so the plugs and cables stay
    # outside the frame, the parts' side inward. The bracket hangs on the left wall's two M4 screws into the CRT
    # bushes (longer screws), so the frame itself does not change. Board positions (u, v) as in the scan of its
    # bottom side (the user's scan, not published): u along the long edge from the 5V IN end, v across from the
    # edge opposite the connectors. With the parts inward and the connectors back, the 5V IN end is at the top
    'cb_l': 89.13, 'cb_w': 46.86,           # [scan] outline
    'cb_t': 1.6,                            # [est]
    'cb_holes': ((2.13, 2.15), (87.48, 1.85), (2.01, 45.21), (87.44, 45.25)),   # [scan] the corner holes
    'cb_hole_d': 3.3,                       # [scan] M3
    'cb_parts_h': 9.0,                      # [est] the parts' side, kept clear round the holes for the screw heads
    'cb_pins_h': 2.5,                       # [est] pins through the bottom side
    'cb_conn_u': (4.0, 80.0), 'cb_conn_out': 3.0,   # [scan] the connectors' span and how far they stand out
    'cb_conn_h': 7.0,                       # [est]
    'br_t': 3.0,                # [design] the frame round the standoffs
    'br_spine_t': 4.0,          # [design] the spine on the bosses: with M4 x 12 the screws reach as far into the
                                # bushes as the M4 x 8 do without the bracket
    'so_d': 6.0, 'so_h': 6.0,   # [design] standoffs
    'so_pilot_d': 2.5,          # [design] self-tapping M3, through
    'br_ring_clear': 1.0,       # [design] the bracket's front edge behind where the frame's slope reaches its plane
}


def place(p):
    """The panel's place: X so the walls outside the ears' pilots come out equal at both ends, Z as high as the
    top gusset lets the left ear's pilot be. Also the stack depths."""
    (_, (lx, lz)), (_, (rx, rz)), _ = p['lcd_ears']
    r = p['m2_pilot_d'] / 2
    p['lcd_x0'] = round((p['open_w'] - lx - rx) / 2, 3)
    z1 = p['rail_z0'] + p['open_h']
    g = p['gusset_clear'] * math.sqrt(2)
    zmax = z1 - p['gusset_leg'] - g + (p['lcd_x0'] + lx) - (r + p['pilot_gusset_margin']) * math.sqrt(2) - lz
    p['lcd_z0'] = math.floor(zmax * 4) / 4
    p['glass_back_y'] = p['fr_back_y'] - p['fr_depth']          # the frame's front face
    p['glass_front_y'] = p['glass_back_y'] - p['glass_t']
    p['lcd_front_y'] = p['glass_back_y'] + p['lcd_gap']
    p['lcd_back_y'] = p['lcd_front_y'] + p['lcd_t']


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, App.Vector(x0, y0, z0))


def rect_wire(x0, x1, z0, z1, y):
    return Part.makePolygon([App.Vector(x0, y, z0), App.Vector(x1, y, z0), App.Vector(x1, y, z1),
                             App.Vector(x0, y, z1), App.Vector(x0, y, z0)])


def prism_xz(pts, y0, y1):
    """A prism from a polygon in the XZ plane, from y0 to y1."""
    w = Part.makePolygon([App.Vector(x, y0, z) for x, z in pts] + [App.Vector(pts[0][0], y0, pts[0][1])])
    return Part.Face(w).extrude(App.Vector(0, y1 - y0, 0))


def cyl_x(x0, x1, y, z, d):
    return Part.makeCylinder(d / 2, x1 - x0, App.Vector(x0, y, z), App.Vector(1, 0, 0))


def cyl_y(x, y0, y1, z, d):
    return Part.makeCylinder(d / 2, y1 - y0, App.Vector(x, y0, z), App.Vector(0, 1, 0))


def cyl_z(x, y, z0, z1, d):
    return Part.makeCylinder(d / 2, z1 - z0, App.Vector(x, y, z0), App.Vector(0, 0, 1))


def across(axis, a0, a1, y0, y1, u0, u1):
    """A box a0..a1 across a wall (axis 0: X, the side walls; 2: Z, the bottom and top), u0..u1 along it."""
    a0, a1 = min(a0, a1), max(a0, a1)
    return box(a0, a1, y0, y1, u0, u1) if axis == 0 else box(u0, u1, y0, y1, a0, a1)


def rod(axis, a0, a1, y, u, d):
    """A cylinder a0..a1 across a wall, its axis at y and u (as in across)."""
    a0, a1 = min(a0, a1), max(a0, a1)
    return cyl_x(a0, a1, y, u, d) if axis == 0 else cyl_z(u, y, a0, a1, d)


def gussets(p, grow, y0, y1, sides='LR'):
    """The corner gussets (left, right or both) as triangles between y0 and y1, the hypotenuse moved out by grow."""
    g, e = grow * math.sqrt(2), 1.0
    z0, z1 = p['rail_z0'], p['rail_z0'] + p['open_h']
    out = []
    corners = {'L': (0.0, 1, p['gusset_leg']), 'R': (p['divider_x'], -1, p['divider_x'] - p['gusset_right_x0'])}
    for x, k, leg in (corners[s] for s in sides):
        L = leg + g
        out.append(prism_xz([(x - k * e, z1 + e), (x + k * (L + e), z1 + e), (x - k * e, z1 - L - e)], y0, y1))
        out.append(prism_xz([(x - k * e, z0 - e), (x + k * (L + e), z0 - e), (x - k * e, z0 + L + e)], y0, y1))
    return out[0].fuse(out[1:])


def bushes(p):
    """Every threaded bush as (side, u, y, d, h, kind): side L / R (the left plate, the divider) with u = Z, or B / T
    (the bottom and top rails) with u = X; d its body diameter, h how far it stands out."""
    d, h, d3, h3 = p['bush_d'], p['bush_h'], p['m3_bush_d'], p['m3_bush_h']
    out = [(s, z, 0.0, d, h, 'crt') for s in 'LR' for z in p['crt_holes_z']]
    out += [('L', z, p['cover_holes_y'], d, h, 'cover') for z in p['crt_holes_z']]
    out.append(('L', p['m3_left_yz'][1], p['m3_left_yz'][0], d3, h3, 'm3'))
    out += [(s, x, p['rail_front_y'] + p['m3_rail_dy'][s], d3, h3, 'm3') for s in 'BT' for x in p['m3_rail_x'][s]]
    return out


def seat(p, side):
    """(axis, base, k) of a side: the bushes stand on the plane `base` across `axis`, out into the opening along
    k * axis."""
    z0, z1 = p['rail_z0'], p['rail_z0'] + p['open_h']
    return {'L': (0, 0.0, 1), 'R': (0, p['divider_x'], -1), 'B': (2, z0, 1), 'T': (2, z1, -1)}[side]


def bush_body(p, b):
    s, u, y, d, h, _ = b
    axis, base, k = seat(p, s)
    return rod(axis, base, base + k * h, y, u, d)


def frame_refs(p):
    t, D = p['plate_t'], p['divider_x']
    fy, dy = p['plate_front_y'], p['divider_front_y']
    by = fy + p['plate_d']
    H = p['plate_h']
    refs = {
        'ref_left_plate': box(-t, 0, fy, by, 0, H),
        'ref_divider': box(D, D + t, dy, by, 0, H),
    }
    z0, z1 = p['rail_z0'], p['rail_z0'] + p['open_h']
    lh, (fb, ft), ry = p['rail_leg_h'], p['rail_flange_d'], p['rail_front_y']
    refs['ref_rails'] = (box(0, D + t, ry, ry + t, z1, z1 + lh).fuse(box(0, D + t, ry, ry + ft, z1, z1 + t))
                         .fuse(box(0, D + t, ry, ry + t, z0 - lh, z0)).fuse(box(0, D + t, ry, ry + fb, z0 - t, z0)))
    refs['ref_gussets'] = gussets(p, 0.0, *p['gusset_y'])
    refs['ref_bushes'] = Part.makeCompound([bush_body(p, b) for b in bushes(p)])
    refs['ref_knob_panel'] = box(p['knob_edge_x'], D + t, p['knob_front_y'], dy, z0, z1)
    return refs


def lcd(p):
    x0, z0 = p['lcd_x0'], p['lcd_z0']
    fy, ky = p['lcd_front_y'], p['lcd_back_y']
    body = box(x0, x0 + p['lcd_w'], fy, ky, z0, z0 + p['lcd_h'])
    ears = []
    for (ex0, ez0, ex1, ez1), (hx, hz) in p['lcd_ears']:
        e = box(x0 + ex0, x0 + ex1, ky - p['lcd_ear_t'], ky, z0 + ez0, z0 + ez1)
        ears.append(e.cut(cyl_y(x0 + hx, ky - 1, ky + 1, z0 + hz, p['lcd_ear_hole_d'])))
    bx0, bx1, bd = p['lcd_bent_ear']
    ears.append(box(x0 + bx0, x0 + bx1, ky, ky + bd, z0, z0 + p['lcd_ear_t']))
    fx0, fx1 = p['lcd_flex_x']
    zt = z0 + p['lcd_h']
    flex = box(x0 + fx0, x0 + fx1, ky, ky + p['lcd_flex_back'], zt - p['lcd_flex_t'], zt)
    acx = x0 + p['lcd_w'] / 2 + p['lcd_active_dxz'][0]
    acz = z0 + p['lcd_h'] / 2 + p['lcd_active_dxz'][1]
    aw, ah = p['lcd_active_w'], p['lcd_active_h']
    active = box(acx - aw / 2, acx + aw / 2, fy - 0.05, fy, acz - ah / 2, acz + ah / 2)
    return body.fuse(Part.makeCompound(ears)), flex, active


def frame_outline(p):
    c, W = p['fr_clear'], p['open_w']
    return c, W - c + p['fr_right_extra'], p['rail_z0'] + c, p['rail_z0'] + p['open_h'] - c


def printed_frame(p):
    """The four walls: a rim round the panel's pocket at the front, the ledge behind the panel, a sloped ring down
    to the walls (printable with the back end on the bed), the walls back to fr_back_y. Then the cuts: the gussets
    (the frame comes in from the back, so all of it in front of them stays out of their outline), the grooves over
    the bushes, the M4 holes in the CRT pair with bosses inside, the ears' slots and pilots, the relief on the flex
    side, the flex notch and the top's front edge. Returns the frame and the inserts for the left corners' notches:
    what the frame would have there, less the gussets' depth, so they go in from the front afterwards."""
    X0, X1, Z0, Z1 = frame_outline(p)
    fy, ky, by = p['glass_back_y'], p['lcd_back_y'], p['fr_back_y']
    pc, lw, lt, w = p['pocket_clear'], p['ledge_w'], p['ledge_t'], p['fr_wall']
    x0, z0 = p['lcd_x0'], p['lcd_z0']
    px0, px1, pz0, pz1 = x0 - pc, x0 + p['lcd_w'] + pc, z0 - pc, z0 + p['lcd_h'] + pc
    lx0, lx1, lz0, lz1 = px0 + lw, px1 - lw, pz0 + lw, pz1 - lw
    wx0, wx1, wz0, wz1 = X0 + w, X1 - w - p['fr_right_extra'], Z0 + w, Z1 - w
    ly = ky + lt
    slope = max(lx0 - wx0, wx1 - lx1, lz0 - wz0, wz1 - lz1)      # 45 degrees or steeper everywhere
    sy = ly + slope
    rim = box(X0, X1, fy, ky, Z0, Z1).cut(box(px0, px1, fy - 1, ky + 1, pz0, pz1))
    ledge = box(X0, X1, ky, ly, Z0, Z1).cut(box(lx0, lx1, ky - 1, ly + 1, lz0, lz1))
    hole = Part.makeLoft([rect_wire(lx0, lx1, lz0, lz1, ly), rect_wire(wx0, wx1, wz0, wz1, sy)], True)
    ring = box(X0, X1, ly, sy, Z0, Z1).cut(hole)
    walls = box(X0, X1, sy, by, Z0, Z1).cut(box(wx0, wx1, sy - 1, by + 1, wz0, wz1))
    f = rim.fuse([ledge, ring, walls])
    # each side: (outer face, inner face); the bushes stand out along k (seat), which points inward
    sides = {'L': (X0, wx0), 'R': (X1, wx1), 'B': (Z0, wz0), 'T': (Z1, wz1)}
    along = {'L': (Z0, Z1), 'R': (Z0, Z1), 'B': (X0, X1), 'T': (X0, X1)}
    # bosses inside the side walls at the CRT bushes, carried down to the back end so they print without overhangs
    bh, bd = p['boss_h'], p['boss_d']
    for z in p['crt_holes_z']:
        for s in 'LR':
            _, inner = sides[s]
            k = seat(p, s)[2]
            f = f.fuse([rod(0, inner - k * 0.5, inner + k * bh, 0.0, z, bd),
                        across(0, inner - k * 0.5, inner + k * bh, 0.0, by, z - bd / 2 + 0.5, z + bd / 2 - 0.5)])
    # grooves over the bushes the frame reaches (the divider's are out of reach: spacers there); behind the slope a
    # rib inside, back to the back end, keeps the wall's thickness at a groove
    gc = p['groove_clear']
    grooves = []
    for b in bushes(p):
        s, u, y, d, h, _ = b
        axis, base, k = seat(p, s)
        outer, inner = sides[s]
        floor = base + k * (h + gc)
        t = (floor - outer) * k
        if t <= 0:
            continue
        r = d / 2 + gc
        grooves.append((axis, outer, floor, k, u, y, r))
        if y + r > sy:
            lo, hi = along[s]
            f = f.fuse(across(axis, inner - k * 0.5, inner + k * t, sy - 0.5, by,
                              max(u - r - 1.0, lo), min(u + r + 1.0, hi)))
    # gussets: nothing of the frame in front of their back face (plus clearance) inside their outline; the left
    # notches get inserts, cut from the frame as it is here, and below, like the frame, round the panel and its ears
    notch_back = p['gusset_y'][1] + p['gusset_clear']
    inserts = f.common(gussets(p, p['gusset_clear'] - p['insert_clear'], fy - 1, notch_back - p['insert_back_off'],
                               'L'))
    f = f.cut(gussets(p, p['gusset_clear'], fy - 10, notch_back))
    # the frame moves forward as it goes in, so each bush enters its groove at the front end and runs back to where
    # it ends up
    for axis, outer, floor, k, u, y, r in grooves:
        f = f.cut(across(axis, outer - k, floor, fy - 1, y, u - r, u + r)).cut(rod(axis, outer - k, floor, y, u, 2 * r))
    # the screw holes: M4 into the CRT bushes, clearance where the cover screws might reach through
    for s, u, y, d, h, kind in bushes(p):
        if kind == 'm3':
            continue
        outer, inner = sides[s]
        k = seat(p, s)[2]
        f = f.cut(rod(0, outer - k, inner + k * (bh + 1), y, u,
                      p['m4_clear_d'] if kind == 'crt' else p['cover_screw_clear_d']))
    # the rest is the panel's, the same in the inserts. The ears: slots through the rim from the front to just behind
    # the ears, pilots behind them
    pcuts = []
    ec, pr = p['ear_slot_clear'], p['m2_pilot_d'] / 2
    for (ex0, ez0, ex1, ez1), (hx, hz) in p['lcd_ears']:
        sx0, sx1 = (X0 - 1, x0 + ex1 + 0.5) if ex0 < 0 else (x0 + ex0 - 0.5, X1 + 1)
        pcuts += [box(sx0, sx1, fy - 1, ky + ec, z0 + ez0 - ec, z0 + ez1 + ec),
                  cyl_y(x0 + hx, ky - 0.1, ky + p['m2_pilot_depth'], z0 + hz, p['m2_pilot_d'])]
    # the bent ear on the bottom edge
    bx0, bx1, bdep = p['lcd_bent_ear']
    pcuts.append(box(x0 + bx0 - 0.5, x0 + bx1 + 0.5, ky - 0.1, ky + bdep + 0.5, z0 - 0.5, z0 + p['lcd_ear_t'] + 0.5))
    # the flex side: the ledge under the panel's top edge set back, then a notch for the flex through the slope to the
    # walls, no higher than the pocket's edge
    pcuts.append(box(px0, px1, ky - 0.1, ky + p['flex_side_relief'], lz1 - 1.0, pz1))
    fx0, fx1 = p['lcd_flex_x']
    nc = p['flex_notch_clear']
    pcuts.append(box(x0 + fx0 - nc, x0 + fx1 + nc, ky - 0.1, sy + 0.01, lz1 - 1.0, pz1))
    # the top's front edge: the front face only top_face_w above the pocket, then back at 45 degrees
    zc, e = pz1 + p['top_face_w'], 1.0
    if zc < Z1:
        tri = Part.makePolygon([App.Vector(X0 - 1, fy - e, zc - e), App.Vector(X0 - 1, fy - e, Z1 + e),
                                App.Vector(X0 - 1, fy + Z1 - zc + e, Z1 + e), App.Vector(X0 - 1, fy - e, zc - e)])
        pcuts.append(Part.Face(tri).extrude(App.Vector(X1 - X0 + 2, 0, 0)))
    f, inserts = f.cut(pcuts), inserts.cut(pcuts)
    p['_frame'] = {'pocket': (px0, px1, pz0, pz1), 'ledge_inner': (lx0, lx1, lz0, lz1),
                   'walls_inner': (wx0, wx1, wz0, wz1), 'ledge_back_y': ly, 'slope_end_y': sy}
    return f.removeSplitter(), inserts.removeSplitter()


def spacer_length(p):
    """The right wall's outer face to the divider's, less a gap."""
    return round(p['divider_x'] - p['spacer_gap'] - frame_outline(p)[1], 2)


def spacer_bar(p):
    """The bar from the right wall to the divider, the frame's height; the divider's bushes go into its holes."""
    _, X1, Z0, Z1 = frame_outline(p)
    x1, t = X1 + spacer_length(p), p['spacer_t']
    bar = box(X1, x1, -t / 2, t / 2, Z0, Z1)
    for z in p['crt_holes_z']:
        bar = bar.cut(cyl_x(X1 - 1, x1 + 1, 0.0, z, p['spacer_hole_d']))
    return bar


def spacer_print(p):
    """The bar lying on the face that meets the frame (holes upright)."""
    s = spacer_bar(p)
    s.rotate(App.Vector(0, 0, 0), App.Vector(0, 1, 0), -90)     # X -> Z
    b = s.BoundBox
    s.translate(App.Vector(-b.XMin, -b.YMin, -b.ZMin))
    return s


def glass(p):
    X0, X1, Z0, Z1 = frame_outline(p)
    return box(X0, X1, p['glass_front_y'], p['glass_back_y'], Z0, Z1)


def place_board(p):
    """The controller board's place, after printed_frame: the bracket's back face on the left wall's bosses; its
    front edge br_ring_clear behind where the frame's slope (coming inward toward the panel) reaches that plane; the
    board as far forward as the front standoffs then allow; centred in height between the CRT holes."""
    fr = p['_frame']
    lx0, wx0 = fr['ledge_inner'][0], fr['walls_inner'][0]
    ly, sy = fr['ledge_back_y'], fr['slope_end_y']
    xf = wx0 + p['boss_h']
    p['br_x0'] = xf
    p['br_y_meet'] = ly + (lx0 - xf) * (sy - ly) / (lx0 - wx0)
    vmin = min(v for _, v in p['cb_holes'])
    p['cb_y0'] = math.ceil((p['br_y_meet'] + p['br_ring_clear'] + p['so_d'] / 2 - vmin) * 2) / 2
    p['cb_z1'] = sum(p['crt_holes_z']) / 2 + p['cb_l'] / 2
    p['cb_x0'] = xf + p['br_t'] + p['so_h']         # the board's bottom face


def cb_point(p, u, v):
    """(Y, Z) of a board position: u down from the top (5V IN) end, v back from the front edge."""
    return p['cb_y0'] + v, p['cb_z1'] - u


def ctrl_board(p):
    """The board with its holes, and an envelope for what is on it: the parts' side (clear round the holes), the
    pins through the bottom side, the connectors past the back edge."""
    x0, t = p['cb_x0'], p['cb_t']
    y0, z1 = cb_point(p, 0, 0)
    y1, z0 = y0 + p['cb_w'], z1 - p['cb_l']
    pcb = box(x0, x0 + t, y0, y1, z0, z1)
    corners = []
    for u, v in p['cb_holes']:
        y, z = cb_point(p, u, v)
        pcb = pcb.cut(cyl_x(x0 - 1, x0 + t + 1, y, z, p['cb_hole_d']))
        corners.append(box(x0 - 20, x0 + 20, y - 4, y + 4, z - 4, z + 4))
    env = box(x0 + t, x0 + t + p['cb_parts_h'], y0, y1, z0, z1).fuse(box(x0 - p['cb_pins_h'], x0, y0, y1, z0, z1))
    env = env.cut(corners)
    ua, ub = p['cb_conn_u']
    env = env.fuse(box(x0 + t, x0 + t + p['cb_conn_h'], y1, y1 + p['cb_conn_out'], z1 - ub, z1 - ua))
    return pcb, env.removeSplitter()


def board_bracket(p):
    """A flat frame round the board's four standoffs and a spine across it from boss to boss: the spine lies on the
    left wall's bosses at the CRT bushes, under the M4 screws' heads. Printed lying on its back face."""
    x0, t, ts, r = p['br_x0'], p['br_t'], p['br_spine_t'], p['so_d'] / 2
    holes = [cb_point(p, u, v) + (u, v) for u, v in p['cb_holes']]
    front = [y for y, z, u, v in holes if v < p['cb_w'] / 2]
    back = [y for y, z, u, v in holes if v >= p['cb_w'] / 2]
    top = [z for y, z, u, v in holes if u < p['cb_l'] / 2]
    low = [z for y, z, u, v in holes if u >= p['cb_l'] / 2]
    outer = box(x0, x0 + t, min(front) - r, max(back) + r, min(low) - r, max(top) + r)
    frame = outer.cut(box(x0 - 1, x0 + t + 1, max(front) + r, min(back) - r, max(low) + r, min(top) - r))
    za, zb = p['crt_holes_z']
    bd = p['boss_d']
    spine = box(x0, x0 + ts, -bd / 2, p['fr_back_y'], za - bd / 2, zb + bd / 2)
    posts = [cyl_x(x0, x0 + t + p['so_h'], y, z, p['so_d']) for y, z, _, _ in holes]
    cuts = [cyl_x(x0 - 1, x0 + t + p['so_h'] + 1, y, z, p['so_pilot_d']) for y, z, _, _ in holes]
    cuts += [cyl_x(x0 - 1, x0 + ts + 1, 0.0, z, p['m4_clear_d']) for z in p['crt_holes_z']]
    return frame.fuse([spine] + posts).cut(cuts).removeSplitter()


def lie_on_back(shape):
    """A part lying on its -X face (holes upright)."""
    s = shape.copy()
    s.rotate(App.Vector(0, 0, 0), App.Vector(0, 1, 0), -90)     # X -> Z
    b = s.optimalBoundingBox()
    s.translate(App.Vector(-b.XMin, -b.YMin, -b.ZMin))
    return s


def build(doc):
    p = P
    shapes = frame_refs(p)
    shapes['ref_lcd'], shapes['ref_lcd_flex'], shapes['ref_lcd_active'] = lcd(p)
    shapes['lcd_frame'], shapes['lcd_inserts'] = printed_frame(p)
    shapes['lcd_spacer'] = spacer_bar(p)
    shapes['acrylic'] = glass(p)
    place_board(p)
    shapes['lcd_bracket'] = board_bracket(p)
    shapes['ref_ctrl_board'], shapes['ref_ctrl_parts'] = ctrl_board(p)
    for name, s in shapes.items():
        o = doc.addObject('Part::Feature', name)
        o.Shape = s
    doc.recompute()
    return shapes


def fit_report(shapes):
    p = P
    rep = {'lcd_x0_z0': (p['lcd_x0'], p['lcd_z0'])}

    def overlap(a, b):
        return round(shapes[a].common(shapes[b]).Volume, 2)

    for a in ('lcd_frame', 'lcd_spacer', 'lcd_inserts', 'ref_lcd', 'ref_lcd_flex', 'acrylic'):
        for ref in ('ref_left_plate', 'ref_divider', 'ref_rails', 'ref_gussets', 'ref_bushes', 'ref_knob_panel'):
            rep['%s x %s mm3' % (a, ref)] = overlap(a, ref)
    for a in ('ref_lcd', 'ref_lcd_flex', 'acrylic', 'lcd_spacer', 'lcd_inserts'):
        rep['%s x lcd_frame mm3' % a] = overlap(a, 'lcd_frame')
    for a in ('ref_lcd', 'ref_lcd_flex', 'acrylic'):
        rep['%s x lcd_inserts mm3' % a] = overlap(a, 'lcd_inserts')
    # sliding in from the back: nothing of the frame in front of a bush or gusset inside its outline
    fr = shapes['lcd_frame']
    keep = []
    for b in bushes(p):
        s, u, y, d, h, _ = b
        axis, base, k = seat(p, s)
        keep.append(across(axis, base, base + k * h, -100, y, u - d / 2, u + d / 2).fuse(bush_body(p, b)))
    keep.append(gussets(p, 0.0, -100, p['gusset_y'][1]))
    rep['insertion: frame in the bushes\' and gussets\' path mm3'] = round(sum(fr.common(k).Volume for k in keep), 2)
    x0, z0, r = p['lcd_x0'], p['lcd_z0'], p['m2_pilot_d'] / 2
    X0, X1, Z0, Z1 = frame_outline(p)
    walls = {}
    for (_, (hx, hz)), name in zip(p['lcd_ears'], ('left', 'right_high', 'right_low')):
        x = x0 + hx
        walls[name] = round((x - r - X0) if x < p['open_w'] / 2 else (X1 - x - r), 2)
        rep['ear_hole_%s_xz' % name] = (round(x, 2), round(z0 + hz, 2))
    rep['m2_pilot_wall_outside_mm'] = walls
    rep['lcd_xz'] = (x0, round(x0 + p['lcd_w'], 2), z0, round(z0 + p['lcd_h'], 2))
    rep['y_glass_lcd_front_back'] = (p['glass_front_y'], p['glass_back_y'], p['lcd_front_y'], p['lcd_back_y'])
    acx = x0 + p['lcd_w'] / 2 + p['lcd_active_dxz'][0]
    acz = z0 + p['lcd_h'] / 2 + p['lcd_active_dxz'][1]
    rep['active_xz'] = tuple(round(v, 2) for v in (acx - p['lcd_active_w'] / 2, acx + p['lcd_active_w'] / 2,
                                                    acz - p['lcd_active_h'] / 2, acz + p['lcd_active_h'] / 2))
    rep['ears_x_span'] = (round(x0 + min(e[0][0] for e in p['lcd_ears']), 2),
                          round(x0 + max(e[0][2] for e in p['lcd_ears']), 2))
    fr_ = p['_frame']
    px0, px1, pz0, pz1 = fr_['pocket']
    rep['rim_mm_left_right_bottom_top'] = tuple(round(v, 2) for v in (px0 - X0, X1 - px1, pz0 - Z0, Z1 - pz1))
    rep['front_face_top_mm'] = round(min(p['top_face_w'], Z1 - pz1), 2)
    rep['right_corner_cuts_at_outer_face_mm'] = round(X1 - p['gusset_right_x0'] + p['gusset_clear'] * math.sqrt(2), 2)
    rep['frame_outline_xz'] = (X0, X1, Z0, Z1)
    rep['acrylic_mm'] = (round(X1 - X0, 2), round(Z1 - Z0, 2), p['glass_t'])
    b = fr.BoundBox
    rep['frame_size_xzy'] = tuple(round(v, 1) for v in (b.XLength, b.ZLength, b.YLength))
    rep['frame_bed_margin_x_z'] = (round((p['bed'] - b.XLength) / 2, 2), round((p['bed'] - b.ZLength) / 2, 2))
    rep['frame_volume_cm3'] = round(fr.Volume / 1000, 1)
    rep['frame_mass_petg_g'] = round(fr.Volume / 1000 * 1.27)
    rep['lcd_back_vs_left_plate_edge'] = round(p['plate_front_y'] - p['lcd_back_y'], 2)
    rep['lcd_back_in_front_of_gussets'] = round(p['gusset_y'][0] - p['lcd_back_y'], 2)
    b = shapes['lcd_spacer'].BoundBox
    rep['spacer_x_y_z'] = tuple(round(v, 2) for v in (b.XLength, b.YLength, b.ZLength))
    rep['spacer_volume_cm3'] = round(shapes['lcd_spacer'].Volume / 1000, 1)
    ins = shapes['lcd_inserts']
    # tight boxes: the sloped ring's faces give loose ones
    bs = [s.optimalBoundingBox() for s in ins.Solids]
    rep['inserts_solids_x_y_z'] = [tuple(round(v, 2) for v in (b.XLength, b.YLength, b.ZLength)) for b in bs]
    rep['inserts_y_front_back'] = (round(min(b.YMin for b in bs), 2), round(max(b.YMax for b in bs), 2))
    rep['inserts_volume_cm3'] = round(ins.Volume / 1000, 1)
    # M4 screws: room under the head, from the boss face inside to the plate's outer face
    wx0, wx1 = fr_['walls_inner'][:2]
    rep['m4_room_under_head_left_right'] = (round(wx0 + p['boss_h'] + p['plate_t'], 2),
                                            round(p['divider_x'] + p['plate_t'] - (wx1 - p['boss_h']), 2))
    # the controller board and its bracket
    for a in ('lcd_bracket', 'ref_ctrl_board', 'ref_ctrl_parts'):
        for ref in ('lcd_frame', 'lcd_inserts', 'ref_lcd', 'ref_lcd_flex', 'ref_left_plate', 'ref_rails',
                    'ref_gussets', 'ref_bushes'):
            rep['%s x %s mm3' % (a, ref)] = overlap(a, ref)
    for a in ('ref_ctrl_board', 'ref_ctrl_parts'):
        rep['%s x lcd_bracket mm3' % a] = overlap(a, 'lcd_bracket')
    y0, z1 = p['cb_y0'], p['cb_z1']
    rep['board_y_front_back'] = (y0, round(y0 + p['cb_w'], 2))
    rep['board_z_bottom_top'] = (round(z1 - p['cb_l'], 2), round(z1, 2))
    rep['board_x_bottom_top_faces'] = (round(p['cb_x0'], 2), round(p['cb_x0'] + p['cb_t'], 2))
    rep['board_behind_frame_back_mm'] = round(y0 + p['cb_w'] - p['fr_back_y'], 2)
    rep['board_front_behind_lcd_back_mm'] = round(y0 - p['lcd_back_y'], 2)
    rep['board_holes_yz'] = [tuple(round(c, 2) for c in cb_point(p, u, v)) for u, v in p['cb_holes']]
    rep['bracket_front_y_vs_slope_meet_y'] = (round(shapes['lcd_bracket'].optimalBoundingBox().YMin, 2),
                                              round(p['br_y_meet'], 2))
    b = shapes['lcd_bracket'].optimalBoundingBox()
    rep['bracket_size_xyz'] = tuple(round(v, 1) for v in (b.XLength, b.YLength, b.ZLength))
    rep['bracket_volume_cm3'] = round(shapes['lcd_bracket'].Volume / 1000, 1)
    rep['bracket_mass_petg_g'] = round(shapes['lcd_bracket'].Volume / 1000 * 1.27)
    rep['m4_room_under_head_left_with_bracket'] = round(wx0 + p['boss_h'] + p['br_spine_t'] + p['plate_t'], 2)
    return rep


def stl(shape, path, tol=0.05):
    """Writes the STL; returns the number of its edges not shared by exactly two triangles (0 for a clean
    solid)."""
    v, f = shape.tessellate(tol)
    m = Mesh.Mesh([[v[i] for i in tri] for tri in f])
    m.write(path)
    pts, fac = m.Topology
    use = {}
    for a, b, c in fac:
        for e in ((a, b), (b, c), (c, a)):
            k = (min(e), max(e))
            use[k] = use.get(k, 0) + 1
    return sum(1 for n in use.values() if n != 2)


def print_pose(shape):
    """The back end on the bed, the front up: (x, y, z) -> (x, z, -y)."""
    s = shape.copy()
    s.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), -90)
    b = s.optimalBoundingBox()
    s.translate(App.Vector(-b.XMin, -b.YMin, -b.ZMin))
    return s


def inserts_print(shapes):
    """The inserts in the frame's print pose (back down), side by side: the top one moved down beside the bottom
    one."""
    bot, top = sorted(shapes['lcd_inserts'].Solids, key=lambda s: s.optimalBoundingBox().ZMin)
    top = top.copy()
    b, t = bot.optimalBoundingBox(), top.optimalBoundingBox()
    top.translate(App.Vector(b.XMax - t.XMin + 5, 0, b.ZMin - t.ZMin))
    return print_pose(Part.makeCompound([bot, top]))


def previews(shapes, prefix):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.collections import PolyCollection
    p = P
    cols = {'ref_left_plate': (0.6, 0.62, 0.66, 1), 'ref_divider': (0.6, 0.62, 0.66, 1),
            'ref_rails': (0.72, 0.74, 0.78, 1), 'ref_gussets': (0.45, 0.47, 0.5, 1),
            'ref_bushes': (0.25, 0.27, 0.3, 1), 'lcd_frame': (0.9, 0.5, 0.15, 1),
            'lcd_spacer': (0.75, 0.38, 0.1, 1), 'lcd_inserts': (0.95, 0.68, 0.3, 1), 'ref_knob_panel': (0.82, 0.85, 0.88, 1),
            'ref_lcd': (0.1, 0.1, 0.12, 1), 'ref_lcd_flex': (0.85, 0.7, 0.2, 1),
            'acrylic': (0.55, 0.8, 0.95, 1), 'lcd_bracket': (0.6, 0.25, 0.05, 1),
            'ref_ctrl_board': (0.1, 0.35, 0.65, 1), 'ref_ctrl_parts': (0.75, 0.8, 0.86, 1)}

    def flat(names, ax, proj, depth, order=1):
        polys = []
        for name in names:
            v, f = shapes[name].tessellate(0.3)
            for tri in f:
                pts = [v[i] for i in tri]
                polys.append((order * sum(depth(q) for q in pts) / 3, [proj(q) for q in pts], cols[name]))
        polys.sort(key=lambda t: t[0])
        ax.add_collection(PolyCollection([q[1] for q in polys], facecolors=[q[2] for q in polys],
                                         edgecolors=[q[2] for q in polys], linewidths=0.2))

    x0, z0 = p['lcd_x0'], p['lcd_z0']
    fig, ax = plt.subplots(figsize=(11, 9.4), dpi=120)
    flat(['ref_left_plate', 'ref_divider', 'ref_rails', 'ref_gussets', 'ref_bushes', 'lcd_frame', 'lcd_spacer',
          'lcd_inserts', 'ref_lcd_flex'], ax, lambda q: (q.x, q.z), lambda q: q.y, order=-1)
    ax.plot([x0, x0 + p['lcd_w'], x0 + p['lcd_w'], x0, x0], [z0, z0, z0 + p['lcd_h'], z0 + p['lcd_h'], z0], 'k-',
            lw=1.2)
    a = shapes['ref_lcd_active'].BoundBox
    ax.plot([a.XMin, a.XMax, a.XMax, a.XMin, a.XMin], [a.ZMin, a.ZMin, a.ZMax, a.ZMax, a.ZMin], '--',
            color=(0.15, 0.3, 0.7), lw=1)
    for (ex0, ez0, ex1, ez1), (hx, hz) in p['lcd_ears']:
        ax.add_patch(plt.Rectangle((x0 + ex0, z0 + ez0), ex1 - ex0, ez1 - ez0, fc=(0.2, 0.6, 0.3, 0.7), ec='k',
                                   lw=0.6))
        ax.plot(x0 + hx, z0 + hz, '+', color='k', ms=7)
    X0, X1, Z0, Z1 = frame_outline(p)
    ax.plot([X0, X1, X1, X0, X0], [Z0, Z0, Z1, Z1, Z0], ':', color=(0.2, 0.5, 0.8), lw=1)
    ax.text(x0 + 3, z0 + p['lcd_h'] - 8, 'LCD outline (black), active area (blue dashed), ears (green),\n'
            'acrylic outline (blue dotted), bushes (dark grey)', fontsize=8)
    ax.set_xlim(-12, p['divider_x'] + 12)
    ax.set_ylim(-10, p['plate_h'] + 12)
    ax.set_aspect('equal')
    ax.set_title('LC584 display v2.5, front view: metal frame (grey), printed frame, spacer and inserts (orange), '
                 'flex (yellow); mm', fontsize=10)
    fig.tight_layout()
    fig.savefig(prefix + '_front.png')
    plt.close(fig)

    def section(ax, z, xlim, ylim, names, edge=None):
        for name in names:
            col = cols[name]
            for w in shapes[name].slice(App.Vector(0, 0, 1), z):
                pts = w.discretize(Distance=0.2)
                ax.fill([q.x for q in pts], [-q.y for q in pts], fc=col, ec=edge or col, lw=0.3)
        ax.set_xlim(*xlim)
        ax.set_ylim(*ylim)
        ax.set_aspect('equal')

    names = ['ref_left_plate', 'ref_divider', 'ref_rails', 'ref_gussets', 'ref_bushes', 'ref_knob_panel',
             'lcd_frame', 'lcd_spacer', 'lcd_inserts', 'ref_lcd', 'ref_lcd_flex', 'acrylic', 'lcd_bracket',
             'ref_ctrl_parts', 'ref_ctrl_board']
    fig, axs = plt.subplots(2, 1, figsize=(11, 7.8), dpi=120)
    lz = z0 + p['lcd_ears'][0][1][1]
    for ax, z, what in ((axs[0], lz, 'at the left / right high ears\' screws'),
                        (axs[1], p['crt_holes_z'][1], 'at the upper CRT holes (3) and the cover screw (2)')):
        section(ax, z, (-10, p['divider_x'] + 10), (-12, 47), names)
        ax.axhline(0, color='r', lw=0.6, ls=':')
        ax.text(p['open_w'] / 2, 1, 'axis of the CRT holes (Y = 0)', color='r', fontsize=8, ha='center')
        ax.set_title('Section from above, Z = %.1f, %s (front up)' % (z, what), fontsize=10)
    fig.tight_layout()
    fig.savefig(prefix + '_sections.png')
    plt.close(fig)

    fig, axs = plt.subplots(1, 3, figsize=(13, 5.2), dpi=120)
    W = p['open_w']
    section(axs[0], lz, (-4, 16), (18, 40), names, 'k')
    axs[0].set_title('left ear, Z = %.1f' % lz, fontsize=9)
    section(axs[1], p['crt_holes_z'][1], (-4, 16), (-10, 40), names, 'k')
    axs[1].set_title('left wall at hole 3 / 2, Z = %.1f' % p['crt_holes_z'][1], fontsize=9)
    section(axs[2], lz, (W - 14, W + 6), (18, 40), names, 'k')
    axs[2].set_title('right ears side, Z = %.1f' % lz, fontsize=9)
    for ax in axs:
        ax.grid(True, lw=0.3)
    fig.suptitle('Close-ups from above, front up (Y shown as mm in front of the CRT holes)', fontsize=10)
    fig.tight_layout()
    fig.savefig(prefix + '_ends.png')
    plt.close(fig)

    # the controller board's bracket: the left wall seen from inside the frame (the frame cut at X 30, the board as
    # its outline), and sections from above
    fig = plt.figure(figsize=(13, 9.6), dpi=120)
    ax = fig.add_axes([0.04, 0.36, 0.5, 0.6])
    for name in ('lcd_frame', 'ref_bushes'):
        shapes['_left_' + name] = shapes[name].common(box(-5, 30, -60, 40, -5, 200))
        cols['_left_' + name] = cols[name]
    flat(['ref_left_plate', '_left_ref_bushes', '_left_lcd_frame', 'lcd_bracket'], ax, lambda q: (q.y, q.z),
         lambda q: q.x)
    y0, z1 = p['cb_y0'], p['cb_z1']
    ax.plot([y0, y0 + p['cb_w'], y0 + p['cb_w'], y0, y0], [z1, z1, z1 - p['cb_l'], z1 - p['cb_l'], z1], '--',
            color=cols['ref_ctrl_board'], lw=1.2)
    ua, ub = p['cb_conn_u']
    ax.plot([y0 + p['cb_w'] + p['cb_conn_out']] * 2, [z1 - ua, z1 - ub], '-', color=cols['ref_ctrl_board'], lw=3)
    ax.text(y0 + 2, z1 + 2, 'board outline, 5V IN end at the top', fontsize=8, color=cols['ref_ctrl_board'])
    ax.text(y0 + p['cb_w'] + 4, z1 - (ua + ub) / 2, 'connectors', fontsize=8, rotation=90, va='center',
            color=cols['ref_ctrl_board'])
    ax.axvline(p['fr_back_y'], color='k', lw=0.6, ls=':')
    ax.text(p['fr_back_y'] + 0.5, 3, "frame's back end", fontsize=8)
    ax.set_xlim(-45, 30)
    ax.set_ylim(-5, 192)
    ax.set_aspect('equal')
    ax.set_title('Left wall from inside (front to the left): bracket (brown), frame cut at X 30', fontsize=10)
    zh = z1 - p['cb_holes'][0][0]
    for k, (z, what, xl, yl) in enumerate(((zh, "at the board's upper holes", (-5, 45), (-25, 45)),
                                           (p['crt_holes_z'][1], 'at the upper CRT hole (3)', (-5, 30),
                                            (-25, 45)))):
        a = fig.add_axes([0.58, 0.55 - 0.5 * k, 0.4, 0.42])
        section(a, z, xl, yl, names, 'k')
        a.axhline(0, color='r', lw=0.6, ls=':')
        a.grid(True, lw=0.3)
        a.set_title('Section from above, Z = %.1f, %s (front up)' % (z, what), fontsize=9)
    ax2 = fig.add_axes([0.04, 0.04, 0.5, 0.28])
    section(ax2, p['crt_holes_z'][0] + 30, (-5, 45), (-25, 45), names, 'k')
    ax2.axhline(0, color='r', lw=0.6, ls=':')
    ax2.grid(True, lw=0.3)
    ax2.set_title('Section from above, Z = %.1f (through the spine, under the board)' % (p['crt_holes_z'][0] + 30),
                  fontsize=9)
    fig.savefig(prefix + '_bracket.png')
    plt.close(fig)
    del shapes['_left_lcd_frame'], shapes['_left_ref_bushes']


def main():
    place(P)
    doc = App.newDocument('front_panel_lc584')
    shapes = build(doc)
    base = os.path.join(HERE, 'front_panel_lc584')
    doc.saveAs(base + '.FCStd')
    Part.export(doc.Objects, base + '.step')
    bad = stl(print_pose(shapes['lcd_frame']), os.path.join(HERE, 'lcd_frame.stl'))
    bad_sp = stl(spacer_print(P), os.path.join(HERE, 'lcd_spacer.stl'))
    bad_in = stl(inserts_print(shapes), os.path.join(HERE, 'lcd_inserts.stl'))
    bad_br = stl(lie_on_back(shapes['lcd_bracket']), os.path.join(HERE, 'lcd_bracket.stl'))
    rep = fit_report(shapes)
    rep['lcd_frame.stl edges not on two triangles'] = bad
    rep['lcd_spacer.stl edges not on two triangles'] = bad_sp
    rep['lcd_inserts.stl edges not on two triangles'] = bad_in
    rep['lcd_bracket.stl edges not on two triangles'] = bad_br
    with open(base + '_fit.json', 'w') as f:
        json.dump({'parameters': {k: v for k, v in P.items() if not k.startswith('_')}, 'fit': rep}, f, indent=1)
    for k, v in rep.items():
        print('%-58s %s' % (k, v))
    previews(shapes, base)


main()
