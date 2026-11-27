# 21 — 9374 front panel mechanics: an iPad 2 LCD in place of the CRT

Goal: a new front frame for the 9374 that keeps the existing keyboard subpanel and the BNC row and takes an
iPad 2 9.7" LCD where the 9" CRT was. The LCD may sit a little forward, left and down of the CRT, and the
keyboard may move. The model is `hw/front_panel_9374/front_panel.py` (FreeCAD, parametric).

## 1. Sources

| Source | What it gives |
|---|---|
| 9374/M/L/TM service manual, June 1996 (`archive/9374/LeCroy_9374M-L-TM_Service_Manual.pdf`, PDF page 433 = manual page 8-20) | **Figure 8.11 "DSO Dimensions"**, dimensioned in mm |
| Same manual, section 8 (PDF pages 414–433) | exploded views and parts lists: Figure 8.3 front frame (PDF 419), 8.3.1 front panel assembly list (PDF 420), Figure 8.9 front view (PDF 431) |
| `archive/9374/Plastic_STL/` (not published) | STL models of the 10 mm and 14 mm knobs |
| `archive/9374/Images/` | photos of a 9374L (front, side with the cover off) |
| Operator manual (`93XX_Operators_Manual_(Complete)Final.pdf`) | CRT viewing area 12.5 × 17.5 cm, 9" diagonal |
| LP097X02 data, from third-party sheets (lcds-screen.com, manualmachine.com) | LCD active area |
| The user's 600 dpi scan of the panel's front (not published) [scan] | LCD outline, black screen area, mounting ears |

The service manual is a scan without text. Its contents (PDF pages 5–12) and the section 8 pages were read with
OCR (rapidocr) and rendered at 200 and 600 dpi.

## 2. Official dimensions (Figure 8.11) [S8.11]

| | mm |
|---|---|
| Front, width × height | **368 × 210** |
| Depth: body / with the front handle and rear feet | 346 / 380 |
| Top view: overall length, and its parts | 396 = 67 + 250 + 63 (handle, body, rear) |
| Rear panel | 220 × 378 |
| Feet (front view) | 44 from each side, 279 apart |
| Weight | 11.5 kg |

Resellers quote 370 × 210 × 410 mm and 13 kg (the same numbers as the 9354AL), which is consistent but not official.

**Measured on the instrument [user, 2026-11-19]:** the front frame's side walls are **365 mm apart outside and 355 mm
inside**: 5 mm walls. Figure 8.11's 368 mm is the widest point. The frame outline on the drawing measures about
365.8 mm, so the extra is the side bumps (handle hubs) [inferred]. The model shifts the X values of §4, which were
measured from the 368 mm line, by −1.5 mm onto the 365 mm frame (bumps assumed symmetric). The features right of
the display then move with the new frame's extra 2 mm (below).

The frame's **opening for the knob panel (F9354-5) is 130 × 164 mm and 31 mm deep** [user]. The drawing shows
only the visible grey insert (about 133 × 153 mm, §4). The opening's position is not measured yet: the model centres
it on the insert.

The **BNC strip window is 351 × 30 mm** [user]. The original frame has **no bottom part**: below the BNC panel's top
edge it is open between the side walls, and the left and right walls end at the BNC panel's edges [user]. The BNC
panel (on the main board) fills that gap.

The **panel assembly is 25 mm thick** [user]. Its **four mounting holes** are 20 mm from its left edge, 4 mm from the
right, and 3 mm from the top and the bottom [user]. It sits on bosses whose seat is **26 mm behind the frame's front
face**; the bosses run from there to the back face, **5 mm** in the 31 mm deep tunnel [user]. The screws are
presumably the four PT KA 35×20 of list 8.3.1 item 2.12 (3.5 mm thread-forming) [inferred]. The bosses are
**Ø 8 mm with a Ø 3.5 mm hole** [user].

**The new frame is 2 mm wider than the original**, 367 mm outside, for the original's 355 mm inside with 6 mm
walls. The 2 mm are added in the knob half, beside the display. The display half keeps its place from the left
wall.

**The inside is not square** [user, 2026-11-20]: 350 mm under the top wall, widening to 355 mm 90 mm below it and
straight from there down. The case cover has the same shape and its edge goes into the frame's groove [user], so
the outside and the groove follow it: the walls stay 6 mm, the outside is 367 mm up to Z 114 and narrows to 362 at
the top wall's inner face, its slope running on to 361.7 at the top (`inner_w_top`, `inner_taper_h`).

