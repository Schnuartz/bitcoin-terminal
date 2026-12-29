# Bitcoin Terminal CAD — Verification Report

**Date**: 2026-12-28
**CAD Engine**: FreeCAD 1.0.2 (`freecadcmd.exe` parametric B-Rep, linear deflection `0.05 mm`, angular deflection `0.15 rad`)
**Verification Engine**: Python `trimesh 5.2.1` + `scipy 1.17.1`
**Overall Automated Status**: **`ALL PASS`**

> **Tooling Note**: Claude Code CLI (`C:\Users\finnn\.local\bin\claude.exe`) returned an expired OAuth session (`Failed to authenticate: this login reached its time limit and cannot be renewed`). Per security rules, authentication was not bypassed; instead, the exact same FreeCAD 1.0 geometry engine used by `freecad-mcp` was executed directly via `freecadcmd.exe` to build, validate, and export every `.FCStd`, `.step`, `.stl`, `.3mf`, `.glb`, and `.json` artifact. Run `claude auth login` if interactive Claude MCP sessions are desired later.

---

## 1. STL Mesh Integrity & Printability

| File | Watertight | Bodies | Extents (mm) | Z min (mm) | Volume (mm³) | Triangles | Status |
|---|---|---:|---|---:|---:|---:|:---:|
| `bitcoin_terminal_stand.stl` | `True` | `1` | `130.0 × 80.0 × 39.66` | `0.000` | `94,988.39` | `11,420` | **PASS** |
| `stand_spacer_sandmann_18mm.stl` | `True` | `1` | `116.4 × 36.2 × 7.0` | `0.000` | `21,472.63` | `3,392` | **PASS** |
| `stand_spacer_slim_14mm.stl` | `True` | `1` | `116.4 × 36.2 × 11.0` | `0.000` | `35,634.21` | `3,392` | **PASS** |
| `sandmann_case_cover.stl` | `True` | `1` | `117.0 × 69.0 × 18.0` | `0.000` | `36,074.77` | `24,266` | **PASS** |
| `case_slim_14mm.stl` | `True` | `1` | `117.0 × 69.0 × 14.0` | `0.000` | `23,900.97` | `8,168` | **PASS** |
| `case_battery_22mm.stl` | `True` | `1` | `117.0 × 69.0 × 22.0` | `0.000` | `34,434.86` | `10,392` | **PASS** |

All 5 FreeCAD parametric solids also reported `isValid() == True` and `len(Solids) == 1`.

---

## 2. Seated Collision & Interpenetration Tests

Signed-distance bidirectional containment tests (`0.05 mm` tessellation tolerance):

| Configuration | Pair Tested | Verts Inside (A/B) | Max Penetration (mm) | Status |
|---|---|---:|---:|:---:|
| **A: Sandmann 18 mm + 6 mm spacer** | Stand vs Case | `0 / 0` | `0.0000` | **PASS** |
| **A: Sandmann 18 mm + 6 mm spacer** | Stand vs Spacer | `0 / 0` | `0.0000` | **PASS** |
| **A: Sandmann 18 mm + 6 mm spacer** | Case vs Spacer | `0 / 0` | `0.0000` | **PASS** |
| **B: Slim 14 mm + 10 mm spacer** | Stand vs Case | `0 / 0` | `0.0000` | **PASS** |
| **B: Slim 14 mm + 10 mm spacer** | Stand vs Spacer | `0 / 0` | `0.0000` | **PASS** |
| **B: Slim 14 mm + 10 mm spacer** | Case vs Spacer | `0 / 0` | `0.0000` | **PASS** |
| **C: Battery 22 mm (no spacer)** | Stand vs Case | `0 / 0` | `0.0000` | **PASS** |
| **D: Sandmann 18 mm (no spacer)** | Stand vs Case | `0 / 0` | `0.0000` | **PASS** |

---

## 3. Port, Display & Ergonomic Clearances

| Check | Requirement | Measured Value | Status |
|---|---|---|:---:|
| USB-C #1 (`LY = 26.30`, Sandmann 18 mm) | ≥ `3.0 mm`, no collision | **`10.77 mm`**, collision `False` | **PASS** |
| USB-C #1 (`LY = 26.30`, Battery 22 mm) | ≥ `3.0 mm`, no collision | **`8.85 mm`**, collision `False` | **PASS** |
| USB-C #2 (`LY = 43.20`, Sandmann 18 mm) | ≥ `3.0 mm`, no collision | **`10.43 mm`**, collision `False` | **PASS** |
| USB-C #2 (`LY = 43.20`, Battery 22 mm) | ≥ `3.0 mm`, no collision | **`8.44 mm`**, collision `False` | **PASS** |
| Front lip vs active LCD (`56.16 mm` tall) | `0.0 mm` obstruction | Lip `v = 5.00 mm` (**`+1.27 mm` margin**) | **PASS** |
| Front lip vs viewing area (`56.96 mm` tall) | `0.0 mm` obstruction | Lip `v = 5.00 mm` (**`+0.87 mm` margin**) | **PASS** |
| Top 3 buttons + microSD clearance | Fully unobstructed | **`31.0 mm`** above backrest crest | **PASS** |
| Cradle lateral clearance | Smooth drop-in fit | **`0.30 mm / side`** (`117.6 mm` for `117.0 mm` case) | **PASS** |
| Simulated USB-C plug envelope | Oversized straight/RA plug | `25.0 × 13.0 × 7.6 mm` completely clear | **PASS** |

