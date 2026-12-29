"""
Comparison pictures of the three desk stands.

  blender -b -P cad/render_stand_variants.py -- shots <name> [<name> ...]   render single shots
  python cad/render_stand_variants.py sheets                                put the sheets together
Shot names: <old|block|fold>_<front|side|rear|down|empty>, flat and
block_<cfront|cdown|crear|cside|cunder> (with cable)
"""
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
TMP = ROOT / "tmp" / "shots"
OUT = ROOT / "renders"
SIZE = (1000, 750)


def screen_image(path, upside_down):
    from PIL import Image, ImageDraw, ImageFont
    im = Image.new("RGB", (800, 480), (9, 10, 13))
    d = ImageDraw.Draw(im)
    big, small = (ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", s) for s in (190, 34))
    d.text((400, 205), "21:00", font=big, fill=(247, 147, 26), anchor="mm")
    d.text((400, 370), "Bitcoin Terminal", font=small, fill=(190, 194, 202), anchor="mm")
    (im.rotate(180) if upside_down else im).save(path)


def render(names):
    import bpy
    import numpy as np
    from mathutils import Vector

    sys.path.insert(0, str(ROOT))
    from cable_path import cable

    info = json.loads((ROOT / "exports" / "json" / "minimal_stands.json").read_text())
    s, c = math.sin(math.radians(18)), math.cos(math.radians(18))

    def material(name, color, rough, metal=0.0):
        m = bpy.data.materials.new(name)
        m.use_nodes = True
        b = m.node_tree.nodes["Principled BSDF"]
        b.inputs["Base Color"].default_value = (*color, 1)
        b.inputs["Roughness"].default_value = rough
        b.inputs["Metallic"].default_value = metal
        return m

    def tidy(o):
        import bmesh
        bm = bmesh.new()
        bm.from_mesh(o.data)
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(o.data)
        bm.free()
        o.data.shade_smooth()
        o.data.set_sharp_from_angle(angle=math.radians(25))

    def move(o, fn):
        n = len(o.data.vertices)
        v = np.empty(n * 3)
        o.data.vertices.foreach_get("co", v)
        mw = np.array(o.matrix_world)
        v = v.reshape(-1, 3) @ mw[:3, :3].T + mw[:3, 3]
        o.parent = None
        o.matrix_world.identity()
        o.data.vertices.foreach_set("co", fn(v).ravel())
        o.data.update()

    for shot in names:
        kind, _, view = shot.partition("_")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        sc = bpy.context.scene
        mats = {
            "stand": material("stand", (0.022, 0.023, 0.025), 0.55),
            "case": material("case", (0.030, 0.031, 0.034), 0.5),
            "glass": material("glass", (0.004, 0.004, 0.005), 0.12),
            "screw": material("screw", (0.010, 0.010, 0.011), 0.4),        # black screws and ring
            "steel": material("steel", (0.55, 0.56, 0.58), 0.3, 1.0),
            "button": material("button", (0.25, 0.26, 0.28), 0.4, 0.3),
            "desk": material("desk", (0.62, 0.61, 0.59), 0.7),
        }
        down = view in ("down", "cdown")

        bpy.ops.import_scene.gltf(filepath=str(ROOT / "exports" / "web" / "bitcoin_terminal_assembly.glb"))
        bpy.context.view_layer.update()
        for o in [o for o in sc.objects if o.type == "MESH"]:
            name = o.name.split(".")[0]
            dock = name in ("Stand", "Spacer")
            if (dock and kind != "old") or (not dock and view == "empty"):
                bpy.data.objects.remove(o)
                continue

            def place(v, dock=dock):
                v = v + [0, 40, 0]                      # glTF import -> desk frame of the old stand
                if dock:
                    return v
                dy, dz = v[:, 1] - 7.6, v[:, 2] - 11.4
                x, up, dep = v[:, 0], dy * s + dz * c, dy * c - dz * s - 0.5
                if kind == "flat":
                    return np.c_[x, up, 18 - dep]
                if down:
                    x, up = -x, 69 - up
                if kind == "old":
                    y0, z0, w = 7.6, 11.4, dep + 0.5
                else:
                    y0 = info["parts"][f"stand_{kind}"]["seat_y0"]
                    z0, w = info["seat_z0"], dep + 0.25
                return np.c_[x, y0 + up * s + w * c, z0 + up * c - w * s]

            move(o, place)
            if name != "Screen":
                tidy(o)
            key = ("stand" if dock else "case" if name == "Case" else
                   "button" if name == "Buttons" else "glass" if name in
                   ("Bezel", "USBCTongues", "MicroSDSlot", "RearMesh") else
                   "screw" if name == "RearHardware" else "steel")
            o.data.materials.clear()
            if name == "Screen":
                m = material("lcd", (0, 0, 0), 0.15)
                tex = m.node_tree.nodes.new("ShaderNodeTexImage")
                tex.image = bpy.data.images.load(str(TMP / ("lcd_down.png" if down else "lcd_up.png")))
                b = m.node_tree.nodes["Principled BSDF"]
                m.node_tree.links.new(tex.outputs["Color"], b.inputs["Emission Color"])
                b.inputs["Emission Strength"].default_value = 1.0
                o.data.materials.append(m)
            else:
                o.data.materials.append(mats[key])

        if kind in ("block", "fold"):
            bpy.ops.wm.stl_import(filepath=str(ROOT / "exports" / "stl" / f"_stand_{kind}_desk.stl"))
            o = bpy.context.object
            tidy(o)
            o.data.materials.clear()
            o.data.materials.append(mats["stand"])

        if view in ("cfront", "cdown", "crear", "cside", "cunder"):
            side = -1 if down else 1
            port = 42.7 if down else 43.2
            q, _ = cable(info, port, side=side)
            q = np.vstack([q[:-1], [0, 700, q[-1, 2]]])
            cu = bpy.data.curves.new("cable", "CURVE")
            cu.dimensions, cu.bevel_depth, cu.bevel_resolution, cu.use_fill_caps = "3D", 2.0, 8, True
            sp = cu.splines.new("POLY")
            sp.points.add(len(q) - 1)
            for pt, co in zip(sp.points, q):
                pt.co = (*co, 1)
            sp.use_smooth = True
            co = bpy.data.objects.new("cable", cu)
            cu.materials.append(material("cable", (0.012, 0.012, 0.013), 0.6))
            sc.collection.objects.link(co)
            # Right-angle plug housing, 24 x 11 x 7 mm, leg pointing down along the device
            y0, z0 = info["parts"]["stand_block"]["seat_y0"], info["seat_z0"]
            v, w = port - 6.5, 10.05
            bpy.ops.mesh.primitive_cube_add(size=1, location=(side * 62.4, y0 + v * s + w * c, z0 + v * c - w * s),
                                            rotation=(-math.radians(18), 0, 0))
            pl = bpy.context.object
            pl.scale = (7, 11, 23)
            bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
            bv = pl.modifiers.new("b", "BEVEL")
            bv.width, bv.segments = 2.2, 6
            pl.data.shade_smooth()
            pl.data.materials.append(material("plug", (0.02, 0.02, 0.022), 0.45))

        if view != "cunder":
            bpy.ops.mesh.primitive_plane_add(size=6000, location=(0, 0, -0.05))
            bpy.context.object.data.materials.append(mats["desk"])

        world = bpy.data.worlds.new("w")
        sc.world = world
        world.use_nodes = True
        world.node_tree.nodes["Background"].inputs[0].default_value = (0.9, 0.92, 0.95, 1)
        world.node_tree.nodes["Background"].inputs[1].default_value = 0.55

        target = Vector((0, 34, 32))
        if kind == "flat":
            target = Vector((0, 34, 8))
        elif view == "cunder":
            target = Vector((0, 34, 10))
        elif view == "empty":
            target = Vector((0, 34, 12))
        if view == "cunder":                             # light the underside
            l = bpy.data.lights.new("u", "AREA")
            l.size, l.energy = 200, 5e6
            lo = bpy.data.objects.new("u", l)
            lo.location = (-220, 60, -330)
            lo.rotation_euler = (target - lo.location).to_track_quat("-Z", "Y").to_euler()
            sc.collection.objects.link(lo)
        for loc, size, watt in (((-260, -160, 380), 260, 5.5e6), ((320, 260, 300), 200, 5.0e6)):
            l = bpy.data.lights.new("a", "AREA")
            l.size, l.energy = size, watt
            lo = bpy.data.objects.new("a", l)
            lo.location = loc
            lo.rotation_euler = (target - lo.location).to_track_quat("-Z", "Y").to_euler()
            sc.collection.objects.link(lo)

        cam_at = {"side": (430, 34, 45), "rear": (230, 340, 190), "empty": (190, -290, 210),
                  "crear": (190, 350, 150), "cside": (430, 34, 45), "cdown": (-215, -330, 175),
                  "cunder": (150, 260, -300)}.get(
            view, (215, -330, 175))
        if kind == "flat":
            cam_at = (190, -290, 230)
        cd = bpy.data.cameras.new("c")
        cd.lens, cd.clip_end = 70, 10000
        if view == "side":
            cd.lens = 80
        cam = bpy.data.objects.new("c", cd)
        cam.location = cam_at
        cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
        sc.collection.objects.link(cam)
        sc.camera = cam

        sc.render.engine = "CYCLES"
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "OPTIX"
        prefs.get_devices()
        for dv in prefs.devices:
            dv.use = dv.type == "OPTIX"
        sc.cycles.device = "GPU"
        sc.cycles.samples = 32
        sc.cycles.use_denoising = True
        sc.view_settings.view_transform = "AgX"
        sc.view_settings.exposure = 0.0
        sc.render.resolution_x, sc.render.resolution_y = SIZE
        sc.render.filepath = str(TMP / f"{shot}.png")
        bpy.ops.render.render(write_still=True)


def sheets():
    from PIL import Image, ImageDraw, ImageFont
    font = ImageFont.truetype(r"C:\Windows\Fonts\segoeui.ttf", 30)
    bold = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 36)

    def sheet(path, cols, rows, head=80):
        w, h = 800, 600
        im = Image.new("RGB", (w * len(cols), head + h * len(rows)), "white")
        d = ImageDraw.Draw(im)
        for i, t in enumerate(cols):
            d.text((w * i + w / 2, head / 2), t, font=bold, fill="black", anchor="mm")
        for r, row in enumerate(rows):
            for i, (name, label) in enumerate(row):
                im.paste(Image.open(TMP / f"{name}.png").convert("RGB").resize((w - 6, h - 6), Image.LANCZOS),
                         (w * i + 3, head + h * r + 3))
                if label:
                    d.text((w * i + 24, head + h * (r + 1) - 24), label, font=font, fill="black", anchor="ls")
        im.save(path)

    sheet(OUT / "stand_variants.png", ["Bisher", "Neu: Block", "Neu: Falte"],
          [[(f"{k}_{v}", None) for k in ("old", "block", "fold")] for v in ("front", "side", "rear")])
    sheet(OUT / "stand_directions.png", ["Block", "Falte"],
          [[("block_front", "Schalter oben"), ("fold_front", "Schalter oben")],
           [("block_down", "Schalter unten"), ("fold_down", "Schalter unten")],
           [("block_empty", "Ohne Gerät"), ("fold_empty", "Ohne Gerät")]])
    sheet(OUT / "stand_block_cable.png", ["Schalter oben", "Schalter unten"],
          [[("block_cfront", None), ("block_cdown", None)],
           [("block_crear", "Hinten"), ("block_cunder", "Unterseite")]])
    Image.open(TMP / "flat.png").convert("RGB").save(OUT / "device_flat.png")


if __name__ == "__main__":
    TMP.mkdir(parents=True, exist_ok=True)
    if "shots" in sys.argv:
        render(sys.argv[sys.argv.index("shots") + 1:])
    else:
        if "screens" in sys.argv:
            screen_image(TMP / "lcd_up.png", False)
            screen_image(TMP / "lcd_down.png", True)
        if "sheets" in sys.argv:
            sheets()