**The first print** (365 mm outside, 353 inside in the model) measured about 350 inside [user, 2026-11-20]: the
upper back edge was 208 mm on the display part (209 in the model) and 142 on the knob part (144). The knob opening
fits exactly, and the shortfall is at the seam between the two parts [user]. So each part now reaches over the
seam by its measured shortfall, 1 mm on the left part and 2 mm on the right (`split_comp`, §6). The model parts
overlap by that much and should meet when printed.

**Fins** on both side walls beside the BNC panel stand 1.5 mm into the opening, are 6 mm deep from the front face
and run the panel's height [user]. They leave 352 mm between them, 0.5 mm each side of the 351 mm BNC panel (first
asked for 2.5 mm, which does not fit at 355 inside).

The **walls are 6 mm** and the **top corners are rounded R6** [user]. The
walls have a **2.5 mm groove for the case parts** (the covers), **2 mm deep** from the back face, in the side walls
and the top wall, following the taper and the corners with **R4 / R1.5** [user, widened from 2 mm on 2026-11-20]. It
is 2 mm from the outside, leaving 1.5 mm of wall inside it.

**Chassis mounting:** an M4 hole in each side wall **8.5 mm from the back face, 27 and 142 mm below the top wall's
inner face**, with a **Ø 9 × 1 mm** recess for the large screw heads [user, 2026-11-20]. The model makes the recess a
counterbore from the outside and the hole Ø 4.5 mm [design]; the screws are presumably oval head M4×5 (list 8.3.1
items 2.3 / 2.4) [inferred]. The **brackets** inside are **17 mm wide, 1.5 mm thick and go 15 mm in from the back
face** [user]; pockets in the walls' inner faces take them flush.

## 3. Front panel parts (Figure 8.3, list 8.3.1)

| Item | Part | Note |
|---|---|---|
| 2.1 | Front frame FF 93X1 | the part to replace |
| 2.3 / 2.4 | Front frame bracket 709 3XX 091 ×4, screw oval head M4×5 ×4 | how the frame holds to the chassis [measure] |
| 2.5 | **Front panel assembly F9354-5** | the whole light-grey insert: soft keys, MENU knobs, TIMEBASE + TRIGGER, CHANNELS, ZOOM + MATH |
| 2.6 / 2.7 | Keyboard assembly 729 354 513 on PCB assembly 9354-5 | rubber keypad on a PCB |
| 2.9 / 2.10 | Knobs: 10 mm ×7 (709 3XX 511), 14 mm ×4 (709 3XX 521) | 11 knobs, as in `fp_map_9304` |
| 2.11 | 20-line flat cable | keyboard to the processor side |
| 2.12 | Screw PT KA 35×20 ×4 | [measure: what they hold] |
| 2.13–2.22 | Raster monitor kit: CRT, deflection board, yoke, video board, cables | all removed with the LCD |

The BNCs are on the main board and come through the bottom strip of the frame.

## 4. Front layout measured off Figure 8.11 [drw]

Measured at 600 dpi on the front view. The scale is 4.125 px/mm across, from the 368 mm dimension, and
4.105 px/mm vertically, from 210 mm. **About ±1.5 mm: check with calipers before cutting anything.**
X is from the left end of the 368 mm dimension; **subtract 1.5 mm for the frame's left outer edge** (§2). Z is up
from the frame's bottom outer edge.

| Feature | X | Z | Size |
|---|---|---|---|
| CRT visible screen | 28.6 … 205.8 | 52.6 … 184.9 | 177 × 132 (the manual: 175 × 125) |
| CRT bezel | 22.8 … 211.6 | 46.3 … 189.8 | |
| Keyboard insert F9354-5 | 211.6 … 344.9 | 39.0 … 192.4 | 133 × 153 |
| BNC strip (measured: 351 × 30 mm, §2) | 12.4 … 354.2 | 6.1 … 33.4 | |
| BNC centres (CH1–4, EXT, CAL) | 48.7, 98.4, 149.3, 200.2, 255.3, 334.3 | 20.0 | |
| PC card slot (CPU-card option, unused with the BBB) | 348 … 359 | 40.7 … 100.4 | |
| Label strip above the CRT | 22.8 … 210 | 193.4 … 203.9 | |

Knob centres on the original panel (10 / 14 = knob diameter):

| Knob | X | Z | Ø |
|---|---|---|---|
| DELAY | 240.7 | 174.7 | 10 |
| TIME/DIV | 241.5 | 146.7 | 14 |
| LEVEL | 269.3 | 146.7 | 10 |
| OFFSET | 328.0 | 174.7 | 10 |
| VOLTS/DIV | 328.0 | 146.7 | 14 |
| MENU KNOB 1 / 2 | 241.5 | 103.3 / 77.2 | 10 |
| POSITION (A, B) | 294.1 / 331.2 | 88.7 | 10 |
| ZOOM (A, B) | 294.3 / 331.2 | 60.2 / 59.5 | 14 |

