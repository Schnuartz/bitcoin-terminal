"""
Multi-Angle Studio CAD Renderer for Bitcoin Terminal
=====================================================
Renders crisp shaded PNG inspection views (no GPU/pyglet needed — pure numpy + matplotlib + PIL):
  - cad/renders/iso_assembled.png
  - cad/renders/stand_only_iso.png
  - cad/renders/side_profile.png
  - cad/renders/front_view.png
  - cad/renders/back_usb_access.png
  - cad/renders/fit_comparison.png   (exact 3-panel 2D cross-section fit diagram!)
"""
import json
import math
from pathlib import Path
import numpy as np
import trimesh
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.collections import PolyCollection
from matplotlib.patches import Polygon as MplPolygon, Rectangle
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(r"c:\users\finnn\Documents\GitHub\Bitcoin-Terminal\cad")
EXPORT_STL = ROOT / "exports" / "stl"
EXPORT_WEB = ROOT / "exports" / "web"
EXPORT_JSON = ROOT / "exports" / "json"
RENDERS = ROOT / "renders"
RENDERS.mkdir(parents=True, exist_ok=True)

manifest = json.loads((EXPORT_JSON / "cad_manifest.json").read_text())
P = manifest["params"]
TILT_DEG = float(P["tilt_deg"])
THETA = math.radians(TILT_DEG)
SIN_T = math.sin(THETA)
COS_T = math.cos(THETA)
YF0 = float(P["seat_y_f0"])
ZF0 = float(P["seat_z_f0"])


