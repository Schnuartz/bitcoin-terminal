"""
Package print-ready Sandmann STL, multi-body 3MF print kit, and detailed
2-group web-optimized GLB + screen_placement.json.

GLB Hierarchy (Three.js Y-up, +Z facing viewer, units = mm, desk Y = 0):
  DockGroup
    ├── Stand
    └── Spacer
  HandheldGroup
    ├── Case          (exact Sandmann 18.0 mm mesh)
    ├── Bezel         (glossy black Waveshare 4.3" front glass)
    ├── Screen        (93.6 x 56.16 mm active LCD, UV [0..1], facing +Z/18°)
    ├── Buttons       (3 real Sandmann Button-Body.3mf caps on top edge)
    ├── USBCPorts     (dual brushed stainless oval USB-C receptacle shells + dark cavities)
    ├── USBCTongues   (central black PCB tongues + subtle gold contact strips)
    ├── MicroSD       (brushed stainless bezel + dark slot cavity on top edge)
    └── RearHardware  (camera/speaker trim ring + acoustic mesh + 4x M2.5 hex screw heads)
"""
import json
import math
import struct
from pathlib import Path
import numpy as np
import trimesh
from trimesh.visual.material import PBRMaterial

ROOT = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad")
REF_STL = ROOT / "reference" / "sandmann_case_cover.stl"
REF_BTN_STL = ROOT / "reference" / "sandmann_button.stl"
EXPORT_STL = ROOT / "exports" / "stl"
EXPORT_3MF = ROOT / "exports" / "3mf"
EXPORT_WEB = ROOT / "exports" / "web"
EXPORT_JSON = ROOT / "exports" / "json"
for d in (EXPORT_3MF, EXPORT_WEB):
    d.mkdir(parents=True, exist_ok=True)

manifest = json.loads((EXPORT_JSON / "cad_manifest.json").read_text())
P = manifest["params"]
TILT_DEG = float(P["tilt_deg"])
THETA = math.radians(TILT_DEG)
SIN_T = math.sin(THETA)
COS_T = math.cos(THETA)
YF0 = float(P["seat_y_f0"])
ZF0 = float(P["seat_z_f0"])
Z_CENTER_SHIFT = float(P["base_y_rear_bot"]) * 0.5  # 40.0 mm centers [0..80] plinth at Z=0!


# ==============================================================================
# COORDINATE TRANSFORMS (ALL PROPER RIGHT-HANDED ROTATIONS, det = +1)
# ==============================================================================
def orient_sandmann_landscape(mesh: trimesh.Trimesh) -> trimesh.Trimesh:
    m = mesh.copy()
    v = m.vertices - m.bounds[0]
    lx = 117.0 - v[:, 1]
    ly = v[:, 0]
    lz = v[:, 2]
    out = trimesh.Trimesh(vertices=np.column_stack([lx, ly, lz]), faces=m.faces.copy(), process=True)
    if out.volume < 0:
        out.invert()
    return out


def case_landscape_to_desk(mesh: trimesh.Trimesh, thickness: float, w_front: float = 0.50) -> trimesh.Trimesh:
    v = mesh.vertices
    u = v[:, 0] - 58.5
    vv = v[:, 1]
    w = w_front + (thickness - v[:, 2])
    x = u
    y = YF0 + vv * SIN_T + w * COS_T
    z = ZF0 + vv * COS_T - w * SIN_T
    out = trimesh.Trimesh(vertices=np.column_stack([x, y, z]), faces=mesh.faces.copy(), process=False)
    if out.volume < 0:
        out.invert()
    return out


def desk_to_web_yup(mesh: trimesh.Trimesh, z_shift: float = Z_CENTER_SHIFT) -> trimesh.Trimesh:
    v = mesh.vertices
    out = trimesh.Trimesh(
        vertices=np.column_stack([v[:, 0], v[:, 2], -v[:, 1] + z_shift]),
        faces=mesh.faces.copy(),
        process=False,
    )
    if hasattr(mesh, "visual") and hasattr(mesh.visual, "uv") and mesh.visual.uv is not None:
        out.visual = mesh.visual.copy()
    return out