The names come from the 9374L photo and the panel map; the soft keys are a column at X ≈ 220.

Knob models [STL]: 10 mm knob Ø 10.16 × 14.15 mm, 14 mm knob Ø 13.95 × 17.24 mm. The bore end is at the STL's
y = 0 (bore radius about 2.1 mm), and the cap is at y = max.

## 5. The iPad 2 LCD [LCD]

LG LP097X02 family, 1024 × 768:
- active area 196.608 × 147.456 mm, pixel pitch 0.192 mm;
- outline by suffix:
  - SLA2 / SLEA / SLQA: 210.35 × 166.25 × 3.4 mm;
  - SLQ1 / SLN1: 210.32 × 164.37 × 2.88 mm;
  - SLAA: 210.53 × 166.53 × 3.51 mm;
- PCB area 5.2–5.8 mm.

**The user's panel, scanned [scan]** (front view, portrait, 600 dpi, about ±0.3 mm):
- outline **167.1 × 209.4 mm**. The long side reads 208.0 at the module's edge and 209.4 including a dark band on
  one end (most likely the scanner's shadow), so the model uses 209.4. The short side is 0.8 mm more than the
  datasheet's;
- the black screen area is 151.5 × 200.2 mm: 6.4 / 9.2 mm in from the long sides (the 9.2 one is taped) and 4.8 /
  4.4 mm from the short ends. The 196.6 × 147.5 mm active area is taken as centred in it;
- **four metal mounting ears**, about 6–8 mm wide and 3–5 mm proud of the outline:
  - one on a long side, 3.2–9.7 mm from a corner;
  - two on one short end, at 2.8–7.9 and 2.1–10.0 mm from the long sides;
  - one on the other short end, 3.8–10.2 mm from a long side.

In the model the panel is landscape with the taped long side at the bottom: the long-side ear is then at the top
near the right end, the two-ear end on the left. That turn puts no ear into the BNC panel. Rotated 180°, the
long-side ear would point down into it. Still to check: the thickness and where the flex leaves.

The active area is 19 mm wider and 15 mm taller than the CRT's visible screen.

## 6. The design, v0 (`hw/front_panel_9374/`)

`freecadcmd hw/front_panel_9374/front_panel.py` builds everything from the table `P` (each entry tagged with its
source):

| Output | What |
|---|---|
| `front_panel_9374.FCStd` | the FreeCAD document; it embeds the archive knob meshes, so it is not versioned |
| `front_panel_9374.step` | the new frame plus the reference bodies (LCD, keyboard block, knob cylinders, BNCs) |
| `frame_9374_ipad.stl` | the new frame alone |
| `frame_9374_ipad_left.stl`, `_right.stl`, `lcd_support.stl` | the print parts, posed for printing |
| `front_panel_9374_parts.step` | the print parts as placed in the model |
| `front_panel_9374_fit.json` | parameters and the fit check |
| `front_panel_9374_front.png`, `_iso.png`, `_support.png` | previews |

**Placement** (coordinates from the frame's left outer edge and the instrument's bottom; all values in the fit JSON):
- **BNC panel:** 351 × 30 mm [user], centred (X 8 … 359, 2 mm to each side wall, 0.5 mm to each fin) [est], Z 5 …
  35 [est]: the BNC centres measured off the drawing (Z 20) are then in its middle. The side walls end at Z 5
  [user: at the panel's edges]. Below Z 35 the frame has only the side walls and their 1.5 × 6 mm fins (Y −3.5 …
  2.5).
- **LCD** (scanned outline, §5): X 10.4 … 219.8 [user: the earlier 5 mm move right], Z 36.0 … 203.1, glass
  front at Y = −1. Its bottom edge is 1 mm above the BNC panel, with no pocket wall there. Placed lower than that, the
  top ear would not fit under the top wall.
  - The active area is X 16.6 … 213.2, Z 47.2 … 194.7.
  - The cavity for the module and its ears is cut from everything. The ears' pockets (0.5 mm clearance) reach
    0.1 mm short of the left wall's inner face at the bottom; the upper left ear's pocket goes 1.5 mm into the
    wall's taper. The right ear's pocket ends at X 224.8, on the knob tunnel's left wall. The top ear's pocket goes
    4.3 mm into the top wall, leaving 1.7 mm of wall above it over 7.5 mm.
- **Knob panel (F9354-5):** the 130 × 164 mm opening [user], against the display and its top on the LCD's top
  [user]: X 226.8 … 356.8, Z 39.1 … 203.1. A 2 mm tunnel wall around the opening runs back to the frame depth. On
  the left it is the wall beside the LCD cavity (the right ear's pocket, `kbd_to_lcd_cavity`); at the top it merges
  into the top wall. On the right it is a fin [user] standing free of the side wall: the gap is 2.2 mm from the
  bottom up to Z 114, narrows with the taper (0.45 mm at Z 177) and closes at Z 193. The opening is 7 mm right of
  the LCD, 0.9 mm under the top wall and 4 mm above the BNC panel; its right edge is 2.2 mm short of the BNC panel's
  right end. It covers the PC card slot position.
- **Panel mounting:** four 5 mm bosses at X 246.8 / 352.8, Z 42.1 / 200.1, from Y 22.5 (26 mm behind the front face)
  to the back face [user]. The assembly takes Y −2.5 … 22.5: its front is 1 mm behind the frame's front face.
  The bosses alone were too fragile [user], so **fins 10 mm wide and 3 mm thick** run along the opening's bottom and
  top edges at the back face (Y 24.5 … 27.5), across its full width into the tunnel walls, with the bosses in them.
  They are 2 mm behind the panel's back; the middle of the opening stays free for the panel's cable.
- **New frame:**
  - an inverted U: 367 wide (362 at the top wall, §2), Z 5 … 210, 31 mm deep from the front face (the knob opening's depth [user]), R6 top
    corners;
  - 6 mm side and top walls (355 mm inside, 350 under the top wall), no bottom wall [user], the BNC fins;
  - the cover groove: 2.5 × 2 mm, 2 mm from the outside, in the side walls and the top wall, R4 / R1.5 at the
    corners [user];
  - the M4 chassis holes: Y 19, Z 62 and 177, in both side walls, Ø 4.5 mm with a Ø 9 × 1 mm counterbore;
  - the bracket pockets on them, in the walls' inner faces, following the taper: 17.6 mm (Z) × 15.5 mm from the
    back face × 1.7 mm deep (0.3 / 0.5 / 0.2 mm clearance), leaving 3.3 mm of wall under the screw head. On the
    right the brackets sit between the wall and the knob fin, and the fin is cut away beside each pocket, the
    pocket's size (17.6 mm × 15.5 mm from the back), so the bracket has the room up to the knob opening's edge. The pockets are 0.2 mm deeper than the 1.5 mm of wall inside the groove, so over the
    groove's 2 mm depth at the back face they open into it;
  - a 2.5 mm face plate in front of the glass, with a window of the active area + 1 mm;
  - the knob panel window (the 130 × 164 opening);
  - a 2 mm pocket wall around the LCD's sides and top (0.4 mm clearance).

- **LCD support:** the panel is thin and flexes, so a ribbed plate holds it from behind:
  - **Plate:** X 7 … 223.8 (217 mm, for the bed; its top left corner follows the wall's taper with 1 mm clearance), Z 35.6 … 203.6, 2 mm thick at Y 9.5 … 11.5. Each grid cell is open except for a 6 mm
    flange, for weight and for the backlight's heat.
  - **Ribs:** 1.6 mm thick and 6 mm tall toward the module, in a 6 × 5 grid. The outer rib rests on the LCD
    pocket walls' back faces (Y 3.5).
  - **Bumps:** at the 20 inner rib crossings, cones Ø 6 → 4 mm, 1 mm tall, touching the module's back (Y 2.5) with
    no preload. `sup_bump_preload` adds some; felt or foam dots on the bumps are the alternative.
  - **Mounting:** six M2.5 × 6 thread-forming screws from behind into six **separate 9 × 9 mm posts, glued
    on** [user], 5.9 mm tall (Y 3.6 … 9.5): two against the left wall (Z 50, 185; the upper one where the wall
    tapers), two against the knob tunnel's left wall (X 215.8 … 224.8, screws at X 219.8, Z 50, 185) and two under
    the top wall (X 75, 150). They are in the model as `ref_sup_posts_loose`, and the ribs keep 0.4 mm clear of
    them. The posts start 1.1 mm behind the module; the pilots are Ø 2.2, 5 mm deep and blind toward the module.
    The bottom has no post, because the BNC panel is there. (`sup_posts_on_frame` builds a side's posts into the
    frame instead.)
  - **Clearances:** the plate's back is 3 mm in front of the M4 side holes' counterbores. Not modelled yet: the
    LCD flex, which needs a gap in the ribs where it leaves.

**Fit check** (in the JSON): no overlap between the LCD (with its ears), the knob panel, its bosses, the BNCs, the
LCD support and the frame. The tightest places:
- the top bosses: they reach 0.1 mm into the top wall and merge with it;
- the knob panel: 0.9 mm to the top wall;
- the gap behind the knob fin on the right, below 1 mm above Z 157 (the fin is cut away at the brackets);
- the bracket pockets opening into the groove at the back face;
- the groove: 1.5 mm of wall inside it;
- the 1.7 mm of top wall over the top ear.

**Printing** (Creality K1 SE, 220 × 220 mm bed): the two frame parts face down and the LCD support plate down, all without supports:

| STL | Size (W × H × height) | Volume |
|---|---|---|
| `frame_9374_ipad_left.stl` | 219 × 205 × 31 mm | 91 cm³ |
| `frame_9374_ipad_right.stl` | 154 × 205 × 31 mm | 108 cm³ |
| `lcd_support.stl` (plate down, bumps up) | 217 × 168 × 9 mm | 64 cm³ |

- **A staircase joint** in the strip between the display window (X 214.2) and the knob tunnel (X 224.8), for gluing
  with epoxy (JB-Weld). Through the depth the seam steps 1 mm left per band:

  | Band | Y | Seam X |
  |---|---|---|
  | face plate, front half | −3.5 … −2.25 | 218 (the visible seam) |
  | face plate, back half | −2.25 … −1 | 217 |
  | walls, front half | −1 … 13.25 | 216 |
  | walls, back half | 13.25 … 27.5 | 215 |

  The seam crosses the face plate over its full height, the top wall, and the LCD pocket's top wall. The left part
  keeps a 3.8 / 2.8 mm strip of face beside the window. With the steps the other way, that strip would be a
  0.8 mm sliver.
- The display pocket (215 mm) is about as wide as the bed, so the seam has to cross it. The glass and the case
  grooves also span the seam.
- `split_x` (the middle of the stairs) and `split_step` in `P` move the joint (the left part must stay under 220 mm).
- **Seam compensation** (`split_comp`, 1 / 2 mm): the first print came out short at the seam (§2), so the left part
  reaches 1 mm right of the stairs above and the right part 2 mm left of them. The parts overlap by 1.7 cm³ in the
  model. After the next print, measure the top back edges again (209 and 146 mm in this model, without the
  overlap) and set `split_comp` from them; (0, 0) gives the plain split.
- `front_panel_9374_parts.step` holds the two parts as placed in the model.

## 7. To measure on the instrument [measure]

1. **F9354-5** (its frame opening, 130 × 164 × 31 mm: done; still needed: the opening's position, e.g. its
   distances to the right outer edge and to the top):
   - PCB outline and thickness;
   - keypad outline and how far it stands in front of the frame face;
   - mounting holes or standoffs and their positions;
   - depth of the parts behind the PCB;
   - the 20-line cable exit.
2. **Knob shaft centres** on the PCB, to check §4. The shaft diameter and flat; the STL bore is about 4.2 mm.
3. **Front frame FF 93X1:**
   - depth and face thickness (walls 6 mm, groove 2.5 × 2 mm, corners R6, M4 holes, taper: done);
   - how the brackets (2.3) sit inside the walls, in particular on the right, next to the knob panel;
   - what the four PT KA 35×20 screws (2.12) hold.
4. **BNC strip** (351 × 30 mm: done; still needed: its height above the instrument's bottom, i.e. where the side
   walls end):
   - the opening;
   - the BNC centres and how far they protrude;
   - the ProBus contact pads beside each BNC (they need their own openings);
   - the "MAXIMUM INPUT VOLTAGES" label area.
5. **The iPad 2 LCD** (outline, black area and ears scanned: done):
   - the exact part number;
   - thickness with the backlight, and the ears' plane;
   - the long side with calipers (208.0 or 209.4, §5);
   - where the flex leaves and its bend (it decides the landscape turn, §5);
   - space for the LCD driver board behind it (the CRT volume is free).
6. **The PC card slot:** confirm it can be covered (it belongs to the CPU-card memory option).

## 8. Open choices

- **How to make it.** 367 × 210 mm is larger than most printer beds (about 256 mm). Options:
  - print in two or three parts joined behind the face (split at the LCD/keyboard line);
  - a milled or laser-cut aluminium face plate with printed brackets and the LCD pocket.
- **Mounting** to the chassis through the original four brackets: their size is known (17 × 1.5 mm, 15 mm in
  [user]); their shape behind the frame is not modelled.
- **Glass in front?** The LCD glass flush behind the face window, or a thin cover glass in front of it.
