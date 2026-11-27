# 9374 front frame with an iPad 2 9.7" LCD in place of the CRT (docs/21).
#
#   freecadcmd hw/front_panel_9374/front_panel.py        writes front_panel_9374.FCStd / .step, the frame as one
#                                                         STL and as two print parts (face down, for a 220 x 220 bed),
#                                                         a fit report and preview PNGs next to this file
#
# Coordinates, mm: X to the right from the frame's left outer edge, Z up from its bottom outer edge (front view),
# Y depth: 0 = the original front face, + into the instrument, - toward the user.
#
# Every number is in P with its source:
#   [S8.11]  service manual Figure 8.11 "9374/M/L/TM DSO Dimensions" (printed dimension)
#   [drw]    measured off Figure 8.11's front view at 600 dpi, about +-1.5 mm: replace with calipers
#   [LCD]    LP097X02 data (third-party sheets): check the panel's own label
#   [scan]   the user's 600 dpi scan of the panel's front, not published, about +-0.3 mm
#   [STL]    archive Plastic_STL knob models
#   [est]    an estimate to be measured
#   [user]   measured by the user on the instrument
#   [design] a choice of this design, free to change
import json
import math
import os

import FreeCAD as App
import Part
import Mesh

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
STL_DIR = os.path.join(REPO, 'archive', '9374', 'Plastic_STL')

