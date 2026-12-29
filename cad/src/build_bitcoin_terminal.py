"""
Bitcoin Terminal — Parametric FreeCAD 1.0 Enclosure & Desk Stand Generator
==========================================================================
Generates:
  - cad/src/bitcoin_terminal.FCStd
  - cad/exports/stl/bitcoin_terminal_stand.stl
  - cad/exports/stl/stand_spacer_sandmann_18mm.stl
  - cad/exports/stl/stand_spacer_slim_14mm.stl
  - cad/exports/stl/case_slim_14mm.stl
  - cad/exports/stl/case_battery_22mm.stl
  - cad/exports/step/*.step  (all 5 parts)
  - cad/exports/json/cad_manifest.json  (exact bounds, volumes, screen datum)

Reference Hardware:
  Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 in Sandmann's Printables #1828647 case
  Exact measured outer size (landscape): 117.0 x 69.0 x 18.0 mm
  Bottom edge (LY=0) and left edge (LX=0) are 100% clean and flat.
  Right edge (LX=117): dual USB-C ports at LY=26.30, 43.20; 9.80 mm behind glass.
  Top edge (LY=69): 3 buttons (LX=32.10, 40.45, 48.80) + microSD (LX=61.10); 8.70 mm behind glass.
  Back face: 4 screw bosses (92.0 x 50.0 mm pattern) + flared circular cutout at (14.0, 34.5).

Desk Coordinate System (mm):
  X = left -> right (+X is RIGHT / USB-C side, X=0 center plane)
  Y = front -> back (Y=0 front outer base edge, +Y backward)
  Z = bottom -> up  (Z=0 flat desk plane)

Run via FreeCAD 1.0:
  "C:\\Program Files\\FreeCAD 1.0\\bin\\freecadcmd.exe" build_bitcoin_terminal.py
"""

import os
import sys
import math
import json
from pathlib import Path

import FreeCAD as App
import Part
import Mesh
import MeshPart
from FreeCAD import Vector, Matrix, Placement, Rotation

# ==============================================================================
# PARAMETRIC CONFIGURATION (all dimensions in mm, angles in degrees)
# ==============================================================================
PARAMS = {
    # Reference Sandmann case outer envelope (landscape)
    "case_w": 117.0,
    "case_h": 69.0,
    "sandmann_t": 18.0,
    "slim_t": 14.0,
    "battery_t": 22.0,
    "case_corner_r": 1.7,
    "case_back_chamfer": 1.5,
    "case_glass_pocket_w": 114.70,
    "case_glass_pocket_h": 67.10,
    "case_glass_pocket_depth": 1.30,
    "case_wall_lr": 3.0,
    "case_wall_tb": 3.3,
    "case_floor_18_22": 1.7,
    "case_floor_14": 1.5,

    # Hardware offsets measured relative to Sandmann case edges (landscape)
    # LX from left edge (0..117), LY from bottom edge (0..69), depth from FRONT glass
    "usb_y_centers": (26.30, 43.20),
    "usb_depth_from_glass": 9.80,
    "usb_throat_w": 10.40,
    "usb_throat_h": 5.00,
    "usb_chamfer_w": 14.40,
    "usb_chamfer_h": 9.00,

    "btn_x_centers": (32.10, 40.45, 48.80),
    "btn_dia": 4.80,
    "sd_x_center": 61.10,
    "sd_w": 16.60,
    "sd_h": 4.40,
    "top_depth_from_glass": 8.70,

    # 4 mounting screw bosses (92.0 x 50.0 mm pattern)
    "boss_coords": (
        (14.35, 9.50),
        (14.35, 59.50),
        (106.35, 9.50),
        (106.35, 59.50),
    ),
    "boss_od": 6.0,
    "boss_id": 2.8,
    "boss_cs_d": 6.2,
    "boss_depth_from_glass": 12.50,

    # Rear circular flared opening (camera/speaker/sensor cutout)
    "rear_hole_pos": (14.00, 34.50),
    "rear_hole_id": 8.5,
    "rear_hole_od": 16.5,

    # Active display area (for screen placement & lip clearance verification)
    "active_lcd_w": 93.60,
    "active_lcd_h": 56.16,
    "viewing_lcd_w": 94.40,
    "viewing_lcd_h": 56.96,

    # Desk Stand — Blocktrainer-inspired sleek low-profile open-frame plinth
    "tilt_deg": 18.0,
    "cradle_clearance_side": 0.30,    # per side -> 117.6 mm inner cradle width
    "cradle_depth_w": 24.50,          # perpendicular slot depth (fits up to 24 mm case!)
    "seat_y_f0": 7.60,                # front datum Y (v=0, w=0)
    "seat_z_f0": 11.40,               # front datum Z (v=0, w=0) -> rear floor Z = 3.83 mm

    # Front retaining lip (strictly BELOW 5.87 mm viewing area & 6.27 mm active area!)
    "front_lip_h": 5.00,              # along tilted v axis
    "front_lip_nose_thick": 2.00,     # thickness at crown along -w
    "front_lip_lead_chamfer": 0.50,   # top-inner lead-in chamfer

    # Base plinth outer envelope (tapered architectural draft — wraps front lip cleanly!)
    "base_w_bot": 130.0,              # X: -65 .. +65 at Z=0
    "base_w_top": 126.0,              # X: -63 .. +63 at Z=base_h
    "base_y_front_bot": 0.0,
    "base_y_rear_bot": 80.0,
    "base_y_front_top": 2.2,
    "base_y_rear_top": 77.2,
    "base_h": 12.0,
    "base_corner_r_bot": 5.5,
    "base_corner_r_top": 4.5,

    # Open rear rectangular cutout (Blocktrainer signature open frame)
    "cutout_w_bot": 96.0,             # X: -48 .. +48
    "cutout_y0_bot": 40.5,
    "cutout_y1_bot": 62.0,
    "cutout_r": 4.0,
    "cutout_chamfer": 2.0,            # crisp 45 deg top rim bevel

    # 4 Rubber feet recesses on underside Z=0 (for Ø8 mm silicone adhesive bumpons)
    "foot_dia": 8.4,
    "foot_depth": 0.8,
    "foot_coords": (
        (-54.0, 11.0),
        (54.0, 11.0),
        (-46.0, 67.0),
        (46.0, 67.0),
    ),

    # Angled rear backrest
    "backrest_thick": 4.8,
    "backrest_h": 38.0,               # along v from floor (0..38)
    "vent_u_positions": (-44.0, -22.0, 0.0, 22.0, 44.0),
    "vent_w": 6.8,
    "vent_h": 19.5,
    "vent_v_center": 19.5,

    # Recessed spacer guide grooves on backrest front face (w = cradle_depth_w)
    "rail_u_positions": (-33.0, 33.0),
    "rail_groove_w": 6.0,
    "rail_groove_depth": 1.2,
    "rail_tongue_w": 5.6,
    "rail_tongue_proud": 1.0,

    # Left & right side cheeks
    "left_cheek_h_back": 28.0,        # taller sculpted support on clean left side
    "left_cheek_h_front": 5.0,
    "right_cheek_keep_h": 5.0,        # strictly low on USB-C side!

    # Underside sculpted right-to-rear-center USB-C cable routing channel
    # Enters right flank at Y=36.0 -> sweeps cleanly through right rail (X=56.5)
    # -> sweeps across rear crossbar (Y=74.0) -> exits dead-center rear (X=0, Y=80.0)!
    "cable_ch_w": 5.2,                # fits 3.5-4.4 mm braided USB-C cable snugly
    "cable_ch_h": 4.6,                # arch-roofed tunnel (Z = 0 .. 4.6 mm, 7.4 mm solid roof!)
    "cable_ch_entry_y": 36.0,         # directly below lower USB-C port drop line
    "cable_ch_rail_x": 56.5,          # centered cleanly in right solid rail (48..65)
    "cable_ch_rear_y": 74.0,          # centered cleanly in rear crossbar (62..80, 3.4mm rear wall)
    "cable_ch_bend_r": 8.0,           # smooth sweeping 90 deg bends
    "cable_nib_proud": 0.65,          # gentle opposing retention nibs (5.2 -> 3.9 mm pinch)

    # Spacers
    "spacer_w": 116.4,                # 117.6 slot - 0.6 per side clearance
    "spacer_h": 36.2,                 # sits from v=0.4 to v=36.6
    "spacer_18_thick": 6.0,           # 24.5 - 6.0 = 18.5 slot for 18.0 mm Sandmann
    "spacer_14_thick": 10.0,          # 24.5 - 10.0 = 14.5 slot for 14.0 mm slim
    "spacer_notch_w": 20.0,
    "spacer_notch_h": 3.0,

    # Fine tessellation for silky smooth bevels & curves
    "mesh_lin_defl": 0.05,
    "mesh_ang_defl": 0.15,
}