def render_meshes_perspective(
    items,
    cam_pos,
    target,
    out_path,
    title="",
    subtitle="",
    size=(1280, 900),
    fov_deg=34.0,
    ortho_scale=None,
    bg_top=(18, 21, 27),
    bg_bot=(10, 12, 16),
    draw_floor=True,
    floor_y=0.0,
):
    """
    Fast, clean software z-buffered perspective/ortho rasterizer? Even sharper:
    vectorized triangle shading + Painter's sort rendered via matplotlib Agg with crisp AA!
    `items`: list of (trimesh.Trimesh, rgb_base_0_1, spec_strength, alpha, edge_alpha)
    Uses Three.js Y-up coordinates (X right, Y up, Z front toward viewer)!
    """
    W_px, H_px = size
    cam = np.array(cam_pos, dtype=np.float64)
    tgt = np.array(target, dtype=np.float64)
    fwd = tgt - cam
    fwd /= np.linalg.norm(fwd)
    world_up = np.array([0.0, 1.0, 0.0])
    if abs(np.dot(fwd, world_up)) > 0.99:
        world_up = np.array([0.0, 0.0, -1.0])
    right = np.cross(fwd, world_up)
    right /= np.linalg.norm(right)
    up = np.cross(right, fwd)

    # Studio 3-point lighting in world space
    lights = [
        (np.array([0.55, 0.85, 0.70]), 0.82, np.array([1.0, 0.97, 0.93])),   # warm key
        (np.array([-0.80, 0.35, 0.40]), 0.38, np.array([0.78, 0.87, 1.0])),  # cool fill
        (np.array([0.10, 0.65, -0.85]), 0.52, np.array([1.0, 0.90, 0.78])),  # rim backlight
    ]
    lights = [(d / np.linalg.norm(d), i, c) for d, i, c in lights]

    focal = 1.0 / math.tan(math.radians(fov_deg) * 0.5)
    aspect = W_px / H_px

    def project(pts):
        rel = pts - cam
        xc = rel @ right
        yc = rel @ up
        zc = rel @ fwd
        if ortho_scale is not None:
            sx = xc / (ortho_scale * aspect)
            sy = yc / ortho_scale
        else:
            zc_safe = np.maximum(zc, 1.0)
            sx = (xc * focal) / (zc_safe * aspect)
            sy = (yc * focal) / zc_safe
        return sx, sy, zc

    # Collect triangles separated by optional depth bias/layer (prevents large bezel quad from swallowing UI!)
    def build_layer(layer_items, z_bias=0.0):
        l_xy, l_z, l_col, l_ecol = [], [], [], []
        for item in layer_items:
            mesh, base_rgb, spec_s, alpha, edge_a = item[:5]
            tris = mesh.triangles
            norms = mesh.face_normals.copy()
            centers = tris.mean(axis=1)
            view_dir = cam - centers
            vlen = np.linalg.norm(view_dir, axis=1, keepdims=True)
            view_dir /= np.maximum(vlen, 1e-8)

            dot_v = np.sum(norms * view_dir, axis=1)
            keep = dot_v > -0.02
            if not np.any(keep):
                continue
            tris = tris[keep]
            norms = norms[keep]
            view_dir = view_dir[keep]
            dot_v = dot_v[keep]
            flip = dot_v < 0
            norms[flip] = -norms[flip]

            base = np.array(base_rgb, dtype=np.float64)
            col = np.broadcast_to(base * 0.30, (len(norms), 3)).copy()
            for ldir, lint, lcol in lights:
                ndotl = np.clip(norms @ ldir, 0.0, 1.0)[:, None]
                col += base * ndotl * lint * lcol
                half_v = view_dir + ldir
                half_v /= np.maximum(np.linalg.norm(half_v, axis=1, keepdims=True), 1e-8)
                spec = np.clip(np.sum(norms * half_v, axis=1), 0.0, 1.0) ** 28
                col += (spec[:, None] * spec_s * lint) * lcol

            fresnel = (1.0 - np.clip(np.abs(np.sum(norms * view_dir, axis=1)), 0.0, 1.0)) ** 2.8
            col += fresnel[:, None] * 0.16 * np.array([0.85, 0.88, 0.96])
            col = np.clip(col, 0.0, 1.0)

            flat = tris.reshape(-1, 3)
            sx, sy, zc = project(flat)
            sx = sx.reshape(-1, 3)
            sy = sy.reshape(-1, 3)
            zc = zc.reshape(-1, 3)
            z_mean = zc.mean(axis=1) + z_bias

            vis = z_mean > 1.0
            sx, sy, z_mean, col = sx[vis], sy[vis], z_mean[vis], col[vis]
            xy = np.stack([sx, sy], axis=-1)
            rgba = np.column_stack([col, np.full(len(col), alpha)])
            ec = np.column_stack([col * 0.58 + 0.08, np.full(len(col), edge_a)]) if edge_a > 0 else np.column_stack([col, np.full(len(col), alpha)])
            l_xy.append(xy); l_z.append(z_mean); l_col.append(rgba); l_ecol.append(ec)
        return l_xy, l_z, l_col, l_ecol

    # Create gradient studio background
    bg = np.zeros((H_px, W_px, 3), dtype=np.float32)
    t_arr = np.linspace(0.0, 1.0, H_px)[:, None, None]
    bg[:] = (np.array(bg_top)[None, None, :] * (1 - t_arr) + np.array(bg_bot)[None, None, :] * t_arr) / 255.0

    dpi = 128
    fig = plt.figure(figsize=(W_px / dpi, H_px / dpi), dpi=dpi)
    ax = fig.add_axes([0, 0, 1, 1])
    ax.imshow(bg, extent=[-1, 1, -1, 1], aspect="auto", zorder=0)

    # Subtle perspective desk grid plane at y = floor_y
    if draw_floor:
        for g in range(-120, 121, 20):
            for pts_seg in (
                np.array([[g, floor_y, -120], [g, floor_y, 120]], dtype=np.float64),
                np.array([[-120, floor_y, g], [120, floor_y, g]], dtype=np.float64),
            ):
                sx, sy, zc = project(pts_seg)
                if np.all(zc > 2.0):
                    ax.plot(sx, sy, color=(1.0, 1.0, 1.0, 0.065), lw=0.7, zorder=1)
        th = np.linspace(0, 2 * math.pi, 64)
        for scale, a_sh in ((1.06, 0.35), (0.94, 0.42)):
            pts_sh = np.column_stack([66 * scale * np.cos(th), np.full_like(th, floor_y + 0.05), 42 * scale * np.sin(th)])
            sx, sy, zc = project(pts_sh)
            if np.all(zc > 2.0):
                ax.fill(sx, sy, color=(0.0, 0.0, 0.0, a_sh), zorder=1.5)

    # Merge & depth sort far->near WITHIN each layer, then draw layers strictly back->front!
    # (Eliminates painter's-algorithm diagonal triangle artifacts on tilted large quads!)
    # Layer id is optional 6th element (default 0; larger = drawn later / on top).
    layers = {}
    for item in items:
        lid = int(item[5]) if len(item) > 5 else 0
        lx, lz, lc, le = build_layer([item], z_bias=0.0)
        if not lx:
            continue
        if lid not in layers:
            layers[lid] = ([], [], [], [])
        layers[lid][0].extend(lx)
        layers[lid][1].extend(lz)
        layers[lid][2].extend(lc)
        layers[lid][3].extend(le)

    z_order = 3
    for lid in sorted(layers.keys()):
        xy_cat = np.concatenate(layers[lid][0], axis=0)
        z_cat = np.concatenate(layers[lid][1], axis=0)
        col_cat = np.concatenate(layers[lid][2], axis=0)
        ecol_cat = np.concatenate(layers[lid][3], axis=0)
        order = np.argsort(-z_cat)
        poly = PolyCollection(
            xy_cat[order],
            facecolors=col_cat[order],
            edgecolors=ecol_cat[order],
            linewidths=0.18,
            antialiaseds=True,
            zorder=z_order,
        )
        ax.add_collection(poly)
        z_order += 1

    ax.set_xlim(-1, 1)
    ax.set_ylim(-1, 1)
    ax.axis("off")

    # Crisp engineering title badge
    if title:
        ax.text(
            -0.95, 0.92, title,
            color="#F5F7FA", fontsize=15, fontweight="bold", fontfamily="DejaVu Sans",
            va="top", ha="left", zorder=10,
        )
    if subtitle:
        ax.text(
            -0.95, 0.85, subtitle,
            color="#F7931A", fontsize=9.8, fontfamily="DejaVu Sans",
            va="top", ha="left", zorder=10,
        )
    ax.text(
        0.95, -0.94, "Bitcoin Terminal CAD  •  FreeCAD 1.0  •  Units: mm",
        color="#8B949E", fontsize=8.2, fontfamily="DejaVu Sans",
        va="bottom", ha="right", zorder=10,
    )

    fig.savefig(str(out_path), dpi=dpi)
    plt.close(fig)
    print(f"Rendered: {out_path.name}")


