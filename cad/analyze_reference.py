import numpy as np
import trimesh
import json
from pathlib import Path
from scipy.ndimage import label as cc_label

REF_STL = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad\reference\sandmann_case_cover.stl")
m = trimesh.load(str(REF_STL))

print("=== RAW BOUNDING BOX ===")
print("min:", m.bounds[0])
print("max:", m.bounds[1])
print("extents:", m.extents)
print("watertight:", m.is_watertight, "winding_consistent:", m.is_winding_consistent)
print("volume mm3:", round(m.volume, 2))
print("tris:", len(m.faces), "verts:", len(m.vertices))

# Shift so min corner is (0, 0, 0)
v0 = m.vertices - m.bounds[0]
m0 = trimesh.Trimesh(vertices=v0, faces=m.faces, process=False)

# Quick planar slices at key Z depths
print("\n=== Z SLICES (Z=0 back exterior -> Z=18 front glass rim) ===")
for z_val in [0.05, 0.5, 1.0, 2.0, 2.5, 3.0, 5.0, 9.0, 12.0, 14.0, 15.0, 15.5, 16.0, 16.5, 17.0, 17.5, 17.8, 17.95]:
    sec = m0.section(plane_origin=[0, 0, z_val], plane_normal=[0, 0, 1])
    if sec is None:
        print(f"Z={z_val:5.2f}: NONE")
        continue
    p = sec.vertices[:, :2]
    my = p[np.abs(p[:,1] - 58.5) < 0.8]
    mx = p[np.abs(p[:,0] - 34.5) < 0.8]
    xs = np.sort(np.unique(np.round(my[:,0], 2)))
    ys = np.sort(np.unique(np.round(mx[:,1], 2)))
    # compress close numbers
    def compress(arr, tol=0.1):
        out = []
        for a in arr:
            if not out or abs(a - out[-1]) > tol:
                out.append(float(a))
        return out
    print(f"Z={z_val:5.2f} | Xspan=[{p[:,0].min():5.2f},{p[:,0].max():5.2f}] Yspan=[{p[:,1].min():6.2f},{p[:,1].max():6.2f}] | X@midY={compress(xs)} | Y@midX={compress(ys)}")

# Check horizontal planar faces (normal ~= +/-Z) to find exact floor/shelf/lip depths
fn = m0.face_normals
fc = m0.triangles_center
fa = m0.area_faces

print("\n=== MAJOR Z PLANES (area > 50 mm2) ===")
hz_mask = np.abs(fn[:,2]) > 0.99
z_rounded = np.round(fc[hz_mask, 2], 2)
z_areas = {}
z_norms = {}
for z, a, nz in zip(z_rounded, fa[hz_mask], fn[hz_mask, 2]):
    z_areas[z] = z_areas.get(z, 0.0) + a
    z_norms[z] = z_norms.get(z, 0.0) + a * np.sign(nz)
for z, a in sorted(z_areas.items()):
    if a > 30:
        d = "+Z (up/in)" if z_norms[z] > 0 else "-Z (down/out)"
        print(f"  Z={z:6.2f} mm : area={a:8.1f} mm2  normal={d}")

