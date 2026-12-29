"""
Bitcoin Terminal - two minimalist desk stands (alternatives to bitcoin_terminal_stand)

  stand_block : one flat slab with a tilted slot, straight front, half-round rear
  stand_fold  : one folded strip (lip, floor, back, rear leg), open at both sides

Both are mirror-symmetric around X = 0 and hold the Sandmann 18 mm case in landscape with the
buttons on top OR on the bottom (device turned by 180 deg, firmware setting rotate_180). For the
second case a pocket in the slot floor keeps the buttons and the microSD slot free.
One printed part each: no spacers, no clips.

Desk frame (mm): X left/right, Y front -> back, Z up, desk at Z = 0.
Slot frame: w = depth into the slot (0 = front lip), v = up along the tilted device.

Run: "C:\\Program Files\\FreeCAD 1.0\\bin\\freecadcmd.exe" cad\\src\\build_minimal_stands.py
"""
import json
import math
from pathlib import Path

import FreeCAD as App
import MeshPart
import Part
from FreeCAD import Placement, Rotation, Vector

PARAMS = {
    # Shared slot
    "tilt_deg": 18.0,
    "case_t": 18.0,          # case thickness; change this for other cases
    "slot_play": 0.5,
    "lip_h": 5.0,            # along v; lowest lit pixel sits at v = 6.4
    "floor_min": 4.0,        # material under the lowest slot corner
    # Pocket for buttons + microSD when they point down (they sit 5.7-11.7 mm behind the glass)
    "pocket_w0": 5.2,
    "pocket_w1": 12.8,
    "pocket_len": 66.0,
    "pocket_depth": 3.0,     # buttons protrude 1.3 mm
    # Block
    "block_len": 117.0,      # flush with the device
    "block_depth": 66.0,
    "block_front": 4.5,      # Y of the slot front at floor level
    "block_round_rear": True,  # half circle over the full width; False = rectangular block
    "block_corner_r": 6.0,
    "block_edge_r": 1.2,
    "block_slot_ch": 0.6,
    # Cable channel in the underside of the block: a mouth on each side, one exit in the rear centre
    "cable_w": 5.4,
    "cable_h": 5.7,
    "cable_entry_y": 27.5,   # just behind the lowest slot corner
    "cable_bend_r": 32.0,
    "cable_flare": 1.2,
    "cable_nib": 0.9,        # nibs on both walls hold cables of about 3.7 mm and up
    # Fold
    "fold_len": 84.0,
    "fold_t": 4.5,           # strip thickness
    "fold_back_h": 34.0,     # along v
    "fold_depth": 80.0,
    "fold_crest_r": 7.0,
    "fold_edge_ch": 0.6,
}
P = PARAMS
ROOT = Path(__file__).resolve().parent.parent
STL, STEP, JSN = (ROOT / "exports" / d for d in ("stl", "step", "json"))

S = math.sin(math.radians(P["tilt_deg"]))
C = math.cos(math.radians(P["tilt_deg"]))
SLOT = P["case_t"] + P["slot_play"]
Z0 = P["floor_min"] + SLOT * S      # slot floor height at the front lip


def yz(w, v, y0):
    return (y0 + v * S + w * C, Z0 + v * C - w * S)


def extrude_x(pts, length):
    vs = [Vector(-length / 2, y, z) for y, z in pts]
    return Part.Face(Part.makePolygon(vs + vs[:1])).extrude(Vector(length, 0, 0))


def fillet_at(shape, y, z, r):
    """Fillet the X-parallel edge that runs through (y, z)."""
    es = [e for e in shape.Edges
          if all(abs(v.Y - y) < 1e-3 and abs(v.Z - z) < 1e-3 for v in e.Vertexes)]
    if len(es) != 1:
        raise RuntimeError(f"expected 1 edge at {(y, z)}, found {len(es)}")
    return shape.makeFillet(r, es)


def cut_button_pocket(shape, y0):
    """Pocket with 45 deg ends, so it needs no support in either print orientation."""
    half, d = P["pocket_len"] / 2, P["pocket_depth"]
    up = 1.0
    pts = [(-half - up, up), (half + up, up), (half - d, -d), (-half + d, -d)]
    vs = [Vector(x, P["pocket_w0"], z) for x, z in pts]
    pocket = Part.Face(Part.makePolygon(vs + vs[:1])).extrude(
        Vector(0, P["pocket_w1"] - P["pocket_w0"], 0))
    pocket.Placement = Placement(Vector(0, y0, Z0), Rotation(Vector(1, 0, 0), -P["tilt_deg"]))
    return shape.cut(pocket)