P = {
    # the instrument front: 365 mm wide between the original's outer walls [user]; Figure 8.11's 368 is the widest
    # point (side bumps), so the [drw] X values below, measured from the 368 line, shift by drw_dx [S8.11]. drw_w is
    # the frame width they refer to; the parts right of the display move with the extra width (drw_shift())
    'drw_w': 365.0,
    'drw_dx': -1.5,
    # the new frame is 2 mm wider than that, for 355 between its 6 mm walls as between the original's 5 mm ones
    # [user], the 2 mm added in the knob half beside the display: the display half keeps its place from the left
    # wall, the knob opening its size and its place from the right wall
    'front_w': 367.0, 'front_h': 210.0,
    # new frame body [est]/[design]
    'frame_depth': 31.0,        # [user] the knob panel opening is 31 mm deep, from the front face: the frame depth
    'inner_w': 355.0,           # [user] 6 mm walls
    # the inside is not square [user]: 350 mm under the top wall, widening to 355 mm 90 mm below it, straight from
    # there down. The outside follows (the case cover has the same shape and its edge goes into the groove [user]):
    # the walls stay 6 mm, the outside 362 under the top wall, its slope running on up to the top
    'inner_w_top': 350.0,       # [user]
    'inner_taper_h': 90.0,      # [user] from the top wall's inner face
    'wall_tb': 6.0,             # [user] the top wall, as the side walls (it carries the groove too)
    'corner_r': 6.0,            # [user] the two top corners, front view
    # the frame has no bottom wall: below the BNC panel's top edge it is open between the side walls, and the side
    # walls end at the BNC panel's bottom edge [user]
    # the groove for the case parts (covers) in the side and top walls, open to the back face, around the corners
    # with R4 / R2 [user]
    'groove_w': 2.5,            # [user]
    'groove_from_outside': 2.0,  # [user] 1.5 mm of wall left inside it
    'groove_depth': 2.0,        # [user] from the frame's back face forward
    'face_t': 2.5,              # [design] front plate thickness
    # mounting holes in both side walls for the chassis brackets (list 8.3.1 items 2.3 / 2.4, M4): 10 mm from the
    # back face, 27 and 142 mm below the top wall's inner face [user]; the head sits in a counterbore from the outside
    'side_holes_below_top': (27.0, 142.0),  # [user]
    'side_hole_from_back': 8.5,             # [user]
    'side_hole_d': 4.5,                     # [design] M4 clearance
    'side_hole_head_d': 9.0,                # [user] large heads
    'side_hole_head_depth': 1.0,            # [user] 1 mm with the bracket pockets
    # the chassis brackets inside the side walls, on the M4 holes: 17 mm wide, 1.5 mm thick, 15 mm in from the back
    # face [user]; pockets in the walls' inner faces take them flush
    'bracket_wht': (17.0, 15.0, 1.5),       # [user] width (Z, centred on the hole), length from the back, thickness
    'bracket_clear': (0.3, 0.5, 0.2),       # [design] per side in Z, at the front end, in depth
    # original CRT screen and bezel, for comparison [drw]
    'crt_screen': (28.6, 52.6, 205.8, 184.9),        # x0, z0, x1, z1
    'crt_bezel': (22.8, 46.3, 211.6, 189.8),
    # F9354-5 front panel assembly (keyboard 729 354 513 on PCB 9354-5). The frame's opening for it is 130 x 164 mm,
    # 31 mm deep [user]; placed on the centre of the light-grey insert seen on the drawing [drw], which shows only
    # 133 x 153 of it
    'kbd_insert_drw': (211.6, 39.0, 344.9, 192.4),
    'kbd': (278.25 - 65.0, 115.7 - 82.0, 278.25 + 65.0, 115.7 + 82.0),
    'kbd_depth': 25.0,          # [user] the panel assembly is 25 mm thick
    'kbd_seat_from_front': 26.0,  # [user] its back sits on the bosses 26 mm behind the frame's front face
    'kbd_tunnel_wall': 2.0,     # [design] walls around the opening, face to back
    # its four mounting holes from the panel edges: left, right, bottom, top [user]; the screws are presumably the
    # four PT KA 35x20 of list 8.3.1 item 2.12 (3.5 mm thread-forming) [inferred]
    'kbd_holes_from': (20.0, 4.0, 3.0, 3.0),
    'kbd_boss_od': 8.0, 'kbd_boss_pilot': 3.5,  # [user]
    # fins along the opening's bottom and top edges at the back face, joining the bosses to the tunnel walls [user]
    'kbd_back_fin_wt': (10.0, 3.0),             # [user] into the opening, thick (Y)
    # the bosses run from the seat to the frame's back face (31 - 26 = 5 mm [user]), joined to the tunnel walls
    # the keyboard against the display [user]: its tunnel's left wall is the wall beside the LCD cavity (its right
    # ear's pocket), and its top on the LCD's top; kbd_dx / kbd_dz are computed from these in place_parts(). The
    # tunnel's right wall is then a fin [user] with a gap to the side wall
    'kbd_to_lcd_cavity': 2.0,
    'kbd_align_top_to_lcd': True,
    'kbd_dz': 0.0,
    # knob centres on the original panel and size (10 or 14 mm) [drw]; names from the 9374L photo
    'knobs': [
        ('DELAY', 240.7, 174.7, 10), ('TIME/DIV', 241.5, 146.7, 14), ('LEVEL', 269.3, 146.7, 10),
        ('OFFSET', 328.0, 174.7, 10), ('VOLTS/DIV', 328.0, 146.7, 14),
        ('MENU KNOB 1', 241.5, 103.3, 10), ('MENU KNOB 2', 241.5, 77.2, 10),
        ('POSITION A', 294.1, 88.7, 10), ('POSITION B', 331.2, 88.7, 10),
        ('ZOOM A', 294.3, 60.2, 14), ('ZOOM B', 331.2, 59.5, 14),
    ],
    # BNC panel on the main board, between the side walls at the frame's open bottom: 351 x 30 mm [user]; centred
    # [est], from Z 5 [est] (the BNC centres at Z 20 [drw] are then in its middle)
    'bnc_strip_wh': (351.0, 30.0),
    'bnc_z0': 5.0,
    # short walls (fins) on both side walls beside the BNC panel, over its height, from the front face [user]
    'bnc_fin_w': 1.5,           # [user] toward the panel: 0.5 mm left to it each side
    'bnc_fin_t': 6.0,           # [user] in depth
    'bnc_x': [48.7, 98.4, 149.3, 200.2, 255.3, 334.3],   # CH1..4, EXT, CAL
    'bnc_z': 20.0,
    'bnc_d': 9.7, 'bnc_len': 18.0,                       # [est] BNC body and length in front of the face
    # PC card slot right of the keyboard (CPU-card option, unused with the BBB) [drw]
    'card_slot': (348.0, 40.7, 359.0, 100.4),
    # iPad 2 LCD module, LG LP097X02, landscape, the scan's wide (taped) long side at the bottom. The scan shows the
    # long side as 208.0 .. 209.4 (a shadow on one edge): the larger is used [scan]; the datasheet says 210.4 x 166.3
    'lcd_w': 209.4, 'lcd_h': 167.1, 'lcd_t': 3.5,        # [scan], thickness [LCD]
    'lcd_active_w': 196.608, 'lcd_active_h': 147.456,    # [LCD]
    # the black screen area is 200.2 x 151.5, 4.4 / 4.8 / 6.4 / 9.2 mm in from the left / right / top / bottom
    # outline [scan]; the active area is taken as centred in it
    'lcd_active_dx': -0.24, 'lcd_active_dz': 1.40,       # active area centre from the outline centre [scan]
    # the metal mounting ears, x0, z0, x1, z1 from the outline's bottom-left corner [scan]
    'lcd_ears': [(199.7, 167.1, 206.2, 171.8),           # top, near the right end
                 (209.4, 3.8, 213.9, 10.2),              # right end, near the bottom
                 (-3.0, 159.2, 0.0, 164.3),              # left end, near the top
                 (-3.8, 2.1, 0.0, 10.0)],                # left end, near the bottom
    'lcd_ear_clear': 0.5,       # [design] around the ears' pockets, which go into the walls where needed
    'lcd_ear_t': 0.5,           # [est] ear thickness, at the module's back
    # where the LCD goes [design]: a little left and down of the CRT, glass slightly forward
    'lcd_x0': 10.4,             # [user] moved 5 mm right; the left ears then just clear the 6 mm wall
    'lcd_gap_above_bnc': 1.0,   # [design] lcd_z0 = the BNC strip's top + this (set in place_parts()); the LCD's
                                # bottom edge rests above the BNC panel (no pocket wall there), which keeps 1.7 mm
                                # of top wall above the top ear's pocket
    'lcd_front_y': -1.0,        # glass front face; the frame's face plate sits in front of it
    'lcd_clear': 0.4,           # [design] pocket clearance per side
    'lcd_window_margin': 1.0,   # [design] the face window is the active area plus this
    # LCD support [design]: a plate behind the module, its rib grid toward the module. The outer rib rests on the
    # LCD pocket walls' back faces; a bump at each inner rib crossing touches the module's back, so the thin panel is
    # held flat at points. It screws from behind onto posts glued to the frame (left wall, knob tunnel, top wall)
    'sup_plate_t': 2.0,
    'sup_rib_t': 1.6,           # 4 perimeters of a 0.4 mm nozzle
    'sup_rib_h': 6.0,           # from the pocket walls' back face to the plate
    'sup_pitch': 36.0,          # rib spacing, about; the grid divides the plate evenly
    'sup_bump_d': (6.0, 4.0),   # base and top diameter of the bumps (a cone frustum, printed tip up)
    'sup_bump_preload': 0.0,    # how far the bumps reach past the module's back face: 0 touches; or felt dots
    'sup_bump_margin': 4.0,     # bumps only this far inside the module's outline
    'sup_window_inset': 6.0,    # each grid cell is open but for this flange along its ribs (weight, backlight heat)
    'sup_max_w': 217.0,         # [design] for the bed
    'sup_clear': 1.0,           # plate edge to the left wall and the knob tunnel
    'sup_post_w': 9.0,          # square posts behind the module (1.1 mm clear of its back)
    'sup_post_clear': 0.4,      # ribs around the posts
    # posts: ('left', z), ('right', z) on the left wall and the knob tunnel, ('top', x) under the top wall. They are
    # separate small parts, glued on [user] (in the model as ref_sup_posts_loose; the ribs leave room for them);
    # sides listed here are built into the frame instead (the right ones as bars to the knob tunnel)
    'sup_posts_on_frame': (),
    'sup_posts': [('left', 50.0), ('left', 185.0), ('right', 50.0), ('right', 185.0), ('top', 75.0), ('top', 150.0)],
    'sup_screw': (2.9, 2.2, 5.0),  # plate hole, post pilot, pilot depth: M2.5 x 6 thread-forming (or 2.9 self-tapper)
    # printing [design]: two parts for a 220 x 220 x 250 bed (Creality K1 SE), printed face down, glued with epoxy
    # (JB-Weld) on a staircase joint: through the depth the seam moves split_step mm per band, the bands being the
    # face plate's front and back halves and the walls' front and back halves. split_x is the middle of the stairs,
    # in the strip between the LCD window and the keyboard tunnel. The step is negative (the seam moves left going
    # back) so the visible seam on the face is the rightmost step and the left part keeps a strip of 3.8 / 2.8 mm
    # beside the window instead of a sliver
    'bed': (220.0, 220.0, 250.0),
    'split_x': 216.5,
    'split_step': -1.0,
    # the first print came out short at the seam, the rest true [user]: the left part's top edge 208 for 209, the
    # right part's 142 for 144. Each part reaches over the seam by that much (the model parts overlap)
    'split_comp': (1.0, 2.0),
}


# knob diameter and height [STL]
KNOB = {10: (10.16, 14.15), 14: (13.95, 17.24)}


def knob_meshes(doc):
    """The archive's knob STLs at the knob positions (FreeCAD file only; skipped without the archive)."""
    for name, x, z, d in P['knobs']:
        stl = os.path.join(STL_DIR, '%dmm_Knob.STL' % d)
        if not os.path.exists(stl):
            return
        m = Mesh.Mesh(stl)
        b = m.BoundBox
        # STL: axis along +Y, bore at y = 0, cap at y = max; turn the cap toward -Y (the user)
        m.translate(-(b.XMin + b.XMax) / 2, 0, -(b.ZMin + b.ZMax) / 2)
        m.rotate(0, 0, math.pi)
        m.translate(x + P['kbd_dx'], P['_kbd_front_y'], z + P['kbd_dz'])
        o = doc.addObject('Mesh::Feature', 'knob_' + name.replace(' ', '_').replace('/', '_'))
        o.Mesh = m