ROOT_DIR = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT_DIR / "src"
EXPORT_STL = ROOT_DIR / "exports" / "stl"
EXPORT_STEP = ROOT_DIR / "exports" / "step"
EXPORT_JSON = ROOT_DIR / "exports" / "json"
for d in (SRC_DIR, EXPORT_STL, EXPORT_STEP, EXPORT_JSON):
    d.mkdir(parents=True, exist_ok=True)


# ==============================================================================
# LOCAL TILTED FRAME HELPERS
# ==============================================================================
THETA = math.radians(PARAMS["tilt_deg"])
SIN_T = math.sin(THETA)
COS_T = math.cos(THETA)
YF0 = PARAMS["seat_y_f0"]
ZF0 = PARAMS["seat_z_f0"]

# Basis vectors in desk coordinates (X, Y, Z):
#   e_u = (1, 0, 0)          -> width (left to right)
#   e_v = (0, sinT, cosT)    -> up along tilted case face
#   e_w = (0, cosT, -sinT)   -> perpendicular BACK into case thickness
def uvw_to_xyz(u, v, w):
    return Vector(
        u,
        YF0 + v * SIN_T + w * COS_T,
        ZF0 + v * COS_T - w * SIN_T,
    )

def uvw_matrix():
    """4x4 transform mapping local (u, v, w) into desk (X, Y, Z)."""
    m = Matrix()
    # Columns: e_u, e_v, e_w, origin
    m.A11, m.A12, m.A13, m.A14 = 1.0, 0.0, 0.0, 0.0
    m.A21, m.A22, m.A23, m.A24 = 0.0, SIN_T, COS_T, YF0
    m.A31, m.A32, m.A33, m.A34 = 0.0, COS_T, -SIN_T, ZF0
    m.A41, m.A42, m.A43, m.A44 = 0.0, 0.0, 0.0, 1.0
    return m

def uvw_to_desk(shape):
    return shape.transformGeometry(uvw_matrix())

def uvw_to_desk_solid(shape):
    """Rigid-body placement (preserves orientation properly; note det=+1 check!)."""
    # det([[1,0,0],[0,sinT,cosT],[0,cosT,-sinT]]) = -sin^2 - cos^2 = -1 (left-handed!)
    # Instead construct proper right-handed basis (u, -w, v) OR rotate around X!
    # Wait: rotate local (x=u, y=w, z=v) by -tilt_deg around X:
    #   R_x(-T) * (0,1,0) = (0, cosT, -sinT) = e_w  (YES!)
    #   R_x(-T) * (0,0,1) = (0, sinT,  cosT) = e_v  (YES!)
    # So build parts cleanly in (x=u, y=w, z=v) right-handed frame, then rotate around X by -tilt_deg and translate!
    rot = Rotation(Vector(1, 0, 0), -PARAMS["tilt_deg"])
    pl = Placement(Vector(0, YF0, ZF0), rot)
    out = shape.copy()
    out.Placement = pl.multiply(out.Placement)
    return out


# ==============================================================================
# 2D ROUNDED-RECTANGLE & SLOT WIRE BUILDERS
# ==============================================================================
def make_rounded_rect_wire(x0, x1, y0, y1, r, z=0.0):
    """CCW rounded rectangle wire in XY plane at height z."""
    r = min(r, (x1 - x0) * 0.49, (y1 - y0) * 0.49)
    if r <= 1e-4:
        pts = [
            Vector(x0, y0, z), Vector(x1, y0, z),
            Vector(x1, y1, z), Vector(x0, y1, z),
            Vector(x0, y0, z),
        ]
        return Part.makePolygon(pts)

    k = r * (1.0 - math.sqrt(0.5))
    segs = [
        Part.makeLine(Vector(x0 + r, y0, z), Vector(x1 - r, y0, z)),
        Part.Arc(Vector(x1 - r, y0, z), Vector(x1 - k, y0 + k, z), Vector(x1, y0 + r, z)).toShape(),
        Part.makeLine(Vector(x1, y0 + r, z), Vector(x1, y1 - r, z)),
        Part.Arc(Vector(x1, y1 - r, z), Vector(x1 - k, y1 - k, z), Vector(x1 - r, y1, z)).toShape(),
        Part.makeLine(Vector(x1 - r, y1, z), Vector(x0 + r, y1, z)),
        Part.Arc(Vector(x0 + r, y1, z), Vector(x0 + k, y1 - k, z), Vector(x0, y1 - r, z)).toShape(),
        Part.makeLine(Vector(x0, y1 - r, z), Vector(x0, y0 + r, z)),
        Part.Arc(Vector(x0, y0 + r, z), Vector(x0 + k, y0 + k, z), Vector(x0 + r, y0, z)).toShape(),
    ]
    return Part.Wire(segs)


def make_rounded_rect_prism(x0, x1, y0, y1, z0, z1, r):
    w = make_rounded_rect_wire(x0, x1, y0, y1, r, z=z0)
    f = Part.Face(w)
    return f.extrude(Vector(0, 0, z1 - z0))


def make_pill_wire_xz(xc, zc, width, height, y=0.0):
    """Vertical or horizontal capsule/stadium wire in XZ plane at given Y."""
    if height >= width:
        r = width * 0.5
        half_mid = (height - width) * 0.5
        if half_mid < 1e-4:
            return Part.Wire(Part.makeCircle(r, Vector(xc, y, zc), Vector(0, 1, 0)))
        segs = [
            Part.makeLine(Vector(xc - r, y, zc - half_mid), Vector(xc - r, y, zc + half_mid)),
            Part.Arc(
                Vector(xc - r, y, zc + half_mid),
                Vector(xc, y, zc + half_mid + r),
                Vector(xc + r, y, zc + half_mid),
            ).toShape(),
            Part.makeLine(Vector(xc + r, y, zc + half_mid), Vector(xc + r, y, zc - half_mid)),
            Part.Arc(
                Vector(xc + r, y, zc - half_mid),
                Vector(xc, y, zc - half_mid - r),
                Vector(xc - r, y, zc - half_mid),
            ).toShape(),
        ]
    else:
        r = height * 0.5
        half_mid = (width - height) * 0.5
        segs = [
            Part.makeLine(Vector(xc - half_mid, y, zc - r), Vector(xc + half_mid, y, zc - r)),
            Part.Arc(
                Vector(xc + half_mid, y, zc - r),
                Vector(xc + half_mid + r, y, zc),
                Vector(xc + half_mid, y, zc + r),
            ).toShape(),
            Part.makeLine(Vector(xc + half_mid, y, zc + r), Vector(xc - half_mid, y, zc + r)),
            Part.Arc(
                Vector(xc - half_mid, y, zc + r),
                Vector(xc - half_mid - r, y, zc),
                Vector(xc - half_mid, y, zc - r),
            ).toShape(),
        ]
    return Part.Wire(segs)