def arch(origin, normal, half, h):
    """Arched channel profile, standing on the desk. normal = (x, y) direction of the channel."""
    o = Vector(*origin)
    a = Vector(-normal[1], normal[0], 0).normalize()
    up = Vector(0, 0, 1)
    lo, hi = -1.0, h - half
    p = [o - a * half + up * lo, o - a * half + up * hi, o + up * h, o + a * half + up * hi, o + a * half + up * lo]
    return Part.Wire([Part.makeLine(p[0], p[1]), Part.Arc(p[1], p[2], p[3]).toShape(),
                      Part.makeLine(p[3], p[4]), Part.makeLine(p[4], p[0])])


def cut_cable_channel(body):
    half, h, r, y = P["cable_w"] / 2, P["cable_h"], P["cable_bend_r"], P["cable_entry_y"]
    L, D, f = P["block_len"] / 2, P["block_depth"], P["cable_flare"]
    k = r * (1 - math.sqrt(0.5))
    nib_r = 1.5
    # Side mouth: point on the outline and its outward normal
    if P["block_round_rear"]:
        dy = y - (D - L)
        n = (math.sqrt(1 - (dy / L) ** 2), dy / L)
        mouth = n[0] * L
    else:
        n, mouth = (1.0, 0.0), L

    def flare(x, y_, nx, ny, half_in):
        at = lambda d: (x + nx * d, y_ + ny * d, 0)
        return Part.makeLoft([arch(at(-f), (nx, ny), half_in, h),
                              arch(at(0.2), (nx, ny), half_in + f + 0.2, h + f + 0.2)], True, True)

    for sx in (1, -1):
        spine = Part.Wire([
            Part.makeLine(Vector(sx * (L + 2), y, 0), Vector(sx * r, y, 0)),
            Part.Arc(Vector(sx * r, y, 0), Vector(sx * k, y + k, 0), Vector(0, y + r, 0)).toShape(),
            Part.makeLine(Vector(0, y + r, 0), Vector(0, D + 2, 0))])
        body = body.cut(spine.makePipeShell([arch((sx * (L + 2), y, 0), (1, 0), half, h)], True, True))
        body = body.cut(flare(sx * mouth, y, sx * n[0], n[1], half * n[0]))
    body = body.cut(flare(0, D, 0, 1, half))
    off = half + nib_r - P["cable_nib"]
    for x, y_, dx, dy in ((46, y, 0, off), (-46, y, 0, off), (0, D - 4.5, off, 0)):
        for sg in (1, -1):
            body = body.fuse(Part.makeCylinder(nib_r, 1.6, Vector(x + sg * dx, y_ + sg * dy, 0)))
    return body


def build_block():
    y0, L, D = P["block_front"], P["block_len"], P["block_depth"]
    H = Z0 + P["lip_h"] * C
    if P["block_round_rear"]:
        r, yc = L / 2, D - L / 2
        a, b, c, d = (Vector(x, y, 0) for x, y in ((r, yc), (-r, yc), (-r, 0), (r, 0)))
        body = Part.Face(Part.Wire([Part.Arc(a, Vector(0, D, 0), b).toShape(), Part.makeLine(b, c),
                                    Part.makeLine(c, d), Part.makeLine(d, a)])).extrude(Vector(0, 0, H))
    else:
        body = Part.makeBox(L, D, H, Vector(-L / 2, 0, 0))
    body = body.makeFillet(P["block_corner_r"], [
        e for e in body.Edges if abs(e.Vertexes[0].Z - e.Vertexes[-1].Z) > 1
        and (e.CenterOfMass.y < 1 or not P["block_round_rear"])])
    body = body.makeFillet(P["block_edge_r"], [e for e in body.Edges if e.BoundBox.ZMin > H - 1e-4])
    slot = extrude_x([yz(0, 0, y0), yz(0, 40, y0), yz(SLOT, 40, y0), yz(SLOT, 0, y0)], L + 20)
    body = body.cut(slot)
    # Soften the two long slot edges
    rims = [e for e in body.Edges if e.BoundBox.ZMin > H - 1e-4 and e.BoundBox.YLength < 1e-4
            and any(abs(e.CenterOfMass.y - yz(w, (H - Z0 + w * S) / C, y0)[0]) < 1e-3 for w in (0, SLOT))]
    if len(rims) != 2:
        raise RuntimeError(f"expected 2 slot edges, found {len(rims)}")
    body = body.makeChamfer(P["block_slot_ch"], rims)
    bottom = [e for e in body.Edges if e.BoundBox.ZMax < 1e-4]
    body = body.makeChamfer(0.5, bottom)
    return cut_cable_channel(cut_button_pocket(body, y0)).removeSplitter()


