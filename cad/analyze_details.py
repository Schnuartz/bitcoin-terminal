import numpy as np
import trimesh
import json
from pathlib import Path

REF_STL = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad\reference\sandmann_case_cover.stl")
m = trimesh.load(str(REF_STL))
v0 = m.vertices - m.bounds[0]
m0 = trimesh.Trimesh(vertices=v0, faces=m.faces, process=False)

print("=== INNER WALLS AT Z=10 (exact X=mid & Y=mid cross sections) ===")
# Cross section at Y=30 (away from buttons/SD) perpendicular to Y
sx = m0.section(plane_origin=[0, 30.0, 0], plane_normal=[0, 1, 0])
px = sx.vertices[:, [0, 2]] # X, Z
print("Slice Y=30 (X,Z) around Z=10:")
b = px[(px[:,1] > 9.0) & (px[:,1] < 11.0)]
print("  X coords:", np.sort(np.unique(np.round(b[:,0], 2))))
print("Slice Y=30 (X,Z) around Z=17.2 (front rim):")
b17 = px[(px[:,1] > 17.0) & (px[:,1] < 17.5)]
print("  X coords:", np.sort(np.unique(np.round(b17[:,0], 2))))

# Cross section at X=34.5 perpendicular to X
sy = m0.section(plane_origin=[34.5, 0, 0], plane_normal=[1, 0, 0])
py = sy.vertices[:, [1, 2]] # Y, Z
print("Slice X=34.5 (Y,Z) around Z=10:")
b = py[(py[:,1] > 9.0) & (py[:,1] < 11.0)]
print("  Y coords:", np.sort(np.unique(np.round(b[:,0], 2))))
print("Slice X=34.5 (Y,Z) around Z=17.2 (front rim):")
b17 = py[(py[:,1] > 17.0) & (py[:,1] < 17.5)]
print("  Y coords:", np.sort(np.unique(np.round(b17[:,0], 2))))

print("\n=== FRONT GLASS RECESS STEP (Y=30, X near 0, Z=15..18) ===")
c = px[(px[:,0] < 6.0) & (px[:,1] > 15.0)]
pts = np.unique(np.round(c, 2), axis=0)
for row in pts[np.lexsort((pts[:,0], pts[:,1]))]:
    print(f"  X={row[0]:5.2f}, Z={row[1]:5.2f}")

print("\n=== BACK EXTERIOR BEVEL/CHAMFER (Y=30, X near 0, Z=0..3) ===")
c2 = px[(px[:,0] < 6.0) & (px[:,1] < 3.0)]
pts2 = np.unique(np.round(c2, 2), axis=0)
for row in pts2[np.lexsort((pts2[:,0], pts2[:,1]))]:
    print(f"  X={row[0]:5.2f}, Z={row[1]:5.2f}")

print("\n=== RIGHT SHORT EDGE Y=0: USB-C CUTOUT DETAILS (faces pointing in Y) ===")
# Check Z slices along Y=0 wall (Y in [0, 3.5])
usb_verts = v0[(v0[:,1] < 3.0) & (v0[:,0] > 15) & (v0[:,0] < 55) & (v0[:,2] > 2) & (v0[:,2] < 15)]
print("Inner vs outer Y=0 USB cutout bounds (all X in 15..55, Z in 2..15):")
for label, x0, x1 in [("USB-C #1", 18, 34.5), ("USB-C #2", 34.5, 52)]:
    # Inner narrowest passage (at Y=2.5..3.0)
    inner_m = (v0[:,1] > 1.8) & (v0[:,1] < 3.1) & (v0[:,0] > x0) & (v0[:,0] < x1) & (v0[:,2] > 3) & (v0[:,2] < 14)
    # Outer chamfer mouth (Y < 0.2)
    outer_m = (v0[:,1] < 0.2) & (v0[:,0] > x0) & (v0[:,0] < x1) & (v0[:,2] > 3) & (v0[:,2] < 14)
    iv = v0[inner_m]
    ov = v0[outer_m]
    print(f"  {label}:")
    print(f"    inner throat (Y=1.8..3.1): X=[{iv[:,0].min():.2f}, {iv[:,0].max():.2f}] (w={iv[:,0].max()-iv[:,0].min():.2f}, c={(iv[:,0].min()+iv[:,0].max())/2:.2f}), Z=[{iv[:,2].min():.2f}, {iv[:,2].max():.2f}] (h={iv[:,2].max()-iv[:,2].min():.2f}, c={(iv[:,2].min()+iv[:,2].max())/2:.2f})")
    if len(ov):
        print(f"    outer face   (Y<0.2):      X=[{ov[:,0].min():.2f}, {ov[:,0].max():.2f}] (w={ov[:,0].max()-ov[:,0].min():.2f}, c={(ov[:,0].min()+ov[:,0].max())/2:.2f}), Z=[{ov[:,2].min():.2f}, {ov[:,2].max():.2f}] (h={ov[:,2].max()-ov[:,2].min():.2f}, c={(ov[:,2].min()+ov[:,2].max())/2:.2f})")