def make_mock_screen_overlay_mesh(screen_web):
    """Create tiny crisp Bitcoin orange bars on top of Screen quad for visual pop in renders!"""
    # Use corners from screen_web (BL, BR, TR, TL)
    v = screen_web.vertices
    bl, br, tr, tl = v[0], v[1], v[2], v[3]
    u_vec = br - bl
    v_vec = tl - bl
    n_vec = np.cross(u_vec, v_vec)
    n_vec /= np.linalg.norm(n_vec)

    def rect_tri(u0, u1, v0, v1, off=0.12):
        p0 = bl + u0 * u_vec + v0 * v_vec + off * n_vec
        p1 = bl + u1 * u_vec + v0 * v_vec + off * n_vec
        p2 = bl + u1 * u_vec + v1 * v_vec + off * n_vec
        p3 = bl + u0 * u_vec + v1 * v_vec + off * n_vec
        return trimesh.Trimesh(vertices=[p0, p1, p2, p3], faces=[[0, 1, 2], [0, 2, 3]], process=False)

    parts = [
        # Subtle border framing active 93.6 x 56.16 mm area!
        rect_tri(0.0, 1.0, 0.0, 0.015),
        rect_tri(0.0, 1.0, 0.985, 1.0),
        rect_tri(0.0, 0.010, 0.0, 1.0),
        rect_tri(0.990, 1.0, 0.0, 1.0),
        # Mock Bitcoin Terminal UI blocks (price hero + sparkline bars + cards)
        rect_tri(0.06, 0.42, 0.66, 0.80),
        rect_tri(0.06, 0.25, 0.56, 0.61),
        rect_tri(0.06, 0.28, 0.14, 0.36),
        rect_tri(0.32, 0.54, 0.14, 0.36),
        rect_tri(0.58, 0.94, 0.14, 0.36),
    ]
    # Sparkline rising bars
    heights = [0.44, 0.49, 0.47, 0.54, 0.58, 0.56, 0.65, 0.72, 0.78]
    for i, h in enumerate(heights):
        x0 = 0.56 + i * 0.042
        parts.append(rect_tri(x0, x0 + 0.028, 0.44, h))
    return trimesh.util.concatenate(parts)