def land_to_web(mesh: trimesh.Trimesh, thickness: float = 18.0, w_front: float = 0.50) -> trimesh.Trimesh:
    return desk_to_web_yup(case_landscape_to_desk(mesh, thickness=thickness, w_front=w_front))


# ==============================================================================
# PROCEDURAL HARDWARE DETAIL BUILDERS (in landscape case frame [0..117, 0..69, 0..18])
# ==============================================================================
def stadium_ring_points(w, h, n_arc=10):
    """2D CCW stadium/oval points centered at (0, 0), width w along axis 0, height h along axis 1."""
    r = h * 0.5
    hm = max(0.0, (w - h) * 0.5)
    pts = []
    # right semicircle (-pi/2 .. +pi/2)
    for i in range(n_arc):
        a = -math.pi * 0.5 + math.pi * (i / (n_arc - 1))
        pts.append((hm + r * math.cos(a), r * math.sin(a)))
    # left semicircle (+pi/2 .. 3pi/2)
    for i in range(n_arc):
        a = math.pi * 0.5 + math.pi * (i / (n_arc - 1))
        pts.append((-hm + r * math.cos(a), r * math.sin(a)))
    return pts


def make_stadium_tube_x(w_y, h_z, wall, depth_x, n_arc=10):
    """Hollow oval stainless USB-C outer shell along X (open at X=0 -> closed back at X=-depth_x)."""
    outer = stadium_ring_points(w_y, h_z, n_arc)
    inner = stadium_ring_points(w_y - 2 * wall, h_z - 2 * wall, n_arc)
    n = len(outer)
    verts = []
    # 0..n-1: outer front (X=0), n..2n-1: outer back (-depth_x)
    # 2n..3n-1: inner front (X=0), 3n..4n-1: inner back (-depth_x)
    for y, z in outer:
        verts.append([0.0, y, z])
    for y, z in outer:
        verts.append([-depth_x, y, z])
    for y, z in inner:
        verts.append([0.0, y, z])
    for y, z in inner:
        verts.append([-depth_x, y, z])
    faces = []
    for i in range(n):
        j = (i + 1) % n
        # outer wall (+r outward)
        faces.append([i, n + i, n + j])
        faces.append([i, n + j, j])
        # inner wall (inward)
        faces.append([2 * n + i, 2 * n + j, 3 * n + j])
        faces.append([2 * n + i, 3 * n + j, 3 * n + i])
        # front rim (+X)
        faces.append([i, j, 2 * n + j])
        faces.append([i, 2 * n + j, 2 * n + i])
        # back rim (-X)
        faces.append([n + i, 3 * n + i, 3 * n + j])
        faces.append([n + i, 3 * n + j, n + j])
    m = trimesh.Trimesh(vertices=np.array(verts), faces=np.array(faces), process=True)
    if m.volume < 0:
        m.invert()
    return m


def make_stadium_plug_x(w_y, h_z, x0, x1, n_arc=10):
    """Solid dark recessed backplate/cavity inside oval USB-C shell."""
    pts = stadium_ring_points(w_y, h_z, n_arc)
    n = len(pts)
    verts = [[x1, y, z] for y, z in pts] + [[x0, y, z] for y, z in pts]
    verts.append([x1, 0.0, 0.0])
    verts.append([x0, 0.0, 0.0])
    faces = []
    for i in range(n):
        j = (i + 1) % n
        faces.append([2 * n, i, j])
        faces.append([2 * n + 1, n + j, n + i])
        faces.append([i, n + i, n + j])
        faces.append([i, n + j, j])
    m = trimesh.Trimesh(vertices=np.array(verts), faces=np.array(faces), process=True)
    if m.volume < 0:
        m.invert()
    return m