print("\n=== TOP LONG EDGE X=69: 3 BUTTONS + microSD EXACT POSITIONS ===")
# Slice X=67.5 (mid-wall) to get exact hole shapes in (Y, Z)
sx67 = m0.section(plane_origin=[67.5, 0, 0], plane_normal=[1, 0, 0])
if sx67:
    for i, ent in enumerate(sx67.discrete):
        bmin, bmax = ent.min(axis=0)[1:], ent.max(axis=0)[1:]
        sz = bmax - bmin
        if sz[0] < 100: # ignore outer rectangle loop
            print(f"  Hole {i}: Y=[{bmin[0]:6.2f}, {bmax[0]:6.2f}] (c={(bmin[0]+bmax[0])/2:6.2f}, w={sz[0]:5.2f}) | Z=[{bmin[1]:5.2f}, {bmax[1]:5.2f}] (c={(bmin[1]+bmax[1])/2:5.2f}, h={sz[1]:4.2f})")

print("\n=== SCREW BOSSES & BACK OPENING (slice Z=4.0) ===")
sz4 = m0.section(plane_origin=[0, 0, 4.0], plane_normal=[0, 0, 1])
if sz4:
    for i, ent in enumerate(sz4.discrete):
        bmin, bmax = ent.min(axis=0)[:2], ent.max(axis=0)[:2]
        sz = bmax - bmin
        if sz[0] < 60 and sz[1] < 100:
            print(f"  Z=4 Loop {i}: X=[{bmin[0]:5.2f}, {bmax[0]:5.2f}] (c={(bmin[0]+bmax[0])/2:5.2f}, sz={sz[0]:5.2f}) | Y=[{bmin[1]:6.2f}, {bmax[1]:6.2f}] (c={(bmin[1]+bmax[1])/2:6.2f}, sz={sz[1]:5.2f})")

print("\n=== SCREW COUNTERSINK / HOLE CENTERS (slice Z=0.1) ===")
sz0 = m0.section(plane_origin=[0, 0, 0.1], plane_normal=[0, 0, 1])
if sz0:
    for i, ent in enumerate(sz0.discrete):
        bmin, bmax = ent.min(axis=0)[:2], ent.max(axis=0)[:2]
        sz = bmax - bmin
        if sz[0] < 60 and sz[1] < 100:
            print(f"  Z=0.1 Loop {i}: X=[{bmin[0]:5.2f}, {bmax[0]:5.2f}] (c={(bmin[0]+bmax[0])/2:5.2f}, sz={sz[0]:5.2f}) | Y=[{bmin[1]:6.2f}, {bmax[1]:6.2f}] (c={(bmin[1]+bmax[1])/2:6.2f}, sz={sz[1]:5.2f})")

print("\n=== BACK WALL THICKNESS & INNER FLOOR Z ===")
# Measure boss top Z height
boss_top = m0.triangles_center[(np.abs(m0.face_normals[:,2] - 1.0) < 0.01) & (m0.triangles_center[:,2] > 2.0) & (m0.triangles_center[:,2] < 16.0)]
if len(boss_top):
    vals, cnts = np.unique(np.round(boss_top[:,2], 2), return_counts=True)
    for v_, c_ in zip(vals, cnts):
        if c_ >= 4:
            print(f"  Horizontal upward face at Z={v_:5.2f} mm ({c_} tris)")
print("\n=== CHECK X=0 (BOTTOM LONG EDGE) IS 100% CLEAN ===")
on_x0_face = m0.triangles_center[(m0.triangles_center[:,0] < 0.1) & (m0.face_normals[:,0] < -0.9)]
print(f"  X=0 outer flat face count: {len(on_x0_face)}, area: {m0.area_faces[(m0.triangles_center[:,0] < 0.1) & (m0.face_normals[:,0] < -0.9)].sum():.1f} mm2")
# Compare with theoretical flat area of (117 - 2*1.7) * (18 - 1.5 - 0.3)
print(f"  Expected solid wall area (~113.6 x 16.2): {113.6 * 16.2:.1f} mm2")
print("\n=== CHECK Y=117 (LEFT SHORT EDGE) IS 100% CLEAN ===")
on_y117_face = m0.triangles_center[(m0.triangles_center[:,1] > 116.9) & (m0.face_normals[:,1] > 0.9)]
print(f"  Y=117 outer flat face count: {len(on_y117_face)}, area: {m0.area_faces[(m0.triangles_center[:,1] > 116.9) & (m0.face_normals[:,1] > 0.9)].sum():.1f} mm2")
print(f"  Expected solid wall area (~65.6 x 16.2): {65.6 * 16.2:.1f} mm2")

# Save exact summary
summary = {
    "landscape_width_mm": 117.0,
    "landscape_height_mm": 69.0,
    "thickness_mm": 18.0,
    "orientation_mapping_from_stl_shifted": {
        "landscape_X_left_to_right": "117.0 - Y_shifted (Y=117 is LEFT edge, Y=0 is RIGHT edge with dual USB-C!)",
        "landscape_Y_bottom_to_top": "X_shifted (X=0 is clean flat BOTTOM edge, X=69 is TOP edge with 3 buttons + microSD!)",
        "landscape_Z_back_to_front": "Z_shifted (Z=0 is BACK face with screw holes + big rear circular cutout, Z=18 is FRONT display glass rim!)",
        "verify_right_hand_rule": "det([[0,-1,0],[1,0,0],[0,0,1]]) = +1 (proper rotation +90 deg around Z!)"
    }
}
print("\nOrientation check:")
print(json.dumps(summary, indent=2))