def make_usbc_plug_web(ly_center, w_front=0.5, z_shift=39.0):
    """Visualize a chunky USB-C plug housing extending out the RIGHT side (+X)."""
    wc = w_front + P["usb_depth_from_glass"]
    plug = trimesh.creation.box(extents=[22.0, 12.6, 7.2])
    pv = plug.vertices
    u = 58.6 + 11.0 + pv[:, 0]
    vv = ly_center + pv[:, 1]
    w = wc + pv[:, 2]
    # desk coords -> web Y-up + z_shift
    x = u
    y_desk = YF0 + vv * SIN_T + w * COS_T
    z_desk = ZF0 + vv * COS_T - w * SIN_T
    return trimesh.Trimesh(vertices=np.column_stack([x, z_desk, -y_desk + z_shift]), faces=plug.faces, process=False)


def render_fit_comparison_png(out_path):
    """Exact 2D CAD cross-section diagram comparing 14 mm slim, 18 mm Sandmann, and 22 mm battery fits!"""
    fig, axes = plt.subplots(1, 3, figsize=(15.5, 6.2), dpi=130)
    fig.patch.set_facecolor("#0E1117")
    configs = [
        ("SLIM EDITION (14.0 mm)", "case_slim_14mm + 10.0 mm spacer", 14.0, 10.0, "#4DA6FF", "0.5 mm front play"),
        ("SANDMANN 1:1 (18.0 mm)", "sandmann_case_cover + 6.0 mm spacer", 18.0, 6.0, "#F7931A", "0.5 mm front play"),
        ("BATTERY EDITION (22.0 mm)", "case_battery_22mm (NO spacer)", 22.0, 0.0, "#3FB950", "2.5 mm front play"),
    ]

    # Exact stand cross-section outline in (w, v) rotated to (Y, Z)!
    wd = P["cradle_depth_w"]
    bh = P["base_h"]
    lip_h = P["front_lip_h"]
    lip_nose = P["front_lip_nose_thick"]

    def yz(v, w):
        return (YF0 + v * SIN_T + w * COS_T, ZF0 + v * COS_T - w * SIN_T)

    # Stand cross section around center X=0 (shows front lip, cradle floor, backrest, base plinth + open rear cutout!)
    stand_front = [
        (0.0, 0.0),
        (P["base_y_front_top"], bh),
        yz(lip_h, -lip_nose),
        yz(lip_h, 0.0),
        yz(0.0, 0.0),
        yz(0.0, wd),
        yz(P["backrest_h"], wd),
        yz(P["backrest_h"], wd + P["backrest_thick"] - 1.8),
        yz(P["backrest_h"] - 1.8, wd + P["backrest_thick"]),
        yz(11.0, wd + P["backrest_thick"] + 0.8),
        (40.0, bh),
        (40.0, 0.0),
    ]
    stand_rear_bar = [
        (P["cutout_y1_bot"], 0.0),
        (P["cutout_y1_bot"] + P["cutout_chamfer"], bh),
        (P["base_y_rear_top"], bh),
        (P["base_y_rear_bot"], 0.0),
    ]

    for ax, (title, sub, case_t, spacer_t, accent, note) in zip(axes, configs):
        ax.set_facecolor("#141922")
        # Desk line
        ax.axhline(0, color="#6E7681", lw=1.4, zorder=1)
        ax.fill_between([-6, 86], -8, 0, color="#0B0E13", zorder=0)

        # Open rear base window label
        ax.axvspan(P["cutout_y0_bot"], P["cutout_y1_bot"], ymin=0.10, ymax=0.28, color="#1F2937", alpha=0.35, zorder=0)
        ax.text(54.0, 5.5, "OPEN\nFRAME", color="#6E7681", fontsize=7.5, ha="center", va="center", fontweight="bold")

        # Draw stand solid section (front+backrest and rear crossbar)
        ax.add_patch(MplPolygon(stand_front, closed=True, facecolor="#2C323D", edgecolor="#8B949E", lw=1.2, hatch="///", zorder=3))
        ax.add_patch(MplPolygon(stand_rear_bar, closed=True, facecolor="#2C323D", edgecolor="#8B949E", lw=1.2, hatch="///", zorder=3))

        # Draw spacer if present
        if spacer_t > 0:
            w0, w1 = wd - spacer_t, wd
            sp_poly = [yz(0.4, w0), yz(36.6, w0), yz(36.6, w1), yz(0.4, w1)]
            ax.add_patch(MplPolygon(sp_poly, closed=True, facecolor="#475569", edgecolor="#CBD5E1", lw=1.2, zorder=4))
            sc = yz(18.5, (w0 + w1) * 0.5)
            ax.text(sc[0], sc[1], f"{spacer_t:.0f}mm", color="#F8FAFC", fontsize=7.5, ha="center", va="center",
                    rotation=-(90 - TILT_DEG), fontweight="bold", zorder=6)

        # Draw seated case!
        w_back = wd - spacer_t
        w_front = w_back - case_t
        case_poly = [yz(0.0, w_front), yz(69.0, w_front), yz(69.0, w_back), yz(0.0, w_back)]
        ax.add_patch(MplPolygon(case_poly, closed=True, facecolor=accent, edgecolor="#FFFFFF", lw=1.4, alpha=0.32, zorder=5))
        ax.add_patch(MplPolygon(case_poly, closed=False, facecolor="none", edgecolor=accent, lw=1.8, zorder=5.2))

        # Mark active 4.3" LCD band along front glass face (v = 6.27 .. 62.43 mm!)
        p_lcd0 = yz(6.27, w_front - 0.15)
        p_lcd1 = yz(62.43, w_front - 0.15)
        ax.plot([p_lcd0[0], p_lcd1[0]], [p_lcd0[1], p_lcd1[1]], color="#FFFFFF", lw=3.2, solid_capstyle="butt", zorder=7)
        p_vw0 = yz(5.87, w_front - 0.15)
        ax.plot([p_vw0[0], p_lcd0[0]], [p_vw0[1], p_lcd0[1]], color="#FBBF24", lw=2.8, zorder=7)

        # Mark front lip top height v = 5.0 mm dashed sightline
        pl_top = yz(lip_h, -lip_nose)
        ax.plot([pl_top[0] - 2.0, yz(lip_h, w_front + 2)[0]], [pl_top[1], yz(lip_h, w_front + 2)[1]], color="#3FB950", ls="--", lw=1.0, zorder=8)

        # Label thickness inside case
        cc = yz(36.0, (w_front + w_back) * 0.5)
        ax.text(cc[0], cc[1], f"{case_t:.0f} mm\nCase", color="#FFFFFF", fontsize=9.5, ha="center", va="center", fontweight="bold", zorder=8)

        # Callouts
        ax.annotate("Lip v=5.0\n(+1.27mm clear\nto active LCD)", xy=yz(5.0, 0.0), xytext=(-3.5, 29.0),
                    color="#3FB950", fontsize=7.0, fontweight="bold",
                    arrowprops=dict(arrowstyle="->", color="#3FB950", lw=1.0), zorder=9)
        ax.text(40, 82.5, "18.0° tilt  •  24.5 mm pocket", color="#C9D1D9", fontsize=8.0, ha="center")
        ax.text(40, -5.2, f"Slot: {wd - spacer_t:.1f} mm  •  {note}", color=accent, fontsize=8.2, ha="center", fontweight="bold")

        ax.set_title(f"{title}\n{sub}", color="#F5F7FA", fontsize=10.5, fontweight="bold", pad=10)
        ax.set_xlim(-6, 84)
        ax.set_ylim(-8, 88)
        ax.set_aspect("equal")
        ax.set_xlabel("Depth Y (mm)  [Front → Back]", color="#8B949E", fontsize=8.5)
        ax.set_ylabel("Height Z (mm)", color="#8B949E", fontsize=8.5)
        ax.tick_params(colors="#6E7681", labelsize=7.5)
        for sp_k in ("top", "right"):
            ax.spines[sp_k].set_visible(False)
        for sp_k in ("bottom", "left"):
            ax.spines[sp_k].set_color("#30363D")

    fig.suptitle("Bitcoin Terminal Stand — Adaptive Thickness Cross-Section Fit Verification (13–24 mm)",
                 color="#F5F7FA", fontsize=13.5, fontweight="bold", y=0.98)
    fig.tight_layout(rect=[0, 0.01, 1, 0.93])
    fig.savefig(str(out_path), dpi=130)
    plt.close(fig)
    print(f"Rendered: {out_path.name}")