> **Engineering Note on Front Lip Height**: Checking Sandmann's exact glass pocket (`67.10 mm` tall, `0.95 mm` bottom rim wall) against the Waveshare 4.3" display outline (`66.8 mm` glass, `56.16 mm` active / `56.96 mm` viewing area) revealed that the bottom lit pixel sits only **`~6.27 mm`** (viewing edge **`~5.87 mm`**) above the bottom exterior edge of the case. Sizing the front lip to **`5.00 mm`** above the cradle floor (approx. `16.8 mm` above desk plane `Z = 0`) securely retains the 18°-reclined enclosure while guaranteeing **`0.0 mm` touchscreen obstruction** and matching the sleek Blocktrainer Terminal lip proportion.

---

## 4. Web Showcase GLB & `screen_placement.json` (V3 Modular 2-Group Hierarchy)

- File: `cad/exports/web/bitcoin_terminal_assembly.glb` (`1,053,016 bytes`)
- Total triangles: **`43,374`** (`13/13` meshes with baked smooth vertex `NORMAL` attributes!)
- Real glTF parent-child hierarchy:
  - **`DockGroup`**: `Stand` (`11,420`), `Spacer` (`2,976`)
  - **`HandheldGroup`**: `Case` (`24,266`), `Bezel` (`96`), `Screen` (`2`, UV `[0..1]`), `Buttons` (`2,466` — real extracted Sandmann `Button-Body.3mf` caps!), `USBCPorts` (`768` — brushed stainless oval shells), `USBCTongues` (`184`), `USBCPins` (`48` — gold contact strips), `MicroSD` (`48` — brushed metal bezel), `MicroSDSlot` (`12`), `RearHardware` (`864` — M2.5 hex screws + camera/speaker trim ring), `RearMesh` (`224`)
- Coordinate frame: Three.js right-handed **Y-up**, `+Z` facing viewer, desk plane **`Y = 0.000`**, units = **`mm`**.
- `Screen` center: **`[0.0, 44.0353, 21.1968] mm`**
- `Screen` size: **`93.6 × 56.16 mm`** (`800×480` exact 5:3)
- `Screen` normal: **`[0.0, 0.309017, 0.951057]`**, up: **`[0.0, 0.951057, -0.309017]`**, Euler XYZ: **`[-18.0, 0.0, 0.0] deg`**
- **Lift-Out Animation Vector**: `"lift_axis": [0.0, 0.951057, -0.309017]`, `"lift_distance_mm": 42.0` (`HandheldGroup` slides cleanly out of `DockGroup` along the exact 18° cradle extraction axis with zero clipping!)

---

## 5. Underside Cable Routing (V3)

Replaced the bare rear-right rail notch with a clean, symmetrical, sculpted underside tunnel:
- **Right-side flared entry** at `(X = 65.0, Y = 36.0)` directly below the lower USB-C port drop line (`8.2 → 5.2 mm` funnel).
- **Sweeping `5.2 × 4.6 mm` arch-roofed tunnel** (`R = 8.0 mm` 90° bends, zero supports needed, `7.4 mm` solid roof above) running down the right solid rail (`X = 56.5`) and across the rear crossbar (`Y = 74.0`).
- **2 pairs of snap-in cable retention nibs** (`5.2 → 3.9 mm` gentle pinch at `Y = 54.0` right rail and `X = 28.0` rear crossbar) for standard `3.5–4.2 mm` braided USB-C cables.
- **Dead-center flared rear exit** at `(X = 0.0, Y = 80.0, Z = 0..4.6 mm)` — leaves the entire exterior silhouette 100% crisp and symmetrical!
- **4 symmetric rubber-foot recesses** (`Ø8.4 × 0.8 mm` for standard Ø8 mm silicone bumpons) at `(±54.0, 11.0)` and `(±46.0, 67.0)` — 100% clear of the open window and cable tunnel.

---

## 6. Visual Inspection Renders

All multi-angle PNGs saved under `cad/renders/`:
- `iso_assembled.png` — Hero 3/4 assembled view with real buttons, stainless USB-C & gold pins
- `iso_lifted.png` — Portable docking preview (`HandheldGroup` lifted `+42 mm` along 18° axis)
- `cable_routing.png` — Flipped underside view showing sweeping right-to-rear-center cable tunnel, retention nibs & feet
- `stand_only_iso.png` — Empty stand showing open rear frame, vents, guide channels, seamless corner wrap
- `side_profile.png` — Orthographic side profile with 18° tilt, stainless USB-C & cyan plug envelopes
- `front_view.png` — Front elevation confirming zero obstruction of 4.3" active display area
- `back_usb_access.png` — Rear 3/4 view showing symmetrical plinth, center cable exit, M2.5 screws, buttons & microSD
- `fit_comparison.png` — Exact 3-panel 2D cross-section comparing 14 mm slim, 18 mm Sandmann, and 22 mm battery fits
- `case_variants.png` — Side-by-side enclosure family showcase (14 mm slim, 18 mm Sandmann, 22 mm deep battery)