def make_pill_wire_yz(yc, zc, width_y, height_z, x=0.0):
    """Horizontal stadium wire in YZ plane at given X (for USB-C cutouts)."""
    r = height_z * 0.5
    half_mid = max(0.0, (width_y - height_z) * 0.5)
    if half_mid < 1e-4:
        return Part.Wire(Part.makeCircle(r, Vector(x, yc, zc), Vector(1, 0, 0)))
    segs = [
        Part.makeLine(Vector(x, yc - half_mid, zc - r), Vector(x, yc + half_mid, zc - r)),
        Part.Arc(
            Vector(x, yc + half_mid, zc - r),
            Vector(x, yc + half_mid + r, zc),
            Vector(x, yc + half_mid, zc + r),
        ).toShape(),
        Part.makeLine(Vector(x, yc + half_mid, zc + r), Vector(x, yc - half_mid, zc + r)),
        Part.Arc(
            Vector(x, yc - half_mid, zc + r),
            Vector(x, yc - half_mid - r, zc),
            Vector(x, yc - half_mid, zc - r),
        ).toShape(),
    ]
    return Part.Wire(segs)


def make_pill_wire_xy(xc, yc, width_x, height_y, z=0.0):
    """Horizontal stadium wire in XY plane at given Z (for speaker vents)."""
    r = height_y * 0.5
    half_mid = max(0.0, (width_x - height_y) * 0.5)
    segs = [
        Part.makeLine(Vector(xc - half_mid, yc - r, z), Vector(xc + half_mid, yc - r, z)),
        Part.Arc(
            Vector(xc + half_mid, yc - r, z),
            Vector(xc + half_mid + r, yc, z),
            Vector(xc + half_mid, yc + r, z),
        ).toShape(),
        Part.makeLine(Vector(xc + half_mid, yc + r, z), Vector(xc - half_mid, yc + r, z)),
        Part.Arc(
            Vector(xc - half_mid, yc + r, z),
            Vector(xc - half_mid - r, yc, z),
            Vector(xc - half_mid, yc - r, z),
        ).toShape(),
    ]
    return Part.Wire(segs)


def make_profile_extrude_x(yz_pts, x0, x1):
    """Extrude a closed polygon in the (Y, Z) plane from x0 to x1."""
    pts = [Vector(x0, y, z) for (y, z) in yz_pts]
    pts.append(pts[0])
    w = Part.makePolygon(pts)
    f = Part.Face(w)
    return f.extrude(Vector(x1 - x0, 0, 0))


def safe_fillet_edges(shape, edge_filter, radius):
    """Fillet selected edges safely; fall back cleanly if radius fails."""
    edges = [e for e in shape.Edges if edge_filter(e)]
    if not edges:
        return shape
    try:
        cand = shape.makeFillet(radius, edges)
        if cand.isValid() and len(cand.Solids) == 1:
            return cand
    except Exception:
        pass
    return shape


def safe_chamfer_edges(shape, edge_filter, dist):
    edges = [e for e in shape.Edges if edge_filter(e)]
    if not edges:
        return shape
    try:
        cand = shape.makeChamfer(dist, edges)
        if cand.isValid() and len(cand.Solids) == 1:
            return cand
    except Exception:
        pass
    return shape