def drw_shift(p):
    """The [drw] X coordinates from the 368 mm dimension origin to the frame's left outer edge. The right half's
    features move by the extra width, the BNCs (centred) by half of it."""
    d = p['drw_dx']
    e = p['front_w'] - p['drw_w']
    for k, dk in (('crt_screen', d), ('crt_bezel', d), ('kbd', d), ('kbd_insert_drw', d + e), ('card_slot', d + e)):
        x0, z0, x1, z1 = p[k]
        p[k] = (x0 + dk, z0, x1 + dk, z1)
    p['bnc_x'] = [x + d + e / 2 for x in p['bnc_x']]
    p['knobs'] = [(n, x + d, z, k) for n, x, z, k in p['knobs']]


def place_parts(p):
    """The BNC strip from its measured size, the LCD above it, then kbd_dx / kbd_dz from the alignment rules."""
    bw, bh = p['bnc_strip_wh']
    x0 = (p['front_w'] - bw) / 2
    z0 = p['bnc_z0']
    p['bnc_strip'] = (x0, z0, x0 + bw, z0 + bh)
    p['lcd_z0'] = p['bnc_strip'][3] + p['lcd_gap_above_bnc']
    ce = p['lcd_ear_clear']
    cavity_x1 = max([p['lcd_w'] + p['lcd_clear']] + [x1 + ce for x0, z0, x1, z1 in p['lcd_ears']]) + p['lcd_x0']
    p['kbd_dx'] = round(cavity_x1 + p['kbd_to_lcd_cavity'] - p['kbd'][0], 3)
    if p['kbd_align_top_to_lcd']:
        p['kbd_dz'] = round(p['lcd_z0'] + p['lcd_h'] - p['kbd'][3], 3)


def box(x0, z0, x1, z1, y0, y1, r=0.0):
    """A box; r > 0 rounds its two top corners (the edges along Y at z1)."""
    b = Part.makeBox(x1 - x0, y1 - y0, z1 - z0, App.Vector(x0, y0, z0))
    if r <= 0:
        return b
    top = [e for e in b.Edges if abs(e.Vertexes[0].Point.y - e.Vertexes[1].Point.y) > 1e-6
           and abs(e.Vertexes[0].Point.z - z1) < 1e-6]
    return b.makeFillet(r, top)