def build_buttons_landscape():
    """Seat 3 REAL Sandmann Button-Body.3mf caps protruding 1.30 mm above top edge (LY = 69.0)."""
    btn_raw = trimesh.load(str(REF_BTN_STL))
    parts = []
    for lx in P["btn_x_centers"]:
        b = btn_raw.copy()
        v = b.vertices
        # Proper 180 deg rotation around X: (x, -y, -z) puts cap tip at +Y_max = +2.5 and flange at -2.5!
        v_rot = np.column_stack([v[:, 0], -v[:, 1], -v[:, 2]])
        # Shift so cap tip sits cleanly at LY = 69.0 + 1.30 = 70.30 mm (flange seated inside at 65.30 mm!)
        v_rot[:, 0] += lx
        v_rot[:, 1] += (69.0 + 1.30) - v_rot[:, 1].max()
        v_rot[:, 2] += 18.0 - P["top_depth_from_glass"]  # LZ = 9.30 mm
        bm = trimesh.Trimesh(vertices=v_rot, faces=b.faces.copy(), process=True)
        if bm.volume < 0:
            bm.invert()
        parts.append(bm)
    return trimesh.util.concatenate(parts)


def build_usbc_ports_landscape():
    """
    Build dual realistic USB-C receptacles inside Sandmann's right-edge cutouts (LX = 117.0):
      - shells_and_cavities (brushed stainless oval sleeve + dark backplate -> returned separately for materials!)
      - tongues_and_pins    (central PCB tongue + subtle gold contact pins!)
    """
    shells = []
    tongues = []
    gold_pins = []
    for ly in P["usb_y_centers"]:
        lz = 18.0 - P["usb_depth_from_glass"]  # 8.20 mm
        # Brushed stainless oval outer sleeve (8.94 x 3.16 x 6.5 mm, wall 0.35 mm), recessed 1.0 mm behind LX=117
        shell = make_stadium_tube_x(w_y=8.94, h_z=3.16, wall=0.38, depth_x=6.2, n_arc=12)
        shell.apply_translation([116.05, ly, lz])
        shells.append(shell)

        # Slightly proud chamfered lip collar makes the steel catch studio rim light unmistakably!
        lip = make_stadium_tube_x(w_y=9.40, h_z=3.60, wall=0.32, depth_x=0.45, n_arc=12)
        lip.apply_translation([116.15, ly, lz])
        shells.append(lip)

        # Dark back cavity wall recessed deep inside the steel sleeve (gives crisp deep-port realism)
        back = make_stadium_plug_x(w_y=8.15, h_z=2.38, x0=110.2, x1=111.0, n_arc=10)
        back.apply_translation([0.0, ly, lz])
        tongues.append(back)

        # Central black USB-C PCB tongue (6.6 x 0.72 x 5.2 mm)
        tongue = trimesh.creation.box(extents=[5.2, 6.60, 0.72])
        tongue.apply_translation([113.10, ly, lz])
        tongues.append(tongue)

        # Tiny gold contact strip along both sides of the tongue tip (catches warm specular glint!)
        for sgn in (-1.0, 1.0):
            pin_bar = trimesh.creation.box(extents=[1.4, 5.80, 0.14])
            pin_bar.apply_translation([114.85, ly, lz + sgn * 0.39])
            gold_pins.append(pin_bar)

    return (
        trimesh.util.concatenate(shells),
        trimesh.util.concatenate(tongues),
        trimesh.util.concatenate(gold_pins),
    )


def build_microsd_landscape():
    """Realistic brushed-metal microSD bezel frame + dark recessed slot cavity at LX=61.10, LY=69.0, LZ=9.30."""
    lx = P["sd_x_center"]
    lz = 18.0 - P["top_depth_from_glass"]  # 9.30 mm
    # Hollow rectangular metal frame protruding subtly inside top-edge cutout (recessed 0.8 mm behind LY=69)
    outer_w, outer_h = 15.6, 3.3
    inner_w, inner_h = 14.2, 1.9
    depth_y = 3.6
    y_top = 68.35
    bars = []
    # top/bottom bars (in Z)
    for sgn in (-1.0, 1.0):
        b = trimesh.creation.box(extents=[outer_w, depth_y, (outer_h - inner_h) * 0.5])
        b.apply_translation([lx, y_top - depth_y * 0.5, lz + sgn * (inner_h + (outer_h - inner_h) * 0.5) * 0.5])
        bars.append(b)
    # left/right bars (in X)
    for sgn in (-1.0, 1.0):
        b = trimesh.creation.box(extents=[(outer_w - inner_w) * 0.5, depth_y, inner_h])
        b.apply_translation([lx + sgn * (inner_w + (outer_w - inner_w) * 0.5) * 0.5, y_top - depth_y * 0.5, lz])
        bars.append(b)
    # Small recessed card edge / spring detent lip inside slot
    lip = trimesh.creation.box(extents=[12.8, 0.4, 0.9])
    lip.apply_translation([lx, y_top - 2.6, lz])
    return trimesh.util.concatenate(bars), lip


