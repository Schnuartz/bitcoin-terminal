"""Centre line of a USB-C cable with a right-angle plug in the block stand (used by check and render)."""
import math

import numpy as np

PLUG_LEG = 18.0      # port centre -> cable exit of a right-angle plug (housing about 24 mm long)
PLUG_OUT = 4.5       # cable centre in front of the case side


def outline_x(p, y):
    """Half width of the block at depth y."""
    r, yc = p["block_len"] / 2, p["block_depth"] - p["block_len"] / 2
    if not p.get("block_round_rear"):
        return np.full_like(np.asarray(y, float), r)
    return np.sqrt(np.maximum(r * r - np.maximum(np.asarray(y, float) - yc, 0) ** 2, 0))


def channel_path(p):
    """Channel centre line on the right side, from the mouth to the rear exit (x, y)."""
    r, y = p["cable_bend_r"], p["cable_entry_y"]
    a = np.linspace(0, math.pi / 2, 40)
    arc = np.c_[r - r * np.sin(a), y + r - r * np.cos(a)]
    return np.vstack([[float(outline_x(p, y)), y], arc, [0, p["block_depth"] + 40]])


def min_radius(q):
    a, b, c = q[:-2], q[1:-1], q[2:]
    la, lb, lc = (np.linalg.norm(v, axis=1) for v in (b - a, c - b, c - a))
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
    return float((la * lb * lc / np.maximum(4 * area, 1e-9)).min())


def cable(info, port_v, cable_d=4.0, side=1):
    """Full centre line from the plug to behind the stand and the tightest radius outside the block.

    port_v: height of the port above the slot floor along the device (25.8 / 26.3 or 42.7 / 43.2).
    """
    p = info["params"]
    s, c = math.sin(math.radians(p["tilt_deg"])), math.cos(math.radians(p["tilt_deg"]))
    w, v = 9.8 + p["slot_play"] / 2, port_v - PLUG_LEG
    edge = float(outline_x(p, p["cable_entry_y"]))
    start = np.array([p["block_len"] / 2 + PLUG_OUT, p["block_front"] + v * s + w * c, info["seat_z0"] + v * c - w * s])
    d0, d1 = np.array([0, -s, -c]), np.array([-1.0, 0, 0])
    t = np.linspace(0, 1, 80)[:, None]
    best = None
    for depth in (2, 6, 10, 14):                      # where the cable lies flat inside the channel
        end = np.array([edge - depth, p["cable_entry_y"], cable_d / 2 + 0.2])
        for h0 in np.arange(3, 30, 1.0):
            for h1 in np.arange(3, 40, 1.0):
                b, e = start + d0 * h0, end - d1 * h1
                q = (1 - t) ** 3 * start + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t ** 2 * e + t ** 3 * end
                inside = q[:, 0] < outline_x(p, q[:, 1])
                # the channel has a half-round roof: room for the centre line is a slot with a round top
                dy, up = q[inside, 1] - p["cable_entry_y"], q[inside, 2] - (p["cable_h"] - p["cable_w"] / 2)
                if q[:, 2].min() < cable_d / 2 or (
                        inside.any() and np.hypot(dy, np.maximum(up, 0)).max() > (p["cable_w"] - cable_d) / 2):
                    continue
                r = min_radius(q)
                if best is None or r > best[0]:
                    best = (r, q)
    if best is None:
        raise RuntimeError("no cable route found")
    r, q = best
    flat = channel_path(p)
    flat = flat[flat[:, 0] < q[-1, 0] - 0.5]
    full = np.vstack([q, np.c_[flat, np.full(len(flat), cable_d / 2 + 0.2)]])
    full[:, 0] *= side
    return full, r