def build(doc):
    p = P
    W, H = p['front_w'], p['front_h']
    shapes = {}

    # --- references ---
    dx, dz = p['kbd_dx'], p['kbd_dz']
    kx0, kz0, kx1, kz1 = p['kbd']
    t = p['face_t']
    ly0 = p['lcd_front_y']
    fy0 = ly0 - t                     # the frame's front face: the face plate in front of the glass
    depth = fy0 + p['frame_depth']    # its back face
    # the panel assembly: from its seat on the bosses forward
    seat = fy0 + p['kbd_seat_from_front']
    P['_kbd_front_y'] = seat - p['kbd_depth']
    shapes['ref_keyboard_F9354-5'] = box(kx0 + dx, kz0 + dz, kx1 + dx, kz1 + dz, P['_kbd_front_y'], seat)

    # knobs as cylinders of the STL's size (solids for STEP and the checks); the STL meshes go in as mesh objects
    knobs = [Part.makeCylinder(KNOB[d][0] / 2, KNOB[d][1], App.Vector(x + dx, P['_kbd_front_y'], z + dz),
                               App.Vector(0, -1, 0))
             for name, x, z, d in p['knobs']]
    shapes['ref_knobs'] = Part.makeCompound(knobs)

    bncs = [Part.makeCylinder(p['bnc_d'] / 2, p['bnc_len'], App.Vector(x, 0, p['bnc_z']), App.Vector(0, -1, 0))
            for x in p['bnc_x']]
    shapes['ref_bnc'] = Part.makeCompound(bncs)

    lx0, lz0 = p['lcd_x0'], p['lcd_z0']
    lx1, lz1 = lx0 + p['lcd_w'], lz0 + p['lcd_h']
    ly1 = ly0 + p['lcd_t']
    lcd = box(lx0, lz0, lx1, lz1, ly0, ly1)
    ears = [box(lx0 + x0, lz0 + z0, lx0 + x1, lz0 + z1, ly1 - p['lcd_ear_t'], ly1) for x0, z0, x1, z1 in p['lcd_ears']]
    shapes['ref_lcd_LP097X02'] = lcd.fuse(ears)
    acx = (lx0 + lx1) / 2 + p['lcd_active_dx']
    acz = (lz0 + lz1) / 2 + p['lcd_active_dz']
    aw, ah = p['lcd_active_w'], p['lcd_active_h']
    active = (acx - aw / 2, acz - ah / 2, acx + aw / 2, acz + ah / 2)
    shapes['ref_lcd_active'] = box(active[0], active[1], active[2], active[3], ly0 - 0.05, ly0)

    # --- the new front frame ---
    ws, wtb, r = (W - p['inner_w']) / 2, p['wall_tb'], p['corner_r']
    bx0, bz0, bx1, bz1 = p['bnc_strip']
    zb = bz0                          # the side walls end at the BNC panel's bottom edge; no bottom wall
    outer = contour(p, 0.0, zb, fy0, depth)
    inner = box(ws, zb - 1, W - ws, H - wtb, ly0, depth + 1)
    frame = outer.cut(inner).fuse(taper(p, ly0, depth))
    # open between the side walls below the BNC panel's top edge (the panel sits there)
    open_bottom = box(ws, zb - 1, W - ws, bz1, fy0 - 1, depth + 1)
    frame = frame.cut(open_bottom)
    # the cover groove in the side walls and the top wall, from the back face forward, following the corners
    go, gw, gd = p['groove_from_outside'], p['groove_w'], p['groove_depth']
    g_out = contour(p, go, zb - 2, depth - gd, depth + 1)
    g_in = contour(p, go + gw, zb - 3, depth - gd - 1, depth + 2)
    groove = g_out.cut(g_in)
    m = p['lcd_window_margin']
    win_lcd = box(active[0] - m, active[1] - m, active[2] + m, active[3] + m, fy0 - 1, ly0 + 1)
    win_kbd = box(kx0 + dx, kz0 + dz, kx1 + dx, kz1 + dz, fy0 - 1, depth + 1)   # the measured opening
    win_bnc = open_bottom
    # LCD pocket: walls around the module behind the face plate, none at the bottom (the BNC panel is there). The
    # cavity for the module and its ears is cut from everything, so it makes pockets in the walls where it reaches
    c, pw, ce = p['lcd_clear'], 2.0, p['lcd_ear_clear']
    py1 = ly1 + 1.0
    pocket_out = box(lx0 - c - pw, lz0 - c, lx1 + c + pw, lz1 + c + pw, ly0, py1)
    cavity = box(lx0 - c, lz0 - c, lx1 + c, lz1 + c, ly0 - 0.01, py1 + 0.1)
    cavity = cavity.fuse([box(lx0 + x0 - ce, lz0 + z0 - ce, lx0 + x1 + ce, lz0 + z1 + ce, ly0 - 0.01, py1 + 0.1)
                          for x0, z0, x1, z1 in p['lcd_ears']])
    P['_lcd_cavity_top_z'] = round(cavity.BoundBox.ZMax, 2)
    P['_lcd_cavity_x'] = (round(cavity.BoundBox.XMin, 2), round(cavity.BoundBox.XMax, 2))
    tw = p['kbd_tunnel_wall']
    tunnel = box(kx0 + dx - tw, kz0 + dz - tw, kx1 + dx + tw, kz1 + dz + tw, ly0, depth).cut(win_kbd).cut(win_bnc)
    # bosses for the panel screws, from the panel's seat to the back face, joined to the tunnel walls
    hl, hr, hb, ht = p['kbd_holes_from']
    holes = [(kx0 + dx + hx, kz0 + dz + hz) for hx in (hl, (kx1 - kx0) - hr) for hz in (hb, (kz1 - kz0) - ht)]
    P['_kbd_back_y'] = seat
    P['_frame_back_y'] = depth
    P['_boss_y'] = (round(seat, 2), round(depth, 2))
    bosses = [Part.makeCylinder(p['kbd_boss_od'] / 2, depth - seat, App.Vector(hx, seat, hz), App.Vector(0, 1, 0))
              for hx, hz in holes]
    fw_, ft_ = p['kbd_back_fin_wt']
    bosses += [box(kx0 + dx - 0.5, kz0 + dz, kx1 + dx + 0.5, kz0 + dz + fw_, depth - ft_, depth),
               box(kx0 + dx - 0.5, kz1 + dz - fw_, kx1 + dx + 0.5, kz1 + dz, depth - ft_, depth)]
    pilots = [Part.makeCylinder(p['kbd_boss_pilot'] / 2, depth - seat + 2, App.Vector(hx, seat - 1, hz),
                                App.Vector(0, 1, 0)) for hx, hz in holes]
    bosses = bosses[0].fuse(bosses[1:]).cut(pilots).cut(win_bnc).cut(groove)
    # the side walls' M4 holes, through the wall (thicker where it tapers)
    hy = depth - p['side_hole_from_back']
    side = []
    for z in [H - wtb - b for b in p['side_holes_below_top']]:
        xo = outer_x(p, z)
        for x, d in ((xo, 1), (W - xo, -1)):
            n = App.Vector(d, 0, 0)
            side.append(Part.makeCylinder(p['side_hole_d'] / 2, inner_x(p, z) - xo + 1.2, App.Vector(x - d, hy, z),
                                          n))
            side.append(Part.makeCylinder(p['side_hole_head_d'] / 2, p['side_hole_head_depth'] + 1,
                                          App.Vector(x - d, hy, z), n))
    side = side[0].fuse(side[1:])
    P['_side_holes_yz'] = sorted({(round(hy, 2), round(H - wtb - b, 2)) for b in p['side_holes_below_top']})
    posts, loose, support = lcd_support(p, ws, wtb, py1, kx0 + dx - tw, (lx0, lz0, lx1, lz1), ly1)
    if loose is not None:
        shapes['ref_sup_posts_loose'] = loose
    shapes['lcd_support'] = support
    body = frame.fuse(pocket_out).fuse(tunnel)
    if posts is not None:
        shapes['_sup_posts'] = posts
        body = body.fuse(posts)
    body = body.cut(cavity).cut(win_lcd).cut(win_kbd).cut(win_bnc).cut(side)
    fw, ft = p['bnc_fin_w'], p['bnc_fin_t']
    fins = [box(ws - 1, zb, ws + fw, bz1, fy0, fy0 + ft), box(W - ws - fw, zb, W - ws + 1, bz1, fy0, fy0 + ft)]
    brackets, pockets = bracket_pockets(p, depth, kx1 + dx)
    shapes['ref_brackets'] = brackets
    shapes['_frame_no_bosses'] = body.fuse(fins).cut(groove).cut(pockets).removeSplitter()
    shapes['_bosses'] = bosses
    frame = shapes['_frame_no_bosses'].fuse(bosses).removeSplitter()
    P['_kbd_holes_xz'] = [(round(hx, 2), round(hz, 2)) for hx, hz in holes]
    shapes['frame_9374_ipad'] = frame

    # the original CRT screen and keyboard outlines as wires on the old face plane, for comparison
    def outline(r, y):
        x0, z0, x1, z1 = r
        pts = [App.Vector(x0, y, z0), App.Vector(x1, y, z0), App.Vector(x1, y, z1), App.Vector(x0, y, z1),
               App.Vector(x0, y, z0)]
        return Part.makePolygon(pts)
    shapes['ref_orig_crt_screen'] = outline(p['crt_screen'], fy0 - 0.5)
    shapes['ref_orig_keyboard'] = outline(p['kbd'], fy0 - 0.5)
    shapes['ref_orig_keyboard_insert'] = outline(p['kbd_insert_drw'], fy0 - 0.5)

    for name, s in shapes.items():
        if name.startswith('_'):
            continue
        o = doc.addObject('Part::Feature', name.replace('/', '_').replace('-', '_'))
        o.Shape = s
    knob_meshes(doc)
    doc.recompute()
    return shapes, active


def inner_x(p, z):
    """The left side wall's inner face at height z (the right one is mirrored)."""
    ws = (p['front_w'] - p['inner_w']) / 2
    dt = (p['inner_w'] - p['inner_w_top']) / 2
    zt = p['front_h'] - p['wall_tb']
    return ws + dt * min(1.0, max(0.0, (z - (zt - p['inner_taper_h'])) / p['inner_taper_h']))


def outer_x(p, z):
    """The left side wall's outer face at height z: the inner face's taper, 6 mm out, its slope running on to the
    top (the right one is mirrored)."""
    dt = (p['inner_w'] - p['inner_w_top']) / 2
    za = p['front_h'] - p['wall_tb'] - p['inner_taper_h']
    return dt * max(0.0, (z - za) / p['inner_taper_h'])


def contour(p, inset, z0, y0, y1):
    """The frame's outside from z0 up, inset by that much (the groove), from Y y0 to y1, its top corners rounded
    corner_r - inset."""
    W, H = p['front_w'], p['front_h']
    za = H - p['wall_tb'] - p['inner_taper_h']
    zt = H - inset
    xz = [(inset, z0), (inset, za), (outer_x(p, zt) + inset, zt)]
    xz += [(W - x, z) for x, z in reversed(xz)]
    pts = [App.Vector(x, y0, z) for x, z in xz]
    b = Part.Face(Part.makePolygon(pts + pts[:1])).extrude(App.Vector(0, y1 - y0, 0))
    top = [e for e in b.Edges if abs(e.Vertexes[0].Point.y - e.Vertexes[1].Point.y) > 1e-6
           and abs(e.Vertexes[0].Point.z - zt) < 1e-6]
    return b.makeFillet(p['corner_r'] - inset, top)