# Detect all features on the 4 outer walls by sampling 2D occupancy of triangles within 0.5mm of the exterior plane
def inspect_wall_occupancy(axis, val, sign_out, label):
    other = [i for i in range(3) if i != axis]
    # Use a fast raycast from outside ONLY across the plane with triangles near the wall
    # Even faster: filter faces whose normal points outward along sign_out OR are close to the wall!
    # Actually: a vertical/flat wall cutout is seen directly in the gap of triangles whose centers are within 0.35mm of val!
    near_mask = (np.abs(fc[:, axis] - val) < 0.35) & (fn[:, axis] * sign_out > 0.9)
    tris = m0.triangles[near_mask]
    # Rasterize triangles onto a 0.25mm grid
    a_max = m0.bounds[1][other[0]]
    b_max = m0.bounds[1][other[1]]
    step = 0.25
    na = int(np.ceil(a_max / step))
    nb = int(np.ceil(b_max / step))
    grid = np.zeros((na, nb), dtype=bool)
    # Use shapely or bounding box? No, proper point-in-tri for each tri's bbox (super fast in numpy!)
    for t in tris:
        a_pts = t[:, other[0]]
        b_pts = t[:, other[1]]
        ia0 = max(0, int(np.floor(a_pts.min() / step)))
        ia1 = min(na - 1, int(np.ceil(a_pts.max() / step)))
        ib0 = max(0, int(np.floor(b_pts.min() / step)))
        ib1 = min(nb - 1, int(np.ceil(b_pts.max() / step)))
        if ia1 < ia0 or ib1 < ib0:
            continue
        aa = (np.arange(ia0, ia1 + 1) + 0.5) * step
        bb = (np.arange(ib0, ib1 + 1) + 0.5) * step
        A, B = np.meshgrid(aa, bb, indexing='ij')
        x1, y1 = a_pts[0], b_pts[0]
        x2, y2 = a_pts[1], b_pts[1]
        x3, y3 = a_pts[2], b_pts[2]
        denom = ((y2 - y3)*(x1 - x3) + (x3 - x2)*(y1 - y3))
        if abs(denom) < 1e-12:
            continue
        l1 = ((y2 - y3)*(A - x3) + (x3 - x2)*(B - y3)) / denom
        l2 = ((y3 - y1)*(A - x3) + (x1 - x3)*(B - y3)) / denom
        l3 = 1.0 - l1 - l2
        inside = (l1 >= -1e-4) & (l2 >= -1e-4) & (l3 >= -1e-4)
        grid[ia0:ia1+1, ib0:ib1+1] |= inside

    # Crop 3mm from edges to avoid bevels/corner fillets
    margin_cells = int(np.round(2.5 / step))
    # For Z wall, crop 3mm from X,Y; for side walls, crop 2.5mm from X/Y and 1.0mm from Z
    if axis == 2:
        inner = grid[margin_cells:-margin_cells, margin_cells:-margin_cells]
        oa, ob = margin_cells * step, margin_cells * step
    else:
        inner = grid[margin_cells:-margin_cells, int(1.0/step):-int(1.0/step)]
        oa, ob = margin_cells * step, 1.0

    holes = ~inner
    labeled, ncomp = cc_label(holes)
    print(f"\n=== WALL {label} (solid coverage {inner.mean()*100:.1f}%) | {ncomp} openings ===")
    feats = []
    for cid in range(1, ncomp + 1):
        ia, ib = np.where(labeled == cid)
        if len(ia) < 12:
            continue
        amin = oa + ia.min() * step
        amax = oa + (ia.max() + 1) * step
        bmin = ob + ib.min() * step
        bmax = ob + (ib.max() + 1) * step
        area = len(ia) * step * step
        if (amax - amin) < 0.8 or (bmax - bmin) < 0.8:
            continue
        feats.append({
            "axis0_idx": other[0], "axis0_min": round(amin, 2), "axis0_max": round(amax, 2),
            "axis0_center": round((amin+amax)/2, 2), "axis0_size": round(amax-amin, 2),
            "axis1_idx": other[1], "axis1_min": round(bmin, 2), "axis1_max": round(bmax, 2),
            "axis1_center": round((bmin+bmax)/2, 2), "axis1_size": round(bmax-bmin, 2),
            "area_mm2": round(area, 2),
        })
        names = ['X', 'Y', 'Z']
        print(f"  Opening: {names[other[0]]}=[{amin:6.2f},{amax:6.2f}] (c={(amin+amax)/2:6.2f}, sz={amax-amin:5.2f}) | "
              f"{names[other[1]]}=[{bmin:5.2f},{bmax:5.2f}] (c={(bmin+bmax)/2:5.2f}, sz={bmax-bmin:4.2f}) | area={area:.1f}mm2")
    return feats

summary = {}
summary["X0"] = inspect_wall_occupancy(0, 0.0, -1, "X=0 (long edge 117mm)")
summary["X69"] = inspect_wall_occupancy(0, 69.0, +1, "X=69 (long edge 117mm)")
summary["Y0"] = inspect_wall_occupancy(1, 0.0, -1, "Y=0 (short edge 69mm)")
summary["Y117"] = inspect_wall_occupancy(1, 117.0, +1, "Y=117 (short edge 69mm)")
summary["Z0"] = inspect_wall_occupancy(2, 0.0, -1, "Z=0 (back exterior)")