def main():
    # Load GLB scene (exact web meshes!)
    scene = trimesh.load(str(EXPORT_WEB / "bitcoin_terminal_assembly.glb"))
    stand = scene.geometry["Stand"]
    spacer = scene.geometry["Spacer"]
    case = scene.geometry["Case"]
    bezel = scene.geometry["Bezel"]
    screen = scene.geometry["Screen"]
    buttons = scene.geometry["Buttons"]
    usbc_ports = scene.geometry["USBCPorts"]
    usbc_tongues = scene.geometry["USBCTongues"]
    usbc_pins = scene.geometry["USBCPins"]
    microsd = scene.geometry["MicroSD"]
    microsd_slot = scene.geometry["MicroSDSlot"]
    rear_hw = scene.geometry["RearHardware"]
    rear_mesh = scene.geometry["RearMesh"]
    ui_overlay = make_mock_screen_overlay_mesh(screen)

    matte_stand = (0.14, 0.15, 0.18)
    matte_spacer = (0.23, 0.26, 0.31)
    matte_case = (0.18, 0.20, 0.24)
    gloss_bezel = (0.04, 0.045, 0.06)
    lcd_bg = (0.06, 0.07, 0.10)
    btc_orange = (0.97, 0.58, 0.10)
    plug_cyan = (0.22, 0.72, 0.95)
    anodized_btn = (0.48, 0.52, 0.58)
    steel_metal = (0.78, 0.81, 0.86)
    dark_slot = (0.05, 0.055, 0.07)
    gold_pin = (0.92, 0.74, 0.30)
    gunmetal = (0.58, 0.62, 0.68)

    # Split stand into front plinth/lip (drawn strictly in front of case) vs rear backrest (drawn behind case)
    def split_stand_front_back(m):
        c = m.triangles_center
        is_front = (c[:, 2] >= 29.5) & (c[:, 1] <= 18.5)
        mf = trimesh.Trimesh(vertices=m.vertices, faces=m.faces[is_front], process=False)
        mb = trimesh.Trimesh(vertices=m.vertices, faces=m.faces[~is_front], process=False)
        return mf, mb

    stand_front, stand_back = split_stand_front_back(stand)

    # 1. ISO ASSEMBLED (Hero 3/4 view matching Blocktrainer marketing angle + metallic USB-C & buttons!)
    render_meshes_perspective(
        [
            (stand_back, matte_stand, 0.28, 1.0, 0.10, 0),
            (spacer, matte_spacer, 0.22, 1.0, 0.08, 0),
            (case, matte_case, 0.32, 1.0, 0.04, 1),
            (buttons, anodized_btn, 0.55, 1.0, 0.05, 1),
            (microsd, steel_metal, 0.70, 1.0, 0.04, 1),
            (microsd_slot, dark_slot, 0.10, 1.0, 0.0, 1),
            (usbc_tongues, dark_slot, 0.12, 1.0, 0.0, 1),
            (usbc_ports, steel_metal, 0.85, 1.0, 0.05, 1),
            (usbc_pins, gold_pin, 0.85, 1.0, 0.0, 1),
            (bezel, gloss_bezel, 0.72, 1.0, 0.0, 2),
            (screen, lcd_bg, 0.25, 1.0, 0.0, 3),
            (ui_overlay, btc_orange, 0.08, 1.0, 0.0, 4),
            (stand_front, matte_stand, 0.28, 1.0, 0.10, 5),
        ],
        cam_pos=[135.0, 95.0, 185.0],
        target=[0.0, 34.0, 0.0],
        out_path=RENDERS / "iso_assembled.png",
        title="BITCOIN TERMINAL — Assembled 3/4 View (V3)",
        subtitle="Sandmann 18 mm + Real Buttons + Stainless USB-C + Clean Underside Cable Routing",
        fov_deg=32.0,
    )

    # 1B. LIFTED HANDHELD VIEW (Shows HandheldGroup lifted +42 mm along 18° axis!)
    lift_vec = np.array([0.0, COS_T, -SIN_T]) * 42.0
    def lift(m):
        mc = m.copy()
        mc.apply_translation(lift_vec)
        return mc
    render_meshes_perspective(
        [
            (stand, matte_stand, 0.28, 1.0, 0.12, 0),
            (spacer, matte_spacer, 0.22, 1.0, 0.10, 0),
            (lift(case), matte_case, 0.32, 1.0, 0.04, 1),
            (lift(buttons), anodized_btn, 0.55, 1.0, 0.05, 1),
            (lift(microsd), steel_metal, 0.70, 1.0, 0.04, 1),
            (lift(usbc_tongues), dark_slot, 0.12, 1.0, 0.0, 1),
            (lift(usbc_ports), steel_metal, 0.85, 1.0, 0.05, 1),
            (lift(usbc_pins), gold_pin, 0.85, 1.0, 0.0, 1),
            (lift(bezel), gloss_bezel, 0.72, 1.0, 0.0, 2),
            (lift(screen), lcd_bg, 0.25, 1.0, 0.0, 3),
            (lift(ui_overlay), btc_orange, 0.08, 1.0, 0.0, 4),
        ],
        cam_pos=[148.0, 108.0, 200.0],
        target=[0.0, 56.0, -4.0],
        out_path=RENDERS / "iso_lifted.png",
        title="PORTABLE DOCKING — HandheldGroup Lifted +42 mm",
        subtitle="GLB 2-Group Hierarchy (DockGroup / HandheldGroup)  •  Clean Extraction Along 18° Cradle Axis",
        fov_deg=33.0,
    )

    # 2. STAND ONLY ISO (empty stand showing guide grooves, open rear frame, vents, cable notch!)
    render_meshes_perspective(
        [
            (stand, (0.17, 0.19, 0.23), 0.34, 1.0, 0.16),
        ],
        cam_pos=[130.0, 108.0, 155.0],
        target=[0.0, 16.0, -4.0],
        out_path=RENDERS / "stand_only_iso.png",
        title="DESK STAND ONLY — Open-Frame Plinth",
        subtitle="24.5 mm Adaptive Cradle  •  5 Acoustic Vent Slots  •  Slide-In Spacer Channels  •  Rear-Right Cable Slot",
        fov_deg=34.0,
    )

    # 3. SIDE PROFILE (Exact right-side view showing 18° tilt, open rear base, metallic USB-C, cable entry!)
    plug1 = make_usbc_plug_web(P["usb_y_centers"][0], w_front=0.5, z_shift=40.0)
    plug2 = make_usbc_plug_web(P["usb_y_centers"][1], w_front=0.5, z_shift=40.0)
    render_meshes_perspective(
        [
            (stand, matte_stand, 0.28, 1.0, 0.10, 0),
            (spacer, matte_spacer, 0.22, 1.0, 0.08, 0),
            (case, matte_case, 0.30, 1.0, 0.04, 0),
            (buttons, anodized_btn, 0.55, 1.0, 0.04, 0),
            (usbc_tongues, dark_slot, 0.10, 1.0, 0.0, 0),
            (usbc_ports, steel_metal, 0.85, 1.0, 0.05, 0),
            (usbc_pins, gold_pin, 0.85, 1.0, 0.0, 0),
            (bezel, gloss_bezel, 0.70, 1.0, 0.0, 0),
            (plug1, plug_cyan, 0.40, 0.50, 0.22, 1),
            (plug2, plug_cyan, 0.40, 0.50, 0.22, 1),
        ],
        cam_pos=[240.0, 38.0, 2.0],
        target=[0.0, 36.0, 0.0],
        out_path=RENDERS / "side_profile.png",
        title="SIDE PROFILE — 18° Tilt, Dual USB-C & Cable Lead-In",
        subtitle="Brushed Stainless Ports  •  Flared Underside Cable Entry at Right Flank (Y=36 mm)",
        ortho_scale=56.0,
    )

    # 4. FRONT VIEW (Proves 5.0 mm front lip sits strictly BELOW active 4.3" screen area!)
    render_meshes_perspective(
        [
            (stand_back, matte_stand, 0.26, 1.0, 0.12, 0),
            (case, matte_case, 0.30, 1.0, 0.04, 1),
            (bezel, gloss_bezel, 0.70, 1.0, 0.0, 2),
            (screen, lcd_bg, 0.25, 1.0, 0.0, 3),
            (ui_overlay, btc_orange, 0.08, 1.0, 0.0, 4),
            (stand_front, matte_stand, 0.26, 1.0, 0.12, 5),
        ],
        cam_pos=[0.0, 44.0, 260.0],
        target=[0.0, 37.0, 0.0],
        out_path=RENDERS / "front_view.png",
        title="FRONT ELEVATION — Touchscreen Visibility Check",
        subtitle="5.0 mm Front Lip  •  0.0 mm Obstruction (1.27 mm Margin Below Active 93.6 × 56.16 mm LCD)",
        ortho_scale=56.0,
    )

    # 7. COMPANION CASE VARIANTS SHOWCASE (14mm Slim, 18mm Sandmann, 22mm Battery — all 3 fully framed!)
    c14 = trimesh.load(str(EXPORT_STL / "case_slim_14mm.stl"))
    c18 = trimesh.load(str(EXPORT_STL / "sandmann_case_cover.stl"))
    c22 = trimesh.load(str(EXPORT_STL / "case_battery_22mm.stl"))
    def to_showcase(m, x_off):
        mc = m.copy()
        v = mc.vertices - np.array([58.5, 34.5, 0.0])
        mc = trimesh.Trimesh(vertices=np.column_stack([v[:, 0] + x_off, v[:, 2], -v[:, 1]]), faces=mc.faces.copy(), process=False)
        return mc
    render_meshes_perspective(
        [
            (to_showcase(c14, -132.0), (0.22, 0.40, 0.64), 0.34, 1.0, 0.08, 0),
            (to_showcase(c18, 0.0), (0.36, 0.28, 0.18), 0.34, 1.0, 0.08, 0),
            (to_showcase(c22, 132.0), (0.20, 0.44, 0.28), 0.34, 1.0, 0.08, 0),
        ],
        cam_pos=[35.0, 295.0, 425.0],
        target=[0.0, 8.0, 0.0],
        out_path=RENDERS / "case_variants.png",
        title="ENCLOSURE FAMILY — Waveshare 4.3\" (117 × 69 mm Footprint)",
        subtitle="Left: Slim 14 mm (USB-Only)  •  Center: Sandmann 18 mm (602030 LiPo)  •  Right: Deep 22 mm (Large LiPo + Speaker Vents)",
        fov_deg=34.0,
        draw_floor=True,
    )

    # 5. BACK & USB-C ACCESS (Rear 3/4 view showing symmetrical open frame, center cable exit, buttons, SD, screws!)
    render_meshes_perspective(
        [
            (stand, (0.16, 0.18, 0.22), 0.32, 1.0, 0.12, 0),
            (spacer, matte_spacer, 0.22, 1.0, 0.08, 0),
            (case, matte_case, 0.30, 1.0, 0.04, 0),
            (buttons, anodized_btn, 0.55, 1.0, 0.05, 0),
            (microsd, steel_metal, 0.75, 1.0, 0.04, 0),
            (microsd_slot, dark_slot, 0.10, 1.0, 0.0, 0),
            (rear_hw, gunmetal, 0.80, 1.0, 0.04, 0),
            (rear_mesh, dark_slot, 0.12, 1.0, 0.0, 0),
            (usbc_ports, steel_metal, 0.85, 1.0, 0.04, 0),
            (plug1, plug_cyan, 0.40, 0.52, 0.22, 1),
            (plug2, plug_cyan, 0.40, 0.52, 0.22, 1),
        ],
        cam_pos=[128.0, 96.0, -182.0],
        target=[0.0, 29.0, -2.0],
        out_path=RENDERS / "back_usb_access.png",
        title="REAR 3/4 VIEW — Center Exit, Screws, Buttons & microSD",
        subtitle="Symmetrical Rear Plinth  •  Dead-Center Cable Exit  •  M2.5 Hex Screws  •  Real Tactile Buttons & microSD",
        fov_deg=34.0,
    )

    # 8. UNDERSIDE CABLE ROUTING VIEW (Flipped stand showing sweeping C-tunnel, retention nibs & feet!)
    stand_flipped = stand.copy()
    # Flip 180 deg around Z so bottom Y=0 faces UP toward camera cleanly!
    rot_flip = trimesh.transformations.rotation_matrix(math.pi, [0, 0, 1])
    stand_flipped.apply_transform(rot_flip)
    stand_flipped.apply_translation([0.0, -stand_flipped.bounds[0, 1], 0.0])
    render_meshes_perspective(
        [
            (stand_flipped, (0.20, 0.22, 0.27), 0.36, 1.0, 0.12, 0),
        ],
        cam_pos=[-82.0, 145.0, -142.0],
        target=[0.0, 8.0, -6.0],
        out_path=RENDERS / "cable_routing.png",
        title="UNDERSIDE CABLE ROUTING — Sculpted Tunnel & Retention Nibs",
        subtitle="5.2 × 4.6 mm Arch Tunnel: Flared Right Entry → Sweeping 90° Bends → Snap-In Nibs → Dead-Center Rear Exit",
        fov_deg=33.0,
        draw_floor=True,
    )

    # 6. FIT COMPARISON (Exact 2D CAD cross-section diagram)
    render_fit_comparison_png(RENDERS / "fit_comparison.png")


if __name__ == "__main__":
    main()