def bracket_pockets(p, depth, kbd_x1):
    """The chassis brackets (flat on the side walls' inner faces, from the back face in) and their pockets; on the
    right, the knob tunnel's fin is cut away beside them, the pockets' size, up to the opening (kbd_x1)."""
    W, H = p['front_w'], p['front_h']
    (bw, bl, bt), (cz, cy, ct) = p['bracket_wht'], p['bracket_clear']
    za = H - p['wall_tb'] - p['inner_taper_h']

    def slab(z0, z1, x_out, x_in, y0, y1):
        """Between x_out and x_in mm from the left wall's inner face, both sides, following its taper."""
        zs = [z0] + ([za] if z0 < za < z1 else []) + [z1]
        xz = [(inner_x(p, z) - x_out, z) for z in zs] + [(inner_x(p, z) + x_in, z) for z in reversed(zs)]
        out = []
        for mirror in (False, True):
            pts = [App.Vector(W - x if mirror else x, y0, z) for x, z in xz]
            out.append(Part.Face(Part.makePolygon(pts + pts[:1])).extrude(App.Vector(0, y1 - y0, 0)))
        return out
    brackets, pockets = [], []
    for zc in [H - p['wall_tb'] - b for b in p['side_holes_below_top']]:
        brackets += slab(zc - bw / 2, zc + bw / 2, bt, 0.0, depth - bl, depth)
        pockets += slab(zc - bw / 2 - cz, zc + bw / 2 + cz, bt + ct, 0.05, depth - bl - cy, depth + 1)
        z0, z1 = zc - bw / 2 - cz, zc + bw / 2 + cz
        pockets.append(box(kbd_x1, z0, W - inner_x(p, z1) + 0.05, z1, depth - bl - cy, depth + 1))
    return brackets[0].fuse(brackets[1:]), pockets[0].fuse(pockets[1:])


def taper(p, y0, y1, grow=0.0):
    """The side walls' extra thickness at the top, both sides, from Y y0 to y1; grow: that much more inward."""
    W = p['front_w']
    ws = (W - p['inner_w']) / 2
    dt = (p['inner_w'] - p['inner_w_top']) / 2
    zt = p['front_h'] - p['wall_tb']
    za = zt - p['inner_taper_h']
    xz = [(ws - 0.5, za), (ws + grow, za), (ws + dt + grow, zt), (ws + dt + grow, zt + 0.5), (ws - 0.5, zt + 0.5)]
    out = []
    for mirror in (False, True):
        pts = [App.Vector(W - x if mirror else x, y0, z) for x, z in xz]
        out.append(Part.Face(Part.makePolygon(pts + pts[:1])).extrude(App.Vector(0, y1 - y0, 0)))
    return out[0].fuse(out[1])


def lcd_support(p, ws, wtb, wall_y, tunnel_x0, lcd, lcd_back_y):
    """The frame's posts and the support plate behind the LCD.

    wall_y: the LCD pocket walls' back face, where the outer rib rests; tunnel_x0: the knob tunnel's left face;
    lcd: the module's outline x0, z0, x1, z1; lcd_back_y: its back face."""
    W, H = p['front_w'], p['front_h']
    lx0, lz0, lx1, lz1 = lcd
    pt, rt, rh = p['sup_plate_t'], p['sup_rib_t'], p['sup_rib_h']
    py = wall_y + rh                                  # the plate's front face, on the posts' back faces
    x0 = ws + p['sup_clear']
    x1 = min(tunnel_x0 - p['sup_clear'], x0 + p['sup_max_w'])
    z0, z1 = lz0 - p['lcd_clear'], H - wtb - p['lcd_clear']
    plate = box(x0, z0, x1, z1, py, py + pt)

    # the rib grid: the outline and evenly spaced inner ribs
    nx = max(2, round((x1 - x0) / p['sup_pitch']))
    nz = max(2, round((z1 - z0) / p['sup_pitch']))
    xs = [x0 + rt / 2 + i * (x1 - x0 - rt) / nx for i in range(nx + 1)]
    zs = [z0 + rt / 2 + i * (z1 - z0 - rt) / nz for i in range(nz + 1)]
    ribs = [box(x - rt / 2, z0, x + rt / 2, z1, wall_y, py) for x in xs]
    ribs += [box(x0, z - rt / 2, x1, z + rt / 2, wall_y, py) for z in zs]
    ribs = ribs[0].fuse(ribs[1:])
    wi = p['sup_window_inset']
    if wi > 0:
        plate = plate.cut([box(xa + wi, za + wi, xb - wi, zb - wi, py - 1, py + pt + 1)
                           for xa, xb in zip(xs, xs[1:]) for za, zb in zip(zs, zs[1:])])

    # bumps on the inner crossings over the module
    bd0, bd1 = p['sup_bump_d']
    m = p['sup_bump_margin']
    bh = wall_y - lcd_back_y + p['sup_bump_preload']
    bumps = [Part.makeCone(bd0 / 2, bd1 / 2, bh, App.Vector(x, wall_y, z), App.Vector(0, -1, 0))
             for x in xs[1:-1] for z in zs[1:-1] if lx0 + m <= x <= lx1 - m and lz0 + m <= z <= lz1 - m]

    # the posts, from 1.1 mm behind the module to the plate, joined to a wall
    a, py0 = p['sup_post_w'], lcd_back_y + 1.1
    posts, loose, screws = [], [], []
    for side, v in p['sup_posts']:
        if side == 'left':
            b, c = (ws - 1, v - a / 2, ws + a, v + a / 2), (ws + a / 2 + 0.5, v)
        elif side == 'right':
            c = (x1 - 4.0, v)
            if side not in p['sup_posts_on_frame']:
                b = (tunnel_x0 - a, v - a / 2, tunnel_x0, v + a / 2)  # against the knob tunnel
                loose.append(box(b[0], b[1], b[2], b[3], py0, py))
                screws.append(c)
                continue
            # a bar from the screw under the plate's right edge to the knob tunnel, down to the face plate where
            # the module isn't (the LCD cavity is cut from it later)
            b = (c[0] - 2.5, v - a / 2, tunnel_x0 + 1, v + a / 2)     # 2.5: clear of the left part's split_comp
            posts.append(box(b[0], b[1], b[2], b[3], lcd_back_y - p['lcd_t'], py))
            screws.append(c)
            continue
        else:
            b, c = (v - a / 2, H - wtb - a, v + a / 2, H - wtb), (v, H - wtb - a / 2 - 0.5)
        if side == 'left':
            x = inner_x(p, b[3])                                  # against the wall, also where it tapers
            b = (x, b[1], x + a, b[3])
        (posts if side in p['sup_posts_on_frame'] else loose).append(box(b[0], b[1], b[2], b[3], py0, py))
        screws.append(c)
    hole, pilot, pd = p['sup_screw']
    pilots = [Part.makeCylinder(pilot / 2, pd + 1, App.Vector(cx, py + 1, cz), App.Vector(0, -1, 0))
              for cx, cz in screws]
    clear = p['sup_post_clear']
    keep_out = [box(bb.XMin - clear, bb.ZMin - clear, bb.XMax + clear, bb.ZMax + clear, wall_y - 1, py)
                for bb in (s.BoundBox for s in posts + loose)]
    posts = posts[0].fuse(posts[1:]).cut(pilots) if posts else None
    loose = Part.makeCompound([s.cut(pilots) for s in loose]) if loose else None
    support = plate.fuse(ribs.cut(keep_out)).fuse(bumps).cut(taper(p, wall_y - 1, py + pt + 1, p['sup_clear']))
    support = support.cut([Part.makeCylinder(hole / 2, pt + 2, App.Vector(cx, py - 1, cz), App.Vector(0, 1, 0))
                           for cx, cz in screws])
    P['_sup'] = {'plate_xz': [round(v, 2) for v in (x0, z0, x1, z1)], 'plate_y': [round(py, 2), round(py + pt, 2)],
                 'ribs_y': [round(wall_y, 2), round(py, 2)], 'grid': [nx, nz], 'bumps': len(bumps),
                 'bump_h': round(bh, 2), 'screws_xz': [(round(cx, 2), round(cz, 2)) for cx, cz in screws]}
    return posts, loose, support.removeSplitter()