def meet(p, d, q, e):
    """Intersection of the lines p + s*d and q + t*e."""
    det = d[0] * -e[1] + e[0] * d[1]
    s = ((q[0] - p[0]) * -e[1] + e[0] * (q[1] - p[1])) / det
    return (p[0] + s * d[0], p[1] + s * d[1])


def build_fold():
    t = P["fold_t"]
    lip = P["lip_h"]
    # Shift Y so that the front edge on the desk is at Y = 0
    y0 = -(yz(-t, 0, 0)[0] - yz(-t, 0, 0)[1] / C * S)
    up, desk = (S, C), (1.0, 0.0)
    front = (0.0, 0.0)
    lip_out, lip_in = yz(-t, lip, y0), yz(0, lip, y0)
    floor_f, floor_r = yz(0, 0, y0), yz(SLOT, 0, y0)
    crest = yz(SLOT, P["fold_back_h"], y0)
    toe = (P["fold_depth"], 0.0)
    ln = math.hypot(toe[0] - crest[0], toe[1] - crest[1])
    leg = ((toe[0] - crest[0]) / ln, (toe[1] - crest[1]) / ln)
    inner = (crest[0] + leg[1] * t, crest[1] - leg[0] * t)
    back = yz(SLOT + t, 0, y0)
    toe_in = meet(inner, leg, front, desk)
    apex = meet(inner, leg, back, up)
    heel = meet(back, up, front, desk)

    s = extrude_x([front, lip_out, lip_in, floor_f, floor_r, crest, toe, toe_in, apex, heel],
                  P["fold_len"])
    for p, r in ((crest, P["fold_crest_r"]), (apex, P["fold_crest_r"] - t),
                 (lip_out, 2.0), (lip_in, 1.0), (floor_f, 0.4), (floor_r, 1.0),
                 (front, 0.8), (heel, 0.8), (toe, 0.8), (toe_in, 0.8)):
        s = fillet_at(s, *p, r)
    half = P["fold_len"] / 2
    ends = [e for e in s.Edges if abs(abs(e.CenterOfMass.x) - half) < 1e-4 and e.BoundBox.XLength < 1e-4]
    s = s.makeChamfer(P["fold_edge_ch"], ends)
    return cut_button_pocket(s, y0).removeSplitter(), y0


def print_pose(shape, on_side):
    out = shape.copy()
    if on_side:
        out.rotate(Vector(0, 0, 0), Vector(0, 1, 0), 90)
    b = out.BoundBox
    out.translate(Vector(-b.Center.x, -b.Center.y, -b.ZMin))
    return out


def write_stl(shape, path):
    MeshPart.meshFromShape(Shape=shape, LinearDeflection=0.03, AngularDeflection=0.12,
                           Relative=False).write(str(path))


def main():
    block = build_block()
    fold, fold_y0 = build_fold()
    doc = App.newDocument("MinimalStands")
    info = {"params": P, "slot_width": SLOT, "seat_z0": Z0, "parts": {}}
    for name, shape, y0, on_side in (("stand_block", block, P["block_front"], False),
                                     ("stand_fold", fold, fold_y0, True)):
        if not shape.isValid() or len(shape.Solids) != 1:
            raise RuntimeError(f"{name}: invalid solid")
        shape = shape.Solids[0]
        doc.addObject("Part::Feature", name).Shape = shape
        write_stl(print_pose(shape, on_side), STL / f"{name}.stl")   # ready to slice
        write_stl(shape, STL / f"_{name}_desk.stl")                  # as it stands on the desk
        shape.exportStep(str(STEP / f"{name}.step"))
        b = shape.BoundBox
        info["parts"][name] = {
            "seat_y0": y0, "volume_mm3": round(shape.Volume, 1),
            "size_mm": [round(x, 2) for x in (b.XLength, b.YLength, b.ZLength)],
            "center_of_mass": [round(c, 3) for c in shape.CenterOfMass],
        }
        print(name, info["parts"][name])
    doc.recompute()
    doc.saveAs(str(ROOT / "src" / "minimal_stands.FCStd"))
    (JSN / "minimal_stands.json").write_text(json.dumps(info, indent=2))


main()
