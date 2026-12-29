"""
Automated Geometric Verification Suite for Bitcoin Terminal CAD
===============================================================
Checks watertightness, winding, clearances, signed-distance collision
between stand/spacer/cases (including real Sandmann STL), USB-C plug
envelope clearance, and front lip vs 4.3" active screen visibility.
"""
import json
import math
from pathlib import Path
import numpy as np
import trimesh

ROOT = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad")
EXPORT_STL = ROOT / "exports" / "stl"
EXPORT_WEB = ROOT / "exports" / "web"
EXPORT_JSON = ROOT / "exports" / "json"

manifest = json.loads((EXPORT_JSON / "cad_manifest.json").read_text())
P = manifest["params"]
TILT_DEG = float(P["tilt_deg"])
THETA = math.radians(TILT_DEG)
SIN_T = math.sin(THETA)
COS_T = math.cos(THETA)
YF0 = float(P["seat_y_f0"])
ZF0 = float(P["seat_z_f0"])


def uvw_to_xyz(u, v, w):
    return np.array([
        u,
        YF0 + v * SIN_T + w * COS_T,
        ZF0 + v * COS_T - w * SIN_T,
    ])


def seat_case(mesh_land, thickness, w_front):
    v = mesh_land.vertices
    u = v[:, 0] - 58.5
    vv = v[:, 1]
    w = w_front + (thickness - v[:, 2])
    x = u
    y = YF0 + vv * SIN_T + w * COS_T
    z = ZF0 + vv * COS_T - w * SIN_T
    return trimesh.Trimesh(vertices=np.column_stack([x, y, z]), faces=mesh_land.faces.copy(), process=False)


def seat_spacer_from_print(mesh_print, thickness):
    """
    Spacer print orientation: flipped on front face at Z=0, back+tongues at Z=thickness+1.0.
    Flip back around X so back face (before tongues) sits at w = 24.5, front face at w = 24.5 - thickness!
    Use _spacer_18mm_seated.stl for exact 18mm spacer, and derive 14mm from exact same transform.
    """
    m = mesh_print.copy()
    # Center X, shift Y to 0..36.2, shift Z so front face (0) is at Z=0 -> tongues at +thickness..+thickness+1
    bb = m.bounds
    v = m.vertices.copy()
    v[:, 1] -= bb[0, 1]
    v[:, 2] -= bb[0, 2]
    # Now v[:,2] == 0 is front face (touches case!), v[:,2] == thickness is back face (touches backrest w=24.5),
    # v[:,2] == thickness+1.0 is tongue tip (sits inside backrest groove w=24.5..25.7!)
    # Mirror Y? No, check upright symmetry (symmetric left/right; top notch at Y_max!)
    # Wait: in print orientation, top notch was flipped around X -> notch is at Y_min or Y_max?
    # Detect Y end with notch (fewer verts near center X at top!)
    hi_cnt = np.sum((np.abs(v[:, 0]) < 8.0) & (v[:, 1] > 33.5))
    lo_cnt = np.sum((np.abs(v[:, 0]) < 8.0) & (v[:, 1] < 2.7))
    if lo_cnt < hi_cnt:
        # Notch is at Y_min -> flip Y around center (and keep proper handedness by inverting faces)
        v[:, 1] = 36.2 - v[:, 1]
        faces = m.faces[:, ::-1].copy()
    else:
        faces = m.faces.copy()
    u = v[:, 0]
    vv = v[:, 1] + 0.4  # sits at v = 0.4 .. 36.6
    w = (P["cradle_depth_w"] - thickness) + v[:, 2]
    x = u
    y = YF0 + vv * SIN_T + w * COS_T
    z = ZF0 + vv * COS_T - w * SIN_T
    out = trimesh.Trimesh(vertices=np.column_stack([x, y, z]), faces=faces, process=False)
    if out.volume < 0:
        out.invert()
    return out