# ==============================================================================
# PART 1: BITCOIN TERMINAL DESK STAND (Blocktrainer-inspired open frame!)
# ==============================================================================
def build_stand():
    p = PARAMS
    w_inner = p["case_w"] + 2.0 * p["cradle_clearance_side"]  # 117.6 mm
    u_half = w_inner * 0.5                                     # 58.8 mm
    wd = p["cradle_depth_w"]                                   # 24.5 mm
    bh = p["base_h"]                                           # 12.0 mm

    # --- 1A. Tapered architectural base plinth (Blocktrainer silhouette) ---
    w_bot_wire = make_rounded_rect_wire(
        -p["base_w_bot"] * 0.5, p["base_w_bot"] * 0.5,
        p["base_y_front_bot"], p["base_y_rear_bot"],
        p["base_corner_r_bot"], z=0.0,
    )
    w_top_wire = make_rounded_rect_wire(
        -p["base_w_top"] * 0.5, p["base_w_top"] * 0.5,
        p["base_y_front_top"], p["base_y_rear_top"],
        p["base_corner_r_top"], z=bh,
    )
    plinth = Part.makeLoft([w_bot_wire, w_top_wire], solid=True, ruled=True)

    # Light outer top perimeter chamfer (1.0 mm) for crisp machined look
    plinth = safe_chamfer_edges(
        plinth,
        lambda e: abs(e.CenterOfMass.z - bh) < 0.05,
        1.0,
    )

    # --- 1B. Front lip & cradle saddle block spanning full base width ---
    # Built in local (x=u, y=w, z=v) right-handed frame, rotated into desk frame!
    # Floor at v = 0; inner front lip at w = 0, v = 0..5.0; outer slopes cleanly to base front!
    lip_h = p["front_lip_h"]
    lip_nose = p["front_lip_nose_thick"]
    lead = p["front_lip_lead_chamfer"]

    # Front lip solid in desk (Y, Z) coordinates directly so it merges smoothly to Y=2.2, Z=12.0
    p_front_base = (p["base_y_front_top"], bh - 1.5)
    p_front_top_y = uvw_to_xyz(0, lip_h, -lip_nose)
    p_inner_top = uvw_to_xyz(0, lip_h - lead, 0.0)
    p_inner_lead = uvw_to_xyz(0, lip_h, -lead)
    p_inner_bot = uvw_to_xyz(0, -1.0, 0.0)
    p_lip_drop = (p_front_base[0], 0.0)
    p_inner_drop = (p_inner_bot.y, 0.0)

    # Width of the front lip equals tapered base top width minus small end bevel margin
    # Trim with a clean side envelope loft later so outer flanks match the tapered plinth 1:1!
    lip_yz = [
        (p["base_y_front_top"] - 0.1, bh - 0.2),
        (p_front_top_y.y, p_front_top_y.z),
        (p_inner_lead.y, p_inner_lead.z),
        (p_inner_top.y, p_inner_top.z),
        (p_inner_bot.y, p_inner_bot.z),
        (p["base_y_front_top"] - 0.1, 1.0),
    ]
    lip_body = make_profile_extrude_x(lip_yz, -p["base_w_top"] * 0.5 + 0.1, p["base_w_top"] * 0.5 - 0.1)

    # Clean beveled corners on front lip outer vertical ends (match plinth width softly)
    stand = plinth.fuse(lip_body)

    # --- 1C. Angled Rear Backrest (in local u, w, v -> rotated!) ---
    br_t = p["backrest_thick"]
    br_h = p["backrest_h"]
    # Backrest spans u in [-u_half - 3.2, +u_half] on LEFT it blends cleanly into the left cheek,
    # on RIGHT it stays flush at u = +u_half (so zero interference with right-angle USB-C plugs!).
    # Wait: let's add a symmetric rear width [-u_half - 3.2, +u_half + 1.2]? No, keep right side <= +u_half!
    br_x0 = -u_half - 3.0   # -61.8 (blends into left cheek!)
    br_x1 = u_half + 0.0    # +58.8 (flush with right pocket wall; total 120.6 mm wide, super clean!)
    br_y0 = wd              # 24.5
    br_y1 = wd + br_t       # 29.3
    br_z0 = -6.0            # extends deep down into plinth for solid seamless fusion!
    br_z1 = br_h            # 38.0

    # Profile of backrest in local (w, v) with sleek rounded/chamfered top crest
    br_pts_wv = [
        (br_y0, br_z0),
        (br_y1, br_z0),
        (br_y1 + 2.0, 2.0),         # subtle rear gusset foot merging into plinth deck!
        (br_y1 + 0.8, 11.0),
        (br_y1, 16.0),
        (br_y1, br_z1 - 1.8),
        (br_y1 - 1.8, br_z1),       # sleek top-rear chamfer
        (br_y0 + 1.0, br_z1),
        (br_y0, br_z1 - 1.0),       # crisp top-front lead-in chamfer
    ]
    br_local = make_profile_extrude_x(br_pts_wv, br_x0, br_x1)

    # Round the top-outer vertical corner of backrest lightly via chamfer on X ends at top
    br_local = safe_chamfer_edges(
        br_local,
        lambda e: (
            (abs(e.CenterOfMass.x - br_x0) < 0.05 or abs(e.CenterOfMass.x - br_x1) < 0.05)
            and e.CenterOfMass.z > 20.0
            and abs(e.CenterOfMass.y - (br_y0 + br_y1) * 0.5) < 3.0
        ),
        1.0,
    )

    # --- 1D. Add sleek rear triangular/trapezoid gusset shoulder between backrest & plinth ---
    br_desk = uvw_to_desk_solid(br_local)
    stand = stand.fuse(br_desk)

    # --- 1E. Sculpted LEFT side cheek (clean side, holds case laterally cleanly) ---
    # Rises cleanly from front lip (v=5.0) up to mid-backrest (v=28.0)
    lc_x0 = -p["base_w_top"] * 0.5 + 0.1
    lc_x1 = -u_half   # -58.8
    lc_wv = [
        (-2.0, 0.0),
        (br_y1 + 0.8, 0.0),
        (br_y1, p["left_cheek_h_back"] - 2.0),
        (br_y1 - 2.0, p["left_cheek_h_back"]),
        (br_y0 - 2.0, p["left_cheek_h_back"] - 2.0),
        (2.0, p["left_cheek_h_front"] + 2.0),
        (-2.0, p["left_cheek_h_front"]),
    ]
    # Add bottom foot extension deep into plinth so fusion is bulletproof
    lc_wv_solid = [
        (-2.0, -7.0),
        (br_y1 + 1.5, -7.0),
        (br_y1 + 1.0, 10.0),
        (br_y1, 22.0),
        (br_y1 - 1.5, p["left_cheek_h_back"]),
        (br_y0 - 1.5, p["left_cheek_h_back"]),
        (3.5, 11.0),
        (0.0, p["front_lip_h"]),
        (-2.0, p["front_lip_h"]),
    ]
    lc_local = make_profile_extrude_x(lc_wv_solid, lc_x0, lc_x1)
    stand = stand.fuse(uvw_to_desk_solid(lc_local))

    # --- 1F. LOW RIGHT side cheek (USB-C ACCESS: stops strictly at v = 5.0 mm!) ---
    rc_x0 = u_half                        # +58.8
    rc_x1 = p["base_w_top"] * 0.5 - 0.1   # +61.9
    rc_wv_solid = [
        (-2.0, -7.0),
        (br_y1 + 0.5, -7.0),
        (br_y1 + 0.5, 2.0),
        (wd, 4.5),                        # stays low! USB-C starts at LY=19.1!
        (0.0, p["right_cheek_keep_h"]),   # 5.0 mm lateral grab right at bottom corner
        (-2.0, p["right_cheek_keep_h"]),
    ]
    rc_local = make_profile_extrude_x(rc_wv_solid, rc_x0, rc_x1)
    stand = stand.fuse(uvw_to_desk_solid(rc_local))

    # --- 1G. Seamless outer contour clip + trim cleanly below desk Z = 0.0 ---
    # Clip entire stand inside the exact rounded tapered plinth outer envelope (extended straight up above Z=12)
    # so the front lip & side cheeks blend FLUSH with zero boxy overhang past the rounded front corners!
    env_bot_w = make_rounded_rect_wire(
        -p["base_w_bot"] * 0.5, p["base_w_bot"] * 0.5,
        p["base_y_front_bot"], p["base_y_rear_bot"],
        p["base_corner_r_bot"], z=0.0,
    )
    env_mid_w = make_rounded_rect_wire(
        -p["base_w_top"] * 0.5, p["base_w_top"] * 0.5,
        p["base_y_front_top"], p["base_y_rear_top"],
        p["base_corner_r_top"], z=bh,
    )
    env_top_w = make_rounded_rect_wire(
        -p["base_w_top"] * 0.5, p["base_w_top"] * 0.5,
        p["base_y_front_top"], p["base_y_rear_top"],
        p["base_corner_r_top"], z=60.0,
    )
    outer_env = Part.makeLoft([env_bot_w, env_mid_w], solid=True, ruled=True).fuse(
        Part.makeLoft([env_mid_w, env_top_w], solid=True, ruled=True)
    )
    stand = stand.common(outer_env)

    # Trim anything below desk Z = 0.0 cleanly (flat print bottom!)
    below_box = Part.makeBox(220, 180, 50, Vector(-110, -40, -50))
    stand = stand.cut(below_box)

    # Build tilted pocket CLEAN CUT to guarantee exact 117.6 x 24.5 mm pocket down to floor v=0!
    pocket_local = Part.makeBox(w_inner, wd, 80.0, Vector(-u_half, 0.0, 0.0))
    stand = stand.cut(uvw_to_desk_solid(pocket_local))

    # --- 1H. Cut 5 support-free vertical acoustic vent slots through backrest ---
    for ux in p["vent_u_positions"]:
        slot_w = make_pill_wire_xz(ux, p["vent_v_center"], p["vent_w"], p["vent_h"], y=br_y0 - 2.0)
        slot_f = Part.Face(slot_w)
        slot_s = slot_f.extrude(Vector(0, br_t + 8.0, 0))
        stand = stand.cut(uvw_to_desk_solid(slot_s))

    # --- 1I. Cut 2 recessed vertical spacer guide channels on backrest front face ---
    gw = p["rail_groove_w"]
    gd = p["rail_groove_depth"]
    for ux in p["rail_u_positions"]:
        groove = Part.makeBox(gw, gd + 0.5, br_h - 1.0, Vector(ux - gw * 0.5, br_y0 - 0.5, 2.0))
        stand = stand.cut(uvw_to_desk_solid(groove))

    # --- 1J. Open rear rectangular frame cutout + crisp 45-deg top rim chamfer ---
    cw_h = p["cutout_w_bot"] * 0.5
    cy0, cy1 = p["cutout_y0_bot"], p["cutout_y1_bot"]
    ch = p["cutout_chamfer"]
    cr = p["cutout_r"]

    cutout_main = make_rounded_rect_prism(-cw_h, cw_h, cy0, cy1, -2.0, bh + 5.0, cr)
    stand = stand.cut(cutout_main)

    # Top inner rim bevel (45 deg flared loft from Z = bh - ch to Z = bh + 0.2)
    c_bot_w = make_rounded_rect_wire(-cw_h, cw_h, cy0, cy1, cr, z=bh - ch)
    c_top_w = make_rounded_rect_wire(
        -(cw_h + ch + 0.2), (cw_h + ch + 0.2),
        cy0 - ch - 0.2, cy1 + ch + 0.2,
        cr + ch * 0.6, z=bh + 0.2,
    )
    cutout_bevel = Part.makeLoft([c_bot_w, c_top_w], solid=True, ruled=True)
    stand = stand.cut(cutout_bevel)

    # --- 1K. Sculpted underside right-to-rear-center USB-C cable channel ---
    # Built as a smooth arched-roof swept cut (BRepOffsetAPI_MakePipeShell) along a rounded
    # C-curve from right flank (X=66, Y=36) -> right rail (X=56.5) -> rear crossbar (Y=74.0)
    # -> dead-center rear exit (X=0, Y=81)! Zero ugly bare notch on the top silhouette!
    cw = p["cable_ch_w"]
    ch_h = p["cable_ch_h"]
    ey = p["cable_ch_entry_y"]
    rx = p["cable_ch_rail_x"]
    ry = p["cable_ch_rear_y"]
    br = p["cable_ch_bend_r"]
    r_arch = cw * 0.5
    z_rect_top = ch_h - r_arch  # vertical wall up to Z=2.0, then semicircular arch to Z=4.6!
    y_max_bot = p["base_y_rear_bot"]
    x_max_bot = p["base_w_bot"] * 0.5

    # Build smooth XY path wire with exact fillet arcs at all 3 bends
    segs_path = [
        # Start outside right flank -> bend 1 into +Y along X=rx
        Part.makeLine(Vector(x_max_bot + 2.0, ey, 0.0), Vector(rx + br, ey, 0.0)),
        Part.Arc(
            Vector(rx + br, ey, 0.0),
            Vector(rx + br * (1.0 - math.sqrt(0.5)), ey + br * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(rx, ey + br, 0.0),
        ).toShape(),
        # Straight down right solid rail -> bend 2 into -X along Y=ry
        Part.makeLine(Vector(rx, ey + br, 0.0), Vector(rx, ry - br, 0.0)),
        Part.Arc(
            Vector(rx, ry - br, 0.0),
            Vector(rx - br * (1.0 - math.sqrt(0.5)), ry - br * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(rx - br, ry, 0.0),
        ).toShape(),
        # Straight across rear crossbar -> bend 3 into +Y exiting dead center (0, y_max_bot)
        Part.makeLine(Vector(rx - br, ry, 0.0), Vector(br, ry, 0.0)),
        Part.Arc(
            Vector(br, ry, 0.0),
            Vector(br * (1.0 - math.sqrt(0.5)), ry + br * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(0.0, ry + br, 0.0),
        ).toShape(),
        # Wait: ry + br = 82.0 > y_max_bot=80.0! Use smaller exit bend radius r_exit = 5.0!
    ]
    # Recompute cleanly with r_exit = 4.5 mm so exit curve finishes strictly inside Y=80.0!
    r_exit = 4.5
    segs_path = [
        Part.makeLine(Vector(x_max_bot + 2.0, ey, 0.0), Vector(rx + br, ey, 0.0)),
        Part.Arc(
            Vector(rx + br, ey, 0.0),
            Vector(rx + br * (1.0 - math.sqrt(0.5)), ey + br * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(rx, ey + br, 0.0),
        ).toShape(),
        Part.makeLine(Vector(rx, ey + br, 0.0), Vector(rx, ry - br, 0.0)),
        Part.Arc(
            Vector(rx, ry - br, 0.0),
            Vector(rx - br * (1.0 - math.sqrt(0.5)), ry - br * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(rx - br, ry, 0.0),
        ).toShape(),
        Part.makeLine(Vector(rx - br, ry, 0.0), Vector(r_exit, ry, 0.0)),
        Part.Arc(
            Vector(r_exit, ry, 0.0),
            Vector(r_exit * (1.0 - math.sqrt(0.5)), ry + r_exit * (1.0 - math.sqrt(0.5)), 0.0),
            Vector(0.0, ry + r_exit, 0.0),
        ).toShape(),
        Part.makeLine(Vector(0.0, ry + r_exit, 0.0), Vector(0.0, y_max_bot + 2.5, 0.0)),
    ]
    cable_spine = Part.Wire(segs_path)

    # Arch cross-section profile in YZ plane at start point (x_max_bot + 2.0, ey, 0.0)
    sx0 = x_max_bot + 2.0
    prof_segs = [
        Part.makeLine(Vector(sx0, ey - r_arch, -0.4), Vector(sx0, ey - r_arch, z_rect_top)),
        Part.Arc(
            Vector(sx0, ey - r_arch, z_rect_top),
            Vector(sx0, ey, z_rect_top + r_arch),
            Vector(sx0, ey + r_arch, z_rect_top),
        ).toShape(),
        Part.makeLine(Vector(sx0, ey + r_arch, z_rect_top), Vector(sx0, ey + r_arch, -0.4)),
        Part.makeLine(Vector(sx0, ey + r_arch, -0.4), Vector(sx0, ey - r_arch, -0.4)),
    ]
    prof_wire = Part.Wire(prof_segs)
    cable_tunnel = cable_spine.makePipeShell([prof_wire], True, True)
    stand = stand.cut(cable_tunnel)

    # Smooth flared entry funnel on RIGHT outer flank (X = x_max_bot, Y = ey)
    def make_arch_wire_yz(x_pos, yc, half_w, z_top_rect, z_bot=-0.4):
        return Part.Wire([
            Part.makeLine(Vector(x_pos, yc - half_w, z_bot), Vector(x_pos, yc - half_w, z_top_rect)),
            Part.Arc(
                Vector(x_pos, yc - half_w, z_top_rect),
                Vector(x_pos, yc, z_top_rect + half_w),
                Vector(x_pos, yc + half_w, z_top_rect),
            ).toShape(),
            Part.makeLine(Vector(x_pos, yc + half_w, z_top_rect), Vector(x_pos, yc + half_w, z_bot)),
            Part.makeLine(Vector(x_pos, yc + half_w, z_bot), Vector(x_pos, yc - half_w, z_bot)),
        ])

    entry_in = make_arch_wire_yz(x_max_bot - 3.2, ey, r_arch, z_rect_top)
    entry_out = make_arch_wire_yz(x_max_bot + 0.3, ey, r_arch + 1.5, z_rect_top + 0.6)
    stand = stand.cut(Part.makeLoft([entry_in, entry_out], solid=True, ruled=True))

    # Crisp flared exit arch dead-center on REAR face (X = 0, Y = y_max_bot)
    def make_arch_wire_xz(y_pos, xc, half_w, z_top_rect, z_bot=-0.4):
        return Part.Wire([
            Part.makeLine(Vector(xc - half_w, y_pos, z_bot), Vector(xc - half_w, y_pos, z_top_rect)),
            Part.Arc(
                Vector(xc - half_w, y_pos, z_top_rect),
                Vector(xc, y_pos, z_top_rect + half_w),
                Vector(xc + half_w, y_pos, z_top_rect),
            ).toShape(),
            Part.makeLine(Vector(xc + half_w, y_pos, z_top_rect), Vector(xc + half_w, y_pos, z_bot)),
            Part.makeLine(Vector(xc + half_w, y_pos, z_bot), Vector(xc - half_w, y_pos, z_bot)),
        ])

    exit_in = make_arch_wire_xz(y_max_bot - 2.6, 0.0, r_arch, z_rect_top)
    exit_out = make_arch_wire_xz(y_max_bot + 0.3, 0.0, r_arch + 1.2, z_rect_top + 0.5)
    stand = stand.cut(Part.makeLoft([exit_in, exit_out], solid=True, ruled=True))

    # Subtle snap-in cable retention nibs inside underside channel (pinches 5.2 -> 3.9 mm!)
    nib_r = 1.1
    nib_off = r_arch + nib_r - p["cable_nib_proud"]  # center offset so nib protrudes 0.65 mm inside wall!
    # Pair 1: right rail straight run at Y = 54.0
    for sgn in (-1.0, 1.0):
        nib = Part.makeCylinder(nib_r, 2.2, Vector(rx + sgn * nib_off, 54.0, -0.05), Vector(0, 0, 1))
        stand = stand.fuse(nib)
    # Pair 2: rear crossbar straight run at X = 28.0
    for sgn in (-1.0, 1.0):
        nib = Part.makeCylinder(nib_r, 2.2, Vector(28.0, ry + sgn * nib_off, -0.05), Vector(0, 0, 1))
        stand = stand.fuse(nib)

    # --- 1L. 4 Rubber-foot recesses on bottom Z = 0 ---
    for (fx, fy) in p["foot_coords"]:
        foot = Part.makeCylinder(p["foot_dia"] * 0.5, p["foot_depth"] + 0.1, Vector(fx, fy, -0.1), Vector(0, 0, 1))
        stand = stand.cut(foot)

    # Subtle bottom-edge anti-elephant-foot chamfer? Keep Z=0 flat for crisp bed adhesion!
    # Final cut below Z=0 just to be 100% certain desk face is perfectly planar
    stand = stand.cut(Part.makeBox(240, 200, 30, Vector(-120, -40, -30)))

    # Refine / clean planar seams
    stand = stand.removeSplitter()
    return stand


# ==============================================================================
# PART 2 & 3: SNAP-IN / SLIDE-IN REAR SPACERS (18 mm Sandmann & 14 mm Slim)
# ==============================================================================
def build_spacer(thickness, name="spacer"):
    """
    Built flat on build plate (Z = 0 = rear face contacting backrest; Z = thickness = front face contacting case).
    Width = X (-spacer_w/2 .. +spacer_w/2), Height = Y (0 .. spacer_h).
    Matches exact backrest vent slots & guide channels!
    """
    p = PARAMS
    sw = p["spacer_w"]
    sh = p["spacer_h"]
    # Main plate
    plate = make_rounded_rect_prism(-sw * 0.5, sw * 0.5, 0.0, sh, 0.0, thickness, 2.0)

    # Top-front chamfer for smooth case drop-in lead-in
    plate = safe_chamfer_edges(
        plate,
        lambda e: abs(e.CenterOfMass.z - thickness) < 0.05 and e.CenterOfMass.y > sh - 0.5,
        1.0,
    )
    # Small top-center finger notch for effortless removal/swapping
    nw = p["spacer_notch_w"]
    nh = p["spacer_notch_h"]
    notch = make_rounded_rect_prism(-nw * 0.5, nw * 0.5, sh - nh, sh + 4.0, -1.0, thickness + 1.0, 2.8)
    plate = plate.cut(notch)

    # Matching 5 vertical acoustic vent slots!
    # Note: spacer sits from v = 0.4 to v = 36.6 -> backrest v = 19.5 corresponds to Y_spacer = 19.5 - 0.4 = 19.1
    vent_y_c = p["vent_v_center"] - 0.4
    for ux in p["vent_u_positions"]:
        # Build pill wire in XY plane (width=6.8, height=19.5 -> vertical along Y!)
        w_ = p["vent_w"]
        h_ = p["vent_h"]
        r = w_ * 0.5
        half_mid = (h_ - w_) * 0.5
        segs = [
            Part.makeLine(Vector(ux - r, vent_y_c - half_mid, -1.0), Vector(ux - r, vent_y_c + half_mid, -1.0)),
            Part.Arc(
                Vector(ux - r, vent_y_c + half_mid, -1.0),
                Vector(ux, vent_y_c + half_mid + r, -1.0),
                Vector(ux + r, vent_y_c + half_mid, -1.0),
            ).toShape(),
            Part.makeLine(Vector(ux + r, vent_y_c + half_mid, -1.0), Vector(ux + r, vent_y_c - half_mid, -1.0)),
            Part.Arc(
                Vector(ux + r, vent_y_c - half_mid, -1.0),
                Vector(ux, vent_y_c - half_mid - r, -1.0),
                Vector(ux - r, vent_y_c - half_mid, -1.0),
            ).toShape(),
        ]
        slot = Part.Face(Part.Wire(segs)).extrude(Vector(0, 0, thickness + 2.0))
        plate = plate.cut(slot)

    # Two rear vertical guide tongues (proud toward -Z) that slide into backrest channels!
    # In print orientation, we keep them at Z in [-tongue_proud, 0], then shift whole spacer up so min Z = 0!
    tw = p["rail_tongue_w"]
    tp = p["rail_tongue_proud"]
    for ux in p["rail_u_positions"]:
        # Runs from Y=2.0 to Y=sh-1.0 (matches backrest channel starting at v=2.0!)
        tongue = make_rounded_rect_prism(ux - tw * 0.5, ux + tw * 0.5, 2.0, sh - 1.0, -tp, 0.2, 1.0)
        plate = plate.fuse(tongue)

    # Translate Z up by tp so lowest print surface is strictly Z = 0.0?
    # Better: print spacers flat on Z = 0? No, with proud rear tongues, printing on FRONT face (flipped) is 100% flat on Z=0!
    # Flip 180 deg around X so front face is FLAT on Z = 0 build plate and tongues print UP with zero supports!
    flipped = plate.copy()
    flipped.rotate(Vector(0, sh * 0.5, 0), Vector(1, 0, 0), 180.0)
    # Shift so min Z = 0.0 and min Y = 0.0
    bb = flipped.BoundBox
    flipped.translate(Vector(0, -bb.YMin, -bb.ZMin))
    flipped = flipped.removeSplitter()
    return flipped


def spacer_in_stand_placement(spacer_print_shape, thickness):
    """Return a copy of spacer positioned in desk coordinates seated flush against backrest."""
    p = PARAMS
    # Build upright local (u, w, v) directly (plate w in [wd - thickness, wd], v in [0.4, 0.4+sh])
    sw = p["spacer_w"]
    sh = p["spacer_h"]
    wd = p["cradle_depth_w"]
    plate = make_rounded_rect_prism(-sw * 0.5, sw * 0.5, 0.0, sh, 0.0, thickness, 2.0)
    nw, nh = p["spacer_notch_w"], p["spacer_notch_h"]
    notch = make_rounded_rect_prism(-nw * 0.5, nw * 0.5, sh - nh, sh + 4.0, -1.0, thickness + 1.0, 2.8)
    plate = plate.cut(notch)
    vent_y_c = p["vent_v_center"] - 0.4
    for ux in p["vent_u_positions"]:
        w_, h_ = p["vent_w"], p["vent_h"]
        r = w_ * 0.5
        half_mid = (h_ - w_) * 0.5
        segs = [
            Part.makeLine(Vector(ux - r, vent_y_c - half_mid, -1.0), Vector(ux - r, vent_y_c + half_mid, -1.0)),
            Part.Arc(Vector(ux - r, vent_y_c + half_mid, -1.0), Vector(ux, vent_y_c + half_mid + r, -1.0), Vector(ux + r, vent_y_c + half_mid, -1.0)).toShape(),
            Part.makeLine(Vector(ux + r, vent_y_c + half_mid, -1.0), Vector(ux + r, vent_y_c - half_mid, -1.0)),
            Part.Arc(Vector(ux + r, vent_y_c - half_mid, -1.0), Vector(ux, vent_y_c - half_mid - r, -1.0), Vector(ux - r, vent_y_c - half_mid, -1.0)).toShape(),
        ]
        plate = plate.cut(Part.Face(Part.Wire(segs)).extrude(Vector(0, 0, thickness + 2.0)))
    tw, tp = p["rail_tongue_w"], p["rail_tongue_proud"]
    for ux in p["rail_u_positions"]:
        plate = plate.fuse(make_rounded_rect_prism(ux - tw * 0.5, ux + tw * 0.5, 2.0, sh - 1.0, -tp, 0.2, 1.0))

    # Map plate coords (x=u, y=v, z=w_from_back) -> local right-handed (u, w, v):
    #   Rotate -90 deg around X maps (x, y, z) -> (x, z, -y) -> instead rotate +90 around X: (x, -z, y)!
    #   So z=0 (back face with tongues) goes to y_local = 0, z=thickness (front) goes to -thickness!
    #   Translate y_local by +wd -> back face at wd (tongues extend into wd..wd+tp), front face at wd-thickness!
    #   Translate z_local by +0.4 -> bottom sits at v = 0.4!
    plate.rotate(Vector(0, 0, 0), Vector(1, 0, 0), 90.0)
    plate.translate(Vector(0, wd, 0.4))
    return uvw_to_desk_solid(plate.removeSplitter())


# ==============================================================================
# PART 4 & 5: COMPANION CASE SHELLS (14 mm Slim & 22 mm Deep Battery)
# ==============================================================================
def build_case_shell(total_t, floor_t, has_battery_vents=False):
    """
    Landscape case shell oriented flat on its back exterior Z=0 for clean FDM printing:
      X in [0, 117.0]  (0 = LEFT clean edge, 117 = RIGHT dual USB-C edge)
      Y in [0, 69.0]   (0 = BOTTOM clean edge, 69 = TOP 3 buttons + microSD edge)
      Z in [0, total_t] (0 = BACK exterior, total_t = FRONT display glass rim)
    """
    p = PARAMS
    W, H = p["case_w"], p["case_h"]
    R = p["case_corner_r"]
    ch = p["case_back_chamfer"]

    # --- Outer body with 1.5 mm x 45 deg rear exterior chamfer ---
    w_bot = make_rounded_rect_wire(ch, W - ch, ch, H - ch, max(0.5, R - ch * 0.5), z=0.0)
    w_mid = make_rounded_rect_wire(0.0, W, 0.0, H, R, z=ch)
    outer_bot = Part.makeLoft([w_bot, w_mid], solid=True, ruled=True)
    outer_top = make_rounded_rect_prism(0.0, W, 0.0, H, ch, total_t, R)
    case = outer_bot.fuse(outer_top)

    # Light 0.4 mm bevel on front outer rim
    case = safe_chamfer_edges(
        case,
        lambda e: abs(e.CenterOfMass.z - total_t) < 0.05,
        0.4,
    )

    # --- Interior PCB cavity ---
    wlr = p["case_wall_lr"]
    wtb = p["case_wall_tb"]
    gp_d = p["case_glass_pocket_depth"]
    cav = make_rounded_rect_prism(wlr, W - wlr, wtb, H - wtb, floor_t, total_t + 1.0, 1.0)
    case = case.cut(cav)

    # --- Front glass recess pocket (114.70 x 67.10 x 1.30 mm) ---
    gw = p["case_glass_pocket_w"]
    gh = p["case_glass_pocket_h"]
    gx0 = (W - gw) * 0.5
    gy0 = (H - gh) * 0.5
    pocket = make_rounded_rect_prism(gx0, gx0 + gw, gy0, gy0 + gh, total_t - gp_d, total_t + 1.0, 0.6)
    case = case.cut(pocket)

    # --- 4 Mounting screw bosses (exact Waveshare 92 x 50 mm pattern) ---
    # Boss top sits at total_t - boss_depth_from_glass (matches PCB depth behind glass!)
    boss_top_z = total_t - p["boss_depth_from_glass"]
    for (bx, by) in p["boss_coords"]:
        if boss_top_z > floor_t + 0.3:
            boss = Part.makeCylinder(p["boss_od"] * 0.5, boss_top_z - floor_t + 0.2, Vector(bx, by, floor_t - 0.2), Vector(0, 0, 1))
            case = case.fuse(boss)
        # Through-bore Ø2.8 mm
        bore = Part.makeCylinder(p["boss_id"] * 0.5, max(boss_top_z, floor_t) + 2.0, Vector(bx, by, -0.5), Vector(0, 0, 1))
        case = case.cut(bore)
        # Rear countersink cone Ø6.2 mm -> Ø2.8 mm
        cs_h = min(floor_t - 0.2, (p["boss_cs_d"] - p["boss_id"]) * 0.5)
        if cs_h > 0.2:
            cs = Part.makeCone(p["boss_cs_d"] * 0.5, p["boss_id"] * 0.5, cs_h + 0.05, Vector(bx, by, -0.05), Vector(0, 0, 1))
            case = case.cut(cs)

    # --- Rear circular flared opening (14.0, 34.5) ---
    rhx, rhy = p["rear_hole_pos"]
    r_in = p["rear_hole_id"] * 0.5
    r_out = p["rear_hole_od"] * 0.5
    # Inner straight bore + conical exterior flare
    rear_bore = Part.makeCylinder(r_in, floor_t + 2.0, Vector(rhx, rhy, -0.5), Vector(0, 0, 1))
    rear_cone = Part.makeCone(r_out, r_in, max(floor_t, 1.5) + 0.1, Vector(rhx, rhy, -0.05), Vector(0, 0, 1))
    case = case.cut(rear_bore.fuse(rear_cone))

    # --- Optional speaker acoustic vent slots on deep 22 mm battery case ---
    if has_battery_vents:
        for vy in (21.0, 27.5, 34.0, 40.5):
            vw = make_pill_wire_xy(78.0, vy, 28.0, 3.2, z=-0.5)
            vslot = Part.Face(vw).extrude(Vector(0, 0, floor_t + 1.5))
            case = case.cut(vslot)

    # --- Dual USB-C cutouts on RIGHT short edge (X = 117.0) ---
    usb_z = total_t - p["usb_depth_from_glass"]
    for uy in p["usb_y_centers"]:
        # Inner throat through wall
        w_in = make_pill_wire_yz(uy, usb_z, p["usb_throat_w"], p["usb_throat_h"], x=W - wlr - 1.5)
        throat = Part.Face(w_in).extrude(Vector(wlr + 3.0, 0, 0))
        case = case.cut(throat)
        # Outer tapered chamfered mouth (clamped cleanly above Z=0.8 mm for slim 14 mm case!)
        ch_h = min(p["usb_chamfer_h"], 2.0 * (usb_z - 0.8))
        ch_h = max(ch_h, p["usb_throat_h"] + 0.6)
        w_ch_in = make_pill_wire_yz(uy, usb_z, p["usb_throat_w"], p["usb_throat_h"], x=W - wlr)
        w_ch_out = make_pill_wire_yz(uy, usb_z, p["usb_chamfer_w"], ch_h, x=W + 0.1)
        flare = Part.makeLoft([w_ch_in, w_ch_out], solid=True, ruled=True)
        case = case.cut(flare)

    # --- Top long edge (Y = 69.0): 3 buttons + microSD slot ---
    top_z = total_t - p["top_depth_from_glass"]
    for bx in p["btn_x_centers"]:
        hole = Part.makeCylinder(p["btn_dia"] * 0.5, wtb + 3.0, Vector(bx, H - wtb - 1.5, top_z), Vector(0, 1, 0))
        case = case.cut(hole)

    sd_w = make_pill_wire_xz(p["sd_x_center"], top_z, p["sd_w"], p["sd_h"], y=H - wtb - 1.5)
    sd_cut = Part.Face(sd_w).extrude(Vector(0, wtb + 3.0, 0))
    case = case.cut(sd_cut)

    case = case.removeSplitter()
    return case


# ==============================================================================
# EXPORT HELPERS
# ==============================================================================
def export_stl(shape, path):
    mesh = MeshPart.meshFromShape(
        Shape=shape,
        LinearDeflection=PARAMS["mesh_lin_defl"],
        AngularDeflection=PARAMS["mesh_ang_defl"],
        Relative=False,
    )
    mesh.write(str(path))
    return mesh.CountFacets, mesh.CountPoints


def main():
    doc = App.newDocument("BitcoinTerminal")

    print("=== Building Bitcoin Terminal parametric parts in FreeCAD 1.0 ===")
    parts = {}

    stand = build_stand()
    parts["bitcoin_terminal_stand"] = stand

    sp18 = build_spacer(PARAMS["spacer_18_thick"], "stand_spacer_sandmann_18mm")
    parts["stand_spacer_sandmann_18mm"] = sp18

    sp14 = build_spacer(PARAMS["spacer_14_thick"], "stand_spacer_slim_14mm")
    parts["stand_spacer_slim_14mm"] = sp14

    c14 = build_case_shell(PARAMS["slim_t"], PARAMS["case_floor_14"], has_battery_vents=False)
    parts["case_slim_14mm"] = c14

    c22 = build_case_shell(PARAMS["battery_t"], PARAMS["case_floor_18_22"], has_battery_vents=True)
    parts["case_battery_22mm"] = c22

    # Add assembled preview objects (hidden/offset or clean group) in FCStd for inspection
    manifest = {"params": PARAMS, "parts": {}, "desk_frame_screen_datum": {}}
    for name, shp in parts.items():
        obj = doc.addObject("Part::Feature", name)
        obj.Shape = shp
        stl_path = EXPORT_STL / f"{name}.stl"
        step_path = EXPORT_STEP / f"{name}.step"
        n_tris, n_pts = export_stl(shp, stl_path)
        shp.exportStep(str(step_path))
        bb = shp.BoundBox
        info = {
            "valid": bool(shp.isValid()),
            "solids": len(shp.Solids),
            "volume_mm3": round(float(shp.Volume), 2),
            "bbox_min": [round(bb.XMin, 3), round(bb.YMin, 3), round(bb.ZMin, 3)],
            "bbox_max": [round(bb.XMax, 3), round(bb.YMax, 3), round(bb.ZMax, 3)],
            "size_mm": [round(bb.XLength, 3), round(bb.YLength, 3), round(bb.ZLength, 3)],
            "stl_tris": int(n_tris),
            "stl_bytes": stl_path.stat().st_size,
            "step_bytes": step_path.stat().st_size,
        }
        manifest["parts"][name] = info
        print(f"  [{name}] valid={info['valid']} solids={info['solids']} "
              f"size={info['size_mm']} vol={info['volume_mm3']} mm3 tris={n_tris}")

    # Also save seated spacer previews inside FCStd (in group "Seated_Preview")
    grp = doc.addObject("App::DocumentObjectGroup", "Seated_Preview")
    sp18_seated = spacer_in_stand_placement(sp18, PARAMS["spacer_18_thick"])
    sp18_obj = doc.addObject("Part::Feature", "spacer_18mm_seated")
    sp18_obj.Shape = sp18_seated
    grp.addObject(sp18_obj)

    sp14_seated = spacer_in_stand_placement(sp14, PARAMS["spacer_14_thick"])
    sp14_obj = doc.addObject("Part::Feature", "spacer_14mm_seated")
    sp14_obj.Shape = sp14_seated
    grp.addObject(sp14_obj)

    # Compute exact desk-frame screen datum for Sandmann 18 mm + 18 mm spacer seated at w in [0.5, 18.5]
    # Front glass rim at w = 0.5 mm; active screen surface recessed slightly behind outer glass rim (w = 0.70 mm)
    w_case_front = 0.50
    w_screen = 0.70
    c_desk = uvw_to_xyz(0.0, PARAMS["case_h"] * 0.5, w_screen)
    # Normal pointing OUT of screen toward viewer = -e_w = (0, -cosT, +sinT)
    n_desk = (0.0, -COS_T, SIN_T)
    up_desk = (0.0, SIN_T, COS_T)

    manifest["desk_frame_screen_datum"] = {
        "case_w_range_mm": [w_case_front, w_case_front + PARAMS["sandmann_t"]],
        "screen_center_desk_mm": [round(c_desk.x, 4), round(c_desk.y, 4), round(c_desk.z, 4)],
        "screen_normal_desk": [round(n_desk[0], 6), round(n_desk[1], 6), round(n_desk[2], 6)],
        "screen_up_desk": [round(up_desk[0], 6), round(up_desk[1], 6), round(up_desk[2], 6)],
        "active_width_mm": PARAMS["active_lcd_w"],
        "active_height_mm": PARAMS["active_lcd_h"],
        "tilt_deg": PARAMS["tilt_deg"],
    }

    # Export seated spacer STLs for assembly/GLB packaging & exact collision verification
    export_stl(sp18_seated, EXPORT_STL / "_spacer_18mm_seated.stl")
    export_stl(sp14_seated, EXPORT_STL / "_spacer_14mm_seated.stl")

    doc.recompute()
    fcstd_path = SRC_DIR / "bitcoin_terminal.FCStd"
    doc.saveAs(str(fcstd_path))
    print(f"Saved FreeCAD document: {fcstd_path}")

    manifest_path = EXPORT_JSON / "cad_manifest.json"
    with open(manifest_path, "w") as f:
        json.dump(manifest, f, indent=2)
    print(f"Saved CAD manifest: {manifest_path}")


main()