def stairs(p, y0, y1):
    """The staircase seam: [(x, ya, yb)], the seam's X over each depth band, front to back."""
    t, d = p['face_t'], p['frame_depth']
    ys = [y0, y0 + t / 2, y0 + t, y0 + t + (d - t) / 2, y1]
    n = len(ys) - 1
    return [(p['split_x'] + (k - (n - 1) / 2) * p['split_step'], ys[k], ys[k + 1]) for k in range(n)]


def split_parts(frame, p):
    """The frame in two print parts, as placed in the model: left of the stairs and right of them, each reaching
    over the seam by its split_comp."""
    H = p['front_h']
    bb = frame.BoundBox
    big = 10.0
    steps = stairs(p, bb.YMin, bb.YMax)
    p['_stairs_x'] = [s[0] for s in steps]

    def region(dx):
        r = [box(-big, -big, x + dx, H + big, ya - (big if k == 0 else 0), yb + (big if k == len(steps) - 1 else 0))
             for k, (x, ya, yb) in enumerate(steps)]
        return r[0].fuse(r[1:])
    cl, cr = p['split_comp']
    left = frame.common(region(cl)).removeSplitter()
    right = frame.cut(region(-cr)).removeSplitter()
    return left, right


def stl(shape, path, tol=0.05):
    v, f = shape.tessellate(tol)
    Mesh.Mesh([[v[i] for i in tri] for tri in f]).write(path)


def print_pose(shape):
    """Face down on the bed: the front face (smallest Y) to z = 0, the part's height along the bed's Y."""
    s = shape.copy()
    s.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 90)     # (x, y, z) -> (x, -z, y)
    b = s.BoundBox
    s.translate(App.Vector(-b.XMin, -b.YMin, -b.ZMin))
    return s