def build_rear_hardware_landscape():
    """
    Realistic rear hardware details on back exterior (LZ = 0):
      1. Brushed-metal camera/speaker trim ring inside rear circular opening (14.0, 34.5)
      2. Dark acoustic/lens recessed disc inside the ring
      3. 4x dark stainless M2.5 countersunk hex socket screw heads seated inside the 4 rear countersinks!
    """
    metal_parts = []
    dark_parts = []

    # 1. Rear circular flared opening (14.00, 34.50) — trim ring (OD 14.8, ID 9.4)
    rx, ry = P["rear_hole_pos"]
    ring = trimesh.creation.annulus(r_min=4.7, r_max=7.4, height=1.2, sections=36)
    ring.apply_translation([rx, ry, 1.35])
    metal_parts.append(ring)

    # Dark acoustic/optics mesh backing disc recessed behind trim ring
    disc = trimesh.creation.cylinder(radius=4.85, height=0.8, sections=32)
    disc.apply_translation([rx, ry, 2.0])
    dark_parts.append(disc)

    # Subtle inner optics/speaker center dot ring
    inner_dot = trimesh.creation.annulus(r_min=1.6, r_max=2.4, height=0.5, sections=24)
    inner_dot.apply_translation([rx, ry, 1.65])
    metal_parts.append(inner_dot)

    # 2. 4x M2.5 countersunk dark stainless screw heads at exact Waveshare 92 x 50 mm pattern!
    for (bx, by) in P["boss_coords"]:
        # Tapered countersunk head (OD 4.8 mm facing out at LZ=0.35 -> ID 2.5 mm shaft going in to LZ=2.0)
        head = trimesh.creation.cone(radius=2.45, height=1.6, sections=24)
        # Flip cone so wide flat face points toward -Z (out the back!)
        rot_x = trimesh.transformations.rotation_matrix(math.pi, [1, 0, 0])
        head.apply_transform(rot_x)
        # Cone apex was at +height, base at 0 -> after flip, base at 0 facing +Z? Actually default cone base is Z=0, apex at Z=+h!
        # Rebuild explicit frustum cleanly: Z=0.4 (r=2.45) -> Z=2.0 (r=1.25)
        n = 24
        th = np.linspace(0, 2 * math.pi, n, endpoint=False)
        v_bot = np.column_stack([2.45 * np.cos(th), 2.45 * np.sin(th), np.full(n, 0.35)])
        v_top = np.column_stack([1.30 * np.cos(th), 1.30 * np.sin(th), np.full(n, 2.00)])
        v_c = np.array([[0.0, 0.0, 0.35], [0.0, 0.0, 2.00]])
        vs = np.vstack([v_bot, v_top, v_c])
        fs = []
        for i in range(n):
            j = (i + 1) % n
            fs.append([2 * n, j, i])              # outer flat face pointing -Z!
            fs.append([2 * n + 1, n + i, n + j])  # inner back face +Z
            fs.append([i, j, n + j])              # conical wall
            fs.append([i, n + j, n + i])
        screw = trimesh.Trimesh(vertices=vs, faces=np.array(fs), process=True)
        screw.apply_translation([bx, by, 0.0])
        metal_parts.append(screw)

        # Crisp dark recessed hex socket pocket on outer screw head face (LZ = 0.28..0.38)
        hex_sock = trimesh.creation.cylinder(radius=1.05, height=0.14, sections=6)
        hex_sock.apply_translation([bx, by, 0.31])
        dark_parts.append(hex_sock)

    return trimesh.util.concatenate(metal_parts), trimesh.util.concatenate(dark_parts)


