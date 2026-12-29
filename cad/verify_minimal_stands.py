"""
Checks the two minimalist stands (see src/build_minimal_stands.py) against the real device mesh:
fit in both directions, screen and USB-C clearance, printability, tipping force.

Run after the build: python cad/verify_minimal_stands.py [stand_block|stand_fold]
"""
import json
import math
import sys
from pathlib import Path

import numpy as np
import trimesh
from scipy.spatial import ConvexHull

from cable_path import cable, outline_x

ROOT = Path(__file__).resolve().parent
STL = ROOT / "exports" / "stl"
INFO = json.loads((ROOT / "exports" / "json" / "minimal_stands.json").read_text())
P = INFO["params"]
S, C = math.sin(math.radians(P["tilt_deg"])), math.cos(math.radians(P["tilt_deg"]))
W, H, T = 117.0, 69.0, 18.0
DEVICE_KG, PLA, FILL = 0.150, 1.24e-6, 0.45     # assumptions: device weight, kg/mm3, share of solid
failed = []


def check(label, ok, detail):
    print(f"  {'PASS' if ok else 'FAIL'}  {label}: {detail}")
    if not ok:
        failed.append(label)


def device_meshes():
    """Device parts as (LX, LY, depth behind glass), recovered from the existing web assembly."""
    old = json.loads((ROOT / "exports" / "json" / "cad_manifest.json").read_text())["params"]
    s, c = math.sin(math.radians(old["tilt_deg"])), math.cos(math.radians(old["tilt_deg"]))
    scene = trimesh.load(ROOT / "exports" / "web" / "bitcoin_terminal_assembly.glb")
    out = {}
    for node in scene.graph.nodes_geometry:
        if node in ("Stand", "Spacer"):
            continue
        m, g = scene.graph[node]
        v = trimesh.transform_points(scene.geometry[g].vertices, m)
        dy = old["base_y_rear_bot"] / 2 - v[:, 2] - old["seat_y_f0"]
        dz = v[:, 1] - old["seat_z_f0"]
        out[node] = trimesh.Trimesh(
            np.c_[v[:, 0] + W / 2, dy * s + dz * c, dy * c - dz * s - 0.5],
            scene.geometry[g].faces, process=False)
    return out


def seat(pts, y0, buttons_down=False, w=None, lift=0.02):
    """Device coordinates -> desk coordinates."""
    x, v, d = np.asarray(pts, float).T
    if buttons_down:
        x, v = W - x, H - v
    w = d + (P["slot_play"] / 2 if w is None else w)
    v = v + lift
    return np.c_[x - W / 2, y0 + v * S + w * C, INFO["seat_z0"] + v * C - w * S]


def tipping_force(y0, z0, w0, stand_com, stand_mm3, rear_y):
    """Finger push (N) at the upper screen edge that starts to tip the stand backwards."""
    at = lambda v, w: (y0 + v * S + w * C, z0 + v * C - w * S)
    dev_y = at(H / 2, w0 + T / 2)[0]
    push_y, push_z = at(60.0, w0)
    hold = 9.81 * (DEVICE_KG * (rear_y - dev_y) + stand_mm3 * PLA * FILL * (rear_y - stand_com[1]))
    return hold / (C * push_z - S * (rear_y - push_y))


def corner_push(y0, stand_com, stand_mm3, feet, x=45.0):
    """Push (N) at the upper corner of the picture that starts to tip the stand over any edge of its foot."""
    at = lambda v, w: np.array([0, y0 + v * S + w * C, INFO["seat_z0"] + v * C - w * S])
    w0 = P["slot_play"] / 2
    push, d = at(60.0, w0) + [x, 0, 0], np.array([0, C, -S])
    loads = [(DEVICE_KG, at(H / 2, w0 + T / 2)), (stand_mm3 * PLA * FILL, np.array(stand_com))]
    hull = feet[ConvexHull(feet).vertices]
    best = math.inf
    for a, b in zip(hull, np.roll(hull, -1, axis=0)):    # counter-clockwise: the inside is on the left
        t = np.append((b - a) / np.linalg.norm(b - a), 0)
        turn = lambda p, f: np.dot(np.cross(p - np.append(a, 0), f), t)
        over = turn(push, d)
        if over > 1e-6:
            best = min(best, -sum(turn(p, np.array([0, 0, -9.81 * m])) for m, p in loads) / over)
    return best


def check_cable(m):
    """4 mm cable with right-angle plug: both ports, both device directions, through to the rear."""
    ang = np.linspace(0, 2 * math.pi, 16, endpoint=False)

    def tube(q, d=4.0):
        t = np.gradient(q, axis=0)
        t /= np.linalg.norm(t, axis=1)[:, None]
        a = np.cross(t, [0, 0, 1.0])
        a[np.linalg.norm(a, axis=1) < 1e-3] = [1, 0, 0]
        a /= np.linalg.norm(a, axis=1)[:, None]
        b = np.cross(t, a)
        return np.vstack([q + d / 2 * (math.cos(x) * a + math.sin(x) * b) for x in ang])

    for label, port, side in (("buttons up, lower port", 26.3, 1), ("buttons up, upper port", 43.2, 1),
                              ("buttons down, lower port", 25.8, -1), ("buttons down, upper port", 42.7, -1)):
        q, r = cable(INFO, port, side=side)
        k = np.linspace(0, len(q) - 1, 4 * len(q))
        q = np.c_[[np.interp(k, range(len(q)), q[:, i]) for i in range(3)]].T
        pts = tube(q)
        at_nib = (np.abs(np.abs(pts[:, 0]) - 46) < 2) | (np.abs(pts[:, 1] - P["block_depth"] + 4.5) < 2)
        hits = int(m.contains(pts[~at_nib]).sum())
        check(f"cable, {label}", hits == 0 and pts[:, 2].min() > -0.01,
              f"{hits} collisions, tightest bend {r:.1f} mm radius")
    bad = int(m.contains(tube(q + [0, 0, 5])).sum())
    check("cable test detects an overlap", bad > 0, f"{bad} points")
    # Material left between the channel and the slot
    xs = np.linspace(float(outline_x(P, P["cable_entry_y"])) - 3, 36, 12)
    y_wall = P["cable_entry_y"] - P["cable_w"] / 2 - 0.05
    o = np.c_[xs, np.full(12, y_wall), np.full(12, 4.6)]
    hit, _, _ = m.ray.intersects_location(o, np.tile([0, -1.0, 0], (12, 1)), multiple_hits=False)
    gap = (y_wall - hit[:, 1]).min()
    check("wall between channel and slot", gap > 1.6, f"{gap:.2f} mm")