def fit_report(shapes, active):
    p = P
    rep = {}

    def overlap(a, b):
        try:
            return round(shapes[a].common(shapes[b]).Volume, 2)
        except Exception as e:  # noqa: BLE001
            return str(e)
    rep['lcd_vs_keyboard_mm3'] = overlap('ref_lcd_LP097X02', 'ref_keyboard_F9354-5')
    rep['lcd_vs_frame_mm3'] = overlap('ref_lcd_LP097X02', 'frame_9374_ipad')
    rep['keyboard_vs_frame_mm3'] = overlap('ref_keyboard_F9354-5', '_frame_no_bosses')
    rep['bosses_in_keyboard_envelope_mm3'] = overlap('ref_keyboard_F9354-5', '_bosses')  # the panel's holes
    rep['bnc_vs_frame_mm3'] = overlap('ref_bnc', 'frame_9374_ipad')
    lx0, lz0 = p['lcd_x0'], p['lcd_z0']
    kx0 = p['kbd'][0] + p['kbd_dx']
    rep['gap_lcd_to_keyboard_mm'] = round(kx0 - (lx0 + p['lcd_w']), 2)
    rep['gap_lcd_to_keyboard_tunnel_mm'] = round(kx0 - p['kbd_tunnel_wall'] - (lx0 + p['lcd_w']), 2)
    rep['keyboard_opening_xz'] = [round(p['kbd'][0] + p['kbd_dx'], 2), round(p['kbd'][1] + p['kbd_dz'], 2),
                                  round(p['kbd'][2] + p['kbd_dx'], 2), round(p['kbd'][3] + p['kbd_dz'], 2)]
    rep['keyboard_shift_dx_dz'] = [p['kbd_dx'], p['kbd_dz']]
    rep['keyboard_to_bnc_strip_mm'] = round(p['kbd'][1] + p['kbd_dz'] - p['bnc_strip'][3], 2)
    rep['keyboard_to_top_wall_mm'] = round(p['front_h'] - p['wall_tb'] - (p['kbd'][3] + p['kbd_dz']), 2)
    rep['keyboard_holes_xz'] = p['_kbd_holes_xz']
    rep['boss_vs_lcd_mm3'] = overlap('ref_lcd_LP097X02', '_bosses')
    rep['keyboard_back_beyond_frame_mm'] = round(p['_kbd_back_y'] - p['_frame_back_y'], 2)
    rep['keyboard_front_behind_frame_front_mm'] = round(p['_kbd_front_y'] - (p['lcd_front_y'] - p['face_t']), 2)
    rep['boss_y'] = p['_boss_y']
    rep['top_boss_to_top_wall_mm'] = round(p['front_h'] - p['wall_tb'] - (max(z for x, z in p['_kbd_holes_xz'])
                                                                          + p['kbd_boss_od'] / 2), 2)
    rep['top_wall_left_over_lcd_ear_pocket_mm'] = round(p['front_h'] - p['_lcd_cavity_top_z'], 2)
    rep['lcd_top_ear_pocket_into_top_wall_mm'] = round(max(0, p['_lcd_cavity_top_z'] - (p['front_h'] - p['wall_tb'])),
                                                       2)
    rep['lcd_top_into_top_wall_mm'] = round(lz0 + p['lcd_h'] + p['lcd_clear'] - (p['front_h'] - p['wall_tb']), 2)
    rep['lcd_cavity_x'] = p['_lcd_cavity_x']
    rep['side_holes_yz'] = p['_side_holes_yz']
    rep['side_hole_wall_under_head_mm'] = [round(inner_x(p, z) - outer_x(p, z) - p['side_hole_head_depth']
                                                 - p['bracket_wht'][2] - p['bracket_clear'][2], 2)
                                           for y, z in p['_side_holes_yz']]
    # the gap between the knob tunnel's right wall (the fin) and the right side wall, at the opening's bottom and
    # top and at the side holes (a bracket or a screw end there)
    kx1t = p['kbd'][2] + p['kbd_dx'] + p['kbd_tunnel_wall']
    rep['keyboard_fin_to_right_wall_mm'] = {round(z, 1): round(p['front_w'] - inner_x(p, z) - kx1t, 2)
                                            for z in [p['kbd'][1] + p['kbd_dz'], p['kbd'][3] + p['kbd_dz']]
                                            + [z for y, z in p['_side_holes_yz']]}
    zt = p['front_h'] - p['wall_tb']
    rep['inner_w_bottom_top'] = [round(p['front_w'] - 2 * inner_x(p, 0), 2), round(p['front_w'] - 2 * inner_x(p, zt), 2)]
    rep['outer_w_bottom_wall_top'] = [round(p['front_w'] - 2 * outer_x(p, v), 2) for v in (0, zt, p['front_h'])]
    rep['keyboard_tunnel_to_top_wall_mm'] = round(p['front_h'] - p['wall_tb'] - (p['kbd'][3] + p['kbd_dz']
                                                                                 + p['kbd_tunnel_wall']), 2)
    rep['bottom_boss_to_bnc_window_mm'] = round(min(z for x, z in p['_kbd_holes_xz']) - p['kbd_boss_od'] / 2
                                                - p['bnc_strip'][3], 2)
    rep['gap_lcd_to_bnc_strip_mm'] = round(lz0 - p['bnc_strip'][3], 2)
    ws = (p['front_w'] - p['inner_w']) / 2
    rep['side_wall_mm'] = ws
    rep['lcd_to_left_wall_mm'] = round(lx0 - ws, 2)
    rep['lcd_ear_pocket_to_left_wall_mm'] = round(p['_lcd_cavity_x'][0] - ws, 2)
    ce = p['lcd_ear_clear']
    rep['lcd_left_ear_pockets_into_left_wall_mm'] = [round(inner_x(p, lz0 + z1 + ce) - (lx0 + x0 - ce), 2)
                                                     for x0, z0, x1, z1 in p['lcd_ears'] if x0 < 0]
    rep['lcd_ear_pocket_to_keyboard_tunnel_mm'] = round(kx0 - p['kbd_tunnel_wall'] - p['_lcd_cavity_x'][1], 2)
    rep['groove_wall_left_mm'] = {'outside': p['groove_from_outside'],
                                  'inside': round(ws - p['groove_from_outside'] - p['groove_w'], 2)}
    rep['bnc_strip_inside_walls'] = p['bnc_strip'][0] >= ws and p['bnc_strip'][2] <= p['front_w'] - ws
    rep['bnc_strip_to_fins_mm'] = [round(p['bnc_strip'][0] - ws - p['bnc_fin_w'], 2),
                                   round(p['front_w'] - ws - p['bnc_fin_w'] - p['bnc_strip'][2], 2)]
    rep['keyboard_right_past_bnc_strip_mm'] = round(p['kbd'][2] + p['kbd_dx'] - p['bnc_strip'][2], 2)
    rep['lcd_left_margin_mm'] = round(lx0, 2)
    rep['lcd_top_margin_mm'] = round(p['front_h'] - (lz0 + p['lcd_h']), 2)
    rep['keyboard_right_margin_mm'] = round(p['front_w'] - (p['kbd'][2] + p['kbd_dx']), 2)
    rep['keyboard_over_card_slot'] = (p['kbd'][2] + p['kbd_dx']) > p['card_slot'][0]
    rep['active_area_xz'] = [round(v, 1) for v in active]
    win_x1 = active[2] + p['lcd_window_margin']
    rep['lcd_window_right_x'] = round(win_x1, 2)
    rep['stairs_x'] = p['_stairs_x']
    rep['left_part_face_beside_lcd_window_mm'] = [round(x - win_x1, 2) for x in p['_stairs_x'][:2]]  # front, back half
    rep['stairs_to_keyboard_tunnel_mm'] = round(kx0 - p['kbd_tunnel_wall'] - max(p['_stairs_x']), 2)
    crt = p['crt_screen']
    rep['active_vs_crt_screen_mm'] = {'w': round(p['lcd_active_w'] - (crt[2] - crt[0]), 1),
                                      'h': round(p['lcd_active_h'] - (crt[3] - crt[1]), 1)}
    rep['frame_volume_cm3'] = round(shapes['frame_9374_ipad'].Volume / 1000, 1)
    rep['support'] = p['_sup']
    rep['support_vs_lcd_mm3'] = overlap('lcd_support', 'ref_lcd_LP097X02')
    rep['support_vs_frame_mm3'] = overlap('lcd_support', 'frame_9374_ipad')
    rep['support_vs_keyboard_mm3'] = overlap('lcd_support', 'ref_keyboard_F9354-5')
    rep['loose_posts_vs_frame_mm3'] = overlap('ref_sup_posts_loose', 'frame_9374_ipad')
    rep['loose_posts_vs_support_mm3'] = overlap('ref_sup_posts_loose', 'lcd_support')
    rep['loose_posts_vs_lcd_mm3'] = overlap('ref_sup_posts_loose', 'ref_lcd_LP097X02')
    rep['loose_posts_xyz_size'] = [[round(v, 2) for v in (b.XLength, b.YLength, b.ZLength)]
                                   for b in (s.BoundBox for s in shapes['ref_sup_posts_loose'].Solids)]
    # the pockets are deeper than the wall left inside the groove: there they open into it, in the back groove_depth
    rep['bracket_pocket_into_groove_mm'] = round(p['bracket_wht'][2] + p['bracket_clear'][2]
                                                 - (ws - p['groove_from_outside'] - p['groove_w']), 2)
    rep['brackets_vs_frame_mm3'] = overlap('ref_brackets', 'frame_9374_ipad')
    rep['brackets_vs_support_mm3'] = overlap('ref_brackets', 'lcd_support')
    rep['brackets_vs_keyboard_mm3'] = overlap('ref_brackets', 'ref_keyboard_F9354-5')
    rep['support_back_to_side_hole_mm'] = round(p['_side_holes_yz'][0][0] - p['side_hole_head_d'] / 2
                                                - p['_sup']['plate_y'][1], 2)
    bed = p['bed']
    for name in ('print_left', 'print_right', 'print_support'):
        b = shapes['_' + name].BoundBox
        rep[name + '_size_mm'] = [round(b.XLength, 2), round(b.YLength, 2), round(b.ZLength, 2)]
        rep[name + '_fits_bed'] = b.XLength <= bed[0] and b.YLength <= bed[1] and b.ZLength <= bed[2]
        rep[name + '_volume_cm3'] = round(shapes['_' + name].Volume / 1000, 1)
    rep['split_parts_overlap_cm3'] = round((shapes['_print_left'].Volume + shapes['_print_right'].Volume
                                            - shapes['frame_9374_ipad'].Volume) / 1000, 3)
    rep['split_parts_solids'] = [len(shapes['_print_left'].Solids), len(shapes['_print_right'].Solids)]
    return rep