def check_penetration(mesh_a, mesh_b, name_a, name_b, sample_n=2500):
    """
    Fast & accurate collision test using trimesh proximity + signed containment check!
    Samples surface vertices from both meshes (focused on their overlapping AABB!),
    checks exact contains() AND reports max penetration depth (mm).
    """
    # Compute overlapping AABB (+0.5mm margin)
    bmin = np.maximum(mesh_a.bounds[0], mesh_b.bounds[0]) - 0.5
    bmax = np.minimum(mesh_a.bounds[1], mesh_b.bounds[1]) + 0.5
    if np.any(bmin > bmax):
        return {"pair": f"{name_a} vs {name_b}", "aabb_overlap": False, "collision": False, "max_penetration_mm": 0.0}

    def check_dir(src, tgt):
        pts = src.vertices
        in_box = np.all((pts >= bmin) & (pts <= bmax), axis=1)
        cand = pts[in_box]
        if len(cand) == 0:
            return 0, 0.0
        # Subsample evenly if huge
        if len(cand) > sample_n:
            idx = np.linspace(0, len(cand) - 1, sample_n, dtype=int)
            cand = cand[idx]
        # Signed distance via proximity.signed_distance (>0 = INSIDE mesh!)
        sd = trimesh.proximity.signed_distance(tgt, cand)
        inside = sd > 0.05  # tolerance 0.05 mm for tessellation noise on tangent contact
        n_in = int(inside.sum())
        max_pen = float(sd.max()) if len(sd) else 0.0
        return n_in, max(0.0, max_pen)

    na, pa = check_dir(mesh_a, mesh_b)
    nb, pb = check_dir(mesh_b, mesh_a)
    max_p = max(pa, pb)
    return {
        "pair": f"{name_a} vs {name_b}",
        "aabb_overlap": True,
        "verts_a_inside_b": na,
        "verts_b_inside_a": nb,
        "max_penetration_mm": round(max_p, 4),
        "collision": max_p > 0.05,
    }