def main():
    np.random.seed(1)
    dev = device_meshes()
    solid = trimesh.util.concatenate([dev["Case"], dev["Buttons"], dev["MicroSD"]])
    pts = np.vstack([trimesh.sample.sample_surface(solid, 12000)[0], solid.vertices])
    btn = trimesh.sample.sample_surface(dev["Buttons"], 2000)[0]
    old_stand = trimesh.load(STL / "bitcoin_terminal_stand.stl")

    for name, part in INFO["parts"].items():
        if sys.argv[1:] and name not in sys.argv[1:]:
            continue
        y0 = part["seat_y0"]
        m = trimesh.load(STL / f"_{name}_desk.stl")
        pr = trimesh.load(STL / f"{name}.stl")
        print(f"\n{name}  {part['size_mm']} mm")
        check("closed single body", m.is_watertight and pr.is_watertight and m.body_count == 1,
              f"{len(m.faces)} triangles")
        check("stands on the desk", abs(m.bounds[0][2]) < 1e-3, f"zmin {m.bounds[0][2]:.4f}")

        for down in (False, True):
            hits = [int(m.contains(seat(pts, y0, down, lift=l)).sum()) for l in (0.02, 1.0, 4.0, 15.0)]
            check(f"device fits, buttons {'down' if down else 'up'}", sum(hits) == 0,
                  f"points inside the stand at lift 0/1/4/15 mm: {hits}")
        # The test must be able to fail: push the device 1.5 mm into the floor
        bad = int(m.contains(seat(pts, y0, True, lift=-1.5)).sum())
        check("collision test detects an overlap", bad > 0, f"{bad} points")
        for w in (0.02, P["slot_play"] - 0.02):
            d = trimesh.proximity.signed_distance(m, seat(btn, y0, True, w=w))
            check(f"button gap at slot play {w:.2f}", d.max() < -0.8, f"{-d.max():.2f} mm")

        lip_gap = min(dev["Screen"].vertices[:, 1].min(), H - dev["Screen"].vertices[:, 1].max()) - P["lip_h"]
        check("lip below the picture", lip_gap > 0.5, f"{lip_gap:.2f} mm")

        # Large USB-C plug, 13 x 8 mm, 30 mm long, at both ports
        gaps = []
        for down in (False, True):
            for ly in (26.3, 43.2):
                box = trimesh.creation.box((30, 13, 8))
                box.apply_translation((W + 15, ly, 9.8))
                p = np.vstack([box.vertices, trimesh.sample.sample_surface(box, 400)[0]])
                gaps.append(-trimesh.proximity.signed_distance(m, seat(p, y0, down)).max())
        check("USB-C plugs free, both directions", min(gaps) > 3, f"smallest gap {min(gaps):.1f} mm")

        steep = (pr.face_normals[:, 2] < -math.sin(math.radians(46))) & (pr.triangles_center[:, 2] > 0.05)
        if name == "stand_block":                        # the channel roof is a short bridge, not an overhang
            steep &= pr.triangles_center[:, 2] > P["cable_h"] + P["cable_flare"] + 0.3
            print(f"  info  channel roof bridges {P['cable_w']} mm, at most {2 * P['cable_w']:.1f} mm where both arms meet")
        area = pr.area_faces[steep].sum()
        check("prints without support", area < 25, f"{area:.1f} mm2 steeper than 45 deg")

        if name == "stand_block":
            check_cable(m)

        rear = m.vertices[m.vertices[:, 2] < 0.6][:, 1].max()
        f = tipping_force(y0, INFO["seat_z0"], P["slot_play"] / 2, part["center_of_mass"], part["volume_mm3"], rear)
        feet = m.vertices[m.vertices[:, 2] < 0.6][:, :2]
        g = corner_push(y0, part["center_of_mass"], part["volume_mm3"], feet)
        print(f"  info  tips back at about {f:.2f} N at the upper screen edge, {g:.2f} N at an upper corner")

    f = tipping_force(7.6, 11.4, 0.5, old_stand.center_mass, old_stand.volume, 80.0)
    print(f"\nFor comparison, current stand: about {f:.2f} N, {old_stand.volume / 1000:.0f} cm3 without spacer")

    print("\nWithout a stand, lying on its back")
    back = max(m.vertices[:, 2].max() for m in dev.values())
    check("nothing sticks out of the back", back <= T + 0.01, f"deepest point {back:.2f} of {T} mm")
    check("USB-C plug clears the desk", T - 9.8 - 4 > 2, f"{T - 9.8 - 4:.1f} mm")

    print("\nALL PASS" if not failed else f"\nFAILED: {failed}")
    sys.exit(bool(failed))


if __name__ == "__main__":
    main()