def make_quad_desk(u0, u1, v0, v1, w_val):
    def pt(u, v):
        return [u, YF0 + v * SIN_T + w_val * COS_T, ZF0 + v * COS_T - w_val * SIN_T]

    verts = np.array([pt(u0, v0), pt(u1, v0), pt(u1, v1), pt(u0, v1)], dtype=np.float64)
    faces = np.array([[0, 1, 2], [0, 2, 3]], dtype=np.int64)
    uvs = np.array([[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]], dtype=np.float64)
    m = trimesh.Trimesh(vertices=verts, faces=faces, process=False)
    m.visual = trimesh.visual.TextureVisuals(uv=uvs)
    return m


def make_rounded_bezel_plate_desk(w_val):
    hw, hh = 114.4 * 0.5, 66.8 * 0.5
    vc = 34.5
    pts_uv = []
    r = 1.2
    n_arc = 6
    corners = [
        (hw - r, vc - hh + r, -math.pi / 2, 0.0),
        (hw - r, vc + hh - r, 0.0, math.pi / 2),
        (-hw + r, vc + hh - r, math.pi / 2, math.pi),
        (-hw + r, vc - hh + r, math.pi, 3 * math.pi / 2),
    ]
    for cu, cv, a0, a1 in corners:
        for i in range(n_arc):
            a = a0 + (a1 - a0) * (i / (n_arc - 1))
            pts_uv.append((cu + r * math.cos(a), cv + r * math.sin(a)))

    def desk_pt(u, v, w):
        return [u, YF0 + v * SIN_T + w * COS_T, ZF0 + v * COS_T - w * SIN_T]

    n = len(pts_uv)
    verts = [desk_pt(u, v, w_val) for u, v in pts_uv] + [desk_pt(u, v, w_val + 1.0) for u, v in pts_uv]
    verts += [desk_pt(0.0, vc, w_val), desk_pt(0.0, vc, w_val + 1.0)]
    faces = []
    for i in range(n):
        j = (i + 1) % n
        faces.append([2 * n, i, j])
        faces.append([2 * n + 1, n + j, n + i])
        faces.append([i, n + i, n + j])
        faces.append([i, n + j, j])
    return trimesh.Trimesh(vertices=np.array(verts), faces=np.array(faces), process=False)


def inspect_glb_structure(glb_path: Path):
    """Read GLB JSON chunk directly to verify parent-child nodes & NORMAL attributes."""
    raw = glb_path.read_bytes()
    magic, version, length = struct.unpack_from("<III", raw, 0)
    chunk_len, chunk_type = struct.unpack_from("<II", raw, 12)
    gltf = json.loads(raw[20 : 20 + chunk_len].decode("utf-8"))
    nodes = gltf.get("nodes", [])
    meshes = gltf.get("meshes", [])
    print("\n=== GLB NODE & NORMAL VERIFICATION ===")
    scene_roots = gltf["scenes"][gltf.get("scene", 0)]["nodes"]
    print("  Top-level root nodes:", [nodes[i].get("name", f"#{i}") for i in scene_roots])
    for ri in scene_roots:
        rn = nodes[ri]
        ch = [nodes[ci].get("name", f"#{ci}") for ci in rn.get("children", [])]
        print(f"    {rn.get('name')} -> children: {ch}")
    missing_norm = []
    for mi, m in enumerate(meshes):
        for pi, pr in enumerate(m.get("primitives", [])):
            attrs = list(pr.get("attributes", {}).keys())
            if "NORMAL" not in attrs:
                missing_norm.append(m.get("name", f"mesh_{mi}"))
    print(f"  Meshes with NORMAL attribute: {len(meshes) - len(missing_norm)}/{len(meshes)} (missing: {missing_norm})")
    return gltf