def previews(shapes, path_prefix):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    colors = {'frame_9374_ipad': (0.55, 0.57, 0.6, 0.55), 'ref_lcd_LP097X02': (0.1, 0.1, 0.12, 1),
              'ref_lcd_active': (0.15, 0.3, 0.55, 1), 'ref_keyboard_F9354-5': (0.82, 0.82, 0.78, 1),
              'ref_knobs': (0.35, 0.35, 0.37, 1), 'ref_bnc': (0.8, 0.7, 0.3, 1),
              'lcd_support': (0.85, 0.45, 0.2, 1)}
    meshes = {}
    for name, col in colors.items():
        v, f = shapes[name].tessellate(0.4)
        meshes[name] = ([(a.x, a.y, a.z) for a in v], f, col)

    # front view: draw back to front (larger Y first)
    fig, ax = plt.subplots(figsize=(11, 6.6), dpi=130)
    polys = []
    for name, (v, f, col) in meshes.items():
        for tri in f:
            pts = [v[i] for i in tri]
            polys.append((sum(q[1] for q in pts) / 3, [(q[0], q[2]) for q in pts], col))
    polys.sort(key=lambda t: -t[0])
    from matplotlib.collections import PolyCollection
    ax.add_collection(PolyCollection([q[1] for q in polys], facecolors=[q[2] for q in polys], edgecolors='none'))
    for name in ('ref_orig_crt_screen', 'ref_orig_keyboard', 'ref_orig_keyboard_insert'):
        e = shapes[name]
        xs = [vv.Point.x for vv in e.Vertexes] + [e.Vertexes[0].Point.x]
        zs = [vv.Point.z for vv in e.Vertexes] + [e.Vertexes[0].Point.z]
        ax.plot(xs, zs, '--', color='red', lw=0.9)
    sx = P['_stairs_x']
    ax.axvspan(min(sx), max(sx), color=(1, 0.6, 0), alpha=0.35, lw=0)
    ax.text(max(sx) + 2, 2, 'print seam, stairs X %.1f .. %.1f' % (min(sx), max(sx)), color=(0.7, 0.3, 0),
            fontsize=8)
    ax.set_xlim(-5, P['front_w'] + 5)
    ax.set_ylim(-5, P['front_h'] + 5)
    ax.set_aspect('equal')
    ax.set_title('9374 front with iPad 2 LCD (red dashed: original CRT screen and keyboard; orange: print seam)')
    ax.set_xlabel('mm')
    fig.tight_layout()
    fig.savefig(path_prefix + '_front.png')
    plt.close(fig)

    fig = plt.figure(figsize=(10, 7), dpi=120)
    ax = fig.add_subplot(projection='3d')
    for name, (v, f, col) in meshes.items():
        tris = [[(v[i][0], v[i][1], v[i][2]) for i in tri] for tri in f]
        ax.add_collection3d(Poly3DCollection(tris, facecolors=[col], edgecolors='none'))
    ax.set_xlim(0, P['front_w'])
    ax.set_ylim(-60, 120)
    ax.set_zlim(0, 210)
    ax.set_box_aspect((P['front_w'], 180, P['front_h']))
    ax.view_init(elev=18, azim=-62)
    ax.set_xlabel('X')
    ax.set_ylabel('Y (depth)')
    ax.set_zlabel('Z')
    fig.tight_layout()
    fig.savefig(path_prefix + '_iso.png')
    plt.close(fig)

    # the LCD support from the module's side, with the frame's posts, shaded by depth
    fig, ax = plt.subplots(figsize=(9, 7.4), dpi=120)
    polys = []
    for name, col in (('lcd_support', None), ('_sup_posts', (0.4, 0.42, 0.45, 1)),
                      ('ref_sup_posts_loose', (0.4, 0.42, 0.45, 1))):
        if name not in shapes:
            continue
        v, f = shapes[name].tessellate(0.2)
        for tri in f:
            pts = [v[i] for i in tri]
            y = sum(q.y for q in pts) / 3
            c = col or (0.95 - 0.04 * (y - 3), 0.55 - 0.04 * (y - 3), 0.25, 1)
            polys.append((y, [(q.x, q.z) for q in pts], tuple(min(1, max(0, k)) for k in c)))
    polys.sort(key=lambda t: -t[0])
    ax.add_collection(PolyCollection([q[1] for q in polys], facecolors=[q[2] for q in polys], edgecolors='none'))
    l = shapes['ref_lcd_LP097X02'].BoundBox
    lx0, lz0 = P['lcd_x0'], P['lcd_z0']
    ax.plot([lx0, lx0 + P['lcd_w'], lx0 + P['lcd_w'], lx0, lx0], [lz0, lz0, lz0 + P['lcd_h'], lz0 + P['lcd_h'], lz0],
            '--', color='k', lw=0.8)
    for cx, cz in P['_sup']['screws_xz']:
        ax.plot(cx, cz, '+', color='b', ms=8)
    ax.set_xlim(l.XMin - 8, l.XMax + 8)
    ax.set_ylim(l.ZMin - 8, l.ZMax + 8)
    ax.set_aspect('equal')
    ax.set_title('LCD support seen from the module (dashed: module outline, grey: posts, +: screws)')
    fig.tight_layout()
    fig.savefig(path_prefix + '_support.png')
    plt.close(fig)


def main():
    drw_shift(P)
    place_parts(P)
    doc = App.newDocument('front_panel_9374')
    shapes, active = build(doc)
    base = os.path.join(HERE, 'front_panel_9374')
    doc.saveAs(base + '.FCStd')
    Part.export([o for o in doc.Objects if o.TypeId == 'Part::Feature' and not o.Name.startswith('ref_orig')],
                base + '.step')
    Mesh.export([doc.getObject('frame_9374_ipad')], os.path.join(HERE, 'frame_9374_ipad.stl'))
    left, right = split_parts(shapes['frame_9374_ipad'], P)
    for name, part in (('print_left', left), ('print_right', right)):
        posed = print_pose(part)
        shapes['_' + name] = posed
        o = doc.addObject('Part::Feature', name)
        o.Shape = part
        stl(posed, os.path.join(HERE, 'frame_9374_ipad_%s.stl' % name.split('_')[1]))
    # the support plate face down (its back on the bed), ribs and bumps up
    sup = shapes['lcd_support'].copy()
    sup.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), -90)   # (x, y, z) -> (x, z, -y)
    b = sup.BoundBox
    sup.translate(App.Vector(-b.XMin, -b.YMin, -b.ZMin))
    shapes['_print_support'] = sup
    stl(sup, os.path.join(HERE, 'lcd_support.stl'))
    Part.export([doc.getObject('print_left'), doc.getObject('print_right'), doc.getObject('lcd_support')],
                base + '_parts.step')
    doc.save()
    rep = fit_report(shapes, active)
    with open(base + '_fit.json', 'w') as f:
        json.dump({'parameters': P, 'fit': rep}, f, indent=1)
    for k, v in rep.items():
        print('%-28s %s' % (k, v))
    previews(shapes, base)


main()