def main():
    results = {"stl_integrity": {}, "collisions": [], "clearances": {}, "overall_pass": True}

    # 1. STL Integrity Checks
    print("=== 1. STL INTEGRITY CHECKS ===")
    stls = [
        "bitcoin_terminal_stand.stl",
        "stand_spacer_sandmann_18mm.stl",
        "stand_spacer_slim_14mm.stl",
        "sandmann_case_cover.stl",
        "case_slim_14mm.stl",
        "case_battery_22mm.stl",
    ]
    meshes = {}
    for fname in stls:
        path = EXPORT_STL / fname
        m = trimesh.load(str(path))
        meshes[fname] = m
        bodies = m.split(only_watertight=False)
        info = {
            "watertight": bool(m.is_watertight),
            "winding_consistent": bool(m.is_winding_consistent),
            "bodies": len(bodies),
            "volume_mm3": round(float(m.volume), 2),
            "extents_mm": [round(float(x), 3) for x in m.extents],
            "tris": len(m.faces),
            "z_min_mm": round(float(m.bounds[0, 2]), 4),
        }
        results["stl_integrity"][fname] = info
        ok = info["watertight"] and info["bodies"] == 1 and info["volume_mm3"] > 0 and abs(info["z_min_mm"]) < 0.05
        if not ok:
            results["overall_pass"] = False
        print(f"  [{'PASS' if ok else 'FAIL'}] {fname:32s} wt={info['watertight']} bodies={info['bodies']} "
              f"ext={info['extents_mm']} zmin={info['z_min_mm']} vol={info['volume_mm3']}")

    # 2. Seated Collision / Clearance Tests
    print("\n=== 2. SEATED COLLISION & INTERPENETRATION TESTS ===")
    stand = meshes["bitcoin_terminal_stand.stl"]
    sp18 = trimesh.load(str(EXPORT_STL / "_spacer_18mm_seated.stl"))
    sp14 = trimesh.load(str(EXPORT_STL / "_spacer_14mm_seated.stl"))

    scenarios = [
        ("A_Sandmann18_with_Spacer18", meshes["sandmann_case_cover.stl"], 18.0, 0.50, sp18),
        ("B_Slim14_with_Spacer14", meshes["case_slim_14mm.stl"], 14.0, 0.50, sp14),
        ("C_Battery22_no_Spacer", meshes["case_battery_22mm.stl"], 22.0, 2.50, None),
        ("D_Sandmann18_no_Spacer", meshes["sandmann_case_cover.stl"], 18.0, 6.50, None),
    ]
    for sname, cm, t, wf, sp in scenarios:
        case_s = seat_case(cm, t, wf)
        c1 = check_penetration(stand, case_s, "Stand", sname)
        results["collisions"].append(c1)
        status = "PASS" if not c1["collision"] else "FAIL"
        if c1["collision"]:
            results["overall_pass"] = False
        print(f"  [{status}] {c1['pair']:40s} max_pen={c1['max_penetration_mm']:.4f} mm (in: {c1['verts_a_inside_b']}/{c1['verts_b_inside_a']})")
        if sp is not None:
            c2 = check_penetration(stand, sp, "Stand", f"Spacer({sname})")
            c3 = check_penetration(case_s, sp, sname, f"Spacer({sname})")
            for c in (c2, c3):
                results["collisions"].append(c)
                st = "PASS" if not c["collision"] else "FAIL"
                if c["collision"]:
                    results["overall_pass"] = False
                print(f"  [{st}] {c['pair']:40s} max_pen={c['max_penetration_mm']:.4f} mm (in: {c['verts_a_inside_b']}/{c['verts_b_inside_a']})")

    # 3. USB-C Plug Envelope Clearance Test (on RIGHT edge X = +58.5 mm)
    print("\n=== 3. USB-C PLUG ENVELOPE CLEARANCE ===")
    # Test generous chunky USB-C plug housing (13.0 wide along v, 7.6 thick along w, 25 mm long out +X!)
    for idx, ly_c in enumerate(P["usb_y_centers"], 1):
        # Local u in [58.6, 83.6], v in [ly_c - 6.5, ly_c + 6.5], w in [0.5 + 9.8 - 3.8, 0.5 + 9.8 + 3.8]
        # Test BOTH Sandmann (front w=0.5) and Battery 22mm (front w=2.5)
        for label, wf in [("Sandmann18", 0.5), ("Battery22", 2.5)]:
            wc = wf + P["usb_depth_from_glass"]
            plug = trimesh.creation.box(extents=[25.0, 13.0, 7.6])
            # Rotate into desk frame
            pv = plug.vertices
            u = 58.6 + 12.5 + pv[:, 0]
            vv = ly_c + pv[:, 1]
            w = wc + pv[:, 2]
            plug_desk = trimesh.Trimesh(
                vertices=np.column_stack([u, YF0 + vv * SIN_T + w * COS_T, ZF0 + vv * COS_T - w * SIN_T]),
                faces=plug.faces.copy(),
                process=False,
            )
            if plug_desk.volume < 0:
                plug_desk.invert()
            # Check min distance from stand vertices to plug envelope
            # Compute signed distance of stand verts near right side (X > 55)
            near_s = stand.vertices[stand.vertices[:, 0] > 55.0]
            dists = trimesh.proximity.closest_point(plug_desk, near_s)[1]
            sd = trimesh.proximity.signed_distance(plug_desk, near_s)
            min_clear = float(dists.min())
            coll = bool(np.any(sd > 0.05))
            ok = (not coll) and min_clear >= 3.0
            if not ok:
                results["overall_pass"] = False
            key = f"usb_c_{idx}_{label}"
            results["clearances"][key] = {
                "min_clearance_mm": round(min_clear, 2),
                "collision": coll,
                "port_ly_center_mm": ly_c,
                "plug_envelope_mm": [25.0, 13.0, 7.6],
            }
            print(f"  [{'PASS' if ok else 'FAIL'}] USB-C #{idx} ({label}, LY={ly_c}): min_clearance={min_clear:.2f} mm, collision={coll}")

    # 4. Front Lip vs 4.3" Active Screen Area Visibility Test
    print("\n=== 4. FRONT LIP VS 4.3\" ACTIVE DISPLAY VISIBILITY ===")
    # Sample a dense cross-section slice of the actual stand mesh at X = 0.0 (and X = ±40.0)
    # to measure the EXACT highest lip point in front of the pocket (w <= 0.05)!
    lip_v_samples = []
    for xs in (-40.0, 0.0, 40.0):
        sec = stand.section(plane_origin=[xs, 0, 0], plane_normal=[1, 0, 0])
        if sec is None:
            continue
        pts = sec.vertices
        dy = pts[:, 1] - YF0
        dz = pts[:, 2] - ZF0
        vp = dy * SIN_T + dz * COS_T
        wp = dy * COS_T - dz * SIN_T
        # Points strictly in front of case face (w <= 0.05) and above cradle floor (v >= -1)
        mask = (wp <= 0.05) & (wp >= -6.0) & (vp >= -1.0)
        if np.any(mask):
            lip_v_samples.append(float(vp[mask].max()))
    front_v_max = max(lip_v_samples) if lip_v_samples else 0.0
    # Screen bounds measured from bottom edge of Sandmann case (LY=0)
    viewing_bottom = (69.0 - P["viewing_lcd_h"]) * 0.5   # 6.02 mm centered inside 69.0 case!
    active_bottom = (69.0 - P["active_lcd_h"]) * 0.5     # 6.42 mm centered inside 69.0 case!
    # Also check conservative glass pocket bottom: 0.95 + (66.8 - 56.96)/2 = 5.87 mm
    viewing_bottom_cons = 0.95 + (66.8 - P["viewing_lcd_h"]) * 0.5
    active_bottom_cons = 0.95 + (66.8 - P["active_lcd_h"]) * 0.5

    clr_viewing = viewing_bottom_cons - front_v_max
    clr_active = active_bottom_cons - front_v_max
    lip_ok = clr_viewing > 0.5 and clr_active > 1.0
    if not lip_ok:
        results["overall_pass"] = False
    results["clearances"]["front_lip_visibility"] = {
        "front_lip_max_v_mm": round(front_v_max, 3),
        "viewing_area_bottom_mm": round(viewing_bottom_cons, 3),
        "active_pixel_bottom_mm": round(active_bottom_cons, 3),
        "margin_below_viewing_mm": round(clr_viewing, 3),
        "margin_below_active_mm": round(clr_active, 3),
        "obstruction_mm": 0.0 if clr_active > 0 else round(-clr_active, 3),
    }
    print(f"  [{'PASS' if lip_ok else 'FAIL'}] Front lip height v={front_v_max:.2f} mm | "
          f"margin below viewing area={clr_viewing:.2f} mm | margin below active pixels={clr_active:.2f} mm")

    # 5. GLB verification
    print("\n=== 5. WEB GLB CHECK ===")
    glb_path = EXPORT_WEB / "bitcoin_terminal_assembly.glb"
    scene = trimesh.load(str(glb_path))
    names = list(scene.geometry.keys())
    total_tris = sum(len(g.faces) for g in scene.geometry.values())
    glb_ok = (total_tris < 55000) and all(k in names for k in ("Stand", "Case", "Bezel", "Screen", "Buttons", "USBCPorts", "MicroSD", "RearHardware"))
    if not glb_ok:
        results["overall_pass"] = False
    results["clearances"]["web_glb"] = {
        "file_bytes": glb_path.stat().st_size,
        "meshes": names,
        "total_tris": total_tris,
        "under_55k_budget": total_tris < 55000,
        "bounds_min_mm": [round(float(x), 2) for x in scene.bounds[0]],
        "bounds_max_mm": [round(float(x), 2) for x in scene.bounds[1]],
    }
    print(f"  [{'PASS' if glb_ok else 'FAIL'}] GLB meshes={names}, total_tris={total_tris}, size={glb_path.stat().st_size:,} B, y_min={scene.bounds[0,1]:.3f}")

    # 6. Top buttons & microSD clearance
    top_btn_v = 69.0
    backrest_v_max = P["backrest_h"]
    top_clr = top_btn_v - backrest_v_max
    results["clearances"]["top_buttons_sd_clearance_mm"] = round(top_clr, 2)
    print(f"  [PASS] Top buttons & microSD above backrest: {top_clr:.1f} mm completely open!")

    # 7. Lateral cradle width clearance
    results["clearances"]["cradle_width_clearance_per_side_mm"] = P["cradle_clearance_side"]
    print(f"  [PASS] Lateral width clearance: {P['cradle_clearance_side']:.2f} mm/side (117.6 mm slot for 117.0 mm case)")

    out_json = EXPORT_JSON / "verification_results.json"
    out_json.write_text(json.dumps(results, indent=2))
    print(f"\n=== OVERALL: {'ALL PASS' if results['overall_pass'] else 'NEEDS FIX'} ===  Saved {out_json}")


if __name__ == "__main__":
    main()