def main():
    # 1. Orient & save print-ready Sandmann case cover STL
    raw_sand = trimesh.load(str(REF_STL))
    sand_land = orient_sandmann_landscape(raw_sand)
    sand_out_stl = EXPORT_STL / "sandmann_case_cover.stl"
    sand_land.export(str(sand_out_stl))
    print(f"Exported print-ready {sand_out_stl.name}: extents={np.round(sand_land.extents, 2)}, wt={sand_land.is_watertight}, tris={len(sand_land.faces)}")

    # 2. Load FreeCAD STLs
    stand_desk = trimesh.load(str(EXPORT_STL / "bitcoin_terminal_stand.stl"))
    sp18_print = trimesh.load(str(EXPORT_STL / "stand_spacer_sandmann_18mm.stl"))
    sp14_print = trimesh.load(str(EXPORT_STL / "stand_spacer_slim_14mm.stl"))
    sp18_seated_desk = trimesh.load(str(EXPORT_STL / "_spacer_18mm_seated.stl"))

    # 3. Export multi-body 3MF print kit (Stand + both spacers)
    kit_scene = trimesh.Scene()
    kit_scene.add_geometry(stand_desk.copy(), node_name="bitcoin_terminal_stand", geom_name="bitcoin_terminal_stand")
    sp18_kit = sp18_print.copy(); sp18_kit.apply_translation([0.0, 88.0, 0.0])
    kit_scene.add_geometry(sp18_kit, node_name="stand_spacer_sandmann_18mm", geom_name="stand_spacer_sandmann_18mm")
    sp14_kit = sp14_print.copy(); sp14_kit.apply_translation([0.0, 132.0, 0.0])
    kit_scene.add_geometry(sp14_kit, node_name="stand_spacer_slim_14mm", geom_name="stand_spacer_slim_14mm")
    kit_3mf = EXPORT_3MF / "bitcoin_terminal_stand_kit.3mf"
    kit_scene.export(str(kit_3mf))
    print(f"Exported multi-body 3MF kit: {kit_3mf} ({kit_3mf.stat().st_size:,} bytes)")

    # 4. Build ALL web meshes (Three.js Y-up, +Z front, centered at X=0, Z=0)
    stand_web = desk_to_web_yup(stand_desk)
    spacer_web = desk_to_web_yup(sp18_seated_desk)
    case_web = land_to_web(sand_land, thickness=18.0, w_front=0.50)

    bezel_desk = make_rounded_bezel_plate_desk(w_val=0.65)
    bezel_web = desk_to_web_yup(bezel_desk)
    lcd_w, lcd_h = float(P["active_lcd_w"]), float(P["active_lcd_h"])
    screen_desk = make_quad_desk(-lcd_w * 0.5, lcd_w * 0.5, 34.5 - lcd_h * 0.5, 34.5 + lcd_h * 0.5, w_val=0.57)
    screen_web = desk_to_web_yup(screen_desk)

    # NEW realistic physical hardware details!
    buttons_web = land_to_web(build_buttons_landscape())
    usbc_shells_land, usbc_tongues_land, usbc_pins_land = build_usbc_ports_landscape()
    usbc_ports_web = land_to_web(usbc_shells_land)
    # Combine tongue dark pocket + pins? Keep USBCTongues for crisp dark/gold look!
    usbc_tongues_web = land_to_web(usbc_tongues_land)
    usbc_pins_web = land_to_web(usbc_pins_land)
    sd_metal_land, sd_dark_land = build_microsd_landscape()
    microsd_web = land_to_web(sd_metal_land)
    microsd_dark_web = land_to_web(sd_dark_land)
    rear_metal_land, rear_dark_land = build_rear_hardware_landscape()
    rear_hw_web = land_to_web(rear_metal_land)
    rear_hw_dark_web = land_to_web(rear_dark_land)

    # Materials (sleek anodized matte-black body + realistic brushed stainless + gold pins!)
    mat_stand = PBRMaterial(name="MatteBlackStand", baseColorFactor=[22, 24, 28, 255], metallicFactor=0.14, roughnessFactor=0.60)
    mat_spacer = PBRMaterial(name="MatteCharcoalSpacer", baseColorFactor=[32, 35, 41, 255], metallicFactor=0.12, roughnessFactor=0.66)
    mat_case = PBRMaterial(name="MatteBlackCase", baseColorFactor=[26, 29, 34, 255], metallicFactor=0.16, roughnessFactor=0.52)
    mat_bezel = PBRMaterial(name="GlossyTouchGlass", baseColorFactor=[8, 9, 12, 255], metallicFactor=0.22, roughnessFactor=0.07)
    mat_screen = PBRMaterial(name="ActiveDisplayLCD", baseColorFactor=[18, 20, 26, 255], emissiveFactor=[0.04, 0.04, 0.04], metallicFactor=0.0, roughnessFactor=0.14)
    mat_buttons = PBRMaterial(name="AnodizedTactileButton", baseColorFactor=[78, 84, 96, 255], metallicFactor=0.52, roughnessFactor=0.34)
    mat_steel = PBRMaterial(name="BrushedStainless", baseColorFactor=[196, 202, 212, 255], metallicFactor=0.92, roughnessFactor=0.24)
    mat_dark_slot = PBRMaterial(name="DarkRecess", baseColorFactor=[10, 11, 14, 255], metallicFactor=0.15, roughnessFactor=0.78)
    mat_gold = PBRMaterial(name="GoldContacts", baseColorFactor=[224, 178, 72, 255], metallicFactor=0.95, roughnessFactor=0.22)
    mat_screws = PBRMaterial(name="DarkGunmetalHardware", baseColorFactor=[124, 130, 142, 255], metallicFactor=0.84, roughnessFactor=0.30)

    stand_web.visual = trimesh.visual.TextureVisuals(material=mat_stand)
    spacer_web.visual = trimesh.visual.TextureVisuals(material=mat_spacer)
    case_web.visual = trimesh.visual.TextureVisuals(material=mat_case)
    bezel_web.visual = trimesh.visual.TextureVisuals(material=mat_bezel)
    screen_web.visual = trimesh.visual.TextureVisuals(uv=screen_desk.visual.uv.copy(), material=mat_screen)
    buttons_web.visual = trimesh.visual.TextureVisuals(material=mat_buttons)
    usbc_ports_web.visual = trimesh.visual.TextureVisuals(material=mat_steel)
    usbc_tongues_web.visual = trimesh.visual.TextureVisuals(material=mat_dark_slot)
    usbc_pins_web.visual = trimesh.visual.TextureVisuals(material=mat_gold)
    microsd_web.visual = trimesh.visual.TextureVisuals(material=mat_steel)
    microsd_dark_web.visual = trimesh.visual.TextureVisuals(material=mat_dark_slot)
    rear_hw_web.visual = trimesh.visual.TextureVisuals(material=mat_screws)
    rear_hw_dark_web.visual = trimesh.visual.TextureVisuals(material=mat_dark_slot)

    # Force explicit baked vertex normals on every mesh
    all_named = [
        ("Stand", stand_web, "DockGroup"),
        ("Spacer", spacer_web, "DockGroup"),
        ("Case", case_web, "HandheldGroup"),
        ("Bezel", bezel_web, "HandheldGroup"),
        ("Screen", screen_web, "HandheldGroup"),
        ("Buttons", buttons_web, "HandheldGroup"),
        ("USBCPorts", usbc_ports_web, "HandheldGroup"),
        ("USBCTongues", usbc_tongues_web, "HandheldGroup"),
        ("USBCPins", usbc_pins_web, "HandheldGroup"),
        ("MicroSD", microsd_web, "HandheldGroup"),
        ("MicroSDSlot", microsd_dark_web, "HandheldGroup"),
        ("RearHardware", rear_hw_web, "HandheldGroup"),
        ("RearMesh", rear_hw_dark_web, "HandheldGroup"),
    ]
    total_tris = 0
    for nm, m_w, grp in all_named:
        # Accessing m_w.vertex_normals forces computation & caching for glTF exporter!
        _ = m_w.vertex_normals
        total_tris += len(m_w.faces)
        print(f"  [{grp}/{nm:13s}] tris={len(m_w.faces):5d}  normals={len(m_w.vertex_normals)}")
    print(f"Total GLB tris: {total_tris}")

    # Build clean 2-group hierarchical glTF Scene!
    # Create explicit identity transform nodes for DockGroup & HandheldGroup under world root!
    scene = trimesh.Scene()
    scene.graph.update(frame_to="DockGroup", frame_from=scene.graph.base_frame, matrix=np.eye(4))
    scene.graph.update(frame_to="HandheldGroup", frame_from=scene.graph.base_frame, matrix=np.eye(4))
    for nm, m_w, grp in all_named:
        scene.add_geometry(m_w, node_name=nm, geom_name=nm, parent_node_name=grp)

    glb_path = EXPORT_WEB / "bitcoin_terminal_assembly.glb"
    glb_bytes = trimesh.exchange.gltf.export_glb(scene, include_normals=True)
    glb_path.write_bytes(glb_bytes)
    print(f"Exported Web GLB: {glb_path} ({len(glb_bytes):,} bytes)")

    inspect_glb_structure(glb_path)

    # Save fallback STLs
    stand_web.export(str(EXPORT_WEB / "bitcoin_terminal_stand.stl"))
    case_web.export(str(EXPORT_WEB / "bitcoin_terminal_case.stl"))

    # Save exact screen_placement.json including lift_axis & lift_distance_mm for dock animation!
    sc_center = screen_web.vertices.mean(axis=0)
    n_web = np.array([0.0, SIN_T, COS_T])
    up_web = np.array([0.0, COS_T, -SIN_T])
    right_web = np.array([1.0, 0.0, 0.0])

    screen_placement = {
        "units": "mm",
        "coordinate_system": "Three.js right-handed Y-up (+X right, +Y up, +Z toward viewer; desk plane Y=0)",
        "glb_file": "bitcoin_terminal_assembly.glb",
        "dock_group_name": "DockGroup",
        "handheld_group_name": "HandheldGroup",
        "dock_children": ["Stand", "Spacer"],
        "handheld_children": [nm for nm, _, grp in all_named if grp == "HandheldGroup"],
        "screen_mesh_name": "Screen",
        "bezel_mesh_name": "Bezel",
        "case_mesh_name": "Case",
        "stand_mesh_name": "Stand",
        "spacer_mesh_name": "Spacer",
        "lift_axis": [round(float(c), 6) for c in up_web],
        "lift_distance_mm": 42.0,
        "center": [round(float(c), 4) for c in sc_center],
        "width": lcd_w,
        "height": lcd_h,
        "resolution_px": [800, 480],
        "aspect_ratio": round(lcd_w / lcd_h, 6),
        "normal": [round(float(c), 6) for c in n_web],
        "up": [round(float(c), 6) for c in up_web],
        "right": [round(float(c), 6) for c in right_web],
        "euler_deg": [-TILT_DEG, 0.0, 0.0],
        "euler_order": "XYZ",
        "tilt_backward_deg": TILT_DEG,
        "corners_web_mm": {
            "bottom_left": [round(float(c), 4) for c in screen_web.vertices[0]],
            "bottom_right": [round(float(c), 4) for c in screen_web.vertices[1]],
            "top_right": [round(float(c), 4) for c in screen_web.vertices[2]],
            "top_left": [round(float(c), 4) for c in screen_web.vertices[3]],
        },
        "bezel_glass_size_mm": [114.4, 66.8],
        "case_outer_size_mm": [117.0, 69.0, 18.0],
        "assembly_bbox_min_mm": [round(float(c), 3) for c in scene.bounds[0]],
        "assembly_bbox_max_mm": [round(float(c), 3) for c in scene.bounds[1]],
        "total_triangles": int(total_tris),
        "has_vertex_normals": True,
        "notes": "Animate HandheldGroup.position.addScaledVector(liftAxis, liftAmount * lift_distance_mm) to smoothly lift the portable Waveshare terminal straight out of DockGroup along the 18-deg cradle axis with zero clipping. Screen is a child of HandheldGroup so the live 800x480 CanvasTexture moves with it automatically.",
    }
    sp_path = EXPORT_WEB / "screen_placement.json"
    sp_path.write_text(json.dumps(screen_placement, indent=2))
    print(f"\nExported {sp_path}")
    print("  Screen center (mm):", screen_placement["center"])
    print("  Lift axis:", screen_placement["lift_axis"], "| Lift distance:", screen_placement["lift_distance_mm"], "mm")


if __name__ == "__main__":
    main()