# Corner fillet radius check at Z=9
sec9 = m0.section(plane_origin=[0, 0, 9.0], plane_normal=[0, 0, 1])
p9 = sec9.vertices[:, :2]
on_x0 = p9[np.abs(p9[:,0]) < 0.03]
on_y0 = p9[np.abs(p9[:,1]) < 0.03]
print(f"\n=== OUTER CORNER FILLET (Z=9) ===")
print(f"X=0 straight wall Y=[{on_x0[:,1].min():.2f}, {on_x0[:,1].max():.2f}] -> corner R ≈ {on_x0[:,1].min():.2f} mm")
print(f"Y=0 straight wall X=[{on_y0[:,0].min():.2f}, {on_y0[:,0].max():.2f}] -> corner R ≈ {on_y0[:,0].min():.2f} mm")

# Check inner PCB/display step dimensions via slices at Z=15.8 and Z=17.2
print("\n=== INNER CAVITY BOUNDARIES ===")
for zt in [4.0, 10.0, 14.5, 16.0, 16.5, 17.0, 17.5]:
    s = m0.section(plane_origin=[0, 0, zt], plane_normal=[0, 0, 1])
    if s is None: continue
    p = s.vertices[:, :2]
    # Inner points (excluding outer boundary within 0.2mm of 0, 69, 0, 117)
    inner = p[(p[:,0] > 0.5) & (p[:,0] < 68.5) & (p[:,1] > 0.5) & (p[:,1] < 116.5)]
    if len(inner) > 0:
        # Filter near center lines for crisp wall measurements
        ix = inner[np.abs(inner[:,1] - 58.5) < 5.0][:,0]
        iy = inner[np.abs(inner[:,0] - 34.5) < 5.0][:,1]
        xs_s = f"[{ix.min():.2f}, {ix.max():.2f}] (sz={ix.max()-ix.min():.2f})" if len(ix) else "n/a"
        ys_s = f"[{iy.min():.2f}, {iy.max():.2f}] (sz={iy.max()-iy.min():.2f})" if len(iy) else "n/a"
        print(f"  Z={zt:4.1f}: inner X={xs_s}, inner Y={ys_s}")

# Also measure the actual chamfer/fillet on the back exterior corner (Z=0..2)
print("\n=== BACK EDGE PROFILE (X=mid=34.5, Y near 0) ===")
sec_mid = m0.section(plane_origin=[34.5, 0, 0], plane_normal=[1, 0, 0])
if sec_mid is not None:
    pm = sec_mid.vertices[:, 1:] # Y, Z
    bot_edge = pm[(pm[:,0] < 5.0) & (pm[:,1] < 3.0)]
    if len(bot_edge):
        for y, z in sorted(np.unique(np.round(bot_edge, 2), axis=0))[:12]:
            print(f"  Y={y:5.2f}, Z={z:5.2f}")
    top_edge = pm[(pm[:,0] < 5.0) & (pm[:,1] > 15.0)]
    if len(top_edge):
        print("Front edge (Y near 0, Z>15):")
        for y, z in sorted(np.unique(np.round(top_edge, 2), axis=0))[:12]:
            print(f"  Y={y:5.2f}, Z={z:5.2f}")

# Check the screw boss positions & battery cavity in the back
print("\n=== STANDOFF / BOSS HEIGHTS (slice at Z=3.0) ===")
sec3 = m0.section(plane_origin=[0, 0, 3.0], plane_normal=[0, 0, 1])
if sec3 is not None:
    # print bounding box of interior loops via discrete_entities
    for i, ent in enumerate(sec3.discrete):
        bmin, bmax = ent.min(axis=0)[:2], ent.max(axis=0)[:2]
        sz = bmax - bmin
        print(f"  Loop {i}: X=[{bmin[0]:5.2f},{bmax[0]:5.2f}] Y=[{bmin[1]:6.2f},{bmax[1]:6.2f}] sz=({sz[0]:.2f}x{sz[1]:.2f})")

# Save JSON
out = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad\reference\sandmann_measurements.json")
with open(out, "w") as f:
    json.dump({"raw_bounds": m.bounds.tolist(), "extents": m.extents.tolist(), "volume_mm3": float(m.volume), "walls": summary}, f, indent=2)
print("\nSaved:", out)
